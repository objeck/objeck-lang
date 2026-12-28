/***************************************************************************
 * Unit tests for kv_buffer.h: the guard bytes of a KV buffer written in
 * place, what a graph may declare for one (on DirectML every length fixed,
 * the mask's at the KV buffer's), and the attention mask of a run. Pure
 * logic, no ONNX Runtime, model or display adapter needed. Build+run:
 *   c++ -std=c++23 -Wall -Wextra test_kv_buffer.cpp -o t && ./t
 *
 * Copyright (c) 2026, Randy Hollines
 ***************************************************************************/

#include "../kv_buffer.h"

#include <cstdio>

static int failures = 0;
#define CHECK(cond, msg) do { if(!(cond)) { std::printf("FAIL: %s\n", msg); ++failures; } } while(0)

static bool has(const std::string& text, const char* part) {
   return text.find(part) != std::string::npos;
}

static void test_guards() {
   GuardedBytes bytes;
   CHECK(bytes.whole(), "no memory is whole");
   CHECK(!bytes.make(0), "no bytes are not made");
   CHECK(!bytes.make(SIZE_MAX - 8), "a count that is not a size is not made");
   CHECK(bytes.make(100), "100 bytes are made");
   CHECK(bytes.whole(), "and whole");
   bool zeroed = true;
   for(size_t i = 0; i < 100; ++i) {
      zeroed = zeroed && bytes.data()[i] == 0;
   }
   CHECK(zeroed, "and zero");

   std::memset(bytes.data(), 0xA5, 100);
   CHECK(bytes.whole(), "writing every byte, even the guard's value, leaves the guards whole");
   bytes.data()[100] = 0;
   CHECK(!bytes.whole(), "one byte past the end is seen");
   bytes.data()[100] = GuardedBytes::GUARD_BYTE;
   CHECK(bytes.whole(), "and only that");
   bytes.data()[-1] = 1;
   CHECK(!bytes.whole(), "one byte before the start is seen");
   bytes.data()[-1] = GuardedBytes::GUARD_BYTE;
   bytes.data()[100 + GuardedBytes::GUARD - 1] = 7;
   CHECK(!bytes.whole(), "the last guard byte is seen");

   // made again, the damage is gone: what a generator does after a guard fails
   CHECK(bytes.make(40) && bytes.whole() && bytes.bytes == 40, "made again, the guards are whole");
   bytes.data()[40] = 0;
   GuardedBytes moved(std::move(bytes));
   CHECK(!moved.whole() && bytes.whole() && bytes.memory == nullptr, "a move takes the memory, damage and all");
   moved.release();
   CHECK(moved.whole() && moved.bytes == 0, "released, there is nothing to be damaged");
}

// a generator's buffer, as far as recovery goes
struct TestBuffer {
   GuardedBytes guarded;
   bool guards_whole() const {
      return guarded.whole();
   }
};

// A run that wrote past a buffer: the buffers are given up, and the next sequence, which
// would have kept them, is given new ones. Kept, they would fail every run after.
static void test_recovery() {
   std::vector<TestBuffer> buffers(4);
   for(size_t k = 0; k < buffers.size(); ++k) {
      CHECK(buffers[k].guarded.make(64), "a buffer is made");
   }
   int64_t rows = 19;
   int64_t cached = 10;
   CHECK(give_up_damaged(buffers, rows, cached) == -1, "whole buffers are not given up");
   CHECK(buffers.size() == 4 && rows == 19 && cached == 10, "and nothing of them changes");
   CHECK(keeps_shared_buffers(buffers.empty(), false, rows, 19), "a next sequence that fits keeps them");

   buffers[2].guarded.data()[64] = 0;
   CHECK(give_up_damaged(buffers, rows, cached) == 2, "the buffer written past is named");
   CHECK(buffers.empty(), "every buffer is given up");
   CHECK(rows == 0 && cached == 0, "with the rows and the tokens cached");
   CHECK(!keeps_shared_buffers(buffers.empty(), false, rows, 19), "the next sequence is given new buffers");
   CHECK(!keeps_shared_buffers(buffers.empty(), true, rows, 24), "on a fixed length too");
   CHECK(give_up_damaged(buffers, rows, cached) == -1, "and no buffers are no damage");

   // what is kept at a start
   CHECK(keeps_shared_buffers(false, false, 64, 19) && !keeps_shared_buffers(false, false, 18, 19),
         "open: buffers of at least the rows wanted");
   CHECK(keeps_shared_buffers(false, true, 24, 24) && !keeps_shared_buffers(false, true, 48, 24),
         "fixed: buffers of exactly the rows wanted");
   CHECK(!keeps_shared_buffers(true, false, 64, 19), "none are not kept");
}

// a graph as onnxruntime-genai's builder writes it, after the session's overrides
static SharedKvShape fixed_shape(bool on_device) {
   SharedKvShape shape;
   shape.on_device = on_device;
   shape.kv_length = 4096;
   shape.ids_length = 1;
   shape.has_mask = true;
   shape.mask_length = 4096;
   shape.has_positions = true;
   shape.positions_length = 1;
   return shape;
}

