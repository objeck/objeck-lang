/***************************************************************************
 * Token sampling for SLM/phi3 generation.
 *
 * Deliberately free of any ONNX Runtime / OpenCV dependency so it can be unit
 * tested in isolation (see test/test_phi3_sampling.cpp) -- the numeric logic
 * is where an off-by-one or a degenerate distribution would silently corrupt
 * generated text, and that must be testable without a model or a GPU.
 *
 * Copyright (c) 2026, Randy Hollines
 * All rights reserved.
 ***************************************************************************/

#ifndef __PHI3_SAMPLING_H__
#define __PHI3_SAMPLING_H__

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <random>
#include <utility>
#include <vector>

// Selects the next token from a vocabulary-sized logits row. temperature < ~0
// (below 1e-6) is greedy argmax; otherwise softmax sampling at that
// temperature. Returns 0 for an empty/absent row rather than reading past it,
// and falls back to greedy for a degenerate (all -inf / overflowing)
// distribution instead of dividing by zero.
static int64_t sample_token(const float* logits, int vocab_size, double temperature) {
   if(!logits || vocab_size < 1) {
      return 0;   // nothing to sample from; do not read an empty range
   }

   if(temperature < 1e-6) {
      // Greedy
      return (int64_t)std::distance(logits,
         std::max_element(logits, logits + vocab_size));
   }

   // Temperature sampling
   std::vector<float> probs(vocab_size);
   float max_logit = *std::max_element(logits, logits + vocab_size);
   float sum = 0.f;
   for(int j = 0; j < vocab_size; ++j) {
      probs[j] = std::exp((logits[j] - max_logit) / (float)temperature);
      sum += probs[j];
   }
   if(sum <= 0.f || !std::isfinite(sum)) {
      // degenerate distribution (all -inf, or overflow); fall back to greedy
      return (int64_t)std::distance(logits, std::max_element(logits, logits + vocab_size));
   }
   for(int j = 0; j < vocab_size; ++j) {
      probs[j] /= sum;
   }

   // Seed once per thread rather than re-seeding a Mersenne Twister from
   // random_device on every token (slow, and random_device is deterministic
   // on some toolchains) -- the same fix the VM applied to RAND_FLOAT.
   static thread_local std::mt19937 gen(std::random_device{}());
   std::discrete_distribution<int> dist(probs.begin(), probs.end());
   return (int64_t)dist(gen);
}

//
// The sampling of the generic generator (token_generator.h). sample_token above is
// what the deprecated Phi3Session keeps.
//
// The steps and their order are those of Hugging Face's transformers: repetition
// penalty, temperature, top-k, top-p, then a draw. A temperature below 1e-6 is greedy:
// the largest logit after the penalty. The draw uses std::mt19937_64, whose output the
// C++ standard fixes, and no std:: distribution, whose algorithm it does not: one seed
// gives the same tokens from the same logits on every platform.
//
struct SamplingSettings {
   double temperature;          // below 1e-6: greedy
   int64_t top_k;               // 0: no limit
   double top_p;                // 1: no limit
   double repetition_penalty;   // 1: none

   SamplingSettings() : temperature(0.0), top_k(0), top_p(1.0), repetition_penalty(1.0) {}
};

// nullptr when the settings can be used, else what is wrong with them
static const char* check_sampling(const SamplingSettings& settings) {
   if(!(settings.temperature >= 0.0) || !std::isfinite(settings.temperature)) {
      return "the temperature must be 0 or more";
   }
   if(settings.top_k < 0) {
      return "top_k must be 0 (no limit) or more";
   }
   if(!(settings.top_p >= 0.0 && settings.top_p <= 1.0)) {
      return "top_p must be from 0 to 1";
   }
   if(!(settings.repetition_penalty > 0.0) || !std::isfinite(settings.repetition_penalty)) {
      return "the repetition penalty must be above 0";
   }
   return nullptr;
}

// Divides the score of each token already in the sequence by the penalty (a negative
// score is multiplied), once, however often the token occurs
static void penalize_repeats(std::vector<float>& logits, const std::vector<int64_t>& history, double penalty) {
   if(penalty == 1.0) {
      return;
   }

   const float factor = (float)penalty;
   std::vector<char> seen(logits.size(), 0);
   for(const int64_t token : history) {
      if(token >= 0 && (size_t)token < logits.size() && !seen[(size_t)token]) {
         seen[(size_t)token] = 1;
         const float score = logits[(size_t)token];
         logits[(size_t)token] = score < 0.0f ? score * factor : score / factor;
      }
   }
}

