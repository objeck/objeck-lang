/***************************************************************************
 * Compressed audio input for speech recognition: FLAC and MP3, beside the WAV
 * that audio_input.h reads. No VM, ONNX Runtime or OpenCV code, as there, so
 * that it can be tested on its own (test/test_audio_formats.cpp).
 *
 *   FLAC  dr_flac (third_party/dr_flac.h), public domain or MIT-0.
 *   MP3   dr_mp3 (third_party/dr_mp3.h), the same author and licence.
 *
 * A compressed stream does not say truly how long it is, so it is decoded
 * twice: once to count its frames, which bounds what is allocated, and once
 * into the resampler. Each frame is scaled and its channels averaged as
 * audio_input::read_mono does it, so a FLAC file gives exactly the samples of
 * the WAV file it was made from. The file's bytes are untrusted: every limit
 * of audio_input.h holds here too, and one more, since a compressed file can
 * stand for far more audio than its size suggests (see MAX_SAMPLES_PER_BYTE).
 *
 * DR_FLAC_IMPLEMENTATION and DR_MP3_IMPLEMENTATION are to be defined by one
 * translation unit before this is included.
 *
 * Copyright (c) 2026, Randy Hollines
 * All rights reserved.
 ***************************************************************************/

#ifndef __AUDIO_FORMATS_H__
#define __AUDIO_FORMATS_H__

#include "audio_input.h"

#include <memory>

#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_OGG
#include "third_party/dr_flac.h"

#define DR_MP3_NO_STDIO
#define DR_MP3_ONLY_MP3   // Layer III only: the Layer I and II code is left out
#include "third_party/dr_mp3.h"

namespace audio_input {

//
// A decoder that runs forward through a stream: the channels of each frame averaged.
//
class MonoDecoder {
 public:
   uint32_t rate = 0;
   uint32_t channels = 0;
   uint32_t bits = 0;

   virtual ~MonoDecoder() = default;

   // Up to `most` frames into `to`: the count, 0 at the end. On a failure 0, with why in `error`
   virtual size_t read(double* to, size_t most, std::string& error) = 0;
   // at the end: false, with why, when the stream was not what it said it was
   virtual bool finished(uint64_t, std::string&) {
      return true;
   }
};

// frames asked of a decoder in one call
const size_t DECODE_BLOCK = 4096;

// A compressed file can hold hours of digital silence in a few kilobytes, and decoded audio is
// held in memory (4 bytes a sample at 16 kHz). Past FREE_SECONDS a compressed file may decode to
// no more than this many of those samples for each of its bytes. Speech is below 20 of them a
// byte and libFLAC's digital silence about 600.
const uint64_t FREE_SECONDS = 600;
const uint64_t MAX_SAMPLES_PER_BYTE = 1024;

//
// FLAC, through dr_flac.
//
class FlacDecoder : public MonoDecoder {
   drflac* flac = nullptr;
   uint64_t stated = 0;   // STREAMINFO's total; 0 when it was never written
   std::vector<drflac_int32> raw;

 public:
   ~FlacDecoder() override {
      if(flac) {
         drflac_close(flac);
      }
   }

   bool open(const uint8_t* bytes, size_t size, std::string& error) {
      flac = drflac_open_memory(bytes, size, nullptr);
      if(!flac) {
         error = "The audio is not a FLAC file that can be read";
         return false;
      }
      rate = flac->sampleRate;
      channels = flac->channels;
      bits = flac->bitsPerSample;
      stated = flac->totalPCMFrameCount;
      if(channels < 1 || channels > MAX_CHANNELS || bits < 1 || bits > 32) {
         error = "The FLAC file has " + std::to_string(channels) + " channels of " + std::to_string(bits) + " bits";
         return false;
      }
      raw.resize(DECODE_BLOCK * channels);
      return true;
   }

   size_t read(double* to, size_t most, std::string&) override {
      const size_t wanted = std::min(most, DECODE_BLOCK);
      const uint64_t got = drflac_read_pcm_frames_s32(flac, wanted, raw.data());
      for(size_t i = 0; i < (size_t)got; ++i) {
         double sum = 0.0;
         for(uint32_t channel = 0; channel < channels; ++channel) {
            sum += raw[i * channels + channel] / 2147483648.0;   // left-justified in 32 bits
         }
         to[i] = sum / channels;
      }
      return (size_t)got;
   }

