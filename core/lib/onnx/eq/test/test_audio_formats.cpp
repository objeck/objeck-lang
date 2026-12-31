/***************************************************************************
 * Unit tests for audio_formats.h: FLAC through dr_flac, MP3 through dr_mp3,
 * and telling the kinds of file apart. No ONNX Runtime or model needed; LAME
 * is linked here only to make the MP3 files.
 * Build+run (POSIX):
 *   c++ -std=c++23 -Wall -Wextra test_audio_formats.cpp -o t -lmp3lame && ./t
 * and, to have the reads checked:
 *   c++ -std=c++23 -g -fsanitize=address,undefined test_audio_formats.cpp -o t -lmp3lame && ./t
 *
 * The FLAC files are written here, bit by bit, from the same whole numbers as
 * a WAV file, so both must give the same samples, to the last bit. The MP3
 * files hold a tone, whose samples at 16 kHz are known by hand.
 *
 * Copyright (c) 2026, Randy Hollines
 ***************************************************************************/

#define DR_FLAC_IMPLEMENTATION
#define DR_MP3_IMPLEMENTATION
#include "../audio_formats.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace audio_input;

static int failures = 0;
#define CHECK(cond, msg) do { if(!(cond)) { std::printf("FAIL: %s (line %d)\n", std::string(msg).c_str(), __LINE__); ++failures; } } while(0)

typedef std::vector<uint8_t> Bytes;

//
// FLAC writing: STREAMINFO, then frames of verbatim or constant subframes
//
struct Bits {
   Bytes bytes;
   int free = 0;
   void put(uint64_t value, int count) {
      for(int i = count - 1; i >= 0; --i) {
         if(!free) {
            bytes.push_back(0);
            free = 8;
         }
         --free;
         bytes.back() = (uint8_t)(bytes.back() | (((value >> i) & 1) << free));
      }
   }
};

static uint8_t crc8(const Bytes& bytes) {
   uint32_t crc = 0;
   for(const uint8_t byte : bytes) {
      crc ^= byte;
      for(int i = 0; i < 8; ++i) {
         crc = (crc & 0x80) ? ((crc << 1) ^ 0x07) & 0xff : (crc << 1) & 0xff;
      }
   }
   return (uint8_t)crc;
}

static uint16_t crc16(const Bytes& bytes) {
   uint32_t crc = 0;
   for(const uint8_t byte : bytes) {
      crc ^= (uint32_t)byte << 8;
      for(int i = 0; i < 8; ++i) {
         crc = (crc & 0x8000) ? ((crc << 1) ^ 0x8005) & 0xffff : (crc << 1) & 0xffff;
      }
   }
   return (uint16_t)crc;
}

static void put_frame_number(Bytes& bytes, uint32_t number) {
   if(number < 0x80) {
      bytes.push_back((uint8_t)number);
   }
   else if(number < 0x800) {
      bytes.push_back((uint8_t)(0xc0 | (number >> 6)));
      bytes.push_back((uint8_t)(0x80 | (number & 0x3f)));
   }
   else {
      bytes.push_back((uint8_t)(0xe0 | (number >> 12)));
      bytes.push_back((uint8_t)(0x80 | ((number >> 6) & 0x3f)));
      bytes.push_back((uint8_t)(0x80 | (number & 0x3f)));
   }
}

