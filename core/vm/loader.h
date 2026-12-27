/***************************************************************************
 * Program loader.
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
#include <string.h>
#include <sstream>

class Loader {
  static StackProgram* program;
  StackInstr** cached_instrs;
  std::vector<std::wstring> arguments;
  int num_float_strings;
  int num_bool_strings;
  int num_byte_strings;
  int num_int_strings;
  int num_char_strings;
  StackMethod* init_method;
  int string_cls_id;
  std::wstring filename;
  char* buffer;
  char* alloc_buffer;
  char* buffer_end;
  size_t buffer_size;
  size_t buffer_pos;
  int start_class_id;
  int start_method_id;
  bool from_mem;
  bool abandoned;
  // each class's static memory size in bytes, by id, for CheckSlot
  std::vector<long> class_spaces;
  // what the per-instruction checks defer to Verify, run once every class has loaded
  struct {
    // per class id: the highest method id a MTHD_CALL names, and where
    std::vector<long> max_called;
    std::vector<std::pair<StackMethod*, long> > called_where;
    // the furthest instance-variable byte any instruction reaches, and where
    INT64_VALUE inst_end;
    // the sizes, in bytes, of the memory NEW_FUNC_INST gives function values for
    // what they capture, each with the first instruction that asks for it
    std::map<long, std::pair<StackMethod*, long> > closure_spaces;
    StackMethod* inst_where;
    long inst_ip;
    // the highest of the program's listed types an instruction names for its type
    // arguments, plus one, and where (CheckTypeTerm)
    long max_type_term = 0;
    StackMethod* type_term_where = nullptr;
    long type_term_ip = -1;
    // every instruction that names one (ResolveTypeTerms)
    std::vector<std::pair<StackMethod*, long> > type_terms;
    // the element count of each literal in the five constant tables, for the
    // traps that copy one into a new array (CheckLiteralCopy)
    std::vector<long> float_lengths;
    std::vector<long> bool_lengths;
    std::vector<long> byte_lengths;
    std::vector<long> int_lengths;
    std::vector<long> char_lengths;
    // the length each character literal has where a character is of the other
    // width: a character past U+FFFF is two of 16 bits and one of 32 (LoadImage)
    std::vector<long> char_other_lengths;
    // the last literal whose array was given this machine's length for it, and
    // the length it had (CheckLiteralCopy)
    StackInstr* resized_instrs = nullptr;
    long resized_ip = -1;
    INT64_VALUE resized_from = 0;
    INT64_VALUE resized_to = 0;
  } verify;

  // The --mcp / --mcp-http request this load was started with, empty when there
  // was none; Load takes it from the process's (loader.cpp, TakeMcpLaunch).
  std::wstring mcp_launch;

  // What a failed load says, exactly as obr prints it (Load, GetError). The
  // loader used to write it to stderr and call exit(1) on the spot, 16 places
  // in loader.cpp and 7 in this file, so a host that embeds the VM (the
  // debugger, a module) was ended by any file it could not load.
  std::wostringstream error;

  // Every loader failure ends here, after its message has been written to
  // 'error'. Load catches it and returns false.
  struct LoadError {};
  [[noreturn]] static void LoadFailed() {
    throw LoadError();
  }

  // the checks run after a program has loaded (loader.cpp)
  void Verify();
  void CheckSlot(StackMethod* mthd, long ip, INT64_VALUE id, long context, int width,
                 INT64_VALUE mem_size, INT64_VALUE cls_space);
  void CheckContext(StackMethod* mthd, long ip, long context);
  long CheckDimension(StackMethod* mthd, long ip, long dimension);
  long CheckClassId(StackMethod* mthd, long ip, long id);
  long CheckTypeTerm(StackMethod* mthd, long ip, long term);
  long TypesDeclaration(const std::wstring& name, long types_slot, StackDclr** dclrs, long num_dclrs);
  void ResolveTypeTerms(StackClass** classes, const int num_classes);
  long CheckTarget(StackMethod* mthd, long ip, long target, long count);
  void CheckLiteralCopy(StackMethod* mthd, StackInstr* instrs, long ip, INT64_VALUE trap_id, long num_args);
  void CheckParameterStores(StackMethod* mthd, StackInstr* instrs, long count);
  void CheckDeclaredSize(StackClass* cls, StackDclr** dclrs, long count, INT64_VALUE bytes, const wchar_t* why);
  [[noreturn]] void VerifyFailed(StackClass* cls, StackMethod* mthd, long ip, const wchar_t* why);

  // Bounds guard for the raw deserialization cursor. Bytecode (.obe/.obl) is
  // untrusted input; a truncated or crafted file must never drive a read past the
  // decompressed buffer. buffer_end is null only for the trusted in-memory
  // (bundled-executable) path, where no size is available -- there the check is
  // skipped, preserving prior behavior.
  inline void EnsureBytes(size_t needed) {
    if(buffer_end && (buffer > buffer_end || needed > (size_t)(buffer_end - buffer))) {
      error << L">>> Corrupt bytecode: read past end of buffer <<<" << std::endl;
      LoadFailed();
    }
  }

  inline long ReadInt() {
    EnsureBytes(sizeof(int32_t));
    int32_t value;
    memcpy(&value, buffer, sizeof(value));
    buffer += sizeof(value);
    return value;
  }

  // Reads a count/length that will drive a new[] allocation. Rejects negatives
  // and any value larger than the bytes remaining in the buffer: every element
  // consumes at least one more byte, so a count exceeding the remainder is
  // necessarily corrupt. Prevents a crafted count from forcing a multi-GB
  // allocation (bad_alloc/abort) before the element reads would fail.
  inline int ReadCount() {
    const long value = ReadInt();
    if(value < 0 || (buffer_end && (size_t)value > (size_t)(buffer_end - buffer))) {
      error << L">>> Corrupt bytecode: invalid element count/length <<<" << std::endl;
      LoadFailed();
    }
    return static_cast<int>(value);
  }

  inline INT64_VALUE ReadInt64() {
    EnsureBytes(sizeof(INT64_VALUE));
    INT64_VALUE value;
    memcpy(&value, buffer, sizeof(value));
    buffer += sizeof(value);
    return value;
  }

  inline unsigned long ReadUnsigned() {
    EnsureBytes(sizeof(uint32_t));
    uint32_t value;
    memcpy(&value, buffer, sizeof(value));
    buffer += sizeof(value);
    return value;
  }

  inline int ReadByte() {
    EnsureBytes(sizeof(uint8_t));
    uint8_t value = *((uint8_t*)buffer);
    buffer += sizeof(value);
    return value;
  }

  inline std::wstring ReadString() {
    const int size = static_cast<int>(ReadInt());
    if(size < 0) {
      error << L">>> Corrupt bytecode: negative string length <<<" << std::endl;
      LoadFailed();
    }
    EnsureBytes((size_t)size);
    std::string in(buffer, size);
    buffer += size;

    std::wstring out;
    // (off Windows the check is FindInvalidUtf8: the conversion itself puts U+FFFD for bytes that are
    // not UTF-8, and an image with such bytes is refused there, as it was)
#ifndef _WIN32
    if(FindInvalidUtf8(in) != std::string::npos) {
      error << L">>> Unable to read unicode std::string <<<" << std::endl;
      LoadFailed();
    }
#endif
    if(!BytesToUnicodeWithNul(in, out)) {
      error << L">>> Unable to read unicode std::string <<<" << std::endl;
      LoadFailed();
    }

    return out;
  }

  inline wchar_t ReadChar() {
    wchar_t out;

    const int size = static_cast<int>(ReadInt());
    if(size < 0) {
      error << L">>> Corrupt bytecode: negative character length <<<" << std::endl;
      LoadFailed();
    }
    if(size) {
      EnsureBytes((size_t)size);
      std::string in(buffer, size);
      buffer += size;
#ifndef _WIN32
      // as in ReadString
      if(FindInvalidUtf8(in) != std::string::npos) {
        error << L">>> Unable to read character <<<" << std::endl;
        LoadFailed();
      }
#endif
      if(!BytesToCharacter(in, out)) {
        error << L">>> Unable to read character <<<" << std::endl;
        LoadFailed();
      }
    }
    else {
      out = L'\0';
    }

    return out;
  }

  inline FLOAT_VALUE ReadDouble() {
    EnsureBytes(sizeof(FLOAT_VALUE));
    FLOAT_VALUE value;
    memcpy(&value, buffer, sizeof(value));
    buffer += sizeof(value);
    return value;
  }

  // loads a file into memory
  char* LoadFileBuffer(std::wstring filename, size_t &buffer_size);

  void ReadFile() {
    buffer_pos = 0;
    alloc_buffer = buffer = LoadFileBuffer(filename, buffer_size);
    // LoadFileBuffer sets buffer_size to the DECOMPRESSED length; bound all reads.
    buffer_end = alloc_buffer ? alloc_buffer + buffer_size : nullptr;
  }

  // loading functions
  void LoadImage();
  // obr --mcp / --mcp-http: the transport as program arguments; the entry point (loader.cpp)
  bool ReadMcpLaunch();
  void SelectMcpEntry();
  void LoadClasses();
  void LoadMethods(StackClass* cls, bool is_debug);
  StackDclr** LoadDeclarations(const int num_dclrs, const bool is_debug);
  long ReadDeclaredClass(const int lowest);
  // the types the program's declarations name by more than a class
  std::vector<std::wstring> declared_types;
  void ResolveDeclaredTypes(StackClass** classes, const int num_classes);
  long ResolveDeclaredType(long cls, int &type_id);
  void LoadInitializationCode(StackMethod* mthd);
  void LoadStatements(StackMethod* mthd, bool is_debug);

public:
  Loader(char* b, std::vector<std::wstring> &a) {
    from_mem = true;
    abandoned = false;
    arguments = a;
    LoadOperInstrs();

    string_cls_id = -1;
    buffer_pos = 0;
    alloc_buffer = buffer = b;
    // Trusted in-memory (bundled-executable) path: no length is supplied, so the
    // per-read bounds check is disabled (null buffer_end).
    buffer_end = nullptr;
    program = new StackProgram;
  }

  // An image that is already decompressed and comes with its length, checked
  // like a file (the fuzz harness, tools/fuzz/loader). The bytes are copied, so
  // the caller keeps its own buffer.
  Loader(const char* image, size_t size, const std::vector<std::wstring>& a) {
    from_mem = false;
    abandoned = false;
    arguments = a;
    filename = L"<memory>";
    LoadOperInstrs();

    string_cls_id = -1;
    buffer_pos = 0;
    buffer_size = size;
    // exactly 'size' bytes (one when empty), so a sanitizer sees any read past it
    alloc_buffer = buffer = (char*)malloc(size ? size : 1);
    if(size) {
      memcpy(buffer, image, size);
    }
    buffer_end = buffer + size;
    program = new StackProgram;
  }

  // Decompresses an .obe file's bytes ([uncompressed size:4][zlib] or raw
  // zlib) into a malloc'd image, or returns nullptr when they do not decode.
  static char* DecodeImage(const char* data, size_t size, size_t& image_size);

  Loader(const wchar_t* arg) {
    from_mem = false;
    abandoned = false;
    filename = arg;
    if(!::EndsWith(filename, L".obe")) {
      filename += L".obe";
    }
    LoadOperInstrs();

    string_cls_id = -1;
    // read by Load, which can report a file that will not open or decode
    alloc_buffer = buffer = buffer_end = nullptr;
    buffer_size = buffer_pos = 0;
    program = new StackProgram;
  }

  Loader(const int argc, wchar_t** argv) {
    from_mem = false;
    abandoned = false;
    filename = argv[1];
    if(!::EndsWith(filename, L".obe")) {
      filename += L".obe";
    }
    LoadOperInstrs();

    for(int i = 2; i < argc; ++i) {
      arguments.push_back(argv[i]);
    }
    string_cls_id = -1;
    // read by Load, which can report a file that will not open or decode
    alloc_buffer = buffer = buffer_end = nullptr;
    buffer_size = buffer_pos = 0;
    program = new StackProgram;
  }

  // Relinquish ownership of the program image, its backing buffer and the cached
  // instructions, so that ~Loader frees nothing.
  //
  // Used when the VM threads could not be drained. A thread parked in a blocking
  // syscall (accept, recv) never observes Halt, so it is still live when Execute
  // returns; freeing the program hands that thread a dangling StackProgram the
  // moment anything wakes it. The leak is deliberate and bounded: obr calls this
  // at process exit, where the OS reclaims the address space regardless, and obd
  // calls it per run, where it is bounded by the debug session.
  void Abandon() {
    abandoned = true;
  }

  ~Loader() {
    if(abandoned) {
      return;
    }

    if(!from_mem && alloc_buffer) {
      free(alloc_buffer);
      alloc_buffer = nullptr;
    }

    delete program;
    program = nullptr;

    for(size_t i = 0; i < END_STMTS; ++i) {
      StackInstr* tmp = cached_instrs[i];
      if(tmp) {
        delete tmp;
        tmp = nullptr;
      }
    }
    delete[] cached_instrs;
    cached_instrs = nullptr;
  }

  void LoadOperInstrs() {
    cached_instrs = new StackInstr * [END_STMTS] {};

    // cache instructions
    cached_instrs[ADD_INT] = new StackInstr(-1, ADD_INT);
    cached_instrs[SUB_INT] = new StackInstr(-1, SUB_INT);
    cached_instrs[MUL_INT] = new StackInstr(-1, MUL_INT);
    cached_instrs[DIV_INT] = new StackInstr(-1, DIV_INT);
    cached_instrs[MOD_INT] = new StackInstr(-1, MOD_INT);
    cached_instrs[LES_INT] = new StackInstr(-1, LES_INT);
    cached_instrs[GTR_INT] = new StackInstr(-1, GTR_INT);
    cached_instrs[EQL_INT] = new StackInstr(-1, EQL_INT);
    cached_instrs[NEQL_INT] = new StackInstr(-1, NEQL_INT);
    cached_instrs[LES_EQL_INT] = new StackInstr(-1, LES_EQL_INT);
    cached_instrs[GTR_EQL_INT] = new StackInstr(-1, GTR_EQL_INT);

    cached_instrs[ADD_FLOAT] = new StackInstr(-1, ADD_FLOAT);
    cached_instrs[SUB_FLOAT] = new StackInstr(-1, SUB_FLOAT);
    cached_instrs[MUL_FLOAT] = new StackInstr(-1, MUL_FLOAT);
    cached_instrs[DIV_FLOAT] = new StackInstr(-1, DIV_FLOAT);
    cached_instrs[MOD_FLOAT] = new StackInstr(-1, MOD_FLOAT);
    cached_instrs[LES_FLOAT] = new StackInstr(-1, LES_FLOAT);
    cached_instrs[GTR_FLOAT] = new StackInstr(-1, GTR_FLOAT);
    cached_instrs[EQL_FLOAT] = new StackInstr(-1, EQL_FLOAT);
    cached_instrs[NEQL_FLOAT] = new StackInstr(-1, NEQL_FLOAT);
    cached_instrs[LES_EQL_FLOAT] = new StackInstr(-1, LES_EQL_FLOAT);
    cached_instrs[GTR_EQL_FLOAT] = new StackInstr(-1, GTR_EQL_FLOAT);

    cached_instrs[I2F] = new StackInstr(-1, I2F);
    cached_instrs[F2I] = new StackInstr(-1, F2I);
    cached_instrs[S2I] = new StackInstr(-1, S2I);
    cached_instrs[S2F] = new StackInstr(-1, S2F);
    cached_instrs[I2S] = new StackInstr(-1, I2S);
    cached_instrs[F2S] = new StackInstr(-1, F2S);

    cached_instrs[LOAD_ARY_SIZE] = new StackInstr(-1, LOAD_ARY_SIZE);
    cached_instrs[EXT_LIB_LOAD] = new StackInstr(-1, EXT_LIB_LOAD);
    cached_instrs[EXT_LIB_UNLOAD] = new StackInstr(-1, EXT_LIB_UNLOAD);
    cached_instrs[EXT_LIB_FUNC_CALL] = new StackInstr(-1, EXT_LIB_FUNC_CALL);
    cached_instrs[THREAD_JOIN] = new StackInstr(-1, THREAD_JOIN);
    cached_instrs[THREAD_SLEEP] = new StackInstr(-1, THREAD_SLEEP);
    cached_instrs[THREAD_MUTEX] = new StackInstr(-1, THREAD_MUTEX);
    cached_instrs[CRITICAL_START] = new StackInstr(-1, CRITICAL_START);
    cached_instrs[CRITICAL_END] = new StackInstr(-1, CRITICAL_END);
    cached_instrs[TRY_END] = new StackInstr(-1, TRY_END);

    cached_instrs[CPY_BYTE_ARY] = new StackInstr(-1, CPY_BYTE_ARY);
    cached_instrs[CPY_CHAR_ARY] = new StackInstr(-1, CPY_CHAR_ARY);
    cached_instrs[CPY_INT_ARY] = new StackInstr(-1, CPY_INT_ARY);
    cached_instrs[CPY_FLOAT_ARY] = new StackInstr(-1, CPY_FLOAT_ARY);

    cached_instrs[POP_INT] = new StackInstr(-1, POP_INT);
    cached_instrs[POP_FLOAT] = new StackInstr(-1, POP_FLOAT);
    cached_instrs[RTRN] = new StackInstr(-1, RTRN);

    cached_instrs[ZERO_BYTE_ARY] = new StackInstr(-1, ZERO_BYTE_ARY);
    cached_instrs[ZERO_CHAR_ARY] = new StackInstr(-1, ZERO_CHAR_ARY);
    cached_instrs[ZERO_INT_ARY] = new StackInstr(-1, ZERO_INT_ARY);
    cached_instrs[ZERO_FLOAT_ARY] = new StackInstr(-1, ZERO_FLOAT_ARY);

    cached_instrs[OR_INT] = new StackInstr(-1, OR_INT);
    cached_instrs[AND_INT] = new StackInstr(-1, AND_INT);
    cached_instrs[SWAP_INT] = new StackInstr(-1, SWAP_INT);

    cached_instrs[BIT_AND_INT] = new StackInstr(-1, BIT_AND_INT);
    cached_instrs[BIT_OR_INT] = new StackInstr(-1, BIT_OR_INT);
    cached_instrs[BIT_XOR_INT] = new StackInstr(-1, BIT_XOR_INT);
    cached_instrs[BIT_NOT_INT] = new StackInstr(-1, BIT_NOT_INT);

    cached_instrs[CEIL_FLOAT] = new StackInstr(-1, CEIL_FLOAT);
    cached_instrs[TRUNC_FLOAT] = new StackInstr(-1, TRUNC_FLOAT);
    cached_instrs[FLOR_FLOAT] = new StackInstr(-1, FLOR_FLOAT);
    cached_instrs[SIN_FLOAT] = new StackInstr(-1, SIN_FLOAT);
    cached_instrs[COS_FLOAT] = new StackInstr(-1, COS_FLOAT);
    cached_instrs[TAN_FLOAT] = new StackInstr(-1, TAN_FLOAT);
    cached_instrs[SQRT_FLOAT] = new StackInstr(-1, SQRT_FLOAT);
    cached_instrs[RAND_FLOAT] = new StackInstr(-1, RAND_FLOAT);
    cached_instrs[ASIN_FLOAT] = new StackInstr(-1, ASIN_FLOAT);
    cached_instrs[ACOS_FLOAT] = new StackInstr(-1, ACOS_FLOAT);
    cached_instrs[ATAN_FLOAT] = new StackInstr(-1, ATAN_FLOAT);
    cached_instrs[LOG2_FLOAT] = new StackInstr(-1, LOG2_FLOAT);
    cached_instrs[CBRT_FLOAT] = new StackInstr(-1, CBRT_FLOAT);
    cached_instrs[ATAN2_FLOAT] = new StackInstr(-1, ATAN2_FLOAT);
    cached_instrs[ASINH_FLOAT] = new StackInstr(-1, ASINH_FLOAT);
    cached_instrs[ACOSH_FLOAT] = new StackInstr(-1, ACOSH_FLOAT);
    cached_instrs[ATANH_FLOAT] = new StackInstr(-1, ATANH_FLOAT);
    cached_instrs[COSH_FLOAT] = new StackInstr(-1, COSH_FLOAT);
    cached_instrs[SINH_FLOAT] = new StackInstr(-1, SINH_FLOAT);
    cached_instrs[TANH_FLOAT] = new StackInstr(-1, TANH_FLOAT);

    cached_instrs[LOG_FLOAT] = new StackInstr(-1, LOG_FLOAT);
    cached_instrs[ROUND_FLOAT] = new StackInstr(-1, ROUND_FLOAT);
    cached_instrs[EXP_FLOAT] = new StackInstr(-1, EXP_FLOAT);
    cached_instrs[LOG10_FLOAT] = new StackInstr(-1, LOG10_FLOAT);
    cached_instrs[POW_FLOAT] = new StackInstr(-1, POW_FLOAT);
    cached_instrs[GAMMA_FLOAT] = new StackInstr(-1, GAMMA_FLOAT);

    cached_instrs[NAN_INT] = new StackInstr(-1, NAN_INT);
    cached_instrs[INF_INT] = new StackInstr(-1, INF_INT);
    cached_instrs[NEG_INF_INT] = new StackInstr(-1, NEG_INF_INT);
    cached_instrs[NAN_FLOAT] = new StackInstr(-1, NAN_FLOAT);
    cached_instrs[INF_FLOAT] = new StackInstr(-1, INF_FLOAT);
    cached_instrs[NEG_INF_FLOAT] = new StackInstr(-1, NEG_INF_FLOAT);

    cached_instrs[SHL_INT] = new StackInstr(-1, SHL_INT);
    cached_instrs[SHR_INT] = new StackInstr(-1, SHR_INT);
  }


  static StackProgram* GetProgram();

  StackMethod* GetStartMethod() {
    StackClass* cls = program->GetClass(start_class_id);
    if(cls) {
      return cls->GetMethod(start_method_id);
    }

    return nullptr;
  }

  // Loads and verifies the program. False when it cannot be loaded: GetError
  // then holds the message, as obr prints it (each line ends in a newline). A
  // method signature StackMethod cannot parse still throws std::runtime_error,
  // which obr reports as ">>> load error: ... <<<", as before.
  bool Load();

  std::wstring GetError() const {
    return error.str();
  }
};
