/***************************************************************************
 * Audio input for speech recognition: WAV and raw PCM to the log-mel
 * features a Whisper encoder reads.
 *
 * Deliberately free of any VM, ONNX Runtime or OpenCV dependency so it can
 * be unit tested in isolation (see test/test_audio_input.cpp), as
 * phi3_sampling.h and scrfd_decode.h are. The bytes come from a file the
 * program was handed, so every size, count and rate in them is checked
 * before it is used: nothing here reads outside the buffer it was given, and
 * what it allocates is bounded by MAX_SECONDS of audio.
 *
 * The steps, each one restating a reference so that the numbers agree:
 *   WAV          RIFF/WAVE with integer PCM of 8, 16, 24 or 32 bits, IEEE
 *                float of 32 or 64 bits, plain or WAVE_FORMAT_EXTENSIBLE; the
 *                samples in a 'data' chunk, or in a LIST of type 'wavl' whose
 *                'data' chunks are sound and whose 'slnt' chunks are silence
 *   downmix      the mean of the channels
 *   resampling   torchaudio.functional.resample: a Hann-windowed sinc with
 *                lowpass_filter_width 6 and rolloff 0.99
 *   features     Hugging Face's WhisperFeatureExtractor: 30 seconds padded
 *                with zeros, a 400 point periodic Hann window every 160
 *                samples on a reflect-padded signal, power, Slaney mel
 *                filters (80 or 128), log10 floored at 1e-10, floored again
 *                at 8 below the window's maximum, then (x + 4) / 4
 *
 * Every function returns false and sets `error` when it refuses an input.
 *
 * Copyright (c) 2026, Randy Hollines
 * All rights reserved.
 ***************************************************************************/

#ifndef __AUDIO_INPUT_H__
#define __AUDIO_INPUT_H__

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <numeric>
#include <stdexcept>
#include <string>
#include <vector>

