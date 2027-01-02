#pragma once

//
// Where CoreML keeps what it compiles from a model (onnx.cpp).
//
// ONNX Runtime's CoreML provider keys a compiled graph in ModelCacheDirectory by the model's
// PATH: a model replaced in place would run what was compiled from the earlier one. So the
// directory the provider is given is not the caller's (or the library's default) itself but a
// folder of it named by the model's CONTENT, the graph file and every file of external data it
// names. A changed model is compiled again; what an earlier one compiled stays in its own
// folder until the directory is cleared.
//
// Where the content can't be told (the model can't be read, or is not a protobuf ONNX Runtime
// would take) or the folder can't be made, the provider is given no directory, and compiles
// again each time the session is opened: slow, never stale.
//
// A model in ONNX Runtime's own format (.ort) is told by its own bytes only.
//
// Plain C++17 and no ONNX Runtime, so that test/test_model_cache.cpp runs it on any platform.
//

#include "graph_scan.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <unordered_map>
#include <vector>

namespace model_cache {

// XXH64, over bytes given a piece at a time: fast enough for the weights of a large model,
// and a change anywhere changes the result
class ContentHash {
   static constexpr uint64_t P1 = 11400714785074694791ULL;
   static constexpr uint64_t P2 = 14029467366897019727ULL;
   static constexpr uint64_t P3 = 1609587929392839161ULL;
   static constexpr uint64_t P4 = 9650029242287828579ULL;
   static constexpr uint64_t P5 = 2870177450012600261ULL;

   uint64_t lanes[4];
   unsigned char held[32];
   size_t kept = 0;
   uint64_t total = 0;

   static uint64_t rotate(uint64_t x, int r) {
      return (x << r) | (x >> (64 - r));
   }

   // little endian, whatever the machine is
   static uint64_t read(const unsigned char* at, int bytes) {
      uint64_t value = 0;
      for(int i = bytes - 1; i >= 0; --i) {
         value = (value << 8) | at[i];
      }
      return value;
   }

   static uint64_t round(uint64_t lane, uint64_t word) {
      return rotate(lane + word * P2, 31) * P1;
   }

   void stripe(const unsigned char* at) {
      for(int i = 0; i < 4; ++i) {
         lanes[i] = round(lanes[i], read(at + 8 * i, 8));
      }
   }

public:
   ContentHash() {
      lanes[0] = P1 + P2;
      lanes[1] = P2;
      lanes[2] = 0;
      lanes[3] = 0 - P1;
   }

   void add(const void* data, size_t bytes) {
      const unsigned char* at = static_cast<const unsigned char*>(data);
      total += bytes;
      if(kept) {
         const size_t more = std::min(bytes, sizeof(held) - kept);
         std::memcpy(held + kept, at, more);
         kept += more;
         at += more;
         bytes -= more;
         if(kept < sizeof(held)) {
            return;
         }
         stripe(held);
         kept = 0;
      }
      for(; bytes >= sizeof(held); at += sizeof(held), bytes -= sizeof(held)) {
         stripe(at);
      }
      if(bytes) {
         std::memcpy(held, at, bytes);
         kept = bytes;
      }
   }

   void add_number(uint64_t value) {
      unsigned char bytes[8];
      for(int i = 0; i < 8; ++i) {
         bytes[i] = (unsigned char)(value >> (8 * i));
      }
      add(bytes, sizeof(bytes));
   }

