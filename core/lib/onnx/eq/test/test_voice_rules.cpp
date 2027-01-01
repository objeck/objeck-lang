/***************************************************************************
 * Unit tests for voice_rules.h: the rules of local speech output that are not
 * a call into ONNX Runtime. Pure logic, no ONNX Runtime, no model. Build+run:
 *   c++ -std=c++23 -Wall -Wextra test_voice_rules.cpp -o t && ./t
 *
 * The noise values below were computed by a separate implementation in Python
 * (plain doubles, no fused multiply-add). They are bit patterns, not
 * tolerances: a seed has to give the same audio on x64 and ARM64, under GCC,
 * Clang and MSVC, at any optimization level. This test is the one place that
 * can see a compiler fusing a multiply into an add, or a C library's log
 * creeping back in.
 *
 * Copyright (c) 2026, Randy Hollines
 ***************************************************************************/

#include "../voice_rules.h"

#include <cstdio>
#include <limits>
#include <vector>

static int failures = 0;
#define CHECK(cond, msg) do { if(!(cond)) { std::printf("FAIL: %s\n", msg); ++failures; } } while(0)

namespace {

uint32_t bits_of(float value) {
   uint32_t bits;
   std::memcpy(&bits, &value, sizeof(bits));
   return bits;
}

uint64_t bits_of(double value) {
   uint64_t bits;
   std::memcpy(&bits, &value, sizeof(bits));
   return bits;
}

uint64_t fnv(const std::vector<float>& values) {
   uint64_t hash = 0xcbf29ce484222325ULL;
   for(float value : values) {
      const uint32_t bits = bits_of(value);
      for(int i = 0; i < 4; ++i) {
         hash = (hash ^ ((bits >> (8 * i)) & 0xFF)) * 0x100000001b3ULL;
      }
   }
   return hash;
}

const float NOT_A_NUMBER = std::numeric_limits<float>::quiet_NaN();
const float INFINITE = std::numeric_limits<float>::infinity();

// a voice file of 'rows' values a frame and 'frames' frames, value = row * 1000 + frame
std::vector<unsigned char> voice_file(size_t rows, size_t frames) {
   std::vector<unsigned char> bytes(rows * frames * 4);
   for(size_t row = 0; row < rows; ++row) {
      for(size_t frame = 0; frame < frames; ++frame) {
         const float value = (float)(row * 1000 + frame);
         const uint32_t bits = bits_of(value);
         unsigned char* at = bytes.data() + (row * frames + frame) * 4;
         at[0] = (unsigned char)(bits & 0xFF);
         at[1] = (unsigned char)((bits >> 8) & 0xFF);
         at[2] = (unsigned char)((bits >> 16) & 0xFF);
         at[3] = (unsigned char)(bits >> 24);
      }
   }
   return bytes;
}

} // namespace