// The tokens a draw may give, in the order of their ids, each with its probability;
// empty when no logit is a finite number. For a temperature of 1e-6 or more.
static std::vector<std::pair<int64_t, double>> candidate_tokens(const std::vector<float>& logits,
                                                                const SamplingSettings& settings) {
   std::vector<std::pair<double, int64_t>> kept;   // score, token
   kept.reserve(logits.size());
   for(size_t i = 0; i < logits.size(); ++i) {
      // a NaN or a -inf can never be drawn
      if(logits[i] > -std::numeric_limits<float>::infinity()) {
         kept.push_back(std::make_pair((double)logits[i] / settings.temperature, (int64_t)i));
      }
   }

   std::vector<std::pair<int64_t, double>> result;
   if(kept.empty()) {
      return result;
   }

   // top-k: the k largest, and every other with the same score as the smallest of them, as
   // transformers keeps them: so more than k where scores tie at the cut. They stay in the
   // order of their ids
   if(settings.top_k > 0 && (size_t)settings.top_k < kept.size()) {
      std::vector<double> scores;
      scores.reserve(kept.size());
      for(const auto& entry : kept) {
         scores.push_back(entry.first);
      }
      std::nth_element(scores.begin(), scores.begin() + (settings.top_k - 1), scores.end(), std::greater<double>());
      const double least = scores[(size_t)(settings.top_k - 1)];
      kept.erase(std::remove_if(kept.begin(), kept.end(),
                                [least](const std::pair<double, int64_t>& entry) { return entry.first < least; }),
                 kept.end());
   }

   double largest = kept[0].first;
   for(const auto& entry : kept) {
      largest = std::max(largest, entry.first);
   }
   // an infinite logit takes all the probability
   if(std::isinf(largest)) {
      for(const auto& entry : kept) {
         if(std::isinf(entry.first)) {
            result.push_back(std::make_pair(entry.second, 1.0));
            return result;
         }
      }
   }

   double sum = 0.0;
   for(auto& entry : kept) {
      entry.first = std::exp(entry.first - largest);   // the largest is 1, so sum >= 1
      sum += entry.first;
   }

   // top-p: from the least likely up, a token goes while the probability of it and of
   // all below it is at most 1 - p; the likeliest always stays
   if(settings.top_p < 1.0 && kept.size() > 1) {
      std::sort(kept.begin(), kept.end());
      const double limit = 1.0 - settings.top_p;
      double below = 0.0;
      size_t first = 0;
      while(first + 1 < kept.size()) {
         below += kept[first].first / sum;
         if(below > limit) {
            break;
         }
         ++first;
      }
      kept.erase(kept.begin(), kept.begin() + first);
      std::sort(kept.begin(), kept.end(),
                [](const std::pair<double, int64_t>& left, const std::pair<double, int64_t>& right) {
                   return left.second < right.second;
                });
      sum = 0.0;
      for(const auto& entry : kept) {
         sum += entry.first;
      }
   }

   result.reserve(kept.size());
   for(const auto& entry : kept) {
      result.push_back(std::make_pair(entry.second, entry.first / sum));
   }
   return result;
}

// The next token: the logits of the last position, the tokens so far (prompt and
// generated), the settings and the generator of the draws. The logits are changed.
// Returns -1 when there is no token to choose: no logits, or none that is a number.
static int64_t choose_token(std::vector<float>& logits, const std::vector<int64_t>& history,
                            const SamplingSettings& settings, std::mt19937_64& random) {
   penalize_repeats(logits, history, settings.repetition_penalty);

   if(settings.temperature < 1e-6) {
      int64_t best = -1;
      for(size_t i = 0; i < logits.size(); ++i) {
         if(logits[i] > -std::numeric_limits<float>::infinity() && (best < 0 || logits[i] > logits[(size_t)best])) {
            best = (int64_t)i;
         }
      }
      return best;
   }

   const std::vector<std::pair<int64_t, double>> candidates = candidate_tokens(logits, settings);
   if(candidates.empty()) {
      return -1;
   }

   // 53 random bits: a number in [0, 1)
   const double draw = (double)(random() >> 11) * (1.0 / 9007199254740992.0);
   double sum = 0.0;
   for(const auto& candidate : candidates) {
      sum += candidate.second;
      if(draw < sum) {
         return candidate.first;
      }
   }
   // the probabilities added up to a hair under the draw: the last with any
   for(size_t i = candidates.size(); i-- > 0;) {
      if(candidates[i].second > 0.0) {
         return candidates[i].first;
      }
   }
   return candidates.back().first;
}

#endif