namespace audio_input {

const uint32_t TARGET_RATE = 16000;        // what Whisper was trained on
const uint32_t MIN_RATE = 1000;            // below this it is not sound
const uint32_t MAX_RATE = 384000;          // the highest rate audio hardware uses
const uint32_t MAX_CHANNELS = 32;
const uint64_t MAX_SAMPLES = 4 * 60 * 60 * 16000ull;   // the most samples made: MAX_SECONDS at 16 kHz, which 32 bits count
const uint64_t MAX_SECONDS = 4 * 60 * 60;  // the longest recording accepted; 4 hours is about 920 MB decoded

// A compressed file can hold hours of digital silence in a few kilobytes, as a segmented WAV file
// can in a few bytes, and decoded audio is held in memory (4 bytes a sample at 16 kHz). Past
// FREE_SECONDS such a file may decode to no more than this many of those samples for each of its
// bytes. Speech is below 20 of them a byte and libFLAC's digital silence about 600.
const uint64_t FREE_SECONDS = 600;
const uint64_t MAX_SAMPLES_PER_BYTE = 1024;

const size_t FFT_SIZE = 400;               // 25 ms
const size_t HOP = 160;                    // 10 ms
const size_t FREQUENCY_BINS = FFT_SIZE / 2 + 1;
const size_t WINDOW_SECONDS = 30;
const size_t WINDOW_SAMPLES = WINDOW_SECONDS * TARGET_RATE;
const size_t WINDOW_FRAMES = WINDOW_SAMPLES / HOP;   // 3000
const int MAX_MELS = 256;

const double PI = 3.14159265358979323846264338327950288;

// one run of a segmented ('wavl') file's frames
struct PcmSegment {
   uint64_t first = 0;              // the frame of the whole it starts at
   uint64_t frames = 0;
   const uint8_t* data = nullptr;   // nullptr for silence
};

//
// Interleaved little-endian PCM inside a buffer someone else owns. A view is made only
// by check_pcm, parse_wav and raw_pcm, which have checked each field against the buffer.
//
struct PcmView {
   const uint8_t* data = nullptr;   // the first frame
   uint64_t frames = 0;             // one frame is one sample for each channel
   uint32_t rate = 0;
   uint32_t channels = 0;
   uint32_t bits = 0;               // the size a sample takes: 8, 16, 24, 32 or 64
   bool is_float = false;
   // for a segmented file: its runs in order, `data` then being only where the list of them is
   std::shared_ptr<const std::vector<PcmSegment>> segments;
};

inline uint32_t read_u16(const uint8_t* at) {
   return (uint32_t)at[0] | ((uint32_t)at[1] << 8);
}

inline uint32_t read_u32(const uint8_t* at) {
   return (uint32_t)at[0] | ((uint32_t)at[1] << 8) | ((uint32_t)at[2] << 16) | ((uint32_t)at[3] << 24);
}

inline uint64_t read_u64(const uint8_t* at) {
   return (uint64_t)read_u32(at) | ((uint64_t)read_u32(at + 4) << 32);
}

// a chunk name as it can be shown: what is not printable ASCII becomes '?'
inline std::string chunk_name(const uint8_t* at) {
   std::string name;
   for(int i = 0; i < 4; ++i) {
      name += (at[i] >= 0x20 && at[i] < 0x7f) ? (char)at[i] : '?';
   }
   return name;
}

// whether samples of this kind are read
inline bool check_format(uint32_t rate, uint32_t channels, uint32_t bits, bool is_float, std::string& error) {
   if(channels < 1 || channels > MAX_CHANNELS) {
      error = "The audio has " + std::to_string(channels) + " channels; 1 to " + std::to_string(MAX_CHANNELS) + " are read";
      return false;
   }
   if(rate < MIN_RATE || rate > MAX_RATE) {
      error = "The audio's sample rate is " + std::to_string(rate) + " Hz; " + std::to_string(MIN_RATE) + " to " +
              std::to_string(MAX_RATE) + " are read";
      return false;
   }
   if(is_float ? (bits != 32 && bits != 64) : (bits != 8 && bits != 16 && bits != 24 && bits != 32)) {
      error = std::string("The audio has ") + (is_float ? "floating point" : "integer") + " samples of " +
              std::to_string(bits) + " bits; " + (is_float ? "32 and 64" : "8, 16, 24 and 32") + " are read";
      return false;
   }
   return true;
}

//
// Checks a format against the bytes that are there, and fills the view. `size` is the
// number of bytes of sample data at `data`.
//
inline bool check_pcm(const uint8_t* data, uint64_t size, uint32_t rate, uint32_t channels, uint32_t bits,
                      bool is_float, PcmView& view, std::string& error) {
   view = PcmView();
   if(!check_format(rate, channels, bits, is_float, error)) {
      return false;
   }
   const uint64_t frame_size = (uint64_t)channels * (bits / 8);
   if(!data || size < frame_size) {
      error = "The audio holds no samples";
      return false;
   }
   if(size % frame_size != 0) {
      error = "The audio holds " + std::to_string(size) + " bytes of samples, which is not a whole number of " +
              std::to_string(frame_size) + " byte frames";
      return false;
   }
   const uint64_t frames = size / frame_size;
   if(frames > MAX_SECONDS * rate) {
      error = "The audio is longer than " + std::to_string(MAX_SECONDS / 3600) + " hours";
      return false;
   }

   view.data = data;
   view.frames = frames;
   view.rate = rate;
   view.channels = channels;
   view.bits = bits;
   view.is_float = is_float;
   return true;
}

// Raw PCM with the format the caller states.
inline bool raw_pcm(const uint8_t* bytes, size_t size, uint32_t rate, uint32_t channels, uint32_t bits,
                    bool is_float, PcmView& view, std::string& error) {
   return check_pcm(bytes, size, rate, channels, bits, is_float, view, error);
}

//
// The samples of a LIST chunk of type 'wavl': its 'data' chunks and, between them, 'slnt' chunks
// that each give a count of silent frames. `chunks` are the `length` bytes after the list's type.
// Silence is read as zero. It costs a file 12 bytes however long it is, so past FREE_SECONDS the
// whole is held to what a compressed file of `file_size` bytes may decode to.
//
inline bool parse_wavl(const uint8_t* chunks, size_t length, size_t file_size, uint32_t rate, uint32_t channels,
                       uint32_t bits, bool is_float, uint32_t block, PcmView& view, std::string& error) {
   view = PcmView();
   if(!check_format(rate, channels, bits, is_float, error)) {
      return false;
   }
   const uint64_t frame_size = (uint64_t)channels * (bits / 8);
   if((uint64_t)block != frame_size) {
      error = "The WAV file's frames are " + std::to_string(block) + " bytes, which is not " +
              std::to_string(channels) + " channels of " + std::to_string(bits) + " bits";
      return false;
   }

   std::shared_ptr<std::vector<PcmSegment>> segments = std::make_shared<std::vector<PcmSegment>>();
   uint64_t frames = 0;
   size_t at = 0;
   while(length - at >= 8) {
      const uint8_t* header = chunks + at;
      const uint64_t held = read_u32(header + 4);
      const size_t body = at + 8;
      if(held > length - body) {
         error = "The WAV file's '" + chunk_name(header) + "' chunk says it holds " + std::to_string(held) +
                 " bytes and " + std::to_string(length - body) + " are left in its 'wavl' list";
         return false;
      }

      PcmSegment segment;
      segment.first = frames;
      if(std::memcmp(header, "data", 4) == 0) {
         if(held % frame_size != 0) {
            error = "The audio holds " + std::to_string(held) + " bytes of samples, which is not a whole number of " +
                    std::to_string(frame_size) + " byte frames";
            return false;
         }
         segment.frames = held / frame_size;
         segment.data = chunks + body;
      }
      else if(std::memcmp(header, "slnt", 4) == 0) {
         if(held < 4) {
            error = "The WAV file's 'slnt' chunk holds " + std::to_string(held) + " bytes; it needs 4";
            return false;
         }
         segment.frames = read_u32(chunks + body);
      }

      if(segment.frames) {
         frames += segment.frames;
         if(frames > MAX_SECONDS * rate) {
            error = "The audio is longer than " + std::to_string(MAX_SECONDS / 3600) + " hours";
            return false;
         }
         segments->push_back(segment);
      }
      at = (size_t)std::min<uint64_t>((uint64_t)body + held + (held & 1), length);
   }
   if(at != length) {
      error = "The WAV file's 'wavl' list ends inside a chunk's header";
      return false;
   }
   if(!frames) {
      error = "The audio holds no samples";
      return false;
   }
   if(frames > FREE_SECONDS * rate && frames * TARGET_RATE / rate > MAX_SAMPLES_PER_BYTE * file_size) {
      error = "The file's " + std::to_string(file_size) + " bytes hold more than " + std::to_string(FREE_SECONDS / 60) +
              " minutes of audio and far more than such a file can";
      return false;
   }

   view.data = chunks;
   view.frames = frames;
   view.rate = rate;
   view.channels = channels;
   view.bits = bits;
   view.is_float = is_float;
   view.segments = segments;
   return true;
}

//
// Finds the samples of a RIFF/WAVE file. Every size the file states must be true: a chunk
// that says it is longer than the bytes left is refused, before the samples or after them,
// as a file cut short would be, and so is a file that ends inside a chunk's header. The
// one exception is a size that was never stated (below).
//
inline bool parse_wav(const uint8_t* bytes, size_t size, PcmView& view, std::string& error) {
   view = PcmView();
   if(!bytes || size < 12) {
      error = "The audio is too short to be a WAV file";
      return false;
   }
   if(std::memcmp(bytes, "RIFF", 4) != 0) {
      if(std::memcmp(bytes, "RF64", 4) == 0 || std::memcmp(bytes, "BW64", 4) == 0) {
         error = "RF64 WAV files are not read";
      }
      else if(std::memcmp(bytes, "RIFX", 4) == 0) {
         error = "Big-endian (RIFX) WAV files are not read";
      }
      else {
         error = "The audio is not a WAV file";
      }
      return false;
   }
   if(std::memcmp(bytes + 8, "WAVE", 4) != 0) {
      error = "The audio is a RIFF file, but not a WAV file";
      return false;
   }
   // A size of 0xFFFFFFFF was never filled in: a program that writes to a pipe cannot go back
   // to write it (ffmpeg leaves it so). Such a file, or its samples, runs to the last byte
   // there is. Any other size is the file's own word and must be true.
   const uint32_t unstated = 0xffffffffu;
   const uint64_t stated = read_u32(bytes + 4) == unstated ? (uint64_t)size : (uint64_t)read_u32(bytes + 4) + 8;
   if(stated > size) {
      error = "The WAV file says it holds " + std::to_string(stated) + " bytes and " + std::to_string(size) + " are there";
      return false;
   }
   if(stated < 12) {
      error = "The WAV file says it holds less than its own header";
      return false;
   }
   const size_t end = (size_t)stated;   // bytes past what the file states are not part of it

   bool has_format = false, has_samples = false, to_the_end = false;
   PcmView found;
   uint32_t tag = 0, channels = 0, rate = 0, block = 0, bits = 0;
   size_t at = 12;
   while(end - at >= 8) {
      const uint8_t* header = bytes + at;
      uint64_t length = read_u32(header + 4);
      const size_t body = at + 8;
      const bool samples = std::memcmp(header, "data", 4) == 0 && !has_samples;
      if(samples && length == unstated && has_format) {
         // to the end, less a frame that the end cut
         const uint64_t frame = (uint64_t)channels * (bits / 8);
         length = end - body;
         // Samples of odd length are followed by one zero byte of padding, which a size nobody
         // filled in does not leave out: 8-bit samples would read it as a full-scale click. So an
         // even rest of 8-bit samples that ends in a zero, one byte past whole frames without it
         // too, loses that byte. A real last sample of 0 there, the lowest an 8-bit one can be,
         // goes with it
         if(bits == 8 && frame && length && (length & 1) == 0 && bytes[end - 1] == 0 && (length - 1) % frame == 0) {
            length -= 1;
         }
         length -= frame ? length % frame : 0;
         to_the_end = true;
      }
      if(length > end - body) {
         error = "The WAV file's '" + chunk_name(header) + "' chunk says it holds " + std::to_string(length) +
                 " bytes and " + std::to_string(end - body) + " are left";
         return false;
      }

      if(std::memcmp(header, "fmt ", 4) == 0) {
         if(has_format) {
            error = "The WAV file has two 'fmt ' chunks";
            return false;
         }
         if(length < 16) {
            error = "The WAV file's 'fmt ' chunk holds " + std::to_string(length) + " bytes; it needs 16";
            return false;
         }
         const uint8_t* format = bytes + body;
         tag = read_u16(format);
         channels = read_u16(format + 2);
         rate = read_u32(format + 4);
         block = read_u16(format + 12);
         bits = read_u16(format + 14);
         if(tag == 0xfffe) {
            // WAVE_FORMAT_EXTENSIBLE: the real format is the first two bytes of a GUID whose
            // other fourteen are fixed
            static const uint8_t rest[14] = { 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 };
            if(length < 40 || read_u16(format + 16) < 22) {
               error = "The WAV file's extensible 'fmt ' chunk is too short";
               return false;
            }
            if(read_u16(format + 16) > length - 18) {
               error = "The WAV file's 'fmt ' chunk says its extension is " + std::to_string(read_u16(format + 16)) +
                       " bytes and " + std::to_string(length - 18) + " are there";
               return false;
            }
            if(std::memcmp(format + 26, rest, sizeof(rest)) != 0) {
               error = "The WAV file's extensible format is not PCM or floating point";
               return false;
            }
            const uint32_t valid = read_u16(format + 18);
            if(valid > bits) {
               error = "The WAV file says " + std::to_string(valid) + " bits are used of a " + std::to_string(bits) + " bit sample";
               return false;
            }
            tag = read_u16(format + 24);
         }
         if(tag != 1 && tag != 3) {
            const char* name = tag == 2 || tag == 0x11 ? "ADPCM" : tag == 6 ? "A-law" : tag == 7 ? "mu-law" :
                               tag == 0x55 ? "MP3" : tag == 0xfffe ? "nested extensible" : "compressed or unknown";
            error = std::string("The WAV file holds ") + name + " audio (format " + std::to_string(tag) +
                    "); PCM and floating point are read";
            return false;
         }
         has_format = true;
      }
      else if(samples) {
         if(!has_format) {
            error = "The WAV file has no 'fmt ' chunk before its samples";
            return false;
         }
         if(!check_pcm(bytes + body, length, rate, channels, bits, tag == 3, found, error)) {
            return false;
         }
         if((uint64_t)block != (uint64_t)channels * (bits / 8)) {
            error = "The WAV file's frames are " + std::to_string(block) + " bytes, which is not " +
                    std::to_string(channels) + " channels of " + std::to_string(bits) + " bits";
            return false;
         }
         // the chunks after the samples are walked too, so that their sizes are checked
         has_samples = true;
      }
      else if(std::memcmp(header, "LIST", 4) == 0 && length >= 4 && std::memcmp(bytes + body, "wavl", 4) == 0 &&
              !has_samples) {
         if(!has_format) {
            error = "The WAV file has no 'fmt ' chunk before its samples";
            return false;
         }
         if(!parse_wavl(bytes + body + 4, (size_t)length - 4, size, rate, channels, bits, tag == 3, block, found, error)) {
            return false;
         }
         has_samples = true;
      }

      if(to_the_end) {
         // samples of unstated length are the rest of the file: no chunk follows them, and
         // what is left of a frame that the end cut is not the header of one
         at = end;
         break;
      }
      // a chunk of odd length is followed by one byte of padding, which the last may lack
      at = (size_t)std::min<uint64_t>((uint64_t)body + length + (length & 1), end);
   }
   if(at != end) {
      error = "The WAV file ends inside a chunk's header: " + std::to_string(end - at) + " bytes are left, and a header is 8";
      return false;
   }

   if(has_samples) {
      view = found;
      return true;
   }
   error = has_format ? "The WAV file has no samples ('data' chunk)" : "The WAV file has no 'fmt ' chunk";
   return false;
}

//
// Reads `count` frames from `first` as one channel: each channel scaled to -1..1 as
// libsndfile and torchaudio scale it, then the mean. A floating point sample that is not
// a number is refused. The range must lie inside the view. `numbered` is what an error adds to
// a frame's number: where the view is a run inside a longer whole.
//
inline bool read_mono(const PcmView& view, uint64_t first, size_t count, double* to, std::string& error,
                      uint64_t numbered = 0) {
   if(first > view.frames || count > view.frames - first) {
      error = "Frames outside the audio were asked for";
      return false;
   }
   if(view.segments) {
      const std::vector<PcmSegment>& segments = *view.segments;
      // the run that holds `first`: the last that starts at or before it
      auto run = std::upper_bound(segments.begin(), segments.end(), first,
                                  [](uint64_t frame, const PcmSegment& segment) { return frame < segment.first; });
      if(run != segments.begin()) {
         --run;
      }
      for(size_t done = 0; done < count && run != segments.end(); ++run) {
         const uint64_t skip = first + done - run->first;
         const size_t part = (size_t)std::min<uint64_t>(count - done, run->frames - skip);
         if(run->data) {
            PcmView piece = view;
            piece.segments.reset();
            piece.data = run->data;
            piece.frames = run->frames;
            if(!read_mono(piece, skip, part, to + done, error, run->first)) {
               return false;
            }
         }
         else {
            std::fill_n(to + done, part, 0.0);
         }
         done += part;
      }
      return true;
   }
   const size_t sample_size = view.bits / 8;
   const uint8_t* at = view.data + first * view.channels * sample_size;
   const auto sample = [&view](const uint8_t* from) -> double {
      if(view.is_float) {
         if(view.bits == 32) {
            const uint32_t raw = read_u32(from);
            float single;
            std::memcpy(&single, &raw, sizeof(single));
            return single;
         }
         const uint64_t raw = read_u64(from);
         double value;
         std::memcpy(&value, &raw, sizeof(value));
         return value;
      }
      if(view.bits == 8) {
         return ((int)from[0] - 128) / 128.0;   // 8 bit PCM is unsigned
      }
      if(view.bits == 16) {
         return (int16_t)(uint16_t)read_u16(from) / 32768.0;
      }
      if(view.bits == 24) {
         const uint32_t raw = (uint32_t)from[0] | ((uint32_t)from[1] << 8) | ((uint32_t)from[2] << 16);
         return ((int32_t)(raw ^ 0x800000u) - 0x800000) / 8388608.0;
      }
      return (int32_t)read_u32(from) / 2147483648.0;
   };

   for(size_t i = 0; i < count; ++i, at += view.channels * sample_size) {
      double sum = 0.0;
      for(uint32_t channel = 0; channel < view.channels; ++channel) {
         const double value = sample(at + channel * sample_size);
         if(!std::isfinite(value)) {
            error = "The audio's sample " + std::to_string(numbered + first + i) + " is not a number";
            return false;
         }
         sum += value;
      }
      if(!std::isfinite(sum)) {
         // 64 bit samples so large that their sum is past what a double holds, though their
         // mean is not: each is divided before it is added
         sum = 0.0;
         for(uint32_t channel = 0; channel < view.channels; ++channel) {
            sum += sample(at + channel * sample_size) / view.channels;
         }
      }
      else {
         sum /= view.channels;
      }
      // No float holds more than the largest float, which is what such a sample becomes;
      // taken here, so that the resampler's sums of them stay numbers and keep their sign
      // (the largest doubles would sum to infinity, and infinities of both signs to no number).
      const double most = std::numeric_limits<float>::max();
      to[i] = std::max(-most, std::min(most, sum));
   }
   return true;
}

// a double as a float, the largest float where it does not fit
inline float to_float(double value) {
   const double most = std::numeric_limits<float>::max();
   return (float)std::max(-most, std::min(most, value));
}

// the number of samples resample_mono gives for `frames` at `rate`
inline uint64_t resampled_length(uint64_t frames, uint32_t rate, uint32_t to_rate = TARGET_RATE) {
   const uint64_t divisor = std::gcd(rate, to_rate);
   const uint64_t from = rate / divisor, to = to_rate / divisor;
   return (frames * to + from - 1) / from;   // torchaudio: ceil(new_freq * length / orig_freq)
}

//
// One channel at `to_rate`, by torchaudio's resample with its defaults (sinc_interp_hann,
// lowpass_filter_width 6, rolloff 0.99). With both rates divided by their greatest common
// divisor into `from` and `to`, output sample j is
//
//    sum over k of x[(j / to) * from - width + k] * kernel[j % to][k]
//    kernel[p][k] = scale * sinc(pi * t) * cos(pi * t / 12)^2,  t = (-p / to + (k - width) / from) * base
//    base = min(from, to) * 0.99,  width = ceil(6 * from / base),  scale = base / from
//
// with t clamped to -6..6 and x zero outside the signal. torchaudio builds every kernel
// `2 * width + from` long, nearly all of it the clamped zeros of the window; only the
// taps inside the window are kept here, so a row is about 2 * width long whatever the
// rates, and the table is never more than MAX_RATE-bounded: 16000 rows of 300.
//
// At equal rates the samples are passed through, as torchaudio does.
//
struct ResampleWork {
   uint64_t decoded = 0;       // source frames decoded, counting one again each time it is
   size_t largest_block = 0;   // the most source frames held at once
};

//
// The resampler over `frames` mono frames at `rate` that `read` gives:
// read(first, count, to, error) writes the frames [first, first + count), which lie inside the
// audio, or returns false with a reason. A block asks for frames at or after those the block
// before it asked for, less a few, so a decoder that only runs forward can serve it
// (audio_formats.h). `rate` and `frames` have been checked by the caller.
//
template <typename Reader>
inline bool resample_frames(uint32_t rate, uint64_t frames, Reader&& read, std::vector<float>& samples, std::string& error,
                            uint32_t to_rate = TARGET_RATE, ResampleWork* work = nullptr) {
   samples.clear();
   if(work) {
      *work = ResampleWork();
   }
   if(frames < 1 || rate < MIN_RATE || rate > MAX_RATE || to_rate < MIN_RATE || to_rate > MAX_RATE ||
      frames > MAX_SECONDS * rate) {
      error = "The audio was not checked before it was resampled";
      return false;
   }

   const size_t BLOCK = 4096;
   const uint64_t divisor = std::gcd(rate, to_rate);
   const uint64_t from = rate / divisor, to = to_rate / divisor;
   const uint64_t total = resampled_length(frames, rate, to_rate);
   if(total > MAX_SAMPLES) {
      // only at a rate above 16 kHz; checked before any size is cut to a size_t of 32 bits
      error = "The audio would be " + std::to_string(total) + " samples at " + std::to_string(to_rate) +
              " Hz, more than the " + std::to_string(MAX_SAMPLES) + " that are made";
      return false;
   }
   try {
      samples.resize((size_t)total);
      std::vector<double> input;

      if(from == to) {
         input.resize(BLOCK);
         for(uint64_t done = 0; done < total; done += BLOCK) {
            const size_t count = (size_t)std::min<uint64_t>(BLOCK, total - done);
            if(!read(done, count, input.data(), error)) {
               samples.clear();
               return false;
            }
            for(size_t i = 0; i < count; ++i) {
               samples[(size_t)done + i] = to_float(input[i]);
            }
         }
         return true;
      }

      const double base = (double)std::min(from, to) * 0.99;
      const int64_t width = (int64_t)std::ceil(6.0 * (double)from / base);
      const int64_t taps = 2 * width + (int64_t)from;
      const double scale = base / (double)from;
      const double reach = 6.0 * (double)from / base;   // the window's half width, in input samples

      // the kernels, each from its first tap inside the window
      const size_t rows = (size_t)std::min<uint64_t>(to, total);
      const size_t row_size = (size_t)(2.0 * reach) + 6;
      std::vector<double> kernel(rows * row_size, 0.0);
      std::vector<int64_t> row_first(rows), row_count(rows);
      for(size_t p = 0; p < rows; ++p) {
         const double centre = (double)width + (double)from * (double)p / (double)to;
         const int64_t low = std::max<int64_t>(0, (int64_t)std::floor(centre - reach) - 1);
         const int64_t high = std::min<int64_t>(taps - 1, (int64_t)std::ceil(centre + reach) + 1);
         row_first[p] = low;
         row_count[p] = std::min<int64_t>(high - low + 1, (int64_t)row_size);
         for(int64_t i = 0; i < row_count[p]; ++i) {
            double t = (-(double)p / (double)to + (double)(low + i - width) / (double)from) * base;
            t = std::max(-6.0, std::min(6.0, t));
            const double cosine = std::cos(t * PI / 6.0 / 2.0);
            t *= PI;
            kernel[p * row_size + (size_t)i] = (t == 0.0 ? 1.0 : std::sin(t) / t) * cosine * cosine * scale;
         }
      }

      // block by block, so that only the input a block needs is decoded
      for(uint64_t done = 0; done < total; done += BLOCK) {
         const size_t count = (size_t)std::min<uint64_t>(BLOCK, total - done);
         // What the block's kernels reach, and no more: a kernel is laid on a whole period of
         // `from` frames, most of which it does not touch. Input indices are offset by
         // `width`, so that they are never negative.
         uint64_t input_first = std::numeric_limits<uint64_t>::max(), input_end = 0;   // one past
         for(size_t i = 0; i < count; ++i) {
            const uint64_t j = done + i;
            const size_t p = (size_t)(j % to);
            const uint64_t reached = (j / to) * from + (uint64_t)row_first[p];
            input_first = std::min(input_first, reached);
            input_end = std::max(input_end, reached + (uint64_t)row_count[p]);
         }
         const size_t input_size = (size_t)(input_end - input_first);
         input.assign(input_size, 0.0);
         if(work) {
            work->largest_block = std::max(work->largest_block, input_size);
         }
         // offset index i holds x[i - width]: the real frames are width .. width + frames
         const uint64_t real_first = std::max<uint64_t>(input_first, (uint64_t)width);
         const uint64_t real_end = std::min<uint64_t>(input_end, (uint64_t)width + frames);
         if(work && real_end > real_first) {
            work->decoded += real_end - real_first;
         }
         if(real_end > real_first &&
            !read(real_first - (uint64_t)width, (size_t)(real_end - real_first),
                  input.data() + (size_t)(real_first - input_first), error)) {
            samples.clear();
            return false;
         }

         for(size_t i = 0; i < count; ++i) {
            const uint64_t j = done + i;
            const size_t p = (size_t)(j % to);
            const double* x = input.data() + (size_t)((j / to) * from + (uint64_t)row_first[p] - input_first);
            const double* weights = kernel.data() + p * row_size;
            double sum = 0.0;
            for(int64_t k = 0; k < row_count[p]; ++k) {
               sum += x[k] * weights[k];
            }
            samples[(size_t)j] = to_float(sum);
         }
      }
   }
   catch(const std::bad_alloc&) {
      samples.clear();
      error = "Not enough memory for " + std::to_string(total) + " samples of audio";
      return false;
   }
   catch(const std::length_error&) {
      samples.clear();
      error = "Not enough memory for " + std::to_string(total) + " samples of audio";
      return false;
   }
   return true;
}

inline bool resample_mono(const PcmView& view, std::vector<float>& samples, std::string& error,
                          uint32_t to_rate = TARGET_RATE, ResampleWork* work = nullptr) {
   samples.clear();
   if(work) {
      *work = ResampleWork();
   }
   if(!view.data || view.channels < 1) {
      error = "The audio was not checked before it was resampled";
      return false;
   }
   return resample_frames(view.rate, view.frames,
                          [&view](uint64_t first, size_t count, double* to, std::string& reason) {
                             return read_mono(view, first, count, to, reason);
                          },
                          samples, error, to_rate, work);
}

//
// Decoded audio: one channel at 16 kHz, with what the source was.
//
struct Audio {
   std::vector<float> samples;
   uint32_t source_rate = 0;
   uint32_t source_channels = 0;
   uint32_t source_bits = 0;
   bool source_is_float = false;
   uint64_t source_frames = 0;

