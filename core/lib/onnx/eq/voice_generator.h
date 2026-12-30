#pragma once

//
// Local speech output: a text's tokens and a voice in, 16-bit PCM out
// (API.Onnx voice generator). Two graphs, as the onnx-community export of Gradium's
// Phonon has them:
//
//   the flow graph   prompted with a voice and a text, then run in blocks; each run gives
//                    a block of audio frames ("latents") and, for each, a value that
//                    rises when the speech has ended
//   the decoder      turns a sentence's frames into samples, in one call
//
// Nothing is compiled in for one model. What is fed is what the flow graph declares:
//
//   input_ids                        INT64 [1, text], required: the text in the first run
//                                    of a sentence, empty after it
//   audio_prompt_latents             FP32 [1, voice, size], required: the voice in the
//                                    first run, empty after it
//   noise                            FP32 [1, block, latent], required. Both sizes are
//                                    read from here: the graph makes 'block' frames a run
//   attention_mask                   INT64 [1, total], when declared
//   position_ids                     INT64 [1, new], when declared
//   past_key_values.audio_latents    FP32 [1, frames, latent], required, with
//                                    present.audio_latents: the frames so far, as the
//                                    graph keeps them
//   past_key_values.<name>           FP32 [1, heads, past, size], with a present.<name>
//                                    output for each; heads and size come from the graph
//   audio_latents                    FP32 [1, frames, latent], required: every frame so
//                                    far, or the new block alone
//   eos_logits                       FP32 [1, block], required
//
// and the decoder:
//
//   audio_latents                    FP32 [1, frames, latent], required
//   num_frames                       INT64 [1], when declared
//   audio_values                     FP32 [1, 1, samples] or [1, samples], required
//   audio_lengths                    INT64 [1], when declared
//
// Any other input is refused by name, and so is a graph in FP16. The export has no
// separate run for the voice: the voice and the text go in together, at the start of
// every sentence.
//
// Both graphs and the voice come from a download. What they declare and what they
// return is checked before it is used: a wrong size, a value that is not a number, and
// an end of speech that never comes all end in a message, never in a read outside a
// buffer or an allocation without a limit (voice_rules.h has the limits).
//
// The first part needs ONNX Runtime alone, and the harness that compares it with a
// Python loop builds it that way (VOICE_GENERATOR_CORE_ONLY). The entry points after
// it are for onnx.cpp, after common.h.
//

#include "voice_rules.h"

#include <memory>
#include <mutex>
#include <string>
#include <vector>

struct VoiceCache {
   std::string past;      // the input's name
   std::string present;   // the output's name
   int64_t heads = 0;
   int64_t size = 0;
};

struct VoiceGeneratorState {
   Ort::Session* flow = nullptr;      // both retained in the session registry until release
   Ort::Session* decoder = nullptr;
   std::mutex lock;

   // the flow graph
   bool has_mask = false;
   bool has_positions = false;
   std::vector<VoiceCache> caches;
   int64_t block = 0;
   int64_t latent = 0;
   int64_t voice_size = 0;

   // the decoder
   bool has_frame_count = false;      // num_frames
   bool has_lengths = false;          // audio_lengths

   // the settings
   VoiceSettings settings;
   uint64_t seed = 0;

   // the voice, as [frames, voice_size]
   std::vector<float> voice;
   int64_t voice_frames = 0;
};

// what a sentence came to
struct VoiceSpeech {
   std::vector<unsigned char> pcm;    // 16-bit, little-endian, one channel
   int64_t frames = 0;                // audio frames spoken
   int64_t runs = 0;                  // runs of the flow graph
   bool capped = false;               // the frame limit ended it, not the model
   std::vector<int64_t> stop_at;      // for the tests: the frame count the model ended at, when it did
   std::vector<float>* latents = nullptr;   // for the tests: the frames that were decoded
   std::vector<float>* audio = nullptr;     // for the tests: the samples before the fade and PCM
};

static constexpr const char* VOICE_FRAME_STATE = "past_key_values.audio_latents";
static constexpr const char* VOICE_FRAME_STATE_OUT = "present.audio_latents";

// a tensor's type and shape; false when the value is not a tensor
static bool voice_signature(Ort::TypeInfo& info, ONNXTensorElementDataType& type, std::vector<int64_t>& shape) {
   if(info.GetONNXType() != ONNX_TYPE_TENSOR) {
      return false;
   }
   auto tensor = info.GetTensorTypeAndShapeInfo();
   type = tensor.GetElementType();
   shape = tensor.GetShape();
   return true;
}

// "is FP16" for a graph in half precision, which is refused by that name
static std::string voice_not_fp32(const std::string& name, ONNXTensorElementDataType type) {
   if(type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) {
      return "'" + name + "' is FP16; the voice generator runs FP32 graphs only";
   }
   return "'" + name + "' is not FP32";
}

// A dimension the graph leaves open is -1. One it fixes at 0 is not open: nothing can
// be fed to it, and a graph that declares one would fail at its first sentence.
static bool voice_open(int64_t dimension) {
   return dimension < 0;
}

static bool voice_one_batch(const std::vector<int64_t>& shape) {
   return !shape.empty() && (voice_open(shape[0]) || shape[0] == 1);
}

