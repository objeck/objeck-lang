#pragma once

//
// The rules of local speech output (API.Onnx voice generator): everything about turning
// a text's tokens into PCM that is not a call into ONNX Runtime.
//
//   the noise    a flow model draws each frame from Gaussian noise. It comes from the
//                generator below, not from <random>, so one seed gives the same noise,
//                bit for bit, on every platform and compiler
//   the stop     the model raises an end-of-speech value; a few frames later the audio ends
//   the cap      how many frames a text may take when that value never comes
//   the voice    a voice file is checked and turned before it is fed
//   the audio    fade, and float samples to 16-bit PCM
//
// No VM code and no ONNX Runtime: test/test_voice_rules.cpp builds this file alone.
// Graph outputs and voice files come from a download, so every function here takes
// sizes it does not trust.
//

// The checks for values that are not numbers are the point of this file, and a compiler
// told that there are none removes them (measured: the tests hang or crash under GCC's
// -ffast-math). The noise would also stop being the same on every platform.
#if (defined(__FINITE_MATH_ONLY__) && __FINITE_MATH_ONLY__) || defined(__FAST_MATH__) || defined(_M_FP_FAST)
#error "voice_rules.h cannot be built with fast floating-point math (-ffast-math, -ffinite-math-only, /fp:fast)"
#endif

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------------
// Limits. A model that asks for more than these is refused, whatever its files say.
// ---------------------------------------------------------------------------------

static constexpr int64_t VOICE_MOST_FRAMES = 4096;          // 5.5 minutes at 12.5 frames a second
static constexpr int64_t VOICE_MOST_TEXT = 2048;            // tokens of one sentence
static constexpr int64_t VOICE_MOST_VOICE_FRAMES = 2048;    // frames of a voice prompt
static constexpr int64_t VOICE_MOST_VOICE_SIZE = 2048;      // values of one voice frame
static constexpr int64_t VOICE_MOST_LATENT = 256;           // values of one audio frame
static constexpr int64_t VOICE_MOST_BLOCK = 64;             // frames the graph makes in a run
static constexpr int64_t VOICE_MOST_FRAME_SAMPLES = 48000;  // samples the decoder may give for a frame
static constexpr int64_t VOICE_MOST_FADE = 48000 * 10;      // samples of a fade

// The audio of one sentence: 64 MB as 16-bit PCM, which is 23 minutes at 24 kHz. The
// longest speech of the export this was written for is a quarter of it.
static constexpr int64_t VOICE_MOST_SAMPLES = 32LL * 1024 * 1024;

// The KV cache is the one thing that grows with every run, and ONNX Runtime holds two of
// it at once: the one it was fed and the one it gives back. The budget is for both. The
// export this was written for has 12 tensors of 8 heads of 64 values, which is 384 MB of
// it at the longest sentence there may be.
static constexpr int64_t VOICE_MOST_CACHES = 128;           // KV cache tensors
static constexpr int64_t VOICE_MOST_HEADS = 64;             // heads of one of them
static constexpr int64_t VOICE_MOST_HEAD_SIZE = 1024;       // values of one head
static constexpr int64_t VOICE_MOST_CACHE_BYTES = 512LL * 1024 * 1024;   // all of them, twice, at the longest sentence

// The bytes the KV cache takes once a sentence is as long as it may get, the cache that
// is fed and the one that comes back together: 'values' is the sum, over the tensors, of
// heads times head size, and 'block' the frames a run makes. -1 for sizes that cannot be
// right.
static inline int64_t voice_cache_bytes(int64_t values, int64_t block) {
   const int64_t most_values = VOICE_MOST_CACHES * VOICE_MOST_HEADS * VOICE_MOST_HEAD_SIZE;
   if(values < 0 || values > most_values || block < 0 || block > VOICE_MOST_BLOCK) {
      return -1;
   }
   const int64_t positions = VOICE_MOST_VOICE_FRAMES + VOICE_MOST_TEXT + VOICE_MOST_FRAMES + block;
   return values * positions * (int64_t)sizeof(float) * 2;
}

