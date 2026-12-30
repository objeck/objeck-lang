/***************************************************************************
 * Loads and links pre-compiled library (.obl) files into a program.
 *
 * This file has two distinct responsibilities:
 *
 * 1. Library loading — deserializes binary .obl bytecode into in-memory
 *    class and method structures. ReadStatement() walks every instruction
 *    in every library method, reading the correct number of bytes per opcode
 *    to advance the buffer pointer. Every opcode must have a case here or
 *    the parser loses its position and exits silently with code 1.
 *
 * 2. Reference resolution — patches program references (LIB_MTHD_CALL,
 *    LIB_NEW_OBJ_INST, etc.) to the correct class/method IDs from the
 *    loaded libraries.
 *
 * NOTE: When adding a new opcode, ReadStatement() in this file must be
 * updated alongside emit.cpp (Write), loader.cpp (LoadStatements), and
 * dispatch.cpp (handler + table). Missing this case is a silent failure.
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
 * - Neither the name of the Objeck team nor the names of its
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

#include "linker.h"
#include "types.h"

#include "../shared/instrs.h"
#include "../shared/version.h"

#include <set>

#ifdef _DIAG_LIB
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#endif

using namespace instructions;

#ifdef _DIAG_LIB
/****************************
 * Library loading in the language server (#1236, phase 1 of
 * docs/INCREMENTAL_ANALYSIS_DESIGN.md)
 *
 * The diagnostics library analyzes a fresh program for every edit, and each
 * analysis loaded lang.obl and every listed library again. Two things make that
 * cheaper, and neither is compiled into obc:
 *
 * 1. Inflated bytes are cached per process, keyed by the library's path and
 *    checked against its compressed bytes. A library is still read from disk on
 *    every load, which is cheap, but inflated only when those bytes differ from
 *    the cached ones, so a rebuilt library is never served stale whatever its
 *    size or timestamp. Each load gets its own copy and frees it as before.
 *
 * 2. A library method's instructions are not built. They feed code generation
 *    and nothing else (intermediate.cpp, which this library does not compile),
 *    and building and freeing them was most of a library's load time. The
 *    instructions are still read, so the reader keeps its place, but the names
 *    they carry are skipped rather than decoded.
 *
 * OBJECK_LSP_NO_CACHE=1 turns both off, as it turns off the server's program
 * cache, so that it gives the previous behaviour as a reference.
 * OBJECK_LSP_LIB_CACHE_VERIFY=1 inflates again on every cache hit and reports
 * any difference on stderr; with it or OBJECK_LSP_TIMING=1 every load is
 * reported as an "[lsp-lib-cache]" line.
 ****************************/
namespace {
  struct InflatedLibrary {
    std::string compressed;
    std::string inflated;
  };

  std::mutex inflated_mutex;
  std::unordered_map<std::wstring, std::shared_ptr<const InflatedLibrary> > inflated_libraries;

  // the first character of a variable's value; '\0' when it is unset or empty
  char EnvFirst(const char* name)
  {
#ifdef _WIN32
    size_t len = 0; char buf[64];
    if(getenv_s(&len, buf, sizeof(buf), name) == 0 && len > 1) {
      return buf[0];
    }
    return '\0';
#else
    const char* found = std::getenv(name);
    return found ? found[0] : '\0';
#endif
  }

  bool LibraryCacheEnabled()
  {
    static const bool enabled = EnvFirst("OBJECK_LSP_NO_CACHE") != '1';
    return enabled;
  }

  bool LibraryCacheVerify()
  {
    static const bool verify = EnvFirst("OBJECK_LSP_LIB_CACHE_VERIFY") == '1';
    return verify;
  }

  // as diags.cpp reads OBJECK_LSP_TIMING
  bool LibraryCacheReport()
  {
    static const bool report = [] {
      const char timing = EnvFirst("OBJECK_LSP_TIMING");
      return LibraryCacheVerify() || (timing != '\0' && timing != '0');
    }();
    return report;
  }

  char* CopyOf(const std::string& bytes)
  {
    char* copy = static_cast<char*>(malloc(bytes.size() > 0 ? bytes.size() : 1));
    if(copy && !bytes.empty()) {
      memcpy(copy, bytes.data(), bytes.size());
    }
    return copy;
  }
}

// Whether a library method's instructions are built (see above).
static bool KeepLibraryInstructions()
{
  return !LibraryCacheEnabled();
}
#else
static bool KeepLibraryInstructions()
{
  return true;
}
#endif

/****************************
 * Inflates a library file's bytes. The caller frees the result; nullptr if
 * they do not inflate.
 ****************************/
static char* InflateLibrary(const char* buffer, size_t buffer_size, unsigned long& dest_len)
{
  // new format: [uncmp_size:4][zlib...]; old format: raw zlib (CMF byte = 0x78)
  // When size LSB == 0x78, bytes[4..5] disambiguate: compress2(Z_BEST_COMPRESSION)
  // always emits 0x78 0xDA; check (CMF*256+FLG)%31==0 to confirm valid zlib header.
  uint32_t uncmp_hint = 0;
  // too short to hold even the size prefix and a zlib header: nothing to inflate
  if(!buffer || buffer_size < 6) {
    return nullptr;
  }
  const char* src;
  unsigned long src_size;
  const bool zlib_at_4 = buffer_size >= 6 &&
                          static_cast<uint8_t>(buffer[4]) == 0x78 &&
                          (0x78u * 256u + static_cast<uint8_t>(buffer[5])) % 31u == 0u;
  if(static_cast<uint8_t>(buffer[0]) == 0x78 && !zlib_at_4) {
    src = buffer;
    src_size = static_cast<unsigned long>(buffer_size);
  } else {
    memcpy(&uncmp_hint, buffer, sizeof(uncmp_hint));
    src = buffer + sizeof(uncmp_hint);
    src_size = static_cast<unsigned long>(buffer_size - sizeof(uncmp_hint));
  }

  dest_len = 0;
  char* out = OutputStream::UncompressZlib(src, src_size, dest_len, uncmp_hint);
#ifdef _DEBUG
  if(out) {
    GetLogger() << L"--- file in: compressed=" << buffer_size << L", uncompressed=" << dest_len << L" ---" << std::endl;
  }
#endif

  return out;
}

/****************************
 * Creates associations with instructions
 * that reference library classes
 ****************************/
void Linker::ResloveExternalClass(LibraryClass* klass)
{
  const std::map<const std::wstring, LibraryMethod*>& methods = klass->GetMethods();
  for(auto& mthd_pair : methods) {
    const std::vector<LibraryInstr*>& instrs = mthd_pair.second->GetInstructions();
    for(size_t j = 0; j < instrs.size(); ++j) {
      LibraryInstr* instr = instrs[j];
      // check library call
      switch(instr->GetType()) {
        // test
      case LIB_NEW_OBJ_INST:
      case LIB_OBJ_INST_CAST:
      // a class tested with TypeOf, or whose function is taken as a value, is used too:
      // left out, it has no id (-1), so the test is written with a class id the VM
      // refuses at load and the function value is written as 0, which reads as Nil
      case LIB_OBJ_TYPE_OF:
      case LIB_FUNC_DEF:
      case LIB_MTHD_CALL: {
        LibraryClass* lib_klass = SearchClassLibraries(instr->GetOperand5());
        if(lib_klass) {
          if(!lib_klass->GetCalled()) {
            lib_klass->SetCalled(true);
            ResloveExternalClass(lib_klass);
          }
        }
        else {
          ReportUnresolvedClass(instr->GetOperand5());
        }
      }
        break;

      default:
        break;
      }
    }
  }

}

void Linker::ResloveExternalClasses()
{
  // all libraries
  for(auto& lib_pair : libraries) {
    // all classes
    const std::vector<LibraryClass*>& classes = lib_pair.second->GetClasses();
    for(size_t i = 0; i < classes.size(); ++i) {
      // all methods
      if(classes[i]->GetCalled()) {
        ResloveExternalClass(classes[i]);
      }
    }
  }
}

void Linker::ResolveExternalMethodCalls()
{
  // all libraries
  for(auto& lib_pair : libraries) {
    // all classes
    const std::vector<LibraryClass*>& classes = lib_pair.second->GetClasses();
    for(size_t i = 0; i < classes.size(); ++i) {
      // all methods
      const std::map<const std::wstring, LibraryMethod*>& methods = classes[i]->GetMethods();
      for(auto& mthd_pair : methods) {
        const std::vector<LibraryInstr*>& instrs = mthd_pair.second->GetInstructions();
        for(size_t j = 0; j < instrs.size(); ++j) {
          LibraryInstr* instr = instrs[j];

          switch(instr->GetType()) {
            // NEW_OBJ_INST
          case LIB_NEW_OBJ_INST: {
            LibraryClass* lib_klass = SearchClassLibraries(instr->GetOperand5());
            if(lib_klass) {
              instr->SetType(instructions::NEW_OBJ_INST);
              instr->SetOperand(lib_klass->GetId());
            }
            else {
              ReportUnresolvedClass(instr->GetOperand5());
            }
          }
            break;

          case LIB_OBJ_TYPE_OF: {
            LibraryClass* lib_klass = SearchClassLibraries(instr->GetOperand5());
            if(lib_klass) {
              instr->SetType(instructions::OBJ_TYPE_OF);
              instr->SetOperand(lib_klass->GetId());
            }
            else {
              ReportUnresolvedClass(instr->GetOperand5());
            }
          }
            break;

          case LIB_OBJ_INST_CAST: {
            LibraryClass* lib_klass = SearchClassLibraries(instr->GetOperand5());
            if(lib_klass) {
              instr->SetType(instructions::OBJ_INST_CAST);
              instr->SetOperand(lib_klass->GetId());
            }
            else {
              ReportUnresolvedClass(instr->GetOperand5());
            }
          }
            break;

            // MTHD_CALL
          case instructions::LIB_MTHD_CALL: {
            LibraryClass* lib_klass = SearchClassLibraries(instr->GetOperand5());
            if(lib_klass) {
              LibraryMethod* lib_method = lib_klass->GetMethod(instr->GetOperand6());
              if(lib_method) {
                instr->SetType(instructions::MTHD_CALL);
                instr->SetOperand(lib_klass->GetId());
                instr->SetOperand2(lib_method->GetId());
              }
              else {
                throw CompilerFatal(L"Error: Unable to resolve external library method: '" + instr->GetOperand6() + L"'; check library path");
              }
            }
            else {
              ReportUnresolvedClass(instr->GetOperand5());
            }
          }
            break;

          case instructions::LIB_FUNC_DEF: {
            LibraryClass* lib_klass = SearchClassLibraries(instr->GetOperand5());
            if(lib_klass) {
              LibraryMethod* lib_method = lib_klass->GetMethod(instr->GetOperand6());
              if(lib_method) {
                // this pass walks every library class, called or not; a class nothing calls has
                // no id (-1) and is never emitted, so the value it would carry is unused
                const int lib_cls_id = (int)lib_method->GetLibraryClass()->GetId();
                const INT64_VALUE lib_method_cls_id = (lib_cls_id < 0 || lib_method->GetId() < 0) ? 0 :
                  PackFunctionValue(lib_cls_id, (int)lib_method->GetId());
                instr->SetType(instructions::LOAD_INT_LIT);
                instr->SetOperand7(lib_method_cls_id);
              }
              else {
                throw CompilerFatal(L"Error: Unable to resolve external library method: '" + instr->GetOperand6() + L"'; check library path");
              }
            }
            else {
              ReportUnresolvedClass(instr->GetOperand5());
            }
          }
            break;

          default:
            break;
          }
        }
      }
    }
  }
}

