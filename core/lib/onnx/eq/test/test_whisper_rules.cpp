/***************************************************************************
 * Unit tests for whisper_rules.h: the suppressed tokens and timestamp rules
 * of a Whisper decoder. Pure logic, no ONNX Runtime or model needed.
 * Build+run:
 *   c++ -std=c++23 -Wall -Wextra test_whisper_rules.cpp -o t && ./t
 *
 * whisper_goldens.h holds what Hugging Face's own logits processors suppress
 * for 400 cases, and for 300 more where the timestamps are level with the
 * text in 32 bit floats (gen_goldens.py writes it); the tests before it are worked
 * out by hand from the rules as the Whisper paper and transformers state
 * them.
 *
 * Copyright (c) 2026, Randy Hollines
 ***************************************************************************/

#include "../whisper_rules.h"
#include "whisper_goldens.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

using namespace whisper_rules;

static int failures = 0;
#define CHECK(cond, msg) do { if(!(cond)) { std::printf("FAIL: %s\n", msg); ++failures; } } while(0)

// a small model: text 0..9, the end 10, <|notimestamps|> 12, timestamps 13..19
static const int64_t END = 10;
static const int64_t NO_TIMESTAMPS = 12;
static const size_t VOCABULARY = 20;

static Rules rules_of(bool timestamps, int64_t max_initial = -1) {
   Rules rules;
   rules.eos = END;
   rules.no_timestamps = NO_TIMESTAMPS;
   rules.max_initial_timestamp = max_initial;
   rules.timestamps = timestamps;
   return rules;
}

// the same whole numbers as gen_goldens.py's lcg
static std::vector<int64_t> lcg(uint32_t seed, size_t count) {
   std::vector<int64_t> values(count);
   uint32_t state = seed;
   for(size_t i = 0; i < count; ++i) {
      state = (state * 1103515245u + 12345u) & 0x7fffffffu;
      values[i] = (int64_t)((state >> 8) & 0xffff) - 32768;
   }
   return values;
}

// 'x' for each token whose score is minus infinity
static std::string mask_of(const std::vector<float>& scores) {
   std::string mask;
   for(const float score : scores) {
      mask += (std::isinf(score) && score < 0.0f) ? 'x' : '.';
   }
   return mask;
}

// the mask after the rules, from flat scores with `likely` ahead of the rest
static std::string after(const Rules& rules, const std::vector<int64_t>& ids, size_t prompt, int64_t likely = 0) {
   std::vector<float> scores(VOCABULARY, 0.0f);
   scores[likely] = 20.0f;   // well ahead of the seven timestamps together
   apply(rules, ids.data(), ids.size(), prompt, scores.data(), scores.size());
   return mask_of(scores);
}

static void test_suppress() {
   Rules rules = rules_of(false);
   rules.suppress = { 1, 3, 19 };
   rules.begin_suppress = { 0, END };
   //                                              0123456789e.n0123456
   CHECK(after(rules, { 11 }, 1) ==               "xx.x......x........x", "the first token: both lists");
   CHECK(after(rules, { 11, 5 }, 1) ==            ".x.x...............x", "later tokens: the suppressed list only");
   CHECK(after(rules, { 11 }, 2) ==               ".x.x...............x", "before the prompt is whole: not the first token");
   CHECK(after(rules, { 11, 11, 11 }, 3) ==       "xx.x......x........x", "the first token follows the whole prompt");

   // ids outside the vocabulary are passed over, not written
   rules.suppress = { -1, 20, 1000000, 2 };
   rules.begin_suppress = { -5, 99 };
   CHECK(after(rules, { 11 }, 1) ==               "..x.................", "ids outside the vocabulary are ignored");

   std::vector<float> scores = { 1.0f, 2.0f, 3.0f };
   rules = rules_of(false);
   rules.suppress = { 1 };
   apply(rules, nullptr, 0, 0, scores.data(), scores.size());
   CHECK(scores[0] == 1.0f && scores[2] == 3.0f, "a score that is not suppressed is not changed");
   apply(rules, nullptr, 0, 0, nullptr, 3);
   apply(rules, nullptr, 2, 0, scores.data(), scores.size());
   apply(rules, nullptr, 0, 0, scores.data(), 0);
   CHECK(scores[0] == 1.0f, "no scores, no ids or no vocabulary: nothing is done");
}

