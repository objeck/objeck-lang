// A small native library for Objeck, built as libobjk_example. example.obs is its
// Objeck side, README.md has the build commands, and docs/native_interface.md has
// the rules. run_vm_flag_tests.py builds and runs both, on every platform in CI.
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include "../../../core/vm/lib_api.h"
#include "../../../core/shared/version.h"

#define EXPORT extern "C" OBJK_LIB_ABI_EXPORT

// load_lib and unload_lib are required: the VM ends the program if one is missing
EXPORT void load_lib(VMContext&) {}
EXPORT void unload_lib() {}
// optional: makes a VM of another Objeck version refuse the library with a message
OBJK_DECLARE_LIB_ABI(VER_NUM)

// args[] is the program's Base[]; by convention args[0] receives the result.

// args: [0] FloatArrayRef (result), [1] FloatArrayRef, [2] FloatRef
EXPORT void example_scale(VMContext& context) {
  APITOOLS_ARRAY_HOLDER(result, 0, APITOOLS_FLOAT_ARRAY);
  APITOOLS_ARRAY(values, 1, APITOOLS_FLOAT_ARRAY);        // nullptr for Nil
  const double factor = APITools_GetFloatValue(context, 2);
  APITOOLS_ARGS_OK;                                       // leave if an argument was refused

  const size_t size = APITools_GetArraySize(values);      // 0 for Nil
  size_t* scaled = APITools_MakeFloatArray(context, size);
  const double* from = (const double*)APITools_GetArray(values);
  double* to = (double*)APITools_GetArray(scaled);
  for(size_t i = 0; i < size; ++i) {
    to[i] = from[i] * factor;
  }
  result[0] = (size_t)scaled;
}

// args: [0] IntArrayRef (result), [1] IntArrayRef
EXPORT void example_increment(VMContext& context) {
  APITOOLS_ARRAY_HOLDER(result, 0, APITOOLS_INT_ARRAY);
  APITOOLS_ARRAY(values, 1, APITOOLS_INT_ARRAY);
  APITOOLS_ARGS_OK;

  const size_t size = APITools_GetArraySize(values);
  size_t* next = APITools_MakeIntArray(context, size);
  for(size_t i = 0; i < size; ++i) {                      // an Int is 64 bits everywhere
    APITools_SetIntArrayElement(next, i, APITools_GetIntArrayElement(values, i) + 1);
  }
  result[0] = (size_t)next;
}

// args: [0] String (result, left Nil on failure), [1] String, [2] IntRef
EXPORT void example_repeat(VMContext& context) {
  const wchar_t* text = APITools_GetText(context, 1);     // Nil is an error too
  const long long count = (long long)APITools_GetIntValue(context, 2);
  APITOOLS_ARGS_OK;

  // no exception may leave an exported function: NATIVE_GUARD keeps its message
  NATIVE_GUARD(context, {
    if(count < 0 || count > 1000) {
      throw std::invalid_argument("count is not 0 to 1000");
    }
    std::wstring repeated;
    for(long long i = 0; i < count; ++i) {
      repeated += text;
    }
    APITools_SetStringValue(context, 0, repeated);
  });
}

// args: [0] String (result): why the last guarded call on this thread failed
EXPORT void example_last_error(VMContext& context) {
  APITools_SetStringValue(context, 0, APITools_GetLastError());
}

// A native resource. The program gets a handle for it, never its address.
struct Tally {
  std::mutex lock;          // Objeck threads call in at the same time
  double total = 0.0;
};
static constexpr HandleTable::Kind TALLY = HandleKind("example.tally");

static void free_tally(size_t native) {
  delete (Tally*)native;
}

// args: [0] IntRef (result): the handle, 0 if there is no memory
EXPORT void example_tally_open(VMContext& context) {
  APITools_SetIntValue(context, 0, APITools_OpenHandle(TALLY, new(std::nothrow) Tally, free_tally));
}

// args: [0] FloatRef (result): the new total, [1] IntRef: the handle, [2] FloatRef
EXPORT void example_tally_add(VMContext& context) {
  APITOOLS_ARG_REQUIRED(Tally, tally, TALLY, 1);          // look the handle up first
  const double value = APITools_GetFloatValue(context, 2);
  APITOOLS_ARGS_OK;

  const std::lock_guard<std::mutex> guard(tally->lock);
  tally->total += value;
  APITools_SetFloatValue(context, 0, tally->total);
}

// args: [0] IntRef: the handle. 0 does nothing.
EXPORT void example_tally_close(VMContext& context) {
  APITools_CloseHandle(context, TALLY, APITools_GetIntValue(context, 0));
}
