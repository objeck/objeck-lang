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

#include "loader.h"
#include "common.h"
#include "arch/ref_map.h"
#include "../shared/version.h"

StackProgram* Loader::program;

// the trap ids a program may use (with the verification code below)
static bool IsTrapId(const INT64_VALUE id);
// the process's --mcp / --mcp-http request, which is then none (below)
static std::wstring TakeMcpLaunch();

StackProgram* Loader::GetProgram() {
  return program;
}

bool Loader::Load()
{
  error.str(L"");
  error.clear();
  // The launch request belongs to the load obr was started for, and is taken here
  // whether or not that load succeeds: left set, it was still there for the next
  // Loader in the process (a host that loads a second program after the first was
  // refused), which then got "stdio" in front of its arguments and was started at
  // a McpMain.
  mcp_launch = TakeMcpLaunch();
  try {
    if(!from_mem && !alloc_buffer) {
      ReadFile();
    }
    LoadImage();
  }
  catch(const LoadError&) {
    return false;
  }

  return true;
}

void Loader::LoadImage()
{
  // An .obe is tied to the toolchain that compiled it: the VM's traps, call
  // stack and bytecode change between versions with no versioned format of
  // their own, so a program compiled by another version is refused here,
  // before a byte of it is interpreted. The message names both versions and
  // says which side to act on, as the linker's library check does; the old
  // text ("appears to be invalid or compiled with an incompatible version")
  // told the reader neither.
  const int ver_num = static_cast<int>(ReadInt());
  if(ver_num != VER_NUM) {
    error << L"Toolchain version mismatch reading " << filename << std::endl
               << L"\tthe program was compiled by toolchain " << ver_num << std::endl
               << L"\tthis runtime is                       " << VER_NUM << std::endl;
    if(ver_num > VER_NUM) {
      error << L"\t-> this runtime is older than the program. Upgrade the runtime, or recompile" << std::endl
                 << L"\t   the program's source with this toolchain's obc." << std::endl;
    }
    else {
      error << L"\t-> the program is older than this runtime. Recompile its source with this" << std::endl
                 << L"\t   toolchain's obc (an .obe does not run across toolchain versions)." << std::endl;
    }
    LoadFailed();
  }

  const int magic_num = static_cast<int>(ReadInt());
  switch(magic_num) {
  case MAGIC_NUM_LIB:
    error << L"Cannot run '" << filename << L"': it is a library (.obl), not a program (.obe)." << std::endl
               << L"\tLink it into a program with 'obc -lib' and run that program's .obe." << std::endl;
    LoadFailed();

  case MAGIC_NUM_EXE:
    break;

  default:
    // The version is this toolchain's and the magic is one a program or a library
    // has carried, but not the one this runtime reads: the record layout changed
    // between two builds of the same version (a development build; a release
    // never changes the layout without the version). Reading on would take each
    // field for its neighbour, so the file is refused, by name and with both
    // numbers, as a file of another version is above.
    if(IS_IMAGE_MAGIC(magic_num)) {
      error << L"File layout mismatch reading " << filename << std::endl
            << std::hex
            << L"\tthe file's layout is        0x" << magic_num << std::endl
            << L"\tthis runtime reads programs 0x" << MAGIC_NUM_EXE << std::endl
            << std::dec
            << L"\t-> the file was written by another build of toolchain " << VER_NUM << L". Recompile its" << std::endl
            << L"\t   source with this toolchain's obc." << std::endl;
    }
    else {
      error << L"Unknown file type for '" << filename << L"'." << std::endl;
    }
    LoadFailed();
  }

  // read string id
  string_cls_id = static_cast<int>(ReadInt());

  int i;

  // obr --mcp / --mcp-http (ApplyVmOptions gave this process's request to SetMcpLaunch): the transport
  // goes in front of the program's arguments, for the McpMain the compiler wrote (or the program did)
  // to read. Without the flag there is no request and nothing here runs beyond this one lookup.
  const bool mcp_launch = ReadMcpLaunch();

  //
  // read float strings
  //
  num_float_strings = ReadCount();
  // Each table is zeroed and handed to the program before it is filled, so a
  // load that stops part way leaves ~StackProgram what was read (no leak).
  FLOAT_VALUE** float_strings = new FLOAT_VALUE*[num_float_strings]();
  program->SetFloatStrings(float_strings, num_float_strings);
  for(i = 0; i < num_float_strings; ++i) {
    const int float_string_length = ReadCount();
    verify.float_lengths.push_back(float_string_length);
    FLOAT_VALUE* float_string = float_strings[i] = new FLOAT_VALUE[float_string_length];
    // copy string
#ifdef _DEBUG
    std::wcout << L"Loaded static float string[" << i << L"]: '";
#endif
    for(int j = 0; j < float_string_length; j++) {
      float_string[j] = ReadDouble();
#ifdef _DEBUG
      std::wcout << float_string[j] << L",";
#endif
    }
#ifdef _DEBUG
    std::wcout << L"'" << std::endl;
#endif
  }

  //
  // read boolean strings
  //
  num_bool_strings = ReadCount();
  bool** bool_strings = new bool* [num_bool_strings]();
  program->SetBoolStrings(bool_strings, num_bool_strings);
  for(i = 0; i < num_bool_strings; ++i) {
    const int bool_string_length = ReadCount();
    verify.bool_lengths.push_back(bool_string_length);
    bool* bool_string = bool_strings[i] = new bool[bool_string_length];
    // copy string
#ifdef _DEBUG
    std::wcout << L"Loaded static bool string[" << i << L"]: '";
#endif
    for(int j = 0; j < bool_string_length; j++) {
      bool_string[j] = ReadByte() ? true : false;
#ifdef _DEBUG
      std::wcout << bool_string[j] << L",";
#endif
    }
#ifdef _DEBUG
    std::wcout << L"'" << std::endl;
#endif
  }


  //
  // read byte strings
  //
  num_byte_strings = ReadCount();
  char** byte_strings = new char*[num_byte_strings]();
  program->SetByteStrings(byte_strings, num_byte_strings);
  for(i = 0; i < num_byte_strings; ++i) {
    const int byte_string_length = ReadCount();
    verify.byte_lengths.push_back(byte_string_length);
    char* byte_string = byte_strings[i] = new char[byte_string_length];
    // copy string
#ifdef _DEBUG
    std::wcout << L"Loaded static byte string[" << i << L"]: '";
#endif
    for(int j = 0; j < byte_string_length; j++) {
      byte_string[j] = ReadByte();
#ifdef _DEBUG
      std::wcout << byte_string[j] << L",";
#endif
    }
#ifdef _DEBUG
    std::wcout << L"'" << std::endl;
#endif
  }

  //
  // read int strings
  //
  num_int_strings = ReadCount();
  INT64_VALUE** int_strings = new INT64_VALUE *[num_int_strings]();
  program->SetIntStrings(int_strings, num_int_strings);
  for(i = 0; i < num_int_strings; ++i) {
    const int int_string_length = ReadCount();
    verify.int_lengths.push_back(int_string_length);
    INT64_VALUE* int_string = int_strings[i] = new INT64_VALUE[int_string_length];
    // copy string
#ifdef _DEBUG
    std::wcout << L"Loaded static int string[" << i << L"]: '";
#endif
    for(int j = 0; j < int_string_length; ++j) {
      int_string[j] = ReadInt64();
#ifdef _DEBUG
      std::wcout << int_string[j] << L",";
#endif
    }
#ifdef _DEBUG
    std::wcout << L"'" << std::endl;
#endif
  }

  //
  // read char strings
  //
  num_char_strings = ReadCount();
  // the program's arguments follow its own strings, and the table counts them
  // too: they were copied with wcsdup and never freed
  const int num_all_char_strings = num_char_strings + (int)arguments.size();
  wchar_t** char_strings = new wchar_t*[num_all_char_strings]();
  program->SetCharStrings(char_strings, num_all_char_strings);
  for(i = 0; i < num_char_strings; ++i) {
    const std::wstring value = ReadString();
    verify.char_lengths.push_back((long)value.size());
    // A character past U+FFFF is a surrogate pair where wchar_t has 16 bits and
    // one character where it has 32. The compiler sized the literal's array in
    // its own characters, and the file may come from the other kind of machine.
    long other_length = (long)value.size();
    for(size_t j = 0; j < value.size(); ++j) {
      const unsigned long unit = (unsigned long)value[j];
      if(sizeof(wchar_t) == 2) {
        if(unit >= 0xD800 && unit <= 0xDBFF && j + 1 < value.size() &&
           (unsigned long)value[j + 1] >= 0xDC00 && (unsigned long)value[j + 1] <= 0xDFFF) {
          --other_length;
          ++j;
        }
      }
      else if(unit > 0xFFFF) {
        ++other_length;
      }
    }
    verify.char_other_lengths.push_back(other_length);
    wchar_t* char_string = char_strings[i] = new wchar_t[value.size() + 1];
    // the whole literal, past any NUL in it: its length is what a copy of it is
    // checked against
    std::copy(value.c_str(), value.c_str() + value.size() + 1, char_string);

#ifdef _DEBUG
    std::wcout << L"Loaded static character string[" << i << L"]: '" << char_string << L"'" << std::endl;
#endif
  }

  // copy command line params
  for(size_t j = 0; j < arguments.size(); ++i, ++j) {
    const std::wstring& value = arguments[j];
    char_strings[i] = new wchar_t[value.size() + 1];
    std::copy(value.c_str(), value.c_str() + value.size() + 1, char_strings[i]);

#ifdef _DEBUG
    std::wcout << L"Loaded static std::string: '" << char_strings[i] << L"'" << std::endl;
#endif
  }

#ifdef _DEBUG
  std::wcout << L"=======================================" << std::endl;
#endif

  // read start class and method ids
  start_class_id = static_cast<int>(ReadInt());
  start_method_id = static_cast<int>(ReadInt());
#ifdef _DEBUG
  std::wcout << L"Program starting point: " << start_class_id << L"," << start_method_id << std::endl;
#endif

  LoadClasses();
  if(mcp_launch) {
    SelectMcpEntry();
  }
  Verify();

  const std::wstring name = L"$Initialization$:";
  StackDclr** dclrs = new StackDclr*[1];
  dclrs[0] = new StackDclr;
  dclrs[0]->name = L"args";
  dclrs[0]->type = OBJ_ARY_PARM;

  init_method = new StackMethod(-1, name, false, false, false, dclrs,  1, 0, 1, NIL_TYPE, nullptr);
  LoadInitializationCode(init_method);
  program->SetInitializationMethod(init_method);
  program->SetStringObjectId(string_cls_id);
}

char* Loader::DecodeImage(const char* data, size_t size, size_t& image_size)
{
  image_size = 0;

  // new format: [uncmp_size:4][zlib...]; old format: raw zlib (CMF byte = 0x78)
  // When size LSB == 0x78, bytes[4..5] disambiguate: compress2(Z_BEST_COMPRESSION)
  // always emits 0x78 0xDA; check (CMF*256+FLG)%31==0 to confirm valid zlib header.
  uint32_t uncmp_hint = 0;
  const char* src;
  uLong src_size;
  const bool zlib_at_4 = size >= 6 &&
                         (uint8_t)data[4] == 0x78 &&
                         (0x78u * 256u + (uint8_t)data[5]) % 31u == 0u;
  if(size > 0 && (uint8_t)data[0] == 0x78 && !zlib_at_4) {
    src = data;
    src_size = (uLong)size;
  }
  else {
    // A file shorter than the size header (an empty or truncated .obe) used to
    // be read four bytes deep regardless, and its zlib length underflowed to
    // nearly 2^64, which sent inflate far past the end of the buffer.
    if(size < sizeof(uncmp_hint)) {
      return nullptr;
    }
    memcpy(&uncmp_hint, data, sizeof(uncmp_hint));
    src = data + sizeof(uncmp_hint);
    src_size = (uLong)(size - sizeof(uncmp_hint));
  }

  uLong dest_len;
  char* out = OutputStream::UncompressZlib(src, src_size, dest_len, uncmp_hint);
  if(!out) {
    return nullptr;
  }
#ifdef _DEBUG
  std::wcout << L"--- file in: compressed=" << size << L", uncompressed=" << dest_len << L" ---" << std::endl;
#endif

  image_size = (size_t)dest_len;
  return out;
}

