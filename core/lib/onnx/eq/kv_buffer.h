#pragma once

//
// The parts of a KV buffer written in place (token_generator.h) that need no ONNX Runtime:
// the memory with its guard bytes, the rule for what a graph may declare, and the attention
// mask of a run. They are here so that test/test_kv_buffer.cpp can run them with no model
// and no display adapter.
//

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// Zeroed bytes with guard bytes before and after them. A write outside the bytes is seen by
// whole(): the guards are then no longer what they were filled with.
struct GuardedBytes {
   static constexpr size_t GUARD = 64;
   static constexpr unsigned char GUARD_BYTE = 0xA5;

   unsigned char* memory = nullptr;   // GUARD bytes, the bytes, GUARD bytes
   size_t bytes = 0;

   GuardedBytes() = default;
   GuardedBytes(const GuardedBytes&) = delete;
   GuardedBytes& operator=(const GuardedBytes&) = delete;
   GuardedBytes(GuardedBytes&& other) noexcept : memory(other.memory), bytes(other.bytes) {
      other.memory = nullptr;
      other.bytes = 0;
   }
   GuardedBytes& operator=(GuardedBytes&& other) noexcept {
      if(this != &other) {
         std::free(memory);
         memory = other.memory;
         bytes = other.bytes;
         other.memory = nullptr;
         other.bytes = 0;
      }
      return *this;
   }
   ~GuardedBytes() {
      std::free(memory);
   }

   // false when there is no memory for them, or the count is not a size
   bool make(size_t count) {
      release();
      if(!count || count > SIZE_MAX - 2 * GUARD) {
         return false;
      }
      memory = (unsigned char*)std::calloc(count + 2 * GUARD, 1);
      if(!memory) {
         return false;
      }
      bytes = count;
      std::memset(memory, GUARD_BYTE, GUARD);
      std::memset(memory + GUARD + bytes, GUARD_BYTE, GUARD);
      return true;
   }

   void release() {
      std::free(memory);
      memory = nullptr;
      bytes = 0;
   }

   unsigned char* data() const {
      return memory + GUARD;
   }

   // true with no memory: there is then nothing that could have been written past
   bool whole() const {
      if(!memory) {
         return true;
      }
      for(size_t i = 0; i < GUARD; ++i) {
         if(memory[i] != GUARD_BYTE || memory[GUARD + bytes + i] != GUARD_BYTE) {
            return false;
         }
      }
      return true;
   }
};

// After a run: the first buffer whose guards are not whole, or -1. When there is one, every
// buffer is given up and the rows and the tokens cached are 0, so that the next sequence is
// given new buffers (keeps_shared_buffers) instead of failing on this damage again. A buffer
// is anything with guards_whole().
template<class Buffer>
static int64_t give_up_damaged(std::vector<Buffer>& buffers, int64_t& rows, int64_t& cached) {
   for(size_t k = 0; k < buffers.size(); ++k) {
      if(!buffers[k].guards_whole()) {
         buffers.clear();
         rows = 0;
         cached = 0;
         return (int64_t)k;
      }
   }
   return -1;
}

// Whether a sequence about to start keeps the buffers there are: of exactly the wanted rows
// where the graph fixes the length, else of at least that many.
static bool keeps_shared_buffers(bool none, bool fixed, int64_t rows, int64_t wanted) {
   return !none && (fixed ? rows == wanted : rows >= wanted);
}

// What a graph declares of the lengths a KV buffer written in place depends on. A length is
// 0 where the graph leaves it open; a dimension's name is the graph's own for an open one.
struct SharedKvShape {
   bool on_device = false;        // DirectML: the buffer cannot grow and the shapes have to be fixed
   int64_t kv_length = 0;         // past_key_values.*, dimension 2
   std::string kv_dimension;
   int64_t ids_length = 0;        // input_ids, dimension 1
   std::string ids_dimension;
   bool has_mask = false;
   int64_t mask_length = 0;       // attention_mask, dimension 1
   std::string mask_dimension;
   bool has_positions = false;
   int64_t positions_length = 0;  // position_ids, dimension 1
};

// the setting that fixes an open dimension, for a message
static std::string free_dimension_setting(const std::string& dimension, int64_t value) {
   const std::string number = value > 0 ? std::to_string(value) : std::string("<tokens>");
   if(dimension.empty()) {
      return "it has no name there, so a free_dimension.<name> setting cannot fix it";
   }
   return "open the session with free_dimension." + dimension + " set to " + number;
}

// Whether a graph with these lengths can be run with a KV buffer written in place: an empty
// result, with how it is run, or why not. On a device every length has to be fixed, the
// mask's at the KV buffer's: one that is open would be fed at the sequence's length, which
// is not what the session was compiled for, and the reason names the setting that fixes it.
static std::string check_shared_kv_shape(const SharedKvShape& shape, bool& one_token, bool& fixed_mask) {
   one_token = false;
   fixed_mask = false;
   if(shape.ids_length > 1) {
      return "the graph's 'input_ids' has a fixed length of " + std::to_string(shape.ids_length) +
         "; with a KV buffer written in place it is open or 1";
   }
   // what is fed has the length of input_ids: 1 where that is fixed, else any
   if(shape.has_positions && shape.positions_length > 0 && shape.positions_length != shape.ids_length) {
      return "the graph's 'position_ids' has a fixed length of " + std::to_string(shape.positions_length) +
         ", which is not its 'input_ids'";
   }
   if(shape.mask_length > 0 && shape.mask_length != shape.kv_length) {
      return "the graph's 'attention_mask' has a fixed length of " + std::to_string(shape.mask_length) +
         ", which is not its KV cache's";
   }
   if(shape.on_device) {
      const std::string lead = "on DirectML a KV buffer written in place needs a graph of fixed shapes, and this graph's ";
      if(shape.kv_length == 0) {
         return lead + "KV length is still open: " + free_dimension_setting(shape.kv_dimension, 0);
      }
      if(shape.ids_length == 0) {
         return lead + "'input_ids' length is still open: " + free_dimension_setting(shape.ids_dimension, 1);
      }
      if(shape.has_mask && shape.mask_length == 0) {
         return lead + "'attention_mask' length is still open: " +
            free_dimension_setting(shape.mask_dimension, shape.kv_length);
      }
   }
   one_token = shape.ids_length == 1;
   fixed_mask = shape.mask_length > 0;
   return std::string();
}

// The attention mask of a run after which the buffer holds `held` tokens: ones for them. Of
// the buffer's length, zeros after the ones, where the graph fixes the mask; else as long as
// the tokens held. False, and an empty mask, when the tokens do not fit the buffer's rows.
static bool fill_shared_mask(std::vector<int64_t>& mask, bool fixed_mask, int64_t rows, int64_t held) {
   mask.clear();
   if(held < 1 || rows < 1 || held > rows) {
      return false;
   }
   mask.assign((size_t)(fixed_mask ? rows : held), 0);
   std::fill(mask.begin(), mask.begin() + (size_t)held, 1);
   return true;
}
