// PcmToMp3 when LAME fails after it has handed out part of the stream: the result
// has to be Nil, not that part. No input brings these failures about, so the LAME
// calls are redirected here, around the real lame.cpp; the library has no code
// for this. Run by ci-build.yml, or by hand from the repository root:
//
//   g++ -std=c++23 -O2 core/lib/lame/test/test_lame_failures.cpp -o lame_test -lmp3lame && ./lame_test
//
// Exits non-zero if a failed encoding returns data.
#include <cstdio>
#include <cstdlib>

#include <lame/lame.h>

enum Fault { NONE, ENCODE, FLUSH, NO_TAG, LARGE_TAG };

static Fault fault = NONE;
static int encode_calls = 0;
static size_t handed_out = 0;    // MP3 bytes LAME has returned
static size_t before_fault = 0;  // and how many of them when the fault came

static int Encoded(int bytes) {
  if(bytes > 0) {
    handed_out += bytes;
  }
  return bytes;
}

static int FaultyEncode(lame_t context, const short* left, const short* right, int samples, unsigned char* buffer, int size) {
  if(fault == ENCODE && ++encode_calls == 3) {
    before_fault = handed_out;
    return -4;
  }
  return Encoded(lame_encode_buffer(context, left, right, samples, buffer, size));
}

static int FaultyEncodeInterleaved(lame_t context, short* pcm, int samples, unsigned char* buffer, int size) {
  if(fault == ENCODE && ++encode_calls == 3) {
    before_fault = handed_out;
    return -4;
  }
  return Encoded(lame_encode_buffer_interleaved(context, pcm, samples, buffer, size));
}

static int FaultyFlush(lame_t context, unsigned char* buffer, int size) {
  if(fault == FLUSH) {
    before_fault = handed_out;
    return -1;
  }
  return lame_encode_flush(context, buffer, size);
}

static size_t FaultyTag(const lame_t context, unsigned char* buffer, size_t size) {
  if(fault == NO_TAG || fault == LARGE_TAG) {
    before_fault = handed_out;
    return fault == NO_TAG ? 0 : size + 1;
  }
  return lame_get_lametag_frame(context, buffer, size);
}

#define lame_encode_buffer FaultyEncode
#define lame_encode_buffer_interleaved FaultyEncodeInterleaved
#define lame_encode_flush FaultyFlush
#define lame_get_lametag_frame FaultyTag
#include "../lame.cpp"

// what the VM would hand out for the result
static size_t* result_block = nullptr;

static size_t* Allocate(const size_t size, const instructions::MemoryType, size_t*, size_t, bool) {
  result_block = static_cast<size_t*>(calloc(size, sizeof(size_t)));
  return result_block;
}

// one second at 24000 Hz through the entry point; the size of the MP3, and whether it was Nil,
// which an empty array is not
static size_t Encode(int channels, bool& nil) {
  const size_t bytes = 24000 * sizeof(short) * channels;
  size_t* input = static_cast<size_t*>(calloc(1, 3 * sizeof(size_t) + bytes));
  input[0] = input[2] = bytes;
  input[1] = 1;
  short* samples = reinterpret_cast<short*>(input + 3);
  unsigned int seed = 7;
  for(size_t i = 0; i < bytes / sizeof(short); ++i) {
    seed = seed * 1103515245u + 12345u;
    samples[i] = static_cast<short>(seed >> 16);
  }

  size_t output_holder = 0;
  size_t input_holder = reinterpret_cast<size_t>(input);
  size_t rate_holder = 24000;
  size_t channel_holder = channels;
  size_t arguments[] = { 4, 1, 4, reinterpret_cast<size_t>(&output_holder), reinterpret_cast<size_t>(&input_holder),
                         reinterpret_cast<size_t>(&rate_holder), reinterpret_cast<size_t>(&channel_holder) };

  size_t stack_pos = 0;
  VMContext context = {};
  context.data_array = arguments;
  context.stack_pos = &stack_pos;
  context.alloc_managed_array = Allocate;
  lame_encode_pcm(context);

  nil = !output_holder;
  const size_t size = output_holder ? reinterpret_cast<size_t*>(output_holder)[0] : 0;
  free(input);
  free(result_block);
  result_block = nullptr;

  return size;
}

int main() {
  const char* names[] = { "no fault", "an encode call fails", "the flush fails", "there is no VBR tag",
                          "the VBR tag is larger than the buffer" };
  int failures = 0;
  for(int channels = 1; channels <= 2; ++channels) {
    for(int i = NONE; i <= LARGE_TAG; ++i) {
      fault = static_cast<Fault>(i);
      encode_calls = 0;
      handed_out = before_fault = 0;
      bool nil = false;
      const size_t size = Encode(channels, nil);
      // a fault has to come after output, or it shows nothing about a partial stream
      const bool ok = fault == NONE ? !nil && size > 0 : nil && before_fault > 0;
      printf("%s: %d channel(s), %s: %zu bytes of MP3, %zu handed out before the fault\n",
             ok ? "PASS" : "FAIL", channels, names[i], size, before_fault);
      if(!ok) {
        ++failures;
      }
    }
  }

  return failures ? 1 : 0;
}