// Reads what the flow graph wants and gives. An empty result, or why it cannot be run.
static std::string read_voice_flow(VoiceGeneratorState& generator) {
   static const std::string PAST = "past_key_values.";
   static const std::string PRESENT = "present.";

   Ort::Session* session = generator.flow;
   Ort::AllocatorWithDefaultOptions allocator;
   bool has_ids = false;
   bool has_voice = false;
   bool has_noise = false;
   bool has_state = false;
   int64_t state_latent = 0;

   const size_t input_count = session->GetInputCount();
   for(size_t i = 0; i < input_count; ++i) {
      const std::string name = session->GetInputNameAllocated(i, allocator).get();
      Ort::TypeInfo info = session->GetInputTypeInfo(i);
      ONNXTensorElementDataType type;
      std::vector<int64_t> shape;
      if(!voice_signature(info, type, shape)) {
         return "the flow graph's input '" + name + "' is not a tensor";
      }
      if(!voice_one_batch(shape)) {
         return "the flow graph's input '" + name + "' has no batch of one; one sentence is spoken at a time";
      }

      if(name == "input_ids" || name == "attention_mask" || name == "position_ids") {
         if(type != ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64) {
            return "the flow graph's input '" + name + "' is not INT64";
         }
         if(shape.size() != 2) {
            return "the flow graph's input '" + name + "' does not have the shape [batch, sequence]";
         }
         if(!voice_open(shape[1])) {
            return "the flow graph's input '" + name + "' has a fixed length, which is not supported";
         }
         if(name == "input_ids") {
            has_ids = true;
         }
         else if(name == "attention_mask") {
            generator.has_mask = true;
         }
         else {
            generator.has_positions = true;
         }
      }
      else if(name == "audio_prompt_latents") {
         if(type != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
            return "the flow graph's input " + voice_not_fp32(name, type);
         }
         if(shape.size() != 3 || !voice_open(shape[1])) {
            return "the flow graph's input '" + name + "' does not have the shape [batch, voice frames, size]";
         }
         if(shape[2] < 1 || shape[2] > VOICE_MOST_VOICE_SIZE) {
            return "the flow graph does not say the size of a voice frame ('" + name + "'), or it is out of range";
         }
         generator.voice_size = shape[2];
         has_voice = true;
      }
      else if(name == "noise") {
         if(type != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
            return "the flow graph's input " + voice_not_fp32(name, type);
         }
         if(shape.size() != 3) {
            return "the flow graph's input 'noise' does not have the shape [batch, block, latent]";
         }
         if(shape[1] < 1 || shape[1] > VOICE_MOST_BLOCK) {
            return "the flow graph does not say how many frames a run makes ('noise'), or it is out of range";
         }
         if(shape[2] < 1 || shape[2] > VOICE_MOST_LATENT) {
            return "the flow graph does not say the size of an audio frame ('noise'), or it is out of range";
         }
         generator.block = shape[1];
         generator.latent = shape[2];
         has_noise = true;
      }
      else if(name == VOICE_FRAME_STATE) {
         if(type != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
            return "the flow graph's input " + voice_not_fp32(name, type);
         }
         if(shape.size() != 3 || !voice_open(shape[1]) || shape[2] < 1) {
            return "the flow graph's input '" + name + "' does not have the shape [batch, frames, latent]";
         }
         state_latent = shape[2];
         has_state = true;
      }
      else if(name.compare(0, PAST.size(), PAST) == 0 && name.size() > PAST.size()) {
         if(type != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
            return "the flow graph's KV cache " + voice_not_fp32(name, type);
         }
         if(shape.size() != 4) {
            return "the flow graph's KV cache '" + name + "' does not have the shape [batch, heads, past, size]";
         }
         if(!voice_open(shape[2])) {
            return "the flow graph's KV cache '" + name + "' has a fixed length, which is not supported";
         }
         if(shape[1] < 1 || shape[1] > VOICE_MOST_HEADS) {
            return "the flow graph does not say the head count of its KV cache '" + name + "', or it is out of range";
         }
         if(shape[3] < 1 || shape[3] > VOICE_MOST_HEAD_SIZE) {
            return "the flow graph does not say the head size of its KV cache '" + name + "', or it is out of range";
         }
         if(generator.caches.size() >= (size_t)VOICE_MOST_CACHES) {
            return "the flow graph has too many KV cache inputs";
         }
         VoiceCache cache;
         cache.past = name;
         cache.present = PRESENT + name.substr(PAST.size());
         cache.heads = shape[1];
         cache.size = shape[3];
         generator.caches.push_back(std::move(cache));
      }
      else {
         return "the flow graph wants the input '" + name + "', which the voice generator does not supply";
      }
   }
   if(!has_ids) {
      return "the flow graph has no 'input_ids' input, so it is not a speech model this generator runs";
   }
   if(!has_voice) {
      return "the flow graph has no 'audio_prompt_latents' input for the voice";
   }
   if(!has_noise) {
      return "the flow graph has no 'noise' input";
   }
   if(!has_state) {
      return std::string("the flow graph has no '") + VOICE_FRAME_STATE + "' input for the frames it has made";
   }
   // every cache tensor is within its own limits; together, at the longest sentence there
   // may be, they have to be too
   int64_t cache_values = 0;
   for(const VoiceCache& cache : generator.caches) {
      cache_values += cache.heads * cache.size;
   }
   const int64_t cache_bytes = voice_cache_bytes(cache_values, generator.block);
   if(cache_bytes < 0 || cache_bytes > VOICE_MOST_CACHE_BYTES) {
      return "the flow graph's KV cache could grow to " + std::to_string(cache_bytes / (1024 * 1024)) +
         " MB, more than the " + std::to_string(VOICE_MOST_CACHE_BYTES / (1024 * 1024)) + " MB a speech model is given";
   }
   if(state_latent != generator.latent) {
      return std::string("the flow graph's '") + VOICE_FRAME_STATE + "' and 'noise' disagree on the size of an audio frame";
   }

   bool has_frames = false;
   bool has_end = false;
   bool has_state_out = false;
   std::vector<char> present(generator.caches.size(), 0);
   const size_t output_count = session->GetOutputCount();
   for(size_t i = 0; i < output_count; ++i) {
      const std::string name = session->GetOutputNameAllocated(i, allocator).get();
      Ort::TypeInfo info = session->GetOutputTypeInfo(i);
      ONNXTensorElementDataType type;
      std::vector<int64_t> shape;
      const bool is_tensor = voice_signature(info, type, shape);

      // an empty shape is a rank the graph does not say; what comes out is checked
      if(name == "audio_latents" || name == VOICE_FRAME_STATE_OUT) {
         if(!is_tensor || type != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
            return "the flow graph's output " + voice_not_fp32(name, is_tensor ? type : ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED);
         }
         if(!shape.empty() && (shape.size() != 3 || (!voice_open(shape[2]) && shape[2] != generator.latent))) {
            return "the flow graph's output '" + name + "' does not have the shape [batch, frames, " +
               std::to_string(generator.latent) + "]";
         }
         if(name == "audio_latents") {
            has_frames = true;
         }
         else {
            has_state_out = true;
         }
         continue;
      }
      if(name == "eos_logits") {
         if(!is_tensor || type != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
            return "the flow graph's output " + voice_not_fp32(name, is_tensor ? type : ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED);
         }
         if(!shape.empty() && (shape.size() != 2 || (!voice_open(shape[1]) && shape[1] != generator.block))) {
            return "the flow graph's output 'eos_logits' does not have the shape [batch, " +
               std::to_string(generator.block) + "]";
         }
         has_end = true;
         continue;
      }
      for(size_t k = 0; k < generator.caches.size(); ++k) {
         if(name == generator.caches[k].present) {
            if(!is_tensor || type != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
               return "the flow graph's output '" + name + "' does not have the type of its past input";
            }
            if(!shape.empty() && shape.size() != 4) {
               return "the flow graph's output '" + name + "' does not have the shape [batch, heads, past, size]";
            }
            present[k] = 1;
            break;
         }
      }
   }
   if(!has_frames) {
      return "the flow graph has no 'audio_latents' output";
   }
   if(!has_end) {
      return "the flow graph has no 'eos_logits' output";
   }
   if(!has_state_out) {
      return std::string("the flow graph has the input '") + VOICE_FRAME_STATE + "' and no output '" +
         VOICE_FRAME_STATE_OUT + "'";
   }
   for(size_t k = 0; k < present.size(); ++k) {
      if(!present[k]) {
         return "the flow graph has the input '" + generator.caches[k].past + "' and no output '" +
            generator.caches[k].present + "'";
      }
   }
   return std::string();
}

