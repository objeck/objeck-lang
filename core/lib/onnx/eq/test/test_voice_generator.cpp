/***************************************************************************
 * Unit tests for voice_generator.h: the two graphs of local speech output
 * run through ONNX Runtime, on the tiny graphs that
 * programs/regression/data/voice/gen_tiny_voice.py writes. No VM and no real
 * model. Build+run, from the repository's root, on Linux x64:
 *
 *   g++ -std=c++23 -Wall -Wextra -O2 -Icore/lib/onnx/eq/cuda/lib/include \
 *     core/lib/onnx/eq/test/test_voice_generator.cpp -o t \
 *     -Lcore/lib/onnx/eq/cuda/lib/x64/lib -lonnxruntime \
 *     -Wl,-rpath,$PWD/core/lib/onnx/eq/cuda/lib/x64/lib
 *   ./t programs/regression/data/voice
 *
 * The tiny flow graph puts 1000 into a frame for each thing it was fed
 * wrongly (the mask, the positions, a cache tensor, text fed twice), keeps a
 * key in its state that only survives when the state is fed back, and reads
 * the voice in the orientation the real graph wants. So the audio below is
 * right only when all of that is. The broken graphs each get one thing wrong,
 * as a graph from a download may, and each must end in its message.
 *
 * Copyright (c) 2026, Randy Hollines
 ***************************************************************************/

#include <onnxruntime_cxx_api.h>

#define VOICE_GENERATOR_CORE_ONLY
#include "../voice_generator.h"

#include <cstdio>
#include <fstream>
#include <limits>
#include <memory>

static int failures = 0;
#define CHECK(cond, msg) do { if(!(cond)) { std::printf("FAIL: %s\n", msg); ++failures; } } while(0)

