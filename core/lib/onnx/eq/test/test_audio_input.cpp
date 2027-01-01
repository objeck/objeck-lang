/***************************************************************************
 * Unit tests for audio_input.h: WAV and raw PCM parsing, the downmix, the
 * resampler, the Fourier transform, the mel filters and the log-mel features
 * of a 30 second window. Pure logic, no ONNX Runtime or model needed.
 * Build+run:
 *   c++ -std=c++23 -Wall -Wextra test_audio_input.cpp -o t && ./t
 * and, to have every read checked against its buffer:
 *   c++ -std=c++23 -Wall -Wextra -g -fsanitize=address,undefined test_audio_input.cpp -o t && ./t
 *
 * Where the reference values come from:
 *   - the transform is compared with the defining sum, written here
 *   - audio_goldens.h holds what transformers' mel_filter_bank and
 *     WhisperFeatureExtractor, and torchaudio's resample, give for inputs
 *     built from whole numbers (gen_goldens.py writes it)
 *   - one mel weight, a tone's features and the resampler's pass and stop
 *     bands are worked out by hand below
 * Every buffer handed to the parser is a heap block of exactly its size, so a
 * read past the end is an error under the address sanitizer.
 *
 * Copyright (c) 2026, Randy Hollines
 ***************************************************************************/

#include "../audio_input.h"
#include "audio_goldens.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <string>
#include <vector>

using namespace audio_input;

static int failures = 0;
#define CHECK(cond, msg) do { if(!(cond)) { std::printf("FAIL: %s\n", msg); ++failures; } } while(0)

typedef std::vector<uint8_t> Bytes;

// the larger of the two differences, and one that is not a number stays: std::max drops it
static double worse(double worst, double difference) {
   return difference > worst || std::isnan(difference) ? difference : worst;
}

// the same whole numbers as gen_goldens.py's lcg: -32768..32767
static std::vector<int32_t> lcg(uint32_t seed, size_t count) {
   std::vector<int32_t> values(count);
   uint32_t state = seed;
   for(size_t i = 0; i < count; ++i) {
      state = (state * 1103515245u + 12345u) & 0x7fffffffu;
      values[i] = (int32_t)((state >> 8) & 0xffff) - 32768;
   }
   return values;
}

static void put16(Bytes& bytes, uint32_t value) {
   bytes.push_back((uint8_t)value);
   bytes.push_back((uint8_t)(value >> 8));
}

static void put32(Bytes& bytes, uint32_t value) {
   put16(bytes, value & 0xffff);
   put16(bytes, value >> 16);
}

static void put_float(Bytes& bytes, float value) {
   uint32_t raw;
   std::memcpy(&raw, &value, sizeof(raw));
   put32(bytes, raw);
}

static void put_double(Bytes& bytes, double value) {
   uint64_t raw;
   std::memcpy(&raw, &value, sizeof(raw));
   put32(bytes, (uint32_t)raw);
   put32(bytes, (uint32_t)(raw >> 32));
}

static void put_chunk(Bytes& bytes, const char* name, const Bytes& body) {
   bytes.insert(bytes.end(), name, name + 4);
   put32(bytes, (uint32_t)body.size());
   bytes.insert(bytes.end(), body.begin(), body.end());
   if(body.size() & 1) {
      bytes.push_back(0);
   }
}

struct Format {
   uint32_t tag = 1;          // 1 PCM, 3 floating point
   uint32_t channels = 1;
   uint32_t rate = 16000;
   uint32_t bits = 16;
   bool extensible = false;
   int block = -1;            // the frame size written; -1: the right one
   int valid_bits = -1;       // extensible only; -1: bits
};

static Bytes format_chunk(const Format& format) {
   Bytes body;
   const uint32_t block = format.block >= 0 ? (uint32_t)format.block : format.channels * (format.bits / 8);
   put16(body, format.extensible ? 0xfffe : format.tag);
   put16(body, format.channels);
   put32(body, format.rate);
   put32(body, format.rate * block);
   put16(body, block);
   put16(body, format.bits);
   if(format.extensible) {
      put16(body, 22);
      put16(body, format.valid_bits >= 0 ? (uint32_t)format.valid_bits : format.bits);
      put32(body, 3);   // the speaker mask
      put16(body, format.tag);
      static const uint8_t rest[] = { 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 };
      body.insert(body.end(), rest, rest + sizeof(rest));
   }
   return body;
}

// a RIFF file of these chunks, with the size its header should state
static Bytes riff_of(const Bytes& chunks) {
   Bytes bytes = { 'R', 'I', 'F', 'F' };
   put32(bytes, (uint32_t)chunks.size() + 4);
   bytes.insert(bytes.end(), { 'W', 'A', 'V', 'E' });
   bytes.insert(bytes.end(), chunks.begin(), chunks.end());
   return bytes;
}

static Bytes wav_of(const Format& format, const Bytes& samples) {
   Bytes chunks;
   put_chunk(chunks, "fmt ", format_chunk(format));
   put_chunk(chunks, "data", samples);
   return riff_of(chunks);
}

// decodes a copy that is exactly as long as the file, so that a read past it is caught
static bool decode_copy(const Bytes& file, Audio& audio, std::string& error) {
   uint8_t* copy = new uint8_t[file.size() ? file.size() : 1];
   if(!file.empty()) {
      std::memcpy(copy, file.data(), file.size());
   }
   error.clear();
   const bool decoded = decode_wav(file.empty() ? nullptr : copy, file.size(), audio, error);
   delete[] copy;
   return decoded;
}

static bool refused(const Bytes& file, const char* reason) {
   Audio audio;
   std::string error;
   if(decode_copy(file, audio, error) || !audio.samples.empty()) {
      return false;
   }
   if(error.find(reason) == std::string::npos) {
      std::printf("  refused with \"%s\", expected \"%s\"\n", error.c_str(), reason);
      return false;
   }
   return true;
}

static bool near_to(double left, double right, double within) {
   return std::fabs(left - right) <= within;
}

// ---- the Fourier transform ----

static void test_fourier() {
   for(const size_t size : { 1, 2, 3, 4, 5, 8, 12, 25, 30, 97, 360, 400, 401 }) {
      const std::vector<int32_t> drawn = lcg((uint32_t)size, 2 * size);
      std::vector<double> real(size), imaginary(size), out_real(size), out_imaginary(size);
      for(size_t i = 0; i < size; ++i) {
         real[i] = drawn[i] / 32768.0;
         imaginary[i] = drawn[size + i] / 32768.0;
      }
      const Fourier fourier(size);
      fourier.transform(real.data(), imaginary.data(), out_real.data(), out_imaginary.data());

      // the sum that defines the transform
      double worst = 0.0;
      for(size_t k = 0; k < size; ++k) {
         double sum_real = 0.0, sum_imaginary = 0.0;
         for(size_t n = 0; n < size; ++n) {
            const double angle = -2.0 * PI * (double)(n * k % size) / (double)size;
            sum_real += real[n] * std::cos(angle) - imaginary[n] * std::sin(angle);
            sum_imaginary += real[n] * std::sin(angle) + imaginary[n] * std::cos(angle);
         }
         worst = worse(worse(worst, std::fabs(sum_real - out_real[k])), std::fabs(sum_imaginary - out_imaginary[k]));
      }
      if(worst > 1e-10) {
         std::printf("  size %zu: off by %g\n", size, worst);
      }
      CHECK(worst <= 1e-10, "the transform is the defining sum, for sizes of any factors");

      // a real signal, given without its imaginary part
      std::vector<double> zeros(size, 0.0), real_only(size), imaginary_only(size);
      fourier.transform(real.data(), zeros.data(), out_real.data(), out_imaginary.data());
      fourier.transform(real.data(), nullptr, real_only.data(), imaginary_only.data());
      CHECK(real_only == out_real && imaginary_only == out_imaginary, "a null imaginary part is zeros");
   }

   // values known without a sum: an impulse is flat, a cosine is two lines of size / 2
   const size_t size = 400;
   std::vector<double> signal(size, 0.0), real(size), imaginary(size);
   signal[0] = 1.0;
   const Fourier fourier(size);
   fourier.transform(signal.data(), nullptr, real.data(), imaginary.data());
   bool flat = true;
   for(size_t k = 0; k < size; ++k) {
      flat = flat && near_to(real[k], 1.0, 1e-12) && near_to(imaginary[k], 0.0, 1e-12);
   }
   CHECK(flat, "an impulse has every frequency");
   for(size_t n = 0; n < size; ++n) {
      signal[n] = std::cos(2.0 * PI * 25.0 * (double)n / (double)size);
   }
   fourier.transform(signal.data(), nullptr, real.data(), imaginary.data());
   bool lines = true;
   for(size_t k = 0; k < size; ++k) {
      lines = lines && near_to(real[k], k == 25 || k == 375 ? 200.0 : 0.0, 1e-9) && near_to(imaginary[k], 0.0, 1e-9);
   }
   CHECK(lines, "a cosine of 25 cycles is bins 25 and 375, each 200");
   CHECK(Fourier(0).get_size() == 1, "a size of 0 is taken as 1");
}

