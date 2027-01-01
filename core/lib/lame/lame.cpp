#include <iostream>
#include <fstream>
#include <vector>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>

#include <lame/lame.h>

#include "../../vm/lib_api.h"

// the input rates accepted; LAME resamples to a rate MP3 has
static constexpr int64_t MIN_SAMPLE_RATE = 8000;
static constexpr int64_t MAX_SAMPLE_RATE = 192000;

// CRC-16/ARC, as LAME computes the checksum of its tag
static uint16_t TagCrc(const unsigned char* bytes, size_t size) {
  uint16_t crc = 0;
  for(size_t i = 0; i < size; ++i) {
    crc ^= bytes[i];
    for(int bit = 0; bit < 8; ++bit) {
      crc = static_cast<uint16_t>((crc & 1) ? (crc >> 1) ^ 0xA001 : crc >> 1);
    }
  }
  return crc;
}

//
// LAME counts the padding of a resampled stream from what its resampler was fed,
// which for a clip of a few samples is far from what was due: the tag then says
// that more plays than was put in. Where the playable count is over what the
// input comes to at the MP3's rate by more than 'TOLERANCE', the padding in the
// tag is raised to take the difference. Nothing else is touched, and a stream
// that was not resampled, or is within the tolerance, is left as LAME wrote it.
//
static void TrimPadding(unsigned char* tag, size_t tag_size, int sample_rate, int out_rate, size_t total_samples) {
  // resampling is not exact to the sample
  constexpr int64_t TOLERANCE = 2;

  if(out_rate == sample_rate || out_rate <= 0 || tag_size < 4) {
    return;
  }

  // the name stands after the header and the side information
  const bool mpeg_1 = ((tag[1] >> 3) & 3) == 3;
  const bool mono = (tag[3] >> 6) == 3;
  const size_t name = mpeg_1 ? (mono ? 21 : 36) : (mono ? 13 : 21);

  // "Xing" or "Info", flags, frames, bytes, seek table and quality are 120 bytes; the delay
  // and padding are 21 bytes into what follows, and the tag's checksum 34
  constexpr size_t DELAY_AT = 141;
  constexpr size_t CRC_AT = 154;
  if(name + CRC_AT + 2 > tag_size ||
     (memcmp(tag + name, "Xing", 4) != 0 && memcmp(tag + name, "Info", 4) != 0) || (tag[name + 7] & 1) == 0) {
    return;
  }

  const int64_t frames = (static_cast<int64_t>(tag[name + 8]) << 24) | (static_cast<int64_t>(tag[name + 9]) << 16) |
                         (static_cast<int64_t>(tag[name + 10]) << 8) | static_cast<int64_t>(tag[name + 11]);
  unsigned char* const lengths = tag + name + DELAY_AT;
  const int64_t delay = (static_cast<int64_t>(lengths[0]) << 4) | (lengths[1] >> 4);
  const int64_t padding = (static_cast<int64_t>(lengths[1] & 0x0f) << 8) | lengths[2];

  const int64_t held = frames * (mpeg_1 ? 1152 : 576);
  const int64_t due = (static_cast<int64_t>(total_samples) * out_rate + sample_rate / 2) / sample_rate;
  const int64_t playable = held - delay - padding;
  if(playable <= due + TOLERANCE) {
    return;
  }

  // 12 bits
  const int64_t trimmed = held - delay - due;
  if(trimmed < 0 || trimmed > 0x0fff) {
    return;
  }
  lengths[1] = static_cast<unsigned char>((lengths[1] & 0xf0) | (trimmed >> 8));
  lengths[2] = static_cast<unsigned char>(trimmed & 0xff);

  const uint16_t crc = TagCrc(tag, name + CRC_AT);
  tag[name + CRC_AT] = static_cast<unsigned char>(crc >> 8);
  tag[name + CRC_AT + 1] = static_cast<unsigned char>(crc & 0xff);
}