char* Loader::LoadFileBuffer(std::wstring filename, size_t& buffer_size)
{
  char* buffer;
  std::ifstream in(ToFsPath(filename).c_str(), std::ios_base::in | std::ios_base::binary | std::ios_base::ate);
  if(in.good()) {
    // get file size
    in.seekg(0, std::ios::end);
    buffer_size = (size_t)in.tellg();
    in.seekg(0, std::ios::beg);
    buffer = (char*)calloc(buffer_size + 1, sizeof(char));
    if(!buffer) {
      in.close();
      error << L"Unable to allocate memory for file: '" << filename << L"'" << std::endl;
      LoadFailed();
    }
    in.read(buffer, buffer_size);
    const bool whole = (size_t)in.gcount() == buffer_size;
    // close file
    in.close();
    if(!whole) {
      free(buffer);
      error << L"Unable to read file: '" << filename << L"'" << std::endl;
      LoadFailed();
    }

    size_t image_size = 0;
    char* out = DecodeImage(buffer, buffer_size, image_size);
    free(buffer);
    buffer = nullptr;
    if(!out) {
      error << L"Unable to uncompress file: " << filename << std::endl;
      LoadFailed();
    }

    // Report the DECOMPRESSED length to the caller so every subsequent Read* can
    // be bounds-checked. Previously buffer_size kept the (smaller) compressed
    // size, which made bounds checking impossible.
    buffer_size = image_size;
    return out;
  }
  else {
    error << L"Unable to open file: '" << filename << L"'" << std::endl;
    LoadFailed();
  }

  return nullptr;
}

// Frees a declaration table built by LoadDeclarations; null entries and a null
// table are fine.
static void DeleteDeclarations(StackDclr** dclrs, const int num_dclrs)
{
  if(dclrs) {
    for(int i = 0; i < num_dclrs; ++i) {
      delete dclrs[i];
    }
    delete[] dclrs;
  }
}

// What LoadClasses has read so far. The arrays reach the program only after
// the last class, because SetClasses reads every entry; until then this owns
// them, so a load that stops part way frees what it read rather than leaking
// it (a refused .obe in an embedding host, and the fuzz target, which loads
// millions of them in one process).
//
// Every member starts null: LoadClasses makes the three arrays one after the
// other, and when one of those allocations threw, the destructor read the
// pointers not yet assigned (found by review; an image whose class count asks
// for more memory than there is ended obr with a segmentation fault instead of
// "load error: std::bad_alloc").
struct PartialClasses {
  int num = 0;
  long* hierarchy = nullptr;
  long** interfaces = nullptr;
  StackClass** classes = nullptr;

  ~PartialClasses() {
    if(classes) {
      for(int i = 0; i < num; ++i) {
        delete classes[i];
      }
      delete[] classes;
    }
    if(interfaces) {
      for(int i = 0; i < num; ++i) {
        delete[] interfaces[i];
      }
      delete[] interfaces;
    }
    delete[] hierarchy;
  }
};

// The declaration tables of a class not yet constructed; freed unless released.
struct PartialClassDeclarations {
  StackDclr** cls_dclrs = nullptr;
  int cls_num_dclrs = 0;
  StackDclr** inst_dclrs = nullptr;
  int inst_num_dclrs = 0;
  std::map<int, std::pair<int, StackDclr**> > closures;

  ~PartialClassDeclarations() {
    DeleteDeclarations(cls_dclrs, cls_num_dclrs);
    DeleteDeclarations(inst_dclrs, inst_num_dclrs);
    for(auto& closure : closures) {
      DeleteDeclarations(closure.second.second, closure.second.first);
    }
  }
};

void Loader::LoadClasses()
{
  // ReadCount: a count no larger than the bytes left. A plain ReadInt let a
  // crafted count size these arrays at up to 16 GB (found by the fuzz target).
  const int num_classes = ReadCount();
  // Zeroed, and every id may be stored once: a repeated id used to leave
  // another slot holding whatever the allocator returned, which SetClasses and
  // ~StackProgram then dereferenced (found by the fuzz target).
  PartialClasses loaded;
  loaded.num = num_classes;
  loaded.hierarchy = new long[num_classes]();
  loaded.interfaces = new long*[num_classes]();
  loaded.classes = new StackClass*[num_classes]();
  long* cls_hierarchy = loaded.hierarchy;
  long** cls_interfaces = loaded.interfaces;
  StackClass** classes = loaded.classes;
  class_spaces.assign(num_classes, 0);
  verify.max_called.assign(num_classes, -1);
  verify.called_where.assign(num_classes, std::pair<StackMethod*, long>(nullptr, -1));
  verify.inst_end = 0;
  verify.closure_spaces.clear();
  verify.inst_where = nullptr;
  verify.inst_ip = -1;
  verify.max_type_term = 0;
  verify.type_term_where = nullptr;
  verify.type_term_ip = -1;
  verify.type_terms.clear();

#ifdef _DEBUG
  std::wcout << L"Reading " << num_classes << L" classe(s)..." << std::endl;
#endif

  for(int i = 0; i < num_classes; ++i) {
    // read id and pid
    const int id = static_cast<int>(ReadInt());
    // Validate before any classes[id]/cls_interfaces[id]/cls_hierarchy[id] store:
    // a crafted .obe could otherwise drive an arbitrary-offset heap write.
    if(id < 0 || id >= num_classes) {
      error << L">>> Corrupt bytecode: class id out of range <<<" << std::endl;
      LoadFailed();
    }
    if(classes[id]) {
      error << L">>> Corrupt bytecode: duplicate class id <<<" << std::endl;
      LoadFailed();
    }
    std::wstring name = ReadString();
    const int pid = static_cast<int>(ReadInt());
    std::wstring parent_name = ReadString();

    // read interface ids: none when the count is not positive, as before, and
    // never more than the four-byte ids left in the buffer (a crafted count
    // sized this array at up to 16 GB; found by the fuzz target)
    const int num_interfaces = static_cast<int>(ReadInt());
    if(num_interfaces > 0 && buffer_end && (size_t)num_interfaces > (size_t)(buffer_end - buffer) / sizeof(int32_t)) {
      error << L">>> Corrupt bytecode: invalid interface count <<<" << std::endl;
      LoadFailed();
    }
    if(num_interfaces > 0) {
      long* interfaces = cls_interfaces[id] = new long[num_interfaces + 1];
      int j = 0;
      while(j < num_interfaces) {
        interfaces[j++] = ReadInt();
      }
      interfaces[j] = INF_ENDING;
    }

    const bool is_virtual = ReadByte() != 0;
    const bool is_debug = ReadByte() != 0;
    std::wstring file_name;
    if(is_debug) {
      file_name = ReadString();
    }

    // space
    const int cls_space = static_cast<int>(ReadInt());
    const int inst_space = static_cast<int>(ReadInt());
    class_spaces[id] = cls_space;
    // the word of an instance that holds its own type arguments (-1 for none), and
    // for each of the class's type parameters whether it is 'out' or 'in'
    const int types_slot = static_cast<int>(ReadInt());
    const int num_type_params = static_cast<int>(ReadInt());
    if(num_type_params < 0 || num_type_params > MAX_TYPE_PARAMETERS || (buffer_end && num_type_params > buffer_end - buffer)) {
      error << L">>> Corrupt bytecode: invalid type parameter count <<<" << std::endl;
      LoadFailed();
    }
    std::vector<unsigned char> variance;
    for(int j = 0; j < num_type_params; ++j) {
      const int varies = ReadByte();
      if(varies < 0 || varies > 2) {
        error << L">>> Corrupt bytecode: invalid type parameter variance <<<" << std::endl;
        LoadFailed();
      }
      variance.push_back((unsigned char)varies);
    }
    if(types_slot < -1 || (types_slot > -1 && (inst_space < 0 || types_slot >= inst_space / (int)sizeof(INT64_VALUE)))) {
      error << L">>> Corrupt bytecode: invalid type argument slot <<<" << std::endl;
      LoadFailed();
    }

    PartialClassDeclarations dclrs;

    // read class declarations
    dclrs.cls_num_dclrs = ReadCount();
    dclrs.cls_dclrs = LoadDeclarations(dclrs.cls_num_dclrs, is_debug);

    // read instance declarations
    dclrs.inst_num_dclrs = ReadCount();
    dclrs.inst_dclrs = LoadDeclarations(dclrs.inst_num_dclrs, is_debug);

    // read closure declarations
    const int num_closure_dclrs = ReadCount();
    for(int j = 0; j < num_closure_dclrs; ++j) {
      const int closure_mthd_id = static_cast<int>(ReadInt());
      // read closure declarations
      const int closure_num_dclrs = ReadCount();
      StackDclr** closure_dclrs = LoadDeclarations(closure_num_dclrs, is_debug);
      // add declarations to map; a repeated id replaces the earlier entry, as
      // before, which is now freed rather than lost
      auto found = dclrs.closures.find(closure_mthd_id);
      if(found != dclrs.closures.end()) {
        DeleteDeclarations(found->second.second, found->second.first);
      }
      dclrs.closures[closure_mthd_id] = std::pair<int, StackDclr**>(closure_num_dclrs, closure_dclrs);
    }

    const long types_dclr = TypesDeclaration(name, types_slot, dclrs.inst_dclrs, dclrs.inst_num_dclrs);
    // (a library's declarations have no names: this one is given the compiler's, which
    // every surface of the debugger hides)
    if(types_dclr > -1 && dclrs.inst_dclrs[types_dclr]->name.empty()) {
      dclrs.inst_dclrs[types_dclr]->name = L"#types";
    }

    cls_hierarchy[id] = pid;
    StackClass* cls = new StackClass(id, name, file_name, pid, is_virtual, dclrs.cls_dclrs, dclrs.cls_num_dclrs,
                                     dclrs.inst_dclrs, dclrs.closures, dclrs.inst_num_dclrs, cls_space, inst_space,
                                     is_debug);
    // the class owns the declarations now
    dclrs.cls_dclrs = dclrs.inst_dclrs = nullptr;
    dclrs.closures.clear();
    cls->SetTypeArguments(types_slot, types_dclr, variance);
    // stored before its methods load, so a failure there frees it too
    classes[id] = cls;

#ifdef _DEBUG
    std::wcout << L"Class(" << cls << L"): id=" << id << L"; name='" << name << L"'; parent='"
    << parent_name << L"'; class_bytes=" << cls_space << L"'; instance_bytes="
    << inst_space << std::endl;
#endif

    // load methods
    LoadMethods(cls, is_debug);
  }

  // set class hierarchy and interfaces
  program->SetClasses(classes, num_classes);
  program->SetHierarchy(cls_hierarchy);
  program->SetInterfaces(cls_interfaces);
  loaded.classes = nullptr;
  loaded.interfaces = nullptr;
  loaded.hierarchy = nullptr;

  const int num_types = ReadCount();
  declared_types.clear();
  for(int i = 0; i < num_types; ++i) {
    declared_types.push_back(ReadString());
  }
  if(verify.max_type_term > num_types) {
    VerifyFailed(nullptr, verify.type_term_where, verify.type_term_ip, L"type arguments out of range");
  }
  ResolveDeclaredTypes(classes, num_classes);
  ResolveTypeTerms(classes, num_classes);
}

