#pragma once

//
// What a build of this library cannot do, whatever the ONNX Runtime beside it offers.
//
// Most providers are appended at run time, by name, so a build opens a session on any the
// loaded ONNX Runtime carries. CoreML's is appended only by the code a CoreML build compiles
// (ONNX_EP_COREML): another build beside a runtime that offers CoreML passed the availability
// check, appended nothing, and ran the session on the CPU while the program, its settings and
// its logs named coreml.
//
// Pure logic, no ONNX Runtime: test/test_ep_build.cpp.
//

#include <string>

// Why a session on 'ep' (a normalized provider name) cannot be opened by this build, or
// nullptr when it can
inline const char* ep_build_refusal(const std::string& ep, bool built_for_coreml) {
   if(ep == "coreml" && !built_for_coreml) {
      return "this build of libobjk_onnx has no CoreML support: use a CoreML build, or ep=cpu";
   }
   return nullptr;
}