// interleaved samples of `channels`; constant: each subframe holds the block's first sample only
static Bytes make_flac(const std::vector<int32_t>& samples, uint32_t channels, uint32_t bits, uint32_t rate,
                       size_t block = 1152, bool constant = false, int64_t stated = -1) {
   const size_t frames = samples.size() / channels;
   Bytes file = { 'f', 'L', 'a', 'C', 0x80, 0, 0, 34 };
   Bits info;
   info.put(block, 16);
   info.put(block, 16);
   info.put(0, 24);
   info.put(0, 24);
   info.put(rate, 20);
   info.put(channels - 1, 3);
   info.put(bits - 1, 5);
   info.put(stated < 0 ? frames : (uint64_t)stated, 36);
   info.bytes.resize(34, 0);   // no MD5
   file.insert(file.end(), info.bytes.begin(), info.bytes.end());

   uint32_t number = 0;
   for(size_t at = 0; at < frames; at += block, ++number) {
      const size_t count = std::min(block, frames - at);
      Bytes frame = { 0xff, 0xf8, 0x70, (uint8_t)((channels - 1) << 4) };
      put_frame_number(frame, number);
      frame.push_back((uint8_t)((count - 1) >> 8));
      frame.push_back((uint8_t)(count - 1));
      frame.push_back(crc8(frame));
      Bits body;
      for(uint32_t channel = 0; channel < channels; ++channel) {
         body.put(constant ? 0x00 : 0x02, 8);   // SUBFRAME_CONSTANT or SUBFRAME_VERBATIM
         const size_t held = constant ? 1 : count;
         for(size_t i = 0; i < held; ++i) {
            body.put((uint32_t)samples[(at + i) * channels + channel] & ((uint64_t(1) << bits) - 1), (int)bits);
         }
      }
      frame.insert(frame.end(), body.bytes.begin(), body.bytes.end());
      const uint16_t check = crc16(frame);
      frame.push_back((uint8_t)(check >> 8));
      frame.push_back((uint8_t)check);
      file.insert(file.end(), frame.begin(), frame.end());
   }
   return file;
}

static void put(Bytes& bytes, uint32_t value, int size) {
   for(int i = 0; i < size; ++i) {
      bytes.push_back((uint8_t)(value >> (8 * i)));
   }
}

static Bytes make_wav(const std::vector<int32_t>& samples, uint32_t channels, uint32_t bits, uint32_t rate) {
   const uint32_t width = bits / 8;
   const uint32_t data = (uint32_t)(samples.size() * width);
   Bytes file = { 'R', 'I', 'F', 'F' };
   put(file, 36 + data, 4);
   const char* const head = "WAVEfmt ";
   file.insert(file.end(), head, head + 8);
   put(file, 16, 4);
   put(file, 1, 2);
   put(file, channels, 2);
   put(file, rate, 4);
   put(file, rate * channels * width, 4);
   put(file, channels * width, 2);
   put(file, bits, 2);
   const char* const name = "data";
   file.insert(file.end(), name, name + 4);
   put(file, data, 4);
   for(const int32_t sample : samples) {
      put(file, bits == 8 ? (uint32_t)(sample + 128) : (uint32_t)sample, (int)width);
   }
   return file;
}

static std::vector<int32_t> noise(size_t count, uint32_t bits, uint32_t seed) {
   std::vector<int32_t> values(count);
   uint32_t state = seed;
   for(size_t i = 0; i < count; ++i) {
      state = state * 1103515245u + 12345u;
      values[i] = (int32_t)(state >> (32 - bits)) - (int32_t)(1u << (bits - 1));
   }
   return values;
}

// a buffer of exactly the file's size, so that a read past it is seen
static bool decode(const Bytes& file, Audio& audio, std::string& error) {
   uint8_t* exact = new uint8_t[file.size() ? file.size() : 1];
   if(!file.empty()) {
      std::memcpy(exact, file.data(), file.size());
   }
   const bool ok = decode_file(exact, file.size(), audio, error);
   delete[] exact;
   return ok;
}

static std::string refusal(const Bytes& file) {
   Audio audio;
   std::string error;
   if(decode(file, audio, error)) {
      return "(decoded " + std::to_string(audio.samples.size()) + " samples)";
   }
   CHECK(audio.samples.empty(), "a refused file leaves no samples");
   return error;
}

static bool says(const std::string& error, const char* part) {
   if(error.find(part) != std::string::npos) {
      return true;
   }
   std::printf("  got: %s\n", error.c_str());
   return false;
}