// ---- the mel filters ----

static void check_mel_goldens(int mels, const MelGolden* goldens, size_t count, double sum, size_t kept) {
   MelFilters filters;
   std::string error;
   CHECK(make_mel_filters(mels, filters, error), "the filters are made");
   double worst = 0.0;
   for(size_t i = 0; i < count; ++i) {
      worst = worse(worst, std::fabs(filters.at(goldens[i].mel, (size_t)goldens[i].bin) - goldens[i].weight));
   }
   CHECK(count >= 17 && worst <= 1e-15, "the weights are transformers' mel_filter_bank's");

   double total = 0.0;
   size_t above = 0;
   bool placed = true;
   for(int mel = 0; mel < mels; ++mel) {
      for(size_t bin = 0; bin < FREQUENCY_BINS; ++bin) {
         const double weight = filters.at(mel, bin);
         total += weight;
         above += weight > 0.0 ? 1 : 0;
         placed = placed && weight >= 0.0;
      }
      placed = placed && filters.first[mel] + filters.count[mel] <= FREQUENCY_BINS;
   }
   CHECK(near_to(total, sum, 1e-12) && above == kept, "as many weights as transformers has, with the same sum");
   CHECK(placed, "no weight is negative or outside the 201 bins");
}

static void test_mel_filters() {
   check_mel_goldens(80, MEL_80, sizeof(MEL_80) / sizeof(MEL_80[0]), MEL_80_SUM, MEL_80_KEPT);
   check_mel_goldens(128, MEL_128, sizeof(MEL_128) / sizeof(MEL_128[0]), MEL_128_SUM, MEL_128_KEPT);

   // By hand, for 80: 8000 Hz is 15 + ln(8) * 27 / ln(6.4) = 45.245 mel, so the 82 corners are
   // 0.55858 mel apart. Below 1000 Hz a mel is 200/3 Hz: the first filter's corners are 0,
   // 37.239 and 74.477 Hz. Bin 1 is 40 Hz, on the falling side: (74.477 - 40) / 37.239 =
   // 0.92585, times 2 / 74.477 = 0.026854 for the filter's width: 0.024863.
   const double mel_most = 15.0 + std::log(8.0) * 27.0 / std::log(6.4);
   const double corner = mel_most / 81.0 * 200.0 / 3.0;
   const double by_hand = (2.0 * corner - 40.0) / corner * 2.0 / (2.0 * corner);
   MelFilters filters;
   std::string error;
   make_mel_filters(80, filters, error);
   CHECK(near_to(by_hand, 0.024863, 1e-6) && near_to(filters.at(0, 1), by_hand, 1e-12), "the first filter's weight at 40 Hz, by hand");
   CHECK(filters.at(0, 0) == 0.0 && filters.at(0, 2) == 0.0, "which is its only bin");
   CHECK(filters.at(-1, 5) == 0.0 && filters.at(80, 5) == 0.0 && filters.at(3, 4000) == 0.0, "outside the table is 0");

   CHECK(near_to(hertz_to_mel(1000.0), 15.0, 1e-12) && near_to(hertz_to_mel(200.0), 3.0, 1e-12), "the mel scale's fixed points");
   CHECK(near_to(mel_to_hertz(hertz_to_mel(6400.0)), 6400.0, 1e-9) && near_to(hertz_to_mel(6400.0), 42.0, 1e-9),
         "6400 Hz is 27 mel above 1000 Hz");

   CHECK(!make_mel_filters(0, filters, error) && !error.empty(), "no mel bins is refused");
   CHECK(!make_mel_filters(-80, filters, error) && !make_mel_filters(MAX_MELS + 1, filters, error), "so are too few and too many");
   CHECK(make_mel_filters(1, filters, error) && make_mel_filters(MAX_MELS, filters, error), "1 and the most are made");
}

// ---- WAV and raw PCM ----