   // dr_flac passes over a frame whose checksum is wrong, and stops where the file is cut: both
   // leave fewer frames than STREAMINFO states. A file that states none cannot be checked so
   bool finished(uint64_t frames, std::string& error) override {
      if(stated && frames != stated) {
         error = "The FLAC file says it holds " + std::to_string(stated) + " frames and " + std::to_string(frames) +
                 " decode: it is cut short or damaged";
         return false;
      }
      return true;
   }
};

// the size of an ID3v2 tag at `at`, header and footer included; 0 when there is none
inline size_t id3v2_size(const uint8_t* bytes, size_t size, size_t at) {
   if(size - at < 10 || std::memcmp(bytes + at, "ID3", 3) != 0 || bytes[at + 3] == 0xff || bytes[at + 4] == 0xff ||
      ((bytes[at + 6] | bytes[at + 7] | bytes[at + 8] | bytes[at + 9]) & 0x80) != 0) {
      return 0;
   }
   const size_t body = ((size_t)bytes[at + 6] << 21) | ((size_t)bytes[at + 7] << 14) | ((size_t)bytes[at + 8] << 7) |
                       (size_t)bytes[at + 9];
   const size_t whole = body + 10 + ((bytes[at + 5] & 0x10) ? 10 : 0);
   return std::min(whole, size - at);
}

// whether four bytes are the header of an MPEG Layer III frame
inline bool mp3_frame_header(const uint8_t* at) {
   return at[0] == 0xff && (at[1] & 0xe0) == 0xe0 && (at[1] & 0x18) != 0x08 /* version */ &&
          (at[1] & 0x06) == 0x02 /* Layer III */ && (at[2] & 0xf0) != 0xf0 /* bit rate */ &&
          (at[2] & 0x0c) != 0x0c /* sample rate */;
}

// bytes dr_mp3 is shown at a time: it takes an int, and looks at most ten frames ahead
const size_t MP3_WINDOW = 65536;

//
// MP3, through dr_mp3. Its reader of whole files finds the tags around the frames, the Info frame
// and the encoder's gapless numbers; the frames are then decoded one at a time here, so that each
// one's sample rate and channels are seen (the reader takes the first frame's for all of them).
// Where the stream carries LAME's gapless numbers, the samples the encoder put before and after
// the sound are left out; a stream that holds fewer samples than it says loses no more at its end than
// what is then still padding. A stream may go from one channel to two or back: each frame's channels
// are averaged. A change of sample rate is refused.
//
class Mp3Decoder : public MonoDecoder {
   drmp3dec decoder{};
   const uint8_t* data = nullptr;
   size_t next = 0;                   // of data, not yet decoded
   size_t end = 0;                    // where the frames stop: tags may follow
   std::vector<double> ready;         // decoded and not yet given
   size_t given = 0;                  // of ready
   size_t skip = 0;                   // samples still to drop at the start
   size_t hold = 0;                   // samples dropped at the end
   size_t padding = 0;                // of the whole stream's end, as the Info frame says
   uint64_t stated = 0;               // samples the Info frame says the stream holds; 0 when it does not
   uint64_t decoded = 0;              // samples decoded so far, the dropped ones too
   drmp3_int16 pcm[DRMP3_MAX_SAMPLES_PER_FRAME];

   // one frame's samples appended; false at the end or on a failure
   bool decode_more(std::string& error) {
      while(next < end) {
         const size_t window = std::min(end - next, MP3_WINDOW);
         drmp3dec_frame_info info = {};
         const int made = drmp3dec_decode_frame(&decoder, data + next, (int)window, pcm, &info);
         if(info.frame_bytes <= 0 || (size_t)info.frame_bytes > window) {
            break;
         }
         if(made <= 0) {
            size_t passed = (size_t)info.frame_bytes;
            // nothing was found: a frame may start near the window's end, so not all of it is passed
            if(passed == window && window < end - next) {
               passed = window / 2;
            }
            next += passed;
            continue;
         }
         next += (size_t)info.frame_bytes;
         decoded += (uint64_t)made;
         if(made > DRMP3_MAX_PCM_FRAMES_PER_MP3_FRAME || info.channels < 1 || info.channels > 2 || info.sample_rate < 1) {
            error = "The MP3 holds frames that cannot be read";
            break;
         }
         if(!rate) {
            rate = (uint32_t)info.sample_rate;
            channels = (uint32_t)info.channels;
         }
         else if(rate != (uint32_t)info.sample_rate) {
            error = "The MP3's sample rate changes from " + std::to_string(rate) + " to " + std::to_string(info.sample_rate);
            break;
         }
         for(int i = 0; i < made; ++i) {
            if(skip) {
               --skip;
               continue;
            }
            ready.push_back(info.channels == 2 ? (pcm[2 * i] / 32768.0 + pcm[2 * i + 1] / 32768.0) / 2 : pcm[i] / 32768.0);
         }
         return true;
      }
      next = end;
      // the padding is at the end of the stream as it was written. A stream that holds fewer samples
      // than it says is taken to have been cut there, so that much of the padding is gone already.
      // Frames lost from the middle leave the same count, and nothing in the stream tells the two
      // apart (the decoder finds the next header where it looks for it): such a stream keeps its
      // padding, a little silence too much, where the other choice would cut sound off a cut one
      if(stated > decoded) {
         const uint64_t missing = stated - decoded;
         hold = missing < padding ? padding - (size_t)missing : 0;
      }
      return false;
   }