// The same for the decoder, after the flow graph: its frames have to be the flow graph's.
static std::string read_voice_decoder(VoiceGeneratorState& generator) {
   Ort::Session* session = generator.decoder;
   Ort::AllocatorWithDefaultOptions allocator;
   bool has_frames = false;

   const size_t input_count = session->GetInputCount();
   for(size_t i = 0; i < input_count; ++i) {
      const std::string name = session->GetInputNameAllocated(i, allocator).get();
      Ort::TypeInfo info = session->GetInputTypeInfo(i);
      ONNXTensorElementDataType type;
      std::vector<int64_t> shape;
      if(!voice_signature(info, type, shape)) {
         return "the decoder's input '" + name + "' is not a tensor";
      }
      if(!voice_one_batch(shape)) {
         return "the decoder's input '" + name + "' has no batch of one; one sentence is spoken at a time";
      }

      if(name == "audio_latents") {
         if(type != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
            return "the decoder's input " + voice_not_fp32(name, type);
         }
         if(shape.size() != 3 || !voice_open(shape[1])) {
            return "the decoder's input 'audio_latents' does not have the shape [batch, frames, latent]";
         }
         if(!voice_open(shape[2]) && shape[2] != generator.latent) {
            return "the decoder takes audio frames of " + std::to_string(shape[2]) + " values and the flow graph makes them of " +
               std::to_string(generator.latent);
         }
         has_frames = true;
      }
      else if(name == "num_frames") {
         if(type != ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64 || shape.size() != 1) {
            return "the decoder's input 'num_frames' is not an INT64 of one dimension";
         }
         generator.has_frame_count = true;
      }
      else {
         return "the decoder wants the input '" + name + "', which the voice generator does not supply";
      }
   }
   if(!has_frames) {
      return "the decoder has no 'audio_latents' input";
   }

   bool has_audio = false;
   const size_t output_count = session->GetOutputCount();
   for(size_t i = 0; i < output_count; ++i) {
      const std::string name = session->GetOutputNameAllocated(i, allocator).get();
      Ort::TypeInfo info = session->GetOutputTypeInfo(i);
      ONNXTensorElementDataType type;
      std::vector<int64_t> shape;
      const bool is_tensor = voice_signature(info, type, shape);

      if(name == "audio_values") {
         if(!is_tensor || type != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
            return "the decoder's output " + voice_not_fp32(name, is_tensor ? type : ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED);
         }
         if(!shape.empty() && shape.size() != 3 && shape.size() != 2) {
            return "the decoder's output 'audio_values' does not have the shape [batch, 1, samples]";
         }
         has_audio = true;
      }
      else if(name == "audio_lengths") {
         if(!is_tensor || type != ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64) {
            return "the decoder's output 'audio_lengths' is not INT64";
         }
         generator.has_lengths = true;
      }
   }
   if(!has_audio) {
      return "the decoder has no 'audio_values' output";
   }
   return std::string();
}

