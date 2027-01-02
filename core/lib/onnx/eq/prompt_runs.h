#pragma once

//
// How a prompt is fed to a text decoder with a KV cache (token_generator.h): in runs of at
// most so many tokens, so that the memory a run takes does not grow with the prompt, and
// which decoders read a long prompt differently when it is fed that way.
//
// A graph with length dependent rotary embeddings (LongRoPE, which Phi-3 128K calls "su",
// and "dynamic" NTK scaling) picks its sines and cosines by the length of the run it is
// given: the KV cache a short first piece leaves behind is not the one a single run over
// the whole prompt would have made. The model's config.json says so, with "rope_scaling"
// and "original_max_position_embeddings"; it is read from the graph's folder, or from the
// folder above when the graph's is named "onnx" (Hugging Face's layout). Without a
// config.json a graph with an "If" node may switch on the length with nothing to say when,
// so its prompt is fed in one run.
//
// Plain C++17 and no ONNX Runtime, so that test/test_prompt_runs.cpp runs it on any platform.
//

#include "graph_scan.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <system_error>

// The tokens of a prompt fed in one run, unless the session's prompt_chunk setting says
// otherwise
static constexpr int64_t DEFAULT_PROMPT_CHUNK = 512;

// How a prompt longer than 'longer_than' tokens may be fed
struct PromptRule {
   int64_t longer_than = 0;   // 0: every prompt may be fed in pieces of any size
   bool whole = false;        // a longer prompt goes in one run; else only its first run has to be longer
   bool unknown = false;      // nothing says: one run
};

// How many of a prompt's tokens the next run feeds: the prompt is 'total' tokens long, of which
// 'cached' have been fed. All that wait when there is no limit ('chunk' 0) or they are within it,
// else the limit, but for a prompt the rule says more about.
static int64_t run_length(int64_t total, int64_t cached, int64_t chunk, const PromptRule& rule) {
   const int64_t waiting = total - cached;
   if(chunk <= 0 || waiting <= chunk || rule.unknown) {
      return waiting;
   }
   if(rule.longer_than > 0 && total > rule.longer_than) {
      if(rule.whole) {
         return waiting;
      }
      // the first run has to be longer than the length the graph switches at
      if(cached + chunk <= rule.longer_than) {
         return rule.longer_than + 1 - cached;
      }
   }
   return chunk;
}

namespace prompt_runs {

// Reads the JSON value at 'at', keeping the numbers and strings by their path, as
// "rope_scaling.type". false for what is not JSON.
static bool read_value(const std::string& text, size_t& at, const std::string& path,
                       std::map<std::string, std::string>& values, int depth) {
   auto blanks = [&]() {
      while(at < text.size() && (text[at] == ' ' || text[at] == '\t' || text[at] == '\r' || text[at] == '\n')) {
         ++at;
      }
   };
   auto quoted = [&](std::string& out) {
      if(at >= text.size() || text[at] != '"') {
         return false;
      }
      for(++at; at < text.size(); ++at) {
         if(text[at] == '"') {
            ++at;
            return true;
         }
         // an escape is kept as it is written: no name or value looked for has one
         if(text[at] == '\\' && at + 1 < text.size()) {
            out += text[at++];
         }
         out += text[at];
      }
      return false;
   };

   if(depth > 32) {
      return false;
   }
   blanks();
   if(at >= text.size()) {
      return false;
   }

   const char first = text[at];
   if(first == '{' || first == '[') {
      const char last = first == '{' ? '}' : ']';
      ++at;
      blanks();
      if(at < text.size() && text[at] == last) {
         ++at;
         return true;
      }
      for(;;) {
         std::string name;
         if(first == '{') {
            blanks();
            if(!quoted(name)) {
               return false;
            }
            blanks();
            if(at >= text.size() || text[at++] != ':') {
               return false;
            }
         }
         // what is in an array is not looked for
         const std::string inner = first == '[' ? std::string("[]") : path.empty() ? name : path + "." + name;
         if(!read_value(text, at, inner, values, depth + 1)) {
            return false;
         }
         blanks();
         if(at >= text.size()) {
            return false;
         }
         if(text[at] == last) {
            ++at;
            return true;
         }
         if(text[at++] != ',') {
            return false;
         }
      }
   }

   std::string value;
   if(first == '"') {
      if(!quoted(value)) {
         return false;
      }
   }
   else {
      // a number, true, false or null
      while(at < text.size() && text[at] != ',' && text[at] != '}' && text[at] != ']' && text[at] != ' ' &&
            text[at] != '\t' && text[at] != '\r' && text[at] != '\n') {
         value += text[at++];
      }
      if(value.empty()) {
         return false;
      }
   }
   values[path] = value;
   return true;
}

// a whole number from 1 to 100,000,000, or 0
static int64_t count_of(const std::string& value) {
   int64_t count = 0;
   for(const char digit : value) {
      if(digit < '0' || digit > '9' || count > 10000000) {
         return 0;
      }
      count = count * 10 + (digit - '0');
   }
   return count;
}

// The rule the text of a config.json gives. false when it is not a JSON object.
static bool rule_of(const std::string& text, PromptRule& rule) {
   std::map<std::string, std::string> values;
   size_t at = text.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;
   const size_t start = text.find_first_not_of(" \t\r\n", at);
   if(start == std::string::npos || text[start] != '{' || !read_value(text, at, std::string(), values, 0) ||
      text.find_first_not_of(" \t\r\n", at) != std::string::npos) {
      return false;
   }

   rule = PromptRule();
   // a multimodal model's config keeps its decoder's settings under "text_config"
   for(const std::string& prefix : { std::string(), std::string("text_config.") }) {
      std::string type;
      for(const char* name : { "rope_scaling.type", "rope_scaling.rope_type", "rope_parameters.rope_type" }) {
         const auto found = values.find(prefix + name);
         if(found != values.end() && found->second != "null") {
            type = found->second;
         }
      }
      if(type != "su" && type != "longrope" && type != "dynamic") {
         continue;
      }

      for(const char* name : { "max_position_embeddings", "original_max_position_embeddings",
                               "rope_scaling.original_max_position_embeddings",
                               "rope_parameters.original_max_position_embeddings" }) {
         // the later name wins; "max_position_embeddings" is what "dynamic" has in place of it
         if(type != "dynamic" && std::string(name) == "max_position_embeddings") {
            continue;
         }
         const auto found = values.find(prefix + name);
         if(found != values.end() && count_of(found->second) > 0) {
            rule.longer_than = count_of(found->second);
         }
      }
      rule.whole = type == "dynamic";
      rule.unknown = rule.longer_than == 0;
   }
   return true;
}

// The rule for the decoder in the file 'model'
static PromptRule prompt_rule(const std::filesystem::path& model) {
   PromptRule rule;
   try {
      const std::filesystem::path folder = model.parent_path();
      std::filesystem::path config = folder / "config.json";
      std::error_code failed;
      if(!std::filesystem::is_regular_file(config, failed) && folder.filename() == "onnx") {
         config = folder.parent_path() / "config.json";
      }

      if(std::filesystem::is_regular_file(config, failed)) {
         const uintmax_t size = std::filesystem::file_size(config, failed);
         if(!failed && size > 0 && size <= (1 << 22)) {
            std::ifstream file(config, std::ios::binary);
            std::string text((size_t)size, '\0');
            if(file && file.read(&text[0], (std::streamsize)size) && rule_of(text, rule)) {
               return rule;
            }
         }
      }

      rule = PromptRule();
      rule.unknown = model_uses_operator(model, "If");
   }
   catch(const std::exception&) {
      rule.unknown = true;
   }
   return rule;
}

}