static void test_timestamps() {
   const Rules rules = rules_of(true);
   //                                              0123456789e.n0123456
   CHECK(after(rules, { 11 }, 1, 13) ==           "xxxxxxxxxxxxx.......", "the first token is a timestamp");
   CHECK(after(rules_of(true, 2), { 11 }, 1, 13) == "xxxxxxxxxxxxx...xxxx", "no later than the largest first timestamp");
   CHECK(after(rules_of(true, 0), { 11 }, 1, 13) == "xxxxxxxxxxxxx.xxxxxx", "which may be the first one only");
   CHECK(after(rules, { 11, 13 }, 1) ==           "............xxxxxxxx", "after an opening timestamp: text or the end");
   CHECK(after(rules, { 11, 13, 4 }, 1) ==        "............xx......", "after text: anything, timestamps above the opening one");
   CHECK(after(rules, { 11, 13, 4, 15 }, 1, END) == "xxxxxxxxxx..xxx.....", "after a closing timestamp: a timestamp or the end, not below it");
   CHECK(after(rules, { 11, 13, 4, 15 }, 1, 16) == "xxxxxxxxxxxxxxx.....", "and a timestamp alone when one is likeliest");
   CHECK(after(rules, { 11, 13, 4, 15, 15 }, 1) == "............xxxxxxxx", "after a pair of timestamps: text");
   CHECK(after(rules, { 11, 13, 4, 15, 15, 2 }, 1) == "............xxxx....", "timestamps do not go back");
   CHECK(after(rules, { 11, 13, 4, 19, 19, 2 }, 1) == "............xxxxxxxx", "after the last timestamp no timestamp is left");
   CHECK(after(rules, { 11, 3 }, 1) ==            "............x.......", "<|notimestamps|> is never generated");
   CHECK(after(rules_of(true, 2), { 11, 13, 4 }, 1) == "............xx......", "the first-token limit is for the first token");

   // only what follows the prompt counts: a timestamp in the prompt is not generated text
   CHECK(after(rules, { 11, 16, 16 }, 3, 13) ==   "xxxxxxxxxxxxx.......", "a prompt's own timestamps are not counted");
   CHECK(after(rules, { 11, 16 }, 3) ==           "............x.......", "a prompt that is not whole: no first-token rule yet");

   CHECK(after(rules_of(false), { 11, 13 }, 1) == "....................", "without timestamps none of this applies");
}

static void test_timestamp_weight() {
   const Rules rules = rules_of(true);
   // text 0 at 1.0; seven timestamps at s each weigh s + log(7) together, and log(7) is 1.9459
   std::vector<float> scores(VOCABULARY, -50.0f);
   scores[0] = 1.0f;
   for(size_t token = 13; token < VOCABULARY; ++token) {
      scores[token] = -0.94f;
   }
   const std::vector<int64_t> ids = { 11, 13, 4 };
   std::vector<float> heavier = scores;
   apply(rules, ids.data(), ids.size(), 1, heavier.data(), heavier.size());
   // 13 is below the last timestamp + 1, so six are left: -0.94 + log(6) = 0.85, below 1
   CHECK(mask_of(heavier) == "............xx......", "six timestamps at 0.85 together do not outweigh text at 1");

   for(size_t token = 13; token < VOCABULARY; ++token) {
      scores[token] = -0.70f;   // -0.70 + log(6) = 1.09
   }
   heavier = scores;
   apply(rules, ids.data(), ids.size(), 1, heavier.data(), heavier.size());
   CHECK(mask_of(heavier) == "xxxxxxxxxxxxxx......", "at 1.09 together they do: the next token is a timestamp");

   // each one is still below the text, so without the rule the text would have been chosen
   CHECK(scores[14] < scores[0], "though no single timestamp is ahead of the text");

   // scores that are not numbers change nothing more
   std::vector<float> broken = scores;
   broken[5] = std::numeric_limits<float>::quiet_NaN();
   apply(rules, ids.data(), ids.size(), 1, broken.data(), broken.size());
   CHECK(mask_of(broken) == "............xx......" && std::isnan(broken[5]), "a score that is not a number stops the weighing");
   std::vector<float> none(VOCABULARY, -std::numeric_limits<float>::infinity());
   apply(rules, ids.data(), ids.size(), 1, none.data(), none.size());
   CHECK(mask_of(none) == "xxxxxxxxxxxxxxxxxxxx", "scores all minus infinity stay so");
}