// Both graphs. An empty result, or why they cannot be run.
static std::string read_voice_graphs(VoiceGeneratorState& generator) {
   if(!generator.flow || !generator.decoder) {
      return "a session is not open";
   }
   std::string error = read_voice_flow(generator);
   if(error.empty()) {
      error = read_voice_decoder(generator);
   }
   return error;
}

// Sets the voice from a voice file's bytes. An empty result, or why it is not a voice.
static std::string set_voice(VoiceGeneratorState& generator, const unsigned char* bytes, size_t byte_count) {
   std::vector<float> voice;
   int64_t frames = 0;
   const std::string error = voice_read_file(bytes, byte_count, generator.voice_size, voice, frames);
   if(!error.empty()) {
      return error;
   }
   generator.voice.swap(voice);
   generator.voice_frames = frames;
   return std::string();
}

// a tensor of 'count' values over 'data', which may be empty: ONNX Runtime wants an
// address even then
template<typename T>
static Ort::Value voice_tensor(Ort::MemoryInfo& memory, std::vector<T>& data, const int64_t* shape, size_t rank) {
   static T nothing = T();
   return Ort::Value::CreateTensor<T>(memory, data.empty() ? &nothing : data.data(), data.size(), shape, rank);
}

// whether an output is an FP32 tensor of exactly this shape
static bool voice_is_shape(const Ort::Value& value, const std::vector<int64_t>& wanted) {
   if(!value.IsTensor()) {
      return false;
   }
   auto info = value.GetTensorTypeAndShapeInfo();
   return info.GetElementType() == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT && info.GetShape() == wanted;
}