   uint64_t value() const {
      uint64_t hash;
      if(total >= sizeof(held)) {
         hash = rotate(lanes[0], 1) + rotate(lanes[1], 7) + rotate(lanes[2], 12) + rotate(lanes[3], 18);
         for(int i = 0; i < 4; ++i) {
            hash = (hash ^ round(0, lanes[i])) * P1 + P4;
         }
      }
      else {
         hash = lanes[2] + P5;
      }
      hash += total;

      size_t at = 0;
      for(; at + 8 <= kept; at += 8) {
         hash = rotate(hash ^ round(0, read(held + at, 8)), 27) * P1 + P4;
      }
      if(at + 4 <= kept) {
         hash = rotate(hash ^ (read(held + at, 4) * P1), 23) * P2 + P3;
         at += 4;
      }
      for(; at < kept; ++at) {
         hash = rotate(hash ^ (held[at] * P5), 11) * P1;
      }
      hash = (hash ^ (hash >> 33)) * P2;
      hash = (hash ^ (hash >> 29)) * P3;
      return hash ^ (hash >> 32);
   }
};

// a name in a model, which is UTF-8, as a path
static std::filesystem::path utf8_path(const std::string& name) {
#ifdef __cpp_lib_char8_t
   return std::filesystem::path(std::u8string(name.begin(), name.end()));
#else
   return std::filesystem::u8path(name);
#endif
}

// adds a file's length and bytes; false when it can't be read whole
static bool add_file(ContentHash& hash, const std::filesystem::path& path) {
   std::error_code failed;
   if(!std::filesystem::is_regular_file(path, failed)) {
      return false;
   }
   const uintmax_t size = std::filesystem::file_size(path, failed);
   if(failed) {
      return false;
   }
   std::ifstream file(path, std::ios::binary);
   if(!file) {
      return false;
   }
   hash.add_number((uint64_t)size);
   std::vector<char> block(1 << 20);
   uintmax_t left = size;
   while(left) {
      const size_t wanted = (size_t)std::min<uintmax_t>(left, block.size());
      if(!file.read(block.data(), (std::streamsize)wanted)) {
         return false;
      }
      hash.add(block.data(), wanted);
      left -= wanted;
   }
   return true;
}

// The name of a model's content, 16 hexadecimal digits: the graph file, then each file of
// external data it names, with that name. Empty when it can't be told.
static std::string content_key(const std::filesystem::path& model) {
   try {
      std::ifstream file(model, std::ios::binary);
      if(!file) {
         return std::string();
      }
      file.seekg(0, std::ios::end);
      const std::streamoff size = file.tellg();
      if(size <= 0) {
         return std::string();
      }
      file.seekg(0, std::ios::beg);

      char start[8] = {};
      file.read(start, sizeof(start));
      const bool ort_format = file.gcount() == sizeof(start) && std::string(start + 4, 4) == "ORTM";
      file.clear();
      file.seekg(0, std::ios::beg);

      std::vector<std::string> external;
      if(!ort_format && !graph_scan::external_files(file, (uint64_t)size, graph_scan::IN_MODEL, external, 0)) {
         return std::string();
      }

      ContentHash hash;
      if(!add_file(hash, model)) {
         return std::string();
      }
      std::sort(external.begin(), external.end());
      for(const std::string& location : external) {
         hash.add_number((uint64_t)location.size());
         hash.add(location.data(), location.size());
         // relative to the model's folder
         if(!add_file(hash, model.parent_path() / utf8_path(location))) {
            return std::string();
         }
      }

      char digits[17];
      std::snprintf(digits, sizeof(digits), "%016llx", (unsigned long long)hash.value());
      return std::string(digits);
   }
   catch(const std::exception&) {
      return std::string();
   }
}

// The folder of 'base' for the model's content, made if it is not there. Empty when the
// content can't be told or the folder can't be made.
static std::string keyed_directory(const std::string& base, const std::filesystem::path& model) {
   const std::string key = content_key(model);
   if(key.empty() || base.empty()) {
      return std::string();
   }
   try {
      const std::filesystem::path directory = std::filesystem::path(base) / key;
      std::error_code failed;
      std::filesystem::create_directories(directory, failed);
      if(failed || !std::filesystem::is_directory(directory, failed)) {
         return std::string();
      }
      return directory.string();
   }
   catch(const std::exception&) {
      return std::string();
   }
}

// Puts the directory CoreML is to use for this model in 'options', or takes any out. The
// caller's "ModelCacheDirectory" names the base; none means 'fallback' (empty: no cache), and
// an empty one turns the cache off. false when a cache was wanted and none can be given.
static bool coreml_cache_option(std::unordered_map<std::string, std::string>& options, const std::filesystem::path& model,
                                const std::string& fallback) {
   std::string base = fallback;
   const auto given = options.find("ModelCacheDirectory");
   if(given != options.end()) {
      base = given->second;
      options.erase(given);
   }
   if(base.empty()) {
      return true;
   }
   const std::string directory = keyed_directory(base, model);
   if(directory.empty()) {
      return false;
   }
   options["ModelCacheDirectory"] = directory;
   return true;
}

}