   uint64_t duration_ms() const {
      return source_rate ? source_frames * 1000 / source_rate : 0;
   }
};

inline bool decode(const PcmView& view, Audio& audio, std::string& error) {
   audio = Audio();
   if(!resample_mono(view, audio.samples, error)) {
      return false;
   }
   audio.source_rate = view.rate;
   audio.source_channels = view.channels;
   audio.source_bits = view.bits;
   audio.source_is_float = view.is_float;
   audio.source_frames = view.frames;
   return true;
}

inline bool decode_wav(const uint8_t* bytes, size_t size, Audio& audio, std::string& error) {
   PcmView view;
   audio = Audio();
   return parse_wav(bytes, size, view, error) && decode(view, audio, error);
}

inline bool decode_pcm(const uint8_t* bytes, size_t size, uint32_t rate, uint32_t channels, uint32_t bits,
                       bool is_float, Audio& audio, std::string& error) {
   PcmView view;
   audio = Audio();
   return raw_pcm(bytes, size, rate, channels, bits, is_float, view, error) && decode(view, audio, error);
}

//
// A discrete Fourier transform of any size: X[k] = sum of x[n] * e^(-2 pi i n k / size).
// The size is split into its prime factors and each is one pass (400 = 2*2*2*2*5*5), so
// the work is size * (the sum of the factors); a prime size is the plain sum.
//
class Fourier {
   size_t size;
   std::vector<size_t> factors;
   std::vector<double> cosines, sines;   // e^(-2 pi i j / size) = cosines[j] + i * sines[j]
   mutable std::vector<double> held_real, held_imaginary;