static void test_check() {
   std::string error;
   Rules rules = rules_of(true, 5);
   rules.suppress = { 0, 19 };
   rules.begin_suppress = { END };
   CHECK(check(rules, VOCABULARY, error), "values inside the vocabulary are accepted");
   CHECK(check(rules_of(false), VOCABULARY, error), "so are rules without timestamps");
   CHECK(!check(rules, 0, error) && !error.empty(), "no vocabulary is refused");

   Rules bad = rules;
   bad.suppress = { 20 };
   CHECK(!check(bad, VOCABULARY, error) && error.find("20") != std::string::npos, "a suppressed token past the vocabulary");
   bad = rules;
   bad.begin_suppress = { -1 };
   CHECK(!check(bad, VOCABULARY, error), "a negative suppressed token");
   bad = rules;
   bad.eos = 20;
   CHECK(!check(bad, VOCABULARY, error), "an end token past the vocabulary");
   bad = rules;
   bad.eos = -1;
   CHECK(!check(bad, VOCABULARY, error), "no end token");
   bad = rules;
   bad.no_timestamps = -1;
   CHECK(!check(bad, VOCABULARY, error), "timestamps asked for without a no-timestamps token");
   bad.no_timestamps = 19;
   CHECK(!check(bad, VOCABULARY, error), "a no-timestamps token with no timestamp after it");
   bad = rules;
   bad.eos = 14;
   CHECK(!check(bad, VOCABULARY, error), "an end token among the timestamps");
   bad = rules;
   // a first timestamp limit past the last timestamp is no limit: transformers' slice of
   // what to suppress is empty, and so is what apply suppresses
   bad.max_initial_timestamp = 6;
   CHECK(check(bad, VOCABULARY, error), "a limit that is the last timestamp");
   for(const int64_t limit : { (int64_t)7, (int64_t)50, std::numeric_limits<int64_t>::max() }) {
      bad.max_initial_timestamp = limit;
      CHECK(check(bad, VOCABULARY, error), "a first timestamp limit past the last timestamp is accepted");
      std::vector<float> first(VOCABULARY, 0.0f);
      const int64_t prompt[] = { 11 };
      apply(bad, prompt, 1, 1, first.data(), first.size());
      bool open = true;
      for(int token = 0; token < (int)VOCABULARY; ++token) {
         open = open && (first[token] == 0.0f) == (token > NO_TIMESTAMPS && token != 19);   // 19 is suppressed by name
      }
      CHECK(open, "and leaves every timestamp that is not suppressed open to the first token");
   }
   bad.timestamps = false;
   bad.no_timestamps = -1;
   bad.max_initial_timestamp = 1000;
   CHECK(check(bad, VOCABULARY, error), "without timestamps their values are not looked at");

   // values check() would refuse still write nothing outside the scores
   Rules wild = rules_of(true, 1000000);
   wild.eos = 1000000;
   wild.no_timestamps = 1000000;
   std::vector<float> scores(VOCABULARY, 0.0f);
   const std::vector<int64_t> ids = { 11, 1000001, 3, 1000002 };
   apply(wild, ids.data(), ids.size(), 1, scores.data(), scores.size());
   wild.no_timestamps = std::numeric_limits<int64_t>::max() - 1;
   apply(wild, ids.data(), ids.size(), 4, scores.data(), scores.size());
   CHECK(scores == std::vector<float>(VOCABULARY, 0.0f), "timestamp tokens past the vocabulary suppress nothing in it");

   // the largest and smallest values there are, in every field and id: no sum of them is
   // taken that a 64 bit integer does not hold (the undefined-behaviour sanitizer's part)
   const int64_t most = std::numeric_limits<int64_t>::max(), least = std::numeric_limits<int64_t>::min();
   const std::vector<int64_t> extreme_ids = { 11, most, 3, most, least, most };
   for(const int64_t no_timestamps : { most, most - 1, (int64_t)12, (int64_t)0 }) {
      for(const int64_t max_initial : { most, most - 1, (int64_t)3, (int64_t)-1, least }) {
         for(const int64_t eos : { most, least, END }) {
            for(const size_t prompt : { (size_t)1, (size_t)6, (size_t)2 }) {
               wild = rules_of(true, max_initial);
               wild.no_timestamps = no_timestamps;
               wild.eos = eos;
               wild.suppress = { most, least };
               wild.begin_suppress = { least, most };
               scores.assign(VOCABULARY, 0.0f);
               scores[0] = 50.0f;
               apply(wild, extreme_ids.data(), extreme_ids.size(), prompt, scores.data(), scores.size());
               if(no_timestamps >= (int64_t)VOCABULARY) {
                  CHECK(scores[0] == 50.0f && scores[1] == 0.0f && scores[19] == 0.0f, "nothing in the vocabulary is a timestamp");
               }
            }
         }
      }
   }
   Rules largest = rules_of(true);
   largest.no_timestamps = most;
   CHECK(timestamp_begin(largest) == most && !is_timestamp(largest, most), "past the largest id there is no timestamp");
   CHECK(std::isfinite(timestamp_seconds(largest, least)) && std::isfinite(timestamp_seconds(rules_of(true), most)),
         "and a time is a number whatever the token");
}