// ---------------------------------------------------------------------------------
// The noise
// ---------------------------------------------------------------------------------

// A product or a sum that is stored before it is used. Compilers for ARM64 fuse
// "a * b + c" into one instruction that rounds once, and x64 compilers usually do
// not, which is a different last bit; a value that went through memory cannot be fused.
// Division and square root are rounded the same way everywhere.
static inline double voice_exact(double value) {
   volatile double stored = value;
   return stored;
}

// SplitMix64: 64 bits of state, every seed a full-period stream
struct VoiceRandom {
   uint64_t state = 0;

   explicit VoiceRandom(uint64_t seed = 0) : state(seed) {}

   uint64_t next() {
      state += 0x9E3779B97F4A7C15ULL;
      uint64_t z = state;
      z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
      z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
      return z ^ (z >> 31);
   }

   // in (-1, 1): 53 bits, so every step below is exact
   double unit() {
      const double fraction = (double)(next() >> 11) * (1.0 / 9007199254740992.0);
      return fraction * 2.0 - 1.0;
   }
};

// The natural logarithm of a value in (0, 1], from +, -, *, / alone: the C library's
// log is not the same function on every platform. Good to about 1e-11, far below what
// a 32-bit sample holds.
static inline double voice_log(double value) {
   static constexpr double LN2 = 0.6931471805599453;
   static constexpr double SQRT_HALF = 0.7071067811865476;

   int exponent = 0;
   double mantissa = std::frexp(value, &exponent);   // exact
   if(mantissa < SQRT_HALF) {
      mantissa *= 2.0;
      --exponent;
   }
   // ln m = 2 atanh z, z = (m - 1) / (m + 1), |z| < 0.172
   const double z = (mantissa - 1.0) / (mantissa + 1.0);
   const double z2 = voice_exact(z * z);
   double sum = 1.0 / 15.0;
   static constexpr double ODD[] = { 13.0, 11.0, 9.0, 7.0, 5.0, 3.0, 1.0 };
   for(double odd : ODD) {
      sum = voice_exact(sum * z2);
      sum = voice_exact(sum + 1.0 / odd);
   }
   double result = voice_exact(2.0 * z);
   result = voice_exact(result * sum);
   return voice_exact((double)exponent * LN2) + result;
}

// 'count' values of Gaussian noise with the variance 'temperature' (the standard
// deviation is its square root, as the reference runtimes scale it). The polar method:
// no sine or cosine. A temperature of 0, or one that is not a number, gives zeros and
// leaves the generator where it was.
//
// A value too small for a normal float is zero. A thread set to flush such values would
// make it zero and another would not, and one seed has to give the same bits on both.
static inline float voice_noise_value(double value) {
   return std::fabs(value) < (double)std::numeric_limits<float>::min() ? 0.0f : (float)value;
}

static inline void voice_noise(VoiceRandom& random, float* out, size_t count, double temperature) {
   if(!out) {
      return;
   }
   if(!(temperature > 0.0) || !std::isfinite(temperature)) {
      for(size_t i = 0; i < count; ++i) {
         out[i] = 0.0f;
      }
      return;
   }

   const double scale = std::sqrt(temperature);
   size_t made = 0;
   while(made < count) {
      // a pair inside the unit circle: 79 in 100 are, so the limit is never met
      double u = 0.0, v = 0.0, s = 0.0;
      bool inside = false;
      for(int tries = 0; tries < 256 && !inside; ++tries) {
         u = random.unit();
         v = random.unit();
         s = voice_exact(u * u);
         const double t = voice_exact(v * v);
         s = voice_exact(s + t);
         inside = s > 0.0 && s < 1.0;
      }
      if(!inside) {
         out[made++] = 0.0f;
         continue;
      }

      double factor = voice_exact(-2.0 * voice_log(s));
      factor = std::sqrt(factor / s);
      const double first = voice_exact(u * factor);
      const double second = voice_exact(v * factor);
      out[made++] = voice_noise_value(voice_exact(first * scale));
      if(made < count) {
         out[made++] = voice_noise_value(voice_exact(second * scale));
      }
   }
}