   void pass(const double* in_real, const double* in_imaginary, double* out_real, double* out_imaginary,
             size_t length, size_t stride, size_t depth) const {
      if(length == 1) {
         out_real[0] = in_real[0];
         out_imaginary[0] = in_imaginary ? in_imaginary[0] : 0.0;
         return;
      }
      const size_t factor = factors[depth];
      const size_t part = length / factor;
      for(size_t q = 0; q < factor; ++q) {
         pass(in_real + q * stride, in_imaginary ? in_imaginary + q * stride : nullptr, out_real + q * part,
              out_imaginary + q * part, part, stride * factor, depth + 1);
      }
      // X[k + r * part] = sum over q of Y_q[k] * w^(q * (k + r * part)), w = e^(-2 pi i / length)
      for(size_t k = 0; k < part; ++k) {
         for(size_t q = 0; q < factor; ++q) {
            held_real[q] = out_real[q * part + k];
            held_imaginary[q] = out_imaginary[q * part + k];
         }
         for(size_t r = 0; r < factor; ++r) {
            const size_t index = k + r * part;
            const size_t step = index * stride % size;
            double real = held_real[0], imaginary = held_imaginary[0];
            size_t turn = 0;
            for(size_t q = 1; q < factor; ++q) {
               turn += step;
               if(turn >= size) {
                  turn -= size;
               }
               real += held_real[q] * cosines[turn] - held_imaginary[q] * sines[turn];
               imaginary += held_real[q] * sines[turn] + held_imaginary[q] * cosines[turn];
            }
            out_real[index] = real;
            out_imaginary[index] = imaginary;
         }
      }
   }

