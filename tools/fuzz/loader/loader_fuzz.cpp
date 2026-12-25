/***************************************************************************
 * libFuzzer target for the VM's bytecode loader (Loader::Load).
 *
 * Two targets are built from this file (tools/fuzz/loader/build.sh):
 *
 *   loader_fuzz       the input is a decompressed program image, the bytes
 *                     Loader::Load reads after the file layer has inflated it.
 *                     This is where the mutations do their work.
 *   loader_file_fuzz  (LOADER_FUZZ_FILE) the input is an .obe file as written
 *                     by obc: [uncompressed size:4][zlib] or raw zlib. It
 *                     covers the file layer (Loader::DecodeImage) and then
 *                     loads whatever decodes.
 *
 * A refused input is a clean result: Load returns false with its message. A
 * method signature the VM cannot parse throws std::runtime_error from
 * StackMethod's constructor, which obr reports as a load error; that is clean
 * too. Anything else -- a sanitizer report, a leak, a signal, a timeout, an
 * out-of-memory -- is a finding.
 ***************************************************************************/

#include "../../../core/vm/loader.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <vector>

// what the last image came to, for LOADER_CHECK
static std::wstring outcome;

extern "C" int LLVMFuzzerInitialize(int*, char***)
{
  // Nothing the loader does should print; silenced in case a debug path does.
  // Fuzzer and sanitizer reports go through stdio, not these streams.
  std::wcerr.setstate(std::ios::badbit);
  std::wcout.setstate(std::ios::badbit);
  return 0;
}

static void LoadImage(const char* image, size_t size)
{
  // two program arguments, so the argument strings are exercised as well
  std::vector<std::wstring> args = { L"first", L"second" };
  Loader* loader = new Loader(image, size, args);
  outcome.clear();
  try {
    if(!loader->Load()) {
      outcome = loader->GetError();
      if(outcome.empty()) {
        __builtin_trap();  // a refusal must say why
      }
    }
  }
  catch(const std::runtime_error&) {
    outcome = L"a method signature that cannot be parsed";
  }
  delete loader;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
#ifdef LOADER_FUZZ_FILE
  size_t image_size = 0;
  char* image = Loader::DecodeImage(reinterpret_cast<const char*>(data), size, image_size);
  if(image) {
    LoadImage(image, image_size);
    free(image);
  }
#else
  LoadImage(reinterpret_cast<const char*>(data), size);
#endif
  return 0;
}

#ifdef LOADER_CHECK
// loader_check <file.obe>: 'accepted', or 'refused' and why. No fuzzer: any compiler with the
// sanitizers builds it (build.sh --check). obe_campaign.py --checker runs it on each mutant.
int main(int argc, char** argv)
{
  if(argc != 2) {
    fprintf(stderr, "usage: loader_check <file.obe>\n");
    return 2;
  }
  LLVMFuzzerInitialize(nullptr, nullptr);
  std::vector<uint8_t> data;
  if(ReadWholeFile(BytesToUnicode(argv[1]), data)) {
    fprintf(stderr, "cannot read %s\n", argv[1]);
    return 2;
  }
  outcome = L"not a compressed image";
  LLVMFuzzerTestOneInput(data.data(), data.size());
  const std::string text = UnicodeToBytes(outcome);
  printf("%s %s\n", outcome.empty() ? "accepted" : "refused", text.c_str());
  return 0;
}
#endif