static void test_helpers() {
   const Rules rules = rules_of(true);
   CHECK(timestamp_begin(rules) == 13, "the first timestamp follows <|notimestamps|>");
   CHECK(!is_timestamp(rules, 12) && is_timestamp(rules, 13) && is_timestamp(rules, 19), "what a timestamp is");
   CHECK(!is_timestamp(Rules(), 5), "a model without the token has none");
   CHECK(timestamp_seconds(rules, 13) == 0.0, "<|0.00|>");
   CHECK(std::fabs(timestamp_seconds(rules, 13 + 1500) - 30.0) < 1e-9, "<|30.00|> is 1500 steps of 20 ms");

   const std::vector<float> scores = { 0.0f, (float)std::log(3.0), -std::numeric_limits<float>::infinity() };
   CHECK(std::fabs(token_probability(scores.data(), 3, 1) - 0.75) < 1e-6, "softmax of 0 and log 3 is 1/4 and 3/4");
   CHECK(std::fabs(token_probability(scores.data(), 3, 0) - 0.25) < 1e-6, "and 1/4");
   CHECK(token_probability(scores.data(), 3, 2) == 0.0, "a suppressed token has no probability");
   CHECK(token_probability(scores.data(), 3, 3) == 0.0 && token_probability(scores.data(), 3, -1) == 0.0,
         "a token outside the vocabulary has none");
   const std::vector<float> large = { 1000.0f, 1000.0f };
   CHECK(std::fabs(token_probability(large.data(), 2, 0) - 0.5) < 1e-9, "large scores do not overflow");
   const std::vector<float> broken = { 1.0f, std::numeric_limits<float>::quiet_NaN() };
   CHECK(token_probability(broken.data(), 2, 0) == 0.0, "scores that are not numbers give 0");
}