static void test_formats() {
   Audio audio;
   std::string error;
   Format format;

   // 16 bit: -32768 is -1, 16384 is 0.5
   Bytes samples;
   for(const int value : { -32768, 0, 16384, 32767, -1 }) {
      put16(samples, (uint32_t)(value & 0xffff));
   }
   CHECK(decode_copy(wav_of(format, samples), audio, error), "16 bit PCM is read");
   CHECK(audio.samples == std::vector<float>({ -1.0f, 0.0f, 0.5f, 32767.0f / 32768.0f, -1.0f / 32768.0f }), "scaled by 32768");
   CHECK(audio.source_rate == 16000 && audio.source_channels == 1 && audio.source_bits == 16 && !audio.source_is_float &&
         audio.source_frames == 5 && audio.duration_ms() == 0, "with what the file says of itself");

   // 8 bit is unsigned: 0 is -1, 128 is 0
   format.bits = 8;
   CHECK(decode_copy(wav_of(format, { 0, 128, 255, 64 }), audio, error), "8 bit PCM is read");
   CHECK(audio.samples == std::vector<float>({ -1.0f, 0.0f, 127.0f / 128.0f, -0.5f }), "unsigned, scaled by 128");

   // 24 bit, with its sign in the third byte
   format.bits = 24;
   CHECK(decode_copy(wav_of(format, { 0x00, 0x00, 0x80, 0x00, 0x00, 0x40, 0xff, 0xff, 0xff, 0x01, 0x00, 0x00 }), audio, error),
         "24 bit PCM is read");
   CHECK(audio.samples == std::vector<float>({ -1.0f, 0.5f, -1.0f / 8388608.0f, 1.0f / 8388608.0f }), "scaled by 2^23");

   format.bits = 32;
   samples.clear();
   for(const uint32_t value : { 0x80000000u, 0x40000000u, 0xffffff00u, 0x00000000u }) {
      put32(samples, value);
   }
   CHECK(decode_copy(wav_of(format, samples), audio, error), "32 bit PCM is read");
   CHECK(audio.samples == std::vector<float>({ -1.0f, 0.5f, -256.0f / 2147483648.0f, 0.0f }), "scaled by 2^31");

   // floating point, kept as it is: beyond -1..1 too
   format.tag = 3;
   samples.clear();
   for(const float value : { 0.25f, -1.5f, 0.0f, 3.0e38f }) {
      put_float(samples, value);
   }
   CHECK(decode_copy(wav_of(format, samples), audio, error), "32 bit floating point is read");
   CHECK(audio.samples == std::vector<float>({ 0.25f, -1.5f, 0.0f, 3.0e38f }) && audio.source_is_float, "unscaled");

   format.bits = 64;
   samples.clear();
   for(const double value : { 0.25, -0.125, 1.0e300, -1.0e300 }) {
      put_double(samples, value);
   }
   CHECK(decode_copy(wav_of(format, samples), audio, error), "64 bit floating point is read");
   const float most = std::numeric_limits<float>::max();
   CHECK(audio.samples == std::vector<float>({ 0.25f, -0.125f, most, -most }), "a value no float holds becomes the largest float");

   // channels whose sum no double holds, and whose mean one does
   Format four;
   four.tag = 3;
   four.bits = 64;
   four.channels = 4;
   samples.clear();
   for(const double value : { 1.0e308, 1.0e308, -1.0e308, -1.0e308, 1.0e308, 1.0e308, 1.0e308, 1.0e308, 0.5, 0.25, -0.25, 0.5 }) {
      put_double(samples, value);
   }
   CHECK(decode_copy(wav_of(four, samples), audio, error), "four channels of the largest doubles are read");
   CHECK(audio.samples == std::vector<float>({ 0.0f, most, 0.25f }), "as their mean: silence where they cancel, not the largest float");

   // and the largest doubles there are, all one way, when resampling: the mean is past a
   // double by a rounding, and the sound keeps its side of zero
   Format three;
   three.tag = 3;
   three.bits = 64;
   three.channels = 3;
   three.rate = 8000;
   for(const double sign : { -1.0, 1.0 }) {
      samples.clear();
      for(int i = 0; i < 3 * 40; ++i) {
         put_double(samples, sign * std::numeric_limits<double>::max());
      }
      bool same_side = decode_copy(wav_of(three, samples), audio, error) && audio.samples.size() == 80;
      for(const float value : audio.samples) {
         same_side = same_side && std::isfinite(value) && value * sign > 0.0f;
      }
      CHECK(same_side && audio.samples[0] * sign > 1e38f && audio.samples[40] == (float)sign * most,
            "the largest doubles in every channel stay on their side of zero");
   }

   // extensible: the same samples behind the longer header
   Format wide;
   wide.extensible = true;
   wide.bits = 24;
   wide.valid_bits = 20;
   wide.channels = 2;
   CHECK(decode_copy(wav_of(wide, { 0x00, 0x00, 0x40, 0x00, 0x00, 0x20, 0x00, 0x00, 0x80, 0x00, 0x00, 0x80 }), audio, error),
         "extensible PCM is read");
   CHECK(audio.samples == std::vector<float>({ 0.375f, -1.0f }) && audio.source_channels == 2, "and its two channels are averaged");
   wide.tag = 3;
   wide.bits = 32;
   wide.valid_bits = -1;
   wide.channels = 1;
   samples.clear();
   put_float(samples, 0.75f);
   CHECK(decode_copy(wav_of(wide, samples), audio, error) && audio.samples == std::vector<float>({ 0.75f }),
         "extensible floating point is read");

   // six channels: the mean of each frame
   Format many;
   many.channels = 6;
   samples.clear();
   for(const int value : { 6000, 12000, -6000, 0, 3000, 3000, -32768, -32768, -32768, -32768, -32768, -32768 }) {
      put16(samples, (uint32_t)(value & 0xffff));
   }
   CHECK(decode_copy(wav_of(many, samples), audio, error), "six channels are read");
   CHECK(audio.samples.size() == 2 && near_to(audio.samples[0], 3000.0 / 32768.0, 1e-9) && audio.samples[1] == -1.0f,
         "as the mean of the six");

   // other chunks, of odd length too, before and after the samples
   Bytes chunks;
   put_chunk(chunks, "JUNK", { 1, 2, 3 });
   put_chunk(chunks, "fmt ", format_chunk(Format()));
   put_chunk(chunks, "LIST", { 'I', 'N', 'F', 'O', 0 });
   put_chunk(chunks, "data", { 0x00, 0x40, 0x00, 0xc0 });
   put_chunk(chunks, "id3 ", { 9, 9, 9, 9, 9, 9, 9 });
   CHECK(decode_copy(riff_of(chunks), audio, error) && audio.samples == std::vector<float>({ 0.5f, -0.5f }),
         "chunks that are not audio are passed over");

   // bytes after what the header states are not the file's
   Bytes trailed = wav_of(Format(), { 0x00, 0x40 });
   trailed.insert(trailed.end(), { 'd', 'a', 't', 'a', 0xff, 0xff, 0xff, 0xff });
   CHECK(decode_copy(trailed, audio, error) && audio.samples == std::vector<float>({ 0.5f }), "bytes after the file's end are ignored");

   // raw PCM, with the format stated
   const Bytes raw = { 0x00, 0x40, 0x00, 0x40, 0x00, 0xc0, 0x00, 0x00 };
   CHECK(decode_pcm(raw.data(), raw.size(), 16000, 2, 16, false, audio, error) &&
         audio.samples == std::vector<float>({ 0.5f, -0.25f }), "raw 16 bit stereo is read");
   CHECK(!decode_pcm(raw.data(), raw.size(), 16000, 3, 16, false, audio, error) && error.find("whole number") != std::string::npos,
         "raw PCM that is not whole frames is refused");
   CHECK(!decode_pcm(raw.data(), 0, 16000, 1, 16, false, audio, error) && !decode_pcm(nullptr, 8, 16000, 1, 16, false, audio, error),
         "so is none");
   CHECK(!decode_pcm(raw.data(), raw.size(), 16000, 1, 16, true, audio, error) && error.find("floating point") != std::string::npos,
         "and 16 bit floating point");
}