// The three GetAll*Map getters return by REFERENCE. They used to return by
// value, and the lazy cache below only avoids rebuilding the map -- not copying
// it, which happened on every single call: every node, and every wstring key.
//
// Search{Alias,Class,Enum}Libraries then copied the whole map to perform ONE
// lookup, and took `uses` by value on top of that. context.cpp calls them from
// 75 sites, so a large share of name resolution was spent duplicating the
// library class map. A sampling profile of a 4,087-line application put
// hash<wstring, LibraryAlias*> at 20.4% of total compile time, with
// RtlAllocateHeap/RtlFreeHeap/memcpy adding ~30% more.
//
// Returning a reference is safe because each map is built once, on first use,
// and never mutated afterwards -- the only writes are the builders below.
const std::unordered_map<std::wstring, LibraryAlias*>& Linker::GetAllAliasesMap()
{
  if(all_aliases_map.empty()) {
    std::vector<LibraryAlias*> aliases = GetAllAliases();
    for(size_t i = 0; i < aliases.size(); ++i) {
      LibraryAlias* klass = aliases[i];
      all_aliases_map[klass->GetName()] = klass;
    }
  }

  return all_aliases_map;
}

// get all libraries
std::vector<Library*> Linker::GetAllUsedLibraries()
{
  std::vector<Library*> used_libraries;

  for(auto& pair : libraries) {
    Library* library = pair.second;
    const std::vector<LibraryClass*>& classes = library->GetClasses();

    bool add_library = false;
    for(size_t i = 0; !add_library && i < classes.size(); ++i) {
      if(classes[i]->GetCalled()) {
        add_library = true;
      }
    }

    if(add_library) {
      used_libraries.push_back(library);
    }
  }

  return used_libraries;
}

std::vector<LibraryAlias*> Linker::GetAllAliases()
{
  if(all_aliases.empty()) {
    for(auto& pair : libraries) {
      std::vector<LibraryAlias*> aliases = pair.second->GetAliases();
      for(size_t i = 0; i < aliases.size(); ++i) {
        all_aliases.push_back(aliases[i]);
      }
    }
  }

  return all_aliases;
}

const std::unordered_map<std::wstring, LibraryClass*>& Linker::GetAllClassesMap()
{
  if(all_classes_map.empty()) {
    std::vector<LibraryClass*> klasses = GetAllClasses();
    for(size_t i = 0; i < klasses.size(); ++i) {
      LibraryClass* klass = klasses[i];
      all_classes_map[klass->GetName()] = klass;
    }
  }

  return all_classes_map;
}

std::vector<LibraryClass*> Linker::GetAllClasses()
{
  if(all_classes.empty()) {
    std::map<const std::wstring, Library*>::iterator iter;
    for(iter = libraries.begin(); iter != libraries.end(); ++iter) {
      const std::vector<LibraryClass*>& classes = iter->second->GetClasses();
      for(size_t i = 0; i < classes.size(); ++i) {
        all_classes.push_back(classes[i]);
      }
    }
  }

  return all_classes;
}

const std::unordered_map<std::wstring, LibraryEnum*>& Linker::GetAllEnumsMap()
{
  if(all_enums_map.empty()) {
    std::vector<LibraryEnum*> enums = GetAllEnums();
    for(size_t i = 0; i < enums.size(); ++i) {
      LibraryEnum* klass = enums[i];
      all_enums_map[klass->GetName()] = klass;
    }
  }

  return all_enums_map;
}

std::vector<LibraryEnum*> Linker::GetAllEnums()
{
  if(all_enums.empty()) {
    std::map<const std::wstring, Library*>::iterator iter;
    for(iter = libraries.begin(); iter != libraries.end(); ++iter) {
      std::vector<LibraryEnum*> enums = iter->second->GetEnums();
      for(size_t i = 0; i < enums.size(); ++i) {
        all_enums.push_back(enums[i]);
      }
    }
  }

  return all_enums;
}

LibraryClass* Linker::SearchClassLibraries(const std::wstring& name, const std::vector<std::wstring>& uses)
{
  const std::unordered_map<std::wstring, LibraryClass*>& klass_map = GetAllClassesMap();
  std::unordered_map<std::wstring, LibraryClass*>::const_iterator hit = klass_map.find(name);
  LibraryClass* klass = hit != klass_map.end() ? hit->second : nullptr;
  if(klass) {
    return klass;
  }

  std::wstring qualified; // one buffer for every "use.Name" probe: a miss used to allocate a string per use
  for(size_t i = 0; i < uses.size(); ++i) {
    qualified.assign(uses[i]);
    qualified += L'.';
    qualified += name;
    hit = klass_map.find(qualified);
    klass = hit != klass_map.end() ? hit->second : nullptr;
    if(klass) {
      return klass;
    }
  }

  return nullptr;
}

bool Linker::HasBundleName(const std::wstring& name)
{
  std::map<const std::wstring, Library*>::iterator iter;
  for(iter = libraries.begin(); iter != libraries.end(); ++iter) {
    if(iter->second->HasBundleName(name)) {
      return true;
    }
  }

  return false;
}

LibraryEnum* Linker::SearchEnumLibraries(const std::wstring& name, const std::vector<std::wstring>& uses)
{
  const std::unordered_map<std::wstring, LibraryEnum*>& enum_map = GetAllEnumsMap();
  std::unordered_map<std::wstring, LibraryEnum*>::const_iterator hit = enum_map.find(name);
  LibraryEnum* eenum = hit != enum_map.end() ? hit->second : nullptr;
  if(eenum) {
    return eenum;
  }

  std::wstring qualified; // one buffer for every "use.Name" probe: a miss used to allocate a string per use
  for(size_t i = 0; i < uses.size(); ++i) {
    qualified.assign(uses[i]);
    qualified += L'.';
    qualified += name;
    hit = enum_map.find(qualified);
    eenum = hit != enum_map.end() ? hit->second : nullptr;
    if(eenum) {
      return eenum;
    }
  }

  return nullptr;
}

// Reports an unusable '@alias' by throwing CompilerFatal.
//
// The message this replaces named neither the file it searched nor the aliases
// it did find, so a typo, a group missing from configobjk.ini, and a
// configobjk.ini that was never read all produced one sentence -- whose only
// advice was to check an environment variable that is usually not the problem.
[[noreturn]] static void ReportUnknownAlias(const std::wstring& file_ref, const std::wstring& config_file_path,
                               const std::map<std::wstring, std::vector<std::pair<std::wstring, std::wstring>>>& lib_aliases)
{
  std::wostringstream msg;
  msg << L"Unknown library alias: '" << file_ref << L"'." << std::endl;

  if(lib_aliases.empty()) {
    msg << L"\tNo alias groups were read from '" << config_file_path << L"'." << std::endl;
    msg << L"\tCheck that the file exists, and that 'OBJECK_LIB_PATH' refers to the library directory.";
  }
  else {
    msg << L"\tGroups defined in '" << config_file_path << L"':";
    for(const auto& alias : lib_aliases) {
      msg << L' ' << alias.first;
    }
  }

  throw CompilerFatal(msg.str());
}

// Names the libraries that define 'cls_name' but were NOT linked.
//
// Probing is safe: the linker's class caches (all_classes, all_classes_map)
// are built only from 'libraries' (see GetAllClasses), so a Library opened
// here and never inserted there cannot reach them. ~Library frees what it
// owns, so the probe cleans up after itself.
//
// Only reached on a path that is already fatal, so the cost of opening every
// unlinked .obl is irrelevant. One caveat worth knowing: a .obl built by a
// different toolchain exits inside Load(), so a stale library in the path
// replaces this diagnosis with a version-mismatch one -- which is itself the
// more useful message, and since #1010 it names which side is stale.
std::vector<std::wstring> Linker::LibrariesDefining(const std::wstring& cls_name)
{
  return UnlinkedLibrariesWhere([&cls_name](Library& probe) { return probe.GetClass(cls_name) != nullptr; });
}

// The same probe for a bundle: 'use Query.Structured;' with query.obl missing from -lib is
// the commonest mistake, and the undefined-bundle error used to leave the library unnamed.
std::vector<std::wstring> Linker::LibrariesDefiningBundle(const std::wstring& bundle_name)
{
  return UnlinkedLibrariesWhere([&bundle_name](Library& probe) { return probe.HasBundleName(bundle_name); });
}