// Which of a class's instance declarations is the word its instances hold their type
// arguments in, -1 for a class with none. The word is an Int the class declares: the
// collector and the verifier read an instance by its declarations, so one that fell on
// a reference would be followed, and one on half of a function value would split it.
long Loader::TypesDeclaration(const std::wstring& name, long types_slot, StackDclr** dclrs, long num_dclrs)
{
  if(types_slot < 0) {
    return -1;
  }

  long word = 0;
  for(long i = 0; i < num_dclrs && word <= types_slot; ++i) {
    if(word == types_slot && dclrs[i]->type == INT_PARM && !dclrs[i]->is_bool) {
      return i;
    }
    word += dclrs[i]->type == FUNC_PARM ? 2 : 1;
  }
  error << L">>> Invalid bytecode: " << name << L": type argument slot that is not an Int the class declares <<<" << std::endl;
  LoadFailed();

  return -1;
}

// The types that instructions name for the classes they make, cast to and test
// (NEW_OBJ_INST, OBJ_INST_CAST, OBJ_TYPE_OF), once the classes and the list of types
// are read. Each is parsed into the program's table of type descriptors
// (arch/type_desc.h) and the instruction is left with what it needs when it runs:
//   operand3  the type's id, when it is the same wherever the instruction runs
//   operand2  the template plus one, when the type names a type parameter of the
//             method's class and so depends on the instance the method runs on
// and with neither when the type is not known (StackProgram::GetInstructionTypes).
void Loader::ResolveTypeTerms(StackClass** classes, const int num_classes)
{
  // A class below one that holds its type arguments holds them in the same word, and
  // a class that adds the word adds it after its parent's fields: the word is then
  // one index in every class an instance of the declaring class can be.
  long* const hierarchy = program->GetHierarchy();
  for(int i = 0; i < num_classes; ++i) {
    StackClass* cls = classes[i];
    if(!cls) {
      continue;
    }
    StackClass* parent = hierarchy ? program->GetClass(hierarchy[i]) : nullptr;
    if(parent == cls) {
      parent = nullptr;
    }
    const long slot = cls->GetTypesSlot();
    const long above = parent ? parent->GetTypesSlot() : -1;
    if(above > -1 ? slot != above : (slot > -1 && parent && slot * (long)sizeof(size_t) < parent->GetInstanceMemorySize())) {
      VerifyFailed(cls, nullptr, -1, L"type argument slot that is not its parent's");
    }
    // The class that adds the word is one that takes type arguments, and the word is
    // the last field it declares. Any other Int a class named would be a field of the
    // program's, which the serializer would then leave out and the verifier refuse
    // the program's own reads of.
    if(slot > -1 && above < 0 &&
       (cls->GetTypeVariance().empty() || cls->GetTypesDeclaration() != cls->GetNumberInstanceDeclarations() - 1)) {
      VerifyFailed(cls, nullptr, -1, L"type argument slot that is not the last field of a class with type parameters");
    }
  }

  TypeDescTable& table = program->GetTypeDescriptors();
  TypeClasses known;
  known.variance.resize(num_classes);
  for(int i = 0; i < num_classes; ++i) {
    if(classes[i]) {
      known.variance[i] = classes[i]->GetTypeVariance();
    }
  }
  StackProgram* const prgm = program;
  known.class_id = [prgm](const std::wstring& name) {
    StackClass* named = prgm->GetClass(name);
    return named ? named->GetId() : -1L;
  };
  known.is_a = [prgm](long cls, long ancestor) {
    return prgm->IsClassA(cls, ancestor);
  };
  table.SetClasses(known);

  for(size_t i = 0; i < verify.type_terms.size(); ++i) {
    StackMethod* mthd = verify.type_terms[i].first;
    const long ip = verify.type_terms[i].second;
    StackInstr* instr = mthd->GetInstruction(ip);
    const long term = instr->GetOperand2();
    instr->SetOperand2(0);
    instr->SetOperand3(0);
    if(term < 1 || term > (long)declared_types.size()) {
      continue;
    }

    const std::wstring& text = declared_types[term - 1];
    // 'o.$0' beside a cast, 'v->As(T)' in a method of a Box<T : Animal>: the class the
    // instruction names is the parameter's bound, and the object is held to the type
    // argument of the instance the method runs on (MemoryManager::ValidObjectCast)
    if(instr->GetType() == OBJ_INST_CAST && text.size() > 3 && !text.compare(0, 3, L"o.$")) {
      const int parameter = table.ParseTemplate(text);
      if(table.IsMalformed(parameter) || !table.IsOpen(parameter)) {
        VerifyFailed(nullptr, mthd, ip, L"type arguments that are not well formed");
      }
      if(mthd->IsFunction() || mthd->IsLambda()) {
        VerifyFailed(nullptr, mthd, ip, L"a type parameter of the class named where there is no instance");
      }
      if(table.MaxParameter(parameter) >= (int)mthd->GetClass()->GetTypeVariance().size()) {
        VerifyFailed(nullptr, mthd, ip, L"a type parameter named that the method's class does not have");
      }
      if(mthd->GetClass()->GetTypesSlot() > -1) {
        instr->SetOperand2(parameter + 1);
      }
      continue;
    }

    // the type is of the class the instruction names: 'o.Cell<...>' beside Cell's id
    StackClass* named = program->GetClass(instr->GetOperand());
    if(!named) {
      VerifyFailed(nullptr, mthd, ip, L"type arguments for an unknown class");
    }
    const std::wstring& name = named->GetName();
    if(text.size() < name.size() + 3 || text.compare(0, 2, L"o.") || text.compare(2, name.size(), name) || text[name.size() + 2] != L'<') {
      VerifyFailed(nullptr, mthd, ip, L"type arguments of another class than the instruction's");
    }

    const int made = table.ParseTemplate(text);
    if(table.IsMalformed(made)) {
      VerifyFailed(nullptr, mthd, ip, L"type arguments that are not well formed");
    }
    if(table.IsOpen(made)) {
      // A type parameter of the method's class is read from the instance the method
      // runs on. A function has none and a lambda runs on its closure.
      if(mthd->IsFunction() || mthd->IsLambda()) {
        VerifyFailed(nullptr, mthd, ip, L"a type parameter of the class named where there is no instance");
      }
      if(table.MaxParameter(made) >= (int)mthd->GetClass()->GetTypeVariance().size()) {
        VerifyFailed(nullptr, mthd, ip, L"a type parameter named that the method's class does not have");
      }
      // (a class whose instances hold no type arguments: not known)
      if(mthd->GetClass()->GetTypesSlot() > -1) {
        instr->SetOperand2(table.OwnedTemplate(made, mthd->GetClass()->GetId()) + 1);
      }
    }
    else {
      instr->SetOperand3(table.GroundId(made));
    }
    // (nothing to give an instance of a class that holds none)
    if(instr->GetType() == NEW_OBJ_INST && named->GetTypesSlot() < 0) {
      instr->SetOperand2(0);
      instr->SetOperand3(0);
    }
  }
  verify.type_terms.clear();
  verify.type_terms.shrink_to_fit();
}

// What a declaration was given a number for below the class ids: the class it is of
// (a type parameter is of none that is said) and its place in the list
long Loader::ResolveDeclaredType(long cls, int &type_id)
{
  type_id = 0;
  if(cls > DCLR_TYPE_FIRST) {
    return cls;
  }

  const long index = DCLR_TYPE_FIRST - cls;
  if(index >= (long)declared_types.size() || declared_types[index].size() < 3 || declared_types[index].compare(0, 2, L"o.")) {
    error << L">>> Invalid bytecode: a declaration of an unknown type, " << index << L" <<<" << std::endl;
    LoadFailed();
  }
  type_id = (int)index + 1;

  const std::wstring& type = declared_types[index];
  const size_t arguments = type.find(L'<');
  if(arguments == std::wstring::npos) {
    return DCLR_CLASS_UNSAID;
  }
  StackClass* named = program->GetClass(type.substr(2, arguments - 2));
  return named ? named->GetId() : DCLR_CLASS_ABSENT;
}

void Loader::ResolveDeclaredTypes(StackClass** classes, const int num_classes)
{
  auto resolve = [this](StackDclr** dclrs, long num) {
    for(long i = 0; i < num; ++i) {
      if(dclrs[i]->type == FUNC_PARM) {
        dclrs[i]->type_id = dclrs[i]->func_type.find_first_of(L"<$%&") != std::wstring::npos ? 1 : 0;
      }
      else {
        dclrs[i]->cls = ResolveDeclaredType(dclrs[i]->cls, dclrs[i]->type_id);
      }
    }
  };

  for(int i = 0; i < num_classes; ++i) {
    StackClass* cls = classes[i];
    resolve(cls->GetClassDeclarations(), cls->GetNumberClassDeclarations());
    resolve(cls->GetInstanceDeclarations(), cls->GetNumberInstanceDeclarations());
    for(long j = 0; j < cls->GetMethodCount(); ++j) {
      StackMethod* mthd = cls->GetMethods()[j];
      resolve(mthd->GetDeclarations(), mthd->GetNumberDeclarations());
      const std::pair<int, StackDclr**> captures = cls->GetClosureDeclarations((int)mthd->GetId());
      resolve(captures.second, captures.first);
      int type_id = 0;
      const long rtrn_cls = ResolveDeclaredType(mthd->GetReturnClass(), type_id);
      if(mthd->GetReturnFunctionType().find_first_of(L"<$%&") != std::wstring::npos) {
        type_id = 1;
      }
      mthd->SetReturnClass(rtrn_cls, mthd->GetReturnFunctionType(), type_id);
    }
  }
}

// The class beside a declaration, or beside what a method returns: the id of one of
// the program's, or one of the DCLR_CLASS_* values from 'lowest' up
long Loader::ReadDeclaredClass(const int lowest)
{
  const int id = static_cast<int>(ReadInt());
  // (the types are read after the classes: ResolveDeclaredTypes)
  if((id < lowest && id > DCLR_TYPE_FIRST) || id >= (int)class_spaces.size()) {
    error << L">>> Invalid bytecode: a declaration of an unknown class, " << id << L" <<<" << std::endl;
    LoadFailed();
  }

  return id;
}

StackDclr** Loader::LoadDeclarations(const int num_dclrs, const bool is_debug)
{
  StackDclr** dclrs = new StackDclr * [num_dclrs]();
  try {
    for(int j = 0; j < num_dclrs; ++j) {
      // set type: the collector walks frames and objects by these, so an
      // unknown one is refused (verification)
      int type = static_cast<int>(ReadInt());
      // a Bool of a program built with debug symbols is an Int that says so (BOOL_PARM_MARK)
      bool is_bool = false;
      if(is_debug && type == INT_PARM + BOOL_PARM_MARK) {
        type = INT_PARM;
        is_bool = true;
      }
      if(type < CHAR_PARM || type > FUNC_PARM) {
        error << L">>> Invalid bytecode: unknown declaration type " << type << L" <<<" << std::endl;
        LoadFailed();
      }
      // set name
      std::wstring name;
      if(is_debug) {
        name = ReadString();
      }
      dclrs[j] = new StackDclr;
      if(type == FUNC_PARM) {
        dclrs[j]->func_type = ReadString();
      }
      else if(type == OBJ_PARM || type == OBJ_ARY_PARM) {
        dclrs[j]->cls = ReadDeclaredClass(DCLR_CLASS_ABSENT);
      }
      dclrs[j]->name = name;
      dclrs[j]->type = (ParamType)type;
      dclrs[j]->is_bool = is_bool;
    }
  }
  catch(...) {
    DeleteDeclarations(dclrs, num_dclrs);
    throw;
  }

  return dclrs;
}

