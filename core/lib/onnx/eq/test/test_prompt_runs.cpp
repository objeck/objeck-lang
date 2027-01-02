/***************************************************************************
 * Unit tests for prompt_runs.h: the runs a prompt is fed to a text decoder
 * in, and which decoders read a long prompt differently when it is fed in
 * pieces. Pure logic, no ONNX Runtime; the folders are written here.
 * Build+run:
 *   c++ -std=c++23 -Wall -Wextra test_prompt_runs.cpp -o t && ./t
 *
 * Copyright (c) 2027, Randy Hollines
 ***************************************************************************/

#include "../prompt_runs.h"

#include <cstdio>

namespace fs = std::filesystem;

static int failures = 0;
#define CHECK(cond, msg) do { if(!(cond)) { std::printf("FAIL: %s\n", msg); ++failures; } } while(0)

static void write(const fs::path& path, const std::string& bytes) {
   fs::create_directories(path.parent_path());
   std::ofstream(path, std::ios::binary | std::ios::trunc).write(bytes.data(), (std::streamsize)bytes.size());
}

static bool is(const PromptRule& rule, int64_t longer_than, bool whole, bool unknown) {
   return rule.longer_than == longer_than && rule.whole == whole && rule.unknown == unknown;
}

static bool gives(const std::string& text, int64_t longer_than, bool whole, bool unknown) {
   PromptRule rule;
   return prompt_runs::rule_of(text, rule) && is(rule, longer_than, whole, unknown);
}

static void test_configs() {
   CHECK(gives("{}", 0, false, false), "no rope setting");
   CHECK(gives("{\"rope_scaling\": null, \"original_max_position_embeddings\": 4096}", 0, false, false), "null");
   // Phi-3 Vision
   CHECK(gives("{\"max_position_embeddings\": 131072, \"original_max_position_embeddings\": 4096,\n"
               " \"rope_scaling\": {\"long_factor\": [1.05, 1.1], \"short_factor\": [1.0], \"type\": \"su\"}}",
               4096, false, false), "su");
   CHECK(gives("{\"rope_scaling\": {\"rope_type\": \"longrope\", \"original_max_position_embeddings\": 2048}}",
               2048, false, false), "longrope, its length beside the type");
   CHECK(gives("{\"max_position_embeddings\": 8192, \"rope_scaling\": {\"type\": \"dynamic\", \"factor\": 2.0}}",
               8192, true, false), "dynamic");
   CHECK(gives("{\"max_position_embeddings\": 131072, \"rope_scaling\": {\"type\": \"su\"}}", 0, false, true),
         "su with no length to go by");
   // these scale by what the config says, whatever the length
   CHECK(gives("{\"rope_scaling\": {\"rope_type\": \"llama3\", \"original_max_position_embeddings\": 8192}}",
               0, false, false), "llama3");
   CHECK(gives("{\"rope_scaling\": {\"type\": \"yarn\"}, \"original_max_position_embeddings\": 4096}",
               0, false, false), "yarn");
   CHECK(gives("{\"text_config\": {\"rope_scaling\": {\"type\": \"su\"}, \"original_max_position_embeddings\": 16}}",
               16, false, false), "a decoder's settings under text_config");
   CHECK(gives("\xEF\xBB\xBF{\"a\": \"}\\\"{\", \"b\": [{}, [], [1, 2]], \"c\": true}", 0, false, false),
         "a mark, quotes, braces and arrays");

   PromptRule rule;
   const char* bad[] = { "", "  ", "[1]", "4096", "{", "{\"a\"}", "{\"a\": }", "{\"a\": 1,}", "{\"a\": 1} x",
                         "{\"a\": \"open", "{\"a\" 1}" };
   for(const char* text : bad) {
      CHECK(!prompt_runs::rule_of(text, rule), text);
   }
   std::string deep = "{\"a\": ";
   for(int i = 0; i < 100; ++i) {
      deep += "[";
   }
   CHECK(!prompt_runs::rule_of(deep, rule), "nested past all reason");
}