static void test_flac_matches_wav() {
   const uint32_t rates[] = { 16000, 44100, 8000, 48000 };
   const uint32_t widths[] = { 8, 16, 24 };
   for(const uint32_t rate : rates) {
      for(const uint32_t bits : widths) {
         for(uint32_t channels = 1; channels <= 3; ++channels) {
            // long enough that what is behind the resampler is dropped several times
            const size_t frames = (rate == 44100 && bits == 16) ? 300007 : 5003;
            const std::vector<int32_t> samples = noise(frames * channels, bits, bits * 7 + channels);
            const std::string name = std::to_string(rate) + " Hz, " + std::to_string(bits) + " bits, " +
                                     std::to_string(channels) + " channels";
            Audio flac, wav;
            std::string error;
            CHECK(decode(make_flac(samples, channels, bits, rate), flac, error), name + ": " + error);
            CHECK(decode(make_wav(samples, channels, bits, rate), wav, error), name + ": " + error);
            CHECK(flac.samples == wav.samples, name + ": the FLAC file's samples are the WAV file's");
            CHECK(flac.source_rate == rate && flac.source_channels == channels && flac.source_bits == bits &&
                  flac.source_frames == frames && !flac.source_is_float, name + ": what is said of the source");
         }
      }
   }

   // tags in front, and a file that does not state its length
   const std::vector<int32_t> samples = noise(4000, 16, 3);
   Audio plain, tagged, unstated;
   std::string error;
   CHECK(decode(make_flac(samples, 1, 16, 16000), plain, error), error);
   Bytes with_tag = { 'I', 'D', '3', 4, 0, 0, 0, 0, 0, 20 };
   with_tag.resize(30, 'x');
   const Bytes flac = make_flac(samples, 1, 16, 16000);
   with_tag.insert(with_tag.end(), flac.begin(), flac.end());
   CHECK(decode(with_tag, tagged, error) && tagged.samples == plain.samples, "a FLAC file behind an ID3 tag: " + error);
   CHECK(decode(make_flac(samples, 1, 16, 16000, 1152, false, 0), unstated, error) && unstated.samples == plain.samples,
         "a FLAC file that does not state its length: " + error);
}

static void test_bad_flac() {
   const std::vector<int32_t> samples = noise(10000, 16, 11);
   const Bytes good = make_flac(samples, 1, 16, 16000);

   CHECK(says(refusal(Bytes(good.begin(), good.end() - 700)), "cut short or damaged"), "a FLAC file cut short");
   Bytes damaged = good;
   damaged[good.size() / 2] ^= 0x10;
   CHECK(says(refusal(damaged), "cut short or damaged"), "a FLAC file with a changed byte in a frame");
   CHECK(says(refusal(make_flac(samples, 1, 16, 16000, 1152, false, 20000)), "cut short or damaged"),
         "a FLAC file that says it holds more than it does");
   CHECK(says(refusal(Bytes{ 'f', 'L', 'a', 'C' }), "not a FLAC file"), "the marker alone");
   CHECK(says(refusal(Bytes(good.begin(), good.begin() + 20)), "not a FLAC file"), "STREAMINFO cut short");
   CHECK(says(refusal(Bytes(good.begin(), good.begin() + 42)), "cut short or damaged"), "no frames at all");
   CHECK(says(refusal(make_flac({}, 1, 16, 16000, 1152, false, 0)), "no samples"), "no frames and none stated");
   CHECK(says(refusal(make_flac(samples, 1, 16, 500)), "sample rate is 500"), "a rate too low");
   CHECK(says(refusal(make_flac(samples, 1, 16, 1000000)), "sample rate is 1000000"), "a rate too high");

   // a few kilobytes that stand for more than four hours: counted, never allocated
   const std::vector<int32_t> hours(14400001, 0);
   const Bytes tiny = make_flac(hours, 1, 8, 1000, 65535, true);
   CHECK(tiny.size() < 4000, "the long file is small");
   CHECK(says(refusal(tiny), "far more than such a file can"), "hours in a few kilobytes");
   // the same length in enough bytes to be believed is still past the limit
   const Bytes long_one = make_flac(hours, 1, 8, 1000, 256, true);
   CHECK(long_one.size() * MAX_SAMPLES_PER_BYTE > MAX_SECONDS * TARGET_RATE, "the long file is large enough");
   CHECK(says(refusal(long_one), "longer than 4 hours"), "more than four hours");

   // eleven minutes of digital silence as an encoder of 4096 sample blocks writes it is read;
   // the same in a few hundred bytes is not, and ten minutes in them are
   const std::vector<int32_t> eleven(11 * 60 * 1000, 0);
   Audio audio;
   std::string error;
   CHECK(decode(make_flac(eleven, 1, 16, 1000, 512, true), audio, error) && audio.source_frames == eleven.size(),
         "eleven minutes of silence: " + error);
   CHECK(says(refusal(make_flac(eleven, 1, 16, 1000, 65535, true)), "far more than such a file can"),
         "eleven minutes of silence in a few hundred bytes");
   const std::vector<int32_t> ten(10 * 60 * 1000, 0);
   CHECK(decode(make_flac(ten, 1, 16, 1000, 65535, true), audio, error), "ten minutes in a few hundred bytes: " + error);
}

