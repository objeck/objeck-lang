/***************************************************************************
 * Unit tests for phi3_sampling.h: sample_token (the Phi-3 classes) and the
 * generic generator's settings, repetition penalty, top-k, top-p and seeded
 * draws. Pure logic, no ONNX Runtime or model needed. Build+run:
 *   c++ -std=c++23 -Wall -Wextra test_phi3_sampling.cpp -o t && ./t
 *
 * Copyright (c) 2026, Randy Hollines
 ***************************************************************************/

#include "../phi3_sampling.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <limits>
#include <string>

static int failures = 0;
#define CHECK(cond, msg) do { if(!(cond)) { std::printf("FAIL: %s\n", msg); ++failures; } } while(0)

static SamplingSettings settings_of(double temperature, int64_t top_k, double top_p, double penalty) {
   SamplingSettings settings;
   settings.temperature = temperature;
   settings.top_k = top_k;
   settings.top_p = top_p;
   settings.repetition_penalty = penalty;
   return settings;
}

static bool near_to(double left, double right) {
   return std::fabs(left - right) < 1e-9;
}

// the logits whose softmax, at temperature 1, is the probabilities given
static std::vector<float> logits_of(std::initializer_list<double> probabilities) {
   std::vector<float> logits;
   for(const double probability : probabilities) {
      logits.push_back((float)std::log(probability));
   }
   return logits;
}

static std::vector<int64_t> ids_of(const std::vector<std::pair<int64_t, double>>& candidates) {
   std::vector<int64_t> ids;
   for(const auto& candidate : candidates) {
      ids.push_back(candidate.first);
   }
   return ids;
}

static void test_settings() {
   const double nan = std::numeric_limits<double>::quiet_NaN();
   const double inf = std::numeric_limits<double>::infinity();
   CHECK(!check_sampling(SamplingSettings()), "the defaults are accepted");
   CHECK(!check_sampling(settings_of(2.5, 100, 0.0, 0.5)), "unusual values are accepted");
   CHECK(check_sampling(settings_of(-0.1, 0, 1.0, 1.0)), "a temperature below 0 is refused");
   CHECK(check_sampling(settings_of(nan, 0, 1.0, 1.0)), "a NaN temperature is refused");
   CHECK(check_sampling(settings_of(inf, 0, 1.0, 1.0)), "an infinite temperature is refused");
   CHECK(check_sampling(settings_of(1.0, -1, 1.0, 1.0)), "a top-k below 0 is refused");
   CHECK(check_sampling(settings_of(1.0, 0, 1.1, 1.0)), "a top-p above 1 is refused");
   CHECK(check_sampling(settings_of(1.0, 0, nan, 1.0)), "a NaN top-p is refused");
   CHECK(check_sampling(settings_of(1.0, 0, 1.0, 0.0)), "a penalty of 0 is refused");
   CHECK(check_sampling(settings_of(1.0, 0, 1.0, nan)), "a NaN penalty is refused");
}

static void test_penalty() {
   std::vector<float> logits = { 4.0f, -4.0f, 4.0f, -4.0f };
   penalize_repeats(logits, { 0, 1, 0, 0, -1, 99 }, 2.0);
   CHECK(logits[0] == 2.0f, "a positive score is divided, once");
   CHECK(logits[1] == -8.0f, "a negative score is multiplied");
   CHECK(logits[2] == 4.0f && logits[3] == -4.0f, "a token not written keeps its score");
   penalize_repeats(logits, { 2 }, 1.0);
   CHECK(logits[2] == 4.0f, "a penalty of 1 changes nothing");
}