static void test_folders(const fs::path& root) {
   const std::string su = "{\"original_max_position_embeddings\": 16, \"rope_scaling\": {\"type\": \"su\"}}";
   // a graph with one node, an "If"; and one with none
   const std::string with_if = std::string("\x3A\x06\x0A\x04\x22\x02If", 8);
   const std::string without = std::string("\x3A\x07\x0A\x05\x22\x03" "Add", 9);

   write(root / "a" / "model.onnx", with_if);
   write(root / "a" / "config.json", su);
   CHECK(is(prompt_runs::prompt_rule(root / "a" / "model.onnx"), 16, false, false), "beside the graph");

   write(root / "b" / "onnx" / "model.onnx", with_if);
   write(root / "b" / "config.json", su);
   CHECK(is(prompt_runs::prompt_rule(root / "b" / "onnx" / "model.onnx"), 16, false, false), "above an onnx folder");

   write(root / "b" / "other" / "model.onnx", without);
   CHECK(is(prompt_runs::prompt_rule(root / "b" / "other" / "model.onnx"), 0, false, false),
         "not above any other folder");

   write(root / "c" / "model.onnx", with_if);
   CHECK(is(prompt_runs::prompt_rule(root / "c" / "model.onnx"), 0, false, true), "no config, and an If");
   write(root / "d" / "model.onnx", without);
   CHECK(is(prompt_runs::prompt_rule(root / "d" / "model.onnx"), 0, false, false), "no config, and no If");
   write(root / "c" / "config.json", "not JSON");
   CHECK(is(prompt_runs::prompt_rule(root / "c" / "model.onnx"), 0, false, true), "a config that is not JSON");
   write(root / "c" / "config.json", "{}");
   CHECK(is(prompt_runs::prompt_rule(root / "c" / "model.onnx"), 0, false, false), "a config that says nothing of it");
}

// the runs a prompt of 'total' tokens is fed in, as "a b c"
static std::string runs(int64_t total, int64_t chunk, const PromptRule& rule) {
   std::string list;
   int64_t cached = 0;
   for(int i = 0; cached < total && i < 20; ++i) {
      const int64_t count = run_length(total, cached, chunk, rule);
      list += (list.empty() ? "" : " ") + std::to_string(count);
      cached += count;
   }
   return list;
}

static void test_runs() {
   const PromptRule any;
   CHECK(runs(10, 4, any) == "4 4 2", "no run is longer than the limit");
   CHECK(runs(4, 4, any) == "4" && runs(1, 4, any) == "1", "what is within the limit is fed at once");
   CHECK(runs(5000, 0, any) == "5000", "0 is no limit");
   CHECK(runs(1201, DEFAULT_PROMPT_CHUNK, any) == "512 512 177", "the default");

   PromptRule rope;
   rope.longer_than = 16;
   CHECK(runs(16, 4, rope) == "4 4 4 4", "a prompt the graph reads the short way is fed in pieces");
   CHECK(runs(30, 4, rope) == "17 4 4 4 1", "a longer one starts with a run that is longer too");
   CHECK(runs(17, 4, rope) == "17", "which may be all of it");
   CHECK(runs(60, 20, rope) == "20 20 20", "pieces that long already are left alone");
   CHECK(runs(30, 0, rope) == "30", "0 is no limit here too");
   rope.whole = true;
   CHECK(runs(16, 4, rope) == "4 4 4 4" && runs(30, 4, rope) == "30", "dynamic scaling takes a long one whole");

   PromptRule unknown;
   unknown.unknown = true;
   CHECK(runs(30, 4, unknown) == "30", "and so does a graph nothing is known of");
}

int main() {
   const fs::path root = fs::temp_directory_path() / "objeck_prompt_runs_test";
   fs::remove_all(root);
   test_runs();
   test_configs();
   test_folders(root);
   fs::remove_all(root);
   if(failures) {
      std::printf("%d failed\n", failures);
      return 1;
   }
   std::printf("prompt_runs: all tests passed\n");
   return 0;
}