#include <lame/lame.h>

// the header of an ID3v2.3 tag whose body is `size` bytes
static Bytes id3v2(uint32_t size) {
   return { 'I', 'D', '3', 3, 0, 0, (uint8_t)((size >> 21) & 0x7f), (uint8_t)((size >> 14) & 0x7f),
            (uint8_t)((size >> 7) & 0x7f), (uint8_t)(size & 0x7f) };
}

// a tone, encoded as LAME writes a file: its Info frame filled in at the start
static Bytes make_mp3(double hz, int rate, int channels, size_t frames, bool info_tag, double level = 12000.0) {
   lame_t lame = lame_init();
   lame_set_in_samplerate(lame, rate);
   lame_set_out_samplerate(lame, rate);
   lame_set_num_channels(lame, channels);
   lame_set_mode(lame, channels == 1 ? MONO : STEREO);
   lame_set_brate(lame, rate >= 32000 ? 128 : 64);
   lame_set_bWriteVbrTag(lame, info_tag ? 1 : 0);
   lame_init_params(lame);

   std::vector<short> left(frames), right(frames);
   for(size_t i = 0; i < frames; ++i) {
      left[i] = (short)std::lround(level * std::sin(2 * PI * hz * (double)i / rate));
      right[i] = channels == 2 ? left[i] : 0;
   }
   Bytes out(frames * 5 / 2 + 14400);
   int used = lame_encode_buffer(lame, left.data(), right.data(), (int)frames, out.data(), (int)out.size());
   used += lame_encode_flush(lame, out.data() + used, (int)out.size() - used);
   if(info_tag) {
      unsigned char tag[4096];
      const size_t size = lame_get_lametag_frame(lame, tag, sizeof(tag));
      if(size && size <= (size_t)used) {
         std::memcpy(out.data(), tag, size);
      }
   }
   lame_close(lame);
   out.resize((size_t)used);
   return out;
}

// the largest difference between the decoded samples and the tone, away from both ends, at the
// loudness that fits best: LAME's presets turn the input down a little before they encode it
static double tone_error(const std::vector<float>& samples, double hz) {
   const auto tone = [hz](size_t i) { return 12000.0 / 32768.0 * std::sin(2 * PI * hz * (double)i / TARGET_RATE); };
   double both = 0.0, square = 0.0;
   for(size_t i = 800; i + 800 < samples.size(); ++i) {
      both += samples[i] * tone(i);
      square += tone(i) * tone(i);
   }
   const double gain = square > 0 ? both / square : 0.0;
   if(gain < 0.9 || gain > 1.1) {
      return 1.0;
   }
   double largest = 0.0;
   for(size_t i = 800; i + 800 < samples.size(); ++i) {
      largest = std::max(largest, std::fabs(samples[i] - gain * tone(i)));
   }
   return largest;
}

