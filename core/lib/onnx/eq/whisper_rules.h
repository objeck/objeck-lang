/***************************************************************************
 * The rules a Whisper decoder's scores pass through before the next token is
 * chosen: suppressed tokens and the timestamp grammar.
 *
 * Deliberately free of any VM or ONNX Runtime dependency so it can be unit
 * tested in isolation (see test/test_whisper_rules.cpp), as phi3_sampling.h
 * is. Nothing here knows a token id: each one comes from the model folder's
 * generation_config.json.
 *
 * The rules and their order are those of Hugging Face's transformers, which
 * ONNX Runtime's Whisper pipelines (Optimum) run unchanged:
 *   1. SuppressTokensAtBeginLogitsProcessor  begin_suppress_tokens, for the
 *                                            first token generated
 *   2. SuppressTokensLogitsProcessor         suppress_tokens, always
 *   3. WhisperTimeStampLogitsProcessor       when timestamps are asked for
 * A suppressed token's score becomes minus infinity, so a greedy choice, a
 * softmax or a log probability taken afterwards sees what theirs sees.
 *
 * Copyright (c) 2026, Randy Hollines
 * All rights reserved.
 ***************************************************************************/

#ifndef __WHISPER_RULES_H__
#define __WHISPER_RULES_H__

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace whisper_rules {

const double SECONDS_A_TIMESTAMP = 0.02;   // one timestamp token is one frame the encoder gives

//
// What generation_config.json says, and what was asked for.
//
struct Rules {
   std::vector<int64_t> suppress;         // suppress_tokens
   std::vector<int64_t> begin_suppress;   // begin_suppress_tokens
   int64_t eos = -1;                      // eos_token_id
   int64_t no_timestamps = -1;            // no_timestamps_token_id; the timestamps are every id above it
   int64_t max_initial_timestamp = -1;    // max_initial_timestamp_index; below 0: no limit
   bool timestamps = false;               // return_timestamps: apply the timestamp rules
};

//
// Refuses values the rules cannot be applied with, for a model of `vocabulary` tokens.
// transformers would index out of range, or silently suppress nothing.
//
inline bool check(const Rules& rules, int64_t vocabulary, std::string& error) {
   if(vocabulary < 1) {
      error = "The model has no vocabulary";
      return false;
   }
   for(const std::vector<int64_t>* list : { &rules.suppress, &rules.begin_suppress }) {
      for(const int64_t token : *list) {
         if(token < 0 || token >= vocabulary) {
            error = "A suppressed token, " + std::to_string(token) + ", is outside the model's vocabulary of " +
                    std::to_string(vocabulary);
            return false;
         }
      }
   }
   if(rules.eos < 0 || rules.eos >= vocabulary) {
      error = "The end token, " + std::to_string(rules.eos) + ", is outside the model's vocabulary of " +
              std::to_string(vocabulary);
      return false;
   }
   if(rules.timestamps) {
      if(rules.no_timestamps < 0 || rules.no_timestamps >= vocabulary - 1) {
         error = "The model has no timestamp tokens: its no-timestamps token is " +
                 std::to_string(rules.no_timestamps) + " of " + std::to_string(vocabulary);
         return false;
      }
      if(rules.eos > rules.no_timestamps) {
         error = "The end token, " + std::to_string(rules.eos) + ", is among the timestamp tokens";
         return false;
      }
      if(rules.max_initial_timestamp >= vocabulary - rules.no_timestamps - 1) {
         error = "The largest first timestamp, " + std::to_string(rules.max_initial_timestamp) +
                 ", is past the model's last timestamp token";
         return false;
      }
   }
   return true;
}

// the first timestamp token, <|0.00|>
inline int64_t timestamp_begin(const Rules& rules) {
   return rules.no_timestamps + 1;
}

inline bool is_timestamp(const Rules& rules, int64_t token) {
   return rules.no_timestamps >= 0 && token > rules.no_timestamps;
}

// the time a timestamp token says, from the start of its 30 second window
inline double timestamp_seconds(const Rules& rules, int64_t token) {
   return (double)(token - timestamp_begin(rules)) * SECONDS_A_TIMESTAMP;
}

inline void suppress_range(float* scores, size_t vocabulary, int64_t from, int64_t to) {
   const float never = -std::numeric_limits<float>::infinity();
   const int64_t end = std::min<int64_t>(to, (int64_t)vocabulary);
   for(int64_t token = std::max<int64_t>(from, 0); token < end; ++token) {
      scores[token] = never;
   }
}

//
// WhisperTimeStampLogitsProcessor. `generated` holds the tokens after the prompt, and
// `first` says that the prompt has just ended: the next token is the first generated.
//
//   - <|notimestamps|> is never generated
//   - after a timestamp that follows a timestamp (or begins the text): no timestamp
//   - after a timestamp that follows text: no text, so the next is a timestamp or the end
//   - a timestamp is never below the last one, and above it unless it closes a segment
//   - the first token is a timestamp, no later than max_initial_timestamp
//   - when the timestamps together are likelier than the likeliest other token, the next
//     token is a timestamp
//
inline void apply_timestamp_rules(const Rules& rules, const int64_t* generated, size_t count, bool first,
                                  float* scores, size_t vocabulary) {
   const int64_t all = (int64_t)vocabulary;
   const int64_t begin = std::min<int64_t>(std::max<int64_t>(timestamp_begin(rules), 0), all);
   suppress_range(scores, vocabulary, rules.no_timestamps, rules.no_timestamps + 1);

   const bool last_was_timestamp = count >= 1 && generated[count - 1] >= begin;
   const bool penultimate_was_timestamp = count < 2 || generated[count - 2] >= begin;
   if(last_was_timestamp) {
      if(penultimate_was_timestamp) {
         suppress_range(scores, vocabulary, begin, all);
      }
      else {
         suppress_range(scores, vocabulary, 0, rules.eos);
      }
   }

   for(size_t i = count; i > 0; --i) {
      if(generated[i - 1] >= begin) {
         // the last timestamp may be said again only to close a segment
         const int64_t last = std::min<int64_t>(generated[i - 1], all);
         suppress_range(scores, vocabulary, begin, last_was_timestamp && !penultimate_was_timestamp ? last : last + 1);
         break;
      }
   }

   if(first) {
      suppress_range(scores, vocabulary, 0, begin);
      if(rules.max_initial_timestamp >= 0) {
         suppress_range(scores, vocabulary, begin + rules.max_initial_timestamp + 1, all);
      }
   }

   // log(sum of the timestamps' probabilities) against the largest other log probability.
   // In exact arithmetic the softmax's divisor is in both and the scores could be compared
   // themselves; transformers compares 32 bit log probabilities, where a small difference
   // rounds away and the two are level, and level is not ahead. A greedy choice turns on
   // that, so the same steps are taken here in 32 bit floats: log_softmax, then logsumexp
   // of the timestamps. Scores that are not numbers change nothing, as a comparison with
   // one is false.
   const float nothing = -std::numeric_limits<float>::infinity();
   float largest_text = nothing, largest_time = nothing;
   for(int64_t token = 0; token < all; ++token) {
      const float score = scores[token];
      if(std::isnan(score) || score == std::numeric_limits<float>::infinity()) {
         return;
      }
      if(token < begin) {
         largest_text = std::max(largest_text, score);
      }
      else {
         largest_time = std::max(largest_time, score);
      }
   }
   if(begin >= all || largest_time == nothing) {
      return;
   }
   // log_softmax: x - largest - log(sum of exp(x - largest))
   const float largest = std::max(largest_text, largest_time);
   float sum = 0.0f;
   for(int64_t token = 0; token < all; ++token) {
      sum += std::exp(scores[token] - largest);
   }
   const float divisor = std::log(sum);
   const float text = largest_text - largest - divisor;
   // logsumexp of the timestamps' log probabilities: their largest + log(sum of exp(x - largest))
   const float time = largest_time - largest - divisor;
   float time_sum = 0.0f;
   for(int64_t token = begin; token < all; ++token) {
      time_sum += std::exp(scores[token] - largest - divisor - time);
   }
   if(std::log(time_sum) + time > text) {
      suppress_range(scores, vocabulary, 0, begin);
   }
}

//
// Applies every rule to the scores of the next token. `ids` is the whole decoder
// sequence, `prompt` the number of tokens it began with (transformers' begin_index):
// the start token, language, task, <|notimestamps|> and any previous text.
//
inline void apply(const Rules& rules, const int64_t* ids, size_t count, size_t prompt, float* scores,
                  size_t vocabulary) {
   if(!scores || vocabulary < 1 || (!ids && count > 0)) {
      return;
   }
   const float never = -std::numeric_limits<float>::infinity();
   if(count == prompt) {
      for(const int64_t token : rules.begin_suppress) {
         if(token >= 0 && (uint64_t)token < vocabulary) {
            scores[token] = never;
         }
      }
   }
   for(const int64_t token : rules.suppress) {
      if(token >= 0 && (uint64_t)token < vocabulary) {
         scores[token] = never;
      }
   }
   if(rules.timestamps && rules.no_timestamps >= 0) {
      // a sequence shorter than its prompt has generated nothing and is not at its first
      // token either: transformers compares the length with begin_index itself
      const size_t generated = count > prompt ? count - prompt : 0;
      apply_timestamp_rules(rules, generated ? ids + prompt : nullptr, generated, count == prompt, scores, vocabulary);
   }
}

//
// The probability softmax gives one token, for the no-speech probability: the scores of
// the start token's position, before any rule, and the <|nospeech|> token.
//
inline double token_probability(const float* scores, size_t vocabulary, int64_t token) {
   if(!scores || token < 0 || (uint64_t)token >= vocabulary) {
      return 0.0;
   }
   double largest = -std::numeric_limits<double>::infinity();
   for(size_t i = 0; i < vocabulary; ++i) {
      if(std::isnan(scores[i])) {
         return 0.0;
      }
      largest = std::max(largest, (double)scores[i]);
   }
   if(!std::isfinite(largest)) {
      return 0.0;
   }
   double sum = 0.0;
   for(size_t i = 0; i < vocabulary; ++i) {
      sum += std::exp((double)scores[i] - largest);
   }
   return std::exp((double)scores[token] - largest) / sum;
}

}  // namespace whisper_rules

#endif
