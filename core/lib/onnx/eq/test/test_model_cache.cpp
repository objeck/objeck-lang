/***************************************************************************
 * Unit tests for model_cache.h: the folder CoreML is given for a model's
 * compiled graph is named by the model's content, the external data files
 * it names included. Pure logic, no ONNX Runtime or CoreML; the models are
 * protobuf bytes written here. Build+run:
 *   c++ -std=c++23 -Wall -Wextra test_model_cache.cpp -o t && ./t
 *
 * Copyright (c) 2027, Randy Hollines
 ***************************************************************************/

#include "../model_cache.h"

#include <cstdio>

namespace fs = std::filesystem;

static int failures = 0;
#define CHECK(cond, msg) do { if(!(cond)) { std::printf("FAIL: %s\n", msg); ++failures; } } while(0)

static std::string varint(uint64_t value) {
   std::string bytes;
   while(value >= 0x80) {
      bytes += (char)(0x80 | (value & 0x7f));
      value >>= 7;
   }
   bytes += (char)value;
   return bytes;
}

// a field holding bytes: a string or a message
static std::string held(int field, const std::string& body) {
   return varint(((uint64_t)field << 3) | 2) + varint(body.size()) + body;
}

static std::string number(int field, uint64_t value) {
   return varint((uint64_t)field << 3) + varint(value);
}

// a tensor whose data is in the file 'location'
static std::string outside(const std::string& location) {
   return held(8, "w") + held(13, held(1, "location") + held(2, location)) +
      held(13, held(1, "offset") + held(2, "0")) + number(14, 1);
}

static std::string model_of(const std::string& graph) {
   return number(1, 8) + held(7, graph);
}

static void write(const fs::path& path, const std::string& bytes) {
   fs::create_directories(path.parent_path());
   std::ofstream(path, std::ios::binary | std::ios::trunc).write(bytes.data(), (std::streamsize)bytes.size());
}

static uint64_t hash_of(const std::string& bytes, size_t piece) {
   model_cache::ContentHash hash;
   for(size_t at = 0; at < bytes.size(); at += piece) {
      hash.add(bytes.data() + at, std::min(piece, bytes.size() - at));
   }
   return hash.value();
}

static void test_hash() {
   CHECK(hash_of("", 1) == 0xEF46DB3751D8E999ULL, "XXH64 of nothing");
   CHECK(hash_of("abc", 3) == 0x44BC2CF5AD770999ULL, "XXH64 of abc");
   CHECK(hash_of("Nobody inspects the spammish repetition", 100) == 0xFBCEA83C8A378BF1ULL, "XXH64 of a sentence");
   std::string long_text;
   for(int i = 0; i < 1000; ++i) {
      long_text += (char)(i * 7);
   }
   const uint64_t whole = hash_of(long_text, long_text.size());
   CHECK(hash_of(long_text, 1) == whole && hash_of(long_text, 31) == whole && hash_of(long_text, 33) == whole,
         "the pieces a text comes in do not change its hash");
}