namespace {

std::string data_dir = "programs/regression/data/voice";
Ort::Env* env = nullptr;

std::unique_ptr<Ort::Session> open_graph(const std::string& name) {
   const std::string path = data_dir + "/" + name;
   // the CPU provider: nothing is appended
   Ort::SessionOptions options;
   options.SetIntraOpNumThreads(1);
#ifdef _WIN32
   const std::wstring wide(path.begin(), path.end());
   return std::unique_ptr<Ort::Session>(new Ort::Session(*env, wide.c_str(), options));
#else
   return std::unique_ptr<Ort::Session>(new Ort::Session(*env, path.c_str(), options));
#endif
}

std::vector<unsigned char> read_bytes(const std::string& name) {
   std::ifstream file(data_dir + "/" + name, std::ios::binary);
   return std::vector<unsigned char>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

// two sessions and a generator over them
struct Voice {
   std::unique_ptr<Ort::Session> flow;
   std::unique_ptr<Ort::Session> decoder;
   VoiceGeneratorState generator;
   std::string error;   // why the graphs were refused

   Voice(const std::string& flow_name, const std::string& decoder_name) {
      try {
         flow = open_graph(flow_name);
         decoder = open_graph(decoder_name);
         generator.flow = flow.get();
         generator.decoder = decoder.get();
         generator.settings.frame_samples = 4;
         error = read_voice_graphs(generator);
         if(error.empty()) {
            const std::vector<unsigned char> bytes = read_bytes("voice.bin");
            error = set_voice(generator, bytes.data(), bytes.size());
         }
      }
      catch(const std::exception& e) {
         error = std::string("exception: ") + e.what();
      }
   }

   // speaks; an exception from ONNX Runtime is a message too, as it is in the library
   std::string speak(const std::vector<int64_t>& text, int64_t frames_after, int64_t max_frames, VoiceSpeech& speech) {
      try {
         return speak_sentence(generator, text, frames_after, max_frames, speech);
      }
      catch(const std::exception& e) {
         return std::string("exception: ") + e.what();
      }
   }
};

bool has(const std::string& text, const char* part) {
   return text.find(part) != std::string::npos;
}

bool near(float left, float right) {
   return std::fabs(left - right) < 1e-5f;
}

int16_t pcm_at(const std::vector<unsigned char>& pcm, size_t sample) {
   return (int16_t)(uint16_t)(pcm[sample * 2] | (pcm[sample * 2 + 1] << 8));
}

// the samples the tiny decoder gives for frame 'index' of a speech with the key 'key' and
// the mixed noise 'mixed'
void want_frame(float key, int64_t index, float mixed, float out[4]) {
   const float a = key * 0.5f + 1.0f;
   const float b = (float)index * 0.5f + 1.0f;
   const float c = mixed * 0.5f + 1.0f;
   out[0] = a * 0.01f;
   out[1] = b * 0.01f;
   out[2] = c * 0.1f;
   out[3] = (a + b + c) * 0.001f;
}

// whether a speech is 'frames' frames of the key, with no noise
bool is_speech(const VoiceSpeech& speech, const std::vector<float>& audio, float key, int64_t frames) {
   if(speech.frames != frames || audio.size() != (size_t)frames * 4 || speech.pcm.size() != audio.size() * 2) {
      return false;
   }
   for(int64_t f = 0; f < frames; ++f) {
      float want[4];
      want_frame(key, f, 0.0f, want);
      for(int i = 0; i < 4; ++i) {
         const size_t at = (size_t)f * 4 + i;
         if(!near(audio[at], want[i]) || std::abs(pcm_at(speech.pcm, at) - voice_pcm16(want[i])) > 1) {
            return false;
         }
      }
   }
   return true;
}

// a graph that has to be refused when it is read, with 'part' in the message
void refused_on_read(const char* flow_name, const char* decoder_name, const char* part) {
   Voice voice(flow_name, decoder_name);
   const bool right = !voice.error.empty() && has(voice.error, part) && !has(voice.error, "exception");
   if(!right) {
      std::printf("FAIL: %s + %s must be refused with \"%s\"; got \"%s\"\n", flow_name, decoder_name, part, voice.error.c_str());
      ++failures;
   }
}

// a graph that is read and has to fail when run, with 'part' in the message
void refused_on_run(const char* flow_name, const char* decoder_name, const std::vector<int64_t>& text, const char* part) {
   Voice voice(flow_name, decoder_name);
   if(!voice.error.empty()) {
      std::printf("FAIL: %s + %s must be read; got \"%s\"\n", flow_name, decoder_name, voice.error.c_str());
      ++failures;
      return;
   }
   VoiceSpeech speech;
   const std::string error = voice.speak(text, 1, 0, speech);
   const bool right = !error.empty() && has(error, part) && !has(error, "exception") && speech.pcm.empty();
   if(!right) {
      std::printf("FAIL: %s + %s must fail with \"%s\"; got \"%s\" and %zu bytes\n", flow_name, decoder_name, part,
                  error.c_str(), speech.pcm.size());
      ++failures;
   }
}

} // namespace

int main(int argc, char** argv) {
   if(argc > 1) {
      data_dir = argv[1];
   }
   if(read_bytes("flow.onnx").empty()) {
      std::printf("FAIL: no tiny graphs in '%s' (pass the folder, or run from the repository's root)\n", data_dir.c_str());
      return 1;
   }
   Ort::Env the_env(ORT_LOGGING_LEVEL_ERROR, "test_voice_generator");
   env = &the_env;

   const std::vector<int64_t> five = { 5 };
   const float key_five = 105.0f;

   // ---- what the graphs say ----
   {
      Voice voice("flow.onnx", "decoder.onnx");
      CHECK(voice.error.empty(), "the tiny graphs are read");
      CHECK(voice.generator.block == 2 && voice.generator.latent == 3, "the block and the frame size come from the graph");
      CHECK(voice.generator.voice_size == 4, "the voice size comes from the graph");
      CHECK(voice.generator.caches.size() == 4, "four KV cache tensors");
      CHECK(voice.generator.caches.size() == 4 && voice.generator.caches[0].heads == 2 && voice.generator.caches[0].size == 2,
            "the cache's heads and size come from the graph");
      CHECK(voice.generator.has_mask && voice.generator.has_positions, "the mask and the positions are seen");
      CHECK(voice.generator.has_frame_count && voice.generator.has_lengths, "the decoder's frame count and lengths are seen");
      CHECK(voice.generator.voice_frames == 4, "the voice has 4 frames");
   }

   // ---- a sentence ----

   // the key is 105, so the end-of-speech value rises at frame 5; one frame after it is
   // kept: 7 frames, from 4 runs of 2
   {
      Voice voice("flow.onnx", "decoder.onnx");
      VoiceSpeech speech;
      std::vector<float> audio, latents;
      speech.audio = &audio;
      speech.latents = &latents;
      const std::string error = voice.speak(five, 1, 0, speech);
      CHECK(error.empty(), "a sentence is spoken");
      if(!error.empty()) {
         std::printf("      (%s)\n", error.c_str());
      }
      CHECK(speech.runs == 4, "7 frames take 4 runs of the flow graph");
      CHECK(!speech.capped, "the model ended it");
      CHECK(speech.stop_at.size() == 1 && speech.stop_at[0] == 7, "the stop is at 7 frames");
      CHECK(latents.size() == 21, "7 frames of 3 values went to the decoder");
      // 53.5 is half the key plus 1: the key is in every frame only when the state is fed
      // back and the voice was turned; the index has no 1000 in it only when the mask, the
      // positions and the cache were right
      bool frames_right = latents.size() == 21;
      for(size_t f = 0; frames_right && f < 7; ++f) {
         frames_right = latents[f * 3] == 53.5f && latents[f * 3 + 1] == (float)f * 0.5f + 1.0f && latents[f * 3 + 2] == 1.0f;
      }
      CHECK(frames_right, "every frame holds the key, its index and no noise");
      CHECK(is_speech(speech, audio, key_five, 7), "the PCM is the decoder's samples for those 7 frames");

      // again, on the same generator: nothing of the first sentence is left
      VoiceSpeech again;
      std::vector<float> audio_again;
      again.audio = &audio_again;
      CHECK(voice.speak(five, 1, 0, again).empty() && again.pcm == speech.pcm, "the same sentence again is the same audio");

      // another text with the same sum, and a longer tail
      VoiceSpeech other;
      std::vector<float> audio_other;
      other.audio = &audio_other;
      CHECK(voice.speak({ 3, 2 }, 3, 0, other).empty(), "a text of two tokens is spoken");
      CHECK(is_speech(other, audio_other, key_five, 9), "the end at frame 5 with 3 frames after it is 9 frames");
      CHECK(other.runs == 5, "9 frames take 5 runs");

      // no tail, the stop inside a block
      VoiceSpeech cut;
      std::vector<float> audio_cut;
      cut.audio = &audio_cut;
      CHECK(voice.speak({ 4 }, 0, 0, cut).empty(), "a text that ends at frame 4 is spoken");
      CHECK(is_speech(cut, audio_cut, 104.0f, 5), "the end at frame 4 with no tail is 5 frames");
      CHECK(cut.runs == 3, "of which the sixth is made and dropped");
   }

   // a graph with no mask and no positions, that gives the new block alone; a decoder
   // with no frame count and no lengths, that gives [1, samples]
   {
      Voice voice("flow_plain.onnx", "decoder_plain.onnx");
      CHECK(voice.error.empty(), "the plain graphs are read");
      CHECK(!voice.generator.has_mask && !voice.generator.has_positions, "no mask and no positions");
      CHECK(!voice.generator.has_frame_count && !voice.generator.has_lengths, "no frame count and no lengths");
      VoiceSpeech speech;
      std::vector<float> audio;
      speech.audio = &audio;
      CHECK(voice.speak(five, 1, 0, speech).empty(), "a sentence is spoken on the plain graphs");
      CHECK(is_speech(speech, audio, key_five, 7), "and it is the same audio");
   }

   // ---- the noise ----
   {
      Voice voice("flow.onnx", "decoder.onnx");
      voice.generator.settings.temperature = 0.3;
      voice.generator.seed = 1234;

      VoiceSpeech speech;
      std::vector<float> latents;
      speech.latents = &latents;
      CHECK(voice.speak(five, 1, 0, speech).empty(), "a sentence is spoken with noise");

      // the graph mixes each frame's noise into its third value; the noise is one stream
      // from the seed, a block (2 frames of 3) a run
      VoiceRandom random(1234);
      std::vector<float> noise(4 * 6);
      for(int run = 0; run < 4; ++run) {
         voice_noise(random, noise.data() + run * 6, 6, 0.3);
      }
      bool mixed_right = latents.size() == 21;
      bool any_noise = false;
      for(size_t f = 0; mixed_right && f < 7; ++f) {
         const float mixed = noise[f * 3] + 2.0f * noise[f * 3 + 1] + 4.0f * noise[f * 3 + 2];
         mixed_right = near(latents[f * 3 + 2], mixed * 0.5f + 1.0f) && latents[f * 3] == 53.5f;
         any_noise = any_noise || std::fabs(mixed) > 0.01f;
      }
      CHECK(mixed_right && any_noise, "each frame got its own noise from the seeded stream");

      VoiceSpeech again;
      CHECK(voice.speak(five, 1, 0, again).empty() && again.pcm == speech.pcm, "the same seed is the same audio");
      voice.generator.seed = 1235;
      VoiceSpeech other;
      CHECK(voice.speak(five, 1, 0, other).empty() && other.pcm != speech.pcm && other.pcm.size() == speech.pcm.size(),
            "another seed is other audio of the same length");
   }

   // ---- the fade ----
   {
      Voice voice("flow.onnx", "decoder.onnx");
      voice.generator.settings.fade_in = 3;
      VoiceSpeech speech;
      std::vector<float> audio;
      speech.audio = &audio;
      CHECK(voice.speak(five, 1, 0, speech).empty() && audio.size() == 28, "a sentence is spoken with a fade");
      CHECK(speech.pcm.size() == 56 && speech.frames == 7, "and it is all there: 28 samples of PCM");
      if(audio.size() == 28 && speech.pcm.size() == 56) {
         CHECK(pcm_at(speech.pcm, 0) == 0, "the first sample is silent");
         CHECK(std::abs(pcm_at(speech.pcm, 1) - voice_pcm16(audio[1] * 0.5f)) <= 1, "the second is at half");
         CHECK(pcm_at(speech.pcm, 2) == voice_pcm16(audio[2]), "the third is whole");
         CHECK(pcm_at(speech.pcm, 4) == voice_pcm16(audio[4]), "and the rest is untouched");
      }
   }

   // ---- an end that never comes ----
   {
      Voice voice("flow.onnx", "decoder.onnx");
      VoiceSpeech speech;
      std::vector<float> audio;
      speech.audio = &audio;
      // the key is 1000: the end would be at frame 900. One token may take 30 frames.
      CHECK(voice.speak({ 900 }, 1, 0, speech).empty(), "a speech with no end is still spoken");
      CHECK(speech.frames == 30 && speech.capped, "it is cut at the 30 frames one token may take, and says so");
      CHECK(speech.runs == 15 && speech.stop_at.empty(), "after 15 runs, with no stop");
      CHECK(is_speech(speech, audio, 1000.0f, 30), "and what was made is right");

      VoiceSpeech limited;
      CHECK(voice.speak({ 900 }, 1, 9, limited).empty() && limited.frames == 9 && limited.capped && limited.runs == 5,
            "the caller's limit of 9 frames is 5 runs and 9 frames");
      VoiceSpeech absurd;
      CHECK(voice.speak({ 900 }, 1, INT64_MAX, absurd).empty() && absurd.frames == 902 && !absurd.capped,
            "with room for it the speech ends itself, at frame 900");
      // the end would be at frame 4900
      VoiceSpeech longest;
      CHECK(voice.speak({ 5000 }, 1, INT64_MAX, longest).empty() && longest.frames == VOICE_MOST_FRAMES && longest.capped,
            "an absurd limit is held to the most frames there may be");
      CHECK(longest.pcm.size() == (size_t)VOICE_MOST_FRAMES * 4 * 2, "and the audio is that long, no longer");
   }

   // ---- a result that is used again holds one sentence, never two ----
   {
      Voice voice("flow.onnx", "decoder.onnx");
      VoiceSpeech speech;
      CHECK(voice.speak(five, 1, 0, speech).empty() && speech.runs == 4 && speech.frames == 7, "a first sentence: 4 runs");
      CHECK(voice.speak(five, 1, 0, speech).empty() && speech.runs == 4 && speech.frames == 7, "the second, in the same result: 4 runs, not 8");
      CHECK(voice.speak({ 900 }, 1, 9, speech).empty() && speech.capped && speech.stop_at.empty(), "a capped sentence says so");
      CHECK(voice.speak(five, 1, 0, speech).empty() && !speech.capped && speech.stop_at.size() == 1, "and the next one does not");
      CHECK(!voice.speak({}, 1, 0, speech).empty(), "a refused text fails");
      CHECK(speech.pcm.empty() && speech.frames == 0 && speech.runs == 0 && speech.stop_at.empty() && !speech.capped,
            "and leaves nothing of the sentence before it");
      CHECK(voice.speak(five, 1, 0, speech).empty() && speech.frames == 7, "a sentence is spoken");
      CHECK(!voice.speak({ 251 }, 1, 0, speech).empty() && speech.pcm.empty() && speech.frames == 0,
            "a sentence that fails in the graph leaves nothing either");
   }

   // ---- what the tests ask to see is this sentence's too ----
   {
      Voice voice("flow.onnx", "decoder.onnx");
      VoiceSpeech speech;
      std::vector<float> audio, latents;
      speech.audio = &audio;
      speech.latents = &latents;
      CHECK(voice.speak(five, 1, 0, speech).empty() && audio.size() == 28 && latents.size() == 21, "a sentence, its samples and its frames");
      CHECK(!voice.speak({}, 1, 0, speech).empty(), "a refused text fails");
      CHECK(audio.empty() && latents.empty(), "and the samples and frames of the sentence before it are gone");
      CHECK(speech.audio == &audio && speech.latents == &latents, "they are still where the next sentence's go");
      CHECK(voice.speak(five, 1, 0, speech).empty() && audio.size() == 28 && latents.size() == 21, "a sentence again");
      CHECK(!voice.speak({ 251 }, 1, 0, speech).empty() && audio.empty() && latents.empty(),
            "a sentence that fails in the graph leaves none either");
   }

   // ---- a decoder whose tensor is longer than the speech ----
   {
      // 28 samples and 4 more that its length leaves out
      Voice voice("flow.onnx", "decoder_padded.onnx");
      CHECK(voice.error.empty(), "the padded decoder is read");
      VoiceSpeech speech;
      std::vector<float> audio;
      speech.audio = &audio;
      CHECK(voice.speak(five, 1, 0, speech).empty(), "a sentence is spoken on the padded decoder");
      CHECK(speech.pcm.size() == 56 && audio.size() == 28, "28 samples are 56 bytes: what is past the length is left out");
      CHECK(is_speech(speech, audio, key_five, 7), "and they are the speech");
   }

   // ---- more audio than one sentence may be ----
   {
      // 902 frames of 48000 samples would be 43 million samples; the decoder is not asked
      Voice voice("flow.onnx", "decoder.onnx");
      voice.generator.settings.frame_samples = VOICE_MOST_FRAME_SAMPLES;
      VoiceSpeech speech;
      const std::string error = voice.speak({ 900 }, 1, INT64_MAX, speech);
      CHECK(has(error, "the most in one sentence is") && has(error, "43296000 samples") && speech.pcm.empty(),
            "a speech longer than the most samples of a sentence is refused");
      if(!has(error, "the most in one sentence is")) {
         std::printf("      (%s)\n", error.c_str());
      }
   }

   // ---- what the model says that is not a number ----
   refused_on_run("flow.onnx", "decoder.onnx", { 250 }, "end-of-speech value is not a number");
   refused_on_run("flow.onnx", "decoder.onnx", { 252 }, "end-of-speech value is not a number");
   refused_on_run("flow.onnx", "decoder.onnx", { 251 }, "audio frame that is not a number");
   refused_on_run("flow.onnx", "decoder_bad_nan.onnx", five, "sample that is not a number");
   // the frames and the end are right; what the next run would be fed is not
   refused_on_run("flow_bad_nan_state.onnx", "decoder.onnx", five, "'present.audio_latents' holds a value that is not a number");
   refused_on_run("flow_bad_nan_cache.onnx", "decoder.onnx", five, "'present.0.value' holds a value that is not a number");

   // ---- a generator still works after a failure ----
   {
      Voice voice("flow.onnx", "decoder.onnx");
      VoiceSpeech failed, speech;
      std::vector<float> audio;
      speech.audio = &audio;
      CHECK(!voice.speak({ 251 }, 1, 0, failed).empty(), "a broken sentence fails");
      CHECK(voice.speak(five, 1, 0, speech).empty() && is_speech(speech, audio, key_five, 7), "and the next one is right");
   }

   // ---- texts that are refused ----
   {
      Voice voice("flow.onnx", "decoder.onnx");
      voice.generator.settings.vocabulary = 300;
      VoiceSpeech speech;
      CHECK(has(voice.speak({}, 1, 0, speech), "no tokens"), "an empty text is refused");
      CHECK(has(voice.speak({ 5, -1 }, 1, 0, speech), "token id -1"), "a negative token id is refused");
      CHECK(has(voice.speak({ 300 }, 1, 0, speech), "token id 300"), "a token id the model does not have is refused");
      CHECK(voice.speak({ 299 }, 1, 2, speech).empty(), "the last id it has is not");
      CHECK(has(voice.speak(std::vector<int64_t>((size_t)VOICE_MOST_TEXT + 1, 1), 1, 0, speech), "the most in one sentence"),
            "a text longer than the limit is refused");
      CHECK(has(voice.speak(five, -1, 0, speech), "negative"), "a negative tail is refused");
      CHECK(has(voice.speak(five, 1, -1, speech), "negative"), "a negative limit is refused");
   }

   // ---- voices that are refused ----
   {
      Voice voice("flow.onnx", "decoder.onnx");
      std::vector<unsigned char> bytes = read_bytes("voice.bin");
      CHECK(bytes.size() == 64, "the tiny voice is 64 bytes");
      CHECK(has(set_voice(voice.generator, bytes.data(), 0), "empty"), "an empty voice is refused");
      CHECK(has(set_voice(voice.generator, bytes.data(), 63), "32-bit"), "a voice of 63 bytes is refused");
      CHECK(has(set_voice(voice.generator, bytes.data(), 60), "whole number of frames"), "a voice of 15 values is refused");
      std::vector<unsigned char> broken = bytes;
      const float nan = std::numeric_limits<float>::quiet_NaN();
      std::memcpy(broken.data() + 20, &nan, 4);
      CHECK(has(set_voice(voice.generator, broken.data(), broken.size()), "not a number"), "a voice with a NaN is refused");

      // the voice that was set is still the voice
      VoiceSpeech speech;
      std::vector<float> audio;
      speech.audio = &audio;
      CHECK(voice.speak(five, 1, 0, speech).empty() && is_speech(speech, audio, key_five, 7), "a refused voice leaves the one before it");

      // a longer voice: 8 frames, the first value of each 12.5, so the key is the same
      std::vector<unsigned char> longer(4 * 8 * 4);
      for(size_t i = 0; i < 32; ++i) {
         const float value = i < 8 ? 12.5f : 7.0f;
         std::memcpy(longer.data() + i * 4, &value, 4);
      }
      CHECK(set_voice(voice.generator, longer.data(), longer.size()).empty() && voice.generator.voice_frames == 8, "a voice of 8 frames is set");
      VoiceSpeech long_speech;
      std::vector<float> long_audio;
      long_speech.audio = &long_audio;
      CHECK(voice.speak(five, 1, 0, long_speech).empty() && is_speech(long_speech, long_audio, key_five, 7),
            "and its positions and cache are right too");
   }
   {
      Voice voice("flow.onnx", "decoder.onnx");
      voice.generator.voice.clear();
      voice.generator.voice_frames = 0;
      VoiceSpeech speech;
      CHECK(has(voice.speak(five, 1, 0, speech), "no voice"), "speaking with no voice is refused");
   }

   // ---- flow graphs that are refused when read ----
   refused_on_read("flow_bad_input.onnx", "decoder.onnx", "wants the input 'speaker_id'");
   refused_on_read("flow_bad_fp16.onnx", "decoder.onnx", "'noise' is FP16");
   refused_on_read("flow_bad_fp16_cache.onnx", "decoder.onnx", "'past_key_values.0.key' is FP16");
   refused_on_read("flow_bad_no_noise.onnx", "decoder.onnx", "no 'noise' input");
   refused_on_read("flow_bad_open_block.onnx", "decoder.onnx", "how many frames a run makes");
   refused_on_read("flow_bad_open_voice.onnx", "decoder.onnx", "size of a voice frame");
   refused_on_read("flow_bad_no_end.onnx", "decoder.onnx", "no 'eos_logits' output");
   refused_on_read("flow_bad_no_present.onnx", "decoder.onnx", "no output 'present.1.value'");
   refused_on_read("flow_bad_no_state.onnx", "decoder.onnx", "no 'past_key_values.audio_latents' input");
   refused_on_read("flow_bad_batch.onnx", "decoder.onnx", "'input_ids' has no batch of one");
   refused_on_read("flow_bad_frames_type.onnx", "decoder.onnx", "'audio_latents' is not FP32");
   refused_on_read("flow_bad_zero_text.onnx", "decoder.onnx", "'input_ids' has a fixed length");
   refused_on_read("flow_bad_zero_batch.onnx", "decoder.onnx", "'input_ids' has no batch of one");
   refused_on_read("flow_bad_wide_cache.onnx", "decoder.onnx", "head size of its KV cache 'past_key_values.0.key'");
   refused_on_read("flow_bad_many_heads.onnx", "decoder.onnx", "head count of its KV cache 'past_key_values.0.key'");
   refused_on_read("flow_bad_big_cache.onnx", "decoder.onnx", "KV cache could grow to");
   // 256 MB when it is counted once; the cache that is fed and the one that comes back are both held
   refused_on_read("flow_bad_two_caches.onnx", "decoder.onnx", "KV cache could grow to");
   // the two graphs the wrong way round
   refused_on_read("decoder.onnx", "flow.onnx", "wants the input 'audio_latents'");

   // ---- flow graphs that say one thing and give another ----
   refused_on_run("flow_bad_short_frames.onnx", "decoder.onnx", five, "'audio_latents' came back with a shape");
   refused_on_run("flow_bad_long_cache.onnx", "decoder.onnx", five, "'present.0.value' does not hold the cache of 7 positions");
   refused_on_run("flow_bad_short_state.onnx", "decoder.onnx", five, "'present.audio_latents' does not hold 4 frames");
   refused_on_run("flow_bad_end_size.onnx", "decoder.onnx", five, "'eos_logits' came back with a shape");

   // ---- decoders that are refused when read ----
   refused_on_read("flow.onnx", "decoder_bad_input.onnx", "wants the input 'speaker_id'");
   refused_on_read("flow.onnx", "decoder_bad_latent.onnx", "frames of 5 values and the flow graph makes them of 3");
   refused_on_read("flow.onnx", "decoder_bad_no_audio.onnx", "no 'audio_values' output");
   refused_on_read("flow.onnx", "decoder_bad_type.onnx", "'audio_values' is not FP32");

   // ---- decoders that say one thing and give another ----
   // 100 times the samples the tensor holds: a length that would be read far past its end
   refused_on_run("flow.onnx", "decoder_bad_lying.onnx", five, "gave 2800 samples in a tensor of 28");
   refused_on_run("flow.onnx", "decoder_bad_negative.onnx", five, "'audio_lengths' is negative");
   refused_on_run("flow.onnx", "decoder_bad_short.onnx", five, "gave 27 samples in a tensor of 27 for 7 frames");
   refused_on_run("flow.onnx", "decoder_bad_channels.onnx", five, "something other than FP32 [1, 1, samples]");

   // a frame size that is not known: the short decoder's 27 samples are taken, and no more
   {
      Voice voice("flow.onnx", "decoder_bad_short.onnx");
      voice.generator.settings.frame_samples = 0;
      VoiceSpeech speech;
      CHECK(voice.speak(five, 1, 0, speech).empty() && speech.pcm.size() == 54, "with no frame size, 27 samples are 54 bytes");
   }

   if(failures == 0) {
      std::printf("voice generator: all checks passed\n");
      return 0;
   }
   std::printf("voice generator: %d check(s) FAILED\n", failures);
   return 1;
}