// What 'obr --mcp' / '--mcp-http' asked of THIS process: "stdio" or "http <host> <port>", empty when
// neither flag was given. ApplyVmOptions sets it (vm_options.h) and the first Load after that takes
// it (TakeMcpLaunch): one request starts one program.
//
// It used to travel in the environment variable OBJECK_MCP, which every process the program starts
// inherits: an 'obr helper.obe' run by a served program (Runtime->Command, CommandOutput) read the
// parent's request, put "stdio" in front of its own arguments and looked for a McpMain instead of
// running its Main. A request is one invocation's, so it stays in the process that parsed the flag;
// the variable is no longer written or read.
static std::wstring& McpLaunchRequest()
{
  static std::wstring request;
  return request;
}

namespace Runtime {
  void SetMcpLaunch(const std::wstring& request)
  {
    McpLaunchRequest() = request;
  }
}

static std::wstring TakeMcpLaunch()
{
  std::wstring request;
  request.swap(McpLaunchRequest());
  return request;
}

// The launch request this load took (Load): adds its words to the program's arguments, first. True
// when there was one.
bool Loader::ReadMcpLaunch()
{
  const std::wstring& request = mcp_launch;
  if(request.empty()) {
    return false;
  }

  std::vector<std::wstring> words;
  size_t start = 0;
  while(start <= request.size()) {
    size_t end = request.find(L' ', start);
    if(end == std::wstring::npos) {
      end = request.size();
    }
    words.push_back(request.substr(start, end - start));
    start = end + 1;
  }
  arguments.insert(arguments.begin(), words.begin(), words.end());
  return true;
}

// How a method's name ends when its one parameter is the argument array, as Main's is:
// "Class:McpMain:o.System.String*,".
static const std::wstring MCP_ENTRY_PARAMETERS = L":o.System.String*,";

// True for the name of a method called McpMain that takes the argument array,
// "Class:McpMain:o.System.String*,": the entry a program writes itself. The name is
// the language's convention for it, as 'Main' is for the program's start; whether the
// method can be started is in its record (SelectMcpEntry).
static bool IsProgramMcpEntryName(const std::wstring& name)
{
  const size_t colon = name.find(L':');
  return colon != std::wstring::npos && name.compare(colon + 1, std::wstring::npos, L"McpMain" + MCP_ENTRY_PARAMETERS) == 0;
}

// Starts the program at its MCP entry instead of its Main. Exactly one must be found,
// because a second would be a second server:
//
//   * 'function : McpMain(args : String[]) ~ Nil', the entry a program writes itself.
//     It wins over the compiler's: it can register several classes.
//   * otherwise the entry the compiler wrote into a class that has an '@tool',
//     '@resource' or '@prompt' function (Parser::GenerateMcpTools), which the method's
//     record marks as such (StackMethod::IsMcpEntry).
//
// Nothing here goes by the shape of a name. The compiler's entry used to be recognized
// by its name, "McpMain_<its own class>", and by the McpTools(McpService) written beside
// it, and a class the program wrote with those two names (a helper that registers tools
// by hand) was counted as a second server: 'obr --mcp' refused a program that has one.
// Before that the prefix "McpMain_" alone decided. A method the compiler did not write
// carries no mark, whatever it is called.
//
// A McpMain(args : String[]) is started only when it is what the initialization code
// can call: a function, with a body, that returns Nil. A method's record says each of
// the three (it did not say function from method, and an instance method named McpMain
// was started with no instance: its first use of '@self' was the VM's Nil-dereference
// error). One that is not is named in the refusal, with the reason. obc refuses the
// same three in a program it knows to be a server (a function in a file with 'use API.MCP',
// or any tagged function in the program: Parser::RefuseMcpEntry, ReportMcpEntries), where the
// line number is; this is what a program that is not one, or a file obc did not write,
// is told.
void Loader::SelectMcpEntry()
{
  StackClass** classes = program->GetClasses();
  const int count = (int)program->GetClassNumber();
  std::vector<std::pair<int, int> > own;        // the program's McpMain
  std::vector<std::pair<int, int> > generated;  // the compiler's, one for each class with tagged functions
  std::vector<std::wstring> own_where;
  std::vector<std::wstring> generated_where;
  std::vector<std::wstring> unusable;           // a McpMain that cannot be started: where and why
  for(int i = 0; i < count; ++i) {
    StackClass* cls = classes[i];
    if(!cls) {
      continue;
    }
    StackMethod** methods = cls->GetMethods();
    for(int j = 0; j < cls->GetMethodCount(); ++j) {
      StackMethod* method = methods[j];
      // a hole in the method table (never from a well-formed .obe) has no name or id to offer
      if(!method) {
        continue;
      }
      const bool is_generated = method->IsMcpEntry();
      if(!is_generated && !IsProgramMcpEntryName(method->GetName())) {
        continue;
      }
      // LoadMethods held a marked entry to all of these but the body, which it had not read
      const wchar_t* why = nullptr;
      if(method->IsVirtual() || method->GetInstructionCount() < 1) {
        why = L"has no body";
      }
      else if(!method->IsFunction()) {
        why = L"is a method, which needs an instance";
      }
      else if(method->GetParamCount() != 1) {
        why = L"does not take the one argument array";
      }
      else if(method->GetReturnName() != L"n") {
        why = L"returns a value";
      }
      if(why) {
        unusable.push_back(cls->GetName() + L" (it " + why + L")");
      }
      else if(is_generated) {
        generated.push_back(std::make_pair((int)cls->GetId(), (int)method->GetId()));
        generated_where.push_back(cls->GetName());
      }
      else {
        own.push_back(std::make_pair((int)cls->GetId(), (int)method->GetId()));
        own_where.push_back(cls->GetName());
      }
    }
  }

  // a McpMain the program wrote wins over the generated ones: it can register several classes
  std::vector<std::pair<int, int> >& found = own.empty() ? generated : own;
  const std::vector<std::wstring>& where = own.empty() ? generated_where : own_where;
  if(found.empty()) {
    error << L"obr --mcp: " << filename << L" has nothing to serve." << std::endl
          << L"	Mark a function with '@tool', '@resource' or '@prompt' in its doc comment (and link -lib mcp)," << std::endl
          << L"	or write 'function : McpMain(args : String[]) ~ Nil' that registers and serves." << std::endl;
    if(!unusable.empty()) {
      error << L"	Not started, because it is not that function: the McpMain of";
      for(size_t i = 0; i < unusable.size(); ++i) {
        error << (i ? L"," : L"") << L" " << unusable[i];
      }
      error << std::endl;
    }
    LoadFailed();
  }
  if(found.size() > 1) {
    error << L"obr --mcp: " << filename << L" has " << found.size() << (own.empty() ? L" servers (one for each class with a tagged function):" : L" McpMain functions:");
    for(size_t i = 0; i < where.size(); ++i) {
      error << L" " << where[i];
    }
    error << std::endl << L"	Serve them from one: write 'function : McpMain(args : String[]) ~ Nil' in one class that calls" << std::endl
          << L"	each class's McpTools(server) and then API.MCP.McpServe->Run(server, args)." << std::endl;
    LoadFailed();
  }
  start_class_id = found[0].first;
  start_method_id = found[0].second;
}

// The parameter words a method's name spells, "Class:Method:o.System.String*,i,f,":
// one for each comma-ended type after the second colon, two for a function type
// ("m.(i,)~i,", whose own parameters are inside its parentheses). -1 when the name
// has no signature part or an unfinished one (StackMethod's constructor refuses
// such a name).
static long SignatureWords(const std::wstring& name)
{
  const size_t first = name.find(L':');
  const size_t second = first == std::wstring::npos ? first : name.find(L':', first + 1);
  // each type ends with a comma, so a signature that does not is not one
  if(second == std::wstring::npos || (second + 1 < name.size() && name.back() != L',')) {
    return -1;
  }

  long words = 0;
  long depth = 0;
  bool at_start = true;
  for(size_t i = second + 1; i < name.size(); ++i) {
    const wchar_t c = name[i];
    if(depth == 0 && at_start) {
      words += (c == L'm' && i + 1 < name.size() && name[i + 1] == L'.') ? 2 : 1;
      at_start = false;
    }
    if(c == L'(') {
      ++depth;
    }
    else if(c == L')') {
      --depth;
    }
    else if(c == L',' && depth == 0) {
      at_start = true;
    }
  }

  return words;
}