 public:
   // a size of 0 is taken as 1
   explicit Fourier(size_t points) : size(points < 1 ? 1 : points) {
      size_t left = size, largest = 1;
      for(size_t factor = 2; factor * factor <= left; ) {
         if(left % factor == 0) {
            factors.push_back(factor);
            largest = std::max(largest, factor);
            left /= factor;
         }
         else {
            ++factor;
         }
      }
      if(left > 1) {
         factors.push_back(left);
         largest = std::max(largest, left);
      }
      cosines.resize(size);
      sines.resize(size);
      for(size_t j = 0; j < size; ++j) {
         const double angle = -2.0 * PI * (double)j / (double)size;
         cosines[j] = std::cos(angle);
         sines[j] = std::sin(angle);
      }
      held_real.resize(largest);
      held_imaginary.resize(largest);
   }

   size_t get_size() const {
      return size;
   }

   // `size` values in, `size` out. in_imaginary may be null for a real signal; the outputs
   // must not be the inputs. One object must not be used by two threads at once: it holds
   // the scratch values of a pass.
   void transform(const double* in_real, const double* in_imaginary, double* out_real, double* out_imaginary) const {
      pass(in_real, in_imaginary, out_real, out_imaginary, size, 1, 0);
   }
};

inline double hertz_to_mel(double hertz) {
   // Slaney: linear to 1000 Hz, logarithmic above
   return hertz >= 1000.0 ? 15.0 + std::log(hertz / 1000.0) * (27.0 / std::log(6.4)) : 3.0 * hertz / 200.0;
}

inline double mel_to_hertz(double mel) {
   return mel >= 15.0 ? 1000.0 * std::exp((std::log(6.4) / 27.0) * (mel - 15.0)) : 200.0 * mel / 3.0;
}

//
// The mel filters of transformers.audio_utils.mel_filter_bank(201, mels, 0, 8000, 16000,
// norm="slaney", mel_scale="slaney"), as WhisperFeatureExtractor asks for them: triangles
// with corners evenly spaced in mel, each scaled by 2 / its width in Hz. Only the bins a
// filter covers are kept.
//
struct MelFilters {
   int mels = 0;
   std::vector<size_t> first;      // a filter's first frequency bin
   std::vector<size_t> count;      // and how many it covers
   std::vector<size_t> offset;     // where its weights start
   std::vector<double> weights;

