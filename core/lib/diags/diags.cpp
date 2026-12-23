/***************************************************************************
 * Diagnostics support for Objeck
 *
 * Copyright (c) 2021, Randy Hollines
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

#include "diags.h"

#include "../../compiler/parser.h"
#include "../../compiler/context.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <utility>

using namespace frontend;

// OBJECK_LSP_TIMING=1 writes one line to stderr per parse and per analysis, so
// the cost of a request can be split into parse, library loading and analysis
// (issue #1236, phase 0 of docs/INCREMENTAL_ANALYSIS_DESIGN.md). Off by default;
// tools/lsp/tests/bench_incremental.py turns it on and reads the lines back.
static bool TimingEnabled()
{
  static const bool enabled = []{
#ifdef _WIN32
    size_t len = 0; char buf[8];
    return getenv_s(&len, buf, sizeof(buf), "OBJECK_LSP_TIMING") == 0 && len > 1 && buf[0] != '0';
#else
    const char* value = std::getenv("OBJECK_LSP_TIMING");
    return value && *value && *value != '0';
#endif
  }();

  return enabled;
}

static double ElapsedMs(const std::chrono::steady_clock::time_point& start)
{
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

// Times a parse and reports it with the size of what was parsed.
static void ReportParse(ParsedProgram* program, const std::chrono::steady_clock::time_point& start,
                        size_t files, size_t chars, size_t lines)
{
  if(TimingEnabled()) {
    fwprintf(stderr, L"[lsp-timing] parse program=%p files=%zu lines=%zu chars=%zu ms=%.3f\n",
             (void*)program, files, lines, chars, ElapsedMs(start));
    fflush(stderr);
  }
}

// Per-ParsedProgram analysis state.
//
// Every diagnostics request used to queue behind ONE process-wide recursive
// mutex, because parsing and analysis ran on process-global TreeFactory and
// TypeFactory singletons plus a single-slot analyzer cache: concurrent requests
// corrupted those and segfaulted. The LSP server spawns a LintService/LspWorker
// thread per connection (server.obs), so every one of them serialized against
// every other, and the lock was a serialization rather than a fix -- any new
// entry point that forgot to take it silently re-opened the hole (issue #659).
//
// The factories are now owned by the ParsedProgram and bound per thread
// (ScopedProgramFactories in tree.h), so work on two different programs shares
// nothing. What remains to be guarded is a single program against concurrent use
// of itself: analysis is not idempotent, ScopeTable cursors are shared, and a
// release must not free an AST another thread is walking. So the lock moved onto
// the program, and two documents are now analyzed at the same time.
//
// The state is held by shared_ptr so that a thread which looked a program up and
// is waiting on its lock cannot have the state deleted underneath it by a
// concurrent release; it acquires the lock, sees `released`, and returns.
struct ProgramState {
  std::recursive_mutex mutex;

  // Cached ContextAnalyzer for this program.
  //
  // Each diag_*_impl used to create a fresh `ContextAnalyzer analyzer_local(...)`
  // and call `Analyze()` on it per request. Two problems:
  //   1. Analyze is not idempotent on a shared ParsedProgram (e.g.
  //      ScopeTable::child_pos cursors advance and never reset).
  //   2. ~ContextAnalyzer() deletes the Linker, but the AST holds raw
  //      LibraryClass*/LibraryMethod* pointers from that linker. Those
  //      pointers dangle the moment the analyzer goes out of scope, making
  //      the next request's results non-deterministic.
  //
  // Cached per (program, lib_path), and invalidated when the lib_path changes or
  // the program is released. This was one global slot, so two open documents
  // evicted each other on every request.
  ContextAnalyzer* analyzer;
  std::wstring lib_path;
  // Analyze() ran and reported errors. The analyzer is kept (its Linker owns
  // what the AST now points at) and is never run a second time, for the
  // reasons above.
  bool failed;
  bool released;

  ProgramState() {
    analyzer = nullptr;
    failed = false;
    released = false;
  }

  ~ProgramState() {
    delete analyzer;
    analyzer = nullptr;
  }
};

// Program -> state. The only global left, and it is held just long enough to look
// a program up, never across analysis.
static std::mutex s_registry_mutex;
static std::map<ParsedProgram*, std::shared_ptr<ProgramState> > s_program_states;

static std::shared_ptr<ProgramState> GetProgramState(ParsedProgram* program)
{
  if(!program) {
    return nullptr;
  }

  std::lock_guard<std::mutex> lock(s_registry_mutex);
  std::map<ParsedProgram*, std::shared_ptr<ProgramState> >::iterator found = s_program_states.find(program);
  if(found != s_program_states.end()) {
    return found->second;
  }

  std::shared_ptr<ProgramState> fresh = std::make_shared<ProgramState>();
  s_program_states[program] = fresh;

  return fresh;
}

static std::shared_ptr<ProgramState> TakeProgramState(ParsedProgram* program)
{
  std::lock_guard<std::mutex> lock(s_registry_mutex);
  std::map<ParsedProgram*, std::shared_ptr<ProgramState> >::iterator found = s_program_states.find(program);
  if(found == s_program_states.end()) {
    return nullptr;
  }

  std::shared_ptr<ProgramState> state = found->second;
  s_program_states.erase(found);

  return state;
}

// What an Analysis object holds of its program: a handle (shared/handle_table.h)
static constexpr HandleTable::Kind PROGRAM_KIND = HandleKind("diags.program");

// The program of the query this thread is answering (SafeCallDiag)
static thread_local ParsedProgram* s_current_program = nullptr;

// Frees a program that was released, once no query is using it
static void FreeProgram(size_t native)
{
  ParsedProgram* program = (ParsedProgram*)native;

  // freeing a program frees its Linker too, and that was a share of an edit
  const std::chrono::steady_clock::time_point release_start = std::chrono::steady_clock::now();

  // Unregister first, so no further request can find this program, then take
  // its lock: any request already inside one is finished before the AST goes
  // away, and any request blocked on the lock sees `released` and returns.
  std::shared_ptr<ProgramState> state = TakeProgramState(program);
  if(state) {
    std::lock_guard<std::recursive_mutex> lock(state->mutex);
    state->released = true;
    delete state->analyzer;
    state->analyzer = nullptr;
    state->lib_path.clear();
  }

  void* released = (void*)program;
  delete program;
  program = nullptr;

  if(TimingEnabled()) {
    fwprintf(stderr, L"[lsp-timing] release program=%p ms=%.3f\n", released, ElapsedMs(release_start));
    fflush(stderr);
  }
}

static size_t open_program(ParsedProgram* program)
{
  return APITools_OpenHandle(PROGRAM_KIND, program, FreeProgram);
}

// SEH guard: prevents access violations from crashing the LSP server process.
// Kept in its own function because MSVC forbids __try in a function that also
// needs C++ object unwinding (the lock and the shared_ptr live in the caller).
//
// _MSC_VER, not _WIN32: __try/__except is an MSVC extension, and this file is
// built with -D_WIN32 under MSYS2, where GCC rejected it outright
// ("expected 'catch' before '__except'") and libobjk_diags.dll -- the LSP's
// native half -- could not be built at all. MinGW takes the plain call below;
// it loses the guard, so an access violation in a diagnostics query takes the
// process down there rather than being swallowed, which is the same behaviour
// as the POSIX builds have always had.
#if defined(_MSC_VER)
static void SafeCallDiagGuarded(void (*fn)(VMContext&), VMContext& ctx) {
  __try { fn(ctx); } __except(EXCEPTION_EXECUTE_HANDLER) { }
}
#else
static inline void SafeCallDiagGuarded(void (*fn)(VMContext&), VMContext& ctx) {
  fn(ctx);
}
#endif

// Runs a query under the lock of the program it is about. Requests against two
// different documents no longer wait for each other.
static void SafeCallDiag(void (*fn)(VMContext&), VMContext& ctx, int prgm_index) {
  // The program is not freed while this has it. One that was released, before this or
  // while this waited, has nothing to answer from.
  size_t* prgm_obj;
  if(!APITools_GetObjectOf(ctx, prgm_index, APITOOLS_OBJECT_KIND, L"System.Diagnostics.Analysis", prgm_obj)) {
    return;
  }
  const HandleUse use(PROGRAM_KIND, prgm_obj);
  if(HandleTable::TakeBad()) {
    APITools_InvalidHandle(ctx);
    return;
  }
  ParsedProgram* program = (ParsedProgram*)use.Native();
  std::shared_ptr<ProgramState> state = GetProgramState(program);
  if(!state) {
    return;
  }

  std::lock_guard<std::recursive_mutex> lock(state->mutex);
  if(state->released) {
    // Released while this request was waiting for the lock. The AST is gone;
    // answering from it would be a use-after-free.
    return;
  }

  // Queries allocate too -- resolving a generic, inferring a type, synthesizing a
  // call -- and those nodes belong to the program being queried. Without this they
  // would land in the per-thread fallback factory and never be freed.
  ScopedProgramFactories scoped_factories(program);
  s_current_program = program;
  try {
    SafeCallDiagGuarded(fn, ctx);
  }
  catch(const CompilerFatal&) {
    // Backstop: the analysis catches its own (EnsureAnalyzed). Anything else that
    // reaches here would unwind through the VM's native-call frame and end the
    // process; the query answers with what it had instead.
  }
  s_current_program = nullptr;
}

static inline size_t safe_pos(int p) { return p > 0 ? static_cast<size_t>(p - 1) : 0; }

// Caller must hold the program's lock (SafeCallDiag does).
static ContextAnalyzer* EnsureAnalyzed(ParsedProgram* program, const std::wstring& lib_path)
{
  std::shared_ptr<ProgramState> state = GetProgramState(program);
  if(!state) {
    return nullptr;
  }

  if(state->analyzer && state->lib_path == lib_path) {
    return state->failed ? nullptr : state->analyzer;
  }

  delete state->analyzer;
  state->analyzer = nullptr;
  state->failed = false;
  state->lib_path.clear();

  // A failed analysis is remembered, not retried. It used to be deleted and
  // the next query ran Analyze() again on the same, already-analyzed tree: a
  // program with errors then reported errors the first pass never did
  // ("Generic to concrete size mismatch") and lost its symbols. Unseen while
  // every request parsed a fresh program; a program kept across requests
  // (the LSP, #1218) is queried many times.
  const std::chrono::steady_clock::time_point analyze_start = std::chrono::steady_clock::now();
  ContextAnalyzer* fresh = new ContextAnalyzer(program, lib_path, false);
  state->analyzer = fresh;
  state->lib_path = lib_path;
  try {
    state->failed = !fresh->Analyze();
  }
  catch(const CompilerFatal& fatal) {
    // A library that cannot be read or linked used to end this process with
    // exit(1), taking the language server and every open document with it. It
    // is an analysis failure like any other: reported as an error against the
    // program, and remembered so the analysis is not run again over a tree it
    // left half done.
    state->failed = true;
    program->SetErrorDiagnostics(std::vector<Diagnostic>(1, Diagnostic(DIAG_ERROR, program->GetFileName(), 1, 1, fatal.Message(), DIAG_CODE_FATAL)));
  }

  if(TimingEnabled()) {
    const double total_ms = ElapsedMs(analyze_start);

    // Library loading runs inside Analyze(), which the compiler does not time. A
    // second Linker loads the same libraries again, alone, and its time is
    // reported as the library share. It runs after the analysis, with the files
    // as warm as the analysis left them; it still lands within a few ms either
    // side of the load inside Analyze(), and on a small program it can exceed the
    // total, which reads as "all of it". Freeing it is not timed: the analysis
    // frees its own Linker only when the program goes.
    Linker* probe = new Linker(lib_path);
    const std::chrono::steady_clock::time_point link_start = std::chrono::steady_clock::now();
    try {
      probe->Load(false);
    }
    catch(const CompilerFatal&) {
      // the analysis above reported it
    }
    const double link_ms = ElapsedMs(link_start);
    delete probe;

    fwprintf(stderr, L"[lsp-timing] analyze program=%p ok=%d total_ms=%.3f link_ms=%.3f libs=%ls\n",
             (void*)program, state->failed ? 0 : 1, total_ms, link_ms, lib_path.c_str());
    fflush(stderr);
  }

  return state->failed ? nullptr : state->analyzer;
}