void Loader::LoadMethods(StackClass* cls, bool is_debug)
{
  // bounded by the bytes left and zeroed, as LoadClasses does for classes
  const int number = ReadCount();
#ifdef _DEBUG
  std::wcout << L"Reading " << number << L" method(s)..." << std::endl;
#endif

  StackMethod** methods = new StackMethod*[number]();
  // whether a method of this class is marked as the compiler's MCP entry
  bool has_mcp_entry = false;
  try {
    for(int i = 0; i < number; ++i) {
      // id
      const int id = static_cast<int>(ReadInt());
      // Validate before the methods[id] store (crafted .obe → arbitrary heap write).
      if(id < 0 || id >= number) {
        error << L">>> Corrupt bytecode: method id out of range <<<" << std::endl;
        LoadFailed();
      }
      if(methods[id]) {
        error << L">>> Corrupt bytecode: duplicate method id <<<" << std::endl;
        LoadFailed();
      }
      // method type
      const bool is_virtual = ReadByte() != 0;
      // has and/or
      const bool has_and_or = ReadByte() != 0;
      // is lambda expression
      const bool is_lambda = ReadByte() != 0;
      // Is a function; is the 'obr --mcp' entry the compiler wrote for a class with
      // tagged functions (IntermediateMethod::Write). SelectMcpEntry chooses what to
      // start by these two, so each is 0 or 1 and nothing else: a value the compiler
      // never writes is not given a meaning here.
      const int function_flag = ReadByte();
      const int mcp_entry_flag = ReadByte();
      if((function_flag != 0 && function_flag != 1) || (mcp_entry_flag != 0 && mcp_entry_flag != 1)) {
        error << L">>> Invalid bytecode: method flag out of range <<<" << std::endl;
        LoadFailed();
      }
      const bool is_function = function_flag == 1;
      const bool is_mcp_entry = mcp_entry_flag == 1;
      // name
      const std::wstring name = ReadString();
      // return
      const std::wstring rtrn_name = ReadString();
      long rtrn_cls = DCLR_CLASS_UNSAID;
      std::wstring rtrn_func_type;
      if(!rtrn_name.empty() && rtrn_name[0] == L'm') {
        rtrn_func_type = ReadString();
      }
      else if(!rtrn_name.empty() && rtrn_name[0] == L'o') {
        rtrn_cls = ReadDeclaredClass(DCLR_CLASS_ENUM);
      }
      // params
      const int params = static_cast<int>(ReadInt());
      // The compiler's entry is the one shape the initialization code can call: a
      // function that takes the argument array and returns Nil, one to a class
      // (Parser::GenerateMcpTools). A record marked as an entry that is anything else
      // was not written by the compiler; it is refused here, with or without --mcp,
      // rather than started as a method with no instance or with a value left on the
      // stack. (That it has a body is known once its instructions are read, and is
      // checked when an entry is chosen.)
      if(is_mcp_entry) {
        const wchar_t* why = nullptr;
        if(!is_function || is_virtual || is_lambda || params != 1 || rtrn_name != L"n" || !EndsWith(name, MCP_ENTRY_PARAMETERS)) {
          why = L"marked as its class's MCP entry, but not a function that takes the argument array and returns Nil";
        }
        else if(has_mcp_entry) {
          why = L"a second MCP entry in its class";
        }
        if(why) {
          error << L">>> Invalid bytecode: " << name << L": " << why << L" <<<" << std::endl;
          LoadFailed();
        }
        has_mcp_entry = true;
      }
      // space
      const int mem_size = static_cast<int>(ReadInt());
      // read type parameters
      const int num_dclrs = ReadCount();
      StackDclr** dclrs = LoadDeclarations(num_dclrs, is_debug);

      // The parameters are the first declarations, a function-typed one taking two
      // words, so the count is never negative and never beyond the words declared.
      // The JIT sizes its parameter tables by it (found by the loader fuzzer: a
      // count of -255 became a 2^64-entry vector and the process grew until it died).
      long declared_words = num_dclrs;
      for(int j = 0; j < num_dclrs; ++j) {
        if(dclrs[j]->type == FUNC_PARM) {
          ++declared_words;
        }
      }
      if(params < 0 || params > declared_words) {
        DeleteDeclarations(dclrs, num_dclrs);
        error << L">>> Invalid bytecode: parameter count out of range <<<" << std::endl;
        LoadFailed();
      }
      // The frame holds a word for each declared one: the collector walks a frame by
      // the method's declarations, whatever the instructions use (found by the
      // mutation campaign: a frame size changed from 40 to 8 and the collector read
      // four words past the frame as locals).
      if((INT64_VALUE)mem_size < (INT64_VALUE)declared_words * (INT64_VALUE)sizeof(size_t)) {
        DeleteDeclarations(dclrs, num_dclrs);
        error << L">>> Invalid bytecode: " << name << L": frame size below the method's declarations <<<" << std::endl;
        LoadFailed();
      }
      // The count is also the words the method's name spells: every caller pushes
      // them by it, and a virtual call's override is found by the name's ending
      // alone, so two methods that end alike must take the same words.
      const long signature_words = SignatureWords(name);
      if(signature_words >= 0 && signature_words != params) {
        DeleteDeclarations(dclrs, num_dclrs);
        error << L">>> Invalid bytecode: " << name << L": parameter count does not match the method's signature <<<" << std::endl;
        LoadFailed();
      }

      // parse return
      MemoryType rtrn_type = NIL_TYPE;
      switch(rtrn_name[0]) {
      case L'l': // bool
      case L'b': // byte
      case L'c': // character
      case L'i': // int
      case L'o': // object
        rtrn_type = INT_TYPE;
        break;

      case L'f': // float
        if(rtrn_name.size() > 1) {
          rtrn_type = INT_TYPE;
        }
        else {
          rtrn_type = FLOAT_TYPE;
        }
        break;

      case L'n': // nil
        rtrn_type = NIL_TYPE;
        break;

      case L'm': // function
        rtrn_type = FUNC_TYPE;
        break;

      default:
        DeleteDeclarations(dclrs, num_dclrs);
        error << L">>> unknown type: " << rtrn_name[0] << L"(" << (int)rtrn_name[0] << L") <<" << std::endl;
        LoadFailed();
        break;
      }

      StackMethod* mthd;
      try {
        mthd = new StackMethod(id, name, is_virtual, has_and_or, is_lambda, dclrs,
                               num_dclrs, params, mem_size, rtrn_type, cls);
      }
      catch(...) {
        // an unparsable signature throws from the constructor, which then owns nothing
        DeleteDeclarations(dclrs, num_dclrs);
        throw;
      }
      // stored before its statements load, so a failure there frees it too
      methods[id] = mthd;
      mthd->SetReturnName(rtrn_name);
      mthd->SetReturnClass(rtrn_cls, rtrn_func_type);
      mthd->SetEntryKind(is_function, is_mcp_entry);
      // load statements
#ifdef _DEBUG
      std::wcout << L"Method(" << mthd << L"): id=" << id << L"; name='" << name << L"'; return='"
      << rtrn_name << L"'; params=" << params << L"; bytes="
      << mem_size << std::endl;
#endif
      LoadStatements(mthd, is_debug);
    }
  }
  catch(...) {
    for(int i = 0; i < number; ++i) {
      delete methods[i];
    }
    delete[] methods;
    throw;
  }
  cls->SetMethods(methods, number);
}

void Loader::LoadInitializationCode(StackMethod* method)
{
  std::vector<StackInstr> instrs;

  instrs.push_back(StackInstr(-1, arguments.size()));
  // the program's String[] arguments: an array of references
  instrs.push_back(StackInstr(-1, NEW_OBJ_ARY, (long)1));
  instrs.push_back(StackInstr(-1, STOR_LOCL_INT_VAR, 0L, LOCL));

  for(size_t i = 0; i < arguments.size(); ++i) {
    instrs.push_back(StackInstr(-1, arguments[i].size()));
    instrs.push_back(StackInstr(-1, NEW_CHAR_ARY, 1L));
    instrs.push_back(StackInstr(-1, (long)(num_char_strings + i)));
    instrs.push_back(StackInstr(-1, (long)instructions::CPY_CHAR_STR_ARY));
    instrs.push_back(StackInstr(-1, TRAP_RTRN, 3L));

    instrs.push_back(StackInstr(-1, NEW_OBJ_INST, (long)string_cls_id, 0L));
    // note: method ID is position dependent
    instrs.push_back(StackInstr(-1, MTHD_CALL, (long)string_cls_id, 2L, 0L));

    instrs.push_back(StackInstr(-1, i));
    instrs.push_back(StackInstr(-1, LOAD_LOCL_INT_VAR, 0L, LOCL));
    instrs.push_back(StackInstr(-1, STOR_INT_ARY_ELM, 1L, LOCL));
  }

  instrs.push_back(StackInstr(-1, LOAD_LOCL_INT_VAR, 0L, LOCL));
  instrs.push_back(StackInstr(-1, LOAD_INST_MEM));
  instrs.push_back(StackInstr(-1, MTHD_CALL, (long)start_class_id, (long)start_method_id, 0L));
  instrs.push_back(*cached_instrs[RTRN]);

  // copy to contiguous array
  StackInstr* mthd_instrs = new StackInstr[instrs.size()];
  std::copy(instrs.begin(), instrs.end(), mthd_instrs);
  method->SetInstructions(mthd_instrs, (int)instrs.size());
}