 public:
   Mp3Decoder() {
      bits = 16;   // what the decoder gives
      drmp3dec_init(&decoder);
   }

   bool open(const uint8_t* bytes, size_t size, std::string& error) {
      size_t first = 0;
      for(size_t tag = id3v2_size(bytes, size, first); tag; tag = id3v2_size(bytes, size, first)) {
         first += tag;
      }
      while(first < size && bytes[first] == 0) {
         ++first;   // padding after a tag
      }
      if(size - first < 4 || !mp3_frame_header(bytes + first)) {
         error = "The audio is not an MP3 file: no MPEG Layer III frame is where the sound should start";
         return false;
      }

      std::unique_ptr<drmp3> reader(new drmp3);
      if(!drmp3_init_memory(reader.get(), bytes + first, size - first, nullptr)) {
         error = "The MP3 holds no audio";
         return false;
      }
      data = bytes + first;
      next = (size_t)std::min<drmp3_uint64>(reader->streamStartOffset, size - first);   // past the Info frame
      end = std::min(reader->memory.dataSize, size - first);                           // before trailing tags
      skip = reader->delayInPCMFrames;     // the decoder's own delay is in it
      padding = reader->paddingInPCMFrames;
      hold = padding;
      stated = reader->totalPCMFrameCount == DRMP3_UINT64_MAX ? 0 : (uint64_t)reader->totalPCMFrameCount;
      drmp3_uninit(reader.get());

      // the rate is the first frame's
      if(!decode_more(error)) {
         if(error.empty()) {
            error = "The MP3 holds no audio";
         }
         return false;
      }
      return true;
   }

   size_t read(double* to, size_t most, std::string& error) override {
      // the last `hold` samples of the stream are the encoder's padding: they stay here
      while(ready.size() - given <= hold && decode_more(error)) {
      }
      if(!error.empty() || ready.size() - given <= hold) {
         return 0;
      }
      const size_t count = std::min(most, ready.size() - given - hold);
      std::memcpy(to, ready.data() + given, count * sizeof(double));
      given += count;
      if(given > 65536) {
         ready.erase(ready.begin(), ready.begin() + (std::ptrdiff_t)given);
         given = 0;
      }
      return count;
   }
};

//
// Frames from a forward-only decoder, served to the resampler, whose blocks go forward but
// overlap: what is a little behind the last request is kept.
//
class ForwardReader {
   MonoDecoder& decoder;
   std::vector<double> held;
   uint64_t start = 0;   // the frame held[0] is

 public:
   explicit ForwardReader(MonoDecoder& decoder) : decoder(decoder) {}