// The libraries in the library path that were not linked and that 'defines' accepts.
std::vector<std::wstring> Linker::UnlinkedLibrariesWhere(const std::function<bool(Library&)>& defines)
{
  std::vector<std::wstring> hits;

  const std::wstring lib_path = GetLibraryPath();
  const std::vector<std::wstring> entries = ListDir(lib_path);

  for(const std::wstring& name : entries) {
    if(!frontend::EndsWith(name, L".obl")) {
      continue;
    }

    const std::wstring file_path = lib_path + name;
    if(libraries.find(file_path) != libraries.end()) {
      continue;   // linked already, so it is not what is missing
    }

    Library probe(file_path);
    probe.Load();
    if(defines(probe)) {
      hits.push_back(name.substr(0, name.size() - 4));
    }
  }

  return hits;
}

// Reports an unresolvable class (by throwing CompilerFatal), naming the library that would
// supply it. 'check library path' was the whole of the old advice, which is
// true and unactionable: the path is usually right and one library is
// missing from -lib. The @web alias shipped broken for exactly this reason,
// and this message would have named net_server.obl on the first run.
void Linker::ReportUnresolvedClass(const std::wstring& cls_name)
{
  std::wostringstream msg;
  msg << L"Error: Unable to resolve external library class: '" << cls_name << L"'." << std::endl;

  // probing opens every unlinked library, and a stale one fails there; the
  // command line used to have printed the line above before that happened
  std::vector<std::wstring> supplying;
  try {
    supplying = LibrariesDefining(cls_name);
  }
  catch(const CompilerFatal& probe_failure) {
    throw CompilerFatal(msg.str() + probe_failure.Message());
  }

  if(supplying.empty()) {
    msg << L"\tNo library in '" << GetLibraryPath() << L"' defines it.";
  }
  else {
    msg << L"\tAdd it with '-lib ";
    for(size_t i = 0; i < supplying.size(); ++i) {
      if(i) {
        msg << L',';
      }
      msg << supplying[i];
    }
    msg << L"'";
  }

  throw CompilerFatal(msg.str());
}

void Linker::Load([[maybe_unused]] bool is_lib)
{
#ifdef _DEBUG
  GetLogger() << L"--------- Linking Libraries ---------" << std::endl;
#endif

  // set library path
  const std::wstring lib_path = GetLibraryPath();
  const std::wstring config_file_path = lib_path + L"configobjk.ini";;
  std::map<std::wstring, std::vector<std::pair<std::wstring, std::wstring>>> lib_aliases = ParseIni(config_file_path);

  // parses library path
  if(master_path.size() > 0) {
    size_t offset = 0;
    size_t index = master_path.find(',');
    while(index != std::wstring::npos) {
      // load library
      std::wstring file_ref = master_path.substr(offset, index - offset);
      if(!file_ref.empty()) {
        // check for alias
        // No '!is_lib' here. The guard that used to sit on this branch made an
        // alias expand or not depending on its POSITION: the final-entry path a
        // few lines below never had it, so with -tar lib '@std' worked alone and
        // last, while '@std,misc' tried to open a file named '@std.obl'. Both
        // branches arrived in the same commit (1b7d261ac9), so the difference was
        // an oversight rather than a rule -- nothing documents aliases as exe-only.
        if(file_ref[0] == L'@') {
          if(!lib_aliases.empty()) {
            auto lib_section_aliases = lib_aliases.find(file_ref);
            if(lib_section_aliases != lib_aliases.end()) {
              auto lib_name_value = lib_section_aliases->second;
              for(const auto& derived_lib : lib_name_value) {
                std::wstring file_path = lib_path + derived_lib.first;
                if(!frontend::EndsWith(file_path, L".obl")) {
                  file_path += L".obl";
                }

                std::unique_ptr<Library> library(new Library(file_path));
                library->Load();
                libraries.insert(std::pair<std::wstring, Library*>(file_path, library.release()));
                paths.push_back(std::move(file_path));
              }
            }
            else {
              ReportUnknownAlias(file_ref, config_file_path, lib_aliases);
            }
          }
          else {
            ReportUnknownAlias(file_ref, config_file_path, lib_aliases);
          }
        }
        else {
          std::wstring file_path = lib_path + file_ref;
          if(!frontend::EndsWith(file_path, L".obl")) {
            file_path += L".obl";
          }
          std::unique_ptr<Library> library(new Library(file_path));
          library->Load();
          // insert library
          libraries.insert(std::pair<std::wstring, Library*>(file_path, library.release()));
          std::vector<std::wstring>::iterator found = find(paths.begin(), paths.end(), file_path);
          if(found == paths.end()) {
            paths.push_back(std::move(file_path));
          }
        }

        // update
        offset = index + 1;
        index = master_path.find(',', offset);
      }
      else {
        ++index;
      }
    }
    // insert library
    const std::wstring file_ref = master_path.substr(offset, master_path.size());
    if(!file_ref.empty()) {
      std::wstring file_path = lib_path + file_ref;

      const bool is_alias = file_ref[0] == L'@';
      if(is_alias && !lib_aliases.empty()) {
        auto lib_section_aliases = lib_aliases.find(file_ref);
        if(lib_section_aliases != lib_aliases.end()) {
          auto lib_name_value = lib_section_aliases->second;
          for(const auto& derived_lib : lib_name_value) {
            std::wstring file_path = lib_path + derived_lib.first;
            if(!frontend::EndsWith(file_path, L".obl")) {
              file_path += L".obl";
            }

            std::unique_ptr<Library> library(new Library(file_path));
            library->Load();
            libraries.insert(std::pair<std::wstring, Library*>(file_path, library.release()));
            paths.push_back(std::move(file_path));
          }
        }
        else {
          ReportUnknownAlias(file_ref, config_file_path, lib_aliases);
        }
      }
      else {
        if(!frontend::EndsWith(file_path, L".obl")) {
          file_path += L".obl";
        }

        std::unique_ptr<Library> library(new Library(file_path));
        library->Load();
        libraries.insert(std::pair<std::wstring, Library*>(file_path, library.release()));
        paths.push_back(file_path);
      }
#ifdef _DEBUG
      GetLogger() << L"--------- End Linking ---------" << std::endl;
#endif
    }
  }
}

std::map<std::wstring, std::vector<std::pair<std::wstring, std::wstring>>> Linker::ParseIni(const std::wstring& filename) {
  std::map<std::wstring, std::vector<std::pair<std::wstring, std::wstring>>> values;

  std::wifstream file_reader(ToFsPath(filename).c_str());
  if(file_reader.good()) {
    std::wstring section_title;
    std::vector <std::pair<std::wstring, std::wstring>> section_names_values;

    std::wstring line;
    while(std::getline(file_reader, line)) {
      line = TrimNameValue(line);

      if(!line.empty() && line[0] != '#') {
        if(line.front() == L'[' && line.back() == L']') {
          if(!section_names_values.empty()) {
            values[section_title] = section_names_values;
            section_names_values.clear();
          }

          section_title = line.substr(1, line.size() - 2);
          section_title = TrimNameValue(section_title);
        }
        else {
          const size_t index = line.find(L'=');
          if(index != std::wstring::npos) {
            std::wstring name = line.substr(0, index);
            name = TrimNameValue(name);

            std::wstring value = line.substr(index + 1, line.size() - index - 1);
            value = TrimNameValue(value);

            std::pair<std::wstring, std::wstring> name_value(name, value);
            section_names_values.push_back(std::move(name_value));
          }
          else {
            std::wstring name = TrimNameValue(line);
            name = TrimNameValue(name);

            std::pair<std::wstring, std::wstring> name_value(name, std::wstring());
            section_names_values.push_back(std::move(name_value));
          }
        }
      }
    }

    if(!section_names_values.empty()) {
      values[section_title] = std::move(section_names_values);
    }
  }
  file_reader.close();

  return values;
}

const std::wstring Linker::TrimNameValue(const std::wstring& name_value) {
  if(name_value.empty()) {
    return L"";
  }

  // trim leading whitespace
  size_t name_value_start = 0;
  while(name_value_start < name_value.size() && std::isspace(name_value.at(name_value_start))) {
    name_value_start++;
  }

  // all whitespace
  if(name_value_start >= name_value.size()) {
    return L"";
  }

  // trim trailing whitespace
  size_t name_value_end = name_value.size();
  while(name_value_end > name_value_start && std::isspace(name_value.at(name_value_end - 1))) {
    name_value_end--;
  }

  return name_value.substr(name_value_start, name_value_end - name_value_start);
}


/****************************
 * LibraryClass class
 ****************************/
LibraryClass::LibraryClass(const std::wstring& n, const std::wstring& p, const std::vector<std::wstring> i, bool is, bool ip, const std::vector<std::wstring> g,
                           bool v, const int cs, const int in, backend::IntermediateDeclarations* ce, backend::IntermediateDeclarations* ie,
                           std::map<std::wstring, backend::IntermediateDeclarations*> le, Library* l, const std::wstring& fn, bool d)
{
  id = -1;
  name = n;
  parent_name = p;
  interface_names = i;
  generic_name_types = g;
  is_interface = is;
  is_public = ip;
  is_virtual = v;
  cls_space = cs;
  inst_space = in;
  cls_entries = ce;
  inst_entries = ie;
  lib_closure_entries = le;
  library = l;
  is_generic = false;
  generic_interface = nullptr;

  for(size_t i = 0; i < generic_name_types.size(); ++i) {
    const std::wstring generic_name_type = generic_name_types[i];
    size_t end = generic_name_type.find(L'|');
    if(end != std::wstring::npos) {
      const std::wstring generic_name = generic_name_type.substr(0, end);
      std::wstring concrete_name;
      end++;
      if(end < generic_name_type.size()) {
        concrete_name = generic_name_type.substr(end, generic_name_type.size() - end);
      }

      // The bound segment may carry a trailing "|out"/"|in" variance marker. Split
      // it off so the bound itself stays clean; absence means invariant (default).
      frontend::GenericVariance variance = frontend::GENERIC_INVARIANT;
      const size_t var_sep = concrete_name.find(L'|');
      if(var_sep != std::wstring::npos) {
        const std::wstring var_str = concrete_name.substr(var_sep + 1);
        concrete_name = concrete_name.substr(0, var_sep);
        if(var_str == L"out") {
          variance = frontend::GENERIC_COVARIANT;
        }
        else if(var_str == L"in") {
          variance = frontend::GENERIC_CONTRAVARIANT;
        }
      }

      LibraryClass* generic_lib_class = new LibraryClass(generic_name, concrete_name);
      generic_lib_class->SetVariance(variance);
      generic_classes.push_back(generic_lib_class);
    }
  }

  // force runtime linking of these classes
  if(name == L"System.Introspection.Class" ||
     name == L"System.Introspection.Method" ||
     name == L"System.Introspection.DataType") {
    was_called = true;
  }
  else {
    was_called = false;
  }
  is_debug = d;
  file_name = fn;
}