static void test_bad_input() {
   const Bytes two = { 0x00, 0x40, 0x00, 0xc0 };
   const Bytes good = wav_of(Format(), two);
   Audio audio;
   std::string error;
   CHECK(decode_copy(good, audio, error), "the file the bad ones are made from is read");

   // not a WAV file at all
   CHECK(refused({}, "too short"), "no bytes");
   CHECK(refused({ 'R', 'I', 'F', 'F', 4, 0, 0, 0, 'W', 'A', 'V' }, "too short"), "eleven bytes");
   CHECK(refused({ 'I', 'D', '3', 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, "not a WAV file"), "an MP3's first bytes");
   CHECK(refused({ 0xff, 0xd8, 0xff, 0xe0, 0, 16, 'J', 'F', 'I', 'F', 0, 1, 1, 0 }, "not a WAV file"), "a picture");
   CHECK(refused({ 'R', 'F', '6', '4', 0xff, 0xff, 0xff, 0xff, 'W', 'A', 'V', 'E' }, "RF64"), "RF64 is named");
   CHECK(refused({ 'R', 'I', 'F', 'X', 0, 0, 0, 4, 'W', 'A', 'V', 'E' }, "RIFX"), "RIFX is named");
   CHECK(refused({ 'R', 'I', 'F', 'F', 4, 0, 0, 0, 'A', 'V', 'I', ' ' }, "not a WAV file"), "another RIFF file");
   CHECK(refused({ 'R', 'I', 'F', 'F', 4, 0, 0, 0, 'W', 'A', 'V', 'E' }, "no 'fmt ' chunk"), "a WAV file with nothing in it");
   CHECK(refused({ 'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E' }, "less than its own header"), "a size of 0");

   // sizes that are not true
   Bytes file = good;
   file[4] += 1;
   CHECK(refused(file, "bytes and"), "a file one byte shorter than it says");
   file = good;
   file[4] = 0xfe;
   file[5] = file[6] = file[7] = 0xff;
   CHECK(refused(file, "bytes and"), "a file that says it is 4 GB");
   bool cut = true;
   for(size_t length = 0; length < good.size(); ++length) {
      cut = cut && refused(Bytes(good.begin(), good.begin() + length), "");
   }
   CHECK(cut, "the file cut short at every length is refused");

   const size_t data_at = good.size() - two.size() - 8;
   file = good;
   file[data_at + 4] = 5;
   CHECK(refused(file, "'data' chunk says it holds 5 bytes and 4 are left"), "a data chunk one byte longer than the file");
   file[data_at + 4] = 0xfe;
   file[data_at + 5] = file[data_at + 6] = file[data_at + 7] = 0xff;
   CHECK(refused(file, "'data' chunk says it holds 4294967294"), "a data chunk of 4 GB");

   // Sizes that were never filled in: a program that writes a WAV file to a pipe cannot go
   // back to write them, and leaves 0xFFFFFFFF (ffmpeg does). Those are read to the end of
   // the file; a frame the end cut is dropped. No other size past the end is taken.
   Bytes piped = good;
   piped[4] = piped[5] = piped[6] = piped[7] = 0xff;
   piped[data_at + 4] = piped[data_at + 5] = piped[data_at + 6] = piped[data_at + 7] = 0xff;
   CHECK(decode_copy(piped, audio, error) && audio.samples == std::vector<float>({ 0.5f, -0.5f }),
         "a file whose sizes were never filled in is read to its end");
   piped.push_back(0x00);
   piped.push_back(0x20);
   piped.push_back(0x7f);
   CHECK(decode_copy(piped, audio, error) && audio.samples == std::vector<float>({ 0.5f, -0.5f, 0.25f }),
         "with what was written after, less a frame the end cut");
   piped = good;
   piped[data_at + 4] = piped[data_at + 5] = piped[data_at + 6] = piped[data_at + 7] = 0xff;
   CHECK(decode_copy(piped, audio, error) && audio.samples.size() == 2, "the data size alone");
   piped.insert(piped.end(), { 0x00, 0x20 });
   CHECK(decode_copy(piped, audio, error) && audio.samples.size() == 2, "which reads to the end the file states, not past it");
   piped = good;
   piped[4] = piped[5] = piped[6] = piped[7] = 0xff;
   piped.insert(piped.end(), { 'L', 'I', 'S', 'T', 2, 0, 0, 0, 1, 2 });
   CHECK(decode_copy(piped, audio, error) && audio.samples.size() == 2, "the file size alone: the chunks say where the samples end");
   // 8-bit samples of odd length are padded with a byte of 0, which is not a sample
   Format eight;
   eight.bits = 8;
   Bytes padded = wav_of(eight, Bytes(4, 0x80));
   const size_t eight_data = padded.size() - 4 - 8;
   padded[4] = padded[5] = padded[6] = padded[7] = 0xff;
   padded[eight_data + 4] = padded[eight_data + 5] = padded[eight_data + 6] = padded[eight_data + 7] = 0xff;
   padded.back() = 0;
   CHECK(decode_copy(padded, audio, error) && audio.samples == std::vector<float>(3, 0.0f), "the padding byte is not a sample");
   padded.back() = 0x80;
   CHECK(decode_copy(padded, audio, error) && audio.samples.size() == 4, "an even count of 8-bit samples keeps them all");
   padded.back() = 0;
   padded.pop_back();
   padded.back() = 0;
   CHECK(decode_copy(padded, audio, error) && audio.samples.size() == 3, "an odd count has no padding here, so its 0 is a sample");
   piped = good;
   piped[4] = piped[5] = piped[6] = piped[7] = 0xff;
   piped[data_at + 4] = piped[data_at + 5] = piped[data_at + 6] = piped[data_at + 7] = 0xff;
   piped.resize(data_at + 8 + 1);
   CHECK(refused(piped, "no samples"), "a file never filled in that ends before a whole frame");
   piped = good;
   piped[16] = piped[17] = piped[18] = piped[19] = 0xff;
   CHECK(refused(piped, "'fmt ' chunk says it holds"), "only the samples may be of unstated length");
   // samples of unstated length end the file: what the end cut off a frame is not a chunk.
   // Six channels of 16 bits, and eight bytes of a seventh frame's twelve:
   Format six;
   six.channels = 6;
   Bytes cut_frame = wav_of(six, Bytes(24, 0x10));
   const size_t six_data = cut_frame.size() - 24 - 8;
   cut_frame[4] = cut_frame[5] = cut_frame[6] = cut_frame[7] = 0xff;
   cut_frame[six_data + 4] = cut_frame[six_data + 5] = cut_frame[six_data + 6] = cut_frame[six_data + 7] = 0xff;
   cut_frame.insert(cut_frame.end(), 8, 0xff);
   CHECK(decode_copy(cut_frame, audio, error) && audio.samples.size() == 2 && audio.source_channels == 6,
         "eight bytes of a cut frame are dropped, not read as a chunk");
   for(size_t extra = 1; extra < 12; ++extra) {
      Bytes longer = wav_of(six, Bytes(24, 0x10));
      longer[six_data + 4] = longer[six_data + 5] = longer[six_data + 6] = longer[six_data + 7] = 0xff;
      longer[4] = (uint8_t)(longer[4] + extra);
      longer.insert(longer.end(), extra, 'A');
      CHECK(decode_copy(longer, audio, error) && audio.samples.size() == 2, "whatever the length of what was cut");
   }

   // a chunk header that the file's end cuts, inside the size the file states
   file = good;
   file.insert(file.end(), { 'L', 'I', 'S', 'T' });
   file[4] += 4;
   CHECK(refused(file, "ends inside a chunk's header"), "four bytes of a chunk header at the end");
   file.insert(file.end(), { 0, 0, 0 });
   file[4] += 3;
   CHECK(refused(file, "ends inside a chunk's header"), "seven bytes of one");
   file.push_back(0);
   file[4] += 1;
   CHECK(decode_copy(file, audio, error) && audio.samples.size() == 2, "a whole header of an empty chunk is a chunk");
   file = good;
   file.push_back(0);
   file[4] += 1;
   CHECK(refused(file, "ends inside a chunk's header"), "one byte after the samples");

   // a chunk after the samples is checked as the ones before them are
   Bytes chunks_after;
   put_chunk(chunks_after, "fmt ", format_chunk(Format()));
   put_chunk(chunks_after, "data", two);
   put_chunk(chunks_after, "id3 ", { 1, 2, 3, 4 });
   file = riff_of(chunks_after);
   CHECK(decode_copy(file, audio, error), "a chunk after the samples is passed over");
   file[file.size() - 8] = 200;
   CHECK(refused(file, "'id3 ' chunk says it holds 200 bytes and 4 are left"), "unless it says it is longer than the file");
   file = good;
   file[data_at + 4] = 3;
   CHECK(refused(file, "whole number"), "a data chunk that ends inside a frame");
   file[data_at + 4] = 0;
   CHECK(refused(file, "no samples"), "a data chunk of nothing");
   file = good;
   file[16] = 0xf0;
   file[19] = 0x7f;
   CHECK(refused(file, "'fmt ' chunk says it holds"), "a format chunk longer than the file");
   file = good;
   file[12] = 0x01;
   CHECK(refused(file, "no 'fmt ' chunk before"), "a format chunk under another name");
   file[19] = 0x7f;
   CHECK(refused(file, "'?mt ' chunk says"), "a chunk name that cannot be printed, in a message");

   // chunks missing, twice, or out of order
   Bytes chunks;
   put_chunk(chunks, "fmt ", format_chunk(Format()));
   CHECK(refused(riff_of(chunks), "no samples"), "a format and no samples");
   put_chunk(chunks, "fmt ", format_chunk(Format()));
   put_chunk(chunks, "data", two);
   CHECK(refused(riff_of(chunks), "two 'fmt '"), "two formats");
   chunks.clear();
   put_chunk(chunks, "data", two);
   put_chunk(chunks, "fmt ", format_chunk(Format()));
   CHECK(refused(riff_of(chunks), "no 'fmt ' chunk before"), "samples before their format");
   chunks.clear();
   put_chunk(chunks, "fmt ", Bytes(15, 1));
   put_chunk(chunks, "data", two);
   CHECK(refused(riff_of(chunks), "it needs 16"), "a format chunk of 15 bytes");

   // formats that cannot be
   Format format;
   format.channels = 0;
   CHECK(refused(wav_of(format, two), "0 channels"), "no channels");
   format.channels = 65535;
   CHECK(refused(wav_of(format, Bytes(65535 * 2, 0)), "65535 channels"), "65535 channels");
   format.channels = MAX_CHANNELS + 1;
   CHECK(refused(wav_of(format, Bytes((MAX_CHANNELS + 1) * 2, 0)), "channels"), "one channel too many");
   format = Format();
   for(const uint32_t rate : { 0u, 1u, MIN_RATE - 1, MAX_RATE + 1, 0x7fffffffu, 0xffffffffu }) {
      format.rate = rate;
      CHECK(refused(wav_of(format, two), "sample rate"), "a rate that is not sound");
   }
   format = Format();
   for(const uint32_t bits : { 0u, 1u, 12u, 20u, 40u, 64u, 65528u }) {
      format.bits = bits;
      format.block = 2;
      CHECK(refused(wav_of(format, two), "bits"), "integer samples of a size not read");
   }
   format = Format();
   format.tag = 3;
   for(const uint32_t bits : { 8u, 16u, 24u, 80u }) {
      format.bits = bits;
      CHECK(refused(wav_of(format, Bytes(40, 0)), "floating point"), "floating point of a size not read");
   }
   format = Format();
   format.block = 4;
   CHECK(refused(wav_of(format, two), "frames are 4 bytes"), "a frame size that is not channels times sample size");
   format.block = 0;
   CHECK(refused(wav_of(format, two), "frames are 0 bytes"), "a frame size of 0");
   format = Format();
   for(const uint32_t tag : { 0u, 2u, 6u, 7u, 0x55u, 0xffffu }) {
      format.tag = tag;
      CHECK(refused(wav_of(format, two), "PCM and floating point are read"), "compressed audio is named");
   }
   format.tag = 0x55;
   CHECK(refused(wav_of(format, two), "MP3"), "MP3 in a WAV file by its name");

   // extensible headers
   format = Format();
   format.extensible = true;
   format.valid_bits = 17;
   CHECK(refused(wav_of(format, two), "17 bits are used"), "more bits used than a sample has");
   format.valid_bits = -1;
   file = wav_of(format, two);
   file[20 + 26] ^= 0x01;
   CHECK(refused(file, "extensible format"), "an extensible format that is not PCM");
   file = wav_of(format, two);
   file[20 + 16] = 21;
   CHECK(refused(file, "too short"), "an extension shorter than it must be");
   file = wav_of(format, two);
   file[20 + 16] = 23;
   CHECK(refused(file, "says its extension is 23 bytes and 22 are there"), "an extension longer than its chunk");
   chunks.clear();
   Bytes short_format = format_chunk(format);
   short_format.resize(24);
   put_chunk(chunks, "fmt ", short_format);
   put_chunk(chunks, "data", two);
   CHECK(refused(riff_of(chunks), "too short"), "an extensible format chunk cut short");
   format.tag = 0xfffe;
   CHECK(refused(wav_of(format, two), "nested"), "an extensible format inside an extensible format");

   // samples that are not numbers
   format = Format();
   format.tag = 3;
   format.bits = 32;
   for(const float value : { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                             -std::numeric_limits<float>::infinity() }) {
      Bytes samples;
      put_float(samples, 0.5f);
      put_float(samples, value);
      CHECK(refused(wav_of(format, samples), "sample 1 is not a number"), "a 32 bit sample that is not a number");
   }
   format.bits = 64;
   format.rate = 44100;
   Bytes samples;
   for(int i = 0; i < 300; ++i) {
      put_double(samples, i == 200 ? std::numeric_limits<double>::quiet_NaN() : 0.1);
   }
   CHECK(refused(wav_of(format, samples), "sample 200 is not a number"), "nor a 64 bit one, when resampling");

   // longer than is accepted: 8 bit at 1000 Hz for four hours and one sample
   format = Format();
   format.bits = 8;
   format.rate = MIN_RATE;
   CHECK(refused(wav_of(format, Bytes((size_t)(MAX_SECONDS * MIN_RATE + 1), 128)), "longer than"), "audio longer than the limit");

   // to another rate than 16 kHz: more samples than MAX_SAMPLES are refused before any is
   // made (11184811 frames from 1 kHz to 384 kHz are 128 more than 32 bits count)
   const Bytes many(11184811, 128);
   PcmView view;
   std::vector<float> resampled(3, 1.0f);
   CHECK(raw_pcm(many.data(), many.size(), MIN_RATE, 1, 8, false, view, error), "three hours at 1 kHz are audio");
   CHECK(resampled_length(view.frames, MIN_RATE, MAX_RATE) == 4294967424ull && MAX_SAMPLES < 0xffffffffull,
         "which at 384 kHz is more samples than 32 bits count");
   CHECK(!resample_mono(view, resampled, error, MAX_RATE) && resampled.empty() && error.find("more than") != std::string::npos,
         "more samples than the limit are not made");
   CHECK(resample_mono(view, resampled, error) && resampled.size() == 11184811ull * 16, "at 16 kHz the same audio is");
}

// A valid file with bytes changed, cut and grown at random: whatever comes back, nothing is
// read outside the buffer (the sanitizer's part) and a refusal has a reason and no samples.
static void test_changed_files() {
   Format wide;
   wide.extensible = true;
   wide.channels = 2;
   wide.rate = 22050;
   Format doubles;
   doubles.tag = 3;
   doubles.bits = 64;
   doubles.rate = 8000;
   std::vector<Bytes> files;
   Bytes chunks;
   put_chunk(chunks, "LIST", { 'I', 'N', 'F', 'O', 0 });
   put_chunk(chunks, "fmt ", format_chunk(Format()));
   put_chunk(chunks, "data", Bytes(64, 7));
   files.push_back(riff_of(chunks));
   files.push_back(wav_of(wide, Bytes(128, 3)));
   files.push_back(wav_of(doubles, Bytes(160, 0)));

   const std::vector<int32_t> drawn = lcg(99, 6 * 30000);
   size_t next = 0, accepted = 0, unexplained = 0;
   for(int round = 0; round < 30000; ++round) {
      Bytes file = files[(size_t)round % files.size()];
      const int changes = 1 + (drawn[next++] & 3);
      for(int change = 0; change < changes; ++change) {
         // mostly in the headers, where the sizes and counts are
         const size_t at = (size_t)(drawn[next++] + 32768) % (change == 0 ? std::min<size_t>(file.size(), 72) : file.size());
         const int32_t value = drawn[next++];
         file[at] = (value & 0x300) == 0 ? 0xff : (value & 0x300) == 0x100 ? 0x00 : (uint8_t)value;
      }
      if(round % 7 == 0) {
         file.resize((size_t)(drawn[next] + 32768) % (file.size() + 1));
      }
      else if(round % 11 == 0) {
         file.resize(file.size() + (size_t)(drawn[next] & 0xff), 0x41);
      }
      next = (next + 1) % (drawn.size() - 16);

      Audio audio;
      std::string error;
      if(decode_copy(file, audio, error)) {
         ++accepted;
         // a file that is taken gives no more than its bytes could hold
         if(audio.samples.empty() || audio.samples.size() > file.size() * 16) {
            ++unexplained;
         }
      }
      else if(error.empty() || !audio.samples.empty()) {
         ++unexplained;
      }
   }
   CHECK(unexplained == 0, "a changed file is read whole or refused with a reason");
   CHECK(accepted > 100 && accepted < 29000, "and both happen");
}

// ---- resampling ----

static Bytes pcm16_of(const std::vector<int32_t>& values) {
   Bytes bytes;
   for(const int32_t value : values) {
      put16(bytes, (uint32_t)(value & 0xffff));
   }
   return bytes;
}

// a tone of half amplitude as 32 bit floating point, resampled; the level of the middle of
// what comes out against the level that went in, in decibels
static double level_through(uint32_t rate, double hertz) {
   Bytes bytes;
   for(uint32_t i = 0; i < rate; ++i) {
      put_float(bytes, (float)(0.5 * std::sin(2.0 * PI * hertz * (double)i / (double)rate)));
   }
   Audio audio;
   std::string error;
   if(!decode_pcm(bytes.data(), bytes.size(), rate, 1, 32, true, audio, error) || audio.samples.size() != TARGET_RATE) {
      return 1000.0;
   }
   double sum = 0.0;
   for(size_t i = 2000; i < 14000; ++i) {
      sum += (double)audio.samples[i] * audio.samples[i];
   }
   return 20.0 * std::log10(std::sqrt(sum / 12000.0) / (0.5 / std::sqrt(2.0)) + 1e-30);
}

static void test_resample() {
   // torchaudio's values, sample by sample
   size_t cases = 0;
   for(const ResampleGolden& golden : RESAMPLED) {
      ++cases;
      const Bytes bytes = pcm16_of(lcg(golden.rate, golden.frames));
      Audio audio;
      std::string error;
      CHECK(decode_pcm(bytes.data(), bytes.size(), golden.rate, 1, 16, false, audio, error), "the audio is resampled");
      CHECK(audio.samples.size() == golden.count && resampled_length(golden.frames, golden.rate) == golden.count,
            "to as many samples as torchaudio gives");
      double worst = 0.0;
      for(size_t i = 0; i < std::min(audio.samples.size(), golden.count); ++i) {
         worst = worse(worst, std::fabs((double)audio.samples[i] - golden.samples[i]));
      }
      if(worst > 1.5e-7) {
         std::printf("  %u Hz: off by %g\n", golden.rate, worst);
      }
      // a float holds a value below 1.5 to within 6e-8; the reference is in doubles
      CHECK(worst <= 1.5e-7, "each sample is torchaudio's, to a float's precision");
   }
   CHECK(cases == 9, "all of torchaudio's cases are there");

   // past the first 4096 samples, which are made a block at a time: every sample
   cases = 0;
   for(const ResampleLong& golden : RESAMPLED_LONG) {
      ++cases;
      const Bytes bytes = pcm16_of(lcg(golden.rate + 1, golden.frames));
      Audio audio;
      std::string error;
      CHECK(decode_pcm(bytes.data(), bytes.size(), golden.rate, 1, 16, false, audio, error) &&
            audio.samples.size() == golden.count && golden.count > 4096 + 64, "audio of more than one block is resampled");
      if(audio.samples.size() != golden.count) {
         continue;
      }
      // a sample that is not a number is wrong: no comparison with one is true
      const auto wrong = [&golden](const std::vector<float>& samples) {
         size_t count = 0;
         for(size_t i = 0; i < golden.count; ++i) {
            count += std::fabs((double)samples[i] - golden.samples[i]) <= 1.5e-7 ? 0 : 1;
         }
         return count;
      };
      CHECK(wrong(audio.samples) == 0, "each sample past the first block is torchaudio's too");
      std::vector<float> changed = audio.samples;
      changed[4096] = -changed[4096];
      CHECK(std::fabs(audio.samples[4096]) > 1e-4 && wrong(changed) == 1, "one sample of the wrong sign does not pass");
      changed = audio.samples;
      std::swap(changed[4150], changed[4151]);
      CHECK(wrong(changed) == 2, "nor two samples exchanged");
      changed = audio.samples;
      changed[4150] = std::numeric_limits<float>::quiet_NaN();
      CHECK(wrong(changed) == 1, "nor a sample that is not a number");
   }
   CHECK(cases == 2, "all of torchaudio's longer cases are there");

   // What a resampler is for, by hand: a tone below half the new rate comes through at its
   // level, and one above it, which would come out as a false tone (12 kHz as 4 kHz), is
   // removed. torchaudio's filter begins to fall near 7 kHz and reaches -40 dB by 10 kHz.
   for(const uint32_t rate : { 44100u, 48000u, 96000u }) {
      CHECK(std::fabs(level_through(rate, 1000.0)) < 0.05, "1 kHz comes through at its level");
      CHECK(std::fabs(level_through(rate, 3000.0)) < 0.05, "3 kHz comes through at its level");
      CHECK(level_through(rate, 10000.0) < -40.0, "10 kHz is at least 40 dB down");
      CHECK(level_through(rate, 12000.0) < -50.0, "12 kHz is at least 50 dB down");
      CHECK(level_through(rate, 15000.0) < -70.0, "15 kHz is at least 70 dB down");
   }
   // and the tone that comes through is the tone that went in: 1 kHz at 16 kHz, sample by sample
   {
      Bytes bytes;
      for(uint32_t i = 0; i < 48000; ++i) {
         put_double(bytes, 0.5 * std::sin(2.0 * PI * 1000.0 * (double)i / 48000.0));
      }
      Audio audio;
      std::string error;
      CHECK(decode_pcm(bytes.data(), bytes.size(), 48000, 1, 64, true, audio, error), "a 64 bit tone is resampled");
      double worst = 0.0;
      for(size_t i = 100; i + 100 < audio.samples.size(); ++i) {
         worst = worse(worst, std::fabs(audio.samples[i] - 0.5 * std::sin(2.0 * PI * 1000.0 * (double)i / 16000.0)));
      }
      CHECK(audio.samples.size() == 16000 && worst < 2e-3, "a 1 kHz tone at 48 kHz is the same tone at 16 kHz");
   }
   // raising the rate: 1 kHz at 8 kHz
   CHECK(std::fabs(level_through(8000, 1000.0)) < 0.05 && std::fabs(level_through(11025, 2000.0)) < 0.05,
         "a tone comes through a rise in rate at its level");

   // at 16 kHz already: the samples themselves
   const std::vector<int32_t> values = lcg(5, 10000);
   const Bytes bytes = pcm16_of(values);
   Audio audio;
   std::string error;
   CHECK(decode_pcm(bytes.data(), bytes.size(), 16000, 1, 16, false, audio, error) && audio.samples.size() == values.size(),
         "audio at 16 kHz is read");
   bool same = true;
   for(size_t i = 0; i < values.size(); ++i) {
      same = same && audio.samples[i] == (float)(values[i] / 32768.0);
   }
   CHECK(same && audio.duration_ms() == 625, "and is not changed");

   // rates with no common factor: the table of kernels stays small and the work bounded
   for(const uint32_t rate : { MAX_RATE - 1, MIN_RATE + 1, 15999u, 16001u }) {
      const Bytes odd = pcm16_of(lcg(rate, rate / 10));
      CHECK(decode_pcm(odd.data(), odd.size(), rate, 1, 16, false, audio, error) && audio.samples.size() >= 1598 &&
            audio.samples.size() <= 1600 && audio.samples.size() == resampled_length(rate / 10, rate),
            "a tenth of a second at an odd rate is 1600 samples, or just under");
      bool bounded = true;
      for(const float sample : audio.samples) {
         bounded = bounded && std::isfinite(sample) && std::fabs(sample) < 4.0f;
      }
      CHECK(bounded, "of ordinary size");
   }
   // and no more of the source is decoded than the output needs: each frame once, and for
   // each block of output the reach of the filter on either side. A second at the rate whose
   // period against 16000 is longest:
   {
      const uint32_t rate = MAX_RATE - 1;
      const Bytes odd = pcm16_of(lcg(7, rate));
      PcmView view;
      std::vector<float> samples;
      ResampleWork work;
      CHECK(raw_pcm(odd.data(), odd.size(), rate, 1, 16, false, view, error) &&
            resample_mono(view, samples, error, TARGET_RATE, &work) && samples.size() == 16000, "a second at an odd rate");
      CHECK(work.decoded >= view.frames && work.decoded <= view.frames + view.frames / 20,
            "decodes each source frame once, and little more");
      CHECK(work.largest_block <= 150000, "in blocks of what 4096 samples of output need");
      // one frame of it
      CHECK(raw_pcm(odd.data(), 2, rate, 1, 16, false, view, error) && resample_mono(view, samples, error, TARGET_RATE, &work) &&
            samples.size() == 1, "one frame at an odd rate");
      CHECK(work.decoded == 1 && work.largest_block <= 1024, "decodes one frame, in a block the filter's reach long");
      // the same samples as before the blocks were cut down: torchaudio's cases above, and
      const Bytes usual = pcm16_of(lcg(8, 44100));
      CHECK(raw_pcm(usual.data(), usual.size(), 44100, 1, 16, false, view, error) &&
            resample_mono(view, samples, error, TARGET_RATE, &work) && samples.size() == 16000, "a second at 44100 Hz");
      CHECK(work.decoded >= 44100 && work.decoded <= 44100 + 4 * 40 && work.largest_block <= 4096 * 3,
            "decodes its frames once, and the filter's reach again for each of its four blocks");
   }
   CHECK(resampled_length(1, 44100) == 1 && resampled_length(441, 44100) == 160 && resampled_length(442, 44100) == 161,
         "the length is rounded up");

   // a view that was not checked is refused, not trusted
   PcmView view;
   std::vector<float> samples;
   CHECK(!resample_mono(view, samples, error), "an empty view is refused");
   CHECK(raw_pcm(bytes.data(), bytes.size(), 16000, 1, 16, false, view, error), "a view is made");
   double one = 0.0;
   CHECK(!read_mono(view, view.frames, 1, &one, error) && !read_mono(view, 5, (size_t)view.frames, &one, error),
         "frames outside the view are not read");
   view.rate = 0;
   CHECK(!resample_mono(view, samples, error) && samples.empty(), "a rate of 0 is refused");
   view.rate = 16000;
   CHECK(!resample_mono(view, samples, error, 0), "so is a rate of 0 to resample to");
}

// ---- features ----

static std::vector<float> feature_signal() {
   // gen_goldens.py's feature_signal: loud, quiet, silent, loud
   const std::vector<int32_t> drawn = lcg(1, FEATURE_SAMPLES);
   std::vector<float> signal(FEATURE_SAMPLES);
   for(size_t i = 0; i < FEATURE_SAMPLES; ++i) {
      int32_t value = drawn[i];
      if(i < 200000) {
         value >>= 2;
      }
      else if(i < 300000) {
         value >>= 9;
      }
      else if(i < 380000) {
         value = 0;
      }
      else {
         value >>= 1;
      }
      signal[i] = (float)(value / 32768.0);
   }
   return signal;
}

// the sum of each row and of each frame against transformers': a value in the wrong place,
// which the sampled values and the sum of all values need not show, changes two of them
static bool sums_agree(const std::vector<float>& features, int mels, const double* row_sums, const double* frame_sums) {
   // a float's step at these values is 1.2e-7: 2e-7 a value
   bool agree = true;
   for(int mel = 0; mel < mels; ++mel) {
      double total = 0.0;
      for(size_t frame = 0; frame < WINDOW_FRAMES; ++frame) {
         total += features[(size_t)mel * WINDOW_FRAMES + frame];
      }
      agree = agree && std::fabs(total - row_sums[mel]) <= (double)WINDOW_FRAMES * 2e-7;
   }
   for(size_t frame = 0; frame_sums && frame < WINDOW_FRAMES; ++frame) {
      double total = 0.0;
      for(int mel = 0; mel < mels; ++mel) {
         total += features[(size_t)mel * WINDOW_FRAMES + frame];
      }
      agree = agree && std::fabs(total - frame_sums[frame]) <= (double)mels * 2e-7 + 1e-8;
   }
   return agree;
}

// whether every value, each under gen_goldens.py's weight for its place, adds up to transformers':
// errors that cancel in a row and in a frame, two up and two down at the corners of a rectangle, do not
// cancel here
static bool mixed_agrees(const std::vector<float>& features, double mixed) {
   const std::vector<int32_t> weights = lcg(9, features.size());
   double total = 0.0;
   for(size_t i = 0; i < features.size(); ++i) {
      total += (double)features[i] * (weights[i] / 32768.0);
   }
   // the float and double values differ by a step or so each, which weights of both signs cancel
   return std::fabs(total - mixed) <= 2e-3;
}

static void check_features(const std::vector<float>& signal, int mels, size_t first, const FeatureGolden* goldens,
                           size_t count, double sum, double mixed, const double* row_sums, const double* frame_sums = nullptr) {
   MelFilters filters;
   std::string error;
   std::vector<float> features;
   CHECK(make_mel_filters(mels, filters, error) && log_mel_window(signal.data(), signal.size(), first, filters, features, error),
         "the features are made");
   CHECK(features.size() == (size_t)mels * WINDOW_FRAMES, "a row of 3000 frames for each mel bin");
   if(features.size() != (size_t)mels * WINDOW_FRAMES) {
      return;
   }
   double worst = 0.0, total = 0.0;
   for(size_t i = 0; i < count; ++i) {
      worst = worse(worst, std::fabs(features[(size_t)goldens[i].mel * WINDOW_FRAMES + (size_t)goldens[i].frame] - goldens[i].value));
   }
   for(const float feature : features) {
      total += feature;
   }
   // a float's step at these values is 1.2e-7, and the two round at different points
   const double sum_within = (double)features.size() * 2e-7;
   if(worst > 2e-6 || std::fabs(total - sum) > sum_within) {
      std::printf("  %d mels from %zu: off by %g, sum by %g\n", mels, first, worst, total - sum);
   }
   // the design asks for 1e-4; a float's own step near 1 is 1.2e-7
   CHECK(count == 45 && worst <= 2e-6, "each value is WhisperFeatureExtractor's");
   CHECK(std::fabs(total - sum) <= sum_within, "and so is the sum of all of them");
   CHECK(sums_agree(features, mels, row_sums, frame_sums), "and the sum of each row, and of each frame where those are given");
   CHECK(mixed_agrees(features, mixed), "and each value is in its own place, by the weighted sum of all of them");
   {
      // errors the row and frame sums cannot see
      std::vector<float> changed = features;
      const size_t upper = 10 * WINDOW_FRAMES, lower = 11 * WINDOW_FRAMES;
      changed[upper + 100] += 0.25f;
      changed[upper + 101] -= 0.25f;
      changed[lower + 100] -= 0.25f;
      changed[lower + 101] += 0.25f;
      CHECK(sums_agree(changed, mels, row_sums, frame_sums) && !mixed_agrees(changed, mixed),
            "errors that cancel in every row and frame sum do not pass");
   }
   if(frame_sums) {
      // the sums can tell a value in the wrong place: each of these keeps the sum of all
      std::vector<float> changed = features;
      std::swap(changed[10 * WINDOW_FRAMES + 100], changed[10 * WINDOW_FRAMES + 101]);
      CHECK(!sums_agree(changed, mels, row_sums, frame_sums), "two frames of one row exchanged do not pass");
      changed = features;
      for(size_t frame = 0; frame < WINDOW_FRAMES; ++frame) {
         std::swap(changed[10 * WINDOW_FRAMES + frame], changed[11 * WINDOW_FRAMES + frame]);
      }
      CHECK(!sums_agree(changed, mels, row_sums, frame_sums), "two rows exchanged do not pass");
      changed = features;
      for(int mel = 0; mel < mels; ++mel) {
         float* row = changed.data() + (size_t)mel * WINDOW_FRAMES;
         std::rotate(row, row + WINDOW_FRAMES - 1, row + WINDOW_FRAMES);
      }
      CHECK(!sums_agree(changed, mels, row_sums, frame_sums), "every frame one late does not pass");
   }
}

static void test_features() {
   const std::vector<float> signal = feature_signal();
   check_features(signal, 80, 0, FEATURES_80_AT_0, sizeof(FEATURES_80_AT_0) / sizeof(FeatureGolden), FEATURES_80_AT_0_SUM, FEATURES_80_AT_0_MIXED,
                  FEATURES_80_AT_0_ROWS);
   check_features(signal, 80, 12345, FEATURES_80_AT_12345, sizeof(FEATURES_80_AT_12345) / sizeof(FeatureGolden), FEATURES_80_AT_12345_SUM, FEATURES_80_AT_12345_MIXED,
                  FEATURES_80_AT_12345_ROWS, FEATURES_80_AT_12345_FRAMES);
   check_features(signal, 80, 470000, FEATURES_80_AT_470000, sizeof(FEATURES_80_AT_470000) / sizeof(FeatureGolden), FEATURES_80_AT_470000_SUM, FEATURES_80_AT_470000_MIXED,
                  FEATURES_80_AT_470000_ROWS);
   check_features(signal, 128, 0, FEATURES_128_AT_0, sizeof(FEATURES_128_AT_0) / sizeof(FeatureGolden), FEATURES_128_AT_0_SUM, FEATURES_128_AT_0_MIXED,
                  FEATURES_128_AT_0_ROWS);
   check_features(signal, 128, 12345, FEATURES_128_AT_12345, sizeof(FEATURES_128_AT_12345) / sizeof(FeatureGolden), FEATURES_128_AT_12345_SUM, FEATURES_128_AT_12345_MIXED,
                  FEATURES_128_AT_12345_ROWS);
   check_features(signal, 128, 470000, FEATURES_128_AT_470000, sizeof(FEATURES_128_AT_470000) / sizeof(FeatureGolden), FEATURES_128_AT_470000_SUM, FEATURES_128_AT_470000_MIXED,
                  FEATURES_128_AT_470000_ROWS, FEATURES_128_AT_470000_FRAMES);

   MelFilters filters;
   std::string error;
   std::vector<float> features, padded_features;
   make_mel_filters(80, filters, error);

   // silence: the floor of 1e-10 is -10, and (-10 + 4) / 4 is -1.5
   const std::vector<float> silence(1000, 0.0f);
   CHECK(log_mel_window(silence.data(), silence.size(), 0, filters, features, error), "silence has features");
   bool floor = features.size() == 80 * WINDOW_FRAMES;
   for(const float feature : features) {
      floor = floor && feature == -1.5f;
   }
   CHECK(floor, "each of them -1.5");

   // A 1 kHz tone of amplitude a, by hand. It is 25 cycles of the 400 point window, so its
   // Hann-windowed transform is a * 400 / 4 at bin 25 and half of that at bins 24 and 26,
   // nothing elsewhere. The power is 10000 a^2, 2500 a^2 and 2500 a^2; a mel bin is those
   // times its three weights. With a = 0.1 the power is 100, 25 and 25. The filter with
   // corners at 968, 1005 and 1044 Hz weighs 1000 Hz (1000 - 968) / 37 = 0.85 and 1040 Hz
   // 0.10, times 2 / (1044 - 968) = 0.0264: 100 * 0.0225 + 25 * 0.0026 = 2.3, whose feature
   // is (log10(2.3) + 4) / 4 = 1.09. The floor is 8 below the largest, so 2 lower.
   const double amplitude = 0.1;
   std::vector<float> tone(WINDOW_SAMPLES + 1000);
   for(size_t i = 0; i < tone.size(); ++i) {
      tone[i] = (float)(amplitude * std::sin(2.0 * PI * 1000.0 * (double)i / 16000.0));
   }
   CHECK(log_mel_window(tone.data(), tone.size(), 0, filters, features, error), "a tone has features");
   double worst = 0.0, largest = -100.0;
   for(int mel = 0; mel < 80; ++mel) {
      const double power = 10000.0 * amplitude * amplitude;
      const double expected = power * filters.at(mel, 25) + power / 4.0 * (filters.at(mel, 24) + filters.at(mel, 26));
      largest = std::max(largest, std::log10(std::max(expected, 1e-10)));
   }
   for(int mel = 0; mel < 80; ++mel) {
      const double power = 10000.0 * amplitude * amplitude;
      const double expected = power * filters.at(mel, 25) + power / 4.0 * (filters.at(mel, 24) + filters.at(mel, 26));
      const double feature = (std::max(std::log10(std::max(expected, 1e-10)), largest - 8.0) + 4.0) / 4.0;
      for(const size_t frame : { 10, 1500, 2990 }) {
         worst = worse(worst, std::fabs(features[(size_t)mel * WINDOW_FRAMES + frame] - feature));
      }
   }
   CHECK(near_to((largest + 4.0) / 4.0, 1.09, 0.005) && worst < 1e-5, "a 1 kHz tone's features, by hand");

   // the audio's end: the window is padded with zeros
   std::vector<float> padded(signal.begin() + 470000, signal.end());
   padded.resize(WINDOW_SAMPLES, 0.0f);
   CHECK(log_mel_window(signal.data(), signal.size(), 470000, filters, features, error) &&
         log_mel_window(padded.data(), padded.size(), 0, filters, padded_features, error) && features == padded_features,
         "a window past the audio's end is the audio padded with zeros");
   // and a window reads its own 30 seconds only
   std::vector<float> longer = signal;
   for(size_t i = WINDOW_SAMPLES; i < longer.size(); ++i) {
      longer[i] = 0.9f;
   }
   CHECK(log_mel_window(signal.data(), signal.size(), 0, filters, features, error) &&
         log_mel_window(longer.data(), longer.size(), 0, filters, padded_features, error) && features == padded_features,
         "what follows the window does not change it");
   const float single = 0.5f;
   CHECK(log_mel_window(&single, 1, 0, filters, features, error) && features.size() == 80 * WINDOW_FRAMES, "one sample is a window");

   // refusals
   CHECK(!log_mel_window(signal.data(), signal.size(), signal.size(), filters, features, error) && features.empty() &&
         error.find("starts at sample") != std::string::npos, "a window that starts at the end");
   CHECK(!log_mel_window(signal.data(), signal.size(), std::numeric_limits<uint64_t>::max(), filters, features, error),
         "or far past it");
   CHECK(!log_mel_window(nullptr, 100, 0, filters, features, error) && !log_mel_window(signal.data(), 0, 0, filters, features, error),
         "no audio");
   CHECK(!log_mel_window(signal.data(), signal.size(), 0, MelFilters(), features, error), "filters that were not made");
   // filters put together by hand, each naming something it does not hold
   const auto refused = [&](MelFilters made) {
      return !log_mel_window(signal.data(), signal.size(), 0, made, features, error) && features.empty() &&
             error.find("mel filters") != std::string::npos;
   };
   MelFilters made = filters;
   made.count.clear();
   CHECK(refused(made), "no counts");
   made = filters;
   made.offset.clear();
   CHECK(refused(made), "no offsets");
   made = filters;
   made.first[79] = FREQUENCY_BINS;
   CHECK(refused(made), "bins past the spectrum");
   made = filters;
   made.count[0] = std::numeric_limits<size_t>::max();
   CHECK(refused(made), "a count that wraps");
   made = filters;
   made.offset[79] = made.weights.size();
   CHECK(refused(made), "weights past the table");
   made = filters;
   made.weights.pop_back();
   CHECK(refused(made), "a table a weight short");
   std::vector<float> broken(signal.begin(), signal.begin() + 2000);
   broken[1234] = std::numeric_limits<float>::quiet_NaN();
   CHECK(!log_mel_window(broken.data(), broken.size(), 0, filters, features, error) && error.find("sample 1234") != std::string::npos,
         "a sample that is not a number");
   broken[1234] = std::numeric_limits<float>::infinity();
   CHECK(!log_mel_window(broken.data(), broken.size(), 0, filters, features, error), "or is infinite");
   // the largest floats there are: the features are still numbers
   const std::vector<float> huge(3000, std::numeric_limits<float>::max());
   CHECK(log_mel_window(huge.data(), huge.size(), 0, filters, features, error), "the largest samples have features");
   bool finite = true;
   for(const float feature : features) {
      finite = finite && std::isfinite(feature);
   }
   CHECK(finite, "and each is a number");
}

int main() {
   test_fourier();
   test_mel_filters();
   test_formats();
   test_bad_input();
   test_changed_files();
   test_resample();
   test_features();

   if(failures == 0) {
      std::printf("OK: all audio input tests passed\n");
      return 0;
   }
   std::printf("%d test(s) FAILED\n", failures);
   return 1;
}
