/***************************************************************************
* Runtime debugger
*
* Copyright (c) 2010-2019 Randy Hollines
* All rights reserved.
*
* Redistribution and use in source and binary forms, with or without
* modification, are permitted provided that the following conditions are met:
*tree.o scanner.o parser.o test.o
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

#ifndef __DEBUGGER_H__
#define __DEBUGGER_H__

#include "../vm/common.h"
#include "../vm/loader.h"
#include "../vm/interpreter.h"
#include "../vm/../shared/version.h"
#include "tree.h"
#include "parser.h"
#include "color.h"
#include <iomanip>
#include <set>
#include <vector>
#include <map>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <unordered_map>
#include <atomic>
#ifdef _WIN32
#include "windows.h"
#include <fcntl.h>
#include <io.h>
#elif defined(__linux__)
#include <dirent.h>
#include <dlfcn.h>
#else
#include <dirent.h>
#include <readline/readline.h>
#include <readline/history.h>
#endif

// defined in vm/arch/memory.cpp: called before the VM ends the process
extern void (*program_exit_hook)(int);

namespace Runtime {
  class StackInterpreter;
  class Debugger;
  class DapAdapter;

  enum class DebugMode { CLI, DAP };

  typedef struct _UserBreak {
    int id;
    int line_num;
    // What the breakpoint was set with: a bare file name for the CLI, the
    // source's base name (for display) for DAP
    std::wstring file_name;
    // DAP: the PathKey of the source's full path, which names the file the
    // breakpoint belongs to, so two files that share a base name are two
    // different places (see Debugger::BreakMatches). Empty for a breakpoint the
    // CLI or a function breakpoint set, or for a DAP source that does not exist
    // on this machine, which match on 'file_name' alone.
    std::wstring full_path;
    Expression* condition;
    bool enabled;
    bool temporary;
    int ignore_count;
    // last (line, frame) this break decremented its ignore count, so multiple
    // instructions on the same source line only count as one hit
    int last_line;
    long last_pos;
    // DAP logpoint: when non-empty, the breakpoint logs this message (with
    // {expr} interpolation) and resumes instead of stopping
    std::wstring log_message;
    // DAP: set by setFunctionBreakpoints, which replaces these and no others
    bool is_function;
  } UserBreak;

  typedef struct _WatchPoint {
    int id;
    std::wstring text;
    Expression* expression;
    bool has_value;
    bool is_float;
    size_t last_int;
    FLOAT_VALUE last_float;
  } WatchPoint;

  /********************************
  * Source file
  ********************************/
  class SourceFile {
    std::wstring file_name;
    std::vector<std::wstring> lines;
    int cur_line_num;
    Debugger* debugger;
    bool is_loaded;

  public:
    SourceFile(const std::wstring &fn, int l, class Debugger* d) {
      file_name = fn;
      cur_line_num = l;
      debugger = d;

      // a part of the file is not shown as if it were the file
      std::string text;
      is_loaded = ReadWholeFile(fn, text) == 0;
      if(is_loaded) {
        size_t start = 0;
        while(start != std::string::npos) {
          const size_t end = text.find('\n', start);
          std::string line = text.substr(start, end == std::string::npos ? end : end - start);
          if(!line.empty() && line.back() == '\r') {
            line.pop_back();
          }
          lines.push_back(BytesToUnicode(line));
          start = end == std::string::npos ? end : end + 1;
        }
      }
    }

    ~SourceFile() {
    }

    bool IsLoaded() {
      return is_loaded;
    }

    bool Print(int start);

    const std::wstring& GetFileName() {
      return file_name;
    }
  };

  /********************************
  * Interactive command line
  * debugger
  ********************************/
  class Debugger {
    friend class DapAdapter;

    std::wstring program_file_param;
    std::wstring base_path_param;
    std::wstring args_param;
    bool quit;
    // ---- threads -------------------------------------------------------
    //
    // A spawned VM thread used to run with a null debugger pointer, so the
    // per-instruction hook was never called on it and a breakpoint inside any
    // thread body simply never fired. Attaching the debugger to those threads
    // is what makes them debuggable; this state is what makes it SAFE, because
    // every field below 'break info' describes one stopped thread and several
    // threads reaching the hook at once would write over each other.
    //
    // The model is all-stop, which is what the existing state already assumes
    // and what an editor is told ('allThreadsStopped'). One thread owns the
    // stop; every other thread that reaches the hook parks on hook_cv until it
    // is released. Halt() cannot be used for this -- it sets the interpreter's
    // halt flag, whose loop is 'while(!halt)', so it TERMINATES a thread rather
    // than pausing it. The hook is the only place a thread can be paused and
    // later resumed, which is why the pause lives here.
    // A thread that reaches the hook while another owns the stop blocks here
    // and takes its turn when that stop ends -- so three threads on one
    // breakpoint stop three times, in order, each with its own frame.
    std::recursive_mutex hook_lock;
    // Set while a thread is stopped at a breakpoint and the user is typing.
    bool world_stopped;
    // The thread that owns the current stop; only it runs the prompt.
    std::thread::id stopped_thread;
    // Every thread that has entered the hook, with where it was last seen, so
    // the set of live debuggable threads can be reported rather than invented.
    struct ThreadSite {
      std::wstring name;
      int line_num;
      std::wstring file_name;
      StackFrame* frame;
      StackFrame** call_stack;
      long call_stack_pos;
      bool parked;
    };
    std::mutex sites_lock;
    std::unordered_map<size_t, ThreadSite> thread_sites;
    // Stable small integers for threads, in first-seen order, because a
    // std::thread::id is not something to show a user or put in a DAP id.
    std::unordered_map<size_t, int> thread_ids;
    int next_thread_id;

    // Hash of this thread's id, used as the key in the two maps above.
    static size_t SelfKey() {
      return std::hash<std::thread::id>{}(std::this_thread::get_id());
    }

    // Records where this thread is and returns its stable id.
    int NoteThreadSite(int line_num, const std::wstring& file_name, StackFrame* frame,
                       StackFrame** call_stack, long call_stack_pos);
    // The one debugger in the process, so a VM thread built by the default
    // StackInterpreter constructor can attach to it instead of running blind.
    static Debugger* active_debugger;

    // ---- the per-instruction fast path ---------------------------------
    //
    // ProcessInstruction runs on EVERY instruction of EVERY thread, and used to
    // take the global recursive hook_lock (and the sites_lock, twice more) on
    // each one -- so a threaded program under obd ran its threads one at a time
    // even when there was nothing to debug. 'hook_work' says whether there is
    // anything the hook could act on; when it is 0 the hook returns without a
    // lock. Each bit is owned by one source of work and is set and cleared with
    // an atomic read-modify-write, so one source cannot lose another's update.
    // Every writer syncs its bit after each change to what the bit mirrors. A
    // thread that has just passed the check can run one more instruction before
    // it sees a new 1; a stale 1 only costs a lock. What must never happen is a
    // stale 0 that outlives the change, which is why the Sync* helpers are called
    // under state_lock (breaks, watches) or hook_lock (step state).
    enum : unsigned {
      WORK_BREAKS = 1,    // any breakpoint or logpoint is defined
      WORK_WATCHES = 2,   // any data breakpoint (watch) is defined
      WORK_STEP = 4,      // a step / next / finish / until is in progress
      WORK_PAUSE = 8,     // the client asked for a pause
      WORK_STOPPED = 16   // a thread owns a stop: the others must park
    };
    std::atomic<unsigned> hook_work;
    void SetWork(unsigned bit, bool on) {
      if(on) {
        hook_work.fetch_or(bit);
      }
      else {
        hook_work.fetch_and(~bit);
      }
    }
    // Guards 'breaks', 'watches' and the bits that mirror them, between the DAP
    // request thread (which edits them while the program runs) and the VM
    // threads (which read them on every instruction). Never held across a stop.
    std::recursive_mutex state_lock;
    // Held while the program image is loaded or freed, and by a DAP request that
    // reads the image of a program that may be running, or may be ending.
    std::recursive_mutex image_lock;
    void SyncBreakWork() {
      SetWork(WORK_BREAKS, !breaks.empty());
    }
    void SyncWatchWork() {
      SetWork(WORK_WATCHES, !watches.empty());
    }
    // The step state is only written by a thread that holds hook_lock.
    void SyncStepWork() {
      SetWork(WORK_STEP, is_step_into || is_next_line || is_step_out || until_line > 0);
    }
    // DAP pause: set by the request thread, claimed by the first thread to run
    // an instruction that has a source position
    std::atomic<bool> pause_requested;
    // Which source file a class was written in, by (compiled file name, class):
    // "" when that cannot be told. The hook asks per line, so it is remembered.
    std::unordered_map<std::wstring, std::wstring> resolved_files;
    // Every source file the client has named (and the files of the same name
    // found under the source directory), by base name, as full paths. The
    // compiled program records base names only, so two files that share one are
    // told apart by the classes each declares.
    std::map<std::wstring, std::vector<std::wstring>> known_sources;
    // full path -> the class names its source declares, scanned on first use
    std::unordered_map<std::wstring, std::set<std::wstring>> declared_classes;
    const std::set<std::wstring>& DeclaredClasses(const std::wstring& full_path);

    // break info
    std::list<UserBreak*> breaks;
    int cur_line_num;
    std::wstring cur_file_name;
    StackFrame** cur_call_stack;
    long cur_call_stack_pos;
    long jump_stack_pos;
    bool is_error;
    // why the last evaluation failed, for DAP's evaluate response; while
    // quiet_errors is set the message is recorded but not printed
    std::wstring eval_error_message;
    bool quiet_errors;
    bool is_step_into;
    bool is_next_line;
    bool is_step_out;
    int continue_state;
    // Index of the instruction the current stop is at, or -1 when the stop is not
    // at one (an uncaught-error stop). The hook receives the instruction pointer
    // after the dispatch loop incremented it, so this is that value less one.
    long cur_ip;
    // DAP stepIn with a targetId: stop in one named callee instead of the first
    // one entered. 'pending' is set by the request thread while the program is
    // stopped; the hook moves it to 'active' when the thread resumes. While it is
    // active the step behaves as a step over that also stops on entering the
    // callee (one frame deeper than the stop). A virtual declaration has no body
    // of its own, so a callee reached through it is matched by method key.
    struct StepTargetSpec {
      StackMethod* method;
      bool is_virtual;
      std::wstring key;
    };
    struct StepInCall {
      long ip;
      StepTargetSpec spec;
    };
    std::vector<StepInCall> step_in_calls;
    bool step_target_pending;
    bool step_target_active;
    StepTargetSpec step_target;
    // DAP goto: where the stopped thread continues from. The request thread sets
    // it while the program is stopped; the stopped thread picks it up when it
    // leaves the hook (TakeGotoIp), which is the only point the instruction
    // pointer of the interpreter loop can be changed.
    struct GotoSite {
      StackMethod* method;
      long ip;
      int line;
      std::wstring label;
    };
    std::vector<GotoSite> goto_sites;
    std::atomic<long> goto_pending_ip;
    static bool MethodMatches(const StepTargetSpec& spec, StackMethod* method);
    size_t* ref_mem;
    StackClass* ref_klass;
    // frame selected for inspection (frame/up/down); evaluation reads from here
    StackFrame* eval_frame;
    long eval_frame_pos;
    // captured slot for 'set' (address + memory type of the resolved primitive)
    size_t* ref_slot;
    int ref_slot_type;
    // gdb-style repeat-last-command on empty input
    std::wstring last_cmd;
    // breakpoint / watchpoint bookkeeping
    int next_break_id;
    int next_watch_id;
    std::list<WatchPoint*> watches;
    std::wstring last_watch_text;
    std::wstring last_watch_old;
    std::wstring last_watch_new;
    // run-to-line (until); -1 when inactive
    int until_line;
    std::wstring until_file;
    // The last stop: its thread, its depth, the lowest depth that thread has been
    // at since, and whether the stopped frame has ended. The step commands are
    // measured from these; cur_call_stack_pos also moves to where a condition or
    // a logpoint is evaluated. Guarded by hook_lock.
    std::thread::id stop_thread;
    long stop_pos;
    long stop_depth;
    bool stop_frame_left;
    // tells one run of the program from the next to the state each thread keeps
    unsigned run_id;
    static unsigned NextRunId() {
      static std::atomic<unsigned> next_run{0};
      return ++next_run;
    }
    // true when the frame at this depth has just come to this line
    bool ArrivedOnLine(int line_num, long pos);
    // methods the compiler wrote, as far as they have been asked for (state_lock)
    std::unordered_map<StackMethod*, bool> hidden_methods;
    // DAP function breakpoints set before the program loads; resolved to file:line
    // once the symbol table is available (in DapRun/ProcessRun)
    std::vector<std::pair<std::wstring, std::wstring>> pending_method_breaks;
    // interpreter variables
    std::vector<std::wstring> arguments;
    StackInterpreter* interpreter;
    StackProgram* cur_program;
    StackFrame* cur_frame;
    StackMethod* cur_method;
    size_t* op_stack;
    size_t* stack_pos;
    Loader* loader;

    // pretty prints a method
    std::wstring PrintMethod(StackMethod* method);
    static std::wstring ShownMethodName(const std::wstring& long_name);

    // checks to see if a file exists
    bool FileExists(const std::wstring &file_name, bool is_exe = false);

    // checks to see if a directory exists
    bool DirectoryExists(const std::wstring &wdir_name);

    // deletes a break point
    bool DeleteBreak(int line_num, const std::wstring &file_name);

    // searches for a valid breakpoint based upon the line number provided;
    // 'class_name' (the class the instruction belongs to) lets a DAP breakpoint
    // tell apart two source files that share a base name
    UserBreak* FindBreak(int line_num, const std::wstring& file_name, const std::wstring& class_name = L"");

    // adds a break (with optional condition expression / logpoint message)
    bool AddBreak(int line_num, const std::wstring &file_name, Expression* condition = nullptr, bool temporary = false, const std::wstring& log_message = L"");

    // The one place a UserBreak is created. Returns it, or nullptr when the line
    // is invalid or the same place already has one. 'full_path' (DAP) makes the
    // duplicate check and the later match use the path; 'preferred_id' reuses an
    // id when it is positive.
    UserBreak* AddBreakEntry(int line_num, const std::wstring& file_name, const std::wstring& full_path,
                             Expression* condition, bool temporary, const std::wstring& log_message, int preferred_id,
                             bool is_function = false);

    // Whether 'user_break' is the breakpoint for 'file_name', the file name an
    // instruction's class carries, and 'class_name', that class.
    bool BreakMatches(const UserBreak* user_break, const std::wstring& file_name, const std::wstring& class_name);

    // lists all breaks
    void ListBreaks();

    // prints declarations
    void PrintDeclarations(StackDclr** dclrs, int dclrs_num);

    void ClearProgram(bool clear_loader = true);
    // false when the program could not be loaded (DAP only; the console exits)
    bool DoLoad();
    bool ClearReload() {
      ClearProgram(false);
      return DoLoad();
    }

    Command* ProcessCommand(const std::wstring &line);
    void ProcessRun();
    void ProcessBin(Load* load);
    void ProcessSrc(Load* load);
    void ProcessArgs(Load* load);
    void ProcessArgs(const std::wstring& temp);
    void ProcessInfo(Info* info);
    void ProcessBreak(FilePostion* break_command);
    void ProcessBreaks();
    void ProcessDelete(FilePostion* break_command);
    void ProcessDeleteById(int id);
    bool StringTextOf(Expression* expression, std::wstring &out);
    static Reference* LastReference(Reference* reference);
    static bool ReferenceType(Reference* reference, ParamType& type);
    void PrintObjectFields(size_t* instance, StackClass* klass);
    void ProcessPrint(Print* print);
    void ProcessFrame(Frame* frame);
    void ProcessFrameShift(int delta);
    void ShowFrame();
    void ProcessLocals();
    void ProcessSet(Set* set);
    void ProcessEnableDisable(int id, bool enable);
    void ProcessIgnore(int id, int count);
    void ProcessUntil(FilePostion* until_command);
    void ProcessWatch(Watch* watch);
    void ProcessUnwatch(int id);
    void ProcessWatches();
    bool CheckWatches(StackFrame* frame, StackFrame** call_stack, long call_stack_pos);
    // breakpoint helpers
    bool BreakApplies(UserBreak* user_break, StackFrame** call_stack, long call_stack_pos, StackFrame* frame);
    bool LineHasInstruction(const std::wstring& file_name, int line_num);

    // Every line in a file that carries an instruction, collected in one pass.
    std::set<int> GetExecutableLines(const std::wstring& file_name);
    int NearestExecutableLine(const std::wstring& file_name, int line_num);

  public:
    // ---- DAP breakpoint verification ------------------------------------
    // A breakpoint is only real if its line carries an instruction. These check
    // that against the loaded program instead of trusting the line number.

    // One breakpoint the load changed: moved to the next executable line
    // (verified) or dropped because it can never fire (not verified).
    struct BreakResolution {
      int id;
      int line;
      bool verified;
      std::string message;
    };

    // True once the program image is loaded, so lines can be checked at all.
    bool ProgramReady() const { return program_ready; }
    // True if any class in the loaded program was compiled with -debug.
    bool HasDebugInfo();
    // The line a breakpoint requested at 'line' binds to: 'line' itself, or the
    // next executable line after it. Returns 0 and sets 'why' when there is none.
    int ResolveBreakLine(const std::wstring& file_name, int line, std::string& why);
    // Re-check every breakpoint set before the program was loaded; returns the
    // ones that moved or were dropped.
    std::vector<BreakResolution> ResolveLoadedBreaks();

  private:
    std::atomic<bool> program_ready{false};
  public:
    bool MethodEntryLocation(const std::wstring& cls_name, const std::wstring& mthd_name, std::wstring& out_file, int& out_line);
    void ClearBreaks();
    void EvaluateExpression(Expression* expression);
    void EvaluateReference(Reference* &reference, MemoryContext context);
    void EvaluateInstanceReference(Reference* reference, int index);
    void EvaluateClassReference(Reference* reference, StackClass* klass, int index);
    void EvaluateArrayReference(Reference* reference, int index);
    bool CheckReferenceShape(Reference* reference);
    // reports an evaluation error: printed for the console, kept for DAP
    void EvalError(const std::wstring& msg);
    void EvaluateCalculation(CalculatedExpression* expression);

    // utility functions
    std::wstring ToFloat(size_t value) {
      wchar_t buffer[16];

      if(value > 1000000) {
#ifdef _WIN32
        swprintf_s(buffer, L"%.2fM", (double)value / (double)1000000);
#else
        swprintf(buffer, 15, L"%.2fM", (double)value / (double)1000000);
#endif
      }
      else {
#ifdef _WIN32
        swprintf_s(buffer, L"%.2fK", (double)value / (double)1000);
#else
        swprintf(buffer, 15, L"%.2fK", (double)value / (double)1000);
#endif
      }

      return buffer;
    }

    std::wstring Trim(const std::wstring& input, const std::wstring& whitespace = L" \t\r\n") {
      const size_t start = input.find_first_not_of(whitespace);
      if(start != std::wstring::npos) {
        const size_t end = input.find_last_not_of(whitespace);
        return input.substr(start, end - start + 1);
      }

      return L"";
    }

#ifdef __linux__
    // readline() and add_history() from whichever GNU readline this system has.
    // Their signatures have not changed since readline 4, so one pair of
    // pointers serves every soname. Both are null when none is installed.
    struct LineEditor {
      typedef char* (*ReadLineFn)(const char*);
      typedef void (*AddHistoryFn)(const char*);
      ReadLineFn read_line;
      AddHistoryFn add_history;

      LineEditor() : read_line(nullptr), add_history(nullptr) {
        static const char* const sonames[] = { "libreadline.so.8", "libreadline.so.7", "libreadline.so.6" };
        for(const char* soname : sonames) {
          void* handle = dlopen(soname, RTLD_LAZY | RTLD_LOCAL);
          if(!handle) {
            continue;
          }
          ReadLineFn read_fn = (ReadLineFn)dlsym(handle, "readline");
          AddHistoryFn history_fn = (AddHistoryFn)dlsym(handle, "add_history");
          if(read_fn && history_fn) {
            read_line = read_fn;
            add_history = history_fn;
            // the library stays loaded for the process lifetime: the two entry points above point into it
            // coverity[leaked_storage]
            return;
          }
          dlclose(handle);
        }
      }
    };
#endif

    void ReadLine(std::wstring &output) {
      // callers reuse their buffer across calls, and the POSIX path below appends
      output.clear();
#ifdef _WIN32
      // Flush any type-ahead input to prevent interleaving with output
      FlushConsoleInputBuffer(GetStdHandle(STD_INPUT_HANDLE));
      std::wcin.clear();
      std::wcout << C(CLR_CYAN) << L"> " << C(CLR_RESET);
      std::getline(std::wcin, output);
#else
#ifdef __linux__
      // GNU readline is looked up when the first prompt is shown, not linked:
      // its soname differs between distributions (.so.7, .so.8), and a NEEDED
      // entry for one of them stops obd from starting wherever another is
      // installed. Without readline obd still reads commands, as it does on
      // Windows, with no line editing or history. docs/design/PORTABLE_LINUX.md.
      static const LineEditor editor;
      if(!editor.read_line) {
        std::wcout << C(CLR_CYAN) << L"> " << C(CLR_RESET) << std::flush;
        std::string bytes;
        if(std::getline(std::cin, bytes) && !bytes.empty() && !BytesToUnicode(bytes, output)) {
          output.clear();
        }
        return;
      }
      const LineEditor::ReadLineFn readline = editor.read_line;
      const LineEditor::AddHistoryFn add_history = editor.add_history;
#endif
      const char* prompt = color_enabled ? "\001\033[36m\002> \001\033[0m\002" : "> ";
      char* input = readline(prompt);
      if(input) {
        if(strlen(input) > 0) {
          add_history(input);
          // BytesToUnicode appends rather than assigns, and leaves the prior
          // contents in place when the decode fails -- so an undecodable line
          // would hand back the PREVIOUS command and silently re-execute it.
          if(!BytesToUnicode(input, output)) {
            output.clear();
          }
        }
        free(input);
        input = nullptr;
      }
#endif
    }

    // DAP mode
    DebugMode mode;
    DapAdapter* dap_adapter;

  public:
    static Debugger* Active() {
      return active_debugger;
    }

    // One entry per thread the debugger has seen.
    struct ThreadInfo {
      int id;
      std::wstring name;
      int line_num;
      std::wstring file_name;
      bool stopped;
      bool blocked;
    };
    std::vector<ThreadInfo> ListThreads();
    // Stable id of the thread that owns the current stop (0 when not stopped).
    int StoppedThreadId();
    void ProcessThreads();

    Debugger(const std::wstring &fn, const std::wstring &bp, const std::wstring &ap) {
      active_debugger = this;
      hook_work = 0;
      pause_requested = false;
      world_stopped = false;
      next_thread_id = 1;
      program_file_param = fn;
      base_path_param = bp;
      args_param = ap;
      quit = false;
      // clear program
      interpreter = nullptr;
      op_stack = nullptr;
      stack_pos = nullptr;
      cur_line_num = -1;
      cur_frame = nullptr;
      cur_method = nullptr;
      cur_program = nullptr;
      cur_call_stack = nullptr;
      cur_call_stack_pos = jump_stack_pos = 0;
      is_error = false;
      quiet_errors = false;
      ref_mem = nullptr;
      ref_mem = nullptr;
      is_step_out = false;
      loader = nullptr;
      mode = DebugMode::CLI;
      dap_adapter = nullptr;
      eval_frame = nullptr;
      eval_frame_pos = 0;
      ref_slot = nullptr;
      ref_slot_type = -1;
      next_break_id = 1;
      next_watch_id = 1;
      until_line = -1;
      stop_pos = stop_depth = -1;
      stop_frame_left = false;
      run_id = NextRunId();
      is_step_into = is_next_line = false;
      continue_state = 0;
      cur_ip = -1;
      step_target_pending = step_target_active = false;
      step_target.method = nullptr;
      step_target.is_virtual = false;
      goto_pending_ip = -1;
    }

    ~Debugger() {
      // Same reasoning as ~FileEmitter in the compiler: a destructor is
      // implicitly noexcept, and these do stream I/O whose failure paths set
      // failbit. No iostream exception mask is set anywhere today, so this
      // cannot fire as written; the guard keeps a future mask from turning
      // teardown into terminate() and losing the debug session on exit.
      try {
        ClearProgram();
        ClearBreaks();
      }
      catch(...) {
        // teardown failures must not abort the process
      }
    }

    // start debugger (CLI mode)
    void Debug();

    // start debugger (DAP mode) — runs the program to completion
    void DapRun();

    // set the DAP adapter for callbacks
    void SetDapAdapter(DapAdapter* adapter) {
      dap_adapter = adapter;
      mode = DebugMode::DAP;
    }

    // public accessors for DAP
    const std::wstring& GetBasePath() { return base_path_param; }
    // the loaded program (null until DapRun has loaded it) and the instruction
    // the stop is at (-1 when it is not at one)
    StackProgram* GetLoadedProgram() { return cur_program; }
    std::recursive_mutex& ImageLock() { return image_lock; }
    long GetStopIp() const { return cur_ip; }
    // whether the compiler wrote this method (a model's glue): no stop, no frame
    bool IsHiddenMethod(StackMethod* method);
    // the source line of the frame at depth 'pos' of the stopped program; 0 for none
    int FrameLine(StackFrame* frame, long pos);
    std::wstring PrintMethodPublic(StackMethod* method) { return PrintMethod(method); }

    // The full path of an existing file -- absolute, one separator, no "." or
    // "..", symlinks resolved -- or empty when there is no such file. A relative
    // path is looked for under the source directory, then the working directory.
    std::wstring NormalizePath(const std::wstring& path);

    // What two paths to the same file have in common: the normalized path, case
    // folded on Windows. This is the key DAP breakpoints are matched on.
    static std::wstring PathKey(const std::wstring& normalized_path);

    // Tells the debugger a source file exists (a full path, as NormalizePath
    // returns it), and looks under the source directory for files of the same
    // name, so that two of them can be told apart.
    void NoteSourcePath(const std::wstring& normalized_path);

    // The full path of the source file 'class_name' was written in, where
    // 'instr_file_name' is the file name the compiler recorded for it. The
    // compiler records the base name only, so when more than one known file has
    // that name this is the one that declares the class. Empty when the file
    // cannot be found, or cannot be told from another.
    std::wstring ResolveClassSource(const std::wstring& instr_file_name, const std::wstring& class_name);

    // Removes the breakpoints a setBreakpoints request replaces and returns their
    // (line -> id) pairs, so the re-set can keep the ids. With a 'path_key' those
    // are the ones set on that file; without one (the client's file is not on
    // this machine) those set by the base name 'file_name' alone. Function
    // breakpoints are never removed by it.
    std::map<int, int> ClearSourceBreaks(const std::wstring& path_key, const std::wstring& file_name);

    // Sets a DAP source breakpoint (a logpoint when 'log_message' is not empty).
    // 'path_key' is the file's PathKey, or empty to match on 'display_name' (the
    // base name) alone. 'hit_count' is the Nth hit to stop on (1 or less: every
    // hit). Returns the breakpoint's id -- unique for the life of the session and
    // kept by 'preferred_id' when the same line is set again -- or 0 when none
    // was added.
    int AddSourceBreak(int line_num, const std::wstring& display_name, const std::wstring& path_key,
                       Expression* condition, const std::wstring& log_message, int hit_count, int preferred_id);

    // DAP pause: stop at the next instruction that has a source position, on
    // whichever thread gets there first. The request stays pending until a thread
    // claims it or CancelPause withdraws it.
    void RequestPause();
    // Ask every VM thread to stop executing (disconnect / terminate / restart).
    // Works on a RUNNING program, which never reaches the 'resume after a stop'
    // branch of ProcessInstruction, and from any thread: the halt flag is atomic.
    void RequestHaltAll();

    // the session to tell when the program ends the process; nullptr for none
    static void SetExitHook(DapAdapter* adapter);
    void CancelPause();

    // parse a condition expression string (for DAP conditional breakpoints)
    Expression* ParseCondition(const std::wstring& expr_str);

    // evaluate an expression and return result as string (for DAP evaluate)
    std::wstring EvaluateForDap(const std::wstring& expr_str);
    std::wstring EvaluateForDapInFrame(const std::wstring& expr_str, StackFrame* frame);
    bool EvaluateForDapRawInFrame(const std::wstring& expr_str, StackFrame* frame, ParamType& out_type, size_t& out_value);
    // why the last EvaluateForDap call answered '<error>'
    const std::wstring& GetEvalErrorMessage() const {
      return eval_error_message;
    }
    std::wstring FormatNonReferenceForDap(Expression* expression);

    // Same evaluation, but reports the raw value and its type so the DAP
    // adapter can hand back an expandable reference for watch/hover results.
    bool EvaluateForDapRaw(const std::wstring& expr_str, ParamType& out_type, size_t& out_value);

    // Distinct source files carried by the loaded program, for DAP's
    // loadedSources. Empty until a program is loaded.
    std::vector<std::wstring> GetLoadedSourceFiles();

    // Data breakpoints. The CLI `watch` command and DAP data breakpoints are
    // the same mechanism: an expression re-evaluated after every instruction,
    // stopping when its value changes.
    int AddDataWatch(const std::wstring& expr_str);
    void ClearDataWatches();

    // Details of the watch that fired most recently, for the DAP stop event.
    const std::wstring& GetLastWatchText() const { return last_watch_text; }
    const std::wstring& GetLastWatchOld() const { return last_watch_old; }
    const std::wstring& GetLastWatchNew() const { return last_watch_new; }

    // Assignment. One path serves the CLI 'set' command and the DAP setVariable
    // request: the target is an Int/Char/Float slot, the value is an expression
    // evaluated in the inspection frame ('count + 1' and '0x10' mean the same
    // from either surface), and a failure is one message both surfaces show.
    // 'shown' is the stored value as the Variables view formats it.
    bool ResolveAssignable(Expression* target, size_t*& slot, int& slot_type, std::wstring& error);
    bool AssignSlot(size_t* slot, int slot_type, Expression* value, std::wstring& error, std::wstring& shown);
    bool AssignSlot(size_t* slot, int slot_type, const std::wstring& value_str, std::wstring& error, std::wstring& shown);
    bool StoreNumber(size_t* slot, int slot_type, bool is_float, FLOAT_VALUE float_value, INT64_VALUE int_value, std::wstring& shown);

    // DAP setVariable targets: a variable named in a frame's scope, a field of
    // an expanded object, an element of an expanded Int[] or Float[].
    bool SetVariableForDap(int frame_index, const std::wstring& name, const std::wstring& value_str, std::wstring& shown, std::wstring& error);
    bool SetFieldForDap(size_t* obj, StackClass* klass, const std::wstring& field_name, const std::wstring& value_str, std::wstring& shown, std::wstring& error);
    bool SetArrayElementForDap(size_t* array, int elem_type, long index, const std::wstring& value_str, std::wstring& shown, std::wstring& error);

    // add a breakpoint at a method's entry (for DAP function breakpoints); spec
    // may be "Class->Method", "Class.Method", or a bare "Method"
    bool AddMethodBreak(const std::wstring& spec, const std::wstring& condition_str = L"");

    // drops the function breakpoints, set and queued: a request names the whole set
    void ClearMethodBreaks();

    // resolve any function breakpoints queued before the program loaded
    void ResolvePendingMethodBreaks();

    // add a breakpoint carrying a logpoint message (for DAP logpoints)

    // searches for a valid breakpoint based upon the line number provided
    UserBreak* FindBreak(int line_num);

    // ---- DAP stepInTargets / stepIn with a targetId / gotoTargets / goto ----
    // All of these read the stopped thread's state, so they are valid only while
    // the program is stopped, and the ids they hand out last until it resumes.

    struct StepInTargetInfo {
      int id;
      std::wstring label;
      int line;
    };
    // The calls the stopped statement can still step into, in the order they run:
    // the call instructions from the stop up to the end of the line. Calls whose
    // callee has no bytecode (a native method) and calls through a func-ref
    // (DYN_MTHD_CALL, whose callee is only known when it runs) are not listed.
    void GetStepInTargets(std::vector<StepInTargetInfo>& targets);
    // Arms the next resume as a stepIn that enters only the call 'id' names; false
    // when it names none.
    bool SetStepInTarget(int id);

    struct GotoTargetInfo {
      int id;
      std::wstring label;
      int line;
    };
    // The places a statement starting on 'line' of the file 'file_name' (a base
    // name) can be found: one per run of instructions that starts the line, in
    // the stopped method first and then anywhere else in the program.
    void GetGotoTargets(const std::wstring& file_name, int line, std::vector<GotoTargetInfo>& targets);
    // Sets the next statement to the target 'id' names, or says in 'error' why
    // that cannot be done safely. 'frame_is_top' is whether the request named the
    // stopped thread's innermost frame. On success the thread continues from the
    // target when it next runs, and 'new_line' is the target's line.
    bool GotoTarget(int id, bool frame_is_top, int& new_line, std::wstring& error);
    // Called by the interpreter loop right after the hook returns: when the
    // thread that was stopped has a goto waiting, its instruction pointer must
    // become 'ip' (the instruction to run next). Always false in a program that
    // never used goto.
    bool TakeGotoIp(long& ip);

    // runtime callback
    void ProcessInstruction(StackInstr* instr, long ip, StackFrame** call_stack, long call_stack_pos, StackFrame* frame);

    // runtime callback for an uncaught runtime error (DAP exception breakpoints)
    void OnRuntimeError(StackFrame** call_stack, long call_stack_pos, StackFrame* frame);
  };
}

#endif