// ---------------------------------------------------------------------------------
// The settings
// ---------------------------------------------------------------------------------

struct VoiceSettings {
   double temperature = 0.0;          // the noise's variance; 0 is no noise
   double end_threshold = 4.0;        // an end-of-speech value above this ends the speech
   int64_t frames_before_end = 0;     // frames in which that value is not looked at
   double frame_rate = 12.5;          // frames a second
   int64_t frame_samples = 0;         // samples the decoder gives for a frame; 0: not known
   int64_t fade_in = 0;               // samples faded in at the start of each sentence
   int64_t vocabulary = 0;            // token ids the model has; 0: not known
};

// nullptr, or why the settings cannot be used
static inline const char* check_voice_settings(const VoiceSettings& settings) {
   if(!std::isfinite(settings.temperature) || settings.temperature < 0.0 || settings.temperature > 4.0) {
      return "the temperature is not between 0 and 4";
   }
   if(!std::isfinite(settings.end_threshold)) {
      return "the end-of-speech threshold is not a number";
   }
   if(settings.frames_before_end < 0 || settings.frames_before_end > VOICE_MOST_FRAMES) {
      return "the count of frames before the end of speech may show is out of range";
   }
   if(!std::isfinite(settings.frame_rate) || settings.frame_rate < 1.0 || settings.frame_rate > 1000.0) {
      return "the frame rate is not between 1 and 1000 frames a second";
   }
   if(settings.frame_samples < 0 || settings.frame_samples > VOICE_MOST_FRAME_SAMPLES) {
      return "the count of samples in a frame is out of range";
   }
   if(settings.fade_in < 0 || settings.fade_in > VOICE_MOST_FADE) {
      return "the fade is out of range";
   }
   if(settings.vocabulary < 0) {
      return "the vocabulary size is negative";
   }
   return nullptr;
}

// ---------------------------------------------------------------------------------
// The cap and the stop
// ---------------------------------------------------------------------------------

// The most frames a text of 'text_tokens' tokens is given when the caller names no
// limit: ceil((tokens / 3 + 2) * frame_rate), the reference runtimes' budget. Never
// below 1 and never above VOICE_MOST_FRAMES. 'asked' above 0 is the caller's own limit.
static inline int64_t voice_frame_cap(int64_t text_tokens, double frame_rate, int64_t asked) {
   if(asked > 0) {
      return asked < VOICE_MOST_FRAMES ? asked : VOICE_MOST_FRAMES;
   }
   if(text_tokens < 0) {
      text_tokens = 0;
   }
   if(text_tokens > VOICE_MOST_TEXT) {
      text_tokens = VOICE_MOST_TEXT;
   }
   if(!std::isfinite(frame_rate) || frame_rate < 1.0) {
      frame_rate = 1.0;
   }
   if(frame_rate > 1000.0) {
      frame_rate = 1000.0;
   }
   const double third = (double)text_tokens / 3.0;
   const double seconds = voice_exact(third + 2.0);
   const double frames = std::ceil(voice_exact(seconds * frame_rate));
   if(!(frames >= 1.0)) {
      return 1;
   }
   if(frames >= (double)VOICE_MOST_FRAMES) {
      return VOICE_MOST_FRAMES;
   }
   return (int64_t)frames;
}

// How many frames follow the frame that ended the speech: a text of a few words is
// cut off too early by the count that suits a sentence.
static inline int64_t voice_frames_after_end(int64_t words, int64_t short_text_words, int64_t short_text_frames,
                                             int64_t frames) {
   const int64_t chosen = words <= short_text_words ? short_text_frames : frames;
   if(chosen < 0) {
      return 0;
   }
   return chosen > VOICE_MOST_FRAMES ? VOICE_MOST_FRAMES : chosen;
}

// The countdown to the end of a sentence
struct VoiceStop {
   int64_t cap = 1;            // frames the text may take
   int64_t frames_after = 0;   // frames kept after the one that ended the speech
   int64_t stop_frame = -1;    // the frame count the speech ends at; -1 until it is known
   bool capped = false;        // true when the cap, not the model, ended it
};