static void test_mp3() {
   const int rates[] = { 44100, 48000, 32000, 22050, 16000, 24000, 11025, 8000 };
   for(const int rate : rates) {
      for(int channels = 1; channels <= 2; ++channels) {
         const size_t frames = (size_t)rate * 2 + 37;
         const std::string name = "MP3 at " + std::to_string(rate) + " Hz, " + std::to_string(channels) + " channels";
         Audio audio;
         std::string error;
         const Bytes file = make_mp3(440, rate, channels, frames, true);
         CHECK(decode(file, audio, error), name + ": " + error);
         // the encoder's delay and padding are taken off: the length is the input's
         CHECK(audio.source_frames == frames, name + ": " + std::to_string(audio.source_frames) + " frames of " +
               std::to_string(frames));
         CHECK(audio.source_rate == (uint32_t)rate && audio.source_channels == (uint32_t)channels &&
               audio.source_bits == 16, name + ": what is said of the source");
         const double off = tone_error(audio.samples, 440);
         CHECK(off < 0.01, name + ": the tone is where it was, off by " + std::to_string(off));
      }
   }

   // without the Info frame nothing says what to take off; the sound is all there
   Audio bare;
   std::string error;
   CHECK(decode(make_mp3(440, 16000, 1, 32000, false), bare, error), error);
   CHECK(bare.source_frames >= 32000 + 529 && bare.source_frames < 32000 + 4000, "without the Info frame: " +
         std::to_string(bare.source_frames));

   // tags around the frames; the one in front holds bytes that look like frames of another rate
   const Bytes file = make_mp3(440, 16000, 1, 16000, true);
   const Bytes other = make_mp3(440, 44100, 2, 8000, false);
   Audio with_tags, without;
   CHECK(decode(file, without, error), error);
   Bytes tagged = id3v2((uint32_t)other.size());
   tagged.insert(tagged.end(), other.begin(), other.end());
   const Bytes second = id3v2(20);
   tagged.insert(tagged.end(), second.begin(), second.end());
   tagged.resize(tagged.size() + 20, 0xff);
   tagged.insert(tagged.end(), file.begin(), file.end());
   Bytes id3v1 = { 'T', 'A', 'G' };
   id3v1.resize(128, 0xff);
   tagged.insert(tagged.end(), id3v1.begin(), id3v1.end());
   CHECK(decode(tagged, with_tags, error), "with ID3 tags: " + error);
   CHECK(with_tags.samples == without.samples, "the tags change nothing");

   // tags and nothing else, and a tag that states more than there is
   CHECK(says(refusal(id3v2(0)), "not an MP3 file"), "a tag and nothing else");
   Bytes only = id3v2(300);
   only.resize(310, 'x');
   CHECK(says(refusal(only), "not an MP3 file"), "a tag with its body and nothing else");
   only.insert(only.end(), id3v1.begin(), id3v1.end());
   CHECK(says(refusal(only), "not an MP3 file"), "both tags and nothing else");
   Bytes huge = id3v2(0x0fffffff);
   huge.insert(huge.end(), file.begin(), file.end());
   CHECK(says(refusal(huge), "not an MP3 file"), "a tag that states 256 MB");
   CHECK(says(refusal(Bytes{ 'I', 'D', '3', 3, 0, 0, 0, 0, 0, 3, 'a', 'b', 'c', 'd', 'e', 'f', 'g' }), "not an MP3 file"),
         "a tag followed by other bytes");
   CHECK(says(refusal(Bytes(file.begin() + 1, file.end())), "not a WAV file"), "the first byte missing");

   // no frames that hold sound
   CHECK(says(refusal(Bytes{ 0xff, 0xfb, 0x90, 0x00 }), "no audio"), "a frame header alone");
   Bytes header_only = { 0xff, 0xfb, 0x90, 0x00 };
   header_only.resize(100, 0);
   CHECK(says(refusal(header_only), "no audio"), "a header and too few bytes");
   // the Info frame alone: 16000 Hz at 64 kbit/s makes it 288 bytes
   const Bytes info(file.begin(), file.begin() + 288);
   CHECK(info[288 - 1] == file[288 - 1] && file[288] == 0xff, "the Info frame ends where the next starts");
   CHECK(says(refusal(info), "no audio"), "the Info frame and no sound");
   // Layer II, which is not read
   Bytes layer2 = { 0xff, 0xfd, 0x90, 0x00 };
   layer2.resize(4180, 0);
   CHECK(says(refusal(layer2), "not a WAV file") || says(refusal(layer2), "not an MP3 file"), "Layer II");

   // truncated: what is there is read, and no more than was there
   for(const size_t kept : { file.size() / 2, file.size() - 1, file.size() - 100, (size_t)600 }) {
      Audio cut;
      std::string reason;
      const bool read = decode(Bytes(file.begin(), file.begin() + kept), cut, reason);
      CHECK(read ? cut.samples.size() < without.samples.size() : !reason.empty(),
            "cut to " + std::to_string(kept) + " bytes: " + std::to_string(cut.samples.size()) + " " + reason);
      CHECK(kept < file.size() / 2 || read, "half a file or more is read: " + reason);
   }
   CHECK(says(refusal(Bytes(file.begin(), file.begin() + 90)), "no audio"), "a file cut inside its first frame");

   // a file cut short keeps every sample that was sound: the encoder's padding is at the end of the
   // whole stream, so what was cut away is taken off the padding first. 16000 Hz at 64 kbit/s makes
   // each frame 288 bytes and 576 samples, the Info frame first
   size_t lame_at = 4;
   while(lame_at + 24 < 288 && std::memcmp(&file[lame_at], "LAME", 4) != 0) {
      ++lame_at;
   }
   const size_t delay = (((size_t)file[lame_at + 21] << 4) | (file[lame_at + 22] >> 4)) + 529;
   const size_t whole = file.size() / 288 - 1;   // frames of sound
   const size_t stop = delay + 16000;            // where the padding starts
   CHECK(file.size() % 288 == 0 && stop <= whole * 576 && without.source_frames == 16000, "the tagged file's layout");
   for(const size_t frames : { whole, whole - 1, whole - 2, whole - 5, whole / 2 }) {
      Audio cut;
      std::string reason;
      const bool read = decode(Bytes(file.begin(), file.begin() + 288 * (1 + frames)), cut, reason);
      const size_t expected = std::min(frames * 576, stop) - delay;
      CHECK(read && cut.source_frames == expected, "cut to " + std::to_string(frames) + " of " + std::to_string(whole) +
            " frames: " + std::to_string(cut.source_frames) + " frames of " + std::to_string(expected) + " " + reason);
   }

   // however quiet the sound at the cut is: the tone here is under -60 dB of full scale
   const Bytes faint = make_mp3(440, 16000, 1, 16000, true, 20.0);
   CHECK(faint.size() == file.size(), "the quiet file's layout");
   for(const size_t frames : { whole - 1, whole - 2, whole / 2 }) {
      Audio cut;
      std::string reason;
      const bool read = decode(Bytes(faint.begin(), faint.begin() + 288 * (1 + frames)), cut, reason);
      const size_t expected = std::min(frames * 576, stop) - delay;
      CHECK(read && cut.source_frames == expected, "quiet, cut to " + std::to_string(frames) + " of " + std::to_string(whole) +
            " frames: " + std::to_string(cut.source_frames) + " frames of " + std::to_string(expected) + " " + reason);
   }

   // a frame lost from the middle cannot be told from one cut off the end: the decoder finds the next
   // header where it looks for it. It is taken for a cut, so the padding of such a file is left in,
   // and nothing but the lost frame is missing
   for(const size_t lost : { (size_t)3, whole / 2, whole - 4 }) {
      Bytes gap(file.begin(), file.begin() + 288 * (1 + lost));
      gap.insert(gap.end(), file.begin() + 288 * (2 + lost), file.end());
      Audio holed;
      std::string reason;
      const bool read = decode(gap, holed, reason);
      const size_t expected = std::min((whole - 1) * 576, stop) - delay;
      CHECK(read && holed.source_frames == expected, "frame " + std::to_string(lost) + " of " + std::to_string(whole) +
            " lost: " + std::to_string(holed.source_frames) + " frames of " + std::to_string(expected) + " " + reason);
   }

   // garbage after the frames is passed over; it can cost the last frame, 576 samples here
   Bytes garbled = file;
   garbled.insert(garbled.end(), 200000, 0x55);
   Audio audio;
   CHECK(decode(garbled, audio, error) && audio.samples.size() + 576 >= without.samples.size() &&
         audio.samples.size() <= without.samples.size() + 2 * 576,
         "garbage after: " + std::to_string(audio.samples.size()) + " of " + std::to_string(without.samples.size()) +
         " " + error);

   // a change of sample rate is refused, between rates and between MPEG versions
   const int changes[][2] = { { 44100, 16000 }, { 44100, 48000 }, { 44100, 22050 }, { 16000, 8000 }, { 32000, 44100 } };
   for(const auto& change : changes) {
      Bytes changing = make_mp3(440, change[0], 1, change[0], false);
      const Bytes after = make_mp3(440, change[1], 1, change[1], false);
      changing.insert(changing.end(), after.begin(), after.end());
      const std::string said = "sample rate changes from " + std::to_string(change[0]) + " to " + std::to_string(change[1]);
      CHECK(says(refusal(changing), said.c_str()), said);
      // with garbage between the two
      Bytes apart = make_mp3(440, change[0], 1, change[0], false);
      apart.insert(apart.end(), 70000, 0);
      apart.insert(apart.end(), after.begin(), after.end());
      CHECK(says(refusal(apart), said.c_str()), said + ", with garbage between");
   }

   // one channel, then two, then one: every frame's channels are averaged
   for(const bool mono_first : { true, false }) {
      Bytes joined = make_mp3(440, 16000, mono_first ? 1 : 2, 16000, false);
      for(const int channels : { mono_first ? 2 : 1, mono_first ? 1 : 2 }) {
         const Bytes part = make_mp3(440, 16000, channels, 16000, false);
         joined.insert(joined.end(), part.begin(), part.end());
      }
      Audio both;
      CHECK(decode(joined, both, error), "a channel count that changes: " + error);
      CHECK(both.source_channels == (mono_first ? 1u : 2u) && both.source_frames > 48000 && both.source_frames < 56000,
            "a channel count that changes: " + std::to_string(both.source_frames) + " frames");
      // no part is read as the other's layout, which would double or halve its length and pitch:
      // three seconds of 440 Hz cross zero 2640 times (the silence between does not count)
      double loudest = 0.0;
      size_t crossings = 0;
      int side = 0;
      for(const float sample : both.samples) {
         loudest = std::max(loudest, (double)std::fabs(sample));
         const int now = sample > 0.1f ? 1 : sample < -0.1f ? -1 : side;
         crossings += side != 0 && now != side;
         side = now;
      }
      CHECK(loudest > 0.3 && loudest < 0.5, "the tone's loudness is kept: " + std::to_string(loudest));
      CHECK(crossings > 2580 && crossings < 2700, "the tone's pitch is kept: " + std::to_string(crossings));
   }

   // gapless numbers larger than the sound, in a short file
   Bytes padded = make_mp3(440, 16000, 1, 600, true);
   for(size_t i = 4; i + 40 < 288; ++i) {
      if(std::memcmp(&padded[i], "LAME", 4) == 0) {
         padded[i + 21] = padded[i + 22] = padded[i + 23] = 0xff;
         break;
      }
   }
   const std::string short_one = refusal(padded);
   CHECK(!short_one.empty(), "gapless numbers past the sound");

   // a megabyte of headers that lead nowhere, free format among them, ends
   for(const uint8_t third : { (uint8_t)0x90, (uint8_t)0x00 }) {
      Bytes many;
      while(many.size() < (1u << 20)) {
         const uint8_t frame[] = { 0xff, 0xfb, third, 0xc4, 0x00, 0x7f, 0xff };
         many.insert(many.end(), frame, frame + sizeof(frame));
      }
      Audio nothing;
      std::string reason;
      if(!decode(many, nothing, reason)) {
         CHECK(!reason.empty(), "headers that lead nowhere");
      }
   }

   // random damage, random bytes and random splices: refused or decoded, and no read outside
   uint32_t state = 7;
   const auto draw = [&state](size_t below) {
      state = state * 1103515245u + 12345u;
      return (size_t)((state >> 7) % below);
   };
   const Bytes stereo = make_mp3(1000, 44100, 2, 12000, true);
   const Bytes low = make_mp3(300, 8000, 1, 4000, false);
   const Bytes* sources[] = { &file, &stereo, &low };
   for(int round = 0; round < 3000; ++round) {
      const Bytes& source = *sources[round % 3];
      Bytes damaged = make_flac(noise(3000, 16, (uint32_t)round), 1 + round % 2, 16, 16000);
      Bytes sound = source;
      if(round % 7 == 1) {
         // a header that passes, then anything
         sound.assign(source.begin(), source.begin() + 4);
         for(size_t i = draw(3000); i > 0; --i) {
            sound.push_back((uint8_t)draw(256));
         }
      }
      else if(round % 7 == 2) {
         // pieces of the three, joined
         for(int piece = 0; piece < 4; ++piece) {
            const Bytes& from = *sources[draw(3)];
            const size_t at = draw(from.size());
            sound.insert(sound.begin() + draw(sound.size()), from.begin() + at, from.begin() + at + draw(from.size() - at));
         }
      }
      for(Bytes* bytes : { &damaged, &sound }) {
         for(size_t change = 0; change < 1 + draw(12); ++change) {
            (*bytes)[draw(bytes->size())] ^= (uint8_t)(1u << draw(8));
         }
         if(round % 5 == 0) {
            bytes->resize(1 + draw(bytes->size()));
         }
         Audio read;
         std::string reason;
         if(!decode(*bytes, read, reason)) {
            CHECK(!reason.empty(), "a refusal says why");
         }
      }
   }
}

static void test_kinds() {
   CHECK(says(refusal(Bytes{ 'O', 'g', 'g', 'S', 0, 2, 0, 0 }), "Ogg audio"), "Ogg");
   CHECK(says(refusal(Bytes{ 0, 0, 0, 32, 'f', 't', 'y', 'p', 'M', '4', 'A', ' ' }), "M4A"), "MP4");
   const Bytes text = { 'n', 'o', 't', ' ', 'a', 'u', 'd', 'i', 'o', ' ', 'a', 't', ' ', 'a', 'l', 'l' };
   CHECK(says(refusal(text), "not a WAV file"), "text");
   CHECK(says(refusal(Bytes{ 1, 2 }), "too short"), "two bytes");
   CHECK(says(refusal(Bytes()), "too short") || says(refusal(Bytes()), "no audio"), "nothing");
   Audio audio;
   std::string error;
   CHECK(!decode_file(nullptr, 10, audio, error) && !error.empty(), "no buffer");
}

int main() {
   test_flac_matches_wav();
   test_bad_flac();
   test_mp3();
   test_kinds();

   if(failures == 0) {
      std::printf("OK: all audio format tests passed\n");
      return 0;
   }
   std::printf("%d test(s) FAILED\n", failures);
   return 1;
}