/****************************
 * Returns all children related
 * to this class.
 ****************************/
std::vector<LibraryClass*> LibraryClass::GetLibraryChildren()
{
  if(!lib_children.size()) {
    std::map<const std::wstring, const std::wstring> hierarchies = library->GetHierarchies();
    for(auto& pair : hierarchies) {
      if(pair.second == name) {
        lib_children.push_back(library->GetClass(pair.first));
      }
    }
  }

  return lib_children;
}

std::map<backend::IntermediateDeclarations*, std::pair<std::wstring, int>> LibraryClass::CopyClosureEntries()
{
  std::map<backend::IntermediateDeclarations*, std::pair<std::wstring, int> > closure_entries;

  for(auto& lambda_pair : lib_closure_entries) {
    const std::wstring lib_mthd_name = lambda_pair.first;
    LibraryMethod* lib_method = GetMethod(lib_mthd_name);
    if(!lib_method) {
      throw CompilerFatal(L"Internal compiler error: Invalid method name.");
    }
    backend::IntermediateDeclarations* dclr = lambda_pair.second;
    closure_entries[dclr] = std::pair<std::wstring, int>(lib_mthd_name, lib_method->GetId());
  }

  return closure_entries;
}

std::vector<LibraryMethod*> LibraryClass::GetUnqualifiedMethods(const std::wstring& n)
{
  std::vector<LibraryMethod*> results;
  std::pair<std::multimap<const std::wstring, LibraryMethod*>::iterator,
  std::multimap<const std::wstring, LibraryMethod*>::iterator> result;
  result = unqualified_methods.equal_range(n);
  std::multimap<const std::wstring, LibraryMethod*>::iterator iter = result.first;
  for(iter = result.first; iter != result.second; ++iter) {
    results.push_back(iter->second);
  }

  return results;
}

void LibraryClass::AddMethod(LibraryMethod* method)
{
  // A name that is not 'Class:Method:params' cannot belong to any real library (a damaged one can
  // produce it). Check it BEFORE the method goes into `methods`: it used to be inserted first and
  // deleted after, which left a dangling pointer in the map that ~LibraryClass deleted again.
  const std::wstring encoded_name = method->GetName();
  const size_t start = encoded_name.find(':');
  const size_t end = start == std::wstring::npos ? std::wstring::npos : encoded_name.find(':', start + 1);
  if(start == std::wstring::npos || end == std::wstring::npos) {
    delete method;
    return;
  }

  // (a second method with the same encoded name was never inserted here and is still looked up by its
  // unqualified name below, as before; it is only leaked, which a valid library never causes)
  methods.insert(std::pair<const std::wstring, LibraryMethod*>(encoded_name, method));

  // add to unqualified names to list
  const std::wstring unqualified_name = encoded_name.substr(start + 1, end - start - 1);
  unqualified_methods.insert(std::pair<std::wstring, LibraryMethod*>(unqualified_name, method));
}

/****************************
 * Loads library file
 ****************************/
void Library::Load()
{
#ifdef _DEBUG
  GetLogger() << L"=== Loading file: '" << lib_path << L"' ===" << std::endl;
#endif
  LoadFile(lib_path);
}

char* Library::LoadFileBuffer(std::wstring filename, size_t& buffer_size)
{
  char* buffer = nullptr;
  // open file
  std::ifstream in(ToFsPath(filename).c_str(), std::ifstream::binary);
  if(in.good()) {
    // get file size
    in.seekg(0, std::ios::end);
    buffer_size = (size_t)in.tellg();
    in.seekg(0, std::ios::beg);
    buffer = static_cast<char*>(calloc(buffer_size + 1, sizeof(char)));
    if(!buffer) {
      in.close();
      throw CompilerFatal(L"Unable to allocate memory for file: '" + filename + L"'");
    }
    in.read(buffer, buffer_size);
    const bool whole = (size_t)in.gcount() == buffer_size;
    // close file
    in.close();
    if(!whole) {
      free(buffer);
      throw CompilerFatal(L"Unable to read file: '" + filename + L"'");
    }

#ifdef _DIAG_LIB
    if(LibraryCacheEnabled()) {
      std::shared_ptr<const InflatedLibrary> cached;
      {
        std::lock_guard<std::mutex> lock(inflated_mutex);
        std::unordered_map<std::wstring, std::shared_ptr<const InflatedLibrary> >::iterator found = inflated_libraries.find(filename);
        if(found != inflated_libraries.end()) {
          cached = found->second;
        }
      }

      if(cached && cached->compressed.size() == buffer_size &&
         memcmp(cached->compressed.data(), buffer, buffer_size) == 0) {
        char* out = CopyOf(cached->inflated);
        if(!out) {
          free(buffer);
          throw CompilerFatal(L"Unable to allocate memory for file: '" + filename + L"'");
        }
        const size_t compressed_size = buffer_size;
        buffer_size = cached->inflated.size();
        if(LibraryCacheVerify()) {
          // checks what is handed out, not the entry it was copied from
          unsigned long fresh_len = 0;
          char* fresh = InflateLibrary(buffer, compressed_size, fresh_len);
          if(!fresh || fresh_len != cached->inflated.size() || memcmp(fresh, out, fresh_len) != 0) {
            fwprintf(stderr, L"[lsp-lib-cache] MISMATCH %ls\n", filename.c_str());
            if(fresh) {
              free(out);
              out = fresh;
              fresh = nullptr;
              buffer_size = fresh_len;
            }
          }
          free(fresh);
        }
        if(LibraryCacheReport()) {
          fwprintf(stderr, L"[lsp-lib-cache] hit %ls\n", filename.c_str());
          fflush(stderr);
        }
        free(buffer);
        buffer = nullptr;
        return out;
      }

      unsigned long dest_len = 0;
      char* out = InflateLibrary(buffer, buffer_size, dest_len);
      if(!out) {
        free(buffer);
        throw CompilerFatal(L"Unable to uncompress file: " + filename);
      }
      std::shared_ptr<InflatedLibrary> entry = std::make_shared<InflatedLibrary>();
      entry->compressed.assign(buffer, buffer_size);
      entry->inflated.assign(out, dest_len);
      buffer_size = dest_len;
      {
        std::lock_guard<std::mutex> lock(inflated_mutex);
        inflated_libraries[filename] = entry;
      }
      if(LibraryCacheReport()) {
        fwprintf(stderr, L"[lsp-lib-cache] %ls %ls\n", cached ? L"changed" : L"miss", filename.c_str());
        fflush(stderr);
      }
      free(buffer);
      buffer = nullptr;
      return out;
    }
#endif

    unsigned long dest_len;
    char* out = InflateLibrary(buffer, buffer_size, dest_len);
    if(!out) {
      free(buffer);
      throw CompilerFatal(L"Unable to uncompress file: " + filename);
    }

    buffer_size = dest_len;
    free(buffer);
    buffer = nullptr;
    return out;
  }
  else {
    if(frontend::EndsWith(filename, L".obl")) {
      throw CompilerFatal(L"Unable to read library: '" + filename + L"'");
    }
    else if(frontend::EndsWith(filename, L".obl")) {
      throw CompilerFatal(L"Unable to read source: '" + filename + L"'");
    }
    else {
      throw CompilerFatal(L"Unable to open file: '" + filename + L"'");
    }
  }

  return nullptr;
}

/****************************
 * Reads a file
 ****************************/