// Speaks one sentence: the flow graph until the speech ends, then the decoder once.
// 'frames_after' frames are kept after the one that ended the speech; 'max_frames'
// above 0 is the caller's own limit. An empty result, or why it failed. Touches
// nothing of the VM's, so the calling thread can be parked.
static std::string speak_sentence(VoiceGeneratorState& generator, const std::vector<int64_t>& text, int64_t frames_after,
                                  int64_t max_frames, VoiceSpeech& speech) {
   // The result holds this sentence alone, also when it fails: one used before keeps
   // nothing, but for where the tests asked for the frames and the samples.
   {
      VoiceSpeech fresh;
      fresh.latents = speech.latents;
      fresh.audio = speech.audio;
      speech = std::move(fresh);
      if(speech.latents) {
         speech.latents->clear();
      }
      if(speech.audio) {
         speech.audio->clear();
      }
   }
   int64_t runs = 0;

   const VoiceSettings& settings = generator.settings;
   if(generator.voice_frames < 1 || generator.voice.size() != (size_t)(generator.voice_frames * generator.voice_size)) {
      return "no voice is set";
   }
   if(text.empty()) {
      return "the text has no tokens";
   }
   if(text.size() > (size_t)VOICE_MOST_TEXT) {
      return "the text has " + std::to_string(text.size()) + " tokens; the most in one sentence is " +
         std::to_string(VOICE_MOST_TEXT);
   }
   for(const int64_t id : text) {
      // a negative index would read from the end of a table instead of failing
      if(id < 0 || (settings.vocabulary > 0 && id >= settings.vocabulary)) {
         return "the text has the token id " + std::to_string(id) + ", which the model does not have";
      }
   }
   if(frames_after < 0 || max_frames < 0) {
      return "a frame count is negative";
   }

   const int64_t block = generator.block;
   const int64_t latent = generator.latent;
   const size_t cache_count = generator.caches.size();
   VoiceStop stop = voice_stop_start(voice_frame_cap((int64_t)text.size(), settings.frame_rate, max_frames), frames_after);
   VoiceRandom random(generator.seed);

   Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);
   // Each run asks ONNX Runtime to give back what its CPU arena no longer uses. Without
   // it the decoder's arena keeps the working memory of every long sentence, and adds to
   // it with the next one: 2.4 GB after one sentence of 40 seconds on the export this was
   // written for, and 4.5 GB after two. A session made with no CPU arena refuses the run.
   Ort::RunOptions run_options;
   run_options.AddConfigEntry("memory.enable_memory_arena_shrinkage", "cpu:0");

   std::vector<const char*> out_names;
   out_names.push_back("audio_latents");
   out_names.push_back("eos_logits");
   out_names.push_back(VOICE_FRAME_STATE_OUT);
   for(size_t k = 0; k < cache_count; ++k) {
      out_names.push_back(generator.caches[k].present.c_str());
   }
   const size_t first_cache = 3;

   std::vector<Ort::Value> cache;       // the present tensors, in the order of 'caches'
   Ort::Value frame_state{ nullptr };   // present.audio_latents
   std::vector<float> latents;          // every frame made, [frames, latent]
   std::vector<float> noise((size_t)(block * latent));
   std::vector<int64_t> no_ids;
   std::vector<float> no_voice;
   std::vector<int64_t> ids(text);
   int64_t past = 0;                    // positions the KV cache holds
   int64_t frames = 0;                  // frames made

   while(voice_stop_wants_more(stop, frames)) {
      const bool first = frames == 0;
      const int64_t step = block + (first ? generator.voice_frames + (int64_t)text.size() : 0);
      const int64_t total = past + step;

      std::vector<int64_t> mask;
      std::vector<int64_t> positions;
      voice_noise(random, noise.data(), noise.size(), settings.temperature);

      const int64_t ids_shape[] = { 1, first ? (int64_t)ids.size() : 0 };
      const int64_t voice_shape[] = { 1, first ? generator.voice_frames : 0, generator.voice_size };
      const int64_t noise_shape[] = { 1, block, latent };
      const int64_t mask_shape[] = { 1, total };
      const int64_t positions_shape[] = { 1, step };

      std::vector<const char*> in_names;
      std::vector<Ort::Value> inputs;
      in_names.push_back("input_ids");
      inputs.push_back(voice_tensor(memory, first ? ids : no_ids, ids_shape, 2));
      in_names.push_back("audio_prompt_latents");
      inputs.push_back(voice_tensor(memory, first ? generator.voice : no_voice, voice_shape, 3));
      in_names.push_back("noise");
      inputs.push_back(voice_tensor(memory, noise, noise_shape, 3));
      if(generator.has_mask) {
         mask.assign((size_t)total, 1);
         in_names.push_back("attention_mask");
         inputs.push_back(voice_tensor(memory, mask, mask_shape, 2));
      }
      if(generator.has_positions) {
         positions.resize((size_t)step);
         for(int64_t i = 0; i < step; ++i) {
            positions[(size_t)i] = past + i;
         }
         in_names.push_back("position_ids");
         inputs.push_back(voice_tensor(memory, positions, positions_shape, 2));
      }
      in_names.push_back(VOICE_FRAME_STATE);
      if(first) {
         const int64_t empty_shape[] = { 1, 0, latent };
         inputs.push_back(voice_tensor(memory, no_voice, empty_shape, 3));
      }
      else {
         inputs.push_back(std::move(frame_state));
      }
      for(size_t k = 0; k < cache_count; ++k) {
         in_names.push_back(generator.caches[k].past.c_str());
         if(first) {
            const int64_t empty_shape[] = { 1, generator.caches[k].heads, 0, generator.caches[k].size };
            inputs.push_back(voice_tensor(memory, no_voice, empty_shape, 4));
         }
         else {
            inputs.push_back(std::move(cache[k]));
         }
      }

      std::vector<Ort::Value> outputs = generator.flow->Run(run_options, in_names.data(), inputs.data(),
                                                            inputs.size(), out_names.data(), out_names.size());
      ++runs;
      if(outputs.size() != out_names.size()) {
         return "the flow graph did not give its outputs";
      }

      // the new frames: the last block of every frame so far, or the block alone
      const std::vector<int64_t> all_frames = { 1, frames + block, latent };
      const std::vector<int64_t> new_frames = { 1, block, latent };
      if(!voice_is_shape(outputs[0], all_frames) && !voice_is_shape(outputs[0], new_frames)) {
         return "the flow graph's 'audio_latents' came back with a shape that is neither [1, " +
            std::to_string(frames + block) + ", " + std::to_string(latent) + "] nor [1, " + std::to_string(block) + ", " +
            std::to_string(latent) + "]";
      }
      const size_t block_values = (size_t)(block * latent);
      const size_t given = outputs[0].GetTensorTypeAndShapeInfo().GetElementCount();
      if(given < block_values) {
         return "the flow graph's 'audio_latents' holds fewer values than its shape says";
      }
      const float* made = outputs[0].GetTensorData<float>() + (given - block_values);
      if(!voice_all_finite(made, block_values)) {
         return "the flow graph made an audio frame that is not a number";
      }
      latents.insert(latents.end(), made, made + block_values);

      // whether the speech has ended
      const std::vector<int64_t> end_shape = { 1, block };
      if(!voice_is_shape(outputs[1], end_shape)) {
         return "the flow graph's 'eos_logits' came back with a shape that is not [1, " + std::to_string(block) + "]";
      }
      if(!voice_stop_scan(stop, outputs[1].GetTensorData<float>(), (size_t)block, frames, settings)) {
         return "the flow graph's end-of-speech value is not a number";
      }

      // The state for the next run. It is fed back as it is, so it is read here: a graph
      // can hide a value that is not a number from its frames and still be steered by it.
      if(!voice_is_shape(outputs[2], all_frames)) {
         return std::string("the flow graph's output '") + VOICE_FRAME_STATE_OUT + "' does not hold " +
            std::to_string(frames + block) + " frames";
      }
      if(!voice_all_finite(outputs[2].GetTensorData<float>(), (size_t)((frames + block) * latent))) {
         return std::string("the flow graph's output '") + VOICE_FRAME_STATE_OUT + "' holds a value that is not a number";
      }
      frame_state = std::move(outputs[2]);
      for(size_t k = 0; k < cache_count; ++k) {
         const std::vector<int64_t> wanted = { 1, generator.caches[k].heads, total, generator.caches[k].size };
         if(!voice_is_shape(outputs[first_cache + k], wanted)) {
            return "the flow graph's output '" + generator.caches[k].present + "' does not hold the cache of " +
               std::to_string(total) + " positions";
         }
         // all of it, not the new positions alone: a graph may give back other values
         // than it was fed
         const size_t held = (size_t)(generator.caches[k].heads * total * generator.caches[k].size);
         if(!voice_all_finite(outputs[first_cache + k].GetTensorData<float>(), held)) {
            return "the flow graph's output '" + generator.caches[k].present + "' holds a value that is not a number";
         }
      }
      cache.clear();
      for(size_t k = 0; k < cache_count; ++k) {
         cache.push_back(std::move(outputs[first_cache + k]));
      }

      past = total;
      frames += block;
   }

   // the state is the session's memory: gone before the decoder takes its own
   cache.clear();
   frame_state = Ort::Value{ nullptr };

   const int64_t spoken = voice_stop_frames(stop, frames);
   if(spoken < 1 || (size_t)(spoken * latent) > latents.size()) {
      return "no audio frame was made";
   }
   latents.resize((size_t)(spoken * latent));
   // before the decoder is asked for it
   if(settings.frame_samples > 0 && spoken * settings.frame_samples > VOICE_MOST_SAMPLES) {
      return "the speech would be " + std::to_string(spoken * settings.frame_samples) +
         " samples; the most in one sentence is " + std::to_string(VOICE_MOST_SAMPLES);
   }

   // the decoder, once
   std::vector<int64_t> frame_count(1, spoken);
   const int64_t latents_shape[] = { 1, spoken, latent };
   const int64_t count_shape[] = { 1 };
   std::vector<const char*> in_names;
   std::vector<Ort::Value> inputs;
   in_names.push_back("audio_latents");
   inputs.push_back(voice_tensor(memory, latents, latents_shape, 3));
   if(generator.has_frame_count) {
      in_names.push_back("num_frames");
      inputs.push_back(voice_tensor(memory, frame_count, count_shape, 1));
   }
   std::vector<const char*> decoder_names;
   decoder_names.push_back("audio_values");
   if(generator.has_lengths) {
      decoder_names.push_back("audio_lengths");
   }

   std::vector<Ort::Value> outputs = generator.decoder->Run(run_options, in_names.data(), inputs.data(),
                                                            inputs.size(), decoder_names.data(), decoder_names.size());
   if(outputs.size() != decoder_names.size() || !outputs[0].IsTensor()) {
      return "the decoder did not give its outputs";
   }
   auto audio_info = outputs[0].GetTensorTypeAndShapeInfo();
   const std::vector<int64_t> audio_shape = audio_info.GetShape();
   const bool shaped = (audio_shape.size() == 3 && audio_shape[0] == 1 && audio_shape[1] == 1) ||
                       (audio_shape.size() == 2 && audio_shape[0] == 1);
   if(audio_info.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT || !shaped) {
      return "the decoder's 'audio_values' came back as something other than FP32 [1, 1, samples]";
   }
   const size_t tensor_samples = audio_info.GetElementCount();
   if(tensor_samples > (size_t)VOICE_MOST_SAMPLES) {
      return "the decoder gave " + std::to_string(tensor_samples) + " samples; the most in one sentence is " +
         std::to_string(VOICE_MOST_SAMPLES);
   }
   if((int64_t)tensor_samples != audio_shape.back()) {
      return "the decoder's 'audio_values' has a size that cannot be right";
   }

   int64_t said = -1;
   if(generator.has_lengths) {
      if(!outputs[1].IsTensor()) {
         return "the decoder's 'audio_lengths' is not a tensor";
      }
      auto length_info = outputs[1].GetTensorTypeAndShapeInfo();
      if(length_info.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64 || length_info.GetElementCount() != 1) {
         return "the decoder's 'audio_lengths' is not one INT64";
      }
      said = outputs[1].GetTensorData<int64_t>()[0];
      if(said < 0) {
         return "the decoder's 'audio_lengths' is negative";
      }
   }
   const int64_t samples = voice_audio_samples((int64_t)tensor_samples, said, spoken, settings.frame_samples);
   if(samples < 1) {
      return "the decoder gave " + std::to_string(said < 0 ? (int64_t)tensor_samples : said) + " samples in a tensor of " +
         std::to_string(tensor_samples) + " for " + std::to_string(spoken) + " frames, which cannot be right";
   }

   const float* decoded = outputs[0].GetTensorData<float>();
   if(!voice_all_finite(decoded, (size_t)samples)) {
      return "the decoder made a sample that is not a number";
   }
   if(speech.audio) {
      speech.audio->assign(decoded, decoded + samples);
   }
   if(speech.latents) {
      *speech.latents = std::move(latents);
   }

   // straight from the decoder's tensor: the PCM is the one copy of the audio made here
   speech.pcm.clear();
   voice_append_pcm16(decoded, (size_t)samples, settings.fade_in, speech.pcm);
   speech.frames = spoken;
   speech.runs = runs;
   speech.capped = stop.capped;
   speech.stop_at.clear();
   if(stop.stop_frame >= 0) {
      speech.stop_at.push_back(stop.stop_frame);
   }
   return std::string();
}