static void test_keys(const fs::path& root) {
   const fs::path model = root / "a" / "model.onnx";
   const std::string graph = held(5, outside("weights.bin"));
   write(model, model_of(graph));
   write(root / "a" / "weights.bin", std::string(100000, 'x'));
   const std::string first = model_cache::content_key(model);
   CHECK(first.size() == 16, "a model has a key");
   CHECK(model_cache::content_key(model) == first, "the same bytes give the same key");

   write(root / "b" / "model.onnx", model_of(graph));
   write(root / "b" / "weights.bin", std::string(100000, 'x'));
   CHECK(model_cache::content_key(root / "b" / "model.onnx") == first, "and at another path");

   std::string other(100000, 'x');
   other[99999] = 'y';
   write(root / "a" / "weights.bin", other);
   const std::string changed = model_cache::content_key(model);
   CHECK(!changed.empty() && changed != first, "one byte of the external data changes the key");

   write(root / "a" / "weights.bin", std::string(100000, 'x'));
   write(model, model_of(graph + held(2, "renamed")));
   CHECK(model_cache::content_key(model) != first, "and so does the graph");
   write(model, model_of(graph));
   CHECK(model_cache::content_key(model) == first, "put back, it has its key again");

   fs::remove(root / "a" / "weights.bin");
   CHECK(model_cache::content_key(model).empty(), "external data that is not there gives no key");

   // wherever a tensor can be: an attribute's, a subgraph's, a sparse one's, a function's
   const std::string in_attribute = model_of(held(1, held(4, "Constant") + held(5, held(5, outside("w.bin")))));
   const std::string in_subgraph = model_of(held(1, held(5, held(6, held(5, outside("w.bin"))))));
   const std::string in_sparse = model_of(held(15, held(1, outside("w.bin"))));
   const std::string in_function = number(1, 8) + held(25, held(7, held(5, held(5, outside("w.bin")))));
   const std::string* const holders[] = { &in_attribute, &in_subgraph, &in_sparse, &in_function };
   for(const std::string* bytes : holders) {
      const fs::path path = root / "c" / "model.onnx";
      write(path, *bytes);
      write(root / "c" / "w.bin", "1234");
      const std::string before = model_cache::content_key(path);
      write(root / "c" / "w.bin", "1235");
      CHECK(!before.empty() && model_cache::content_key(path) != before, "external data is found wherever the tensor is");
   }

   // what can't be told
   CHECK(model_cache::content_key(root / "no_such.onnx").empty(), "a missing model");
   CHECK(model_cache::content_key(root).empty(), "a folder");
   write(root / "bad" / "empty.onnx", "");
   CHECK(model_cache::content_key(root / "bad" / "empty.onnx").empty(), "an empty file");
   write(root / "bad" / "cut.onnx", model_of(graph).substr(0, 12));
   CHECK(model_cache::content_key(root / "bad" / "cut.onnx").empty(), "a model cut short");
   write(root / "bad" / "text.onnx", "not a model at all, only some words in a file");
   CHECK(model_cache::content_key(root / "bad" / "text.onnx").empty(), "a file that is no model");
   std::string deep = outside("w.bin");
   deep = held(5, deep);
   for(int i = 0; i < 40; ++i) {
      deep = held(1, held(5, held(6, deep)));
   }
   write(root / "bad" / "deep.onnx", model_of(deep));
   CHECK(model_cache::content_key(root / "bad" / "deep.onnx").empty(), "a model nested past all reason");

   // ONNX Runtime's own format is told by its bytes
   write(root / "ort" / "model.ort", std::string("\x1c\0\0\0ORTM", 8) + "body");
   CHECK(model_cache::content_key(root / "ort" / "model.ort").size() == 16, "an .ort model has a key");
}

static void test_option(const fs::path& root) {
   const fs::path model = root / "m" / "model.onnx";
   write(model, model_of(held(2, "one")));
   const std::string base = (root / "cache").string();

   std::unordered_map<std::string, std::string> options;
   CHECK(model_cache::coreml_cache_option(options, model, base), "the default base is used");
   const std::string first = options["ModelCacheDirectory"];
   CHECK(fs::path(first).parent_path() == fs::path(base) && fs::is_directory(first),
         "and the provider is given a folder of it, which is there");

   // replaced in place: the provider must not find what it compiled before
   write(model, model_of(held(2, "two")));
   options.clear();
   CHECK(model_cache::coreml_cache_option(options, model, base), "a replaced model");
   CHECK(!options["ModelCacheDirectory"].empty() && options["ModelCacheDirectory"] != first, "has another folder");

   const std::string mine = (root / "mine").string();
   options.clear();
   options["ModelCacheDirectory"] = mine;
   options["MLComputeUnits"] = "ALL";
   CHECK(model_cache::coreml_cache_option(options, model, base), "the caller's directory");
   CHECK(fs::path(options["ModelCacheDirectory"]).parent_path() == fs::path(mine) && options["MLComputeUnits"] == "ALL",
         "is the base in place of the default, the other options left");

   options.clear();
   options["ModelCacheDirectory"] = "";
   CHECK(model_cache::coreml_cache_option(options, model, base) && options.empty(), "an empty one turns the cache off");
   options.clear();
   CHECK(model_cache::coreml_cache_option(options, model, "") && options.empty(), "with no default there is no cache");

   options.clear();
   options["ModelCacheDirectory"] = mine;
   CHECK(!model_cache::coreml_cache_option(options, root / "no_such.onnx", base) && options.empty(),
         "a model that can't be read is given no directory");
   write(root / "in_the_way", "a file");
   options.clear();
   options["ModelCacheDirectory"] = (root / "in_the_way").string();
   CHECK(!model_cache::coreml_cache_option(options, model, base) && options.empty(),
         "nor is one given where the folder can't be made");
}

int main() {
   const fs::path root = fs::temp_directory_path() / "objeck_model_cache_test";
   fs::remove_all(root);
   test_hash();
   test_keys(root);
   test_option(root);
   fs::remove_all(root);
   if(failures) {
      std::printf("%d failed\n", failures);
      return 1;
   }
   std::printf("model_cache: all tests passed\n");
   return 0;
}