void Library::LoadFile(const std::wstring &file_name)
{
  // read file into memory
  ReadFile(file_name);
  if(buffer) {
    const int ver_num = ReadInt();
    if(ver_num != VER_NUM) {
      // Report BOTH numbers and which side is behind. A mismatch means the two
      // differ; it does not mean the library is at fault, and saying so sends
      // the reader to rebuild an artifact that may already be correct. On
      // 2026-09-24 this named lang.obl while lang.obl exactly matched master --
      // the stale side was a native library built before a version bump, whose
      // embedded copy of this check carried the older VER_NUM (#1010, #1008).
      //
      // The direction is the whole diagnostic, and both values are already in
      // hand here.
      std::wostringstream msg;
      msg << L"Toolchain version mismatch reading " << lib_path << std::endl
          << L"\tthe library was built by toolchain " << ver_num << std::endl
          << L"\tthis binary expects                " << VER_NUM << std::endl;
      if(ver_num > VER_NUM) {
        msg << L"\t-> this binary is older than the library. Rebuild it, including any"
            << std::endl
            << L"\t   native libraries, which build separately and are easy to miss.";
      }
      else {
        msg << L"\t-> the library is older than this binary. Rebuild the libraries.";
      }
      throw CompilerFatal(msg.str());
    }

    const int magic_num = ReadInt();
    if(magic_num == MAGIC_NUM_EXE) {
      throw CompilerFatal(L"Unable to use executable '" + file_name + L"' as linked library.");
    }
    else if(magic_num != MAGIC_NUM_LIB && IS_IMAGE_MAGIC(magic_num)) {
      // this toolchain's version, but a record layout this build does not read: a
      // library left from another build of the same version (version.in)
      std::wostringstream msg;
      msg << L"Unable to link library '" << file_name << L"': its file layout is not the one this toolchain reads." << std::endl
          << std::hex
          << L"\tthe file's layout is           0x" << magic_num << std::endl
          << L"\tthis toolchain reads libraries 0x" << MAGIC_NUM_LIB << std::endl
          << std::dec
          << L"\t-> the library was written by another build of toolchain " << VER_NUM << L". Rebuild it with this" << std::endl
          << L"\t   toolchain's obc, or use the libraries that came with this toolchain.";
      throw CompilerFatal(msg.str());
    }
    else if(magic_num != MAGIC_NUM_LIB) {
      throw CompilerFatal(L"Unable to link invalid library file '" + file_name + L"'.\n\tThe file carries no Objeck library signature -- check that it is a .obl, not an .obe or a file from another toolchain.\n\tIf it is a library built by an older layout of this toolchain, rebuild it with this toolchain.");
    }

    // read float strings
    const int num_float_strings = ReadInt();
    for(int i = 0; i < num_float_strings; ++i) {
      frontend::FloatStringHolder* holder = new frontend::FloatStringHolder;
      holder->length = ReadCount(sizeof(FLOAT_VALUE));
      holder->value = new FLOAT_VALUE[holder->length];
      for(int j = 0; j < holder->length; ++j) {
        holder->value[j] = ReadDouble();
      }
#ifdef _DEBUG
      GetLogger() << L"float string id=" << i << L"; value=";
      for(int j = 0; j < holder->length; ++j) {
        GetLogger() << holder->value[j] << L",";
      }
      GetLogger() << std::endl;
#endif
      FloatStringInstruction* str_instr = new FloatStringInstruction;
      str_instr->value = holder;
      float_strings.push_back(str_instr);
    }
    // read bool strings
    const int num_bool_strings = ReadInt();
    for(int i = 0; i < num_bool_strings; ++i) {
      frontend::BoolStringHolder* holder = new frontend::BoolStringHolder;
      holder->length = ReadCount(1);
      holder->value = new bool[holder->length];
      for(int j = 0; j < holder->length; ++j) {
        holder->value[j] = ReadByte();
      }
#ifdef _DEBUG
      GetLogger() << L"bool string id=" << i << L"; value=";
      for(int j = 0; j < holder->length; ++j) {
        GetLogger() << holder->value[j] << L",";
      }
      GetLogger() << std::endl;
#endif
      BoolStringInstruction* str_instr = new BoolStringInstruction;
      str_instr->value = holder;
      bool_strings.push_back(str_instr);
    }
    // read byte strings
    const int num_byte_strings = ReadInt();
    for(int i = 0; i < num_byte_strings; ++i) {
      frontend::ByteStringHolder* holder = new frontend::ByteStringHolder;
      holder->length = ReadCount(1);
      holder->value = new char[holder->length];
      for(int j = 0; j < holder->length; ++j) {
        holder->value[j] = ReadByte();
      }
#ifdef _DEBUG
      GetLogger() << L"byte string id=" << i << L"; value=";
      for(int j = 0; j < holder->length; ++j) {
        GetLogger() << holder->value[j] << L",";
      }
      GetLogger() << std::endl;
#endif
      ByteStringInstruction* str_instr = new ByteStringInstruction;
      str_instr->value = holder;
      byte_strings.push_back(str_instr);
    }
    // read int strings
    const int num_int_strings = ReadInt();
    for(int i = 0; i < num_int_strings; ++i) {
      frontend::IntStringHolder* holder = new frontend::IntStringHolder;
      holder->length = ReadCount(sizeof(INT64_VALUE));
      holder->value = new INT64_VALUE[holder->length];
      for(int j = 0; j < holder->length; ++j) {
        holder->value[j] = ReadInt64();
      }
#ifdef _DEBUG
      GetLogger() << L"int string id=" << i << L"; value=";
      for(int j = 0; j < holder->length; ++j) {
        GetLogger() << holder->value[j] << L",";
      }
      GetLogger() << std::endl;
#endif
      IntStringInstruction* str_instr = new IntStringInstruction;
      str_instr->value = holder;
      int_strings.push_back(str_instr);
    }
    // read char strings
    const int num_char_strings = ReadInt();
    for(int i = 0; i < num_char_strings; ++i) {
      const std::wstring& char_str_value = ReadString();
#ifdef _DEBUG
      const std::wstring& msg = L"char string id=" + Linker::ToString(i) + L"; value='" + char_str_value + L"'";
      Linker::Debug(msg, -1, 0);
#endif
      CharStringInstruction* str_instr = new CharStringInstruction;
      str_instr->value = char_str_value;
      char_strings.push_back(str_instr);
    }

    // read bundle names
    const int num_bundle_name = ReadInt();
    for(int i = 0; i < num_bundle_name; ++i) {
      const std::wstring str_value = ReadString();
      bundle_names.push_back(str_value);
#ifdef _DEBUG
      const std::wstring& msg = L"bundle name='" + str_value + L"'";
      Linker::Debug(msg, -1, 0);
#endif
    }

    // load aliases, enums and classes
    LoadLambdas();
    LoadEnums();
    LoadClasses();
  }
}

/****************************
 * Reads aliases
 ****************************/
void Library::LoadLambdas()
{
  // read alias names
  const int num_alias_name = ReadInt();
  for(int i = 0; i < num_alias_name; ++i) {
    const std::wstring str_value = ReadString();
#ifdef _DEBUG
    const std::wstring& msg = L"alias name='" + str_value + L"'";
    Linker::Debug(msg, -1, 0);
#endif

    size_t name_end = str_value.find(L'|');
    if(name_end != std::wstring::npos) {
      const std::wstring name = str_value.substr(0, name_end);
      const std::wstring named_types = str_value.substr(name_end + 1);

      size_t named_type_start = 0;
      size_t named_type_end = named_types.find(L';');

      std::map<std::wstring, frontend::Type*> alias_map;
      while(named_type_end != std::wstring::npos) {
        // (a length, not an end: every entry after the first ran on through the
        // ones that follow it, and a function type among them kept that text as
        // its name -- '() ~ \Fns->Reader' was then no '() ~ () ~ Int')
        const std::wstring named_type = named_types.substr(named_type_start, named_type_end - named_type_start);
        size_t named_index = named_type.find(L'|');
        if(named_index != std::wstring::npos) {
          const std::wstring type_name = named_type.substr(0, named_index);
          const std::wstring type_id = named_type.substr(named_index + 1);
          alias_map[type_name] = frontend::TypeParser::ParseType(type_id);;
        }
        // update
        named_type_start = named_type_end + 1;
        named_type_end = named_types.find(L';', named_type_start);
      }

      LibraryAlias* lib_alias = new LibraryAlias(name, alias_map);
      AddAlias(lib_alias);
    }
  }
}

/****************************
 * Reads enums
 ****************************/
void Library::LoadEnums()
{
  const int number = ReadInt();
  for(int i = 0; i < number; ++i) {
    // read enum
    const std::wstring &enum_name = ReadString();
#ifdef _DEBUG
    const std::wstring &msg = L"[enum: name='" + enum_name + L"']";
    Linker::Debug(msg, 0, 1);
#endif
    const INT64_VALUE enum_offset = ReadInt64();
    // 'enum' or 'consts' (IntermediateEnum::Write): 0 or 1, nothing else
    const int enum_kind = ReadByte();
    if(enum_kind != 0 && enum_kind != 1) {
      Corrupt(L"an enum record that is neither an 'enum' nor a 'consts' group");
    }
    LibraryEnum* eenum = new LibraryEnum(enum_name, enum_offset, enum_kind == 1);

    // read enum items
    const INT_VALUE num_items = ReadInt();
    for(int i = 0; i < num_items; ++i) {
      const std::wstring &item_name = ReadString();
      const INT64_VALUE item_id = ReadInt64();
      eenum->AddItem(new LibraryEnumItem(item_name, item_id, eenum));
    }
    // add enum
    AddEnum(eenum);
  }
}

/****************************
 * Reads classes
 ****************************/
void Library::LoadClasses()
{
  // we ignore all class ids
  const int number = ReadInt();
  for(int i = 0; i < number; ++i) {
    // id
    ReadInt();
    const std::wstring &name = ReadString();

    // pid
    ReadInt();
    const std::wstring &parent_name = ReadString();

    // read interface ids
    const int interface_size = ReadInt();
    for(int i = 0; i < interface_size; ++i) {
      ReadInt();
    }

    // read interface names
    std::vector<std::wstring> interface_names;
    const int interface_names_size = ReadInt();
    for(int i = 0; i < interface_names_size; ++i) {
      interface_names.push_back(ReadString());
    }

    const bool is_interface = ReadByte() != 0;
    const bool is_public = ReadByte() != 0;

    // read generic names
    std::vector<std::wstring> generic_names;
    const int generic_names_size = ReadInt();
    for(int i = 0; i < generic_names_size; ++i) {
      generic_names.push_back(ReadString());
    }

    bool is_virtual = ReadByte() != 0;
    bool is_debug = ReadByte() != 0;
    std::wstring file_name;
    if(is_debug) {
      file_name = ReadString();
    }
    const int cls_space = ReadInt();
    const int inst_space = ReadInt();
    // the word of an instance that holds its own type arguments, and the variance of
    // each type parameter, which the names above say too
    const int types_slot = ReadInt();
    const int num_variance = ReadInt();
    for(int i = 0; i < num_variance; ++i) {
      // read to keep the reader's place
      (void)ReadByte();
    }

    // read class and instance entries
    backend::IntermediateDeclarations* cls_entries = LoadEntries(is_debug);
    backend::IntermediateDeclarations* inst_entries = LoadEntries(is_debug);

    // read closure entries
    std::map<std::wstring, backend::IntermediateDeclarations*> closure_entries;
    const int num_lambda_dclrs = ReadInt();
    for(int i = 0; i < num_lambda_dclrs; ++i) {
      const std::wstring lambda_dclrs_name = ReadString();
      backend::IntermediateDeclarations* lambda_entries = LoadEntries(is_debug);
      closure_entries[lambda_dclrs_name] = lambda_entries;
    }

    hierarchies.insert(std::pair<const std::wstring, const std::wstring>(name, parent_name));

#ifdef _DEBUG
    const std::wstring &msg = L"[class: name='" + name + L"'; parent='" + parent_name +
      L"'; interface=" + Linker::ToString(is_interface) + L"'; is_public=" + Linker::ToString(is_public) +
      L"; virtual=" + Linker::ToString(is_virtual) + L"; class_mem_size=" + Linker::ToString(cls_space) +
      L"; instance_mem_size=" + Linker::ToString(inst_space) + L"; is_debug=" + Linker::ToString(is_debug) + L"]";
    Linker::Debug(msg, 0, 1);
#endif

    LibraryClass* cls = new LibraryClass(name, parent_name, interface_names, is_interface, is_public, generic_names, is_virtual,
                                         cls_space, inst_space, cls_entries, inst_entries, closure_entries, this, file_name, is_debug);
    cls->SetTypesSlot(types_slot);
    // load method
    // (the library does not hold the class until its methods are read: a damaged
    // method ends the read, and the class and the methods it was given go with it)
    try {
      LoadMethods(cls, is_debug);
    }
    catch(...) {
      delete cls;
      throw;
    }
    // add class
    AddClass(cls);
  }
}