extern "C" {

  //
  // initialize diagnostics environment
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void load_lib(VMContext& context)
  {
#ifdef _DEBUG
    OpenLogger("debug.log");
#endif
  }

  //
  // release diagnostics resources
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void unload_lib()
  {
#ifdef _DEBUG
    CloseLogger();
#endif
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_tree_release(VMContext& context)
  {
    APITools_CloseHandle(context, PROGRAM_KIND, APITools_GetIntValue(context, 0));
  }

  //
  // Parse file
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_parse_file(VMContext& context)
  {
    const std::wstring src_file(APITools_GetText(context, 2));
    APITOOLS_ARGS_OK;

    std::vector<std::pair<std::wstring, std::wstring> > programs;

    const std::chrono::steady_clock::time_point parse_start = std::chrono::steady_clock::now();
    Parser parser(src_file, false, programs);
    const bool was_parsed = parser.Parse();

    ParsedProgram* progam = parser.GetProgram();
    ReportParse(progam, parse_start, 1, 0, 0);
    APITools_SetIntValue(context, 0, open_program(progam));
    APITools_SetIntValue(context, 1, was_parsed ? 1 : 0);
    APITools_SetIntValue(context, 3, 0);    // was the address of the symbol table, which nothing read
    APITools_SetIntValue(context, 4, HasUserUses(progam));
  }

  //
  // Parse text
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_parse_text(VMContext& context)
  {
    APITOOLS_ARRAY(names_array, 2, APITOOLS_STRING_ARRAY);
    const size_t names_array_size = APITools_GetArraySize(names_array);

    APITOOLS_ARRAY(texts_array, 3, APITOOLS_STRING_ARRAY);
    const size_t texts_array_size = APITools_GetArraySize(texts_array);

    if(names_array_size > 0 && names_array_size == texts_array_size) {
      std::vector<std::pair<std::wstring, std::wstring>> texts;
      size_t chars = 0;
      size_t lines = 0;
      for(size_t i = 0; i < texts_array_size; ++i) {
        const wchar_t* file_name = APITools_GetStringValue(names_array, i);
        const wchar_t* file_text = APITools_GetStringValue(texts_array, i);

        if(file_name && file_text) {
          texts.push_back(std::make_pair(file_name, file_text));
          if(TimingEnabled()) {
            const std::wstring& text = texts.back().second;
            chars += text.size();
            lines += std::count(text.begin(), text.end(), L'\n') + 1;
          }
        }
      }

      const std::chrono::steady_clock::time_point parse_start = std::chrono::steady_clock::now();
      Parser parser(L"", false, texts);
      const bool was_parsed = parser.Parse();

      ParsedProgram* progam = parser.GetProgram();
      ReportParse(progam, parse_start, texts.size(), chars, lines);
      APITools_SetIntValue(context, 0, open_program(progam));
      APITools_SetIntValue(context, 1, was_parsed ? 1 : 0);
      APITools_SetIntValue(context, 4, 0);    // as in diag_parse_file
      APITools_SetIntValue(context, 5, HasUserUses(progam));
    }
  }

  //
  // get diagnostics (error and warnings)
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_get_diagnosis_impl(VMContext& context)
  {
    APITOOLS_OBJECT(prgm_obj, 0, L"System.Diagnostics.Analysis");
    ParsedProgram* program = s_current_program;
    if(!program) {
      return;
    }

    const std::wstring uri = APITools_GetText(context, 1);
    const std::wstring lib_path = APITools_GetText(context, 2);
    APITOOLS_ARGS_OK;

    // if parsed
    if(prgm_obj[1]) {
      std::wstring full_lib_path = L"lang.obl";
        if(!lib_path.empty()) {
          full_lib_path += L',' + lib_path;
        }
        ContextAnalyzer* analyzer = EnsureAnalyzed(program, full_lib_path);
      const bool was_analyzed = (analyzer != nullptr);
      APITools_SetBoolValue(context, 3, was_analyzed);

      const std::vector<Diagnostic> warnings = program->GetWarningDiagnostics();
      if(!was_analyzed || !warnings.empty()) {
        std::vector<Diagnostic> errors = program->GetErrorDiagnostics();
        size_t* diagnostics_array = FormatErrors(context, errors, warnings);
        prgm_obj[3] = (size_t)diagnostics_array;
      }
    }
    else {
      std::vector<Diagnostic> errors = program->GetErrorDiagnostics();
      size_t* diagnostics_array = FormatErrors(context, errors);
      prgm_obj[3] = (size_t)diagnostics_array;
    }
  }

  //
  // get symbols
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_get_symbols_impl(VMContext& context)
  {
    APITOOLS_OBJECT(prgm_obj, 0, L"System.Diagnostics.Analysis");
    ParsedProgram* program = s_current_program;
    if(!program) {
      return;
    }

    const std::wstring uri = APITools_GetText(context, 1);

    const std::wstring lib_path = APITools_GetText(context, 2);
    APITOOLS_ARGS_OK;

    // if parsed
    bool was_analyzed = false;
    if(prgm_obj[1]) {
      std::wstring full_lib_path = L"lang.obl";
        if(!lib_path.empty()) {
          full_lib_path += L',' + lib_path;
        }
        ContextAnalyzer* analyzer = EnsureAnalyzed(program, full_lib_path);
      was_analyzed = (analyzer != nullptr);
    }

    // Top-level entries: a namespace Result per named bundle (classes as its
    // children), and the classes of an unnamed bundle directly. The bundle array
    // used to be allocated INSIDE the loop, once per named bundle, so only the
    // last bundle's slot survived and every earlier one was Nil -- a file with
    // two bundles (lib_src/json.obs), or any multi-file workspace, crashed the
    // LSP's documentSymbol walking a Nil child (#1214). An unnamed bundle next to
    // a named one also lost its classes.
    std::vector<size_t*> top_level;

    // bundles
    std::wstring file_uri;
    const std::vector<ParsedBundle*> bundles = program->GetBundles();

    for(size_t i = 0; i < bundles.size(); ++i) {
      ParsedBundle* bundle = bundles[i];

      if(file_uri.empty()) {
        file_uri = bundle->GetFileName();
      }

      // bundle
      size_t* bundle_symb_obj = nullptr;
      const std::wstring bundle_name = bundle->GetName();
      if(!bundle_name.empty()) {
        bundle_symb_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
        bundle_symb_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, bundle_name);
        bundle_symb_obj[ResultPosition::POS_DESC] = (size_t)APITools_CreateStringObject(context, bundle->GetFileName());
        bundle_symb_obj[ResultPosition::POS_TYPE] = ResultType::TYPE_NAMESPACE; // namespace type
        // 0-based, as the class entries below are; these were the parser's
        // 1-based values, so the namespace began a line late
        bundle_symb_obj[ResultPosition::POS_START_LINE] = bundle->GetLineNumber() - 1;
        bundle_symb_obj[ResultPosition::POS_START_POS] = safe_pos(bundle->GetLinePosition());
        bundle_symb_obj[ResultPosition::POS_END_LINE] = bundle->GetEndLineNumber() - 1;
        bundle_symb_obj[ResultPosition::POS_END_POS] = bundle->GetEndLinePosition();

        top_level.push_back(bundle_symb_obj);
      }

      // get classes and enums
      const std::vector<Class*> klasses = bundle->GetClasses();
      const std::vector<Enum*> eenums = bundle->GetEnums();

      // classes
      size_t* klass_array = APITools_MakeIntArray(context, (int)(klasses.size() + eenums.size()));
      size_t* klass_array_ptr = klass_array + 3;

      size_t index = 0;
      for(size_t j = 0; j < klasses.size(); ++j) {
        Class* klass = klasses[j];

        size_t* klass_symb_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
        klass_symb_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, klass->GetName());
        klass_symb_obj[ResultPosition::POS_DESC] = (size_t)APITools_CreateStringObject(context, klass->GetFileName());
        // an interface is its own kind of symbol in an outline
        klass_symb_obj[ResultPosition::POS_TYPE] = klass->IsInterface() ? ResultType::TYPE_INTERFACE : ResultType::TYPE_CLASS;
        klass_symb_obj[ResultPosition::POS_START_LINE] = klass->GetLineNumber() - 1;
        klass_symb_obj[ResultPosition::POS_START_POS] = safe_pos(klass->GetLinePosition());
        klass_symb_obj[ResultPosition::POS_END_LINE] = klass->GetEndLineNumber() - 1;
        klass_symb_obj[ResultPosition::POS_END_POS] = klass->GetEndLinePosition() - 1;
        klass_array_ptr[index++] = (size_t)klass_symb_obj;

        // methods
        std::vector<Method*> mthds = klass->GetMethods();
        size_t* mthds_array = APITools_MakeIntArray(context, (int)mthds.size());
        size_t* mthds_array_ptr = mthds_array + 3;
        for(size_t k = 0; k < mthds.size(); ++k) {
          Method* mthd = mthds[k];

          size_t* mthd_symb_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");

          std::wstring mthd_name = mthd->GetName();
          const size_t mthd_name_index = mthd_name.find_last_of(L':');
          if(mthd_name_index != std::wstring::npos) {
            mthd_name = mthd_name.substr(mthd_name_index + 1, mthd_name.size() - mthd_name_index - 1);
          }
          mthd_symb_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, mthd_name);
          mthd_symb_obj[ResultPosition::POS_DESC] = (size_t)APITools_CreateStringObject(context, mthd->GetFileName());

          if(mthd->IsStatic()) {
            mthd_symb_obj[ResultPosition::POS_TYPE] = ResultType::TYPE_FUNC; // function
          }
          else {
            switch(mthd->GetMethodType()) {
            case NEW_PUBLIC_METHOD:
            case NEW_PRIVATE_METHOD:
              mthd_symb_obj[ResultPosition::POS_TYPE] = ResultType::TYPE_CONSTR; // constructor
              break;

            default:
              mthd_symb_obj[ResultPosition::POS_TYPE] = ResultType::TYPE_METHOD; // method
              break;
            }
          }

          mthd_symb_obj[ResultPosition::POS_START_LINE] = (size_t)mthd->GetLineNumber() - 1;
          mthd_symb_obj[ResultPosition::POS_START_POS] = safe_pos(mthd->GetLinePosition());
          mthd_symb_obj[ResultPosition::POS_END_LINE] = (size_t)mthd->GetEndLineNumber() - 2;
          mthd_symb_obj[ResultPosition::POS_END_POS] = mthd->GetEndLinePosition();
          mthds_array_ptr[k] = (size_t)mthd_symb_obj;
        }
        klass_symb_obj[ResultPosition::POS_CHILDREN] = (size_t)mthds_array;
      }

      // enums
      for(size_t j = 0; j < eenums.size(); ++j) {
        Enum* eenum = eenums[j];

        std::wstring eenum_name = eenum->GetName();
        const size_t eenum_name_index = eenum_name.find_last_of(L'#');
        if(eenum_name_index != std::wstring::npos) {
          eenum_name = eenum_name.substr(eenum_name_index + 1, eenum_name.size() - eenum_name_index - 1);
        }

        size_t* eenum_symb_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
        eenum_symb_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, eenum_name);
        eenum_symb_obj[ResultPosition::POS_DESC] = (size_t)APITools_CreateStringObject(context, eenum->GetFileName());
        eenum_symb_obj[ResultPosition::POS_TYPE] = ResultType::TYPE_ENUM; // enum type
        // 0-based, as the classes are: these were the parser's 1-based values,
        // so an enum's symbol started on the line after its declaration
        eenum_symb_obj[ResultPosition::POS_START_LINE] = eenum->GetLineNumber() - 1;
        eenum_symb_obj[ResultPosition::POS_START_POS] = safe_pos(eenum->GetLinePosition());
        eenum_symb_obj[ResultPosition::POS_END_LINE] = eenum->GetEndLineNumber() - 1;
        eenum_symb_obj[ResultPosition::POS_END_POS] = safe_pos(eenum->GetEndLinePosition());
        klass_array_ptr[index++] = (size_t)eenum_symb_obj;
      }

      // attach the classes to their bundle, or list them at the top level
      if(bundle_symb_obj) {
        bundle_symb_obj[ResultPosition::POS_CHILDREN] = (size_t)klass_array;
      }
      else {
        for(size_t j = 0; j < index; ++j) {
          top_level.push_back((size_t*)klass_array_ptr[j]);
        }
      }
    }

    size_t* top_array = APITools_MakeIntArray(context, (int)top_level.size());
    size_t* top_array_ptr = top_array + 3;
    for(size_t i = 0; i < top_level.size(); ++i) {
      top_array_ptr[i] = (size_t)top_level[i];
    }

    // file root
    size_t* file_symb_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
    file_symb_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, file_uri);
    file_symb_obj[ResultPosition::POS_CODE] = was_analyzed ? 1 : 0;
    file_symb_obj[ResultPosition::POS_TYPE] = ResultType::TYPE_FILE; // file type
    file_symb_obj[ResultPosition::POS_CHILDREN] = (size_t)top_array;
    file_symb_obj[ResultPosition::POS_START_LINE] = file_symb_obj[ResultPosition::POS_START_POS] = file_symb_obj[ResultPosition::POS_END_LINE] = file_symb_obj[ResultPosition::POS_END_POS] = -1;

    prgm_obj[2] = (size_t)file_symb_obj;
  }

  //
  // find definition
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_find_definition_impl(VMContext& context)
  {
    APITOOLS_OBJECT(prgm_obj, 1, L"System.Diagnostics.Analysis");
    ParsedProgram* program = s_current_program;
    if(!program) {
      return;
    }

    const std::wstring uri = APITools_GetText(context, 2);
    const int line_num = (int)APITools_GetIntValue(context, 3);
    const int line_pos = (int)APITools_GetIntValue(context, 4);

    const std::wstring lib_path = APITools_GetText(context, 5);
    APITOOLS_ARGS_OK;

    // TODO: check the right file
    Class* klass; Method* method; SymbolTable* table;
    if(program->FindMethodOrClass(uri, line_num, klass, method, table)) {
      // method level
      if(method) {
        std::wstring full_lib_path = L"lang.obl";
        if(!lib_path.empty()) {
          full_lib_path += L',' + lib_path;
        }
        ContextAnalyzer* analyzer = EnsureAnalyzed(program, full_lib_path);
        if(analyzer) {
          std::wstring found_name; int found_line; int found_start_pos; int found_end_pos; Class* klass = nullptr;
          Enum* eenum = nullptr; ; EnumItem* eenum_item = nullptr;
          if(analyzer->GetDefinition(method, line_num, line_pos, found_name, found_line, found_start_pos, found_end_pos, klass, eenum, eenum_item)) {
            ParseNode* node = nullptr;

            // class
            if(klass) {
              node = klass;
            }
            // enum item â€” only use eenum_item if it was actually found
            else if(eenum && eenum_item) {
              node = eenum_item;
            }
            // method
            else if(method) {
              node = method;
            }

            // Guard against null node (e.g., enum without item, method
            // returned but somehow still null) and invalid line numbers.
            if(node && node->GetLineNumber() > 0) {
              size_t* def_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
              def_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, found_name);
              def_obj[ResultPosition::POS_DESC] = (size_t)APITools_CreateStringObject(context, node->GetFileName());
              def_obj[ResultPosition::POS_START_LINE] = (size_t)node->GetLineNumber() - 1;
              def_obj[ResultPosition::POS_END_LINE] = def_obj[ResultPosition::POS_START_LINE];
              def_obj[ResultPosition::POS_START_POS] = safe_pos(node->GetLinePosition());
              def_obj[ResultPosition::POS_END_POS] = (size_t)node->GetLinePosition() + 80;
              APITools_SetObjectValue(context, 0, def_obj);
            }
          }
        }
      }
      // class level
      else {
        std::wstring full_lib_path = L"lang.obl";
        if(!lib_path.empty()) {
          full_lib_path += L',' + lib_path;
        }
        ContextAnalyzer* analyzer = EnsureAnalyzed(program, full_lib_path);
        if(analyzer) {
          Class* found_klass = nullptr;
          if(analyzer->GetDefinition(klass, line_num, line_pos, found_klass)) {
            size_t* def_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
            def_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, found_klass->GetName());
            def_obj[ResultPosition::POS_DESC] = (size_t)APITools_CreateStringObject(context, found_klass->GetFileName());
            def_obj[ResultPosition::POS_START_LINE] = (size_t)found_klass->GetLineNumber() - 1;
            def_obj[ResultPosition::POS_END_LINE] = def_obj[ResultPosition::POS_START_LINE];
            def_obj[ResultPosition::POS_START_POS] = safe_pos(found_klass->GetLinePosition());
            def_obj[ResultPosition::POS_END_POS] = (size_t)found_klass->GetLinePosition() + 80;
            APITools_SetObjectValue(context, 0, def_obj);
          }
        }
      }
    }
  }

  //
  // find declaration
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_find_declaration_impl(VMContext& context)
  {
    APITOOLS_OBJECT(prgm_obj, 1, L"System.Diagnostics.Analysis");
    ParsedProgram* program = s_current_program;
    if(!program) {
      return;
    }

    const std::wstring uri = APITools_GetText(context, 2);
    const int line_num = (int)APITools_GetIntValue(context, 3);
    const int line_pos = (int)APITools_GetIntValue(context, 4);

    const std::wstring lib_path = APITools_GetText(context, 5);
    APITOOLS_ARGS_OK;

    Class* klass; Method* method; SymbolTable* table;
    if(program->FindMethodOrClass(uri, line_num, klass, method, table)) {
      if(method) {
        std::wstring full_lib_path = L"lang.obl";
        if(!lib_path.empty()) {
          full_lib_path += L',' + lib_path;
        }
        ContextAnalyzer* analyzer = EnsureAnalyzed(program, full_lib_path);
        if(analyzer) {
          std::wstring found_name; int found_line; int found_start_pos; int found_end_pos;
          if(analyzer->GetDeclaration(method, line_num, line_pos, found_name, found_line, found_start_pos, found_end_pos)) {
            size_t* dcrl_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
            dcrl_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, found_name);
            dcrl_obj[ResultPosition::POS_START_LINE] = dcrl_obj[ResultPosition::POS_END_LINE] = (size_t)found_line - 1;
            dcrl_obj[ResultPosition::POS_START_POS] = (size_t)found_start_pos - 1;
            dcrl_obj[ResultPosition::POS_END_POS] = (size_t)found_end_pos - 1;

            APITools_SetObjectValue(context, 0, dcrl_obj);
          }
        }
      }
    }
  }

  //
  // completion
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_completion_help_impl(VMContext& context)
  {
    APITOOLS_OBJECT(prgm_obj, 1, L"System.Diagnostics.Analysis");
    ParsedProgram* program = s_current_program;
    if(!program) {
      return;
    }

    const std::wstring uri = APITools_GetText(context, 2);
    const int line_num = (int)APITools_GetIntValue(context, 3);
    const int line_pos = (int)APITools_GetIntValue(context, 4);

    const std::wstring var_str = APITools_GetText(context, 5);
    const std::wstring mthd_str = APITools_GetText(context, 6);
    const std::wstring lib_path = APITools_GetText(context, 7);
    APITOOLS_ARGS_OK;

    Class* klass; Method* method; SymbolTable* table;
    if(program->FindMethodOrClass(uri, line_num, klass, method, table)) {
      if(method) {
        std::wstring full_lib_path = L"lang.obl";
        if(!lib_path.empty()) {
          full_lib_path += L',' + lib_path;
        }
        ContextAnalyzer* analyzer = EnsureAnalyzed(program, full_lib_path);
        if(analyzer) {
          std::vector<std::pair<int, std::wstring>> completions;

          if(analyzer->GetCompletion(program, method, var_str, mthd_str, line_num, line_pos, completions)) {
            size_t* sig_root_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
            sig_root_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, L"Completions");

            size_t* completions_array = APITools_MakeIntArray(context, (int)completions.size());
            size_t* completions_array_ptr = completions_array + 3;

            for(size_t i = 0; i < completions.size(); ++i) {
              std::pair<int, std::wstring> completion = completions[i];
              size_t* completion_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");

              completion_obj[ResultPosition::POS_CODE] = completion.first;
              completion_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, completion.second);

              completions_array_ptr[i] = (size_t)completion_obj;
            }

            // set result
            sig_root_obj[ResultPosition::POS_CHILDREN] = (size_t)completions_array;
            APITools_SetObjectValue(context, 0, sig_root_obj);
          }
        }
      }
    }
  }

  //
  // code action
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_code_action_impl(VMContext& context)
  {
    APITOOLS_OBJECT(prgm_obj, 1, L"System.Diagnostics.Analysis");
    ParsedProgram* program = s_current_program;
    if(!program) {
      return;
    }

    const std::wstring uri = APITools_GetText(context, 2);
    const int start_line = (int)APITools_GetIntValue(context, 3);
    const int start_char = (int)APITools_GetIntValue(context, 4);
    const std::wstring cls_var_name = APITools_GetText(context, 5);
    APITOOLS_ARGS_OK;

    size_t* code_action_obj = nullptr;

    // every bundle's symbols: the program's slot 6 holds the parser's last ones, those of the last bundle
    const std::vector<ParsedBundle*> bundles = program ? program->GetBundles() : std::vector<ParsedBundle*>();
    for(size_t b = 0; code_action_obj == nullptr && b < bundles.size(); ++b) {
      SymbolTableManager* table_mgr = bundles[b]->GetSymbolTableManager();
      std::vector<std::wstring> namescopes = table_mgr->GetNamescopes();
      for(size_t i = 0; code_action_obj == nullptr && i < namescopes.size(); ++i) {
        std::wstring namescope = namescopes[i];

        std::vector<SymbolEntry*> entries = table_mgr->GetEntries(namescope);
        for(size_t j = 0; code_action_obj == nullptr && j < entries.size(); ++j) {
          SymbolEntry* entry = entries[j];
          // Guard against null type (can happen for entries created before
          // type resolution, e.g., inferred-type locals from `:=`).
          if(entry == nullptr || entry->GetType() == nullptr || entry->GetFileName() != uri) {
            continue;
          }
          if(entry->GetType()->GetType() == CLASS_TYPE) {
            const std::wstring entry_dec_var_name = entry->GetName();
            const size_t entry_var_index = entry_dec_var_name.find_last_of(L':');

            if(entry_var_index != std::wstring::npos) {
              const std::wstring entry_type_name = entry->GetType()->GetName();
              const std::wstring entry_var_name = entry_dec_var_name.substr(entry_var_index + 1);

              // declaration match
              if(entry->GetLineNumber() == start_line + 1 && entry->GetLinePosition() == start_char + 1 && entry_type_name == cls_var_name) {
                code_action_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
                code_action_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, entry_type_name);
                code_action_obj[ResultPosition::POS_DESC] = (size_t)APITools_CreateStringObject(context, entry_var_name);
                code_action_obj[ResultPosition::POS_START_LINE] = entry->GetType()->GetLineNumber() - 1;
                code_action_obj[ResultPosition::POS_START_POS] = safe_pos(entry->GetType()->GetLinePosition());
              }
              // variable match
              else if(entry->GetLineNumber() <= start_line + 1 && entry->GetLinePosition() <= start_char + 1) {
                if(entry_var_name == cls_var_name) {
                  code_action_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
                  code_action_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, entry_type_name);
                  code_action_obj[ResultPosition::POS_DESC] = (size_t)APITools_CreateStringObject(context, entry_var_name);
                  code_action_obj[ResultPosition::POS_START_LINE] = entry->GetType()->GetLineNumber() - 1;
                  code_action_obj[ResultPosition::POS_START_POS] = safe_pos(entry->GetType()->GetLinePosition());
                }
              }
            }
          }
        }
      }
    }

    APITools_SetObjectValue(context, 0, code_action_obj);
  }

  //
  // hover support
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_hover_impl(VMContext& context)
  {
    APITOOLS_OBJECT(prgm_obj, 1, L"System.Diagnostics.Analysis");
    ParsedProgram* program = s_current_program;
    if(!program) {
      return;
    }

    const std::wstring uri = APITools_GetText(context, 2);
    const int line_num = (int)APITools_GetIntValue(context, 3);
    const int line_pos = (int)APITools_GetIntValue(context, 4);

    const std::wstring var_str = APITools_GetText(context, 5);
    const std::wstring mthd_str = APITools_GetText(context, 6);
    std::wstring lib_path = APITools_GetText(context, 7);
    APITOOLS_ARGS_OK;
    Class* klass = nullptr; Method* method = nullptr; SymbolTable* table = nullptr;
    if(program && program->FindMethodOrClass(uri, line_num, klass, method, table)) {
      if(method) {
        std::wstring full_lib_path = L"lang.obl";
        if(!lib_path.empty()) {
          full_lib_path += L',' + lib_path;
        }
        ContextAnalyzer* analyzer = EnsureAnalyzed(program, full_lib_path);
        if(analyzer) {
          std::wstring found_name; int found_line = 0; int found_start_pos = 0; int found_end_pos = 0;
          Expression* found_expression = nullptr; SymbolEntry* found_entry = nullptr;

          size_t* hover_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
          if(analyzer->GetHover(method, line_num, line_pos, found_name, found_line, found_start_pos, found_end_pos, found_expression, found_entry)) {
            if(found_expression) {
              if(found_expression->GetExpressionType() == METHOD_CALL_EXPR) {
                MethodCall* called_method = static_cast<MethodCall*>(found_expression);

                // POS_DESC (method name) only when cursor is on the method token, not the
                // variable/class token. Without this guard, hovering `counter` in
                // `counter->Increment()` showed `Counter::Increment` instead of `Counter`.
                const bool on_method_token = (found_name == called_method->GetMethodName() &&
                                              found_name != called_method->GetVariableName());

                // variable type
                SymbolEntry* called_method_entry = called_method->GetEntry();
                if(called_method_entry && called_method_entry->GetType()) {
                  hover_obj[ResultPosition::POS_TYPE] = called_method_entry->GetType()->GetType();
                  hover_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, called_method_entry->GetType()->GetName());
                }
                else if(called_method->GetVariable() && called_method->GetVariable()->GetEntry() &&
                        called_method->GetVariable()->GetEntry()->GetType()) {
                  called_method_entry = called_method->GetVariable()->GetEntry();
                  hover_obj[ResultPosition::POS_TYPE] = called_method_entry->GetType()->GetType();
                  hover_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, called_method_entry->GetType()->GetName());
                }
                else if(called_method->GetMethod() && called_method->GetMethod()->GetClass()) {
                  // Constructor / static-style call (e.g. `Counter->New()`): no entry or
                  // variable, but the Method binds back to the class. Render the class type.
                  Class* call_klass = called_method->GetMethod()->GetClass();
                  hover_obj[ResultPosition::POS_TYPE] = frontend::CLASS_TYPE;
                  hover_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, call_klass->GetName());
                }

                if(on_method_token) {
                  hover_obj[ResultPosition::POS_DESC] = (size_t)APITools_CreateStringObject(context, called_method->GetMethodName());
                }
              }
              else if(found_expression->GetExpressionType() == VAR_EXPR) {
                Variable* called_variable = static_cast<Variable*>(found_expression);
                found_entry = called_variable->GetEntry();
              }
            }
          }

          if(found_entry && found_entry->GetType()) {
            Type* found_type = found_entry->GetType();
            hover_obj[ResultPosition::POS_TYPE] = found_type->GetType();

            switch(found_type->GetType()) {
            case frontend::BYTE_TYPE:
              hover_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, L"System.$Byte");
              break;

            case frontend::CHAR_TYPE:
              hover_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, L"System.$Char");
              break;

            case frontend::INT_TYPE:
              hover_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, L"System.$Int");
              break;

            case frontend::FLOAT_TYPE:
              hover_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, L"System.$Float");
              break;

            case frontend::BOOLEAN_TYPE:
              hover_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, L"System.$Bool");
              break;

            default:
              hover_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, found_type->GetName());
              break;
            }
          }

          APITools_SetObjectValue(context, 0, hover_obj);
        }
      }
    }
  }

  //
  // help signature
  //
  void diag_signature_help_impl(VMContext& context)
  {
    APITOOLS_OBJECT(prgm_obj, 1, L"System.Diagnostics.Analysis");
    ParsedProgram* program = s_current_program;
    if(!program) {
      return;
    }

    const std::wstring uri = APITools_GetText(context, 2);

    const int line_num = (int)APITools_GetIntValue(context, 3);
    const int line_pos = (int)APITools_GetIntValue(context, 4);
    (void)line_pos;

    const std::wstring var_str = APITools_GetText(context, 5);
    const std::wstring mthd_str = APITools_GetText(context, 6);
    const std::wstring lib_path = APITools_GetText(context, 7);
    APITOOLS_ARGS_OK;

    Class* klass; Method* method; SymbolTable* table;
    if(program->FindMethodOrClass(uri, line_num, klass, method, table)) {
      if(method) {
        std::wstring full_lib_path = L"lang.obl";
        if(!lib_path.empty()) {
          full_lib_path += L',' + lib_path;
        }
        ContextAnalyzer* analyzer = EnsureAnalyzed(program, full_lib_path);
        if(analyzer) {
          std::vector<Method*> found_methods; std::vector<LibraryMethod*> found_lib_methods;
          if(analyzer->GetSignature(method, var_str, mthd_str, found_methods, found_lib_methods)) {
            size_t* sig_root_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
            sig_root_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, mthd_str);
            sig_root_obj[ResultPosition::POS_CODE] = found_methods.empty();

            if(!found_methods.empty()) {
              size_t* signature_array = APITools_MakeIntArray(context, (int)found_methods.size());
              size_t* signature_array_array_ptr = signature_array + 3;

              for(size_t i = 0; i < found_methods.size(); ++i) {
                Method* found_method = found_methods[i];

                size_t* mthd_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
                mthd_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, found_method->GetUserName());

                // TODO: params
                std::vector<frontend::Declaration*> declarations = found_method->GetDeclarations()->GetDeclarations();
                size_t* mthd_parm_array = APITools_MakeIntArray(context, (int)declarations.size());
                size_t* mthd_parm_array_ptr = mthd_parm_array + 3;

                for(size_t j = 0; j < declarations.size(); ++j) {
                  std::wstring type_name; GetTypeName(declarations[j]->GetEntry()->GetType(), type_name);
                  size_t* mthd_parm_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
                  mthd_parm_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, type_name);

                  mthd_parm_array_ptr[j] = (size_t)mthd_parm_obj;
                }
                mthd_obj[ResultPosition::POS_CHILDREN] = (size_t)mthd_parm_array;

                signature_array_array_ptr[i] = (size_t)mthd_obj;
              }

              sig_root_obj[ResultPosition::POS_CHILDREN] = (size_t)signature_array;
            }
            else {
              size_t* signature_array = APITools_MakeIntArray(context, (int)found_lib_methods.size());
              size_t* signature_array_array_ptr = signature_array + 3;

              for(size_t i = 0; i < found_lib_methods.size(); ++i) {
                LibraryMethod* found_lib_method = found_lib_methods[i];

                size_t* mthd_lib_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
                mthd_lib_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, found_lib_method->GetUserName());

                // TODO: params
                std::vector<frontend::Type*> declarations = found_lib_method->GetDeclarationTypes();
                size_t* mthd_parm_array = APITools_MakeIntArray(context, (int)declarations.size());
                size_t* mthd_parm_array_ptr = mthd_parm_array + 3;

                for(size_t j = 0; j < declarations.size(); ++j) {
                  std::wstring type_name; GetTypeName(declarations[j], type_name);
                  size_t* mthd_parm_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
                  mthd_parm_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, type_name);

                  mthd_parm_array_ptr[j] = (size_t)mthd_parm_obj;
                }
                mthd_lib_obj[ResultPosition::POS_CHILDREN] = (size_t)mthd_parm_array;

                signature_array_array_ptr[i] = (size_t)mthd_lib_obj;
              }

              sig_root_obj[ResultPosition::POS_CHILDREN] = (size_t)signature_array;
            }

            // set result
            APITools_SetObjectValue(context, 0, sig_root_obj);
          }
        }
      }
    }
  }

  //
  // code rename
  //
  void diag_code_rename_impl(VMContext& context)
  {
    APITOOLS_OBJECT(prgm_obj, 0, L"System.Diagnostics.Analysis");
    ParsedProgram* program = s_current_program;
    if(!program) {
      return;
    }

    const std::wstring uri = APITools_GetText(context, 1);

    const int line_num = (int)APITools_GetIntValue(context, 2);
    const int line_pos = (int)APITools_GetIntValue(context, 3);
    const std::wstring lib_path = APITools_GetText(context, 4);
    APITOOLS_ARGS_OK;

    // Slot 5, not 4. Analysis declares @references_results at 4 and
    // @rename_results at 5, and Analysis::CodeRename() returns @rename_results
    // -- which nothing ever wrote, so the method returned Nil on every call and
    // the whole entry point was dead. It is a public System.Diagnostics API, and
    // the LSP only escaped it by calling FindReferences instead.
    constexpr size_t ANALYSIS_SLOT_RENAME_RESULTS = 5;   // Analysis::@rename_results
    prgm_obj[ANALYSIS_SLOT_RENAME_RESULTS] = (size_t)GetExpressionsCalls(context, program, uri, line_num, line_pos, lib_path);
  }

  // These two took the old global lock directly rather than going through the
  // wrapper, which is exactly the fragility issue #659 called out: an entry point
  // that forgets the guard loses it silently. Routing them through SafeCallDiag
  // gives them the program lock and the SEH guard the others already had.
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_signature_help(VMContext& context) { SafeCallDiag(diag_signature_help_impl, context, 1); }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_code_rename(VMContext& context) { SafeCallDiag(diag_code_rename_impl, context, 0); }

  //
  // find references
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_find_references_impl(VMContext& context)
  {
    APITOOLS_OBJECT(prgm_obj, 0, L"System.Diagnostics.Analysis");
    ParsedProgram* program = s_current_program;
    if(!program) {
      return;
    }

    const std::wstring uri = APITools_GetText(context, 1);

    const int line_num = (int)APITools_GetIntValue(context, 2);
    const int line_pos = (int)APITools_GetIntValue(context, 3);
    const std::wstring lib_path = APITools_GetText(context, 4);
    APITOOLS_ARGS_OK;

    constexpr size_t ANALYSIS_SLOT_REFERENCES_RESULTS = 4;  // Analysis::@references_results
    prgm_obj[ANALYSIS_SLOT_REFERENCES_RESULTS] = (size_t)GetExpressionsCalls(context, program, uri, line_num, line_pos, lib_path);
  }

  //
  // find type definition (go to the type of a symbol)
  //
  void diag_find_type_definition_impl(VMContext& context)
  {
    APITOOLS_OBJECT(prgm_obj, 1, L"System.Diagnostics.Analysis");
    ParsedProgram* program = s_current_program;
    if(!program) {
      return;
    }

    const std::wstring uri = APITools_GetText(context, 2);
    const int line_num = (int)APITools_GetIntValue(context, 3);
    const int line_pos = (int)APITools_GetIntValue(context, 4);
    const std::wstring lib_path = APITools_GetText(context, 5);
    APITOOLS_ARGS_OK;

    Class* klass; Method* method; SymbolTable* table;
    if(program->FindMethodOrClass(uri, line_num, klass, method, table)) {
      if(method) {
        std::wstring full_lib_path = L"lang.obl";
        if(!lib_path.empty()) {
          full_lib_path += L',' + lib_path;
        }
        ContextAnalyzer* analyzer = EnsureAnalyzed(program, full_lib_path);
        if(analyzer) {
          std::wstring found_name; int found_line = 0; int found_start_pos = 0; int found_end_pos = 0;
          Expression* found_expression = nullptr; SymbolEntry* found_entry = nullptr;

          if(analyzer->GetHover(method, line_num, line_pos, found_name, found_line, found_start_pos, found_end_pos, found_expression, found_entry)) {
            // resolve type from expression or entry
            Type* resolved_type = nullptr;

            if(found_expression) {
              if(found_expression->GetExpressionType() == METHOD_CALL_EXPR) {
                MethodCall* mc = static_cast<MethodCall*>(found_expression);
                SymbolEntry* mc_entry = mc->GetEntry();
                if(mc_entry && mc_entry->GetType()) {
                  resolved_type = mc_entry->GetType();
                }
                else if(mc->GetVariable() && mc->GetVariable()->GetEntry() && mc->GetVariable()->GetEntry()->GetType()) {
                  resolved_type = mc->GetVariable()->GetEntry()->GetType();
                }
              }
              else if(found_expression->GetExpressionType() == VAR_EXPR) {
                Variable* var = static_cast<Variable*>(found_expression);
                if(var->GetEntry() && var->GetEntry()->GetType()) {
                  resolved_type = var->GetEntry()->GetType();
                }
              }
            }

            if(!resolved_type && found_entry && found_entry->GetType()) {
              resolved_type = found_entry->GetType();
            }

            // if CLASS_TYPE, search for the class definition in program bundles
            if(resolved_type && resolved_type->GetType() == frontend::CLASS_TYPE) {
              Class* type_class = nullptr;
              const std::wstring type_name = resolved_type->GetName();
              std::vector<ParsedBundle*> bundles = program->GetBundles();
              for(size_t bi = 0; !type_class && bi < bundles.size(); ++bi) {
                std::vector<Class*> classes = bundles[bi]->GetClasses();
                for(size_t ci = 0; ci < classes.size(); ++ci) {
                  if(classes[ci]->GetName() == type_name) {
                    type_class = classes[ci];
                    break;
                  }
                }
              }
              if(type_class && type_class->GetLineNumber() > 0) {
                size_t* def_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
                def_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, type_class->GetName());
                def_obj[ResultPosition::POS_DESC] = (size_t)APITools_CreateStringObject(context, type_class->GetFileName());
                def_obj[ResultPosition::POS_START_LINE] = (size_t)type_class->GetLineNumber() - 1;
                def_obj[ResultPosition::POS_END_LINE] = def_obj[ResultPosition::POS_START_LINE];
                def_obj[ResultPosition::POS_START_POS] = safe_pos(type_class->GetLinePosition());
                def_obj[ResultPosition::POS_END_POS] = (size_t)type_class->GetLinePosition() + 80;
                APITools_SetObjectValue(context, 0, def_obj);
              }
            }
          }
        }
      }
    }
  }

  //
  // find implementations (classes implementing interface, methods overriding virtual)
  //
  void diag_find_implementation_impl(VMContext& context)
  {
    APITOOLS_OBJECT(prgm_obj, 1, L"System.Diagnostics.Analysis");
    ParsedProgram* program = s_current_program;
    if(!program) {
      return;
    }

    const std::wstring uri = APITools_GetText(context, 2);
    const int line_num = (int)APITools_GetIntValue(context, 3);
    const int line_pos = (int)APITools_GetIntValue(context, 4);
    const std::wstring lib_path = APITools_GetText(context, 5);
    APITOOLS_ARGS_OK;

    Class* klass; Method* method; SymbolTable* table;
    if(program->FindMethodOrClass(uri, line_num, klass, method, table)) {
      std::wstring full_lib_path = L"lang.obl";
      if(!lib_path.empty()) {
        full_lib_path += L',' + lib_path;
      }
      ContextAnalyzer* analyzer = EnsureAnalyzed(program, full_lib_path);
      if(!analyzer) return;

      // resolve the symbol at cursor
      std::wstring target_name;
      bool target_is_class = false;
      bool target_is_method = false;
      std::wstring target_method_name;

      if(method) {
        std::wstring found_name; int found_line; int found_start_pos; int found_end_pos;
        Class* found_klass = nullptr; Enum* eenum = nullptr; EnumItem* eenum_item = nullptr;
        if(analyzer->GetDefinition(method, line_num, line_pos, found_name, found_line, found_start_pos, found_end_pos, found_klass, eenum, eenum_item)) {
          if(found_klass) {
            target_name = found_klass->GetName();
            target_is_class = true;
          }
          else {
            // check if cursor is on a method call
            bool is_var;
            std::vector<Expression*> exprs = FetchRenamedExpressions(method, *analyzer, line_num, line_pos, is_var);
            if(!is_var && !exprs.empty() && exprs[0]->GetExpressionType() == METHOD_CALL_EXPR) {
              MethodCall* mc = static_cast<MethodCall*>(exprs[0]);
              Method* resolved = mc->GetMethod();
              if(resolved && resolved->IsVirtual()) {
                target_method_name = resolved->GetName();
                target_is_method = true;
              }
            }
          }
        }
      }
      else {
        // class level - cursor on class name
        Class* found_klass = nullptr;
        if(analyzer->GetDefinition(klass, line_num, line_pos, found_klass)) {
          if(found_klass) {
            target_name = found_klass->GetName();
            target_is_class = true;
          }
        }
        else {
          target_name = klass->GetName();
          target_is_class = true;
        }
      }

      // collect implementations
      std::vector<ParseNode*> results;

      if(target_is_class) {
        // find all classes that implement this interface or extend this class
        std::vector<ParsedBundle*> bundles = program->GetBundles();
        for(size_t i = 0; i < bundles.size(); ++i) {
          std::vector<Class*> classes = bundles[i]->GetClasses();
          for(size_t j = 0; j < classes.size(); ++j) {
            Class* cls = classes[j];
            if(cls->GetName() == target_name) continue;

            // check interfaces
            const std::vector<std::wstring> iface_names = cls->GetInterfaceNames();
            for(size_t k = 0; k < iface_names.size(); ++k) {
              if(iface_names[k] == target_name) {
                results.push_back(cls);
                break;
              }
            }

            // check parent chain
            if(cls->GetParentName() == target_name) {
              if(std::find(results.begin(), results.end(), cls) == results.end()) {
                results.push_back(cls);
              }
            }
          }
        }
      }
      else if(target_is_method) {
        // find all methods that override this virtual method
        std::vector<ParsedBundle*> bundles = program->GetBundles();
        for(size_t i = 0; i < bundles.size(); ++i) {
          std::vector<Class*> classes = bundles[i]->GetClasses();
          for(size_t j = 0; j < classes.size(); ++j) {
            std::vector<Method*> methods = classes[j]->GetMethods();
            for(size_t k = 0; k < methods.size(); ++k) {
              Method* m = methods[k];
              if(m->GetName() == target_method_name && !m->IsVirtual()) {
                results.push_back(m);
              }
            }
          }
        }
      }

      // format results
      if(!results.empty()) {
        size_t* refs_array = APITools_MakeIntArray(context, (int)results.size());
        size_t* refs_array_ptr = refs_array + 3;

        for(size_t i = 0; i < results.size(); ++i) {
          ParseNode* node = results[i];
          size_t* ref_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
          ref_obj[ResultPosition::POS_DESC] = (size_t)APITools_CreateStringObject(context, node->GetFileName());
          ref_obj[ResultPosition::POS_START_LINE] = (size_t)node->GetLineNumber() - 1;
          ref_obj[ResultPosition::POS_END_LINE] = ref_obj[ResultPosition::POS_START_LINE];
          ref_obj[ResultPosition::POS_START_POS] = safe_pos(node->GetLinePosition());
          ref_obj[ResultPosition::POS_END_POS] = (size_t)node->GetLinePosition() + 80;
          refs_array_ptr[i] = (size_t)ref_obj;
        }

        // @impl_results (slot 9). Handing a Result[] back through the local
        // argument array fails its cast at runtime and kills the process, so
        // write into the Analysis instance -- same as @supertypes_results.
        prgm_obj[9] = (size_t)refs_array;
      }
    }
  }

  //
  // type hierarchy: supertypes - walk the parent chain from the class at cursor
  // outward to the root. Backs typeHierarchy/supertypes.
  //
  void diag_type_hierarchy_super_impl(VMContext& context)
  {
    // Argument layout follows the FindReferences / GetSymbols pattern:
    //   slot 0 = @self (the Analysis object), slots 1..4 = call args.
    // Output is written into the Analysis instance variable @supertypes_results
    // (slot 8 of the Analysis object), NOT back into the local arg array.
    // The local-array output pattern (used by InlayHints, OutgoingCalls, etc.)
    // appears unreliable for Result[] casts â€” those tests have never returned
    // non-Nil data so the cast was never exercised.
    APITOOLS_OBJECT(prgm_obj, 0, L"System.Diagnostics.Analysis");
    ParsedProgram* program = s_current_program;
    if(!program) {
      return;
    }

    const std::wstring uri = APITools_GetText(context, 1);
    const int line_num = (int)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;
    // line_pos (slot 3) and lib_path (slot 4) read but unused â€” chain walking
    // only needs the parsed AST, not the analyzer.

    Class* klass; Method* method; SymbolTable* table;
    if(program->FindMethodOrClass(uri, line_num, klass, method, table)) {
      // resolve the class at cursor
      Class* target = nullptr;
      if(klass && !method) {
        target = klass;
      }
      else if(method) {
        target = method->GetClass();
      }
      if(!target) return;

      // walk parent chain â€” match by exact name OR short-suffix, since ParsedBundle
      // stores classes under their fully-qualified names ("Default.Shape") while
      // GetParentName can return the short form ("Shape") as written in source.
      std::vector<ParsedBundle*> bundles = program->GetBundles();
      std::vector<Class*> chain;
      std::wstring parent_name = target->GetParentName();

      while(!parent_name.empty()) {
        Class* parent_cls = nullptr;
        const std::wstring dot_suffix = L"." + parent_name;
        for(size_t i = 0; !parent_cls && i < bundles.size(); ++i) {
          std::vector<Class*> classes = bundles[i]->GetClasses();
          for(size_t j = 0; !parent_cls && j < classes.size(); ++j) {
            const std::wstring cls_name = classes[j]->GetName();
            if(cls_name == parent_name ||
               (cls_name.size() >= dot_suffix.size() &&
                cls_name.compare(cls_name.size() - dot_suffix.size(), dot_suffix.size(), dot_suffix) == 0)) {
              parent_cls = classes[j];
            }
          }
        }
        if(!parent_cls) break;
        if(std::find(chain.begin(), chain.end(), parent_cls) != chain.end()) break;
        chain.push_back(parent_cls);
        parent_name = parent_cls->GetParentName();
      }

      if(!chain.empty()) {
        size_t* refs_array = APITools_MakeIntArray(context, (int)chain.size());
        size_t* refs_array_ptr = refs_array + 3;

        for(size_t i = 0; i < chain.size(); ++i) {
          Class* cls = chain[i];
          size_t* ref_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
          ref_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, cls->GetName());
          ref_obj[ResultPosition::POS_DESC] = (size_t)APITools_CreateStringObject(context, cls->GetFileName());
          ref_obj[ResultPosition::POS_TYPE] = ResultType::TYPE_CLASS;
          ref_obj[ResultPosition::POS_START_LINE] = (size_t)cls->GetLineNumber() - 1;
          ref_obj[ResultPosition::POS_END_LINE] = (size_t)cls->GetEndLineNumber() - 1;
          ref_obj[ResultPosition::POS_START_POS] = safe_pos(cls->GetLinePosition());
          ref_obj[ResultPosition::POS_END_POS] = (size_t)cls->GetLinePosition() + 80;
          refs_array_ptr[i] = (size_t)ref_obj;
        }

        // Write into the Analysis instance variable @supertypes_results (slot 8).
        // This is the proven pattern (mirrors FindReferences/CodeRename) and
        // produces a properly type-tagged Result[] the wrapper can cast.
        constexpr size_t ANALYSIS_SLOT_SUPERTYPES_RESULTS = 8; // Analysis::@supertypes_results
        prgm_obj[ANALYSIS_SLOT_SUPERTYPES_RESULTS] = (size_t)refs_array;
      }
    }
  }

  //
  // prepare call hierarchy - identify the method at cursor
  //
  void diag_prepare_call_hierarchy_impl(VMContext& context)
  {
    APITOOLS_OBJECT(prgm_obj, 1, L"System.Diagnostics.Analysis");
    ParsedProgram* program = s_current_program;
    if(!program) {
      return;
    }

    const std::wstring uri = APITools_GetText(context, 2);
    const int line_num = (int)APITools_GetIntValue(context, 3);
    const int line_pos = (int)APITools_GetIntValue(context, 4);
    const std::wstring lib_path = APITools_GetText(context, 5);
    APITOOLS_ARGS_OK;

    Class* klass; Method* method; SymbolTable* table;
    if(program->FindMethodOrClass(uri, line_num, klass, method, table)) {
      if(method) {
        // check if cursor is on a method call
        std::wstring full_lib_path = L"lang.obl";
        if(!lib_path.empty()) {
          full_lib_path += L',' + lib_path;
        }
        ContextAnalyzer* analyzer = EnsureAnalyzed(program, full_lib_path);
        if(analyzer) {
          Method* target_method = method;

          // check if cursor is on a specific method call within the method
          bool is_var;
          std::vector<Expression*> exprs = FetchRenamedExpressions(method, *analyzer, line_num, line_pos, is_var);
          if(!is_var && !exprs.empty() && exprs[0]->GetExpressionType() == METHOD_CALL_EXPR) {
            MethodCall* mc = static_cast<MethodCall*>(exprs[0]);
            if(mc->GetMethod()) {
              target_method = mc->GetMethod();
            }
          }

          // return method info
          size_t* result_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");

          const std::wstring method_name = target_method->GetName();
          const size_t colon_idx = method_name.find(L':');
          std::wstring short_name = colon_idx != std::wstring::npos ? method_name.substr(colon_idx + 1) : method_name;

          result_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, short_name);
          result_obj[ResultPosition::POS_DESC] = (size_t)APITools_CreateStringObject(context, target_method->GetFileName());
          result_obj[ResultPosition::POS_START_LINE] = (size_t)target_method->GetLineNumber() - 1;
          result_obj[ResultPosition::POS_END_LINE] = (size_t)target_method->GetEndLineNumber() - 1;
          result_obj[ResultPosition::POS_START_POS] = safe_pos(target_method->GetLinePosition());
          result_obj[ResultPosition::POS_END_POS] = (size_t)target_method->GetLinePosition() + 80;

          // store class name in POS_CODE as a secondary identifier
          if(target_method->GetClass()) {
            result_obj[ResultPosition::POS_TYPE] = (size_t)APITools_CreateStringObject(context, target_method->GetClass()->GetName());
          }

          APITools_SetObjectValue(context, 0, result_obj);
        }
      }
    }
  }

  //
  // incoming calls - find all methods that call the target method
  //
  void diag_incoming_calls_impl(VMContext& context)
  {
    APITOOLS_OBJECT(prgm_obj, 1, L"System.Diagnostics.Analysis");
    ParsedProgram* program = s_current_program;
    if(!program) {
      return;
    }

    const std::wstring uri = APITools_GetText(context, 2);
    const int line_num = (int)APITools_GetIntValue(context, 3);
    const int line_pos = (int)APITools_GetIntValue(context, 4);
    const std::wstring lib_path = APITools_GetText(context, 5);
    APITOOLS_ARGS_OK;

    Class* klass; Method* method; SymbolTable* table;
    if(program->FindMethodOrClass(uri, line_num, klass, method, table)) {
      if(method) {
        std::wstring full_lib_path = L"lang.obl";
        if(!lib_path.empty()) {
          full_lib_path += L',' + lib_path;
        }
        ContextAnalyzer* analyzer = EnsureAnalyzed(program, full_lib_path);
        if(!analyzer) return;

        // resolve target method (may be a call under cursor)
        Method* target_method = method;
        bool is_var;
        std::vector<Expression*> exprs = FetchRenamedExpressions(method, *analyzer, line_num, line_pos, is_var);
        if(!is_var && !exprs.empty() && exprs[0]->GetExpressionType() == METHOD_CALL_EXPR) {
          MethodCall* mc = static_cast<MethodCall*>(exprs[0]);
          if(mc->GetMethod()) {
            target_method = mc->GetMethod();
          }
        }

        // find all callers
        std::vector<Method*> callers;
        std::vector<int> caller_lines;
        std::vector<int> caller_positions;

        std::vector<ParsedBundle*> bundles = program->GetBundles();
        for(size_t i = 0; i < bundles.size(); ++i) {
          std::vector<Class*> classes = bundles[i]->GetClasses();
          for(size_t j = 0; j < classes.size(); ++j) {
            std::vector<Method*> methods = classes[j]->GetMethods();
            for(size_t k = 0; k < methods.size(); ++k) {
              Method* m = methods[k];
              std::vector<Expression*> method_expressions = m->GetExpressions();
              for(size_t l = 0; l < method_expressions.size(); ++l) {
                if(method_expressions[l]->GetExpressionType() == METHOD_CALL_EXPR) {
                  MethodCall* mc = static_cast<MethodCall*>(method_expressions[l]);
                  if(mc->GetMethod() == target_method) {
                    callers.push_back(m);
                    int call_line = static_cast<Expression*>(mc)->GetLineNumber();
                    int call_pos = mc->GetMidLinePosition() > 0 ? mc->GetMidLinePosition() : static_cast<Expression*>(mc)->GetLinePosition();
                    caller_lines.push_back(call_line);
                    caller_positions.push_back(call_pos);
                    break;
                  }
                }
              }
            }
          }
        }

        if(!callers.empty()) {
          size_t* refs_array = APITools_MakeIntArray(context, (int)callers.size());
          size_t* refs_array_ptr = refs_array + 3;

          for(size_t i = 0; i < callers.size(); ++i) {
            Method* caller = callers[i];
            size_t* ref_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");

            const std::wstring caller_name = caller->GetName();
            const size_t colon_idx = caller_name.find(L':');
            std::wstring short_name = colon_idx != std::wstring::npos ? caller_name.substr(colon_idx + 1) : caller_name;

            ref_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, short_name);
            ref_obj[ResultPosition::POS_DESC] = (size_t)APITools_CreateStringObject(context, caller->GetFileName());
            ref_obj[ResultPosition::POS_START_LINE] = (size_t)caller->GetLineNumber() - 1;
            ref_obj[ResultPosition::POS_END_LINE] = (size_t)caller->GetEndLineNumber() - 1;
            ref_obj[ResultPosition::POS_START_POS] = safe_pos(caller->GetLinePosition());
            ref_obj[ResultPosition::POS_END_POS] = (size_t)caller->GetLinePosition() + 80;
            refs_array_ptr[i] = (size_t)ref_obj;
          }

          // @incoming_results (slot 10) -- see the note on slot 9 above.
          prgm_obj[10] = (size_t)refs_array;
        }
      }
    }
  }

  //
  // outgoing calls - find all methods called by the target method
  //
  void diag_outgoing_calls_impl(VMContext& context)
  {
    APITOOLS_OBJECT(prgm_obj, 1, L"System.Diagnostics.Analysis");
    ParsedProgram* program = s_current_program;
    if(!program) {
      return;
    }

    const std::wstring uri = APITools_GetText(context, 2);
    const int line_num = (int)APITools_GetIntValue(context, 3);
    const int line_pos = (int)APITools_GetIntValue(context, 4);
    const std::wstring lib_path = APITools_GetText(context, 5);
    APITOOLS_ARGS_OK;

    Class* klass; Method* method; SymbolTable* table;
    if(program->FindMethodOrClass(uri, line_num, klass, method, table)) {
      if(method) {
        std::wstring full_lib_path = L"lang.obl";
        if(!lib_path.empty()) {
          full_lib_path += L',' + lib_path;
        }
        ContextAnalyzer* analyzer = EnsureAnalyzed(program, full_lib_path);
        if(!analyzer) return;

        // resolve target method
        Method* target_method = method;
        bool is_var;
        std::vector<Expression*> exprs = FetchRenamedExpressions(method, *analyzer, line_num, line_pos, is_var);
        if(!is_var && !exprs.empty() && exprs[0]->GetExpressionType() == METHOD_CALL_EXPR) {
          MethodCall* mc = static_cast<MethodCall*>(exprs[0]);
          if(mc->GetMethod()) {
            target_method = mc->GetMethod();
          }
        }

        // collect outgoing calls (unique methods only)
        std::vector<Method*> called_methods;
        std::vector<int> call_lines;
        std::vector<int> call_positions;

        std::vector<Expression*> method_expressions = target_method->GetExpressions();
        for(size_t i = 0; i < method_expressions.size(); ++i) {
          if(method_expressions[i]->GetExpressionType() == METHOD_CALL_EXPR) {
            MethodCall* mc = static_cast<MethodCall*>(method_expressions[i]);
            Method* called = mc->GetMethod();
            if(called && called->GetLineNumber() > 0) {
              if(std::find(called_methods.begin(), called_methods.end(), called) == called_methods.end()) {
                called_methods.push_back(called);
                int cl = static_cast<Expression*>(mc)->GetLineNumber();
                int cp = mc->GetMidLinePosition() > 0 ? mc->GetMidLinePosition() : static_cast<Expression*>(mc)->GetLinePosition();
                call_lines.push_back(cl);
                call_positions.push_back(cp);
              }
            }
          }
        }

        if(!called_methods.empty()) {
          size_t* refs_array = APITools_MakeIntArray(context, (int)called_methods.size());
          size_t* refs_array_ptr = refs_array + 3;

          for(size_t i = 0; i < called_methods.size(); ++i) {
            Method* called = called_methods[i];
            size_t* ref_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");

            const std::wstring called_name = called->GetName();
            const size_t colon_idx = called_name.find(L':');
            std::wstring short_name = colon_idx != std::wstring::npos ? called_name.substr(colon_idx + 1) : called_name;

            ref_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, short_name);
            ref_obj[ResultPosition::POS_DESC] = (size_t)APITools_CreateStringObject(context, called->GetFileName());
            ref_obj[ResultPosition::POS_START_LINE] = (size_t)called->GetLineNumber() - 1;
            ref_obj[ResultPosition::POS_END_LINE] = (size_t)called->GetEndLineNumber() - 1;
            ref_obj[ResultPosition::POS_START_POS] = safe_pos(called->GetLinePosition());
            ref_obj[ResultPosition::POS_END_POS] = (size_t)called->GetLinePosition() + 80;
            refs_array_ptr[i] = (size_t)ref_obj;
          }

          // @outgoing_results (slot 11) -- see the note on slot 9 above.
          prgm_obj[11] = (size_t)refs_array;
        }
      }
    }
  }

  //
  // inlay hints - parameter names at call sites + type hints for inferred locals
  //
  void diag_inlay_hints_impl(VMContext& context)
  {
    APITOOLS_OBJECT(prgm_obj, 1, L"System.Diagnostics.Analysis");
    ParsedProgram* program = s_current_program;
    if(!program) {
      return;
    }

    const std::wstring uri = APITools_GetText(context, 2);
    const int start_line = (int)APITools_GetIntValue(context, 3);
    const int end_line = (int)APITools_GetIntValue(context, 4);
    const std::wstring lib_path = APITools_GetText(context, 5);
    APITOOLS_ARGS_OK;

    std::wstring full_lib_path = L"lang.obl";
    if(!lib_path.empty()) {
      full_lib_path += L',' + lib_path;
    }
    ContextAnalyzer* analyzer = EnsureAnalyzed(program, full_lib_path);
    if(!analyzer) return;

    struct HintInfo {
      std::wstring text;
      int line;
      size_t pos;
      int kind; // 1=type, 2=parameter
    };
    std::vector<HintInfo> hints;

    // iterate all methods in all classes looking for those in the visible range
    std::vector<ParsedBundle*> bundles = program->GetBundles();
    for(size_t i = 0; i < bundles.size(); ++i) {
      std::vector<Class*> classes = bundles[i]->GetClasses();
      for(size_t j = 0; j < classes.size(); ++j) {
        Class* cls = classes[j];
        if(cls->GetFileName() != uri) continue;

        std::vector<Method*> methods = cls->GetMethods();
        for(size_t k = 0; k < methods.size(); ++k) {
          Method* m = methods[k];
          int mthd_start = m->GetLineNumber() - 1;
          int mthd_end = m->GetEndLineNumber() - 1;

          // skip methods outside the visible range
          if(mthd_end < start_line || mthd_start > end_line) continue;

          std::vector<Expression*> expressions = m->GetExpressions();
          for(size_t l = 0; l < expressions.size(); ++l) {
            Expression* expr = expressions[l];
            int expr_line = expr->GetLineNumber() - 1;
            if(expr_line < start_line || expr_line > end_line) continue;

            // parameter name hints at method call sites
            if(expr->GetExpressionType() == METHOD_CALL_EXPR) {
              MethodCall* mc = static_cast<MethodCall*>(expr);
              Method* called = mc->GetMethod();
              ExpressionList* call_params = mc->GetCallingParameters();

              if(called && call_params) {
                DeclarationList* decls = called->GetDeclarations();
                if(decls) {
                  std::vector<Declaration*> decl_list = decls->GetDeclarations();
                  std::vector<Expression*> param_exprs = call_params->GetExpressions();

                  for(size_t p = 0; p < param_exprs.size() && p < decl_list.size(); ++p) {
                    if(param_exprs[p] && decl_list[p] && decl_list[p]->GetEntry()) {
                      std::wstring param_name = decl_list[p]->GetEntry()->GetName();
                      // extract short name (after method qualifier)
                      size_t last_colon = param_name.rfind(L':');
                      if(last_colon != std::wstring::npos) {
                        param_name = param_name.substr(last_colon + 1);
                      }

                      if(!param_name.empty() && param_exprs[p]->GetLineNumber() > 0) {
                        HintInfo hint;
                        hint.text = param_name + L":";
                        hint.line = param_exprs[p]->GetLineNumber() - 1;
                        hint.pos = safe_pos(param_exprs[p]->GetLinePosition());
                        hint.kind = 2; // parameter
                        hints.push_back(hint);
                      }
                    }
                  }
                }
              }
            }
          }
        }
      }
    }

    if(!hints.empty()) {
      size_t* refs_array = APITools_MakeIntArray(context, (int)hints.size());
      size_t* refs_array_ptr = refs_array + 3;

      for(size_t i = 0; i < hints.size(); ++i) {
        size_t* hint_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
        hint_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, hints[i].text);
        hint_obj[ResultPosition::POS_TYPE] = (size_t)hints[i].kind;
        hint_obj[ResultPosition::POS_START_LINE] = (size_t)hints[i].line;
        hint_obj[ResultPosition::POS_START_POS] = (size_t)hints[i].pos;
        hint_obj[ResultPosition::POS_END_LINE] = (size_t)hints[i].line;
        hint_obj[ResultPosition::POS_END_POS] = (size_t)hints[i].pos;
        refs_array_ptr[i] = (size_t)hint_obj;
      }

      // @inlay_results (slot 12) -- see the note on slot 9 above.
      prgm_obj[12] = (size_t)refs_array;
    }
  }

  //
  // semantic tokens - classify all expressions by type
  //
  void diag_semantic_tokens_impl(VMContext& context)
  {
    APITOOLS_OBJECT(prgm_obj, 1, L"System.Diagnostics.Analysis");
    ParsedProgram* program = s_current_program;
    if(!program) {
      return;
    }

    const std::wstring uri = APITools_GetText(context, 2);
    const std::wstring lib_path = APITools_GetText(context, 3);
    APITOOLS_ARGS_OK;

    std::wstring full_lib_path = L"lang.obl";
    if(!lib_path.empty()) {
      full_lib_path += L',' + lib_path;
    }
    ContextAnalyzer* analyzer = EnsureAnalyzed(program, full_lib_path);
    if(!analyzer) return;

    // LSP semantic token types:
    // 0=namespace, 1=type, 2=class, 3=enum, 4=interface,
    // 5=function, 6=method, 7=property, 8=variable, 9=parameter, 10=enumMember
    // Modifiers: 1=declaration, 2=static, 4=readonly

    struct TokenInfo {
      int line;
      size_t start_char;
      int length;
      int token_type;
      int token_modifiers;
    };
    std::vector<TokenInfo> tokens;

    // Variables, parameters and instance variables, resolved through the symbol
    // table's entries: the same ones rename, references and highlight walk. The
    // VAR_EXPR case below never matched -- a method's expression list holds its
    // calls, not the variables they name -- so no variable had a token at all.
    SymbolTableManager* symbol_tables = nullptr; // the bundle being walked's
    std::set<std::pair<int, size_t> > variable_tokens;
    auto is_variable_name = [](const std::wstring& name) {
      size_t index = (!name.empty() && name[0] == L'@') ? 1 : 0;
      if(index >= name.size()) {
        return false;
      }
      for(; index < name.size(); ++index) {
        const wchar_t c = name[index];
        if(!((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') || c == L'_')) {
          return false;
        }
      }
      return true;
    };
    auto add_variable = [&](SymbolEntry* entry, const std::wstring& name, const int line_num, const int line_pos, const int modifiers) {
      if(!entry || line_num <= 0 || line_pos <= 0 || !is_variable_name(name)) {
        return;
      }
      if(!variable_tokens.insert(std::make_pair(line_num, safe_pos(line_pos))).second) {
        return;
      }

      TokenInfo t;
      t.line = line_num - 1;
      t.start_char = safe_pos(line_pos);
      t.length = (int)name.size();
      t.token_modifiers = modifiers;
      if(name[0] == L'@') {
        t.token_type = 7; // property
        if(entry->IsStatic()) {
          t.token_modifiers |= 2; // static
        }
      }
      else {
        t.token_type = entry->IsParameter() ? 9 : 8; // parameter or variable
      }
      tokens.push_back(t);
    };
    // an entry's declaration, then each reference to it
    auto add_entries = [&](const std::wstring& scope) {
      if(!symbol_tables) {
        return;
      }

      std::vector<SymbolEntry*> entries = symbol_tables->GetEntries(scope);
      for(size_t e = 0; e < entries.size(); ++e) {
        SymbolEntry* entry = entries[e];
        if(!entry || entry->IsSelf()) continue;

        // an inferred local's entry is made during analysis and has no file
        const std::wstring full_name = entry->GetName();
        const size_t separator = full_name.find_last_of(L':');
        const std::wstring bare_name = separator != std::wstring::npos ? full_name.substr(separator + 1) : full_name;
        if(entry->GetFileName() == uri) {
          add_variable(entry, bare_name, entry->GetLineNumber(), entry->GetLinePosition(), 1);
        }

        std::vector<Variable*> variables = entry->GetVariables();
        for(size_t v = 0; v < variables.size(); ++v) {
          Variable* variable = variables[v];
          if(variable && variable->GetFileName() == uri) {
            add_variable(entry, variable->GetName(), variable->GetLineNumber(), variable->GetLinePosition(), 0);
          }
        }
      }
    };

    std::vector<ParsedBundle*> bundles = program->GetBundles();
    for(size_t i = 0; i < bundles.size(); ++i) {
      symbol_tables = bundles[i]->GetSymbolTableManager();
      std::vector<Class*> classes = bundles[i]->GetClasses();
      for(size_t j = 0; j < classes.size(); ++j) {
        Class* cls = classes[j];
        if(cls->GetFileName() != uri) continue;

        // instance and class variables
        add_entries(cls->GetName());

        // class/interface declaration token
        if(cls->GetLineNumber() > 0) {
          TokenInfo t;
          t.line = cls->GetLineNumber() - 1;
          t.start_char = safe_pos(cls->GetLinePosition());

          // extract short class name (after last '.')
          std::wstring cls_name = cls->GetName();
          size_t dot_pos = cls_name.rfind(L'.');
          std::wstring short_name = dot_pos != std::wstring::npos ? cls_name.substr(dot_pos + 1) : cls_name;
          t.length = (int)short_name.size();
          t.token_type = cls->IsInterface() ? 4 : 2; // interface or class
          t.token_modifiers = 1; // declaration
          tokens.push_back(t);
        }

        // method expressions
        std::vector<Method*> methods = cls->GetMethods();
        for(size_t k = 0; k < methods.size(); ++k) {
          Method* m = methods[k];

          // method declaration itself
          if(m->GetMidLineNumber() > 0) {
            TokenInfo t;
            t.line = m->GetMidLineNumber() - 1;
            t.start_char = m->GetMidLinePosition() - 1;

            const std::wstring mname = m->GetName();
            const size_t colon_idx = mname.find(L':');
            std::wstring short_name = colon_idx != std::wstring::npos ? mname.substr(colon_idx + 1) : mname;
            t.length = (int)short_name.size();

            t.token_type = m->IsStatic() ? 5 : 6; // function or method
            t.token_modifiers = 1; // declaration
            if(m->IsStatic()) t.token_modifiers |= 2; // static
            tokens.push_back(t);
          }

          // parameters and locals
          add_entries(m->GetParsedName());

          // expressions within method
          std::vector<Expression*> expressions = m->GetExpressions();
          for(size_t l = 0; l < expressions.size(); ++l) {
            Expression* expr = expressions[l];
            if(expr->GetLineNumber() <= 0 || expr->GetLinePosition() <= 0) continue;

            // the variable a call is made on ('editor' in editor->Sum()); a
            // synthesized call ('?->', '??') has no token of its own
            if(expr->GetExpressionType() == METHOD_CALL_EXPR) {
              MethodCall* head = static_cast<MethodCall*>(expr);
              if(head->GetCallType() != ENUM_CALL && head->GetEntry() && head->GetMidLinePosition() > 0 &&
                 head->GetMidLinePosition() != expr->GetLinePosition()) {
                add_variable(head->GetEntry(), head->GetVariableName(), expr->GetLineNumber(), expr->GetLinePosition(), 0);
              }
            }

            if(expr->GetExpressionType() == VAR_EXPR) {
              Variable* var = static_cast<Variable*>(expr);
              TokenInfo t;
              t.line = expr->GetLineNumber() - 1;
              t.start_char = safe_pos(expr->GetLinePosition());
              t.length = (int)var->GetName().size();
              t.token_modifiers = 0;

              const std::wstring& vname = var->GetName();
              if(!vname.empty() && vname[0] == L'@') {
                t.token_type = 7; // property (instance/class var)
                SymbolEntry* entry = var->GetEntry();
                if(entry && entry->IsStatic()) {
                  t.token_modifiers |= 2; // static
                }
              }
              else {
                SymbolEntry* entry = var->GetEntry();
                if(entry && entry->IsParameter()) {
                  t.token_type = 9; // parameter
                }
                else {
                  t.token_type = 8; // variable
                }
              }

              tokens.push_back(t);
            }
            else if(expr->GetExpressionType() == METHOD_CALL_EXPR) {
              MethodCall* mc = static_cast<MethodCall*>(expr);
              if(mc->GetCallType() == ENUM_CALL) continue;

              int mid_pos = mc->GetMidLinePosition();
              if(mid_pos <= 0) mid_pos = expr->GetLinePosition();

              TokenInfo t;
              t.line = expr->GetLineNumber() - 1;
              t.start_char = mid_pos - 1;
              t.length = (int)mc->GetMethodName().size();
              t.token_modifiers = 0;

              Method* called = mc->GetMethod();
              if(called && called->IsStatic()) {
                t.token_type = 5; // function (static)
                t.token_modifiers |= 2;
              }
              else {
                t.token_type = 6; // method
              }

              tokens.push_back(t);
            }
          }
        }
      }

      // enums
      std::vector<Enum*> enums = bundles[i]->GetEnums();
      for(size_t j = 0; j < enums.size(); ++j) {
        Enum* en = enums[j];
        if(en->GetFileName() != uri || en->GetLineNumber() <= 0) continue;

        TokenInfo t;
        t.line = en->GetLineNumber() - 1;
        t.start_char = safe_pos(en->GetLinePosition());

        std::wstring ename = en->GetName();
        // 'Bundle.Name' or 'Bundle.Klass#Name'
        size_t dot_pos = ename.find_last_of(L".#");
        std::wstring short_name = dot_pos != std::wstring::npos ? ename.substr(dot_pos + 1) : ename;
        t.length = (int)short_name.size();
        t.token_type = 3; // enum
        t.token_modifiers = 1; // declaration
        tokens.push_back(t);
      }
    }

    // sort tokens by line then position
    std::sort(tokens.begin(), tokens.end(), [](const TokenInfo& a, const TokenInfo& b) {
      return a.line < b.line || (a.line == b.line && a.start_char < b.start_char);
    });

    // encode as LSP delta format
    if(!tokens.empty()) {
      size_t* refs_array = APITools_MakeIntArray(context, (int)tokens.size());
      size_t* refs_array_ptr = refs_array + 3;

      for(size_t i = 0; i < tokens.size(); ++i) {
        size_t* tok_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
        tok_obj[ResultPosition::POS_START_LINE] = (size_t)tokens[i].line;
        tok_obj[ResultPosition::POS_START_POS] = (size_t)tokens[i].start_char;
        tok_obj[ResultPosition::POS_END_LINE] = (size_t)tokens[i].length;
        tok_obj[ResultPosition::POS_END_POS] = (size_t)tokens[i].token_type;
        tok_obj[ResultPosition::POS_TYPE] = (size_t)tokens[i].token_modifiers;
        refs_array_ptr[i] = (size_t)tok_obj;
      }

      // @semantic_results (slot 13) -- see the note on slot 9 above.
      prgm_obj[13] = (size_t)refs_array;
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_hover(VMContext& context) { SafeCallDiag(diag_hover_impl, context, 1); }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_code_action(VMContext& context) { SafeCallDiag(diag_code_action_impl, context, 1); }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_find_definition(VMContext& context) { SafeCallDiag(diag_find_definition_impl, context, 1); }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_find_declaration(VMContext& context) { SafeCallDiag(diag_find_declaration_impl, context, 1); }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_find_references(VMContext& context) { SafeCallDiag(diag_find_references_impl, context, 0); }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_completion_help(VMContext& context) { SafeCallDiag(diag_completion_help_impl, context, 1); }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_get_symbols(VMContext& context) { SafeCallDiag(diag_get_symbols_impl, context, 0); }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_get_diagnosis(VMContext& context) { SafeCallDiag(diag_get_diagnosis_impl, context, 0); }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_find_type_definition(VMContext& context) { SafeCallDiag(diag_find_type_definition_impl, context, 1); }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_find_implementation(VMContext& context) { SafeCallDiag(diag_find_implementation_impl, context, 1); }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_type_hierarchy_super(VMContext& context) { SafeCallDiag(diag_type_hierarchy_super_impl, context, 0); }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_prepare_call_hierarchy(VMContext& context) { SafeCallDiag(diag_prepare_call_hierarchy_impl, context, 1); }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_incoming_calls(VMContext& context) { SafeCallDiag(diag_incoming_calls_impl, context, 1); }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_outgoing_calls(VMContext& context) { SafeCallDiag(diag_outgoing_calls_impl, context, 1); }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_inlay_hints(VMContext& context) { SafeCallDiag(diag_inlay_hints_impl, context, 1); }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void diag_semantic_tokens(VMContext& context) { SafeCallDiag(diag_semantic_tokens_impl, context, 1); }

}

//
// Supporting functions
//

size_t* FormatErrors(VMContext& context, const std::vector<Diagnostic>& errors, const std::vector<Diagnostic>& warnings)
{
  // A bound against pathological output, not a display limit. At 10 a file with
  // fifty errors reported ten of them with nothing saying so, so the author
  // fixed those, saved, and got ten more -- an endless drip with no indication
  // of how deep it went. Editors already cap what they render; the server has no
  // reason to decide for them at a number this low.
  const size_t throttle = 100;
  size_t max_results = errors.size() + warnings.size();
  if(max_results > throttle) {
    max_results = throttle;
  }

  // TODO: report warnings

  size_t* diagnostics_array = APITools_MakeIntArray(context, (int)max_results);
  size_t* diagnostics_array_ptr = diagnostics_array + 3;

  // The diagnostics arrive as records (frontend::Diagnostic); this used to take
  // the "file:(line,pos): message" text apart again.
  size_t count = 0;
  for(size_t i = 0; i < errors.size() && count < max_results; ++i, ++count) {
    const Diagnostic& error = errors[i];

    size_t* diag_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
    diag_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, error.message);
    diag_obj[ResultPosition::POS_TYPE] = ResultType::TYPE_ERROR; // error type
    diag_obj[ResultPosition::POS_DESC] = (size_t)APITools_CreateStringObject(context, error.file);
    diag_obj[ResultPosition::POS_START_LINE] = (size_t)error.line;
    diag_obj[ResultPosition::POS_START_POS] = (size_t)error.pos;
    diag_obj[ResultPosition::POS_END_LINE] = diag_obj[ResultPosition::POS_END_POS] = -1;
    diagnostics_array_ptr[count] = (size_t)diag_obj;
  }

  // process warnings: the message keeps the "Warning: " it was always sent with
  for(size_t i = 0; i < warnings.size() && count < max_results; ++i, ++count) {
    const Diagnostic& warning = warnings[i];

    size_t* diag_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
    diag_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, L"Warning: " + warning.message);
    diag_obj[ResultPosition::POS_TYPE] = ResultType::TYPE_WARN; // warning type
    diag_obj[ResultPosition::POS_DESC] = (size_t)APITools_CreateStringObject(context, warning.file);
    diag_obj[ResultPosition::POS_START_LINE] = (size_t)warning.line;
    diag_obj[ResultPosition::POS_START_POS] = (size_t)warning.pos;
    diag_obj[ResultPosition::POS_END_LINE] = diag_obj[ResultPosition::POS_END_POS] = -1;
    diagnostics_array_ptr[count] = (size_t)diag_obj;
  }

  return diagnostics_array;
}

size_t* GetExpressionsCalls(VMContext& context, frontend::ParsedProgram* program, const std::wstring uri, const int line_num, const int line_pos, const std::wstring lib_path)
{
  Class* klass = nullptr;
  Method* method = nullptr;
  SymbolTable* table = nullptr;

  if(program->FindMethodOrClass(uri, line_num, klass, method, table)) {
    // within a method
    if(method) {
      std::wstring full_lib_path = L"lang.obl";
        if(!lib_path.empty()) {
          full_lib_path += L',' + lib_path;
        }
        ContextAnalyzer* analyzer = EnsureAnalyzed(program, full_lib_path);
        if(analyzer) {
        // fetch renamed expressions
        bool is_var;
        std::vector<Expression*> expressions = FetchRenamedExpressions(method, *analyzer, line_num, line_pos, is_var);

        // method/function
        if(!is_var && !expressions.empty() && expressions[0]->GetExpressionType() == METHOD_CALL_EXPR) {
          MethodCall* method_call = static_cast<MethodCall*>(expressions[0]);
          Method* local_method = method_call->GetMethod();
          expressions.clear();

          if(local_method) {
            std::vector<ParsedBundle*> bundles = program->GetBundles();
            for(size_t i = 0; i < bundles.size(); ++i) {
              std::vector<Class*> classes = bundles[i]->GetClasses();
              for(size_t j = 0; j < classes.size(); ++j) {
                std::vector<Method*> methods = classes[j]->GetMethods();
                for(size_t k = 0; k < methods.size(); ++k) {
                  // TODO: all method calls (statements and expressions)
                  std::vector<Expression*> method_expressions = methods[k]->GetExpressions();
                  for(size_t l = 0; l < method_expressions.size(); ++l) {
                    if(method_expressions[l]->GetExpressionType() == METHOD_CALL_EXPR) {
                      MethodCall* local_method_call = static_cast<MethodCall*>(method_expressions[l]);
                      if(local_method_call->GetMethod() == local_method) {
                        expressions.push_back(local_method_call);
                      }
                    }
                  }
                }
              }
            }

            if(expressions.empty()) {
              expressions.push_back(method_call);
            }
          }
        }

        // Drop any expressions that don't have a valid source position;
        // these come from synthetic symbol-table entries (e.g. inferred-
        // type locals) and would otherwise produce -1/-2 line numbers in
        // the result, which the editor renders as a bogus jump target.
        {
          std::vector<Expression*> filtered;
          filtered.reserve(expressions.size());
          for(Expression* e : expressions) {
            if(e != nullptr && e->GetLineNumber() > 0 && e->GetLinePosition() > 0) {
              filtered.push_back(e);
            }
          }
          expressions.swap(filtered);
        }

        // An instance variable is declared in its class, not in any method, so
        // no expression holds its declaration: references and rename covered
        // every use and left '@radius : Float;' behind, and renaming produced a
        // program with an undefined variable and an unused one.
        Declaration* inst_dclr = is_var ? FindInstanceDeclaration(method->GetClass(), expressions) : nullptr;

        // format
        if(!expressions.empty()) {
          Method* mthd_dclr = nullptr;
          size_t* refs_array = nullptr;

          const bool skip_expr = expressions.size() == 1 &&
            expressions[0]->GetExpressionType() == METHOD_CALL_EXPR &&
            static_cast<MethodCall*>(expressions[0])->GetVariableName() == L"#";
          if(skip_expr) {
            mthd_dclr = static_cast<MethodCall*>(expressions[0])->GetMethod();
            refs_array = APITools_MakeIntArray(context, (int)expressions.size());
          }
          else if(is_var) {
              refs_array = APITools_MakeIntArray(context, (int)expressions.size() + (inst_dclr ? 1 : 0));
          }
          else {
            refs_array = APITools_MakeIntArray(context, (int)expressions.size() + 1);
          }
          size_t* refs_array_ptr = refs_array + 3;

          for(size_t i = 0; !skip_expr && i < expressions.size(); ++i) {
            Expression* expression = expressions[i];

            size_t* reference_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
            int start_pos = expression->GetLinePosition();
            int end_pos = start_pos;

            switch(expression->GetExpressionType()) {
            case VAR_EXPR: {
              Variable* variable = static_cast<Variable*>(expression);
              const std::wstring variable_name = variable->GetName();
              end_pos += (int)variable_name.size();

              reference_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, variable->GetName());
              reference_obj[ResultPosition::POS_TYPE] = 100;
            }
              break;

            case METHOD_CALL_EXPR: {
              MethodCall* method_call = static_cast<MethodCall*>(expression);
              if(is_var) {
                end_pos += (int)method_call->GetVariableName().size();
              }
              else {
                mthd_dclr = method_call->GetMethod();
                if(method_call->GetMidLinePosition() < 0) {
                  start_pos = end_pos = expression->GetLinePosition();
                  end_pos += (int)method_call->GetMethodName().size();
                }
                else {
                  start_pos = end_pos = method_call->GetMidLinePosition();
                  end_pos += (int)method_call->GetMethodName().size();
                }
              }

              reference_obj[ResultPosition::POS_TYPE] = 200;
              reference_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, method_call->GetMethodName());
            }
              break;

            default:
              break;
            }

            reference_obj[ResultPosition::POS_DESC] = (size_t)APITools_CreateStringObject(context, expression->GetFileName());
            reference_obj[ResultPosition::POS_START_LINE] = reference_obj[ResultPosition::POS_END_LINE] = (size_t)expression->GetLineNumber() - 1;
            reference_obj[ResultPosition::POS_START_POS] = (size_t)start_pos - 1;
            reference_obj[ResultPosition::POS_END_POS] = (size_t)end_pos - 1;
            refs_array_ptr[i] = (size_t)reference_obj;
          }

          if(inst_dclr) {
            const std::wstring& full_name = inst_dclr->GetEntry()->GetName();
            const std::wstring var_name = full_name.substr(full_name.find_last_of(L':') + 1);

            size_t* reference_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
            reference_obj[ResultPosition::POS_TYPE] = 100;
            reference_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, var_name);
            reference_obj[ResultPosition::POS_DESC] = (size_t)APITools_CreateStringObject(context, inst_dclr->GetFileName());
            reference_obj[ResultPosition::POS_START_LINE] = reference_obj[ResultPosition::POS_END_LINE] = (size_t)inst_dclr->GetLineNumber() - 1;
            reference_obj[ResultPosition::POS_START_POS] = (size_t)inst_dclr->GetLinePosition() - 1;
            reference_obj[ResultPosition::POS_END_POS] = (size_t)(inst_dclr->GetLinePosition() + (int)var_name.size()) - 1;
            refs_array_ptr[expressions.size()] = (size_t)reference_obj;
          }

          // update declaration name (guard: mthd_dclr can be null when
          // skip_expr came from a synthetic call whose GetMethod() == nullptr)
          if(mthd_dclr && (skip_expr || !is_var)) {
            size_t* reference_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");

            int start_pos = mthd_dclr->GetMidLinePosition();

            const std::wstring mthd_dclr_long_name = mthd_dclr->GetName();
            const size_t mthd_dclr_index = mthd_dclr_long_name.find(L':');
            if(mthd_dclr_index != std::wstring::npos) {
              const std::wstring mthd_dclr_name = mthd_dclr_long_name.substr(mthd_dclr_index + 1);
              int end_pos = start_pos + (int)mthd_dclr_name.size();

              reference_obj[ResultPosition::POS_TYPE] = 200;
              reference_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, mthd_dclr->GetName());
              reference_obj[ResultPosition::POS_DESC] = (size_t)APITools_CreateStringObject(context, mthd_dclr->GetFileName());
              reference_obj[ResultPosition::POS_START_LINE] = reference_obj[ResultPosition::POS_END_LINE] = (size_t)mthd_dclr->GetLineNumber() - 1;
              reference_obj[ResultPosition::POS_START_POS] = (size_t)start_pos - 1;
              reference_obj[ResultPosition::POS_END_POS] = (size_t)end_pos - 1;

              if(skip_expr) {
                refs_array_ptr[0] = (size_t)reference_obj;
              }
              else {
                refs_array_ptr[(int)expressions.size()] = (size_t)reference_obj;
              }
            }
          }

          return refs_array;
        }
      }
    }
    // within a class
    else {
      std::wstring full_lib_path = L"lang.obl";
        if(!lib_path.empty()) {
          full_lib_path += L',' + lib_path;
        }
        ContextAnalyzer* analyzer = EnsureAnalyzed(program, full_lib_path);
        if(analyzer) {
        // fetch renamed expressions
        std::vector<Expression*> expressions = FetchRenamedExpressions(klass, *analyzer, line_num, line_pos);
        if(!expressions.empty()) {
          // build results array
          size_t* refs_array = APITools_MakeIntArray(context, (int)expressions.size());
          size_t* refs_array_ptr = refs_array + 3;

          for(size_t i = 0; i < expressions.size(); ++i) {
            Expression* expression = expressions[i];

            size_t* reference_obj = APITools_CreateObject(context, L"System.Diagnostics.Result");
            int start_pos = expression->GetLinePosition();
            int end_pos = start_pos;

            switch(expression->GetExpressionType()) {
            case VAR_EXPR: {
              Variable* variable = static_cast<Variable*>(expression);
              const std::wstring variable_name = variable->GetName();
              end_pos += (int)variable_name.size();

              reference_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, variable->GetName());
              reference_obj[ResultPosition::POS_TYPE] = 100;
            }
              break;

            case METHOD_CALL_EXPR: {
              MethodCall* method_call = static_cast<MethodCall*>(expression);
              end_pos += (int)method_call->GetVariableName().size();
              reference_obj[ResultPosition::POS_TYPE] = 200;
              reference_obj[ResultPosition::POS_NAME] = (size_t)APITools_CreateStringObject(context, method_call->GetMethodName());
            }
              break;

            default:
              break;
            }

            reference_obj[ResultPosition::POS_DESC] = (size_t)APITools_CreateStringObject(context, expression->GetFileName());
            reference_obj[ResultPosition::POS_START_LINE] = reference_obj[ResultPosition::POS_END_LINE] = (size_t)expression->GetLineNumber() - 1;
            reference_obj[ResultPosition::POS_START_POS] = (size_t)start_pos - 1;
            reference_obj[ResultPosition::POS_END_POS] = (size_t)end_pos - 1;
            refs_array_ptr[i] = (size_t)reference_obj;
          }

          return refs_array;
        }
      }
    }
  }

  return nullptr;
}