#ifndef VOICE_GENERATOR_CORE_ONLY

//
// The entry points (included by onnx.cpp after common.h)
//

static constexpr HandleTable::Kind VOICE_KIND = HandleKind("onnx.voice");

static void release_voice_generator(size_t native) {
   VoiceGeneratorState* generator = (VoiceGeneratorState*)native;
   Ort::Session* flow = generator->flow;
   Ort::Session* decoder = generator->decoder;
   delete generator;
   registry_release(flow);
   registry_release(decoder);
}

static void voice_error(VMContext& context, const std::string& message) {
   APITools_SetStringValue(context, 1, BytesToUnicode(message));
}

// whether a session was opened on the CPU provider, by name
static bool voice_on_cpu(const Ort::Session* session) {
   SessionRecord record;
   return registry_find(session, record) && record.ep == "cpu";
}

// context: [0]=out handle (0 on failure), [1]=out error, [2]=the flow graph's session,
// [3]=the decoder's session, [4]=temperature, [5]=end-of-speech threshold,
// [6]=frames before the end may show, [7]=frame rate, [8]=samples in a frame (0: not
// known), [9]=samples faded in, [10]=vocabulary size (0: not known), [11]=seed,
// [12]=whether [11] is set, [13]=out the seed used, [14]=out frames a run makes,
// [15]=out the size of an audio frame, [16]=out the size of a voice frame
static void voice_new(VMContext& context) {
   // a caller may hand the same array to call after call: no error is left from an earlier one
   APITools_SetIntValue(context, 0, 0);
   APITools_SetObjectValue(context, 1, nullptr);

   APITOOLS_ARG(Ort::Session, flow, SESSION_KIND, 2);
   APITOOLS_ARG(Ort::Session, decoder, SESSION_KIND, 3);
   VoiceSettings settings;
   settings.temperature = APITools_GetFloatValue(context, 4);
   settings.end_threshold = APITools_GetFloatValue(context, 5);
   settings.frames_before_end = (int64_t)APITools_GetIntValue(context, 6);
   settings.frame_rate = APITools_GetFloatValue(context, 7);
   settings.frame_samples = (int64_t)APITools_GetIntValue(context, 8);
   settings.fade_in = (int64_t)APITools_GetIntValue(context, 9);
   settings.vocabulary = (int64_t)APITools_GetIntValue(context, 10);
   uint64_t seed = (uint64_t)APITools_GetIntValue(context, 11);
   const bool has_seed = APITools_GetIntValue(context, 12) != 0;
   APITOOLS_ARGS_OK;

   if(!flow || !decoder) {
      voice_error(context, "a session is not open");
      return;
   }
   if(flow == decoder) {
      voice_error(context, "the flow graph and the decoder are the same session");
      return;
   }
   // speech output is claimed on the CPU alone; a session that fell back to it without
   // being asked is not one
   if(!voice_on_cpu(flow) || !voice_on_cpu(decoder)) {
      voice_error(context, "the voice generator runs on the CPU provider: open both sessions with ep=cpu");
      return;
   }
   const char* refused = check_voice_settings(settings);
   if(refused) {
      voice_error(context, refused);
      return;
   }

   std::string error;
   try {
      std::unique_ptr<VoiceGeneratorState> generator(new VoiceGeneratorState);
      generator->flow = flow;
      generator->decoder = decoder;
      generator->settings = settings;
      if(!has_seed) {
         std::random_device device;
         seed = (uint64_t)device() & 0xFFFFFFFFULL;
      }
      generator->seed = seed;

      error = read_voice_graphs(*generator);
      if(error.empty()) {
         if(!registry_retain(flow)) {
            error = "the flow graph's session is closing";
         }
         else if(!registry_retain(decoder)) {
            registry_release(flow);
            error = "the decoder's session is closing";
         }
         else {
            const int64_t block = generator->block;
            const int64_t latent = generator->latent;
            const int64_t voice_size = generator->voice_size;
            // The generator stays owned here until the handle is made. Making one can
            // throw (the table grows by allocating); the two sessions are then given back
            // and the generator is deleted, where passing generator.release() lost all three.
            // With no handle to give (0), APITools_OpenHandle has already released it.
            size_t handle = 0;
            try {
               handle = APITools_OpenHandle(VOICE_KIND, generator.get(), release_voice_generator);
            }
            catch(...) {
               registry_release(flow);
               registry_release(decoder);
               throw;
            }
            generator.release();
            APITools_SetIntValue(context, 0, handle);
            APITools_SetIntValue(context, 13, (size_t)seed);
            APITools_SetIntValue(context, 14, (size_t)block);
            APITools_SetIntValue(context, 15, (size_t)latent);
            APITools_SetIntValue(context, 16, (size_t)voice_size);
            if(!handle) {
               error = "too many voice generators are open";
            }
         }
      }
   }
   catch(const std::exception& e) {
      error = e.what();
   }

   if(!error.empty()) {
      voice_error(context, error);
   }
}

