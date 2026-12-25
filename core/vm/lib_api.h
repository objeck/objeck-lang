/***************************************************************************
 * Objeck API routines for C++ shared library extensions
 *
 * Copyright (c) 2025, Randy Hollines
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 * - Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 * - Redistributions in binary form must reproduce the above copyright
 * notice, this list of conditions and the following disclaimer in
 * the documentation and/or other materials provided with the distribution.
 * - Neither the name of the Objeck Team nor the names of its
 * contributors may be used to endorse or promote products derived
 * from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED
 * TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 *  PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
 * LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
 * NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 ***************************************************************************/

#pragma once

#include "common.h"
#include <exception>
#include <string>

// pre-header offset for Objeck arrays
#define ARRAY_HEADER_OFFSET 3

// function declaration for native C++ callbacks
typedef void(*APITools_MethodCallByName_Ptr) (size_t* op_stack, size_t* stack_pos, size_t* instance, const wchar_t* cls_name, const wchar_t* mthd_name);
typedef void(*APITools_MethodCallById_Ptr) (size_t* op_stack, size_t* stack_pos, size_t* instance, const int cls_id, const int mthd_id);
typedef size_t* (*APITools_AllocateObject_Ptr) (const wchar_t*, size_t* op_stack, size_t stack_pos, bool collect);
typedef size_t* (*APITools_AllocateArray_Ptr) (const size_t size, const instructions::MemoryType type, size_t* op_stack, size_t stack_pos, bool collect);
// The generational write barrier. A library never needs this for an object it
// ALLOCATED -- AllocateObjectNative puts those straight in the old generation,
// where nothing moves them. It is needed when a library stores an object it
// RECEIVED (an argument, an element of a received array, or a callback's result),
// because that object may be young: a minor GC then moves it and repairs only
// references inside containers the barrier recorded (#864).
typedef void(*APITools_WriteBarrier_Ptr) (size_t* target_obj);
// Parks and unparks the calling thread for the garbage collector (see
// APITools_Parked below).
typedef void(*APITools_Blocking_Ptr) ();
typedef void(*APITools_InvalidHandle_Ptr) ();
// Whether 'object' is of the class an argument has to be of (see APITools_CheckArgument)
typedef bool(*APITools_CheckArgument_Ptr) (const size_t* object, size_t kind, const wchar_t* cls_name, size_t index);
// Set in VMContext::blocking_abi by a VM that provides begin_blocking and
// end_blocking ("OBJKPARK").
#define APITOOLS_BLOCKING_ABI ((size_t)0x4B5241504B4A424FULL)
// VMContext::abi_version is APITOOLS_ABI_TAG | <version>: the high half is the
// tag ("OBJK"), the low half the version number. The tag is what tells a
// library the field is really there (see APITools_GetAbiVersion).
#define APITOOLS_ABI_TAG ((size_t)0x4B4A424F00000000ULL)
#define APITOOLS_ABI_TAG_MASK ((size_t)0xFFFFFFFF00000000ULL)
// The version of VMContext this header describes. Bump it, and append the
// field, in the same change; never reuse or reorder a slot.
//   1: abi_version and struct_size (every field above them is present too)
//   2: invalid_handle
//   3: check_argument
#define APITOOLS_ABI_VERSION ((size_t)3)

//
// Optional ABI declaration. A library may export
//
//   extern "C" void objk_lib_abi(size_t* abi_version, int* toolchain_version);
//
// to say which VMContext version (APITOOLS_ABI_VERSION) and which toolchain
// (VER_NUM from shared/version.h) it was built against. The VM calls it right
// after loading the library, before load_lib, and refuses the library with a
// message naming both sides when it needs a newer VMContext than the VM provides
// or comes from another toolchain version. A library that does not export it
// loads as before. OBJK_DECLARE_LIB_ABI(VER_NUM) writes the export; put it once
// at file scope in a library that includes version.h.
//
#ifdef _WIN32
#define OBJK_LIB_ABI_EXPORT __declspec(dllexport)
#else
#define OBJK_LIB_ABI_EXPORT __attribute__((visibility("default")))
#endif
#define OBJK_DECLARE_LIB_ABI(toolchain) \
  extern "C" OBJK_LIB_ABI_EXPORT void objk_lib_abi(size_t* abi_version, int* toolchain_version) { \
    *abi_version = APITOOLS_ABI_VERSION; \
    *toolchain_version = (toolchain); \
  }

