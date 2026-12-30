/***************************************************************************
 * A native library that calls back into Objeck, for run_vm_flag_tests.py
 * (section 18). Built there with the platform's C++ compiler as
 * libobjk_callback_test; never shipped.
 *
 * No library in the repository calls back into Objeck, so nothing else
 * exercises APITools_CallMethod from a native library. callback_bounce calls
 * the Objeck function VmNativeCallbackDepth:Bounce:i, with the depth plus one,
 * and Bounce calls callback_bounce again, so with no limit on the Objeck side
 * the two recurse through the native boundary until the VM stops them. It must
 * stop them at its call-stack limit with a clean error, as it stops a
 * recursion that never leaves Objeck.
 ***************************************************************************/

#include "../../../core/vm/lib_api.h"

// run_vm_flag_tests.py section 49: a library that ends the process while the process is
// taking it down, as a driver's runtime may, with status 0. This object's destructor runs
// during that teardown -- on Windows when the DLL is unloaded, on POSIX inside exit() --
// both before the C runtime writes out what is still buffered
namespace {
  struct EndInTeardown {
    bool armed = false;

    ~EndInTeardown() {
      if(armed) {
#ifdef _WIN32
        TerminateProcess(GetCurrentProcess(), 0);
#else
        _exit(0);
#endif
      }
    }
  };
  EndInTeardown end_in_teardown;
}

extern "C" {
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void load_lib(VMContext& context) {
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void callback_end_in_teardown(VMContext& context) {
    end_in_teardown.armed = true;
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void unload_lib() {
  }

  // args[0]: an IntRef holding the depth so far; holds Bounce's result after
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void callback_bounce(VMContext& context) {
    const size_t depth = APITools_GetIntValue(context, 0);
    // the callee's one parameter goes on the operand stack, as for any call
    context.op_stack[(*context.stack_pos)++] = depth + 1;
    APITools_CallMethod(context, nullptr, L"VmNativeCallbackDepth:Bounce:i,");
    // Bounce returns an Int, left on the operand stack
    const size_t result = context.op_stack[--(*context.stack_pos)];
    APITools_SetIntValue(context, 0, result);
  }

#ifdef OBJK_TEST_ABI_VERSION
  // run_vm_flag_tests.py section 20 builds this file again with the ABI a library
  // declares set to a chosen value, to check the VM's refusal of a mismatch
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void objk_lib_abi(size_t* abi_version, int* toolchain_version) {
    *abi_version = OBJK_TEST_ABI_VERSION;
    *toolchain_version = OBJK_TEST_TOOLCHAIN;
  }
#endif

  // args[0]: an IntRef set to the VMContext version the VM reports; args[1]: an
  // IntRef set to 1 when the VM's struct_size covers every field this header
  // knows, else 0. A VM that forgets to set either reads as 0 here.
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void callback_abi(VMContext& context) {
    APITools_SetIntValue(context, 0, APITools_GetAbiVersion(context));
    APITools_SetIntValue(context, 1, APITools_HasField(context, sizeof(VMContext)) ? 1 : 0);
  }

  // args[0]: an IntRef that receives what was read; args[1]: an IntRef, which helper to use;
  // args[2]: the argument under test. A helper that writes stores 7 (true for a Bool).
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void callback_argument(VMContext& context) {
    size_t value = 0;
    switch(APITools_GetIntValue(context, 1)) {
    case 0: value = APITools_GetIntValue(context, 2); break;
    case 1: value = (size_t)APITools_GetFloatValue(context, 2); break;
    case 2: value = APITools_GetBoolValue(context, 2) ? 1 : 0; break;
    case 3: value = (size_t)APITools_GetCharValue(context, 2); break;
    case 4: value = APITools_GetByteValue(context, 2); break;
    case 5: value = wcslen(APITools_GetStringValue(context, 2)); break;
    case 6: value = APITools_GetArraySize(APITools_GetArrayOf(context, 2, APITOOLS_INT_ARRAY)); break;
    case 7: value = APITools_GetArraySize(APITools_GetArrayOf(context, 2, APITOOLS_FLOAT_ARRAY)); break;
    case 8: value = APITools_GetArraySize(APITools_GetArrayOf(context, 2, APITOOLS_BOOL_ARRAY)); break;
    case 9: value = APITools_GetArraySize(APITools_GetArrayOf(context, 2, APITOOLS_CHAR_ARRAY)); break;
    case 10: value = APITools_GetArraySize(APITools_GetArrayOf(context, 2, APITOOLS_BYTE_ARRAY)); break;
    case 11: value = APITools_GetStringsValues(context, 2).size(); break;
    case 12: value = APITools_GetArraySize(APITools_GetArrayOf(context, 2, APITOOLS_ANY_ARRAY)); break;
    case 13: { APITOOLS_OBJECT(object, 2, L"Thing"); value = object ? object[0] : 100; break; }
    case 14: { APITOOLS_OBJECT_REQUIRED(object, 2, L"Thing"); value = object[0]; break; }
    case 15: APITools_SetIntValue(context, 2, 7); value = 1; break;
    case 16: APITools_SetFloatValue(context, 2, 7.0); value = 1; break;
    case 17: APITools_SetBoolValue(context, 2, true); value = 1; break;
    case 18: APITools_SetCharValue(context, 2, L'7'); value = 1; break;
    case 19: APITools_SetByteValue(context, 2, 7); value = 1; break;
    }
    APITools_SetIntValue(context, 0, value);
  }
}