static void test_candidates() {
   const std::vector<float> logits = logits_of({ 0.1, 0.4, 0.2, 0.3 });
   auto all = candidate_tokens(logits, settings_of(1.0, 0, 1.0, 1.0));
   CHECK(ids_of(all) == std::vector<int64_t>({ 0, 1, 2, 3 }), "without limits every token, in id order");
   CHECK(all.size() == 4 && std::fabs(all[1].second - 0.4) < 1e-6, "with its softmax probability");

   auto two = candidate_tokens(logits, settings_of(1.0, 2, 1.0, 1.0));
   CHECK(ids_of(two) == std::vector<int64_t>({ 1, 3 }), "top-k keeps the k largest");
   CHECK(two.size() == 2 && std::fabs(two[0].second - 4.0 / 7.0) < 1e-6, "renormalized");
   CHECK(candidate_tokens(logits, settings_of(1.0, 9, 1.0, 1.0)).size() == 4, "a top-k past the vocabulary");
   CHECK(ids_of(candidate_tokens({ 1.0f, 2.0f, 2.0f, 2.0f }, settings_of(1.0, 2, 1.0, 1.0))) ==
         std::vector<int64_t>({ 1, 2 }), "no more than k: of equal scores at the cut, the lowest ids");
   CHECK(ids_of(candidate_tokens({ 5.0f, 5.0f, 1.0f }, settings_of(1.0, 1, 1.0, 1.0))) ==
         std::vector<int64_t>({ 0 }), "top-k 1 is the greedy token, also in a tie");
   CHECK(ids_of(candidate_tokens({ 3.0f, 1.0f, 3.0f, 4.0f }, settings_of(1.0, 2, 1.0, 1.0))) ==
         std::vector<int64_t>({ 0, 3 }), "the larger first, then the lowest id of the tied");

   // the running sum from the largest is 0.4, 0.7, 0.9: 0.6 needs two tokens
   CHECK(ids_of(candidate_tokens(logits, settings_of(1.0, 0, 0.6, 1.0))) == std::vector<int64_t>({ 1, 3 }),
         "top-p keeps the likeliest that reach p");
   CHECK(ids_of(candidate_tokens(logits, settings_of(1.0, 0, 0.75, 1.0))) == std::vector<int64_t>({ 1, 2, 3 }),
         "and the one that crosses it");
   CHECK(ids_of(candidate_tokens(logits, settings_of(1.0, 0, 0.0, 1.0))) == std::vector<int64_t>({ 1 }),
         "top-p 0 keeps one");
   // top-p is of what top-k left: 4/7 and 3/7
   CHECK(ids_of(candidate_tokens(logits, settings_of(1.0, 2, 0.5, 1.0))) == std::vector<int64_t>({ 1 }),
         "top-p after top-k");

   auto cold = candidate_tokens(logits, settings_of(0.5, 0, 1.0, 1.0));
   CHECK(cold.size() == 4 && std::fabs(cold[1].second - 0.16 / 0.30) < 1e-6, "the temperature divides the logits");

   const float inf = std::numeric_limits<float>::infinity();
   const float nan = std::numeric_limits<float>::quiet_NaN();
   CHECK(ids_of(candidate_tokens({ nan, 1.0f, -inf, 1.0f }, settings_of(1.0, 0, 1.0, 1.0))) ==
         std::vector<int64_t>({ 1, 3 }), "a NaN and a -inf are never candidates");
   auto certain = candidate_tokens({ 1.0f, inf, 2.0f }, settings_of(1.0, 2, 0.9, 1.0));
   CHECK(certain.size() == 1 && certain[0].first == 1 && near_to(certain[0].second, 1.0), "an infinite logit");
   CHECK(candidate_tokens({ nan, -inf }, settings_of(1.0, 0, 1.0, 1.0)).empty(), "no number, no candidate");
   CHECK(candidate_tokens({}, settings_of(1.0, 0, 1.0, 1.0)).empty(), "no logit, no candidate");
   // large logits must not overflow
   auto big = candidate_tokens({ 30000.0f, 30000.0f }, settings_of(0.01, 0, 1.0, 1.0));
   CHECK(big.size() == 2 && near_to(big[0].second, 0.5), "large logits");
}