//
// API calling context
//
struct VMContext {
  // calling date
  size_t* data_array;
  // stack references
  size_t* op_stack;
  size_t* stack_pos;
  // managed allocation routines
  APITools_AllocateArray_Ptr alloc_managed_array;
  APITools_AllocateObject_Ptr alloc_managed_obj;
  // method call routines
  APITools_MethodCallByName_Ptr call_method_by_name;
  APITools_MethodCallById_Ptr call_method_by_id;
  // generational write barrier -- APPEND new fields here, never in the middle:
  // a library compiled against an older header reads the fields above at the
  // same offsets, so it keeps working against a newer VM without a rebuild
  APITools_WriteBarrier_Ptr write_barrier;
  // parking for blocking calls -- appended, as above; use APITools_Parked.
  // blocking_abi is APITOOLS_BLOCKING_ABI when the two pointers are set. A VM
  // built before these fields existed passes a shorter struct, so for it these
  // words are whatever lies beyond on its stack; the marker is what tells a
  // library not to call through them.
  size_t blocking_abi;
  APITools_Blocking_Ptr begin_blocking;
  APITools_Blocking_Ptr end_blocking;
  // ABI identification -- appended, as above. abi_version is APITOOLS_ABI_TAG |
  // APITOOLS_ABI_VERSION as the VM was built; struct_size is sizeof(VMContext)
  // as the VM was built, so a field appended after these is present exactly
  // when its offset plus size is within struct_size (APITools_HasField). A VM
  // built before these existed passes a struct that ends at end_blocking, so
  // read them only through APITools_GetAbiVersion/APITools_HasField, which
  // check the tags first.
  size_t abi_version;
  size_t struct_size;
  // Reports that the calling function was given a word that is not a handle of
  // the kind it asked for: the program gets a runtime error when the function
  // returns. Use APITools_InvalidHandle, which checks that the VM has the field.
  APITools_InvalidHandle_Ptr invalid_handle;
  // Asks the class of an argument. Use the helpers below, which check that the VM
  // has the field.
  APITools_CheckArgument_Ptr check_argument;
};

//
// The VMContext version the calling VM was built with, or 0 for a VM that
// predates the field. 0 says nothing about the fields before abi_version:
// parking is still known from blocking_abi.
//
// A VM that predates parking passes a struct that ends at write_barrier, and
// one that predates versioning a struct that ends at end_blocking; for either,
// the words read here are whatever lies beyond on its stack. Versioning was
// added after parking, so blocking_abi is checked first, and then the tag in
// the high half of abi_version, the same way APITools_Parked trusts its marker.
//
inline size_t APITools_GetAbiVersion(const VMContext& context) {
  if(context.blocking_abi != APITOOLS_BLOCKING_ABI) {
    return 0;
  }

  if((context.abi_version & APITOOLS_ABI_TAG_MASK) != APITOOLS_ABI_TAG) {
    return 0;
  }

  return context.abi_version & ~APITOOLS_ABI_TAG_MASK;
}

//
// Whether the calling VM's VMContext includes the field that ends at
// 'field_end' bytes (offsetof(VMContext, f) + sizeof(f)), for fields appended
// after struct_size. Fields at or before struct_size are covered by
// APITools_GetAbiVersion() >= 1.
//
inline bool APITools_HasField(const VMContext& context, size_t field_end) {
  return APITools_GetAbiVersion(context) >= 1 && field_end <= context.struct_size;
}

//
// Parks the calling thread for the lifetime of the object, so a blocking call
// -- a database round trip, waiting for an event, a camera frame, a long
// inference -- does not hold up every garbage collection in the process. The
// collector is stop-the-world: it waits until every VM thread is parked, and a
// thread inside a native call is not, unless it says so.
//
//   {
//     APITools_Parked parked(context);
//     status = SQLExecute(stmt);
//   }
//
// While parked, a collection can run and move young objects, so inside the
// scope do not touch anything the VM manages: no APITools_Get*/Set* call, no
// allocation, no method call, and no object reference read before it. Read the
// arguments into C values first and set results after. Arrays are allocated in
// the old generation and never move, so a pointer into an argument array's
// data stays valid; an array the caller still references stays alive.
//
// Against a VM that predates parking, this does nothing: the call runs
// unparked, as it always did.
//
class APITools_Parked {
  VMContext& context;
  bool parked;

 public:
  explicit APITools_Parked(VMContext& c) : context(c) {
    parked = context.blocking_abi == APITOOLS_BLOCKING_ABI &&
             context.begin_blocking && context.end_blocking;
    if(parked) {
      context.begin_blocking();
    }
  }

  ~APITools_Parked() {
    if(parked) {
      context.end_blocking();
    }
  }

  APITools_Parked(const APITools_Parked&) = delete;
  APITools_Parked& operator=(const APITools_Parked&) = delete;
};

//
// Handles
//
// A library's own things -- a window, a session, a statement -- cross into a
// program as an Int, which the program keeps in an object and passes back. Do not
// pass the address: an image can put any number in an Int, and a program can keep
// one it has freed, and either is then used as an address. Pass a handle
// (shared/handle_table.h) and look it up:
//
//   static constexpr HandleTable::Kind WINDOW = HandleKind("mylib.window");
//
//   APITools_SetIntValue(context, 0, APITools_OpenHandle(WINDOW, window, delete_window));
//
//   APITOOLS_ARG(Window, window, WINDOW, 1);   // Window* const window, from argument 1
//
//   APITools_CloseHandle(context, WINDOW, APITools_GetIntValue(context, 0));
//
// APITOOLS_ARG leaves the function if the argument is no such handle, and the program
// gets a runtime error; the pointer is nullptr for 0, which a program passes for "none".
// What it points to is not deleted before the function returns, whoever closes the
// handle meanwhile. (The table is this library's own: see handle_table.h.)
//
inline void APITools_InvalidHandle(VMContext& context) {
  if(APITools_HasField(context, offsetof(VMContext, invalid_handle) + sizeof(context.invalid_handle)) && context.invalid_handle) {
    context.invalid_handle();
  }
}