void Loader::LoadStatements(StackMethod* method, bool is_debug)
{
  int line_num = -1;
  const unsigned long num_instrs = ReadUnsigned();
  // Each instruction is at least one byte (opcode) in the stream, so a count
  // exceeding the bytes remaining is corrupt -- reject before the allocation.
  if(buffer_end && num_instrs > (size_t)(buffer_end - buffer)) {
    error << L">>> Corrupt bytecode: invalid instruction count <<<" << std::endl;
    LoadFailed();
  }
  StackInstr* mthd_instrs = new StackInstr[num_instrs];
  // the method owns the array from here, so a failure below frees it
  method->SetInstructions(mthd_instrs, static_cast<int>(num_instrs));

  // Verification, as each instruction is read (see Loader::Verify): the
  // operands the reading below relates to the method, its class and the class
  // table. A separate walk over the finished program cost a fifth of the load
  // time on a large one; here the checks ride on the switch that builds the
  // instruction anyway.
  StackClass* cls = method->GetClass();
  const INT64_VALUE mem_size = method->GetMemorySize();
  if(mem_size < 0) {
    VerifyFailed(cls, method, -1, L"negative frame size");
  }
  const INT64_VALUE cls_space = class_spaces[cls->GetId()];
  const long count = (long)num_instrs;
  long slots_until = -1;

  for(unsigned long i = 0; i < num_instrs; ++i) {
    const int type = ReadByte();
    if(is_debug) {
      line_num = static_cast<int>(ReadInt());
    }
    const long ip = (long)i;
    // the slots a JMP_TABLE reads follow it, and nothing else may stand there
    if(ip <= slots_until && type != JMP_TABLE_SLOT) {
      VerifyFailed(cls, method, ip, L"jump table slot missing");
    }

    switch(type) {
    case LOAD_INST_MEM:
      mthd_instrs[i] = StackInstr(line_num, LOAD_INST_MEM);
      break;

    case LOAD_CLS_MEM:
      mthd_instrs[i] = StackInstr(line_num, LOAD_CLS_MEM);
      break;

    case LOAD_INT_LIT:
      mthd_instrs[i] = StackInstr(line_num, ReadInt64());
      break;

    case LOAD_CHAR_LIT:
      mthd_instrs[i] = StackInstr(line_num, LOAD_CHAR_LIT, (long)ReadChar());
      break;

    case TRAP:
    case TRAP_RTRN: {
      const long num_args = ReadInt();
      // the compiler pushes the trap id as a literal just ahead of the trap
      if(num_args < 1 || i == 0 || mthd_instrs[i - 1].GetType() != LOAD_INT_LIT ||
         !IsTrapId(mthd_instrs[i - 1].GetInt64Operand())) {
        VerifyFailed(cls, method, ip, L"trap without a known trap id");
      }
      CheckLiteralCopy(method, mthd_instrs, ip, mthd_instrs[i - 1].GetInt64Operand(), num_args);
      mthd_instrs[i] = StackInstr(line_num, (InstructionType)type, num_args);
    }
      break;

    // the class, and the type arguments it is given there: one of the program's
    // listed types plus one, 0 for none
    case OBJ_INST_CAST: {
      const long to_id = CheckClassId(method, ip, ReadInt());
      mthd_instrs[i] = StackInstr(line_num, OBJ_INST_CAST, to_id, CheckTypeTerm(method, ip, ReadInt()));
    }
      break;

    case LOAD_FLOAT_LIT:
      mthd_instrs[i] = StackInstr(line_num, LOAD_FLOAT_LIT, ReadDouble());
      break;

    case NEW_FLOAT_ARY:
      mthd_instrs[i] = StackInstr(line_num, NEW_FLOAT_ARY, CheckDimension(method, ip, ReadInt()));
      break;

    case NEW_INT_ARY:
      mthd_instrs[i] = StackInstr(line_num, NEW_INT_ARY, CheckDimension(method, ip, ReadInt()));
      break;

    case NEW_OBJ_ARY:
      mthd_instrs[i] = StackInstr(line_num, NEW_OBJ_ARY, CheckDimension(method, ip, ReadInt()));
      break;

    case NEW_BYTE_ARY:
      mthd_instrs[i] = StackInstr(line_num, NEW_BYTE_ARY, CheckDimension(method, ip, ReadInt()));
      break;

    case NEW_CHAR_ARY:
      mthd_instrs[i] = StackInstr(line_num, NEW_CHAR_ARY, CheckDimension(method, ip, ReadInt()));
      break;

    case NEW_OBJ_INST: {
      const long new_id = CheckClassId(method, ip, ReadInt());
      mthd_instrs[i] = StackInstr(line_num, NEW_OBJ_INST, new_id, CheckTypeTerm(method, ip, ReadInt()));
    }
      break;

    case NEW_FUNC_INST: {
      const long space = ReadInt();
      verify.closure_spaces.emplace(space, std::pair<StackMethod*, long>(method, ip));
      mthd_instrs[i] = StackInstr(line_num, NEW_FUNC_INST, space);
    }
      break;

    case LBL:
      mthd_instrs[i] = StackInstr(line_num, LBL, ReadInt());
      break;

    case OBJ_TYPE_OF: {
      const long check_id = CheckClassId(method, ip, ReadInt());
      mthd_instrs[i] = StackInstr(line_num, OBJ_TYPE_OF, check_id, CheckTypeTerm(method, ip, ReadInt()));
    }
      break;

    case LOAD_INT_VAR: {
      const long id = ReadInt();
      const MemoryContext mem_context = (MemoryContext)ReadInt();
      CheckSlot(method, ip, id, mem_context, 1, mem_size, cls_space);
      mthd_instrs[i] = StackInstr(line_num, mem_context == LOCL ? LOAD_LOCL_INT_VAR : LOAD_CLS_INST_INT_VAR, id, mem_context);
    }
      break;

    case LOAD_FUNC_VAR: {
      const long id = ReadInt();
      const MemoryContext mem_context = (MemoryContext)ReadInt();
      CheckSlot(method, ip, id, mem_context, 2, mem_size, cls_space);
      mthd_instrs[i] = StackInstr(line_num, LOAD_FUNC_VAR, id, mem_context);
    }
      break;

    case LOAD_FLOAT_VAR: {
      const long id = ReadInt();
      const MemoryContext mem_context = (MemoryContext)ReadInt();
      CheckSlot(method, ip, id, mem_context, 1, mem_size, cls_space);
      mthd_instrs[i] = StackInstr(line_num, LOAD_FLOAT_VAR, id, mem_context);
    }
      break;

    case STOR_INT_VAR: {
      const long id = ReadInt();
      const MemoryContext mem_context = (MemoryContext)ReadInt();
      CheckSlot(method, ip, id, mem_context, 1, mem_size, cls_space);
      mthd_instrs[i] = StackInstr(line_num, mem_context == LOCL ? STOR_LOCL_INT_VAR : STOR_CLS_INST_INT_VAR, id, mem_context);
    }
      break;

    case STOR_FUNC_VAR: {
      const long id = ReadInt();
      const MemoryContext mem_context = (MemoryContext)ReadInt();
      CheckSlot(method, ip, id, mem_context, 2, mem_size, cls_space);
      mthd_instrs[i] = StackInstr(line_num, STOR_FUNC_VAR, id, mem_context);
    }
      break;

    case STOR_FLOAT_VAR: {
      const long id = ReadInt();
      const long mem_context = ReadInt();
      CheckSlot(method, ip, id, mem_context, 1, mem_size, cls_space);
      mthd_instrs[i] = StackInstr(line_num, STOR_FLOAT_VAR, id, mem_context);
    }
      break;

    case COPY_INT_VAR: {
      const long id = ReadInt();
      const MemoryContext mem_context = (MemoryContext)ReadInt();
      CheckSlot(method, ip, id, mem_context, 1, mem_size, cls_space);
      mthd_instrs[i] = StackInstr(line_num, mem_context == LOCL ? COPY_LOCL_INT_VAR : COPY_CLS_INST_INT_VAR, id, mem_context);
    }
      break;

    case COPY_FLOAT_VAR: {
      const long id = ReadInt();
      const MemoryContext mem_context = (MemoryContext)ReadInt();
      CheckSlot(method, ip, id, mem_context, 1, mem_size, cls_space);
      mthd_instrs[i] = StackInstr(line_num, COPY_FLOAT_VAR, id, mem_context);
    }
      break;

    case LOAD_BYTE_ARY_ELM: {
      const long dim = ReadInt();
      const MemoryContext mem_context = (MemoryContext)ReadInt();
      CheckDimension(method, ip, dim);
      CheckContext(method, ip, mem_context);
      mthd_instrs[i] = StackInstr(line_num, LOAD_BYTE_ARY_ELM, dim, mem_context);
    }
      break;

    case LOAD_CHAR_ARY_ELM: {
      const long dim = ReadInt();
      const MemoryContext mem_context = (MemoryContext)ReadInt();
      CheckDimension(method, ip, dim);
      CheckContext(method, ip, mem_context);
      mthd_instrs[i] = StackInstr(line_num, LOAD_CHAR_ARY_ELM, dim, mem_context);
    }
      break;

    case LOAD_INT_ARY_ELM: {
      const long dim = ReadInt();
      const MemoryContext mem_context = (MemoryContext)ReadInt();
      CheckDimension(method, ip, dim);
      CheckContext(method, ip, mem_context);
      mthd_instrs[i] = StackInstr(line_num, LOAD_INT_ARY_ELM, dim, mem_context);
    }
      break;

    case LOAD_FLOAT_ARY_ELM: {
      const long dim = ReadInt();
      const MemoryContext mem_context = (MemoryContext)ReadInt();
      CheckDimension(method, ip, dim);
      CheckContext(method, ip, mem_context);
      mthd_instrs[i] = StackInstr(line_num, LOAD_FLOAT_ARY_ELM, dim, mem_context);
    }
      break;

    case STOR_BYTE_ARY_ELM: {
      const long dim = ReadInt();
      const MemoryContext mem_context = (MemoryContext)ReadInt();
      CheckDimension(method, ip, dim);
      CheckContext(method, ip, mem_context);
      mthd_instrs[i] = StackInstr(line_num, STOR_BYTE_ARY_ELM, dim, mem_context);
    }
      break;

    case STOR_CHAR_ARY_ELM: {
      const long dim = ReadInt();
      const MemoryContext mem_context = (MemoryContext)ReadInt();
      CheckDimension(method, ip, dim);
      CheckContext(method, ip, mem_context);
      mthd_instrs[i] = StackInstr(line_num, STOR_CHAR_ARY_ELM, dim, mem_context);
    }
      break;

    case STOR_INT_ARY_ELM: {
      const long dim = ReadInt();
      const MemoryContext mem_context = (MemoryContext)ReadInt();
      CheckDimension(method, ip, dim);
      CheckContext(method, ip, mem_context);
      mthd_instrs[i] = StackInstr(line_num, STOR_INT_ARY_ELM, dim, mem_context);
    }
      break;

    case STOR_FLOAT_ARY_ELM: {
      const long dim = ReadInt();
      const long mem_context = ReadInt();
      CheckDimension(method, ip, dim);
      CheckContext(method, ip, mem_context);
      mthd_instrs[i] = StackInstr(line_num, STOR_FLOAT_ARY_ELM, dim, mem_context);
    }
      break;

    case DYN_MTHD_CALL: {
      const long num_params = ReadInt();
      const long rtrn_type = ReadInt();
      // the words the call pops, and what it leaves. An array is left as any other
      // reference (INT_TYPE): the JIT takes no result for one of the array types.
      if(num_params < 0 || (rtrn_type != NIL_TYPE && rtrn_type != INT_TYPE && rtrn_type != FLOAT_TYPE && rtrn_type != FUNC_TYPE)) {
        VerifyFailed(cls, method, ip, L"function call with an unknown return type or a negative parameter count");
      }
      mthd_instrs[i] = StackInstr(line_num, DYN_MTHD_CALL, num_params, rtrn_type);
    }
      break;

    case MTHD_CALL: {
      const long cls_id = CheckClassId(method, ip, ReadInt());
      const long mthd_id = ReadInt();
      const long is_native = ReadInt();
      // The callee may not have loaded yet, so the highest method id named in
      // each class is compared with its method count afterwards (Verify).
      // ASYNC_MTHD_CALL is not checked: it takes its target from the stack.
      if(mthd_id < 0) {
        VerifyFailed(cls, method, ip, L"method id out of range");
      }
      if(mthd_id > verify.max_called[cls_id]) {
        verify.max_called[cls_id] = mthd_id;
        verify.called_where[cls_id] = std::make_pair(method, ip);
      }
      mthd_instrs[i] = StackInstr(line_num, MTHD_CALL, cls_id, mthd_id, is_native);
      // A literal with a NUL in it is made by String->New(chars, 0, length), the
      // length a literal as well: the one the array had (CheckLiteralCopy), right
      // after the copy and ahead of the String's allocation.
      if(cls_id == string_cls_id && i >= 4 && verify.resized_instrs == mthd_instrs && verify.resized_ip == i - 4 &&
         mthd_instrs[i - 3].GetType() == LOAD_INT_LIT && mthd_instrs[i - 3].GetInt64Operand() == 0 &&
         mthd_instrs[i - 2].GetType() == LOAD_INT_LIT && mthd_instrs[i - 2].GetInt64Operand() == verify.resized_from &&
         mthd_instrs[i - 1].GetType() == NEW_OBJ_INST && mthd_instrs[i - 1].GetOperand() == string_cls_id) {
        mthd_instrs[i - 2] = StackInstr(mthd_instrs[i - 2].GetLineNumber(), verify.resized_to);
      }
    }
      break;

    case ASYNC_MTHD_CALL: {
      const long cls_id = ReadInt();
      const long mthd_id = ReadInt();
      const long is_native = ReadInt();
      mthd_instrs[i] = StackInstr(line_num, ASYNC_MTHD_CALL, cls_id, mthd_id, is_native);
    }
      break;

    case JMP: {
      const long label = CheckTarget(method, ip, ReadInt(), count);
      const long cond = ReadInt();
      mthd_instrs[i] = StackInstr(line_num, JMP, label, cond);
      // unconditional, on false or on true: the interpreter and the JIT each read
      // any other value their own way
      if(cond < -1 || cond > 1) {
        VerifyFailed(cls, method, ip, L"jump with an unknown condition");
      }
    }
      break;

    case TRY_START: {
      const long handler = CheckTarget(method, ip, ReadInt(), count);
      const long cond = ReadInt();
      mthd_instrs[i] = StackInstr(line_num, TRY_START, handler, cond);
    }
      break;

      //
      // Start: instruction caching
      //
    case SHL_INT:
    case SHR_INT:
    case BIT_AND_INT:
    case BIT_OR_INT:
    case BIT_XOR_INT:
    case BIT_NOT_INT:
    case OR_INT:
    case AND_INT:
    case SWAP_INT:
    case ADD_INT:
    case SUB_INT:
    case MUL_INT:
    case DIV_INT:
    case MOD_INT:
    case EQL_INT:
    case NEQL_INT:
    case LES_INT:
    case GTR_INT:
    case LES_EQL_INT:
    case GTR_EQL_INT:
    case CEIL_FLOAT:
    case TRUNC_FLOAT:
    case FLOR_FLOAT:
    case SIN_FLOAT:
    case COS_FLOAT:
    case TAN_FLOAT:
    case SQRT_FLOAT:
    case RAND_FLOAT:
    case ADD_FLOAT:
    case SUB_FLOAT:
    case MUL_FLOAT:
    case DIV_FLOAT:
    case MOD_FLOAT:
    case EQL_FLOAT:
    case NEQL_FLOAT:
    case LES_EQL_FLOAT:
    case GTR_EQL_FLOAT:
    case LES_FLOAT:
    case GTR_FLOAT:
    case ASIN_FLOAT:
    case ACOS_FLOAT:
    case ATAN_FLOAT:
    case LOG2_FLOAT:
    case CBRT_FLOAT:
    case ATAN2_FLOAT:
    case COSH_FLOAT:
    case SINH_FLOAT:
    case TANH_FLOAT:
    case ACOSH_FLOAT:
    case ASINH_FLOAT:
    case ATANH_FLOAT:
    case LOG_FLOAT:
    case ROUND_FLOAT:
    case EXP_FLOAT:
    case LOG10_FLOAT:
    case POW_FLOAT:
    case GAMMA_FLOAT:
    case NAN_INT:
    case INF_INT:
    case NEG_INF_INT:
    case NAN_FLOAT:
    case INF_FLOAT:
    case NEG_INF_FLOAT:
    case F2I:
    case I2F:
    case S2I:
    case S2F:
    case I2S:
    case F2S:
    case LOAD_ARY_SIZE:
    case EXT_LIB_LOAD:
    case EXT_LIB_UNLOAD:
    case EXT_LIB_FUNC_CALL:
    case THREAD_JOIN:
    case THREAD_SLEEP:
    case THREAD_MUTEX:
    case CRITICAL_START:
    case CRITICAL_END:
    case TRY_END:
    case CPY_BYTE_ARY:
    case CPY_CHAR_ARY:
    case CPY_INT_ARY:
    case CPY_FLOAT_ARY:
    case POP_INT:
    case POP_FLOAT:
    case RTRN:
    case ZERO_BYTE_ARY:
    case ZERO_CHAR_ARY:
    case ZERO_INT_ARY:
    case ZERO_FLOAT_ARY:
      mthd_instrs[i] = *cached_instrs[type];
      break;
      //
      // End: instruction caching
      //

    case JMP_TABLE: {
      const long base = ReadInt();
      const long range = ReadInt();
      const long default_ip = CheckTarget(method, ip, ReadInt(), count);
      // 'range' slots follow the header; the selector picks one
      if(range < 0 || range >= count - ip) {
        VerifyFailed(cls, method, ip, L"jump table larger than the method");
      }
      slots_until = ip + range;
      mthd_instrs[i] = StackInstr(line_num, JMP_TABLE, base, range, default_ip);
    }
      break;

    case JMP_TABLE_SLOT: {
      const long target_ip = CheckTarget(method, ip, ReadInt(), count);
      mthd_instrs[i] = StackInstr(line_num, JMP_TABLE_SLOT, target_ip);
    }
      break;

    case LIB_OBJ_INST_CAST:
      error << L">>> unsupported instruction for executable: LIB_OBJ_INST_CAST <<<" << std::endl;
      LoadFailed();

    case LIB_NEW_OBJ_INST:
      error << L">>> unsupported instruction for executable: LIB_NEW_OBJ_INST <<<" << std::endl;
      LoadFailed();

    case LIB_MTHD_CALL:
      error << L">>> unsupported instruction for executable: LIB_MTHD_CALL <<<" << std::endl;
      LoadFailed();

    default:
      // said only in debug builds before: a release obr exited 1 without a word
      error << L">>> Corrupt bytecode: unknown instruction: id=" << type << L" <<<" << std::endl;
      LoadFailed();
      break;
    }
  }


  // Every jump lands just past a LBL (StackInstr::JumpTargetIndex). The interpreter
  // and the AMD64 JIT resume at the target index, the ARM64 JIT keys on the LBL one
  // before it (JumpTargetLabelIndex); they agree only while that instruction is a LBL.
  for(long j = 0; j < count; ++j) {
    const StackInstr& jump = mthd_instrs[j];
    long target = -1;
    switch(jump.GetType()) {
    case JMP:
    case TRY_START:
    case JMP_TABLE_SLOT:
      target = jump.JumpTargetIndex();
      break;

    case JMP_TABLE:
      target = jump.JumpDefaultTargetIndex();
      break;

    default:
      continue;
    }
    if(target < 1 || mthd_instrs[target - 1].GetType() != LBL) {
      VerifyFailed(cls, method, j, L"jump target is not just past a label");
    }
  }

  CheckParameterStores(method, mthd_instrs, count);

  // Control must not run past the last instruction: the interpreter would read
  // the word after the array.
  if(count > 0) {
    const StackInstr& last = mthd_instrs[count - 1];
    if(last.GetType() != RTRN && !(last.GetType() == JMP && last.GetOperand2() < 0)) {
      VerifyFailed(cls, method, count - 1, L"the method can run past its last instruction");
    }
  }
}