/****************************
 * Reads methods
 ****************************/
void Library::LoadMethods(LibraryClass* cls, bool is_debug)
{
  int number = ReadInt();
  for(int i = 0; i < number; ++i) {
    int id = ReadInt();
    frontend::MethodType type = (frontend::MethodType)ReadInt();
    bool is_virtual = ReadByte() != 0;
    // 0, 1, or from 2 up what the and/or temporary holds (LibraryMethod::EncodeAndOr)
    const int and_or = ReadByte();
    bool has_and_or = and_or != 0;
    bool is_lambda = ReadByte() != 0;
    bool is_native = ReadByte() != 0;
    bool is_static = ReadByte() != 0;
    // the 'obr --mcp' entry its compiler wrote (IntermediateMethod::Write)
    const bool is_mcp_entry = ReadByte() != 0;
    const std::wstring &name = ReadString();
    const std::wstring &rtrn_name = ReadString();
    std::wstring rtrn_type_name;
    if(!rtrn_name.empty() && (rtrn_name[0] == L'o' || rtrn_name[0] == L'm')) {
      rtrn_type_name = ReadString();
    }
    int params = ReadInt();
    int mem_size = ReadInt();

    // read type parameters
    backend::IntermediateDeclarations* entries = LoadEntries(is_debug);

#ifdef _DEBUG
    const std::wstring &msg = L"(method: name=" + name + L"; id=" + Linker::ToString(id) + L"; num_params: " +
      Linker::ToString(params) + L"; mem_size=" + Linker::ToString(mem_size) + L"; is_native=" +
      Linker::ToString(is_native) +  L"; is_debug=" + Linker::ToString(is_debug) + L"]";
    Linker::Debug(msg, 0, 2);
#endif

    LibraryMethod* mthd = new LibraryMethod(id, name, rtrn_name, type, is_virtual, has_and_or,
                                            is_native, is_static, is_lambda, params, mem_size, cls, entries);
    // A return type that is no type ('x', or nothing) left the method with none, and
    // the first call of it read through a null pointer (a damaged library; found when
    // a new field moved the offsets check_obl_truncated.py damages).
    if(!mthd->GetReturn()) {
      // (not yet its class's: nothing else would free it)
      delete mthd;
      Corrupt(L"a method whose return type is not a type");
    }
    mthd->SetAndOrTempType(LibraryMethod::DecodeAndOrTempType(and_or));
    mthd->SetMcpEntry(is_mcp_entry);
    mthd->SetReturnTypeName(rtrn_type_name);

    // the parameters' names, and which take a default value (#1244)
    std::vector<std::wstring> param_names;
    std::vector<bool> param_defaults;
    const int num_param_names = ReadInt();
    for(int i = 0; i < num_param_names; ++i) {
      param_names.push_back(ReadString());
      param_defaults.push_back(ReadByte() != 0);
    }
    mthd->SetParameters(param_names, param_defaults);

    // where its own type parameters stand (#1242)
    std::vector<std::pair<std::wstring, std::wstring> > generic_marks;
    const int num_generic_marks = ReadInt();
    for(int i = 0; i < num_generic_marks; ++i) {
      const std::wstring path = ReadString();
      const std::wstring mark = ReadString();
      generic_marks.push_back(std::make_pair(path, mark));
    }
    mthd->SetGenericMarks(generic_marks);
    // load statements
    LoadStatements(mthd, is_debug);

    // add method
    cls->AddMethod(mthd);
  }
}

/****************************
 * Reads statements
 ****************************/