static void test_choice() {
   const float nan = std::numeric_limits<float>::quiet_NaN();
   const float inf = std::numeric_limits<float>::infinity();
   std::mt19937_64 random(1);

   std::vector<float> logits = { 1.0f, 5.0f, 5.0f, 2.0f };
   CHECK(choose_token(logits, {}, settings_of(0.0, 0, 1.0, 1.0), random) == 1, "greedy takes the first largest");
   logits = { nan, -inf, -3.0f, -2.0f };
   CHECK(choose_token(logits, {}, settings_of(0.0, 0, 1.0, 1.0), random) == 3, "greedy passes over NaN");
   logits = { nan, -inf };
   CHECK(choose_token(logits, {}, settings_of(0.0, 0, 1.0, 1.0), random) == -1, "greedy with no number");
   logits = { nan, -inf };
   CHECK(choose_token(logits, {}, settings_of(1.0, 0, 1.0, 1.0), random) == -1, "a draw with no number");
   logits = { 10.0f, 9.0f };
   CHECK(choose_token(logits, { 0 }, settings_of(0.0, 0, 1.0, 1.5), random) == 1, "the penalty comes first");

   // the generator of the draws is the standard's, so these are the same everywhere
   std::mt19937_64 standard;
   standard.discard(9999);
   CHECK(standard() == 9981545732273789042ULL, "std::mt19937_64 is the standard's");

   const SamplingSettings two = settings_of(1.0, 2, 1.0, 1.0);
   std::mt19937_64 first(1);
   std::string drawn;
   for(int i = 0; i < 40; ++i) {
      std::vector<float> row = { 10.0f, 9.0f, -5.0f };
      drawn += choose_token(row, {}, two, first) == 0 ? 'x' : 'y';
   }
   CHECK(drawn == "xxxxxyxxxxxxyxxxxyxxxyxxxxxxxxyxxxxxyxxx", "a seed gives these draws");

   // the draws follow the probabilities
   std::mt19937_64 many(7);
   int counts[4] = { 0, 0, 0, 0 };
   const int draws = 200000;
   for(int i = 0; i < draws; ++i) {
      std::vector<float> row = logits_of({ 0.1, 0.4, 0.2, 0.3 });
      const int64_t token = choose_token(row, {}, settings_of(1.0, 0, 1.0, 1.0), many);
      CHECK(token >= 0 && token < 4, "a draw in range");
      if(token >= 0 && token < 4) {
         ++counts[token];
      }
   }
   CHECK(std::fabs(counts[0] / (double)draws - 0.1) < 0.01 && std::fabs(counts[1] / (double)draws - 0.4) < 0.01 &&
         std::fabs(counts[2] / (double)draws - 0.2) < 0.01 && std::fabs(counts[3] / (double)draws - 0.3) < 0.01,
         "the draws follow the probabilities");
}

int main() {
   test_settings();
   test_penalty();
   test_candidates();
   test_choice();
   // greedy (temperature 0) returns the argmax
   {
      const float logits[] = {0.1f, 0.2f, 5.0f, 0.3f, -1.0f};
      CHECK(sample_token(logits, 5, 0.0) == 2, "greedy picks the max index");
   }

   // greedy ties resolve to the first max (std::max_element semantics)
   {
      const float logits[] = {2.0f, 2.0f, 1.0f};
      CHECK(sample_token(logits, 3, 0.0) == 0, "greedy tie -> first");
   }

   // a single-element vocabulary always yields index 0
   {
      const float one[] = {42.0f};
      CHECK(sample_token(one, 1, 0.0) == 0, "single element greedy");
      CHECK(sample_token(one, 1, 1.0) == 0, "single element sampled");
   }

   // empty / null / non-positive vocab must not read past the buffer
   {
      const float logits[] = {1.0f};
      CHECK(sample_token(logits, 0, 1.0) == 0, "vocab 0 -> token 0");
      CHECK(sample_token(logits, -5, 1.0) == 0, "negative vocab -> token 0");
      CHECK(sample_token(nullptr, 10, 1.0) == 0, "null logits -> token 0");
   }

   // a degenerate distribution (all -inf) falls back to greedy rather than
   // dividing by a zero sum
   {
      const float neg_inf = -std::numeric_limits<float>::infinity();
      const float logits[] = {neg_inf, neg_inf, neg_inf};
      const int64_t t = sample_token(logits, 3, 1.0);
      CHECK(t >= 0 && t < 3, "all -inf sampling stays in range");
   }

   // temperature sampling stays within [0, vocab) over many draws, and a
   // spiked distribution almost always returns the spike
   {
      float logits[64];
      for(int i = 0; i < 64; ++i) { logits[i] = 0.0f; }
      logits[40] = 50.0f;   // overwhelmingly likely
      int spike = 0;
      for(int i = 0; i < 2000; ++i) {
         const int64_t t = sample_token(logits, 64, 1.0);
         CHECK(t >= 0 && t < 64, "sampled token in range");
         if(t == 40) { ++spike; }
      }
      CHECK(spike > 1900, "a sharply spiked softmax almost always hits the spike");
   }

   if(failures == 0) {
      std::printf("ALL phi3 sampling tests passed\n");
      return 0;
   }
   std::printf("%d check(s) failed\n", failures);
   return 1;
}