// context: [0]=out the voice's frame count (0 on failure), [1]=out error, [2]=generator,
// [3]=the bytes of a voice file
static void voice_set(VMContext& context) {
   APITools_SetIntValue(context, 0, 0);
   APITools_SetObjectValue(context, 1, nullptr);

   APITOOLS_ARG(VoiceGeneratorState, generator, VOICE_KIND, 2);
   APITOOLS_ARRAY(byte_array, 3, APITOOLS_BYTE_ARRAY);
   if(!generator) {
      voice_error(context, "the voice generator is not open");
      return;
   }
   std::unique_lock<std::mutex> guard(generator->lock, std::try_to_lock);
   if(!guard.owns_lock()) {
      voice_error(context, "the voice generator is in use by another thread");
      return;
   }

   std::string error;
   try {
      const size_t count = byte_array ? APITools_GetArraySize(byte_array) : 0;
      const unsigned char* bytes = byte_array ? reinterpret_cast<const unsigned char*>(byte_array + ARRAY_HEADER_OFFSET) : nullptr;
      error = set_voice(*generator, bytes, count);
      if(error.empty()) {
         APITools_SetIntValue(context, 0, (size_t)generator->voice_frames);
      }
   }
   catch(const std::exception& e) {
      error = e.what();
   }

   if(!error.empty()) {
      voice_error(context, error);
   }
}