static inline VoiceStop voice_stop_start(int64_t cap, int64_t frames_after) {
   VoiceStop stop;
   stop.cap = cap < 1 ? 1 : (cap > VOICE_MOST_FRAMES ? VOICE_MOST_FRAMES : cap);
   stop.frames_after = frames_after < 0 ? 0 : (frames_after > VOICE_MOST_FRAMES ? VOICE_MOST_FRAMES : frames_after);
   return stop;
}

// whether another run of the graph is wanted after 'frames' frames
static inline bool voice_stop_wants_more(const VoiceStop& stop, int64_t frames) {
   const int64_t limit = (stop.stop_frame >= 0 && stop.stop_frame < stop.cap) ? stop.stop_frame : stop.cap;
   return frames >= 0 && frames < limit;
}

// Looks at the end-of-speech values of the 'count' frames a run made, the first of them
// being frame 'frames'. The first value above the threshold, at or after
// frames_before_end, sets the stop. False when a value is not a number: comparing one
// is always false, so the speech would run to its cap on a model that is broken.
static inline bool voice_stop_scan(VoiceStop& stop, const float* values, size_t count, int64_t frames,
                                   const VoiceSettings& settings) {
   if(!values && count) {
      return false;
   }
   for(size_t i = 0; i < count; ++i) {
      if(!std::isfinite(values[i])) {
         return false;
      }
   }
   if(stop.stop_frame >= 0 || frames < 0) {
      return true;
   }
   for(size_t i = 0; i < count; ++i) {
      const int64_t frame = frames + (int64_t)i;
      if(frame >= settings.frames_before_end && (double)values[i] > settings.end_threshold) {
         stop.stop_frame = frame + stop.frames_after + 1;
         break;
      }
   }
   return true;
}

// How many of the 'frames' frames made are spoken. Sets 'capped' when the model never
// ended the speech itself.
static inline int64_t voice_stop_frames(VoiceStop& stop, int64_t frames) {
   int64_t kept = frames < 0 ? 0 : frames;
   if(stop.stop_frame >= 0 && stop.stop_frame < kept) {
      kept = stop.stop_frame;
   }
   if(stop.cap < kept) {
      kept = stop.cap;
   }
   stop.capped = stop.stop_frame < 0 || stop.stop_frame > stop.cap;
   return kept;
}

// ---------------------------------------------------------------------------------
// The voice
// ---------------------------------------------------------------------------------

// whether every one of 'count' values is a number
static inline bool voice_all_finite(const float* values, size_t count) {
   if(!values) {
      return count == 0;
   }
   for(size_t i = 0; i < count; ++i) {
      if(!std::isfinite(values[i])) {
         return false;
      }
   }
   return true;
}

// A voice file is raw little-endian 32-bit floats, [voice_size, frames], one row for
// each value of a frame. The graph wants [frames, voice_size]. Fills 'out' with the
// turned voice and gives an empty text, or says why the file is not a voice.
static inline std::string voice_read_file(const unsigned char* bytes, size_t byte_count, int64_t voice_size,
                                          std::vector<float>& out, int64_t& frames) {
   out.clear();
   frames = 0;
   if(voice_size < 1 || voice_size > VOICE_MOST_VOICE_SIZE) {
      return "the model's voice size is out of range";
   }
   if(!bytes || byte_count == 0) {
      return "the voice is empty";
   }
   if(byte_count % sizeof(float) != 0) {
      return "the voice's size is not a whole number of 32-bit values";
   }
   const size_t values = byte_count / sizeof(float);
   const size_t size = (size_t)voice_size;
   if(values % size != 0) {
      return "the voice's size is not a whole number of frames of " + std::to_string(voice_size) + " values";
   }
   const size_t count = values / size;
   if(count > (size_t)VOICE_MOST_VOICE_FRAMES) {
      return "the voice has " + std::to_string(count) + " frames; the most is " +
         std::to_string(VOICE_MOST_VOICE_FRAMES);
   }

   out.resize(values);
   for(size_t row = 0; row < size; ++row) {
      for(size_t frame = 0; frame < count; ++frame) {
         const unsigned char* at = bytes + (row * count + frame) * sizeof(float);
         const uint32_t bits = (uint32_t)at[0] | ((uint32_t)at[1] << 8) | ((uint32_t)at[2] << 16) | ((uint32_t)at[3] << 24);
         float value;
         std::memcpy(&value, &bits, sizeof(value));
         if(!std::isfinite(value)) {
            out.clear();
            return "the voice holds a value that is not a number";
         }
         out[frame * size + row] = value;
      }
   }
   frames = (int64_t)count;
   return std::string();
}