//
// Encodes 'input_size' bytes, which hold whole samples for every channel. False
// when LAME reports an error: what was encoded up to then is not a whole stream.
//
static bool EncodeMp3(const unsigned char* input, size_t input_size, int sample_rate, int num_channels,
                      std::vector<unsigned char>& mp3_output) {
  std::vector<short> pcm_data(input_size / sizeof(short));
  memcpy(pcm_data.data(), input, pcm_data.size() * sizeof(short));

  const std::unique_ptr<lame_global_flags, void(*)(lame_t)> lame_context(lame_init(), [](lame_t context) { lame_close(context); });
  if(!lame_context) {
    return false;
  }
  lame_set_in_samplerate(lame_context.get(), sample_rate);
  lame_set_num_channels(lame_context.get(), num_channels);
  lame_set_VBR(lame_context.get(), vbr_default);
  if(lame_init_params(lame_context.get()) < 0) {
    return false;
  }

  // LAME's bound for one call is 1.25 * samples + 7200, counted on the samples
  // it writes, which resampling up makes more than the samples it is given
  const size_t pcm_samples_per_chunk = 1152 * 2;
  const size_t out_rate = static_cast<size_t>(std::max(lame_get_out_samplerate(lame_context.get()), sample_rate));
  const size_t out_samples_per_chunk = pcm_samples_per_chunk * out_rate / static_cast<size_t>(sample_rate) + 1;
  std::vector<unsigned char> mp3_buffer(out_samples_per_chunk + out_samples_per_chunk / 4 + 7200);
  const int mp3_buffer_capacity = static_cast<int>(mp3_buffer.size());

  // samples per channel
  const size_t total_samples = pcm_data.size() / static_cast<size_t>(num_channels);

  size_t processed = 0;
  while(processed < total_samples) {
    const size_t chunk = std::min(pcm_samples_per_chunk, total_samples - processed);

    int encoded_bytes = 0;
    if(num_channels == 2) {
      encoded_bytes = lame_encode_buffer_interleaved(
        lame_context.get(),
        &pcm_data[processed * num_channels],
        static_cast<int>(chunk),
        mp3_buffer.data(),
        mp3_buffer_capacity
      );
    }
    else {
      encoded_bytes = lame_encode_buffer(
        lame_context.get(),
        &pcm_data[processed],
        nullptr,
        static_cast<int>(chunk),
        mp3_buffer.data(),
        mp3_buffer_capacity
      );
    }

    if(encoded_bytes < 0) {
      std::cerr << "LAME encoding error: " << encoded_bytes << "\n";
      return false;
    }
    mp3_output.insert(mp3_output.end(), mp3_buffer.begin(), mp3_buffer.begin() + encoded_bytes);

    processed += chunk;
  }

  const int flush_bytes = lame_encode_flush(lame_context.get(), mp3_buffer.data(), mp3_buffer_capacity);
  if(flush_bytes < 0) {
    std::cerr << "LAME encoding error: " << flush_bytes << "\n";
    return false;
  }
  mp3_output.insert(mp3_output.end(), mp3_buffer.begin(), mp3_buffer.begin() + flush_bytes);

  // A VBR stream begins with a frame LAME leaves blank until the whole of it is
  // encoded. Without it a player has no frame count, and guesses the length, so
  // a stream it cannot be put into is a failure.
  const size_t tag_size = lame_get_lametag_frame(lame_context.get(), mp3_buffer.data(), mp3_buffer.size());
  if(tag_size == 0 || tag_size > mp3_buffer.size() || tag_size > mp3_output.size()) {
    std::cerr << "LAME encoding error: no VBR tag\n";
    return false;
  }
  TrimPadding(mp3_buffer.data(), tag_size, sample_rate, lame_get_out_samplerate(lame_context.get()), total_samples);
  memcpy(mp3_output.data(), mp3_buffer.data(), tag_size);

  return true;
}

extern "C" {
  //
  // initialize library
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void load_lib(VMContext& context) {
  }

  //
  // release library
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void unload_lib() {
  }

  //
  // convert PCM to MP3 audio
  //
  // [0] ByteArrayRef, out: the MP3 bytes, or Nil when the input is refused or encoding fails
  // [1] ByteArrayRef: signed 16-bit little-endian samples, left and right interleaved for stereo
  // [2] IntRef: samples per second, per channel
  // [3] IntRef: channels, 1 or 2
  //
  // The arguments are checked here and nowhere else, as this is where the buffer is read.
  // The entry point has a name of its own, not the one that assumed 22050 Hz mono, so a
  // library and a lame.obl of different ages fail to link instead of encoding at the
  // wrong speed.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void lame_encode_pcm(VMContext& context) {
    // get output
    APITOOLS_ARRAY_HOLDER(output_holder, 0, APITOOLS_BYTE_ARRAY);
    output_holder[0] = 0;

    // get input
    APITOOLS_ARRAY(input_array, 1, APITOOLS_BYTE_ARRAY);
    const int64_t sample_rate = static_cast<int64_t>(APITools_GetIntValue(context, 2));
    const int64_t num_channels = static_cast<int64_t>(APITools_GetIntValue(context, 3));
    APITOOLS_ARGS_OK;

    if(sample_rate < MIN_SAMPLE_RATE || sample_rate > MAX_SAMPLE_RATE ||
       (num_channels != 1 && num_channels != 2)) {
      return;
    }

    // whole samples for every channel: anything else would drop or misalign the tail
    const size_t input_size = APITools_GetArraySize(input_array);
    const size_t frame_size = static_cast<size_t>(num_channels) * sizeof(short);
    if(input_size == 0 || input_size % frame_size != 0) {
      return;
    }
    const unsigned char* input = reinterpret_cast<unsigned char*>(APITools_GetArray(input_array));

    std::vector<unsigned char> mp3_output;
    const bool ok = NATIVE_GUARD(context, {
      if(!EncodeMp3(input, input_size, static_cast<int>(sample_rate), static_cast<int>(num_channels), mp3_output)) {
        mp3_output.clear();
      }
    });
    if(!ok || mp3_output.empty()) {
      return;
    }

    size_t* output_byte_array = APITools_MakeByteArray(context, mp3_output.size());

    unsigned char* output_byte_array_buffer = reinterpret_cast<unsigned char*>(output_byte_array + 3);
    memcpy(output_byte_array_buffer, mp3_output.data(), mp3_output.size() * sizeof(unsigned char));
    output_holder[0] = (size_t)output_byte_array;
  }
}