void GetTypeName(frontend::Type* type, std::wstring& output)
{
  switch(type->GetType()) {
  case EntryType::NIL_TYPE:
    break;

  case EntryType::BOOLEAN_TYPE:
    output = L"Bool";
    break;

  case EntryType::BYTE_TYPE:
    output = L"Byte";
    break;

  case EntryType::CHAR_TYPE:
    output = L"Char";
    break;

  case EntryType::INT_TYPE:
    output = L"Int";
    break;

  case EntryType::FLOAT_TYPE:
    output = L"Float";
    break;

  case EntryType::CLASS_TYPE:
    output = type->GetName();
    break;

  case EntryType::FUNC_TYPE:
    break;

  case EntryType::ALIAS_TYPE:
    break;

  case EntryType::VAR_TYPE:
    break;

  default:
    output = L"Unknown";
  }
}

//
// The class-level declaration of the instance variable these expressions use
// ('@radius : Float;'), or nullptr when they name a local or a parameter. Only a
// declaration with a source position is returned, so a synthetic one can't
// produce a bogus edit.
//
Declaration* FindInstanceDeclaration(frontend::Class* klass, const std::vector<frontend::Expression*>& expressions)
{
  if(!klass || expressions.empty()) {
    return nullptr;
  }

  std::wstring var_name;
  Expression* expression = expressions[0];
  if(expression->GetExpressionType() == VAR_EXPR) {
    var_name = static_cast<Variable*>(expression)->GetName();
  }
  else if(expression->GetExpressionType() == METHOD_CALL_EXPR) {
    var_name = static_cast<MethodCall*>(expression)->GetVariableName();
  }

  if(var_name.empty() || var_name[0] != L'@') {
    return nullptr;
  }

  const std::wstring suffix = L':' + var_name;
  std::vector<Statement*> statements = klass->GetStatements();
  for(size_t i = 0; i < statements.size(); ++i) {
    if(statements[i]->GetStatementType() != DECLARATION_STMT) {
      continue;
    }

    for(Declaration* declaration = static_cast<Declaration*>(statements[i]); declaration; declaration = declaration->GetChild()) {
      SymbolEntry* entry = declaration->GetEntry();
      if(entry && declaration->GetLineNumber() > 0 && declaration->GetLinePosition() > 0) {
        const std::wstring& name = entry->GetName();
        if(name.size() >= suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0) {
          return declaration;
        }
      }
    }
  }

  return nullptr;
}