// ---------------------------------------------------------------------------------
// The audio
// ---------------------------------------------------------------------------------

// How many samples of what the decoder gave are the speech of 'frames' frames; -1 for
// an answer that cannot be right. 'tensor_samples' is what the tensor really holds and
// 'said' the length the decoder reports beside it (below 0: it reports none), which a
// real decoder puts above the tensor's size when it is asked for more frames than it
// was fed.
static inline int64_t voice_audio_samples(int64_t tensor_samples, int64_t said, int64_t frames, int64_t frame_samples) {
   if(frames < 1 || frames > VOICE_MOST_FRAMES || tensor_samples < 1 || tensor_samples > VOICE_MOST_SAMPLES ||
      frame_samples > VOICE_MOST_FRAME_SAMPLES) {
      return -1;
   }
   const int64_t length = said < 0 ? tensor_samples : said;
   if(length < 1 || length > tensor_samples) {
      return -1;
   }
   if(frame_samples > 0) {
      return length == frames * frame_samples ? length : -1;
   }
   return length <= frames * VOICE_MOST_FRAME_SAMPLES ? length : -1;
}

// A linear fade over the first 'length' samples, from silence to full (the weights
// torch.linspace(0, 1, length) gives); with 'out' set, over the last 'length' samples,
// from full to silence.
static inline void voice_fade(float* samples, size_t count, int64_t length, bool out) {
   if(!samples || length < 1) {
      return;
   }
   size_t n = (uint64_t)length > (uint64_t)count ? count : (size_t)length;
   if(n == 0) {
      return;
   }
   if(n == 1) {
      samples[out ? count - 1 : 0] = 0.0f;
      return;
   }
   // the ramp is as long as the fade asked for, also when the audio is shorter
   const float last = (float)(length - 1);
   for(size_t i = 0; i < n; ++i) {
      const float weight = (float)i / last;
      const size_t at = out ? count - 1 - i : i;
      samples[at] *= weight;
   }
}

// One sample as 16-bit PCM: full scale is 32767, anything louder is clipped, and what
// is not a number is silence.
static inline int16_t voice_pcm16(float sample) {
   if(!(sample == sample)) {
      return 0;
   }
   if(sample >= 1.0f) {
      return 32767;
   }
   if(sample <= -1.0f) {
      return -32767;
   }
   const float scaled = sample * 32767.0f;
   return (int16_t)(scaled < 0.0f ? scaled - 0.5f : scaled + 0.5f);
}

// 'count' samples as little-endian 16-bit PCM, appended to 'out', with the fade-in of
// voice_fade over the first 'fade_in' of them. The samples are read and not written, so
// a decoder's own tensor can be converted with no copy of it.
static inline void voice_append_pcm16(const float* samples, size_t count, int64_t fade_in, std::vector<unsigned char>& out) {
   if(!samples) {
      return;
   }
   const size_t faded = fade_in < 1 ? 0 : ((uint64_t)fade_in > (uint64_t)count ? count : (size_t)fade_in);
   const float last = (float)(fade_in - 1);
   const size_t start = out.size();
   out.resize(start + count * 2);
   for(size_t i = 0; i < count; ++i) {
      float sample = samples[i];
      if(i < faded) {
         // one sample of fade is silence, as it is in voice_fade
         sample = faded == 1 ? 0.0f : sample * ((float)i / last);
      }
      const uint16_t value = (uint16_t)voice_pcm16(sample);
      out[start + i * 2] = (unsigned char)(value & 0xFF);
      out[start + i * 2 + 1] = (unsigned char)(value >> 8);
   }
}