// what transformers' processors suppress, case by case
static void test_goldens() {
   int wrong = 0;
   size_t cases = 0;
   for(const RuleGolden& golden : RULE_GOLDENS) {
      ++cases;
      Rules rules;
      rules.eos = RULE_END;
      rules.no_timestamps = RULE_NO_TIMESTAMPS;
      rules.max_initial_timestamp = golden.max_initial_timestamp;
      rules.timestamps = golden.timestamps;
      for(size_t i = 0; golden.suppress[i] >= 0; ++i) {
         rules.suppress.push_back(golden.suppress[i]);
      }
      for(size_t i = 0; golden.begin_suppress[i] >= 0; ++i) {
         rules.begin_suppress.push_back(golden.begin_suppress[i]);
      }
      std::vector<int64_t> ids;
      for(size_t i = 0; golden.ids[i] >= 0; ++i) {
         ids.push_back(golden.ids[i]);
      }

      // gen_goldens.py's rule_scores
      const uint32_t index = (uint32_t)(&golden - RULE_GOLDENS);
      const std::vector<int64_t> drawn = lcg(1000 + index, RULE_VOCABULARY);
      std::vector<float> scores(RULE_VOCABULARY);
      for(int token = 0; token < RULE_VOCABULARY; ++token) {
         double score = (double)((drawn[token] % 2001 + 2001) % 2001 - 1000) / 100.0;
         if(golden.style == 1 && token > RULE_NO_TIMESTAMPS) {
            score += 6.0;
         }
         else if(golden.style == 2 && token == (int)(index * 7 % RULE_END)) {
            score += 25.0;
         }
         else if(golden.style == 3 && token > RULE_NO_TIMESTAMPS) {
            score -= 30.0;
         }
         scores[token] = (float)score;
      }
      const std::vector<float> before = scores;

      std::string error;
      if(!check(rules, RULE_VOCABULARY, error)) {
         ++wrong;
         continue;
      }
      apply(rules, ids.data(), ids.size(), (size_t)golden.prompt, scores.data(), scores.size());
      bool same = mask_of(scores) == golden.mask;
      for(int token = 0; token < RULE_VOCABULARY; ++token) {
         same = same && (golden.mask[token] == 'x' || scores[token] == before[token]);
      }
      if(!same) {
         std::printf("  case %u: %s, expected\n           %s\n", index, mask_of(scores).c_str(), golden.mask);
         ++wrong;
      }
   }
   CHECK(cases == 400, "all of transformers' cases are there");
   CHECK(wrong == 0, "each case suppresses what transformers' processors suppress");
}

// Where the timestamps together are level with the likeliest text: transformers compares
// 32 bit log probabilities, and a difference that exact arithmetic has can round away.
static void test_ties() {
   // by hand: two timestamps at 0 weigh log(2) = 0.69314718; text one step of a float below
   // that is behind them in exact arithmetic, and level with them in 32 bit log
   // probabilities, where both come to -0.6931472. Level is not ahead: the text stays.
   Rules rules;
   rules.eos = RULE_END;
   rules.no_timestamps = RULE_NO_TIMESTAMPS;
   rules.timestamps = true;
   const int64_t ids[] = { 31, 37, 5 };
   const float never = -std::numeric_limits<float>::infinity();
   std::vector<float> scores(RULE_VOCABULARY, never);
   scores[40] = scores[41] = 0.0f;
   scores[3] = 0.6931471228599548f;
   apply(rules, ids, 3, 1, scores.data(), scores.size());
   CHECK(scores[3] == 0.6931471228599548f, "text one step below the timestamps' weight is level with it, and stays");

   int wrong = 0, kept = 0;
   size_t cases = 0;
   for(const RuleTie& tie : RULE_TIES) {
      ++cases;
      float level, text;
      std::memcpy(&level, &tie.level, sizeof(level));
      std::memcpy(&text, &tie.text, sizeof(text));
      std::vector<float> tied(RULE_VOCABULARY, never);
      for(int token = 0; token <= RULE_NO_TIMESTAMPS; ++token) {
         tied[token] = tie.filled ? -30.0f : never;
      }
      for(int bit = 0; bit < 10; ++bit) {
         if(tie.timestamps >> bit & 1) {
            tied[RULE_NO_TIMESTAMPS + 2 + bit] = level;
         }
      }
      tied[tie.text_token] = text;
      apply(rules, ids, 3, 1, tied.data(), tied.size());
      kept += tied[tie.text_token] == text ? 1 : 0;
      if(mask_of(tied) != tie.mask) {
         std::printf("  tie %zu: %s, expected\n          %s\n", cases - 1, mask_of(tied).c_str(), tie.mask);
         ++wrong;
      }
   }
   CHECK(cases == 300 && kept > 75 && kept < 225, "transformers' level cases are there, and go both ways");
   CHECK(wrong == 0, "each level case suppresses what transformers' processor suppresses");
}