std::vector<frontend::Expression*> FetchRenamedExpressions(frontend::Class* klass, class ContextAnalyzer& analyzer, const int line_num, const int line_pos)
{
  std::vector<Method*> methods = klass->GetMethods();
  if(!methods.empty()) {
    bool is_var;
    return FetchRenamedExpressions(methods[0], analyzer, line_num, line_pos, is_var);
  }

  return std::vector<Expression*>();
}

std::vector<frontend::Expression*> FetchRenamedExpressions(frontend::Method* method, class ContextAnalyzer& analyzer, const int line_num, const int line_pos, bool &is_var)
{
  bool is_cls;
  std::vector<Expression*> expressions = analyzer.FindExpressions(method, line_num, line_pos, is_var, is_cls);

  if(is_cls && !expressions.empty()) {
    std::wstring found_name;
    // get found name
    if(expressions[0]->GetExpressionType() == VAR_EXPR) {
      Variable* variable = static_cast<Variable*>(expressions[0]);
      found_name = variable->GetName();
    }
    else if(expressions[0]->GetExpressionType() == METHOD_CALL_EXPR) {
      MethodCall* method_call = static_cast<MethodCall*>(expressions[0]);
      if(method_call->GetEntry()) {
        found_name = method_call->GetVariableName();
      }
      else if(method_call->GetMethod()) {
        found_name = method_call->GetMethodName();
      }
      else if(method_call->GetCallType() == ENUM_CALL) {
        found_name = method_call->GetVariableName();
      }
    }

    // search for matching and unique expressions
    std::vector<Method*> methods = method->GetClass()->GetMethods();
    for(size_t i = 0; i < methods.size(); ++i) {
      std::vector<Expression*> method_expressions = methods[i]->GetExpressions();
      for(size_t j = 0; j < method_expressions.size(); ++j) {
        Expression* expression = method_expressions[j];
        // add missing expression
        if(expression->GetExpressionType() == METHOD_CALL_EXPR &&
           find(expressions.begin(), expressions.end(), expression) == expressions.end()) {
          MethodCall* method_call = static_cast<MethodCall*>(expression);
          if(method_call->GetVariableName() == found_name) {
            expressions.push_back(expression);
          }
        }
      }
    }
  }

  return expressions;
}

size_t HasUserUses(frontend::ParsedProgram* program)
{
  std::vector<std::wstring> use_names = program->GetLibUses();
  for(auto& use_name : use_names) {
    if(use_name.rfind(L"System", 0) != std::wstring::npos) {
      return 1;
    }
  }

  return 0;
}