int main() {
   // ---- the noise ----

   // the stream itself (SplitMix64's published arithmetic)
   {
      VoiceRandom random(1234);
      CHECK(random.next() == 0xbb0cf61b2f181cdbULL, "the first value of seed 1234");
      CHECK(random.next() == 0x97c7a1364df06524ULL, "the second value of seed 1234");
      CHECK(random.next() == 0x33befae49bc025daULL, "the third value of seed 1234");
   }

   // the logarithm is ours, to the bit
   {
      CHECK(bits_of(voice_log(0.5)) == 0xbfe62e42fefa39efULL, "log(0.5), bit for bit");
      CHECK(bits_of(voice_log(1e-9)) == 0xc034b927f32bffb8ULL, "log(1e-9), bit for bit");
      CHECK(std::fabs(voice_log(0.37) - std::log(0.37)) < 1e-10, "log(0.37) is the logarithm");
      CHECK(std::fabs(voice_log(1e-300) - std::log(1e-300)) < 1e-9, "log of a tiny value is the logarithm");
      CHECK(voice_log(1.0) == 0.0, "log(1) is 0");
   }

   // Gaussian values, bit for bit, at the temperature the model's files give
   {
      static const uint32_t WANT[] = { 0x3f596890, 0x3eaf1a03, 0xbf0959ee, 0xbeb2bda1,
                                       0x3f1bc9d1, 0x3f051086, 0xbc7127f1, 0xbf5a8310 };
      VoiceRandom random(1234);
      float noise[8];
      voice_noise(random, noise, 8, 0.3);
      bool same = true;
      for(int i = 0; i < 8; ++i) {
         same = same && bits_of(noise[i]) == WANT[i];
      }
      CHECK(same, "seed 1234 at temperature 0.3 gives the reference noise, bit for bit");
   }

   // an odd count leaves the second value of the last pair unused, and is still the same
   {
      static const uint32_t WANT[] = { 0x3f7c0a05, 0xbe341714, 0xbf3649f8, 0xbe9feba1, 0xbf1f5458 };
      VoiceRandom random(0);
      float noise[5];
      voice_noise(random, noise, 5, 1.0);
      bool same = true;
      for(int i = 0; i < 5; ++i) {
         same = same && bits_of(noise[i]) == WANT[i];
      }
      CHECK(same, "seed 0 at temperature 1 gives the reference noise, bit for bit");
   }

   // a hundred thousand values: one hash, and the shape of a Gaussian
   {
      VoiceRandom random(0xDEADBEEFULL);
      std::vector<float> noise(100000);
      voice_noise(random, noise.data(), noise.size(), 1.0);
      CHECK(fnv(noise) == 0x7af8e38322765fbdULL, "100000 values hash to the reference");

      double sum = 0.0, squares = 0.0;
      size_t beyond_two = 0;
      for(float value : noise) {
         sum += value;
         squares += (double)value * value;
         if(std::fabs(value) > 2.0f) {
            ++beyond_two;
         }
      }
      const double mean = sum / noise.size();
      const double deviation = std::sqrt(squares / noise.size() - mean * mean);
      CHECK(std::fabs(mean) < 0.01, "the mean is 0");
      CHECK(std::fabs(deviation - 1.0) < 0.01, "the standard deviation is 1");
      // 4.55% of a Gaussian lies beyond two deviations
      CHECK(beyond_two > 4300 && beyond_two < 4800, "the tails are a Gaussian's");
      CHECK(voice_all_finite(noise.data(), noise.size()), "every value is a number");
   }

   // a temperature so low that the noise is below a normal float's range: zero, which is
   // what a thread that flushes subnormal values would have made of it
   {
      VoiceRandom random(1234);
      float noise[64];
      voice_noise(random, noise, 64, 1e-80);
      bool zeros = true;
      for(int i = 0; i < 64; ++i) {
         zeros = zeros && bits_of(noise[i]) == 0;
      }
      CHECK(zeros, "noise below a normal float's range is zero, on every thread");

      VoiceRandom low(1234);
      voice_noise(low, noise, 64, 1e-60);
      bool kept = true;
      for(int i = 0; i < 64; ++i) {
         kept = kept && (noise[i] == 0.0f || std::fabs(noise[i]) >= std::numeric_limits<float>::min());
      }
      CHECK(kept && noise[0] != 0.0f, "noise in a normal float's range is kept");
   }

   // the same seed is the same noise; another seed is not
   {
      VoiceRandom a(77), b(77), c(78);
      std::vector<float> first(64), second(64), other(64);
      voice_noise(a, first.data(), 64, 0.3);
      voice_noise(b, second.data(), 64, 0.3);
      voice_noise(c, other.data(), 64, 0.3);
      CHECK(first == second, "a seed gives the same noise twice");
      CHECK(first != other, "another seed gives other noise");
   }

   // no temperature is no noise, and the stream is not advanced
   {
      VoiceRandom random(5);
      float noise[4] = { 9.0f, 9.0f, 9.0f, 9.0f };
      voice_noise(random, noise, 4, 0.0);
      CHECK(noise[0] == 0.0f && noise[3] == 0.0f, "temperature 0 gives zeros");
      CHECK(random.state == 5, "temperature 0 leaves the generator alone");
      voice_noise(random, noise, 4, (double)NOT_A_NUMBER);
      CHECK(noise[0] == 0.0f, "a temperature that is not a number gives zeros");
      voice_noise(random, noise, 4, -1.0);
      CHECK(noise[0] == 0.0f, "a negative temperature gives zeros");
      voice_noise(random, nullptr, 4, 1.0);   // nothing to write to: must not crash
   }

   // ---- the settings ----
   {
      VoiceSettings settings;
      CHECK(check_voice_settings(settings) == nullptr, "the defaults are accepted");
      settings.temperature = -0.1;
      CHECK(check_voice_settings(settings) != nullptr, "a negative temperature is refused");
      settings.temperature = (double)NOT_A_NUMBER;
      CHECK(check_voice_settings(settings) != nullptr, "a temperature that is not a number is refused");
      settings = VoiceSettings();
      settings.end_threshold = (double)INFINITE;
      CHECK(check_voice_settings(settings) != nullptr, "an infinite threshold is refused");
      settings = VoiceSettings();
      settings.frame_rate = 0.0;
      CHECK(check_voice_settings(settings) != nullptr, "a frame rate of 0 is refused");
      settings = VoiceSettings();
      settings.frame_samples = -1;
      CHECK(check_voice_settings(settings) != nullptr, "a negative frame size is refused");
      settings = VoiceSettings();
      settings.fade_in = VOICE_MOST_FADE + 1;
      CHECK(check_voice_settings(settings) != nullptr, "a fade longer than the limit is refused");
      settings = VoiceSettings();
      settings.frames_before_end = -1;
      CHECK(check_voice_settings(settings) != nullptr, "a negative frame count is refused");
   }

   // ---- the cache's size ----
   {
      // the real export: 12 tensors of 8 heads of 64 values, 8 frames a run
      const int64_t real = voice_cache_bytes(12 * 8 * 64, 8);
      CHECK(real == (int64_t)2 * 12 * 8 * 64 * 4 * (VOICE_MOST_VOICE_FRAMES + VOICE_MOST_TEXT + VOICE_MOST_FRAMES + 8),
            "the cache at its longest: every value of every position, fed and given back");
      CHECK(real > 0 && real <= VOICE_MOST_CACHE_BYTES, "the real model's cache is allowed");
      // 8 bytes a value and position, 8194 positions with a block of 2: 8190 values fit
      CHECK(voice_cache_bytes(8190, 2) <= VOICE_MOST_CACHE_BYTES, "the largest cache that fits the budget twice over");
      CHECK(voice_cache_bytes(8191, 2) > VOICE_MOST_CACHE_BYTES, "one value more does not");
      CHECK(voice_cache_bytes(16 * 1020, 1) > VOICE_MOST_CACHE_BYTES, "a cache that fits once and not twice is refused");
      CHECK(voice_cache_bytes(16 * 64 * 1024, 8) > VOICE_MOST_CACHE_BYTES, "sixteen of the widest tensors are not");
      CHECK(voice_cache_bytes(0, 8) == 0, "no cache is no memory");
      CHECK(voice_cache_bytes(-1, 8) == -1 && voice_cache_bytes(8, -1) == -1, "a negative size is refused");
      CHECK(voice_cache_bytes(INT64_MAX, 8) == -1 && voice_cache_bytes(INT64_MAX / 2, INT64_MAX) == -1,
            "an absurd size is refused, not wrapped");
   }

   // ---- the cap ----
   {
      // ceil((tokens / 3 + 2) * 12.5), the numbers the reference loop printed
      CHECK(voice_frame_cap(7, 12.5, 0) == 55, "7 tokens may take 55 frames");
      CHECK(voice_frame_cap(28, 12.5, 0) == 142, "28 tokens may take 142 frames");
      CHECK(voice_frame_cap(12, 12.5, 0) == 75, "12 tokens may take 75 frames");
      CHECK(voice_frame_cap(15, 12.5, 0) == 88, "15 tokens may take 88 frames");
      CHECK(voice_frame_cap(0, 12.5, 0) == 25, "no tokens still get the two seconds");
      CHECK(voice_frame_cap(1, 12.5, 0) == 30, "1 token may take 30 frames");
      CHECK(voice_frame_cap(2048, 12.5, 0) == VOICE_MOST_FRAMES, "the longest text is held to the limit");
      CHECK(voice_frame_cap(-5, 12.5, 0) == 25, "a negative token count is no tokens");
      CHECK(voice_frame_cap(INT64_MAX, 12.5, 0) == VOICE_MOST_FRAMES, "an absurd token count is held to the limit");
      CHECK(voice_frame_cap(7, (double)NOT_A_NUMBER, 0) >= 1, "a frame rate that is not a number still gives a cap");
      CHECK(voice_frame_cap(7, 1e300, 0) == VOICE_MOST_FRAMES, "an absurd frame rate is held to the limit");
      CHECK(voice_frame_cap(7, 12.5, 10) == 10, "the caller's limit wins");
      CHECK(voice_frame_cap(7, 12.5, INT64_MAX) == VOICE_MOST_FRAMES, "the caller's limit is held to the limit too");
   }

   // ---- the frames after the end ----
   {
      CHECK(voice_frames_after_end(3, 4, 3, 1) == 3, "a short text gets the longer tail");
      CHECK(voice_frames_after_end(4, 4, 3, 1) == 3, "a text of exactly the short length is short");
      CHECK(voice_frames_after_end(5, 4, 3, 1) == 1, "a sentence gets the usual tail");
      CHECK(voice_frames_after_end(9, 4, 3, -7) == 0, "a negative tail is none");
      CHECK(voice_frames_after_end(9, 4, 3, INT64_MAX) == VOICE_MOST_FRAMES, "an absurd tail is held to the limit");
   }

   // ---- the stop ----
   VoiceSettings settings;   // threshold 4, no frames skipped

   // the reference run of "Hello from Objeck.": the value first rises at frame 20, three
   // frames are kept after it, and the speech is 24 frames
   {
      VoiceStop stop = voice_stop_start(55, 3);
      const float quiet[8] = { -11.9f, -15.0f, -12.7f, -11.1f, -8.3f, -8.8f, -9.1f, -9.8f };
      const float ending[8] = { -6.9f, -7.2f, -8.5f, -7.8f, 8.6f, 9.2f, 8.1f, 7.8f };
      CHECK(voice_stop_wants_more(stop, 0), "a sentence starts with a run");
      CHECK(voice_stop_scan(stop, quiet, 8, 0, settings), "quiet frames are read");
      CHECK(stop.stop_frame == -1 && voice_stop_wants_more(stop, 8), "no end yet after 8 frames");
      CHECK(voice_stop_scan(stop, quiet, 8, 8, settings) && voice_stop_wants_more(stop, 16), "nor after 16");
      CHECK(voice_stop_scan(stop, ending, 8, 16, settings), "the ending frames are read");
      CHECK(stop.stop_frame == 24, "the end at frame 20 with a tail of 3 stops at 24");
      CHECK(!voice_stop_wants_more(stop, 24), "no run after the stop");
      CHECK(voice_stop_frames(stop, 24) == 24, "24 frames are spoken");
      CHECK(!stop.capped, "the model ended it");
   }

   // the stop falls inside a block: the frames after it are made and dropped
   {
      VoiceStop stop = voice_stop_start(142, 1);
      const float ending[8] = { -7.5f, 9.4f, 9.6f, 8.8f, 7.4f, 6.7f, 4.8f, 3.9f };
      CHECK(voice_stop_scan(stop, ending, 8, 64, settings), "the ending frames are read");
      CHECK(stop.stop_frame == 67, "the end at frame 65 with a tail of 1 stops at 67");
      CHECK(!voice_stop_wants_more(stop, 72), "no run after the stop");
      CHECK(voice_stop_frames(stop, 72) == 67, "67 of the 72 frames are spoken");
      CHECK(!stop.capped, "the model ended it");
   }

   // the tail reaches into the next block: one more run is wanted
   {
      VoiceStop stop = voice_stop_start(100, 3);
      const float ending[8] = { -9, -9, -9, -9, -9, -9, 9, 9 };
      CHECK(voice_stop_scan(stop, ending, 8, 0, settings) && stop.stop_frame == 10, "the end at frame 6 stops at 10");
      CHECK(voice_stop_wants_more(stop, 8), "the tail needs another run");
      CHECK(!voice_stop_wants_more(stop, 16), "and no more after it");
      CHECK(voice_stop_frames(stop, 16) == 10, "10 frames are spoken");
   }

   // only the first rise counts; later values do not move the stop
   {
      VoiceStop stop = voice_stop_start(100, 1);
      const float ending[4] = { 9, -9, -9, 9 };
      CHECK(voice_stop_scan(stop, ending, 4, 0, settings) && stop.stop_frame == 2, "the first rise sets the stop");
      CHECK(voice_stop_scan(stop, ending, 4, 4, settings) && stop.stop_frame == 2, "a later rise does not move it");
   }

   // exactly the threshold is not above it
   {
      VoiceStop stop = voice_stop_start(100, 0);
      const float at[2] = { 4.0f, 4.0f };
      CHECK(voice_stop_scan(stop, at, 2, 0, settings) && stop.stop_frame == -1, "the threshold itself does not end the speech");
   }

   // frames in which the end is not looked at
   {
      VoiceSettings late;
      late.frames_before_end = 6;
      VoiceStop stop = voice_stop_start(100, 0);
      const float always[8] = { 9, 9, 9, 9, 9, 9, 9, 9 };
      CHECK(voice_stop_scan(stop, always, 8, 0, late) && stop.stop_frame == 7, "an early rise waits for frame 6");
   }

   // an end that never comes: the cap ends it, and says so
   {
      VoiceStop stop = voice_stop_start(20, 1);
      const float never[8] = { -9, -9, -9, -9, -9, -9, -9, -9 };
      int64_t frames = 0;
      int runs = 0;
      while(voice_stop_wants_more(stop, frames) && runs < 1000) {
         CHECK(voice_stop_scan(stop, never, 8, frames, settings), "quiet frames are read");
         frames += 8;
         ++runs;
      }
      CHECK(runs == 3, "a cap of 20 frames is three runs of 8");
      CHECK(voice_stop_frames(stop, frames) == 20, "20 frames are spoken");
      CHECK(stop.capped, "the cap ended it");
   }

   // an end whose tail lies beyond the cap is the cap's
   {
      VoiceStop stop = voice_stop_start(8, 5);
      const float ending[8] = { -9, -9, -9, -9, -9, -9, 9, 9 };
      CHECK(voice_stop_scan(stop, ending, 8, 0, settings) && stop.stop_frame == 12, "the stop is past the cap");
      CHECK(!voice_stop_wants_more(stop, 8), "the cap holds");
      CHECK(voice_stop_frames(stop, 8) == 8 && stop.capped, "the cap ended it");
   }

   // an end signal that is not a number is refused, not compared
   {
      VoiceStop stop = voice_stop_start(100, 1);
      const float broken[4] = { -9, NOT_A_NUMBER, -9, -9 };
      const float infinite[4] = { -9, -9, INFINITE, -9 };
      CHECK(!voice_stop_scan(stop, broken, 4, 0, settings), "a value that is not a number is refused");
      CHECK(!voice_stop_scan(stop, infinite, 4, 0, settings), "an infinite value is refused");
      CHECK(!voice_stop_scan(stop, nullptr, 4, 0, settings), "no values where some were promised is refused");
      CHECK(stop.stop_frame == -1, "and nothing was decided");
      // after the stop is known a broken value is still refused
      const float ending[4] = { 9, 9, 9, 9 };
      CHECK(voice_stop_scan(stop, ending, 4, 0, settings) && stop.stop_frame == 2, "the stop is set");
      CHECK(!voice_stop_scan(stop, broken, 4, 4, settings), "a broken value after the stop is refused too");
   }

   // limits that cannot be exceeded from outside
   {
      VoiceStop stop = voice_stop_start(INT64_MAX, INT64_MAX);
      CHECK(stop.cap == VOICE_MOST_FRAMES && stop.frames_after == VOICE_MOST_FRAMES, "an absurd cap and tail are held to the limit");
      stop = voice_stop_start(-3, -3);
      CHECK(stop.cap == 1 && stop.frames_after == 0, "a negative cap and tail are 1 and 0");
      CHECK(!voice_stop_wants_more(stop, -1), "a negative frame count wants nothing");
      CHECK(voice_stop_frames(stop, -5) == 0, "a negative frame count speaks nothing");
   }

   // ---- the voice ----

   // [size, frames] in the file, [frames, size] for the graph
   {
      const std::vector<unsigned char> bytes = voice_file(4, 3);
      std::vector<float> voice;
      int64_t frames = 0;
      const std::string error = voice_read_file(bytes.data(), bytes.size(), 4, voice, frames);
      CHECK(error.empty(), "a voice of 3 frames of 4 values is read");
      CHECK(frames == 3 && voice.size() == 12, "it has 3 frames");
      bool turned = voice.size() == 12;
      for(size_t frame = 0; turned && frame < 3; ++frame) {
         for(size_t row = 0; row < 4; ++row) {
            turned = turned && voice[frame * 4 + row] == (float)(row * 1000 + frame);
         }
      }
      CHECK(turned, "every value is where the graph wants it");
   }

   // files that are not a voice
   {
      std::vector<float> voice(5, 1.0f);
      int64_t frames = 9;
      std::vector<unsigned char> bytes = voice_file(4, 3);

      CHECK(!voice_read_file(nullptr, 48, 4, voice, frames).empty(), "no bytes is refused");
      CHECK(voice.empty() && frames == 0, "and leaves no voice behind");
      CHECK(!voice_read_file(bytes.data(), 0, 4, voice, frames).empty(), "an empty file is refused");
      CHECK(!voice_read_file(bytes.data(), 47, 4, voice, frames).empty(), "a size that is not whole values is refused");
      CHECK(!voice_read_file(bytes.data(), 44, 4, voice, frames).empty(), "a size that is not whole frames is refused");
      CHECK(!voice_read_file(bytes.data(), bytes.size(), 5, voice, frames).empty(), "a voice of another size is refused");
      CHECK(!voice_read_file(bytes.data(), bytes.size(), 0, voice, frames).empty(), "a voice size of 0 is refused");
      CHECK(!voice_read_file(bytes.data(), bytes.size(), -4, voice, frames).empty(), "a negative voice size is refused");
      CHECK(!voice_read_file(bytes.data(), bytes.size(), VOICE_MOST_VOICE_SIZE + 1, voice, frames).empty(),
            "a voice size above the limit is refused");

      // a value that is not a number, in the last place read
      const uint32_t nan_bits = bits_of(NOT_A_NUMBER);
      std::memcpy(bytes.data() + bytes.size() - 4, &nan_bits, 4);
      CHECK(!voice_read_file(bytes.data(), bytes.size(), 4, voice, frames).empty(), "a voice with a value that is not a number is refused");
      CHECK(voice.empty() && frames == 0, "and leaves no voice behind");
      const uint32_t inf_bits = bits_of(INFINITE);
      std::memcpy(bytes.data(), &inf_bits, 4);
      CHECK(!voice_read_file(bytes.data(), bytes.size(), 4, voice, frames).empty(), "a voice with an infinite value is refused");

      // more frames than the limit: refused before anything that size is allocated
      const std::vector<unsigned char> huge((size_t)(VOICE_MOST_VOICE_FRAMES + 1) * 4, 0);
      CHECK(!voice_read_file(huge.data(), huge.size(), 1, voice, frames).empty(), "a voice longer than the limit is refused");
      const std::vector<unsigned char> most((size_t)VOICE_MOST_VOICE_FRAMES * 4, 0);
      CHECK(voice_read_file(most.data(), most.size(), 1, voice, frames).empty() && frames == VOICE_MOST_VOICE_FRAMES,
            "a voice of exactly the limit is read");
   }

   // ---- the audio's size ----
   {
      // 24 frames of 1920 samples
      CHECK(voice_audio_samples(46080, 46080, 24, 1920) == 46080, "the size the decoder gives for 24 frames");
      CHECK(voice_audio_samples(46080, -1, 24, 1920) == 46080, "a decoder that reports no length: the tensor's size");
      // what the real decoder says when asked for more frames than it was fed
      CHECK(voice_audio_samples(46080, 190080, 24, 1920) == -1, "a length above the tensor's size is refused");
      CHECK(voice_audio_samples(46080, 44160, 24, 1920) == -1, "a length that is not the frames' is refused");
      CHECK(voice_audio_samples(46080, 0, 24, 1920) == -1, "a length of 0 is refused");
      CHECK(voice_audio_samples(0, -1, 24, 1920) == -1, "an empty tensor is refused");
      CHECK(voice_audio_samples(46080, 46080, 0, 1920) == -1, "no frames is refused");
      CHECK(voice_audio_samples(46080, 46080, VOICE_MOST_FRAMES + 1, 1920) == -1, "more frames than the limit is refused");
      // the frame size is not known: anything up to a second a frame
      CHECK(voice_audio_samples(46080, 40000, 24, 0) == 40000, "an unknown frame size takes the decoder's length");
      CHECK(voice_audio_samples(24 * VOICE_MOST_FRAME_SAMPLES + 1, -1, 24, 0) == -1, "but not more than a second a frame");
      CHECK(voice_audio_samples(INT64_MAX, INT64_MAX, 24, 0) == -1, "an absurd size is refused");
      // the most one sentence may be, whatever the frames allow
      CHECK(voice_audio_samples(VOICE_MOST_SAMPLES, -1, VOICE_MOST_FRAMES, 0) == VOICE_MOST_SAMPLES, "the most samples of a sentence");
      CHECK(voice_audio_samples(VOICE_MOST_SAMPLES + 1, -1, VOICE_MOST_FRAMES, 0) == -1, "one more is refused");
      CHECK(voice_audio_samples(VOICE_MOST_SAMPLES + 1, 1920, 1, 1920) == -1, "also when the length it reports is small");
      CHECK(VOICE_MOST_FRAMES * 1920 <= VOICE_MOST_SAMPLES, "the longest speech of the real model fits");
   }

   // ---- the fade ----
   {
      // torch.linspace(0, 1, 5) = 0, 0.25, 0.5, 0.75, 1
      float samples[8] = { 1, 1, 1, 1, 1, 1, 1, 1 };
      voice_fade(samples, 8, 5, false);
      CHECK(samples[0] == 0.0f && samples[1] == 0.25f && samples[2] == 0.5f && samples[3] == 0.75f && samples[4] == 1.0f,
            "a fade-in of 5 samples is the ramp 0, 1/4, 1/2, 3/4, 1");
      CHECK(samples[5] == 1.0f && samples[7] == 1.0f, "and leaves the rest alone");

      float tail[8] = { 1, 1, 1, 1, 1, 1, 1, 1 };
      voice_fade(tail, 8, 5, true);
      CHECK(tail[7] == 0.0f && tail[6] == 0.25f && tail[5] == 0.5f && tail[4] == 0.75f && tail[3] == 1.0f,
            "a fade-out is the same ramp from the end");
      CHECK(tail[0] == 1.0f && tail[2] == 1.0f, "and leaves the start alone");

      // audio shorter than the fade: the ramp is not squeezed, and nothing past the end is touched
      float guard[5] = { 1, 1, 1, 7, 7 };
      voice_fade(guard, 3, 100, false);
      CHECK(guard[0] == 0.0f && guard[1] == 1.0f / 99.0f && guard[2] == 2.0f / 99.0f, "a short audio gets the start of the ramp");
      CHECK(guard[3] == 7.0f && guard[4] == 7.0f, "and nothing past its end is written");

      float one[2] = { 1, 7 };
      voice_fade(one, 1, 1, false);
      CHECK(one[0] == 0.0f && one[1] == 7.0f, "a fade of one sample silences it");

      float untouched[2] = { 1, 1 };
      voice_fade(untouched, 2, 0, false);
      voice_fade(untouched, 2, -5, true);
      voice_fade(untouched, 0, 5, false);
      voice_fade(nullptr, 2, 5, false);
      CHECK(untouched[0] == 1.0f && untouched[1] == 1.0f, "no fade, a negative fade and no samples change nothing");
      voice_fade(untouched, 2, INT64_MAX, false);
      CHECK(untouched[0] == 0.0f, "an absurd fade length does not run off the end");
   }

   // ---- PCM ----
   {
      CHECK(voice_pcm16(0.0f) == 0, "silence is 0");
      CHECK(voice_pcm16(1.0f) == 32767, "full scale is 32767");
      CHECK(voice_pcm16(-1.0f) == -32767, "negative full scale is -32767");
      CHECK(voice_pcm16(0.5f) == 16384, "a half rounds to 16384");
      CHECK(voice_pcm16(-0.5f) == -16384, "a negative half rounds away from 0 too");
      CHECK(voice_pcm16(1.0f / 32767.0f) == 1, "the smallest step is 1");
      CHECK(voice_pcm16(0.4f / 32767.0f) == 0, "less than half a step is 0");
      CHECK(voice_pcm16(3.5f) == 32767 && voice_pcm16(-3.5f) == -32767, "louder than full scale is clipped");
      CHECK(voice_pcm16(1e30f) == 32767 && voice_pcm16(-1e30f) == -32767, "far louder is clipped, not wrapped");
      CHECK(voice_pcm16(INFINITE) == 32767 && voice_pcm16(-INFINITE) == -32767, "infinite samples are clipped");
      CHECK(voice_pcm16(NOT_A_NUMBER) == 0, "a sample that is not a number is silence");

      std::vector<unsigned char> pcm(1, 0xAA);
      const float samples[3] = { 1.0f, -1.0f, 0.0f };
      voice_append_pcm16(samples, 3, 0, pcm);
      CHECK(pcm.size() == 7 && pcm[0] == 0xAA, "three samples are six bytes, after what was there");
      CHECK(pcm.size() == 7 && pcm[1] == 0xFF && pcm[2] == 0x7F, "32767 is FF 7F: little-endian");
      CHECK(pcm.size() == 7 && pcm[3] == 0x01 && pcm[4] == 0x80, "-32767 is 01 80");
      CHECK(pcm.size() == 7 && pcm[5] == 0x00 && pcm[6] == 0x00, "0 is 00 00");
      voice_append_pcm16(nullptr, 3, 0, pcm);
      CHECK(pcm.size() == 7, "no samples append nothing");

      // a fade as the samples are converted is the fade, then the conversion
      for(const int64_t fade : { (int64_t)0, (int64_t)1, (int64_t)2, (int64_t)5, (int64_t)9, (int64_t)100, INT64_MAX, (int64_t)-3 }) {
         for(const size_t count : { (size_t)0, (size_t)1, (size_t)2, (size_t)9 }) {
            float loud[9] = { 0.9f, -0.8f, 0.7f, -0.6f, 0.5f, -0.4f, 0.3f, -0.2f, 0.1f };
            std::vector<unsigned char> direct, stepped;
            voice_append_pcm16(loud, count, fade, direct);
            voice_fade(loud, count, fade, false);
            voice_append_pcm16(loud, count, 0, stepped);
            CHECK(direct == stepped && direct.size() == count * 2, "a fade while converting is the same bytes as a fade before it");
         }
      }
      const float kept[2] = { 0.5f, 0.5f };
      std::vector<unsigned char> faded;
      voice_append_pcm16(kept, 2, 2, faded);
      CHECK(faded.size() == 4 && faded[0] == 0 && faded[1] == 0 && faded[2] == 0x00 && faded[3] == 0x40, "and the samples it read are not written");
   }

   // ---- numbers ----
   {
      const float good[3] = { 0.0f, -1.5f, 1e30f };
      const float bad[3] = { 0.0f, NOT_A_NUMBER, 1.0f };
      const float worse[3] = { 0.0f, 1.0f, -INFINITE };
      CHECK(voice_all_finite(good, 3), "numbers are numbers");
      CHECK(!voice_all_finite(bad, 3), "a value that is not a number is seen");
      CHECK(!voice_all_finite(worse, 3), "an infinite value is seen");
      CHECK(voice_all_finite(nullptr, 0) && !voice_all_finite(nullptr, 3), "no values are fine only when none were promised");
   }

   if(failures == 0) {
      std::printf("voice rules: all checks passed\n");
      return 0;
   }
   std::printf("voice rules: %d check(s) FAILED\n", failures);
   return 1;
}