void Library::LoadStatements(LibraryMethod* method, bool is_debug)
{
  std::vector<LibraryInstr*> instrs;

  // Every operand is read either way, so the reader keeps its place; only the
  // language server's analysis skips building the instructions (see
  // KeepLibraryInstructions).
  const bool keep = KeepLibraryInstructions();
  auto emit = [&instrs, keep](auto&&... operands) {
    if(keep) {
      instrs.push_back(new LibraryInstr(std::forward<decltype(operands)>(operands)...));
    }
  };
  // a class or method name in an instruction: skipped, not decoded, when unused
  auto operand_string = [this, keep]() {
    if(keep) {
      return ReadString();
    }
    ReadDummyString();
    return std::wstring();
  };

  int line_num = -1;

  const unsigned long num_instrs = ReadUnsigned();
  for(unsigned long i = 0; i < num_instrs; ++i) {
    // the writer's order (IntermediateInstruction::Write), and the .obe loader's:
    // the type byte, then the line number. Reading the line first scrambled every
    // instruction of a library built with -debug.
    const int type = ReadByte();
    if(is_debug) {
      line_num = ReadInt();
    }

    switch(type) {
    case LOAD_INT_LIT:
      emit(line_num, LOAD_INT_LIT, ReadInt64());
      break;

    case LOAD_CHAR_LIT:
      emit(line_num, LOAD_CHAR_LIT, (int)ReadChar());
      break;

    case SHL_INT:
      emit(line_num, SHL_INT);
      break;

    case SHR_INT:
      emit(line_num, SHR_INT);
      break;

    case LOAD_INT_VAR: {
      const INT_VALUE id = ReadInt();
      MemoryContext mem_context = (MemoryContext)ReadInt();
      emit(line_num, LOAD_INT_VAR, id, mem_context);
    }
      break;

    case LOAD_FUNC_VAR: {
      long id = ReadInt();
      MemoryContext mem_context = (MemoryContext)ReadInt();
      emit(line_num, LOAD_FUNC_VAR, (int)id, mem_context);
    }
      break;

    case LOAD_FLOAT_VAR: {
      const INT_VALUE id = ReadInt();
      MemoryContext mem_context = (MemoryContext)ReadInt();
      emit(line_num, LOAD_FLOAT_VAR, id, mem_context);
    }
      break;

    case STOR_INT_VAR: {
      const INT_VALUE id = ReadInt();
      MemoryContext mem_context = (MemoryContext)ReadInt();
      emit(line_num, STOR_INT_VAR, id, mem_context);
    }
      break;

    case STOR_FUNC_VAR: {
      long id = ReadInt();
      MemoryContext mem_context = (MemoryContext)ReadInt();
      emit(line_num, STOR_FUNC_VAR, (int)id, mem_context);
    }
      break;

    case STOR_FLOAT_VAR: {
      const INT_VALUE id = ReadInt();
      MemoryContext mem_context = (MemoryContext)ReadInt();
      emit(line_num, STOR_FLOAT_VAR, id, mem_context);
    }
      break;

    case COPY_INT_VAR: {
      const INT_VALUE id = ReadInt();
      MemoryContext mem_context = (MemoryContext)ReadInt();
      emit(line_num, COPY_INT_VAR, id, mem_context);
    }
      break;

    case COPY_FLOAT_VAR: {
      const INT_VALUE id = ReadInt();
      MemoryContext mem_context = (MemoryContext)ReadInt();
      emit(line_num, COPY_FLOAT_VAR, id, mem_context);
    }
      break;

    case NEW_INT_ARY: {
      const int dim = ReadInt();
      emit(line_num, NEW_INT_ARY, dim);
    }
      break;

    case NEW_OBJ_ARY: {
      const int dim = ReadInt();
      emit(line_num, NEW_OBJ_ARY, dim);
    }
      break;

    case NEW_FLOAT_ARY: {
      const int dim = ReadInt();
      emit(line_num, NEW_FLOAT_ARY, dim);
    }
      break;

    case NEW_BYTE_ARY: {
      const int dim = ReadInt();
      emit(line_num, NEW_BYTE_ARY, dim);

    }
      break;

    case NEW_CHAR_ARY: {
      const int dim = ReadInt();
      emit(line_num, NEW_CHAR_ARY, dim);

    }
      break;

    case NEW_OBJ_INST: {
      const int obj_id = ReadInt();
      // (the type arguments: a library names them in its LIB_ form only)
      const int term = ReadInt();
      emit(line_num, NEW_OBJ_INST, obj_id, term);
    }
      break;

    case NEW_FUNC_INST: {
      const int mem_size = ReadInt();
      emit(line_num, NEW_FUNC_INST, mem_size);
    }
      break;

    case JMP: {
      const INT_VALUE label = ReadInt();
      const INT_VALUE cond = ReadInt();
      emit(line_num, JMP, label, cond);
    }
      break;

    case LBL: {
      const int id = ReadInt();
      emit(line_num, LBL, id);
    }
      break;

    case MTHD_CALL: {
      const INT_VALUE cls_id = ReadInt();
      const INT_VALUE mthd_id = ReadInt();
      const INT_VALUE is_native = ReadInt();
      emit(line_num, MTHD_CALL, cls_id, mthd_id, is_native);
    }
      break;

    case DYN_MTHD_CALL: {
      const INT_VALUE num_params = ReadInt();
      const INT_VALUE rtrn_type = ReadInt();
      emit(line_num, DYN_MTHD_CALL, num_params, rtrn_type);
    }
      break;

    case LIB_OBJ_INST_CAST: {
      const std::wstring &cls_name = operand_string();
      // the type it is given there ('Cell<o.Dog,>'), kept in operand6 through the
      // linker's resolution of the class
      const std::wstring &type_term = operand_string();
#ifdef _DEBUG
      const std::wstring &msg = L"LIB_OBJ_INST_CAST: class=" + cls_name;
      Linker::Debug(msg, 0, 3);
#endif
      emit(line_num, LIB_OBJ_INST_CAST, 0, cls_name, type_term);
    }
      break;

    case LIB_NEW_OBJ_INST: {
      const std::wstring &cls_name = operand_string();
      // the type it is given there ('Cell<o.Dog,>'), kept in operand6 through the
      // linker's resolution of the class
      const std::wstring &type_term = operand_string();
#ifdef _DEBUG
      const std::wstring &msg = L"LIB_NEW_OBJ_INST: class=" + cls_name;
      Linker::Debug(msg, 0, 3);
#endif
      emit(line_num, LIB_NEW_OBJ_INST, 0, cls_name, type_term);
    }
      break;

    case LIB_OBJ_TYPE_OF: {
      const std::wstring &cls_name = operand_string();
      // the type it is given there ('Cell<o.Dog,>'), kept in operand6 through the
      // linker's resolution of the class
      const std::wstring &type_term = operand_string();
#ifdef _DEBUG
      const std::wstring &msg = L"LIB_OBJ_TYPE_OF: class=" + cls_name;
      Linker::Debug(msg, 0, 3);
#endif
      emit(line_num, LIB_OBJ_TYPE_OF, 0, cls_name, type_term);
    }
      break;

    case LIB_MTHD_CALL: {
      const INT_VALUE is_native = ReadInt();
      const std::wstring &cls_name = operand_string();
      const std::wstring &mthd_name = operand_string();
#ifdef _DEBUG
      const std::wstring &msg = L"LIB_MTHD_CALL: class=" + cls_name + L", method=" + mthd_name;
      Linker::Debug(msg, 0, 3);
#endif
      emit(line_num, LIB_MTHD_CALL, is_native, cls_name, mthd_name);
    }
      break;

    case LIB_FUNC_DEF: {
      const std::wstring &cls_name = operand_string();
      const std::wstring &mthd_name = operand_string();
#ifdef _DEBUG
      const std::wstring &msg = L"LIB_FUNC_DEF: class=" + cls_name + L", method=" + mthd_name;
      Linker::Debug(msg, 0, 3);
#endif
      emit(line_num, LIB_FUNC_DEF, -1, cls_name, mthd_name);
    }
      break;

    case OBJ_INST_CAST: {
      const int to_id = ReadInt();
      const int term = ReadInt();
      emit(line_num, OBJ_INST_CAST, to_id, term);
    }
      break;

    case OBJ_TYPE_OF: {
      const int check_id = ReadInt();
      const int term = ReadInt();
      emit(line_num, OBJ_TYPE_OF, check_id, term);
    }
      break;

    case LOAD_BYTE_ARY_ELM: {
      const INT_VALUE dim = ReadInt();
      MemoryContext mem_context = (MemoryContext)ReadInt();
      emit(line_num, LOAD_BYTE_ARY_ELM, dim, mem_context);
    }
      break;

    case LOAD_CHAR_ARY_ELM: {
      const INT_VALUE dim = ReadInt();
      MemoryContext mem_context = (MemoryContext)ReadInt();
      emit(line_num, LOAD_CHAR_ARY_ELM, dim, mem_context);
    }
      break;

    case LOAD_INT_ARY_ELM: {
      const INT_VALUE dim = ReadInt();
      MemoryContext mem_context = (MemoryContext)ReadInt();
      emit(line_num, LOAD_INT_ARY_ELM, dim, mem_context);
    }
      break;

    case LOAD_FLOAT_ARY_ELM: {
      const INT_VALUE dim = ReadInt();
      MemoryContext mem_context = (MemoryContext)ReadInt();
      emit(line_num, LOAD_FLOAT_ARY_ELM, dim, mem_context);
    }
      break;

    case STOR_BYTE_ARY_ELM: {
      const INT_VALUE dim = ReadInt();
      MemoryContext mem_context = (MemoryContext)ReadInt();
      emit(line_num, STOR_BYTE_ARY_ELM, dim, mem_context);
    }
      break;

    case STOR_CHAR_ARY_ELM: {
      const INT_VALUE dim = ReadInt();
      MemoryContext mem_context = (MemoryContext)ReadInt();
      emit(line_num, STOR_CHAR_ARY_ELM, dim, mem_context);
    }
      break;

    case STOR_INT_ARY_ELM: {
      const INT_VALUE dim = ReadInt();
      MemoryContext mem_context = (MemoryContext)ReadInt();
      emit(line_num, STOR_INT_ARY_ELM, dim, mem_context);
    }
      break;

    case STOR_FLOAT_ARY_ELM: {
      const INT_VALUE dim = ReadInt();
      const INT_VALUE mem_context = ReadInt();
      emit(line_num, STOR_FLOAT_ARY_ELM, dim, mem_context);
    }
      break;

    case RTRN:
      emit(line_num, RTRN);
      break;

    case TRAP:
      emit(line_num, TRAP, ReadInt());
      break;

    case TRAP_RTRN: {
      // links a copied literal to its string table, for code generation
      const INT64_VALUE id = (keep && !instrs.empty()) ? instrs.back()->GetOperand7() : -1;
      if((id == instructions::CPY_CHAR_STR_ARY || id == instructions::CPY_INT_STR_ARY || id == instructions::CPY_BOOL_STR_ARY ||
          id == instructions::CPY_BYTE_STR_ARY || id == instructions::CPY_FLOAT_STR_ARY) && instrs.size() < 2) {
        Corrupt(L"a copied literal without its array");
      }
      if(id == instructions::CPY_CHAR_STR_ARY) {
        LibraryInstr* cpy_instr = instrs[instrs.size() - 2];
        CharStringInstruction* str_instr = PoolEntry(char_strings, cpy_instr->GetOperand7());
        str_instr->instrs.push_back(cpy_instr);
      }
      else if(id == instructions::CPY_INT_STR_ARY) {
        LibraryInstr* cpy_instr = instrs[instrs.size() - 2];
        IntStringInstruction* str_instr = PoolEntry(int_strings, cpy_instr->GetOperand7());
        str_instr->instrs.push_back(cpy_instr);
      }
      else if(id == instructions::CPY_BOOL_STR_ARY) {
        LibraryInstr* cpy_instr = instrs[instrs.size() - 2];
        BoolStringInstruction* str_instr = PoolEntry(bool_strings, cpy_instr->GetOperand7());
        str_instr->instrs.push_back(cpy_instr);
      }
      else if(id == instructions::CPY_BYTE_STR_ARY) {
        LibraryInstr* cpy_instr = instrs[instrs.size() - 2];
        ByteStringInstruction* str_instr = PoolEntry(byte_strings, cpy_instr->GetOperand7());
        str_instr->instrs.push_back(cpy_instr);
      }
      else if(id == instructions::CPY_FLOAT_STR_ARY) {
        LibraryInstr* cpy_instr = instrs[instrs.size() - 2];
        FloatStringInstruction* str_instr = PoolEntry(float_strings, cpy_instr->GetOperand7());
        str_instr->instrs.push_back(cpy_instr);
      }
      emit(line_num, TRAP_RTRN, ReadInt());
      break;
    }

    case SWAP_INT:
      emit(line_num, SWAP_INT);
      break;

    case POP_INT:
      emit(line_num, POP_INT);
      break;

    case POP_FLOAT:
      emit(line_num, POP_FLOAT);
      break;

    case AND_INT:
      emit(line_num, AND_INT);
      break;

    case OR_INT:
      emit(line_num, OR_INT);
      break;

    case ADD_INT:
      emit(line_num, ADD_INT);
      break;

    case FLOR_FLOAT:
      emit(line_num, FLOR_FLOAT);
      break;

    case CPY_BYTE_ARY:
      emit(line_num, CPY_BYTE_ARY);
      break;

    case LOAD_ARY_SIZE:
      emit(line_num, LOAD_ARY_SIZE);
      break;

    case CPY_CHAR_ARY:
      emit(line_num, CPY_CHAR_ARY);
      break;

    case CPY_INT_ARY:
      emit(line_num, CPY_INT_ARY);
      break;

    case CPY_FLOAT_ARY:
      emit(line_num, CPY_FLOAT_ARY);
      break;

    case ZERO_BYTE_ARY:
      emit(line_num, ZERO_BYTE_ARY);
      break;

    case ZERO_CHAR_ARY:
      emit(line_num, ZERO_CHAR_ARY);
      break;

    case ZERO_INT_ARY:
      emit(line_num, ZERO_INT_ARY);
      break;

    case ZERO_FLOAT_ARY:
      emit(line_num, ZERO_FLOAT_ARY);
      break;

    case CEIL_FLOAT:
      emit(line_num, CEIL_FLOAT);
      break;

    case TRUNC_FLOAT:
      emit(line_num, TRUNC_FLOAT);
      break;

    case SIN_FLOAT:
      emit(line_num, SIN_FLOAT);
      break;

    case COS_FLOAT:
      emit(line_num, COS_FLOAT);
      break;

    case TAN_FLOAT:
      emit(line_num, TAN_FLOAT);
      break;

    case ASIN_FLOAT:
      emit(line_num, ASIN_FLOAT);
      break;

    case ACOS_FLOAT:
      emit(line_num, ACOS_FLOAT);
      break;

    case ATAN_FLOAT:
      emit(line_num, ATAN_FLOAT);
      break;

    case LOG2_FLOAT:
      emit(line_num, LOG2_FLOAT);
      break;

    case CBRT_FLOAT:
      emit(line_num, CBRT_FLOAT);
      break;

    case ATAN2_FLOAT:
      emit(line_num, ATAN2_FLOAT);
      break;

    case ACOSH_FLOAT:
      emit(line_num, ACOSH_FLOAT);
      break;

    case ASINH_FLOAT:
      emit(line_num, ASINH_FLOAT);
      break;

    case ATANH_FLOAT:
      emit(line_num, ATANH_FLOAT);
      break;

    case COSH_FLOAT:
      emit(line_num, COSH_FLOAT);
      break;

    case SINH_FLOAT:
      emit(line_num, SINH_FLOAT);
      break;

    case TANH_FLOAT:
      emit(line_num, TANH_FLOAT);
      break;

    case MOD_FLOAT:
      emit(line_num, MOD_FLOAT);
      break;

    case ROUND_FLOAT:
      emit(line_num, ROUND_FLOAT);
      break;

    case EXP_FLOAT:
      emit(line_num, EXP_FLOAT);
      break;

    case LOG_FLOAT:
      emit(line_num, LOG_FLOAT);
      break;

    case LOG10_FLOAT:
      emit(line_num, LOG10_FLOAT);
      break;

    case POW_FLOAT:
      emit(line_num, POW_FLOAT);
      break;

    case SQRT_FLOAT:
      emit(line_num, SQRT_FLOAT);
      break;

    case GAMMA_FLOAT:
      emit(line_num, GAMMA_FLOAT);
      break;

    case NAN_INT:
      emit(line_num, NAN_INT);
      break;

    case INF_INT:
      emit(line_num, INF_INT);
      break;

    case NEG_INF_INT:
      emit(line_num, NEG_INF_INT);
      break;

    case NAN_FLOAT:
      emit(line_num, NAN_FLOAT);
      break;

    case INF_FLOAT:
      emit(line_num, INF_FLOAT);
      break;

    case NEG_INF_FLOAT:
      emit(line_num, NEG_INF_FLOAT);
      break;

    case RAND_FLOAT:
      emit(line_num, RAND_FLOAT);
      break;

    case F2I:
      emit(line_num, F2I);
      break;

    case I2F:
      emit(line_num, I2F);
      break;

    case S2I:
      emit(line_num, S2I);
      break;

    case S2F:
      emit(line_num, S2F);
      break;

    case I2S:
      emit(line_num, I2S);
      break;

    case F2S:
      emit(line_num, F2S);
      break;

    case LOAD_CLS_MEM:
      emit(line_num, LOAD_CLS_MEM);
      break;

    case LOAD_INST_MEM:
      emit(line_num, LOAD_INST_MEM);
      break;

    case SUB_INT:
      emit(line_num, SUB_INT);
      break;

    case MUL_INT:
      emit(line_num, MUL_INT);
      break;

    case DIV_INT:
      emit(line_num, DIV_INT);
      break;

    case MOD_INT:
      emit(line_num, MOD_INT);
      break;

    case BIT_AND_INT:
      emit(line_num, BIT_AND_INT);
      break;

    case BIT_OR_INT:
      emit(line_num, BIT_OR_INT);
      break;

    case BIT_NOT_INT:
      emit(line_num, BIT_NOT_INT);
      break;

    case BIT_XOR_INT:
      emit(line_num, BIT_XOR_INT);
      break;

    case EQL_INT:
      emit(line_num, EQL_INT);
      break;

    case NEQL_INT:
      emit(line_num, NEQL_INT);
      break;

    case LES_INT:
      emit(line_num, LES_INT);
      break;

    case GTR_INT:
      emit(line_num, GTR_INT);
      break;

    case LES_EQL_INT:
      emit(line_num, LES_EQL_INT);
      break;

    case GTR_EQL_INT:
      emit(line_num, GTR_EQL_INT);
      break;

    case ADD_FLOAT:
      emit(line_num, ADD_FLOAT);
      break;

    case SUB_FLOAT:
      emit(line_num, SUB_FLOAT);
      break;

    case MUL_FLOAT:
      emit(line_num, MUL_FLOAT);
      break;

    case DIV_FLOAT:
      emit(line_num, DIV_FLOAT);
      break;

    case EQL_FLOAT:
      emit(line_num, EQL_FLOAT);
      break;

    case NEQL_FLOAT:
      emit(line_num, NEQL_FLOAT);
      break;

    case LES_EQL_FLOAT:
      emit(line_num, LES_EQL_FLOAT);
      break;

    case GTR_EQL_FLOAT:
      emit(line_num, GTR_EQL_FLOAT);
      break;

    case LES_FLOAT:
      emit(line_num, LES_FLOAT);
      break;

    case GTR_FLOAT:
      emit(line_num, GTR_FLOAT);
      break;

    case LOAD_FLOAT_LIT:
      emit(line_num, LOAD_FLOAT_LIT, ReadDouble());
      break;

    case ASYNC_MTHD_CALL: {
      const INT_VALUE cls_id = ReadInt();
      const INT_VALUE mthd_id = ReadInt();
      const INT_VALUE is_native = ReadInt();
      emit(line_num, ASYNC_MTHD_CALL, cls_id, mthd_id, is_native);
    }
      break;

    case EXT_LIB_LOAD:
      emit(line_num, EXT_LIB_LOAD);
      break;

    case EXT_LIB_UNLOAD:
      emit(line_num, EXT_LIB_UNLOAD);
      break;

    case EXT_LIB_FUNC_CALL:
      emit(line_num, EXT_LIB_FUNC_CALL);
      break;

    case THREAD_JOIN:
      emit(line_num, THREAD_JOIN);
      break;

    case THREAD_SLEEP:
      emit(line_num, THREAD_SLEEP);
      break;

    case THREAD_MUTEX:
      emit(line_num, THREAD_MUTEX);
      break;

    case CRITICAL_START:
      emit(line_num, CRITICAL_START);
      break;

    case CRITICAL_END:
      emit(line_num, CRITICAL_END);
      break;

    case TRY_START: {
      const INT_VALUE handler = ReadInt();
      const INT_VALUE cond = ReadInt();
      emit(line_num, TRY_START, handler, cond);
    }
      break;

    case TRY_END:
      emit(line_num, TRY_END);
      break;

    case JMP_TABLE: {
      const INT_VALUE base = ReadInt();
      const INT_VALUE range = ReadInt();
      const INT_VALUE default_label = ReadInt();
      emit(line_num, JMP_TABLE, base, range, default_label);
    }
      break;

    case JMP_TABLE_SLOT: {
      const INT_VALUE target = ReadInt();
      emit(line_num, JMP_TABLE_SLOT, target);
    }
      break;

    default: {
      // the command line used to print this only in a debug build, and otherwise
      // exited without a word
      throw CompilerFatal(L">>> unknown instruction: " + std::to_wstring(static_cast<int>(type)) + L" <<<");
    }
      break;
    }
  }
  method->AddInstructions(instrs);
}