template<typename T>
class APITools_Handle {
  size_t handle;
  size_t native;
  bool found;
  bool invalid;

 public:
  APITools_Handle(VMContext& context, HandleTable::Kind kind, size_t word) : handle(word), native(0), found(false), invalid(false) {
    if(!HandleSlot::NotOpen(word)) {
      found = HandleTable::Enter(kind, word, native);
      if(!found) {
        invalid = true;
        APITools_InvalidHandle(context);
      }
    }
  }

  ~APITools_Handle() {
    if(found) {
      HandleTable::Leave(handle);
    }
  }

  APITools_Handle(const APITools_Handle&) = delete;
  APITools_Handle& operator=(const APITools_Handle&) = delete;

  bool Invalid() const { return invalid; }
  T* Get() const { return (T*)native; }
};

#define APITOOLS_WORD(type, name, kind, word) \
  APITools_Handle<type> name##_handle(context, kind, word); \
  if(name##_handle.Invalid()) { \
    return; \
  } \
  type* const name = name##_handle.Get()

// the word of an argument that is a handle; leaves the function if the argument is no
// IntRef, as the 0 read from one means "none"
#define APITOOLS_ARG(type, name, kind, index) \
  const size_t name##_word = APITools_GetIntValue(context, index); \
  APITOOLS_ARGS_OK; \
  APITOOLS_WORD(type, name, kind, name##_word)

// where 0 is as much of an error as any other word that is no handle
#define APITOOLS_ARG_REQUIRED(type, name, kind, index) \
  APITOOLS_ARG(type, name, kind, index); \
  if(!name) { \
    APITools_InvalidHandle(context); \
    return; \
  }

// the first field of an object, which may be Nil
#define APITOOLS_FIELD(type, name, kind, object) \
  APITOOLS_WORD(type, name, kind, (object) ? HandleSlot::Word((const size_t*)(object)) : 0)

// A handle for 'native', which 'release' deletes once the handle is closed and out of
// use; 0 for nullptr
inline size_t APITools_OpenHandle(HandleTable::Kind kind, const void* native, HandleTable::Release release) {
  if(!native) {
    return 0;
  }
  const size_t handle = HandleTable::Open(kind, (size_t)native, release);
  if(!handle && release) {
    release((size_t)native);
  }
  return handle;
}

// Nothing for 0; an error for a word that is no such handle, or not any more
inline void APITools_CloseHandle(VMContext& context, HandleTable::Kind kind, size_t word) {
  if(!HandleSlot::NotOpen(word) && !HandleTable::Close(kind, word)) {
    APITools_InvalidHandle(context);
  }
}

//
// Argument classes
//
// A program passes its arguments in a Base[], so nothing before the call knows the
// class a function expects. The helpers below ask the VM: an argument of another
// class, or Nil where a value has to be read, is not read. The helper gives 0, false
// or nullptr, a Set helper stores nothing, and the program gets a runtime error that
// names the argument when the function returns.
//
//   APITools_GetIntValue(context, 1)                     an IntRef
//   APITools_GetStringValue(context, 1)                  a String, nullptr for Nil
//   APITools_GetText(context, 1)                         a String, never nullptr: Nil
//                                                        is an error too
//   APITOOLS_ARGS_OK;                                    leaves the function if one of the
//                                                        arguments read so far was refused
//   APITools_GetArrayOf(context, 1, APITOOLS_BYTE_ARRAY) the Byte[] of a ByteArrayRef
//   APITOOLS_OBJECT(rect_obj, 1, L"Game.SDL2.Rect");     size_t* rect_obj, which may be
//                                                        nullptr; leaves the function if
//                                                        the argument is another class
//
// APITools_GetObjectValue and APITools_GetArray(context, index) give the object
// whatever it is: a function that reads the object's fields has to ask first. The macros
// leave the function, so where the text of a String is wanted and the argument is
// something else, APITools_GetStringValue gives an empty one, not nullptr. A
// subclass is accepted, as its first fields are its parent's.
//
// A VM built before check_argument does not check, as before. The VM refuses a
// library built with this header that declares its ABI (OBJK_DECLARE_LIB_ABI) when
// the VM is older, and still loads a library built with an older header, unchecked.
//
#define APITOOLS_OBJECT_KIND ((size_t)0)   // the class named
#define APITOOLS_INT ((size_t)1)
#define APITOOLS_FLOAT ((size_t)2)
#define APITOOLS_BOOL ((size_t)3)
#define APITOOLS_CHAR ((size_t)4)
#define APITOOLS_BYTE ((size_t)5)
#define APITOOLS_STRING ((size_t)6)
#define APITOOLS_INT_ARRAY ((size_t)7)
#define APITOOLS_FLOAT_ARRAY ((size_t)8)
#define APITOOLS_FLOAT_MATRIX ((size_t)9)   // a System.ML.FloatMatrixRef
#define APITOOLS_BOOL_ARRAY ((size_t)10)
#define APITOOLS_CHAR_ARRAY ((size_t)11)
#define APITOOLS_BYTE_ARRAY ((size_t)12)
#define APITOOLS_STRING_ARRAY ((size_t)13)
#define APITOOLS_ANY_ARRAY ((size_t)14)    // any of the array classes, to store Nil in
#define APITOOLS_ARGS_READ ((size_t)15)    // no object: whether every argument read so far was right

inline bool APITools_CheckArgument(VMContext& context, const size_t* object, size_t kind, size_t index, const wchar_t* cls_name = nullptr) {
  if(APITools_HasField(context, offsetof(VMContext, check_argument) + sizeof(context.check_argument)) && context.check_argument) {
    return context.check_argument(object, kind, cls_name, index);
  }
  return true;
}

// Leaves the function if an argument it read was of the wrong class. The helpers give 0
// or an empty text for one, which is no reason to open a window or write a file: put it
// after the arguments are read and before the function does anything with them.
inline bool APITools_ArgsOk(VMContext& context) {
  return APITools_CheckArgument(context, nullptr, APITOOLS_ARGS_READ, 0);
}

#define APITOOLS_ARGS_OK \
  if(!APITools_ArgsOk(context)) { \
    return; \
  }

// Where a value argument's value is, or nullptr for one that has none of the kind
inline size_t* APITools_GetValueHolder(VMContext& context, size_t index, size_t kind) {
  size_t* data_array = context.data_array;
  if(data_array && index < data_array[0]) {
    size_t* value_holder = (size_t*)data_array[ARRAY_HEADER_OFFSET + index];
    if(APITools_CheckArgument(context, value_holder, kind, index)) {
      return value_holder;
    }
  }

  return nullptr;
}

// Gets the object at 'index' if it is of the class, or Nil. False, with 'object' nullptr
// and the error reported, for any other.
inline bool APITools_GetObjectOf(VMContext& context, size_t index, size_t kind, const wchar_t* cls_name, size_t*& object) {
  object = nullptr;
  size_t* data_array = context.data_array;
  if(data_array && index < data_array[0]) {
    size_t* const found = (size_t*)data_array[ARRAY_HEADER_OFFSET + index];
    if(found) {
      if(!APITools_CheckArgument(context, found, kind, index, cls_name)) {
        return false;
      }
      object = found;
    }
  }

  return true;
}

#define APITOOLS_OBJECT(name, index, cls_name) \
  size_t* name; \
  if(!APITools_GetObjectOf(context, index, APITOOLS_OBJECT_KIND, cls_name, name)) { \
    return; \
  }

// where Nil is as much of an error as another class
#define APITOOLS_OBJECT_REQUIRED(name, index, cls_name) \
  APITOOLS_OBJECT(name, index, cls_name) \
  if(!name) { \
    APITools_CheckArgument(context, nullptr, APITOOLS_OBJECT_KIND, index, cls_name); \
    return; \
  }

// the same for an array argument: 'name' is the ByteArrayRef, IntArrayRef, .. or nullptr
#define APITOOLS_ARRAY_REF(name, index, kind) \
  size_t* name; \
  if(!APITools_GetObjectOf(context, index, kind, nullptr, name)) { \
    return; \
  }

// 'name' is the array that argument holds, or nullptr
#define APITOOLS_ARRAY(name, index, kind) \
  size_t* name; \
  if(!APITools_GetObjectOf(context, index, kind, nullptr, name)) { \
    return; \
  } \
  name = name ? (size_t*)name[0] : nullptr

// the holder of an array, to store another array in: never Nil
#define APITOOLS_ARRAY_HOLDER(name, index, kind) \
  size_t* name = APITools_GetValueHolder(context, index, kind); \
  if(!name) { \
    return; \
  }

// Gets an array argument (a ByteArrayRef, an IntArrayRef, ..): nullptr for Nil, and for
// an argument of another class
inline size_t* APITools_GetArrayRef(VMContext& context, size_t index, size_t kind) {
  // false for another class, which leaves the holder nullptr: what a caller is given then
  size_t* holder;
  (void)APITools_GetObjectOf(context, index, kind, nullptr, holder);
  return holder;
}

// The array it holds, nullptr where that is Nil too
inline size_t* APITools_GetArrayOf(VMContext& context, size_t index, size_t kind) {
  size_t* const holder = APITools_GetArrayRef(context, index, kind);
  return holder ? (size_t*)holder[0] : nullptr;
}

//
// Gets the number of parameters being passes
//
inline size_t APITools_GetArgumentCount(VMContext& context) {
  if(context.data_array) {
    return context.data_array[0];
  }

  return 0;
}

//
// Gets an array reference from an Objeck array holder reference
//
inline size_t* APITools_GetArrayAddress(size_t* array_holder) {
  if(array_holder) {
    return (size_t*)array_holder[0];
  }

  return nullptr;
}

//
// Gets an argument by index, whatever its class is: see APITools_GetArrayOf
//
inline size_t* APITools_GetArray(VMContext &context, size_t index) {
  size_t* data_array = context.data_array;
  if(data_array && index < data_array[0]) {
    data_array += ARRAY_HEADER_OFFSET;
    return (size_t*)data_array[index];
  }

  return nullptr;
}

//
// Gets an array
//
inline size_t* APITools_GetArray(size_t* data_array) {
  if(data_array) {
    data_array += ARRAY_HEADER_OFFSET;
    return (size_t*)data_array;
  }

  return nullptr;
}

//
// Deprecated alias of APITools_GetArrayAddress. Despite the name it STORES
// NOTHING: it reads array_holder[0] and hands it back, byte for byte the same as
// that function. Nothing in this tree calls it.
//
// It stays because lib_api.h is compiled into libraries built outside this
// repository, and removing a function from a public header breaks them for no
// gain. Do not call it in new code -- call APITools_GetArrayAddress, which says
// what it does.
//
// If you came here looking for the setter the name implies: there is none, and
// none is needed. An Objeck array is a size_t*, so you return one the same way
// you return any object, with APITools_SetObjectValue(context, index, array) --
// which also runs the write barrier for you.
//
inline size_t* APITools_SetArray(size_t* array_holder) {
  if(array_holder) {
    return (size_t*)array_holder[0];
  }

  return nullptr;
}

//
// Gets the size of Objeck array by reference
//
inline size_t APITools_GetArraySize(size_t* array) {
  if(array) {
    return array[0];
  }

  return 0;
}

//
// Creates a managed Int Objeck array instance
//
inline size_t* APITools_MakeIntArray(VMContext& context, const size_t int_array_size) {
  // create character array
  const size_t int_array_dim = 1;
  size_t* int_array = (size_t*)context.alloc_managed_array(int_array_size + int_array_dim + 2, instructions::INT_TYPE,
                                                           context.op_stack, *context.stack_pos, false);
  int_array[0] = int_array_size;
  int_array[1] = int_array_dim;
  int_array[2] = int_array_size;

  return int_array;
}

//
// Creates a managed Float Objeck array instance
//
inline size_t* APITools_MakeFloatArray(VMContext& context, const size_t float_array_size) {
  // create character array
  const long float_array_dim = 1;
  size_t* float_array = (size_t*)context.alloc_managed_array(float_array_size + float_array_dim + 2, instructions::FLOAT_TYPE,
                                                             context.op_stack, *context.stack_pos, false);
  float_array[0] = float_array_size;
  float_array[1] = float_array_dim;
  float_array[2] = float_array_size;

  return float_array;
}

//
// Creates a managed 2D Float Objeck matrix instance
//
inline size_t* APITools_MakeFloatMatrix(VMContext& context, const size_t rows, const size_t cols) {
  const long float_array_dim = 2;
  const size_t float_array_size = rows * cols;

  size_t* float_array = (size_t*)context.alloc_managed_array(float_array_size + float_array_dim + 2, instructions::FLOAT_TYPE,
    context.op_stack, *context.stack_pos, false);

  float_array[0] = float_array_size;
  float_array[1] = float_array_dim;
  float_array[2] = cols;
  float_array[3] = rows;

  return float_array;
}

//
// Creates a managed Char Objeck array instance
//
inline size_t* APITools_MakeCharArray(VMContext& context, const size_t char_array_size) {
  // create character array
  const long char_array_dim = 1;
  size_t* char_array = (size_t*)context.alloc_managed_array(char_array_size + 1 + ((char_array_dim + 2) * sizeof(size_t)),
                                                            instructions::CHAR_ARY_TYPE, context.op_stack, *context.stack_pos, false);
  char_array[0] = char_array_size;
  char_array[1] = char_array_dim;
  char_array[2] = char_array_size;

  return char_array;
}

//
// Creates a managed Byte Objeck array instance
//
inline size_t* APITools_MakeByteArray(VMContext& context, const size_t char_array_size) {
  // create character array
  const long char_array_dim = 1;
  size_t* char_array = (size_t*)context.alloc_managed_array(char_array_size + 1 + ((char_array_dim + 2) * sizeof(size_t)),
                                                            instructions::BYTE_ARY_TYPE, context.op_stack, *context.stack_pos, false);
  char_array[0] = char_array_size;
  char_array[1] = char_array_dim;
  char_array[2] = char_array_size;

  return char_array;
}

//
// Gets an array of integer elements
//
inline int64_t APITools_GetIntArrayElement(size_t* data_array, size_t index) {
  if(!data_array) {
    return 0;
  }

  const size_t src_array_len = data_array[0];
  if(index < src_array_len) {
    data_array += ARRAY_HEADER_OFFSET;
    return (int64_t)data_array[index];
  }

  return 0;
}

//
// Sets an integer array element
//
inline void APITools_SetIntArrayElement(size_t* data_array, size_t index, int64_t value) {
  if(!data_array) {
    return;
  }

  const size_t src_array_len = data_array[0];
  if(index < src_array_len) {
    data_array += ARRAY_HEADER_OFFSET;
    data_array[index] = value;
  }
}

//
// Gets an character array element
//
inline wchar_t APITools_GetCharArrayElement(size_t* array, size_t index) {
  if(!array) {
    return 0;
  }

  const size_t src_array_len = array[0];
  if(index < src_array_len) {
    array += ARRAY_HEADER_OFFSET;
    wchar_t* value_array = (wchar_t*)array;
    return value_array[index];
  }

  return 0;
}


//
// Sets the Char array element value in a reference
//
inline void APITools_SetCharArrayElement(size_t* data_array, size_t index, wchar_t value) {
  if(!data_array) {
    return;
  }

  const size_t src_array_len = data_array[0];
  if(index < src_array_len) {
    data_array += ARRAY_HEADER_OFFSET;
    wchar_t* value_array = (wchar_t*)data_array;
#ifdef _DEBUG
    assert(value_array);
#endif
    value_array[index] = value;
  }
}


//
// Gets an byte array element
//
inline unsigned char APITools_GetByteArrayElement(size_t* array, size_t index) {
  if(!array) {
    return 0;
  }

  const size_t src_array_len = array[0];
  if(index < src_array_len) {
    array += ARRAY_HEADER_OFFSET;
    unsigned char* value_array = (unsigned char*)array;
    return value_array[index];
  }

  return 0;
}

//
// Sets the Byte array element value in a reference
//
inline void APITools_SetByteArrayElement(size_t* data_array, size_t index, unsigned char value) {
  if(!data_array) {
    return;
  }

  const size_t src_array_len = data_array[0];
  if(index < src_array_len) {
    data_array += ARRAY_HEADER_OFFSET;
    unsigned char* value_array = (unsigned char*)data_array;
#ifdef _DEBUG
    assert(value_array);
#endif
    value_array[index] = value;
  }
}

//
// Gets an float array element
//
inline double APITools_GetFloatArrayElement(size_t* array, size_t index) {
  if(!array) {
    return 0.0;
  }

  const size_t src_array_len = array[0];
  if(index < src_array_len) {
    array += ARRAY_HEADER_OFFSET;
    double* value_array = (double*)array;
    return value_array[index];
  }

  return 0.0;
}

//
// Sets the Float array element value in a reference
//
inline void APITools_SetFloatArrayElement(size_t* data_array, size_t index, double value) {
  if(!data_array) {
    return;
  }

  const size_t src_array_len = data_array[0];
  if(index < src_array_len) {
    data_array += ARRAY_HEADER_OFFSET;
    double* value_array = (double*)data_array;
#ifdef _DEBUG
    assert(value_array);
#endif
    value_array[index] = value;
  }
}

//
// Gets an indexed Bool value
//
inline bool APITools_GetBoolValue(VMContext& context, size_t index) {
  const size_t* value_holder = APITools_GetValueHolder(context, index, APITOOLS_BOOL);
  return value_holder && *value_holder;
}

//
// Gets an indexed Int value
//
inline size_t APITools_GetIntValue(VMContext &context, size_t index) {
  const size_t* value_holder = (const size_t*)APITools_GetValueHolder(context, index, APITOOLS_INT);
  return value_holder ? *value_holder : 0;
}

//
// Gets an indexed Float value
//
inline double APITools_GetFloatValue(VMContext& context, size_t index) {
  const double* value_holder = (const double*)APITools_GetValueHolder(context, index, APITOOLS_FLOAT);
  return value_holder ? *value_holder : 0.0;
}

//
// Gets an indexed Char value
//
inline wchar_t APITools_GetCharValue(VMContext& context, size_t index) {
  const wchar_t* value_holder = (const wchar_t*)APITools_GetValueHolder(context, index, APITOOLS_CHAR);
  return value_holder ? *value_holder : 0;
}

//
// Gets an indexed Byte value
//
inline unsigned char APITools_GetByteValue(VMContext& context, size_t index) {
  const unsigned char* value_holder = (const unsigned char*)APITools_GetValueHolder(context, index, APITOOLS_BYTE);
  return value_holder ? *value_holder : 0;
}

//
// Sets an indexed Bool value
//
inline void APITools_SetBoolValue(VMContext& context, int index, bool value) {
  size_t* value_holder = APITools_GetValueHolder(context, (size_t)index, APITOOLS_BOOL);
  if(value_holder) {
    *value_holder = !value ? 0 : 1;
  }
}

//
// Sets an indexed Int value
//
inline void APITools_SetIntValue(VMContext &context, int index, size_t value) {
  size_t* value_holder = APITools_GetValueHolder(context, (size_t)index, APITOOLS_INT);
  if(value_holder) {
    *value_holder = value;
  }
}

//
// Gets an indexed Char value
//
inline void APITools_SetCharValue(VMContext& context, size_t index, wchar_t value) {
  wchar_t* value_holder = (wchar_t*)APITools_GetValueHolder(context, index, APITOOLS_CHAR);
  if(value_holder) {
    *value_holder = value;
  }
}

//
// Gets an indexed Byte value
//
inline void APITools_SetByteValue(VMContext& context, size_t index, unsigned char value) {
  unsigned char* value_holder = (unsigned char*)APITools_GetValueHolder(context, index, APITOOLS_BYTE);
  if(value_holder) {
    *value_holder = value;
  }
}

//
// Sets an indexed Float value
//
inline void APITools_SetFloatValue(VMContext &context, int index, double value) {
  double* value_holder = (double*)APITools_GetValueHolder(context, (size_t)index, APITOOLS_FLOAT);
  if(value_holder) {
    *value_holder = value;
  }
}

//
// Gets an object reference value, whatever its class is: see APITOOLS_OBJECT
//
inline size_t* APITools_GetObjectValue(VMContext& context, size_t index) {
  size_t* data_array = context.data_array;
  if(data_array && index < data_array[0]) {
    data_array += ARRAY_HEADER_OFFSET;
    size_t* object_holder = (size_t*)data_array[index];

    return object_holder;
  }

  return nullptr;
}

//
// Records that 'target_obj' now holds a reference to a possibly-young object, so
// the next minor collection repairs it if that object moves.
//
// Call this after storing into an object or array an object the library RECEIVED
// -- an argument, an element of a received array, or a callback's result. It is
// not needed for a value the library allocated itself: those are old-generation
// and never move. Calling it anyway is harmless; the barrier's own fast path
// returns immediately for a young or already-recorded target.
//
// A no-op when the VM did not supply a barrier, which is how a library built
// against this header stays loadable by a VM that predates the field.
//
inline void APITools_WriteBarrier(VMContext& context, size_t* target_obj) {
  if(context.write_barrier && target_obj) {
    context.write_barrier(target_obj);
  }
}

//
// Sets an object reference value
//
// Barriers unconditionally. The container is the call's argument array, which is
// always old-generation, and 'obj' may be a received object the caller is about
// to stop referencing -- so this is exactly the old-to-young store the barrier
// exists for. Doing it here rather than asking every library to means the
// supported way of returning an object cannot get this wrong (#864).
//
inline void APITools_SetObjectValue(VMContext &context, int index, size_t * obj) {
  size_t* data_array = context.data_array;
  if(data_array && index < (int)data_array[0]) {
    data_array += ARRAY_HEADER_OFFSET;
    data_array[index] = (size_t)obj;
    if(obj) {
      // the barrier takes the array's BASE, where [0] is the element count --
      // the same pointer the interpreter passes for its own array stores
      APITools_WriteBarrier(context, context.data_array);
    }
  }
}

//
// Creates an object instance by name
//
inline size_t* APITools_CreateObject(VMContext& context, const std::wstring& cls_name) {
  return context.alloc_managed_obj(cls_name.c_str(), context.op_stack, *context.stack_pos, false);
}

//
// Creates a String value Objeck instance reference
//
inline size_t* APITools_CreateStringObject(VMContext& context, const std::wstring& value) {
  // create character array
  const size_t char_array_size = value.size();
  const size_t char_array_dim = 1;
  size_t* char_array = (size_t*)context.alloc_managed_array(char_array_size + 1 + ((char_array_dim + 2) * sizeof(size_t)),
                                                            CHAR_ARY_TYPE, context.op_stack, *context.stack_pos, false);
  char_array[0] = char_array_size;
  char_array[1] = char_array_dim;
  char_array[2] = char_array_size;

  // copy string
  wchar_t* char_array_ptr = (wchar_t*)(char_array + ARRAY_HEADER_OFFSET);
#ifdef _WIN32
  wcsncpy_s(char_array_ptr, char_array_size + 1, value.c_str(), value.size());
#else
  wcsncpy(char_array_ptr, value.c_str(), char_array_size);
#endif

  // create 'System.String' object instance
  size_t* str_obj = context.alloc_managed_obj(L"System.String", context.op_stack, *context.stack_pos, false);
  str_obj[0] = (size_t)char_array;
  str_obj[1] = char_array_size;
  str_obj[2] = char_array_size;

  return str_obj;
}

//
// Gets the C++ string value from an Objeck reference
//
inline const wchar_t* APITools_GetStringValue(size_t* str_obj, size_t index) {
  if(str_obj && index < str_obj[0]) {
    str_obj += ARRAY_HEADER_OFFSET;
    size_t* string_holder = (size_t*)str_obj[index];
    if(string_holder) {
      size_t* char_array = (size_t*)string_holder[0];
      // a String whose character array is unset: offsetting null would hand the
      // caller a pointer just past zero, which reads as a string until it faults
      if(char_array) {
        const wchar_t* str = (wchar_t*)(char_array + ARRAY_HEADER_OFFSET);
        return str;
      }
    }
  }

  return nullptr;
}

//
// Gets the C++ string values from an Objeck string array reference (i.e. StringArrayHolder) by index
//
// An empty result means "no usable strings": either the array was Nil or empty,
// or an element was. A Nil element cannot be dropped or replaced, because every
// caller reads these by index -- ONNX session keys against their values, DeepLab
// labels against class indexes -- so a shorter vector would silently pair the
// wrong ones. Callers already treat an empty vector as "nothing to apply".
//
// It used to size the loop from the array's [2], the first dimension, rather
// than [0], its element count (the same for the 1-D arrays passed today), and
// then built a std::wstring straight from the nullptr that
// APITools_GetStringValue returns for a Nil element, which faults in wcslen.
inline std::vector<std::wstring> APITools_GetStringsValues(VMContext& context, size_t index) {
  std::vector<std::wstring> strings_values;

  size_t* string_array = APITools_GetArrayOf(context, index, APITOOLS_STRING_ARRAY);
  const size_t string_array_size = APITools_GetArraySize(string_array);

  for(size_t i = 0; i < string_array_size; ++i) {
    const wchar_t* str_ptr = APITools_GetStringValue(string_array, i);
    if(!str_ptr) {
      strings_values.clear();
      return strings_values;
    }

    strings_values.push_back(str_ptr);
  }

  return strings_values;
}


//
// Gets the C++ string value from an Objeck reference by index (i.e. String)
//
inline const wchar_t* APITools_GetStringValue(VMContext &context, size_t index) {
  size_t* str_obj;
  if(!APITools_GetObjectOf(context, index, APITOOLS_STRING, nullptr, str_obj)) {
    // many a caller makes a std::wstring of it
    return L"";
  }

  return APITools_GetStringValue(context.data_array, index);
}

//
// The same where the text has to be there: Nil is an error as another class is, and
// the result is never nullptr, so a std::wstring can be made of it
//
inline const wchar_t* APITools_GetText(VMContext &context, size_t index) {
  if(!APITools_GetValueHolder(context, index, APITOOLS_STRING)) {
    return L"";
  }

  const wchar_t* text = APITools_GetStringValue(context.data_array, index);
  return text ? text : L"";
}

//
// Sets an Objeck string value instance reference by index
//
inline void APITools_SetStringValue(VMContext& context, int index, const std::wstring& value) {
  APITools_SetObjectValue(context, index, APITools_CreateStringObject(context, value));
}

//
// Calls an Objeck method by qualified method name
//
inline void APITools_CallMethod(VMContext &context, size_t * instance, const wchar_t* qualified_name) {
  const std::wstring qualified_method_name(qualified_name);
  size_t delim = qualified_method_name.find(':');
  if(delim != std::wstring::npos) {
    std::wstring cls_name = qualified_method_name.substr(0, delim);
    (*context.call_method_by_name)(context.op_stack, context.stack_pos, instance, cls_name.c_str(), qualified_name);

#ifdef _DEBUG
    assert(*context.stack_pos == 0);
#endif
  }
  else {
    std::wcerr << L">>> DLL_CALL: Invalid method name: '" << qualified_name << L"'" << std::endl;
    exit(1);
  }
}

//
// Calls an Objeck method by class and method ID
//
inline void APITools_CallMethod(VMContext &context, size_t * instance, const int cls_id, const int mthd_id) {
  (*context.call_method_by_id)(context.op_stack, context.stack_pos, instance, cls_id, mthd_id);

#ifdef _DEBUG
  assert(*context.stack_pos == 0);
#endif
}

//
// Exception guard for native entry points.
//
// An entry point is `extern "C"`: a C++ exception that leaves one (a std::bad_alloc,
// an Ort::Exception, a cv::Exception, ...) crosses a frame with no unwind
// information on some platforms and is undefined behaviour on all of them -- in
// practice it terminates the whole VM. Wrap the body so the exception is caught at
// the boundary, recorded, and the entry returns normally:
//
//   void my_lib_entry(VMContext& context) {
//     const bool ok = NATIVE_GUARD(context, {
//       ... body, may throw; commas are fine ...
//       APITools_SetIntValue(context, 0, result);
//     });
//     if(!ok) {
//       APITools_SetIntValue(context, 0, 0);   // the entry's failure value
//     }
//   }
//
// The guard changes nothing on the non-error path. It does not decide the entry's
// failure return value -- that stays the entry's choice -- it only guarantees the
// exception stops here. The message is kept per thread, per library image, and is
// read with APITools_GetLastError.
//
inline std::wstring& APITools_LastErrorSlot() {
  static thread_local std::wstring last_error;
  return last_error;
}

// Records a native error message for the calling thread
inline void APITools_SetLastError(const std::wstring& message) {
  APITools_LastErrorSlot() = message;
}

// Returns the last recorded native error for the calling thread, or an empty string
inline const std::wstring& APITools_GetLastError() {
  return APITools_LastErrorSlot();
}

// Runs body; returns true on success, or false after recording the exception
template<typename Body>
inline bool APITools_Guard(VMContext& context, Body body) {
  (void)context;
  try {
    APITools_LastErrorSlot().clear();
    body();
    return true;
  }
  catch(const std::exception& e) {
    const std::string what = e.what();
    APITools_SetLastError(std::wstring(what.begin(), what.end()));
  }
  catch(...) {
    APITools_SetLastError(L"unknown native exception");
  }
  return false;
}

#define NATIVE_GUARD(context, ...) APITools_Guard((context), [&]() __VA_ARGS__)