// A real model's 1501 timestamps: one likely, 1500 far behind it, which decide together.
static void test_many_small_timestamps() {
   Rules rules;
   rules.eos = MASS_END;
   rules.no_timestamps = MASS_NO_TIMESTAMPS;
   rules.timestamps = true;
   const int64_t ids[] = { 257, 5 };
   const float never = -std::numeric_limits<float>::infinity();
   const int begin = MASS_NO_TIMESTAMPS + 1;

   // By hand: <|0.00|> at 0 and 1500 timestamps at -17.5, each e^-17.5 = 2.5e-8 of the
   // first: below half a step of a float at 1, so added one after another in 32 bit floats
   // each is lost and the timestamps weigh log(1) = 0. Together they are 3.76e-5, and the
   // timestamps weigh log(1.0000376) = 3.76e-5: ahead of text at 2e-5, which is suppressed.
   std::vector<float> scores(MASS_VOCABULARY, never);
   scores[begin] = 0.0f;
   for(int token = begin + 1; token < MASS_VOCABULARY; ++token) {
      scores[token] = -17.5f;
   }
   scores[5] = 0.00002f;
   apply(rules, ids, 2, 1, scores.data(), scores.size());
   CHECK(scores[5] == never, "1500 timestamps too small to count one by one outweigh the text together");
   // and text ahead of all of them stays
   scores[5] = 0.00005f;
   apply(rules, ids, 2, 1, scores.data(), scores.size());
   CHECK(scores[5] == 0.00005f, "text ahead of all of them together stays");

   int wrong = 0, ahead = 0;
   size_t cases = 0;
   for(const RuleMass& mass : RULE_MASSES) {
      ++cases;
      float low, text;
      std::memcpy(&low, &mass.low, sizeof(low));
      std::memcpy(&text, &mass.text, sizeof(text));
      scores.assign(MASS_VOCABULARY, never);
      for(int token = 0; token < begin; ++token) {
         scores[token] = mass.filled ? -25.0f : never;
      }
      scores[begin] = 0.0f;
      for(int token = begin + 1; token < MASS_VOCABULARY; ++token) {
         scores[token] = low;
      }
      scores[mass.text_token] = text;
      apply(rules, ids, 2, 1, scores.data(), scores.size());
      const bool suppressed = scores[mass.text_token] == never;
      ahead += mass.ahead ? 1 : 0;
      if(suppressed != mass.ahead) {
         std::printf("  mass %zu: text %s, and transformers' is %s\n", cases - 1, suppressed ? "suppressed" : "kept",
                     mass.ahead ? "suppressed" : "kept");
         ++wrong;
      }
   }
   CHECK(cases == 150 && ahead > 37 && ahead < 113, "transformers' cases are there, and go both ways");
   CHECK(wrong == 0, "each suppresses the text exactly when transformers' processor does");
}

int main() {
   test_suppress();
   test_timestamps();
   test_timestamp_weight();
   test_check();
   test_helpers();
   test_goldens();
   test_ties();
   test_many_small_timestamps();

   if(failures == 0) {
      std::printf("OK: all whisper rules tests passed\n");
      return 0;
   }
   std::printf("%d test(s) FAILED\n", failures);
   return 1;
}