/******************************
 * LibraryMethod class
 ****************************/
void LibraryMethod::ParseDeclarations()
{
  const std::wstring method_name = name;
  size_t start = method_name.rfind(':');
  if(start != std::wstring::npos) {
    const std::wstring parameters = method_name.substr(start + 1);
    declarations = frontend::TypeParser::ParseParameters(parameters);
  }
}

std::wstring LibraryMethod::EncodeUserType(frontend::Type* type)
{
  std::wstring name;
  if(type) {
    // type
    switch(type->GetType()) {
    case frontend::BOOLEAN_TYPE:
      name = L"Bool";
      break;

    case frontend::BYTE_TYPE:
      name = L"Byte";
      break;

    case frontend::INT_TYPE:
      name = L"Int";
      break;

    case frontend::FLOAT_TYPE:
      name = L"Float";
      break;

    case frontend::CHAR_TYPE:
      name = L"Char";
      break;

    case frontend::NIL_TYPE:
      name = L"Nil";
      break;

    case frontend::VAR_TYPE:
      name = L"Var";
      break;

    case frontend::CLASS_TYPE:
      name = type->GetName();
      if(type->HasGenerics()) {
        const std::vector<frontend::Type*> generic_types = type->GetGenerics();
        name += L'<';
        for(size_t i = 0; i < generic_types.size(); ++i) {
          frontend::Type* generic_type = generic_types[i];
          name += generic_type->GetName();
          if(i + 1 < generic_types.size()) {
            name += L',';
          }
        }
        name += L'>';
      }
      break;

    case frontend::FUNC_TYPE: {
      name = L'(';
      std::vector<frontend::Type*> func_params = type->GetFunctionParameters();
      for(size_t i = 0; i < func_params.size(); ++i) {
        name += EncodeUserType(func_params[i]);
        if(i + 1 < func_params.size()) {
          name += L", ";
        }
      }
      name += L") ~ ";
      name += EncodeUserType(type->GetFunctionReturn());
    }
      break;

    case frontend::ALIAS_TYPE:
      break;
    }

    // dimension
    for(int i = 0; i < type->GetDimension(); ++i) {
      name += L"[]";
    }
  }

  return name;
}

void LibraryMethod::EncodeUserName()
{
  bool is_new_private = false;
  if(is_static) {
    user_name = L"function : ";
  }
  else {
    switch(type) {
    case frontend::NEW_PUBLIC_METHOD:
      break;

    case frontend::NEW_PRIVATE_METHOD:
      is_new_private = true;
      break;

    case frontend::PUBLIC_METHOD:
      user_name = L"method : public : ";
      break;

    case frontend::PRIVATE_METHOD:
      user_name = L"method : private : ";
      break;
    }
  }

  if(is_native) {
    user_name += L"native : ";
  }

  // name
  std::wstring method_name = name.substr(0, name.rfind(':'));
  user_name += ReplaceSubstring(method_name, L":", L"->");

  // private new
  if(is_new_private) {
    user_name += L" : private ";
  }

  // params
  user_name += L'(';

  for(size_t i = 0; i < declarations.size(); ++i) {
    user_name += EncodeUserType(declarations[i]);
    if(i + 1 < declarations.size()) {
      user_name += L", ";
    }
  }
  user_name += L") ~ ";

  user_name += EncodeUserType(rtrn_type);
}
