/***************************************************************************
 * Unit test for ep_build.h: a build without CoreML refuses "coreml" instead
 * of opening the session on the CPU. Pure logic, no ONNX Runtime. Build+run:
 *   c++ -std=c++23 -Wall -Wextra test_ep_build.cpp -o t && ./t
 *
 * Copyright (c) 2027, Randy Hollines
 ***************************************************************************/

#include "../ep_build.h"

#include <cstdio>
#include <cstring>

static int failures = 0;
#define CHECK(cond, msg) do { if(!(cond)) { std::printf("FAIL: %s\n", msg); ++failures; } } while(0)

int main() {
   const char* refusal = ep_build_refusal("coreml", false);
   CHECK(refusal != nullptr, "a build without CoreML refuses coreml");
   CHECK(refusal && std::strstr(refusal, "no CoreML support"), "and says why");
   CHECK(ep_build_refusal("coreml", true) == nullptr, "a CoreML build takes it");

   const char* others[] = { "cpu", "cuda", "dml", "qnn", "vitisai", "tensorrt", "", "coremlx", "core" };
   for(const char* ep : others) {
      CHECK(ep_build_refusal(ep, false) == nullptr, "no other provider is the build's to refuse");
      CHECK(ep_build_refusal(ep, true) == nullptr, "in a CoreML build neither");
   }

   if(failures) {
      std::printf("%d check(s) failed\n", failures);
      return 1;
   }
   std::printf("ok\n");
   return 0;
}