   bool operator()(uint64_t first, size_t count, double* to, std::string& error) {
      const uint64_t KEPT = 16384;
      if(first < start) {
         error = "Frames already passed were asked for";
         return false;
      }
      if(first > KEPT && first - KEPT > start + 4 * KEPT) {
         const size_t drop = (size_t)std::min<uint64_t>(first - KEPT - start, held.size());
         held.erase(held.begin(), held.begin() + (std::ptrdiff_t)drop);
         start += drop;
      }
      while(start + held.size() < first + count) {
         const size_t before = held.size();
         held.resize(before + DECODE_BLOCK);
         const size_t got = decoder.read(held.data() + before, DECODE_BLOCK, error);
         held.resize(before + got);
         if(!got) {
            if(error.empty()) {
               error = "The audio ended before the frames it first gave";
            }
            return false;
         }
      }
      std::memcpy(to, held.data() + (size_t)(first - start), count * sizeof(double));
      return true;
   }
};

//
// Decodes a compressed stream: `open` makes a new decoder at its start, or Nil with why.
//
template <typename Open>
inline bool decode_forward(const Open& open, size_t size, Audio& audio, std::string& error) {
   audio = Audio();
   error.clear();   // a decoder says it failed by setting it
   try {
      // the first pass counts, and holds the length to the limit before anything is allocated
      uint64_t frames = 0;
      uint32_t rate = 0, channels = 0, bits = 0;
      {
         std::unique_ptr<MonoDecoder> decoder = open(error);
         if(!decoder) {
            return false;
         }
         rate = decoder->rate;
         channels = decoder->channels;
         bits = decoder->bits;
         if(rate < MIN_RATE || rate > MAX_RATE) {
            error = "The audio's sample rate is " + std::to_string(rate) + " Hz; " + std::to_string(MIN_RATE) + " to " +
                    std::to_string(MAX_RATE) + " are read";
            return false;
         }
         std::vector<double> scratch(DECODE_BLOCK);
         while(true) {
            const size_t got = decoder->read(scratch.data(), DECODE_BLOCK, error);
            if(!error.empty()) {
               return false;
            }
            if(!got) {
               break;
            }
            frames += got;
            if(frames > FREE_SECONDS * rate && frames * TARGET_RATE / rate > MAX_SAMPLES_PER_BYTE * size) {
               error = "The file's " + std::to_string(size) + " bytes hold more than " + std::to_string(FREE_SECONDS / 60) +
                       " minutes of audio and far more than such a file can: a compressed file that long may decode to " +
                       std::to_string(MAX_SAMPLES_PER_BYTE) + " samples at 16 kHz a byte";
               return false;
            }
            if(frames > MAX_SECONDS * rate) {
               error = "The audio is longer than " + std::to_string(MAX_SECONDS / 3600) + " hours";
               return false;
            }
         }
         if(!decoder->finished(frames, error)) {
            return false;
         }
         if(!frames) {
            error = "The audio holds no samples";
            return false;
         }
      }

      std::unique_ptr<MonoDecoder> decoder = open(error);
      if(!decoder) {
         return false;
      }
      ForwardReader reader(*decoder);
      if(!resample_frames(rate, frames, reader, audio.samples, error)) {
         return false;
      }
      audio.source_rate = rate;
      audio.source_channels = channels;
      audio.source_bits = bits;
      audio.source_frames = frames;
      return true;
   }
   catch(const std::bad_alloc&) {
      audio = Audio();
      error = "Not enough memory for the audio";
      return false;
   }
}

inline bool decode_flac(const uint8_t* bytes, size_t size, Audio& audio, std::string& error) {
   return decode_forward([bytes, size](std::string& why) -> std::unique_ptr<MonoDecoder> {
      std::unique_ptr<FlacDecoder> decoder(new FlacDecoder);
      if(!decoder->open(bytes, size, why)) {
         return nullptr;
      }
      return decoder;
   }, size, audio, error);
}

inline bool decode_mp3(const uint8_t* bytes, size_t size, Audio& audio, std::string& error) {
   return decode_forward([bytes, size](std::string& why) -> std::unique_ptr<MonoDecoder> {
      std::unique_ptr<Mp3Decoder> decoder(new Mp3Decoder);
      if(!decoder->open(bytes, size, why)) {
         return nullptr;
      }
      return decoder;
   }, size, audio, error);
}

//
// A file of any kind that is read, told apart by how it starts.
//
inline bool decode_file(const uint8_t* bytes, size_t size, Audio& audio, std::string& error) {
   audio = Audio();
   if(bytes && size >= 4) {
      size_t after = 0;   // past the ID3v2 tags, which FLAC files are sometimes given too
      for(size_t tag = id3v2_size(bytes, size, after); tag; tag = id3v2_size(bytes, size, after)) {
         after += tag;
      }
      if(size - after >= 4 && std::memcmp(bytes + after, "fLaC", 4) == 0) {
         return decode_flac(bytes, size, audio, error);
      }
      if(after > 0 || mp3_frame_header(bytes)) {
         return decode_mp3(bytes, size, audio, error);
      }
      if(std::memcmp(bytes, "OggS", 4) == 0) {
         error = "Ogg audio (Vorbis, Opus) is not read; WAV, FLAC and MP3 are";
         return false;
      }
      if(size >= 12 && std::memcmp(bytes + 4, "ftyp", 4) == 0) {
         error = "MP4 and M4A audio (AAC) is not read; WAV, FLAC and MP3 are";
         return false;
      }
   }
   return decode_wav(bytes, size, audio, error);
}

}  // namespace audio_input

#endif
