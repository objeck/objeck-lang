/***************************************************************************
 * The entry points over audio_input.h and audio_formats.h: decoded audio held behind a handle,
 * and the log-mel features of a 30 second window of it. API.Onnx.AudioInput
 * is the class that calls them.
 *
 * The samples stay here, so that long audio never becomes a Float[] of the
 * program's; one call a window returns that window's features. Nothing is
 * changed once a handle is made, so threads may read the same one.
 *
 * Included by onnx.cpp after common.h.
 *
 * Copyright (c) 2026, Randy Hollines
 * All rights reserved.
 ***************************************************************************/

#ifndef __AUDIO_ENTRIES_H__
#define __AUDIO_ENTRIES_H__

#define DR_FLAC_IMPLEMENTATION
#define DR_MP3_IMPLEMENTATION
#include "audio_formats.h"

#include <climits>
#include <cstring>
#include <memory>

static constexpr HandleTable::Kind AUDIO_KIND = HandleKind("onnx.audio");

static void release_audio(size_t native) {
   delete (audio_input::Audio*)native;
}

static void audio_error(VMContext& context, const std::string& message) {
   APITools_SetStringValue(context, 1, BytesToUnicode(message));
}

// a VM integer as an unsigned 32 bit one: what does not fit stays out of every range
static uint32_t audio_count(int64_t value) {
   return value < 0 ? 0 : (value > (int64_t)UINT32_MAX ? UINT32_MAX : (uint32_t)value);
}

// The work of both constructors. context: [0]=out handle (0 on failure), [1]=out error,
// [2]=the bytes, [3]=out samples at 16 kHz, [4]=out the source's rate, [5]=out its
// channels, [6]=out its bits a sample, [7]=out 1 for floating point, [8]=out its length
// in milliseconds; for raw PCM then [9]=rate, [10]=channels, [11]=bits, [12]=1 for
// floating point
static void audio_open(VMContext& context, bool is_wav) {
   for(int slot : { 0, 3, 4, 5, 6, 7, 8 }) {
      APITools_SetIntValue(context, slot, 0);
   }

   APITOOLS_ARRAY(byte_array, 2, APITOOLS_BYTE_ARRAY);
   uint32_t rate = 0;
   uint32_t channels = 0;
   uint32_t bits = 0;
   bool is_float = false;
   if(!is_wav) {
      rate = audio_count((int64_t)APITools_GetIntValue(context, 9));
      channels = audio_count((int64_t)APITools_GetIntValue(context, 10));
      bits = audio_count((int64_t)APITools_GetIntValue(context, 11));
      is_float = APITools_GetIntValue(context, 12) != 0;
   }
   APITOOLS_ARGS_OK;
   if(!byte_array) {
      audio_error(context, "there is no audio");
      return;
   }

   std::string error;
   try {
      // the bytes are the VM's memory: copied before the thread is parked
      const uint8_t* const data = reinterpret_cast<const uint8_t*>(byte_array + ARRAY_HEADER_OFFSET);
      const std::vector<uint8_t> bytes(data, data + APITools_GetArraySize(byte_array));

      std::unique_ptr<audio_input::Audio> audio(new audio_input::Audio);
      bool decoded;
      {
         APITools_Parked parked(context);
         // a file says what it is (WAV, FLAC or MP3); raw PCM is as the caller states
         decoded = is_wav ? audio_input::decode_file(bytes.data(), bytes.size(), *audio, error)
                          : audio_input::decode_pcm(bytes.data(), bytes.size(), rate, channels, bits, is_float, *audio, error);
      }
      if(decoded) {
         const size_t samples = audio->samples.size();
         const uint32_t source_rate = audio->source_rate;
         const uint32_t source_channels = audio->source_channels;
         const uint32_t source_bits = audio->source_bits;
         const bool source_is_float = audio->source_is_float;
         const uint64_t duration = audio->duration_ms();

         // with no handle to give (0), APITools_OpenHandle has already released it
         const size_t handle = APITools_OpenHandle(AUDIO_KIND, audio.get(), release_audio);
         audio.release();
         if(handle) {
            APITools_SetIntValue(context, 0, handle);
            APITools_SetIntValue(context, 3, samples);
            APITools_SetIntValue(context, 4, source_rate);
            APITools_SetIntValue(context, 5, source_channels);
            APITools_SetIntValue(context, 6, source_bits);
            APITools_SetIntValue(context, 7, source_is_float ? 1 : 0);
            APITools_SetIntValue(context, 8, (size_t)duration);
         }
         else {
            error = "too much audio is open";
         }
      }
   }
   catch(const std::bad_alloc&) {
      error = "not enough memory for the audio";
   }
   catch(const std::exception& e) {
      error = e.what();
   }

   if(!error.empty()) {
      audio_error(context, error);
   }
}

// context: [0]=out the features (a FloatArrayRef; Nil inside on failure), [1]=out error,
// [2]=the audio, [3]=the window's first sample at 16 kHz, [4]=mel bins
static void audio_features(VMContext& context) {
   APITOOLS_ARRAY_HOLDER(features_holder, 0, APITOOLS_FLOAT_ARRAY);
   features_holder[0] = 0;

   APITOOLS_ARG(audio_input::Audio, audio, AUDIO_KIND, 2);
   const int64_t first = (int64_t)APITools_GetIntValue(context, 3);
   const int64_t mels = (int64_t)APITools_GetIntValue(context, 4);
   APITOOLS_ARGS_OK;
   if(!audio) {
      audio_error(context, "the audio is not open");
      return;
   }
   if(first < 0) {
      audio_error(context, "the window starts at sample " + std::to_string(first) + ", before the audio");
      return;
   }

   std::string error;
   std::vector<float> features;
   try {
      APITools_Parked parked(context);
      // the count is held to an int on both sides of what make_mel_filters accepts
      const int bins = mels < 0 ? 0 : (mels > (int64_t)INT_MAX ? INT_MAX : (int)mels);
      audio_input::MelFilters filters;
      if(audio_input::make_mel_filters(bins, filters, error)) {
         audio_input::log_mel_window(audio->samples.data(), audio->samples.size(), (uint64_t)first, filters, features, error);
      }
   }
   catch(const std::bad_alloc&) {
      error = "not enough memory for the audio features";
   }
   catch(const std::exception& e) {
      error = e.what();
   }

   if(!error.empty()) {
      audio_error(context, error);
      return;
   }

   size_t* const output = APITools_MakeFloatArray(context, features.size());
   // the holder is read again: a collection while this thread was parked may have moved it
   size_t* const holder = APITools_GetValueHolder(context, 0, APITOOLS_FLOAT_ARRAY);
   if(!output || !holder) {
      audio_error(context, "no memory for the audio features");
      return;
   }
   double* const values = reinterpret_cast<double*>(output + ARRAY_HEADER_OFFSET);
   for(size_t i = 0; i < features.size(); ++i) {
      values[i] = features[i];
   }
   holder[0] = (size_t)output;
}

// context: [0]=the audio
static void audio_close(VMContext& context) {
   const size_t word = APITools_GetIntValue(context, 0);
   APITOOLS_ARGS_OK;
   APITools_CloseHandle(context, AUDIO_KIND, word);
}

#endif