static void test_shapes() {
   bool one = false;
   bool fixed = false;

   SharedKvShape shape = fixed_shape(true);
   CHECK(check_shared_kv_shape(shape, one, fixed).empty() && one && fixed, "fixed shapes are run on DirectML, a token a run");
   shape = fixed_shape(false);
   CHECK(check_shared_kv_shape(shape, one, fixed).empty() && one && fixed, "and on the CPU");

   // open shapes: the CPU only
   SharedKvShape open;
   open.has_mask = true;
   open.has_positions = true;
   open.kv_dimension = "past_sequence_length";
   CHECK(check_shared_kv_shape(open, one, fixed).empty() && !one && !fixed, "open shapes are run on the CPU");
   open.on_device = true;
   std::string error = check_shared_kv_shape(open, one, fixed);
   CHECK(has(error, "KV length is still open") && has(error, "free_dimension.past_sequence_length"),
         "on DirectML an open KV length is refused, with the setting");
   CHECK(!has(error, "kv_share_buffer"), "and nothing says to turn the buffer off there");
   CHECK(!one && !fixed, "a refusal runs nothing");

   // DirectML: a mask whose dimension has another name stays open when the rest is fixed
   shape = fixed_shape(true);
   shape.mask_length = 0;
   shape.mask_dimension = "mask_length";
   error = check_shared_kv_shape(shape, one, fixed);
   CHECK(has(error, "'attention_mask' length is still open") && has(error, "free_dimension.mask_length set to 4096"),
         "on DirectML an open mask is refused, with the setting and the KV length");
   CHECK(!has(error, "kv_share_buffer"), "and nothing says to turn the buffer off");
   shape.on_device = false;
   CHECK(check_shared_kv_shape(shape, one, fixed).empty() && one && !fixed, "the CPU takes it: the mask is as long as the sequence");
   shape.on_device = true;
   shape.mask_dimension.clear();
   CHECK(has(check_shared_kv_shape(shape, one, fixed), "no name"), "a mask dimension with no name says so");
   shape.has_mask = false;
   CHECK(check_shared_kv_shape(shape, one, fixed).empty(), "a graph with no mask has none to fix");

   shape = fixed_shape(true);
   shape.ids_length = 0;
   shape.ids_dimension = "tokens";
   shape.positions_length = 0;
   error = check_shared_kv_shape(shape, one, fixed);
   CHECK(has(error, "'input_ids' length is still open") && has(error, "free_dimension.tokens set to 1"),
         "on DirectML open input_ids are refused, with the setting");
   shape.on_device = false;
   CHECK(check_shared_kv_shape(shape, one, fixed).empty() && !one && fixed, "the CPU runs a fixed buffer with a prompt in one run");

   // the mask and the KV buffer have one length
   shape = fixed_shape(false);
   shape.mask_length = 4097;
   CHECK(has(check_shared_kv_shape(shape, one, fixed), "attention_mask"), "a mask longer than the buffer is refused");
   shape.mask_length = 4095;
   CHECK(has(check_shared_kv_shape(shape, one, fixed), "attention_mask"), "and one shorter");
   shape.kv_length = 0;
   shape.mask_length = 64;
   CHECK(has(check_shared_kv_shape(shape, one, fixed), "attention_mask"), "and a fixed mask on an open buffer");

   // input_ids and position_ids
   shape = fixed_shape(false);
   shape.ids_length = 2;
   CHECK(has(check_shared_kv_shape(shape, one, fixed), "input_ids"), "input_ids fixed at 2 are refused");
   shape = fixed_shape(false);
   shape.positions_length = 0;
   CHECK(check_shared_kv_shape(shape, one, fixed).empty() && one, "open position_ids beside input_ids of 1 are fed 1");
   shape.positions_length = 2;
   CHECK(has(check_shared_kv_shape(shape, one, fixed), "position_ids"), "position_ids fixed at 2 are refused");
   shape.ids_length = 0;
   shape.positions_length = 1;
   CHECK(has(check_shared_kv_shape(shape, one, fixed), "position_ids"), "position_ids of 1 beside open input_ids are refused");
   shape.has_positions = false;
   shape.positions_length = 0;
   shape.ids_length = 1;
   CHECK(check_shared_kv_shape(shape, one, fixed).empty() && one, "a graph with no position_ids has none to check");
}

static void test_masks() {
   std::vector<int64_t> mask;

   // fixed: the buffer's length, ones for the tokens held, zeros after
   CHECK(fill_shared_mask(mask, true, 8, 3), "3 tokens of 8");
   CHECK(mask == std::vector<int64_t>({ 1, 1, 1, 0, 0, 0, 0, 0 }), "ones for the tokens held, then zeros, 8 long");
   CHECK(fill_shared_mask(mask, true, 8, 1) && mask == std::vector<int64_t>({ 1, 0, 0, 0, 0, 0, 0, 0 }), "the first token");
   CHECK(fill_shared_mask(mask, true, 8, 8) && mask == std::vector<int64_t>(8, 1), "the buffer's last token: all ones");
   CHECK(!fill_shared_mask(mask, true, 8, 9) && mask.empty(), "one token past the buffer has no mask");
   CHECK(fill_shared_mask(mask, true, 4096, 4096) && mask.size() == 4096 && mask.front() == 1 && mask.back() == 1,
         "4096 of 4096");
   CHECK(fill_shared_mask(mask, true, 4096, 17) && mask.size() == 4096 && mask[16] == 1 && mask[17] == 0,
         "17 of 4096 is 4096 long");

   // open: as long as the tokens held
   CHECK(fill_shared_mask(mask, false, 8, 3) && mask == std::vector<int64_t>(3, 1), "an open mask is the tokens held");
   CHECK(fill_shared_mask(mask, false, 8, 8) && mask == std::vector<int64_t>(8, 1), "to the buffer's last");
   CHECK(!fill_shared_mask(mask, false, 8, 9) && mask.empty(), "and no further");
   CHECK(!fill_shared_mask(mask, false, 8, 0) && !fill_shared_mask(mask, true, 0, 0) && !fill_shared_mask(mask, true, 8, -1),
         "no tokens and no rows have no mask");
}

int main() {
   test_guards();
   test_recovery();
   test_shapes();
   test_masks();
   if(failures) {
      std::printf("%d failed\n", failures);
      return 1;
   }
   std::printf("kv_buffer: all tests passed\n");
   return 0;
}