   // the weight of a bin, as the dense table has it
   double at(int mel, size_t bin) const {
      if(mel < 0 || mel >= mels || bin < first[mel] || bin >= first[mel] + count[mel]) {
         return 0.0;
      }
      return weights[offset[mel] + bin - first[mel]];
   }
};

inline bool make_mel_filters(int mels, MelFilters& filters, std::string& error) {
   filters = MelFilters();
   if(mels < 1 || mels > MAX_MELS) {
      error = "The model asks for " + std::to_string(mels) + " mel bins; 1 to " + std::to_string(MAX_MELS) + " are made";
      return false;
   }
   const double nyquist = TARGET_RATE / 2.0;
   const double mel_most = hertz_to_mel(nyquist);
   std::vector<double> corners((size_t)mels + 2);
   for(size_t i = 0; i < corners.size(); ++i) {
      // numpy.linspace: i * step, and the last point exactly
      corners[i] = mel_to_hertz(i + 1 == corners.size() ? mel_most : (double)i * (mel_most / (double)(mels + 1)));
   }

   filters.mels = mels;
   for(int mel = 0; mel < mels; ++mel) {
      const double left = corners[mel], middle = corners[mel + 1], right = corners[mel + 2];
      const double scale = 2.0 / (right - left);
      size_t first = 0, count = 0;
      const size_t offset = filters.weights.size();
      for(size_t bin = 0; bin < FREQUENCY_BINS; ++bin) {
         const double hertz = (double)bin * nyquist / (double)(FREQUENCY_BINS - 1);
         const double weight = std::max(0.0, std::min((hertz - left) / (middle - left), (right - hertz) / (right - middle)));
         if(weight > 0.0) {
            if(count == 0) {
               first = bin;
            }
            // a filter's bins are next to each other, so the kept run has no holes
            filters.weights.resize(offset + (bin - first) + 1, 0.0);
            filters.weights[offset + (bin - first)] = weight * scale;
            count = bin - first + 1;
         }
      }
      filters.first.push_back(first);
      filters.count.push_back(count);
      filters.offset.push_back(offset);
   }
   return true;
}

//
// The features of the 30 seconds that start at sample `first`: mels * 3000 values, a row
// for each mel bin, as the encoder's input_features [1, mels, 3000]. Where the audio ends
// the window is padded with zeros, so a window is whole whatever is left. The floor is 8
// below the largest value of THIS window, as WhisperFeatureExtractor floors the 30 seconds
// it is given.
//
inline bool log_mel_window(const float* samples, uint64_t count, uint64_t first, const MelFilters& filters,
                           std::vector<float>& features, std::string& error) {
   features.clear();
   const int mels = filters.mels;
   if(mels < 1 || mels > MAX_MELS || filters.first.size() != (size_t)mels ||
      filters.count.size() != (size_t)mels || filters.offset.size() != (size_t)mels) {
      error = "The mel filters were not made";
      return false;
   }
   // the bins and weights a filter names are read as they are: they must be there
   for(int mel = 0; mel < mels; ++mel) {
      if(filters.count[mel] > FREQUENCY_BINS || filters.first[mel] > FREQUENCY_BINS - filters.count[mel] ||
         filters.count[mel] > filters.weights.size() ||
         filters.offset[mel] > filters.weights.size() - filters.count[mel]) {
         error = "The mel filters were not made: filter " + std::to_string(mel) + " reaches past its bins or weights";
         return false;
      }
   }
   if(!samples || first >= count) {
      error = "The window starts at sample " + std::to_string(first) + " and the audio holds " + std::to_string(count);
      return false;
   }
   const size_t held = (size_t)std::min<uint64_t>(WINDOW_SAMPLES, count - first);
   const float* window_samples = samples + first;
   for(size_t i = 0; i < held; ++i) {
      if(!std::isfinite(window_samples[i])) {
         error = "The audio's sample " + std::to_string(first + i) + " is not a number";
         return false;
      }
   }

   // the periodic Hann window, and the samples with FFT_SIZE / 2 mirrored on each side
   const Fourier fourier(FFT_SIZE);
   double hann[FFT_SIZE];
   for(size_t i = 0; i < FFT_SIZE; ++i) {
      hann[i] = 0.5 - 0.5 * std::cos(2.0 * PI * (double)i / (double)FFT_SIZE);
   }
   const size_t side = FFT_SIZE / 2;
   const auto sample_at = [&](size_t padded) -> double {
      // padded index 0 is sample -side; the mirror is about the first and the last sample
      size_t index;
      if(padded < side) {
         index = side - padded;
      }
      else if(padded - side >= WINDOW_SAMPLES) {
         index = 2 * (WINDOW_SAMPLES - 1) - (padded - side);
      }
      else {
         index = padded - side;
      }
      return index < held ? (double)window_samples[index] : 0.0;
   };

   std::vector<double> values;
   try {
      values.resize((size_t)mels * WINDOW_FRAMES);
      features.resize((size_t)mels * WINDOW_FRAMES);
   }
   catch(const std::bad_alloc&) {
      features.clear();
      error = "Not enough memory for the audio features";
      return false;
   }

   double frame[FFT_SIZE], real[FFT_SIZE], imaginary[FFT_SIZE], power[FREQUENCY_BINS];
   double largest = -std::numeric_limits<double>::infinity();
   const double silent = -10.0;   // log10 of the floor, 1e-10
   for(size_t index = 0; index < WINDOW_FRAMES; ++index) {
      const size_t start = index * HOP;
      // a frame wholly past the audio is silence: skip its transform
      if(start >= held + side) {
         for(int mel = 0; mel < mels; ++mel) {
            values[(size_t)mel * WINDOW_FRAMES + index] = silent;
         }
         largest = std::max(largest, silent);
         continue;
      }
      for(size_t i = 0; i < FFT_SIZE; ++i) {
         frame[i] = sample_at(start + i) * hann[i];
      }
      fourier.transform(frame, nullptr, real, imaginary);
      for(size_t bin = 0; bin < FREQUENCY_BINS; ++bin) {
         power[bin] = real[bin] * real[bin] + imaginary[bin] * imaginary[bin];
      }
      for(int mel = 0; mel < mels; ++mel) {
         const double* weights = filters.weights.data() + filters.offset[mel];
         const double* bins = power + filters.first[mel];
         double sum = 0.0;
         for(size_t i = 0; i < filters.count[mel]; ++i) {
            sum += weights[i] * bins[i];
         }
         const double value = std::log10(std::max(sum, 1e-10));
         values[(size_t)mel * WINDOW_FRAMES + index] = value;
         largest = std::max(largest, value);
      }
   }

   const double least = largest - 8.0;
   for(size_t i = 0; i < values.size(); ++i) {
      features[i] = (float)((std::max(values[i], least) + 4.0) / 4.0);
   }
   return true;
}

}  // namespace audio_input

#endif