//
// Verification: checks made as a program loads, before any of it runs: per
// instruction in LoadStatements (the helpers below), and for the whole program
// in Verify. Loading proves the file is well formed; these relate each operand to
// the program it is part of, the checks docs/SECURITY_MODEL.md listed as
// missing, so a crafted .obe is refused instead of steering the interpreter
// outside the method, the frame or the class tables. Each rule holds for every
// program the toolchain compiles (all of programs/regression, which links the
// shipped libraries); a program that breaks one was not written by obc.
//
// Not checked: operand-stack depth. A trap pops as many words as its own id
// says, so a depth bound needs a per-trap table the compiler and the VM do not
// share yet.
//

// The Traps enum's first and last ids (core/shared/traps.h), which it derives from the
// trap table (core/shared/trap_table.h), so a trap added there is accepted here.
static const INT64_VALUE FIRST_TRAP = instructions::TRAPS_FIRST_ID;
static const INT64_VALUE LAST_TRAP = instructions::TRAPS_LAST_ID;

// The ids a program may push ahead of TRAP or TRAP_RTRN: the Traps enum, and the
// instruction ids the compiler writes as trap ids (check_trap_handlers.py keeps
// this list whole: every id IntermediateEmitter::EmitSystemDirective writes).
static bool IsTrapId(const INT64_VALUE id)
{
  if(id >= FIRST_TRAP && id <= LAST_TRAP) {
    return true;
  }

  switch(id) {
  case instructions::SET_SIGNAL:
  case instructions::RAISE_SIGNAL:
    return true;

  default:
    return false;
  }
}

void Loader::VerifyFailed(StackClass* cls, StackMethod* mthd, long ip, const wchar_t* why)
{
  error << L">>> Invalid bytecode: ";
  if(mthd) {
    error << mthd->GetName();
  }
  else if(cls) {
    error << cls->GetName();
  }
  else {
    error << L"the program";
  }
  if(ip >= 0) {
    error << L", instruction " << ip;
  }
  error << L": " << why << L" <<<" << std::endl;
  LoadFailed();
}

void Loader::CheckSlot(StackMethod* mthd, long ip, INT64_VALUE id, long context, int width,
                       INT64_VALUE mem_size, INT64_VALUE cls_space)
{
  if(id < 0) {
    VerifyFailed(nullptr, mthd, ip, L"negative variable id");
  }
  switch(context) {
  case LOCL:
    // the frame is mem_size + 2 words, and a local is mem[id + 1]
    if(id + width > mem_size + 1) {
      VerifyFailed(nullptr, mthd, ip, L"local variable id beyond the frame");
    }
    break;

  case CLS:
    if((id + width) * (INT64_VALUE)sizeof(size_t) > cls_space) {
      VerifyFailed(nullptr, mthd, ip, L"class variable id beyond the class's memory");
    }
    break;

  case INST:
    // compared with the largest object once every class has loaded (Verify)
    if((id + width) * (INT64_VALUE)sizeof(size_t) > verify.inst_end) {
      verify.inst_end = (id + width) * (INT64_VALUE)sizeof(size_t);
      verify.inst_where = mthd;
      verify.inst_ip = ip;
    }
    break;

  default:
    VerifyFailed(nullptr, mthd, ip, L"unknown memory context");
  }
}

void Loader::CheckContext(StackMethod* mthd, long ip, long context)
{
  if(context != LOCL && context != INST && context != CLS) {
    VerifyFailed(nullptr, mthd, ip, L"unknown memory context");
  }
}

long Loader::CheckDimension(StackMethod* mthd, long ip, long dimension)
{
  if(dimension < 1) {
    VerifyFailed(nullptr, mthd, ip, L"array dimension below one");
  }
  return dimension;
}

long Loader::CheckClassId(StackMethod* mthd, long ip, long id)
{
  if(id < 0 || id >= (long)verify.max_called.size()) {
    VerifyFailed(nullptr, mthd, ip, L"class id out of range");
  }
  return id;
}

// The type arguments an instruction names for the class it makes, casts to or
// tests: one of the program's listed types plus one, 0 for none. The list is read
// after the classes, so the highest one named is checked there (LoadClasses).
long Loader::CheckTypeTerm(StackMethod* mthd, long ip, long term)
{
  if(term < 0) {
    VerifyFailed(nullptr, mthd, ip, L"type arguments out of range");
  }
  if(term > verify.max_type_term) {
    verify.max_type_term = term;
    verify.type_term_where = mthd;
    verify.type_term_ip = ip;
  }
  if(term > 0) {
    verify.type_terms.push_back(std::make_pair(mthd, ip));
  }
  return term;
}

// A literal array is a new array filled from one of the constant tables by a
// trap, which copies as many elements as the array holds from the table entry
// its argument names, with no bound on either (TrapProcessor::CpyCharStrAry and
// its kin). The compiler writes one shape, checked whole here: the dimensions
// as literals, the allocation, the entry's index, the trap id, the trap. So the
// entry exists and holds at least the elements the array asks for. (Found by
// the mutation campaign: one changed literal read past a string's end, or
// indexed the table of strings far outside it.)
void Loader::CheckLiteralCopy(StackMethod* mthd, StackInstr* instrs, long ip, INT64_VALUE trap_id, long num_args)
{
  const std::vector<long>* lengths = nullptr;
  InstructionType allocation = NEW_INT_ARY;
  switch(trap_id) {
  case instructions::CPY_CHAR_STR_ARY:
    lengths = &verify.char_lengths;
    allocation = NEW_CHAR_ARY;
    break;

  case instructions::CPY_INT_STR_ARY:
    lengths = &verify.int_lengths;
    allocation = NEW_INT_ARY;
    break;

  case instructions::CPY_BOOL_STR_ARY:
    lengths = &verify.bool_lengths;
    allocation = NEW_BYTE_ARY;
    break;

  case instructions::CPY_BYTE_STR_ARY:
    lengths = &verify.byte_lengths;
    allocation = NEW_BYTE_ARY;
    break;

  case instructions::CPY_FLOAT_STR_ARY:
    lengths = &verify.float_lengths;
    allocation = NEW_FLOAT_ARY;
    break;

  case instructions::CPY_CHAR_STR_ARYS:
    // an array of strings: its elements are on the stack under the dimensions,
    // one for each word the trap takes beyond the array and its own id
    allocation = NEW_OBJ_ARY;
    break;

  default:
    return;
  }

  // instrs[ip - 1] is the trap id; the table index (none for an array of strings)
  // and the allocation stand before it
  long at = ip - 2;
  INT64_VALUE index = 0;
  if(lengths) {
    if(num_args != 3 || at < 0 || instrs[at].GetType() != LOAD_INT_LIT) {
      VerifyFailed(nullptr, mthd, ip, L"literal copy without a literal's index");
    }
    index = instrs[at].GetInt64Operand();
    if(index < 0 || index >= (INT64_VALUE)lengths->size()) {
      VerifyFailed(nullptr, mthd, ip, L"literal copy from an index outside the constant table");
    }
    --at;
  }
  if(at < 0 || instrs[at].GetType() != allocation) {
    VerifyFailed(nullptr, mthd, ip, L"literal copy without its array allocation");
  }
  const long dimensions = instrs[at].GetOperand();
  if(dimensions < 1 || dimensions > at) {
    VerifyFailed(nullptr, mthd, ip, L"literal copy without its array dimensions");
  }
  // A string literal's array was sized by the compiler in its own characters. In
  // a file from a machine of the other character width a literal with a character
  // past U+FFFF asks for that machine's length: one too many for each such
  // character (the load was refused), or one too few (the text lost its end).
  // Exactly that length, and no other, is replaced by the length the literal has
  // here; any other size is judged as before.
  if(trap_id == instructions::CPY_CHAR_STR_ARY && dimensions == 1 && instrs[at - 1].GetType() == LOAD_INT_LIT) {
    const INT64_VALUE length = verify.char_lengths[(size_t)index];
    const INT64_VALUE asked = instrs[at - 1].GetInt64Operand();
    if(asked != length && asked == verify.char_other_lengths[(size_t)index]) {
      instrs[at - 1] = StackInstr(instrs[at - 1].GetLineNumber(), length);
      verify.resized_instrs = instrs;
      verify.resized_ip = ip;
      verify.resized_from = asked;
      verify.resized_to = length;
    }
  }
  // the elements the array holds: the product of its dimensions
  INT64_VALUE elements = 1;
  for(long d = 1; d <= dimensions; ++d) {
    const StackInstr& size = instrs[at - d];
    if(size.GetType() != LOAD_INT_LIT || size.GetInt64Operand() < 0 || size.GetInt64Operand() > 0x7fffffff) {
      VerifyFailed(nullptr, mthd, ip, L"literal copy without its array dimensions");
    }
    elements *= size.GetInt64Operand();
    if(elements > 0x7fffffff) {
      VerifyFailed(nullptr, mthd, ip, L"literal copy larger than its literal");
    }
  }
  if(lengths) {
    if(elements > (*lengths)[(size_t)index]) {
      VerifyFailed(nullptr, mthd, ip, L"literal copy larger than its literal");
    }
  }
  else if(elements != num_args - 2) {
    VerifyFailed(nullptr, mthd, ip, L"string array literal whose size is not its element count");
  }
}