// context: [0]=out the PCM (a ByteArrayRef; Nil inside on failure), [1]=out error,
// [2]=generator, [3]=the text's token ids, [4]=frames kept after the end of speech,
// [5]=the most frames (0: by the text's length), [6]=out frames spoken, [7]=out 1 when
// the frame limit ended the speech
static void voice_speak(VMContext& context) {
   APITOOLS_ARRAY_HOLDER(pcm_holder, 0, APITOOLS_BYTE_ARRAY);
   pcm_holder[0] = 0;
   // nor the error, frame count or capped flag of an earlier call
   APITools_SetObjectValue(context, 1, nullptr);
   APITools_SetIntValue(context, 6, 0);
   APITools_SetIntValue(context, 7, 0);

   APITOOLS_ARG(VoiceGeneratorState, generator, VOICE_KIND, 2);
   APITOOLS_ARRAY(id_array, 3, APITOOLS_INT_ARRAY);
   const int64_t frames_after = (int64_t)APITools_GetIntValue(context, 4);
   const int64_t max_frames = (int64_t)APITools_GetIntValue(context, 5);
   APITOOLS_ARGS_OK;
   if(!generator) {
      voice_error(context, "the voice generator is not open");
      return;
   }
   // not a wait: a thread blocked here would hold up a collection, which the thread
   // running the model may itself be waiting for
   std::unique_lock<std::mutex> guard(generator->lock, std::try_to_lock);
   if(!guard.owns_lock()) {
      voice_error(context, "the voice generator is in use by another thread");
      return;
   }

   std::string error;
   VoiceSpeech speech;
   try {
      // the ids are the VM's memory: copied before the thread is parked
      const size_t count = id_array ? APITools_GetArraySize(id_array) : 0;
      if(count > (size_t)VOICE_MOST_TEXT) {
         error = "the text has " + std::to_string(count) + " tokens; the most in one sentence is " +
            std::to_string(VOICE_MOST_TEXT);
      }
      else {
         const int64_t* ids = id_array ? reinterpret_cast<const int64_t*>(id_array + ARRAY_HEADER_OFFSET) : nullptr;
         const std::vector<int64_t> text(ids, ids + count);
         APITools_Parked parked(context);
         error = speak_sentence(*generator, text, frames_after, max_frames, speech);
      }
   }
   catch(const std::exception& e) {
      error = e.what();
   }

   if(!error.empty()) {
      voice_error(context, error);
      return;
   }

   // The holder is read again: it is an object, and a collection while this thread was
   // parked may have moved it. The array is old-generation from the start and stays put.
   // The PCM is at most twice VOICE_MOST_SAMPLES bytes, and is held twice until this
   // returns. A VM that cannot make an array that size ends the program in its allocator.
   size_t* pcm_array = APITools_MakeByteArray(context, speech.pcm.size());
   size_t* const holder = APITools_GetValueHolder(context, 0, APITOOLS_BYTE_ARRAY);
   if(!pcm_array || !holder) {
      voice_error(context, "no memory for the audio");
      return;
   }
   memcpy(pcm_array + ARRAY_HEADER_OFFSET, speech.pcm.data(), speech.pcm.size());
   holder[0] = (size_t)pcm_array;
   APITools_SetIntValue(context, 6, (size_t)speech.frames);
   APITools_SetIntValue(context, 7, speech.capped ? 1 : 0);
}

// context: [0]=generator
static void voice_close(VMContext& context) {
   const size_t word = APITools_GetIntValue(context, 0);
   APITOOLS_ARGS_OK;
   APITools_CloseHandle(context, VOICE_KIND, word);
}

#endif // VOICE_GENERATOR_CORE_ONLY