// A method begins by storing its parameters, one instruction for each (a function
// value's two words go with one STOR_FUNC_VAR). The JIT compiles that prologue
// without looking at what the instructions are (JitAmd64::ProcessParameters), so
// a method that begins another way was compiled into code that read registers it
// had not loaded (found by the mutation campaign: a parameter count changed, or a
// first store dropped).
void Loader::CheckParameterStores(StackMethod* mthd, StackInstr* instrs, long count)
{
  if(count < 1) {
    return;
  }
  const long params = mthd->GetParamCount();
  long words = 0;
  long ip = 0;
  while(words < params) {
    if(ip >= count) {
      VerifyFailed(nullptr, mthd, ip - 1, L"the method does not begin by storing its parameters");
    }
    const StackInstr& store = instrs[ip];
    switch(store.GetType()) {
    case STOR_LOCL_INT_VAR:
    case COPY_LOCL_INT_VAR:
      ++words;
      break;

    case STOR_FLOAT_VAR:
    case COPY_FLOAT_VAR:
      if(store.GetOperand2() != LOCL) {
        VerifyFailed(nullptr, mthd, ip, L"the method does not begin by storing its parameters");
      }
      ++words;
      break;

    case STOR_FUNC_VAR:
      if(store.GetOperand2() != LOCL) {
        VerifyFailed(nullptr, mthd, ip, L"the method does not begin by storing its parameters");
      }
      words += 2;
      break;

    default:
      VerifyFailed(nullptr, mthd, ip, L"the method does not begin by storing its parameters");
    }
    ++ip;
  }
  if(words != params) {
    VerifyFailed(nullptr, mthd, ip - 1, L"the method does not begin by storing its parameters");
  }
}

long Loader::CheckTarget(StackMethod* mthd, long ip, long target, long count)
{
  if(target < 0 || target >= count) {
    VerifyFailed(nullptr, mthd, ip, L"jump target outside the method");
  }
  return target;
}

void Loader::CheckDeclaredSize(StackClass* cls, StackDclr** dclrs, long count, INT64_VALUE bytes, const wchar_t* why)
{
  INT64_VALUE words = 0;
  for(long i = 0; i < count; ++i) {
    words += dclrs[i]->type == FUNC_PARM ? 2 : 1;
  }
  if(bytes < 0 || bytes < words * (INT64_VALUE)sizeof(size_t)) {
    VerifyFailed(cls, nullptr, -1, why);
  }
  // nor above them: with a declaration taken out the ones after it name the wrong
  // words, and a number is marked as an object (found by the mutation campaign)
  if(bytes > words * (INT64_VALUE)sizeof(size_t)) {
    VerifyFailed(cls, nullptr, -1, L"class or instance size above what the class declares");
  }
}

// The checks that need the whole program, run once every class has loaded;
// each instruction was checked as LoadStatements read it.
void Loader::Verify()
{
  const long num_classes = program->GetClassNumber();
  StackClass** classes = program->GetClasses();
  long* hierarchy = program->GetHierarchy();
  long** interfaces = program->GetInterfaces();

  // An instance field is read from whatever object is on the stack, and the
  // compiler addresses a field through a holder class whose own layout can be
  // smaller (System.$Byte), so the bound is the largest object any class makes.
  // What a function value captures is read the same way: a lambda that used more
  // variables than the largest class has fields was refused. How large that memory
  // can be is what the lambdas declare, not what an instruction asks for: with the
  // operand believed, one NEW_FUNC_INST of 2 GB let any field of any object pass.
  INT64_VALUE max_inst_space = 0;
  std::set<long> captures;
  for(long i = 0; i < num_classes; ++i) {
    for(const auto& closure : classes[i]->GetClosures()) {
      long words = 0;
      for(int j = 0; j < closure.second.first; ++j) {
        words += closure.second.second[j]->type == FUNC_PARM ? 2 : 1;
      }
      captures.insert(words * (long)sizeof(size_t));
    }
  }
  for(const auto& space : verify.closure_spaces) {
    // (which lambda it is made for is settled per method: ref_map.h, CheckFunctions)
    if(space.first < 1 || captures.find(space.first) == captures.end()) {
      VerifyFailed(nullptr, space.second.first, space.second.second, L"function value memory of a size that no lambda captures");
    }
    if(space.first > max_inst_space) {
      max_inst_space = space.first;
    }
  }
  for(long i = 0; i < num_classes; ++i) {
    if(classes[i]->GetInstanceMemorySize() > max_inst_space) {
      max_inst_space = classes[i]->GetInstanceMemorySize();
    }
  }
  if(verify.inst_end > max_inst_space) {
    VerifyFailed(nullptr, verify.inst_where, verify.inst_ip, L"instance variable id beyond every object's memory");
  }

  for(long i = 0; i < num_classes; ++i) {
    StackClass* cls = classes[i];
    if(hierarchy[i] < -1 || hierarchy[i] >= num_classes) {
      VerifyFailed(cls, nullptr, -1, L"parent class id out of range");
    }
    // An object is allocated with the size its class record gives, and the
    // collector walks it by the class's instance declarations (a function value
    // is two words): a size below them had it read past the object (found by the
    // mutation campaign: an instance size changed to 0, or to -1).
    CheckDeclaredSize(cls, cls->GetInstanceDeclarations(), cls->GetNumberInstanceDeclarations(),
                      cls->GetInstanceMemorySize(), L"instance size below the class's instance declarations");
    CheckDeclaredSize(cls, cls->GetClassDeclarations(), cls->GetNumberClassDeclarations(),
                      class_spaces[i], L"class size below the class's declarations");
    if(interfaces[i]) {
      // -1 marks an interface that was not linked in
      for(long* inf = interfaces[i]; *inf != INF_ENDING; ++inf) {
        if(*inf < -1 || *inf >= num_classes) {
          VerifyFailed(cls, nullptr, -1, L"interface id out of range");
        }
      }
    }
    // the highest method id any MTHD_CALL names in this class
    if(verify.max_called[i] >= cls->GetMethodCount()) {
      VerifyFailed(nullptr, verify.called_where[i].first, verify.called_where[i].second, L"method id out of range");
    }
  }

  // the entry point, and String's constructor, which the initialization code
  // calls (method 2) once per program argument
  StackClass* start_cls = program->GetClass(start_class_id);
  if(!start_cls || !start_cls->GetMethod(start_method_id) || start_cls->GetMethod(start_method_id)->GetInstructionCount() < 1) {
    VerifyFailed(nullptr, nullptr, -1, L"the start method does not exist");
  }
  // the initialization code passes it the argument array and nothing else
  if(start_cls->GetMethod(start_method_id)->GetParamCount() != 1) {
    VerifyFailed(nullptr, start_cls->GetMethod(start_method_id), -1, L"the start method does not take one parameter");
  }
  StackClass* string_cls = program->GetClass(string_cls_id);
  if(!arguments.empty() && (!string_cls || string_cls->GetMethodCount() < 3)) {
    VerifyFailed(nullptr, nullptr, -1, L"the String class id is out of range");
  }
  // The VM makes its own strings (an error's text, a system property, an
  // argument) as instances of this class, and fills them as a System.String is
  // laid out: an id that names another class had it write past a smaller object
  // (found by the mutation campaign: one byte of the header changed).
  if(!string_cls || string_cls->GetName() != L"System.String") {
    VerifyFailed(nullptr, nullptr, -1, L"the String class id does not name System.String");
  }
  // (nothing in the program calls it, so no call holds the parameter to its declaration)
  StackMethod* start_mthd = start_cls->GetMethod(start_method_id);
  if(start_mthd->GetNumberDeclarations() < 1 || start_mthd->GetDeclarations()[0]->type != OBJ_ARY_PARM ||
     start_mthd->GetDeclarations()[0]->cls != string_cls->GetId()) {
    VerifyFailed(nullptr, start_mthd, -1, L"the start method does not take a String[]");
  }

  // The operand stack, per method. Every instruction above checked its own operands;
  // none of that says what is on the stack when it runs. The reference map the JIT
  // builds (arch/ref_map.h) walks every path of a method and refuses one that pops
  // an empty stack, that reaches a join at two heights, or that reads through a
  // non-zero integer literal as an array or object. The interpreter trusts the stack: an instruction that
  // pops what was never pushed reads below the operand stack (found by the loader
  // fuzzer: a STOR_FUNC_VAR, a conditional JMP and a two-index array load, each
  // with the one operand changed).
  //
  // OBJECK_STACK_DEPTH_OUT=<file> appends a line for every method verified, its
  // name, a tab and the most words its operand stack stands above its arguments
  // ('?' where the walk did not finish). obc writes the same lines under the same
  // variable from its own count (compiler/stack_depth.h), which is what lets it
  // report a method the limit below refuses while the source is at hand; the two
  // files of one program must be equal (programs/regression/check_stack_depth.py).
  std::ofstream depth_out;
  {
#ifdef _WIN32
    char* value = nullptr;
    size_t length = 0;
    if(_dupenv_s(&value, &length, "OBJECK_STACK_DEPTH_OUT") == 0 && value && *value) {
      depth_out.open(value, std::ios::app | std::ios::binary);
    }
    free(value);
#else
    const char* value = getenv("OBJECK_STACK_DEPTH_OUT");
    if(value && *value) {
      depth_out.open(value, std::ios::app | std::ios::binary);
    }
#endif
  }
  VerifyContext context;
  context.declared_types = &declared_types;
  for(long i = 0; i < num_classes; ++i) {
    StackClass* cls = classes[i];
    for(long j = 0; j < cls->GetMethodCount(); ++j) {
      StackMethod* mthd = cls->GetMethod(j);
      // an interface or virtual declaration has no body and is never entered
      if(!mthd || mthd->GetInstructionCount() < 1) {
        continue;
      }
      std::wstring why;
      long where = -1;
      const bool refuse = RefMap::Verify(program, mthd, &context, why, where);
      if(refuse) {
        VerifyFailed(cls, mthd, where, why.c_str());
      }
      if(depth_out.is_open()) {
        const std::wstring& name = mthd->GetName();
        depth_out << UnicodeToBytes(name) << '\t';
        if(context.map->growth < 0) {
          depth_out << '?';
        }
        else {
          depth_out << context.map->growth;
        }
        depth_out << '\n';
      }
    }
  }

  for(long i = 0; i < num_classes; ++i) {
    std::wstring why;
    if(RefMap::VerifyClass(classes[i], &context, why)) {
      VerifyFailed(classes[i], nullptr, -1, why.c_str());
    }
  }

  // A method that reads its instance is called on an instance of its class. Which
  // methods do is known now: one that only hands the instance on reads it when
  // the method it hands it to does.
  // (Only a call that failed the class test asks, so a program without one, and
  // every program when the class rules are off, skips this.)
  if(context.receiver_checks.empty()) {
    return;
  }
  for(bool changed = true; changed; ) {
    changed = false;
    for(size_t at = 0; at < context.hands_on.size(); ++at) {
      VerifyContext::MethodFacts& facts = context.methods[context.hands_on[at]];
      if(facts.reads_self) {
        continue;
      }
      for(uint32_t i = facts.hands_first; i < facts.hands_end; ++i) {
        const long to = context.handed[i];
        if(to >= 0 && context.methods[to].reads_self) {
          facts.reads_self = true;
          changed = true;
          break;
        }
      }
    }
  }
  for(size_t i = 0; i < context.receiver_checks.size(); ++i) {
    const VerifyContext::ReceiverCheck& check = context.receiver_checks[i];
    const long callee = context.MethodRow(program, check.callee);
    if(callee >= 0 && context.methods[callee].reads_self) {
      VerifyFailed(nullptr, check.caller, check.ip, L"a method called on an object of another class");
    }
  }
}
