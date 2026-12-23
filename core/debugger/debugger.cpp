/**************************************************************************
 * Runtime debugger
 *
 * Copyright (c) 2010-2021 Randy Hollines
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

#include "debugger.h"
#include "obj_layout.h"
#include "dap.h"
#include "../shared/sys.h"
#include "../shared/version.h"
#include "../vm/vm.h"
#include "../vm/arch/ref_map.h"
#include <sstream>
#ifndef _WIN32
#include <sys/stat.h>
#endif
#include <filesystem>
#include <fstream>
#include <iterator>

 /********************************
  * Debugger main
  ********************************/
// Renamed from main so the backstop below covers the ENTIRE body. The existing
// try/catch inside started well after the opening brace, leaving the whole
// prologue -- argument parsing and the wstring/usage construction that can
// throw bad_alloc -- outside any handler, where a throw calls terminate().
static int objeck_main(int argc, const char* argv[])
{
#ifndef _WIN32
  // The debugger hosts the VM in-process, so a debugged program's output (and
  // its bytecode's string literals) go through this process's wcout and
  // locale -- which was never set, so under LANG=C (or unset) every non-ASCII
  // character of a program's output reached the debugger, and a DAP editor's
  // Debug Console, as '?'. obr sets it up the same way at startup.
  InitUtf8Console();
#endif

  std::wstring usage;
  usage += L"Usage: obd [options]\n\n";
  usage += L"Options:\n";
  usage += L"  --binary, -bin, -b <file>       Objeck binary file (required)\n";
  usage += L"  --source-dir, -src_dir <path>   Source directory path (default: '.')\n";
  usage += L"  --arguments, -args, -a '<args>' Program arguments\n";
  usage += L"\nExamples:\n";
  usage += L"  obd --binary hello.obe\n";
  usage += L"  obd -b hello.obe --source-dir ../examples\n";
  usage += L"  obd -bin hello.obe -src_dir . -a \"'arg1' 'arg2'\"\n";
  usage += L"\nVersion: ";
  usage += VERSION_STRING;

#if defined(_WIN64) && defined(_WIN32) && defined(_M_ARM64)
  usage += L" (arm64 Windows)";
#elif defined(_WIN64) && defined(_WIN32)
  usage += L" (x86-64 Windows)";
#elif _WIN32
  usage += L" (x86 Windows)";
#elif _OSX
#ifdef _ARM64
  usage += L" (macOS ARM64)";
#else
  usage += L" (macOS x86_64)";
#endif
#elif _ARM64
  usage += L" (Linux ARM64)";
#elif _X64
  usage += L" (x86-64 Linux)";
#elif _ARM32
  usage += L" (ARMv7 Linux)";
#else
  usage += L" (x86 Linux)";
#endif

  usage += L"\nWeb: https://www.objeck.org";

  // Check for DAP mode
  bool dap_mode = false;
  for(int i = 1; i < argc; i++) {
    if(std::string(argv[i]) == "--dap") {
      dap_mode = true;
      break;
    }
  }

  if(dap_mode) {
#ifdef _WIN32
    WSADATA data;
    if(WSAStartup(MAKEWORD(2, 2), &data)) {
      return 1;
    }
#endif
    Runtime::DapAdapter adapter;
    // Backstop only: Run() now answers json errors per message, but anything that
    // still escapes would reach the terminate handler and abort with no
    // diagnostic. Note stdout/stderr are redirected to capture pipes by then, so
    // this may not reach a terminal -- the point is the clean exit code.
    try {
      adapter.Run();
    }
    catch(const std::exception& e) {
      std::cerr << "fatal: unhandled exception in DAP adapter: " << e.what() << std::endl;
      return 1;
    }
    // No WSACleanup() here. The process is exiting, so Windows reclaims every
    // Winsock resource regardless -- but WSACleanup also unblocks threads still
    // parked in accept()/recv(), and obd hosts the debuggee's VM in-process: a
    // program debugged to completion can leave a server thread sitting in
    // Accept() exactly as it does under obr. DapRun has already released that
    // run's program image and heap by the time we get here, so waking such a
    // thread sends it executing against freed memory. That is issue #681, one
    // layer up: 8 access violations in 8 DAP sessions became 0 in 8 with this
    // call removed. Same reasoning as win_main.cpp and the getaddrinfo failure
    // path in arch/win32/win32.cpp.
    return 0;
  }

  if(argc >= 3) {
#ifdef _WIN32
    // Wide text as UTF-8, as obr and obi have it (and UTF-16 to a console,
    // which the CRT writes with WriteConsoleW in this mode). In the default
    // narrow mode, the first non-ASCII character through wcout -- the path in
    // "loaded binary: ...", a source line, a program's output -- failed the
    // conversion and left the stream bad, so the session printed nothing more.
    // Here and not at the top: the DAP adapter puts stdin and stdout in binary
    // mode for its own UTF-8 JSON, and writes narrow text to stderr.
    _setmode(_fileno(stdin), _O_U8TEXT);
    _setmode(_fileno(stdout), _O_U8TEXT);
    _setmode(_fileno(stderr), _O_U8TEXT);

    WSADATA data;
    if(WSAStartup(MAKEWORD(2, 2), &data)) {
      std::wcerr << L"Unable to load Winsock 2.2!" << std::endl;
      exit(1);
    }

    // set to efficiency mode
    SetPriorityClass(GetCurrentProcess(), IDLE_PRIORITY_CLASS);
    PROCESS_POWER_THROTTLING_STATE PowerThrottling = { 0 };
    PowerThrottling.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    PowerThrottling.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    PowerThrottling.StateMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &PowerThrottling, sizeof(PowerThrottling));
#endif

    // Parse command line using enhanced parser
    CommandLineParseResult cmd_result = ParseCommandLine(argc, argv);
    std::map<const std::wstring, std::wstring> arguments = cmd_result.arguments;

    // Check for binary file (support --binary, -bin, -b)
    std::wstring file_name_param = GetCommandLineArgumentWithAliases(
      arguments,
      {L"binary", L"bin", L"b"}
    );

    if(file_name_param.empty()) {
      std::wcerr << usage << std::endl;
      return 1;
    }

    // Check for source directory (support --source-dir, -src_dir, -src)
    std::wstring base_path_param = GetCommandLineArgumentWithAliases(
      arguments,
      {L"source-dir", L"src-dir", L"src_dir", L"src"},
      L"."
    );

    // Check for program arguments (support --arguments, -args, -a)
    std::wstring args_param = GetCommandLineArgumentWithAliases(
      arguments,
      {L"arguments", L"args", L"a"}
    );

    // If args found, extract remaining command line after the args flag
    if(!args_param.empty()) {
      // Find position of args in reconstructed path
      const std::wstring& cmd_line = cmd_result.reconstructed_path;
      size_t args_pos = cmd_line.find(L"-args");
      if(args_pos == std::wstring::npos) {
        args_pos = cmd_line.find(L"--arguments");
      }
      if(args_pos != std::wstring::npos) {
        // Find the value start
        size_t value_start = cmd_line.find_first_not_of(L" \t", args_pos + 5);
        if(value_start != std::wstring::npos) {
          args_param = cmd_line.substr(value_start);
        }
      }
    }

#ifdef _WIN32
    if(base_path_param.size() > 0 && base_path_param[base_path_param.size() - 1] != '\\') {
      base_path_param += '\\';
    }
#else
    if(base_path_param.size() > 0 && base_path_param[base_path_param.size() - 1] != '/') {
      base_path_param += '/';
    }
#endif

    // go debugger
    Runtime::Debugger debugger(file_name_param, base_path_param, args_param);
    debugger.Debug();
    // No WSACleanup() here either, for the reason given on the DAP path above.
    // Debug() does not return today -- its command loop exits through the quit
    // command's exit(0) -- so this was unreachable rather than harmless, and it
    // would have been the same use-after-free the moment it stopped being.
    return 0;
  }
  else {
    // Nothing to clean up: this path never reached WSAStartup, so the
    // WSACleanup that used to stand here was an unmatched call that could only
    // return WSANOTINITIALISED.
    std::wcerr << usage << std::endl;
    return 1;
  }

  return 1;
}

#ifdef _WIN32
// UTF-16 arguments, converted to UTF-8 once (Utf8Args, shared/utf8_args.h):
// the narrow argv the CRT hands main is in the ANSI code page, so a path
// argument with a character outside it never reached the tool intact. MinGW
// builds enter here too; their makefiles link with -municode.
int wmain(int wargc, wchar_t* wargv[])
{
  Utf8Args utf8_args(wargc, wargv);
  const int argc = utf8_args.Count();
  const char** argv = utf8_args.Values();
#else
int main(int argc, const char* argv[])
{
#endif
  try {
    return objeck_main(argc, argv);
  }
  catch(const std::bad_alloc&) {
    std::wcerr << L"fatal: out of memory" << std::endl;
  }
  catch(const std::exception& e) {
    const std::string msg(e.what());
    std::wcerr << L"fatal: " << std::wstring(msg.begin(), msg.end()) << L"" << std::endl;
  }
  catch(...) {
    std::wcerr << L"fatal: unexpected error" << std::endl;
  }

  return 1;
}

/********************************
 * Interactive command line
 * debugger
 ********************************/
Runtime::Debugger* Runtime::Debugger::active_debugger = nullptr;

Runtime::Debugger* Runtime::ActiveDebugger()
{
  return Runtime::Debugger::Active();
}

int Runtime::Debugger::NoteThreadSite(int line_num, const std::wstring& file_name, StackFrame* frame,
                                      StackFrame** call_stack, long call_stack_pos)
{
  std::lock_guard<std::mutex> guard(sites_lock);
  const size_t key = SelfKey();
  auto id_iter = thread_ids.find(key);
  if(id_iter == thread_ids.end()) {
    id_iter = thread_ids.emplace(key, next_thread_id++).first;
  }

  ThreadSite& site = thread_sites[key];
  // The first frame seen names the thread: Main's entry for the first thread,
  // the Run method for a spawned one. The debuggee's own thread names are not
  // visible from here, and a method name is what a reader can act on -- in the
  // Class->Method form the rest of the debugger prints, not the internal
  // 'Class:Method:o.System.Base,,' signature encoding.
  if(site.name.empty() && frame && frame->method) {
    const std::wstring& long_name = frame->method->GetName();
    const size_t sig = long_name.find_last_of(L':');
    const std::wstring cls_mthd = long_name.substr(0, sig);
    const size_t mid = cls_mthd.find_last_of(L':');
    site.name = (mid == std::wstring::npos) ? cls_mthd : cls_mthd.substr(0, mid) + L"->" + cls_mthd.substr(mid + 1);
  }
  // Only a real source position replaces the last one. Instructions with no
  // line (the ones around a native call such as Join) would otherwise report a
  // parked thread as being 'at :-1'.
  if(line_num > 0) {
    site.line_num = line_num;
    site.file_name = file_name;
  }
  site.frame = frame;
  site.call_stack = call_stack;
  site.call_stack_pos = call_stack_pos;
  site.parked = false;

  return id_iter->second;
}

std::vector<Runtime::Debugger::ThreadInfo> Runtime::Debugger::ListThreads()
{
  std::lock_guard<std::mutex> guard(sites_lock);
  std::vector<ThreadInfo> out;
  const size_t self_key = std::hash<std::thread::id>{}(stopped_thread);
  for(auto& pair : thread_sites) {
    ThreadInfo info;
    info.id = thread_ids[pair.first];
    info.name = pair.second.name;
    info.line_num = pair.second.line_num;
    info.file_name = pair.second.file_name;
    info.stopped = world_stopped && pair.first == self_key;
    info.blocked = pair.second.parked;
    out.push_back(std::move(info));
  }
  std::sort(out.begin(), out.end(), [](const ThreadInfo& a, const ThreadInfo& b) { return a.id < b.id; });
  return out;
}

int Runtime::Debugger::StoppedThreadId()
{
  std::lock_guard<std::mutex> guard(sites_lock);
  if(!world_stopped) {
    return 0;
  }
  auto iter = thread_ids.find(std::hash<std::thread::id>{}(stopped_thread));
  return iter == thread_ids.end() ? 0 : iter->second;
}

void Runtime::Debugger::ProcessThreads()
{
  std::vector<ThreadInfo> threads = ListThreads();
  if(threads.empty()) {
    std::wcout << L"no threads have run yet." << std::endl;
    return;
  }

  std::wcout << L"threads:" << std::endl;
  for(const ThreadInfo& t : threads) {
    std::wcout << (t.stopped ? L"* " : L"  ") << L"thread #" << t.id << L": " << C(CLR_GREEN) << t.name
               << C(CLR_RESET) << L", at " << C(CLR_CYAN) << t.file_name << L":" << t.line_num << C(CLR_RESET)
               << (t.stopped ? L"  (stopped here)" : (t.blocked ? L"  (waiting for the stop to end)" : L"")) << std::endl;
  }
}

// The instruction a goto moves the stopped thread to, picked up by that thread
// as it leaves the hook. Thread-local so no other thread can take it.
static thread_local long tl_goto_ip = -1;

bool Runtime::Debugger::TakeGotoIp(long& ip)
{
  if(tl_goto_ip < 0) {
    return false;
  }
  ip = tl_goto_ip;
  tl_goto_ip = -1;
  return true;
}

// 'Method:signature' of a method name, which drops the class so that an
// override can be told to be the same method as the declaration it overrides
static std::wstring MethodKey(const std::wstring& name)
{
  const size_t sep = name.find(L':');
  return sep == std::wstring::npos ? name : name.substr(sep + 1);
}

// Whether a method was written by the compiler and not the user: its class was built with debug symbols and still
// none of its instructions has a line (the function that makes a model, and the lambda in it that runs the model;
// see IntermediateEmitter::IsModelGlue). A debugger neither stops in one nor shows its frame. A method of a library
// built without debug symbols has no lines either, but its class says so, and its frame is shown.
bool Runtime::Debugger::IsHiddenMethod(StackMethod* method)
{
  if(!method || !method->GetClass() || !method->GetClass()->IsDebug() || method->GetInstructionCount() < 1) {
    return false;
  }

  std::lock_guard<std::recursive_mutex> guard(state_lock);
  std::unordered_map<StackMethod*, bool>::const_iterator known = hidden_methods.find(method);
  if(known != hidden_methods.end()) {
    return known->second;
  }

  bool hidden = true;
  const long count = method->GetInstructionCount();
  for(long i = 0; i < count && hidden; ++i) {
    hidden = method->GetInstruction(i)->GetLineNumber() < 1;
  }
  hidden_methods[method] = hidden;
  return hidden;
}

// The source line a frame of the stopped program is at, or 0 when it has none. The innermost frame is at the line of
// the stop. A caller's 'ip' is the instruction after its call, which can belong to the next statement, so the call
// itself is asked, and the nearest instruction before it that has a line when it has none.
int Runtime::Debugger::FrameLine(StackFrame* frame, long pos)
{
  if(!frame || !frame->method) {
    return 0;
  }
  if(pos >= cur_call_stack_pos) {
    return cur_line_num > 0 ? cur_line_num : 0;
  }

  long ip = frame->ip - 1;
  if(ip >= frame->method->GetInstructionCount()) {
    ip = frame->method->GetInstructionCount() - 1;
  }
  for(; ip >= 0; --ip) {
    const int line_num = frame->method->GetInstruction(ip)->GetLineNumber();
    if(line_num > 0) {
      return line_num;
    }
  }
  return 0;
}

// The lines the frames of this thread are on, by depth. A breakpoint is only looked at when a frame ARRIVES on its
// line: a line maps to many instructions, a call made from it returns to it, and a frame that ended and was entered
// again starts over, also when all of its body is one line. 'run' tells the runs of a session apart.
struct LineTrail {
  unsigned run = 0;
  std::vector<int> lines;
};
static thread_local LineTrail tl_line_trail;

bool Runtime::Debugger::ArrivedOnLine(int line_num, long pos)
{
  LineTrail& trail = tl_line_trail;
  if(trail.run != run_id) {
    trail.run = run_id;
    trail.lines.clear();
  }
  // the frames above this one have ended; one of no line (a library's) holds its place with a 0
  const size_t depth = pos < 0 ? 0 : (size_t)pos;
  trail.lines.resize(depth + 1, 0);
  if(line_num < 1 || trail.lines[depth] == line_num) {
    return false;
  }
  trail.lines[depth] = line_num;
  return true;
}

bool Runtime::Debugger::MethodMatches(const StepTargetSpec& spec, StackMethod* method)
{
  if(!method) {
    return false;
  }
  return spec.is_virtual ? MethodKey(method->GetName()) == spec.key : method == spec.method;
}

void Runtime::Debugger::GetStepInTargets(std::vector<StepInTargetInfo>& targets)
{
  targets.clear();
  step_in_calls.clear();
  if(!cur_method || !cur_program || cur_ip < 0) {
    return;
  }

  // From the stop to the end of its statement: the instructions that follow, up
  // to the first one that belongs to another source line. A call already made
  // (before the stop, on a line that runs more than once) is not offered.
  StackInstr* instrs = cur_method->GetInstructions();
  const long count = cur_method->GetInstructionCount();
  for(long i = cur_ip; i < count; ++i) {
    StackInstr* instr = &instrs[i];
    const int line = instr->GetLineNumber();
    if(line > 0 && line != cur_line_num) {
      break;
    }
    if(instr->GetType() != MTHD_CALL) {
      continue;
    }

    StackClass* cls = cur_program->GetClass(instr->GetOperand());
    StackMethod* callee = cls ? cls->GetMethod(instr->GetOperand2()) : nullptr;
    // a method with no bytecode and no override to find has nothing to step into
    if(!callee || (callee->GetInstructionCount() < 1 && !callee->IsVirtual())) {
      continue;
    }
    // nor has the glue of a model, which the step runs through
    if(IsHiddenMethod(callee)) {
      continue;
    }

    StepInCall call;
    call.ip = i;
    call.spec.method = callee;
    call.spec.is_virtual = callee->IsVirtual();
    call.spec.key = MethodKey(callee->GetName());

    StepInTargetInfo info;
    info.id = (int)step_in_calls.size();
    info.label = PrintMethod(callee);
    info.line = cur_line_num;
    step_in_calls.push_back(std::move(call));
    targets.push_back(std::move(info));
  }
}

bool Runtime::Debugger::SetStepInTarget(int id)
{
  if(id < 0 || id >= (int)step_in_calls.size()) {
    return false;
  }
  step_target = step_in_calls[id].spec;
  step_target_pending = true;
  return true;
}

void Runtime::Debugger::GetGotoTargets(const std::wstring& file_name, int line, std::vector<GotoTargetInfo>& targets)
{
  targets.clear();
  goto_sites.clear();
  if(!cur_program || line < 1) {
    return;
  }

  auto base_name = [](const std::wstring& name) {
    const size_t sep = name.find_last_of(L"/\\");
    return sep == std::wstring::npos ? name : name.substr(sep + 1);
  };
  const std::wstring wanted = base_name(file_name);
  const size_t MAX_SITES = 16;

  auto scan = [&](StackMethod* method) {
    if(!method || !method->GetClass() || method->GetInstructionCount() < 1) {
      return;
    }
    if(base_name(method->GetClass()->GetFileName()) != wanted) {
      return;
    }
    StackInstr* instrs = method->GetInstructions();
    const long count = method->GetInstructionCount();
    for(long i = 0; i < count && goto_sites.size() < MAX_SITES; ++i) {
      // A run of instructions on the line starts where the line first appears.
      // Instructions with no line of their own (-1) inside a statement do not end
      // the run: the last one that has a line says which statement it belongs to.
      if(instrs[i].GetLineNumber() != line) {
        continue;
      }
      long before = i - 1;
      while(before >= 0 && instrs[before].GetLineNumber() < 1) {
        --before;
      }
      if(before >= 0 && instrs[before].GetLineNumber() == line) {
        continue;
      }
      GotoSite site;
      site.method = method;
      site.ip = i;
      site.line = line;
      site.label = PrintMethod(method) + L", line " + std::to_wstring(line);
      goto_sites.push_back(std::move(site));
    }
  };

  // the stopped method first: it is the one a goto can actually reach
  scan(cur_method);
  StackClass** classes = cur_program->GetClasses();
  for(long c = 0; classes && c < cur_program->GetClassNumber(); ++c) {
    for(long m = 0; classes[c] && m < classes[c]->GetMethodCount(); ++m) {
      StackMethod* method = classes[c]->GetMethod(m);
      if(method != cur_method) {
        scan(method);
      }
    }
  }

  for(size_t i = 0; i < goto_sites.size(); ++i) {
    GotoTargetInfo info;
    info.id = (int)i;
    info.label = goto_sites[i].label;
    info.line = goto_sites[i].line;
    targets.push_back(std::move(info));
  }
}

bool Runtime::Debugger::GotoTarget(int id, bool frame_is_top, int& new_line, std::wstring& error)
{
  if(id < 0 || id >= (int)goto_sites.size()) {
    error = L"Unknown goto target";
    return false;
  }
  const GotoSite site = goto_sites[id];

  if(!frame_is_top) {
    error = L"Cannot set the next statement in a caller frame: the frames above it would have to be discarded. Select the innermost frame";
    return false;
  }
  if(!cur_method || !cur_program || cur_ip < 0) {
    error = L"Cannot set the next statement here: the program is stopped at an error, not at a statement";
    return false;
  }
  if(site.method != cur_method) {
    error = L"Cannot jump from " + PrintMethod(cur_method) + L" to " + PrintMethod(site.method) +
            L": the next statement can only be set inside the method that is executing, because another method needs its own frame";
    return false;
  }

  // The jump leaves the operand stack as it is, so it is safe only between two
  // places where the stack holds what the method was entered with: the start of
  // a statement. The reference map has the height of the stack on entry to every
  // instruction; a statement boundary is where it equals the height at the
  // method's first instruction.
  //
  // The map is built as the collector and the JIT build it, not in the loader's
  // verifying mode: a verifying build checks the method and returns before it
  // fills the per-instruction table (the loader does not read it), which left
  // every height at -1 here, so every line compared equal to the entry and a
  // jump into the middle of an expression was accepted. The program was
  // verified when it was loaded. A height of -1 (not reached) at the entry or
  // at the stopped instruction is 'could not be analyzed', never a match.
  RefMap* map = RefMap::Build(cur_program, cur_method);
  const bool known = map->ok && !map->height.empty() && (long)map->height.size() > cur_ip && (long)map->height.size() > site.ip &&
                     map->height[0] >= 0 && map->height[cur_ip] >= 0;
  const int entry = known ? map->height[0] : -1;
  const int here = known ? map->height[cur_ip] : -1;
  const int there = known ? map->height[site.ip] : -1;
  delete map;
  if(!known) {
    error = L"Cannot set the next statement in " + PrintMethod(cur_method) + L": its bytecode could not be analyzed";
    return false;
  }
  if(here != entry) {
    error = L"Cannot set the next statement: the program is stopped in the middle of a statement (values are still on the operand stack)";
    return false;
  }
  if(there != entry) {
    error = L"Cannot jump to line " + std::to_wstring(site.line) + L": it is inside an expression or unreachable, not the start of a statement";
    return false;
  }

  // An error handler is pushed at TRY_START and popped at TRY_END; a jump over
  // either would leave the handler stack describing the wrong region.
  StackInstr* instrs = cur_method->GetInstructions();
  const long low = cur_ip < site.ip ? cur_ip : site.ip;
  const long high = cur_ip < site.ip ? site.ip : cur_ip;
  for(long i = low; i <= high; ++i) {
    if(instrs[i].GetType() == TRY_START || instrs[i].GetType() == TRY_END) {
      error = L"Cannot jump across a try block (an error handler would be left active or lost)";
      return false;
    }
  }

  goto_pending_ip = site.ip;
  cur_ip = site.ip;
  cur_line_num = site.line;
  new_line = site.line;
  return true;
}

// Whether a breakpoint the program has arrived at stops it: it is enabled, its condition holds, its ignore count has
// run out, and it is not a logpoint, which logs its message here instead.
bool Runtime::Debugger::BreakApplies(UserBreak* user_break, StackFrame** call_stack, long call_stack_pos, StackFrame* frame)
{
  if(!user_break->enabled) {
    return false;
  }

  if(user_break->condition) {
    // set frame context for expression evaluation
    cur_frame = eval_frame = frame;
    cur_call_stack = call_stack;
    cur_call_stack_pos = call_stack_pos;
    ref_mem = nullptr;
    ref_klass = nullptr;
    is_error = false;

    EvaluateExpression(user_break->condition);

    bool holds = false;
    if(!is_error) {
      if(user_break->condition->GetFloatEval()) {
        holds = (user_break->condition->GetFloatValue() != 0.0);
      }
      else {
        holds = (user_break->condition->GetIntValue() != 0);
      }
    }
    is_error = false;
    if(!holds) {
      return false;
    }
  }

  // honor ignore counts (skip the next N hits); a breakpoint is asked once per
  // logical hit, not once per opcode on the line
  if(user_break->ignore_count > 0) {
    user_break->ignore_count--;
    return false;
  }

  // DAP logpoints: log the message (with {expr} interpolation) and resume
  // instead of stopping
  if(!user_break->log_message.empty() && mode == DebugMode::DAP && dap_adapter) {
    cur_frame = eval_frame = frame;
    cur_call_stack = call_stack;
    cur_call_stack_pos = call_stack_pos;
    eval_frame_pos = call_stack_pos;
    dap_adapter->EmitLogPoint(user_break->log_message);
    return false;
  }

  return true;
}

void Runtime::Debugger::ProcessInstruction(StackInstr* instr, long ip, StackFrame** call_stack, long call_stack_pos, StackFrame* frame)
{
  // The interpreter only reaches this hook with the frame it is about to
  // execute in, so neither of these is null in practice -- but everything
  // below dereferences frame->method unconditionally, and a frame with no
  // method carries no source position, so it could hold no breakpoint anyway.
  // Decline it the way OnRuntimeError declines the same shape.
  if(!frame || !frame->method) {
    return;
  }

  // The fast path. With no breakpoint, watch, step, pause or stop in play there
  // is nothing the rest of this function could do, and it is by far the common
  // case -- so it must not cost a lock. (It took three per instruction, which
  // serialized every thread of a threaded program under obd: see hook_work.)
  // All that is kept is the thread's entry in the thread list, once per thread,
  // so that 'threads' knows about it before the first stop.
  if(hook_work.load(std::memory_order_relaxed) == 0) {
    thread_local const Debugger* noted_for = nullptr;
    if(noted_for != this && frame->method->GetClass()) {
      noted_for = this;
      NoteThreadSite(instr->GetLineNumber(), frame->method->GetClass()->GetFileName(), frame, call_stack, call_stack_pos);
    }
    return;
  }

  // Every VM thread arrives here now, not just the one the program started on.
  // Note where this thread is BEFORE taking the lock, so a thread blocked
  // behind another's stop is still listed with a real position.
  if(frame->method->GetClass()) {
    NoteThreadSite(instr->GetLineNumber(), frame->method->GetClass()->GetFileName(), frame, call_stack, call_stack_pos);
  }
  // All-stop. The state below the lock describes ONE stopped thread; a second
  // thread here at the same time would overwrite it mid-prompt. A thread that
  // has to wait is marked so 'threads' can say it is blocked rather than
  // listing it as if it were running.
  {
    std::lock_guard<std::mutex> guard(sites_lock);
    if(world_stopped && stopped_thread != std::this_thread::get_id()) {
      thread_sites[SelfKey()].parked = true;
    }
  }
  std::lock_guard<std::recursive_mutex> hook_guard(hook_lock);
  {
    std::lock_guard<std::mutex> guard(sites_lock);
    thread_sites[SelfKey()].parked = false;
  }
  // Every way out of here, the step state is what the other threads' fast path
  // reads next. Declared after hook_guard so it runs before the lock is let go.
  struct StepSync {
    Debugger* debugger;
    ~StepSync() {
      debugger->SyncStepWork();
    }
  } step_sync{this};

  if(frame->method->GetClass()) {
    const int line_num = instr->GetLineNumber();
    const std::wstring file_name = frame->method->GetClass()->GetFileName();

    // What the last stop is measured from: the thread it was on and the frame it was in. Whether that frame has
    // ended is followed on every instruction, also those of a library and of compiler-written code, which have no
    // line to stop on: a method can be entered again from one without another line in between.
    const bool own_thread = stop_thread == std::this_thread::get_id();
    if(own_thread && call_stack_pos < stop_depth) {
      stop_depth = call_stack_pos;
      stop_frame_left = true;
    }
    const bool frame_left = !own_thread || stop_frame_left;

    // only consider a breakpoint on the first opcode of each line-entry, so a
    // multi-opcode source line counts as a single hit (matters for ignore/temp)
    const bool new_line_instr = ArrivedOnLine(line_num, call_stack_pos);

    // an instruction without a line is never a place to stop
    if(line_num > 0) {
      // continue to next line
      if(continue_state == 1 && own_thread && line_num != cur_line_num && cur_method && frame->method == cur_method) {
        continue_state++;
      }

      const bool step_out = is_step_out && own_thread && call_stack_pos < jump_stack_pos;

      // Step-in: the next line, whichever frame it is in. The same line counts when it is another call of the method.
      const bool step_into = is_step_into && cur_method &&
        (frame->method != cur_method || line_num != cur_line_num || frame_left || call_stack_pos > stop_pos);

      // Step-over: the next line of this call of the method, or the line of the
      // caller when the call returned. A deeper call, of this method too, is run
      // through; so is one made by a caller that has no line of its own.
      const bool found_next_line = is_next_line && own_thread && cur_method && call_stack_pos <= stop_depth &&
        (stop_frame_left || line_num != cur_line_num);

      // stepIn with a targetId: the named callee was entered, one frame deeper
      // than the stop. (Anything else the step meets on the way is a call it was
      // asked to step over.)
      const bool target_hit = step_target_active && own_thread && cur_method && call_stack_pos > stop_pos &&
                              MethodMatches(step_target, frame->method);

      // The break list and the watch list are edited by the DAP request thread
      // while this runs; hold their lock from the lookup to the last use of
      // what it found, and drop it before any stop.
      std::unique_lock<std::recursive_mutex> state_guard(state_lock);
      UserBreak* hit_break = nullptr;
      if(new_line_instr && (continue_state == 2 || line_num != cur_line_num || call_stack_pos != stop_pos || frame_left)) {
        // more than one can be set on a line (a function's entry has its own): the first that applies stops
        for(std::list<UserBreak*>::iterator iter = breaks.begin(); !hit_break && iter != breaks.end(); ++iter) {
          if((*iter)->line_num == line_num && BreakMatches(*iter, file_name, frame->method->GetClass()->GetName()) &&
             BreakApplies(*iter, call_stack, call_stack_pos, frame)) {
            hit_break = *iter;
          }
        }
      }
      const bool found_break = hit_break != nullptr;

      // one-shot (temporary) breakpoints fire once then vanish
      const bool temp_hit = (found_break && hit_break->temporary);

      // run-to-line (until)
      bool until_hit = false;
      if(until_line > 0 && line_num == until_line &&
         (until_file.empty() || file_name == until_file || FindBreak(line_num, file_name))) {
        until_hit = (line_num != cur_line_num || call_stack_pos != stop_pos || frame_left);
      }
      if(until_hit) {
        until_line = -1;
        until_file.clear();
      }

      // data breakpoints (watchpoints)
      const bool watch_hit = CheckWatches(frame, call_stack, call_stack_pos);

      if(found_break || until_hit || watch_hit) {
        continue_state = 0;
      }

      if(temp_hit) {
        breaks.remove(hit_break);
        delete hit_break;
        hit_break = nullptr;
        SyncBreakWork();
      }
      state_guard.unlock();

      // A pause request is taken by the first thread here that has a source
      // position to stop at. exchange() makes it exactly one thread.
      bool pause_hit = false;
      if(pause_requested.load(std::memory_order_relaxed) && pause_requested.exchange(false)) {
        pause_hit = true;
        SetWork(WORK_PAUSE, false);
        if(pause_requested.load()) {
          // a second request raced in between the exchange and the clear
          SetWork(WORK_PAUSE, true);
        }
      }

      if(found_break || found_next_line || step_into || step_out || until_hit || watch_hit || pause_hit || target_hit) {
        // set current line
        cur_ip = ip - 1;
        step_target_active = false;
        cur_line_num = line_num;
        cur_file_name = file_name;
        cur_frame = frame;
        cur_method = frame->method;
        cur_call_stack = call_stack;
        cur_call_stack_pos = call_stack_pos;
        stop_thread = std::this_thread::get_id();
        stop_pos = stop_depth = call_stack_pos;
        stop_frame_left = false;
        // reset the inspection frame to the top of the stack on every stop
        eval_frame = frame;
        eval_frame_pos = call_stack_pos;

        is_step_into = is_step_out = is_next_line = false;

        {
          std::lock_guard<std::mutex> guard(sites_lock);
          world_stopped = true;
          stopped_thread = std::this_thread::get_id();
          SetWork(WORK_STOPPED, true);
        }

        if(mode == DebugMode::DAP && dap_adapter) {
          // DAP mode: notify adapter and block until resume
          std::string reason = found_break ? "breakpoint" : (watch_hit ? "data breakpoint" :
                               ((pause_hit && !(found_next_line || step_into || step_out || until_hit || target_hit)) ? "pause" : "step"));
          dap_adapter->OnStopped(reason, line_num, file_name, frame, call_stack, call_stack_pos);

          // After resume, check what stepping mode was requested
          if(dap_adapter->IsDisconnected() || dap_adapter->IsRestarting()) {
            // cleanly unwind the parked run (disconnect ends the session;
            // restart loops the worker back into a fresh DapRun)
            if(interpreter) {
              interpreter->RequestHalt();
            }
            std::lock_guard<std::mutex> guard(sites_lock);
            world_stopped = false;
            SetWork(WORK_STOPPED, false);
            return;
          }
          // a goto asked for while stopped moves this thread when it leaves the hook
          tl_goto_ip = goto_pending_ip.exchange(-1);
          step_in_calls.clear();
          goto_sites.clear();
          if(dap_adapter->IsStepInto()) {
            if(step_target_pending) {
              // stepIn with a targetId: run on (stepping over what is called on
              // the way) until that callee is entered, or the statement ends
              is_next_line = true;
              step_target_active = true;
            }
            else {
              is_step_into = true;
            }
          }
          else if(dap_adapter->IsStepOver()) {
            is_next_line = true;
          }
          else if(dap_adapter->IsStepOut()) {
            is_step_out = true;
            jump_stack_pos = call_stack_pos;
          }
          step_target_pending = false;
          if(!is_step_into && !is_next_line && !is_step_out) {
            // continue — set state for next breakpoint
            continue_state = 1;
          }
        }
        else {
          // CLI mode: interactive prompt
          // prompt for input
          const std::wstring long_name = ShownMethodName(cur_frame->method->GetName());
          const size_t end_index = long_name.find_last_of(':');
          const std::wstring& cls_mthd_name = long_name.substr(0, end_index);

          // show break info
          const size_t mid_index = cls_mthd_name.find_last_of(':');
          const std::wstring& cls_name = cls_mthd_name.substr(0, mid_index);
          const std::wstring& mthd_name = cls_mthd_name.substr(mid_index + 1);
          std::wcout << L"break: file='" << C(CLR_CYAN) << file_name << L":" << line_num << C(CLR_RESET) << L"', method='" << C(CLR_GREEN) << cls_name << L"->" << mthd_name << L"(..)" << C(CLR_RESET) << L"'" << std::endl;

          // prompt for break command
          Command* command;
          do {
            std::wstring line;
            ReadLine(line);
            // gdb-style: empty input repeats the previous command
            if(line.empty()) {
              line = last_cmd;
            }
            if(line.size() > 0) {
              command = ProcessCommand(line);
            }
            else {
              command = nullptr;
            }
          } while(!command || (command->GetCommandType() != CONT_COMMAND && command->GetCommandType() != STEP_IN_COMMAND &&
                               command->GetCommandType() != NEXT_LINE_COMMAND && command->GetCommandType() != STEP_OUT_COMMAND &&
                               command->GetCommandType() != UNTIL_COMMAND));
        }

        {
          std::lock_guard<std::mutex> guard(sites_lock);
          world_stopped = false;
          SetWork(WORK_STOPPED, false);
        }
        // The resumed thread comes straight back for the lock on its very next
        // instruction, and an unfair mutex lets it win every time -- three
        // threads on one breakpoint would show the same thread stopping forty
        // times before another got a turn. Yielding here is not a guarantee of
        // fairness, but it is enough to let a waiting thread in.
        std::this_thread::yield();
      }
    }
  }
}

void Runtime::Debugger::OnRuntimeError(StackFrame** call_stack, long call_stack_pos, StackFrame* frame)
{
  std::lock_guard<std::recursive_mutex> hook_guard(hook_lock);
  // Only break for DAP clients that enabled the "uncaught" exception filter.
  if(mode != DebugMode::DAP || !dap_adapter || !dap_adapter->BreaksOnException()) {
    return;
  }
  if(!frame || !frame->method) {
    return;
  }

  int line_num = -1;
  std::wstring file_name;
  if(frame->method->GetClass()) {
    file_name = frame->method->GetClass()->GetFileName();
  }
  if(frame->ip > -1) {
    line_num = frame->method->GetInstruction(frame->ip)->GetLineNumber();
  }

  // the faulting instruction may carry no line; fall back to the nearest caller
  // frame that does, so the editor lands on a meaningful source location
  if(line_num <= 0 && call_stack) {
    for(long pos = call_stack_pos - 1; pos >= 0; --pos) {
      StackFrame* caller = call_stack[pos];
      if(caller && caller->method && caller->ip > -1) {
        const int ln = caller->method->GetInstruction(caller->ip)->GetLineNumber();
        if(ln > 0) {
          line_num = ln;
          if(caller->method->GetClass()) {
            file_name = caller->method->GetClass()->GetFileName();
          }
          // the stack is shown from the caller down: its depth goes with it, or the
          // caller is listed twice, once as the innermost frame
          frame = caller;
          call_stack_pos = pos;
          break;
        }
      }
    }
  }

  // publish the error site as the current stop context
  cur_line_num = line_num;
  cur_file_name = file_name;
  cur_frame = frame;
  cur_method = frame->method;
  cur_call_stack = call_stack;
  cur_call_stack_pos = call_stack_pos;
  cur_ip = -1;   // an error stop is not at an instruction goto or stepIn could use
  eval_frame = frame;
  eval_frame_pos = call_stack_pos;

  dap_adapter->OnStopped("exception", line_num, file_name, frame, call_stack, call_stack_pos);
}


void Runtime::Debugger::ProcessSrc(Load* load)
{
  if(interpreter) {
    std::wcout << L"unable to modify source path while program is running." << std::endl;
    return;
  }

  if(FileExists(program_file_param, true) && DirectoryExists(load->GetFileName())) {
    ClearReload();

    base_path_param = load->GetFileName();
#ifdef _WIN32
    if(base_path_param.size() > 0 && base_path_param[base_path_param.size() - 1] != '\\') {
      base_path_param += '\\';
    }
#else
    if(base_path_param.size() > 0 && base_path_param[base_path_param.size() - 1] != '/') {
      base_path_param += '/';
    }
#endif
    std::wcout << L"source file path: '" << base_path_param << L"'" << std::endl << std::endl;
  }
  else {
    std::wcout << L"unable to locate base path." << std::endl;
    is_error = true;
  }
}

void Runtime::Debugger::ProcessArgs(Load* load)
{
  ProcessArgs(load->GetFileName());
}

void Runtime::Debugger::ProcessArgs(const std::wstring& temp)
{
  // clear
  arguments.clear();
  arguments.push_back(L"obr");
  arguments.push_back(program_file_param);
  // parse arguments
  const size_t buffer_max = temp.size() + 1;
  wchar_t* buffer = (wchar_t*)calloc(buffer_max, sizeof(wchar_t));
#ifdef _WIN32
  wcsncpy_s(buffer, buffer_max, temp.c_str(), temp.size());
#else
  wcsncpy(buffer, temp.c_str(), temp.size());
#endif

  wchar_t *state;
#ifdef _WIN32
  wchar_t* token = wcstok_s(buffer, L"'", &state);
#else
  wchar_t* token = wcstok(buffer, L"'", &state);
#endif
  while(token) {
    std::wstring str_token = Trim(token);
    if(!str_token.empty()) {
      arguments.push_back(str_token);
    }
#ifdef _WIN32
    token = wcstok_s(nullptr, L"'", &state);
#else
    token = wcstok(nullptr, L"'", &state);
#endif
  }
  std::wcout << L"program arguments sets." << std::endl;

  // clean up
  free(buffer);
  buffer = nullptr;
}

void Runtime::Debugger::ProcessBin(Load* load) {
  if(interpreter) {
    std::wcout << L"unable to load executable while program is running." << std::endl;
    return;
  }

  std::wstring file_param = load->GetFileName();
  if(!EndsWith(file_param, L".obe")) {
    file_param += L".obe";
  }

  if(FileExists(file_param, true) && DirectoryExists(base_path_param)) {
    // clear program
    ClearReload();
    ClearBreaks();
    program_file_param = file_param;
    // reset arguments
    arguments.clear();
    arguments.push_back(L"obr");
    arguments.push_back(program_file_param);
    std::wcout << L"loaded binary: '" << program_file_param << L"'" << std::endl;
  }
  else {
    std::wcerr << L"unable to load executable='" << program_file_param << "' at locate base path='" << base_path_param << L"'" << std::endl;
    is_error = true;
  }
}

void Runtime::Debugger::ProcessRun() {
  if(loader && program_file_param.size() > 0) {
    DoLoad();
    cur_program = loader->GetProgram();
    // resolve any function breakpoints queued before load
    ResolvePendingMethodBreaks();

    // execute
    stack_pos = new size_t;
    (*stack_pos) = 0;

#ifdef _TIMING
    long start = clock();
#endif
    interpreter = new Runtime::StackInterpreter(cur_program, this);
    // The operand stack is the interpreter's, reserved with its call stack and
    // checked at each call (call_stack.h). A CALC_STACK_SIZE array of our own
    // went unchecked, and the deeper call stack can fill one.
    op_stack = interpreter->GetOpStack();
    // Register it the way obr does (vm.cpp). ClearProgram's drain asks whether
    // anything besides this interpreter is still registered, so leaving it out
    // made one parked debuggee thread read as "nothing left running".
    Runtime::StackInterpreter::AddThread(interpreter);
    interpreter->Execute(op_stack, stack_pos, 0, cur_program->GetInitializationMethod(), nullptr, false);
#ifdef _TIMING
    std::wcout << L"# final stack: pos=" << (*stack_pos) << L" #" << std::endl;
    std::wcout << L"---------------------------" << std::endl;
    std::wcout << L"Time: " << (float)(clock() - start) / CLOCKS_PER_SEC
          << L" second(s)." << std::endl;
#endif

#ifdef _DEBUG
    std::wcout << L"# final stack: pos=" << (*stack_pos) << L" #" << std::endl;
#endif

    ClearReload();
  }
  else {
    std::wcout << L"program file not specified." << std::endl;
  }
}

bool Runtime::Debugger::DoLoad()
{
  bool do_mem_init = false;
  if(loader) {
    delete loader;
    loader = nullptr;
  }
  else {
    do_mem_init = true;
  }

  // process program parameters
  long argc = (long)arguments.size();
  wchar_t** argv = new wchar_t* [argc];
  for(long i = 0; i < argc; ++i) {
#ifdef _WIN32
    argv[i] = _wcsdup(arguments[i].c_str());
#else
    argv[i] = wcsdup(arguments[i].c_str());
#endif
  }

  // invoke loader
  loader = new Loader(argc, argv);
  if(!loader->Load()) {
    // as before Load reported failures: the loader's message, then exit 1. An
    // editor's session ends with 'terminated' instead, the message in its console.
    std::wcerr << loader->GetError() << std::flush;
    if(mode == DebugMode::DAP) {
      for(long i = 0; i < argc; ++i) {
        free(argv[i]);
      }
      delete[] argv;
      delete loader;
      loader = nullptr;
      return false;
    }
    exit(1);
  }

  // Initialize on first load, or re-initialize after a prior run tore the
  // MemoryManager down (a DAP restart re-runs DapRun in-process, and the
  // previous run's cleanup called MemoryManager::Clear()).
  if(do_mem_init || !MemoryManager::IsInitialized()) {
    MemoryManager::Initialize(loader->GetProgram(), 0);
    cur_line_num = 1;
  }

  // clear old program
  for(int i = 0; i < argc; i++) {
    wchar_t* param = argv[i];
    free(param);
    param = nullptr;
  }
  delete[] argv;
  argv = nullptr;
  return true;
}

void Runtime::Debugger::ProcessBreak(FilePostion* break_command) {
  const bool temporary = (break_command->GetCommandType() == TBREAK_COMMAND);
  Expression* condition = break_command->GetCondition();

  int line_num = break_command->GetLineNumber();
  std::wstring file_name = break_command->GetFileName();

  // method form: b Class->Method  (resolve to the method's first executable line)
  const std::wstring& mthd_name = break_command->GetMethodName();
  if(!mthd_name.empty()) {
    std::wstring resolved_file;
    int resolved_line = -1;
    if(MethodEntryLocation(file_name, mthd_name, resolved_file, resolved_line)) {
      file_name = resolved_file;
      line_num = resolved_line;
    }
    else {
      std::wcout << L"unable to resolve method '" << file_name << L"->" << mthd_name
                 << L"' (ensure the binary is loaded and compiled with debug symbols)." << std::endl;
      is_error = true;
      return;
    }
  }

  if(line_num < 0) {
    line_num = cur_line_num;
  }
  if(file_name.size() == 0) {
    file_name = cur_file_name;
  }

  std::wstring path;
  if(FileExists(file_name)) {
    path = file_name;
  }
  else {
    path = base_path_param + file_name;
  }

  if(file_name.size() != 0 && FileExists(path)) {
    // warn/relocate when the requested line carries no executable instruction
    if(mthd_name.empty() && !LineHasInstruction(file_name, line_num)) {
      const int near_line = NearestExecutableLine(file_name, line_num);
      if(near_line > 0 && near_line != line_num) {
        std::wcout << C(CLR_YELLOW) << L"note: line " << line_num
                   << L" has no executable code; moved breakpoint to line " << near_line << C(CLR_RESET) << std::endl;
        line_num = near_line;
      }
      else if(near_line <= 0) {
        std::wcout << C(CLR_YELLOW) << L"warning: line " << line_num
                   << L" has no executable code; this breakpoint may never trigger." << C(CLR_RESET) << std::endl;
      }
    }

    if(AddBreak(line_num, file_name, condition, temporary)) {
      std::wcout << L"added breakpoint: file='" << C(CLR_CYAN) << file_name << L":" << line_num << C(CLR_RESET) << L"'";
      if(condition) {
        std::wcout << L" " << C(CLR_YELLOW) << L"[conditional]" << C(CLR_RESET);
      }
      if(temporary) {
        std::wcout << L" " << C(CLR_YELLOW) << L"[temporary]" << C(CLR_RESET);
      }
      std::wcout << std::endl;
    }
    else {
      std::wcout << L"breakpoint already exist or is invalid" << std::endl;
    }
  }
  else {
    std::wcout << L"file doesn't exist or isn't loaded." << std::endl;
    is_error = true;
  }
}

void Runtime::Debugger::ProcessBreaks() {
  if(breaks.size() > 0) {
    ListBreaks();
  }
  else {
    std::wcout << L"no breakpoints defined." << std::endl;
  }
}

void Runtime::Debugger::ProcessDeleteById(int id) {
  std::lock_guard<std::recursive_mutex> guard(state_lock);
  for(std::list<UserBreak*>::iterator iter = breaks.begin(); iter != breaks.end(); ++iter) {
    if((*iter)->id == id) {
      UserBreak* user_break = *iter;
      breaks.erase(iter);
      SyncBreakWork();
      std::wcout << L"removed breakpoint #" << id << L": file='" << user_break->file_name
                 << L"', line=" << user_break->line_num << L"." << std::endl;
      delete user_break;
      return;
    }
  }

  std::wcout << L"no breakpoint with id #" << id << L"." << std::endl;
}

void Runtime::Debugger::ProcessDelete(FilePostion* delete_command) {
  int line_num = delete_command->GetLineNumber();
  if(line_num < 0) {
    line_num = cur_line_num;
  }

  std::wstring file_name = delete_command->GetFileName();
  if(file_name.size() == 0) {
    file_name = cur_file_name;
  }

  std::wstring path;
  if(FileExists(file_name)) {
    path = file_name;
  }
  else {
    path = base_path_param + file_name;
  }

  if(file_name.size() != 0 && FileExists(path)) {
    if(DeleteBreak(line_num, file_name)) {
      std::wcout << L"removed breakpoint: file='" << file_name << L":" << line_num << L"'" << std::endl;
    }
    else {
      std::wcout << L"breakpoint doesn't exist." << std::endl;
    }
  }
  else {
    std::wcout << L"file doesn't exist or isn't loaded." << std::endl;
    is_error = true;
  }
}

void Runtime::Debugger::ProcessPrint(Print* print) {
  Expression* expression = print->GetExpression();
  EvaluateExpression(expression);

  if(!is_error) {
    switch(expression->GetExpressionType()) {
    case REF_EXPR:
      if(interpreter) {
        Reference* reference = static_cast<Reference*>(expression);
        while(reference->GetReference()) {
          reference = reference->GetReference();
        }

        const StackDclr& dclr_value =  static_cast<Reference*>(reference)->GetDeclaration();
        switch(dclr_value.type) {
        case CHAR_PARM:
          if(reference->GetIndices()) {
            std::wcout << L"cannot reference scalar variable" << std::endl;
          }
          else {
            std::wcout << L"print: " << C(CLR_BLUE) << L"type=Char" << C(CLR_RESET) << L", " << C(CLR_BOLD) << L"value=" << (wchar_t)reference->GetIntValue() << C(CLR_RESET) << std::endl;
          }
          break;

        case INT_PARM:
          if(reference->GetIndices()) {
            std::wcout << L"cannot reference scalar variable" << std::endl;
          }
          else {
            const INT64_VALUE value = (INT64_VALUE)reference->GetIntValue();
            std::ios_base::fmtflags flags(std::wcout.flags());
            std::wcout << L"print: " << C(CLR_BLUE) << L"type=Int/Byte/Bool" << C(CLR_RESET) << L", " << C(CLR_BOLD) << L"value=" << value << L"(0x" << std::hex << value << L')' << C(CLR_RESET) << std::endl;
            std::wcout.flags(flags);
          }
          break;


        case FLOAT_PARM:
          if(reference->GetIndices()) {
            std::wcout << L"cannot reference scalar variable" << std::endl;
          }
          else {
            std::wcout << L"print: " << C(CLR_BLUE) << L"type=Float" << C(CLR_RESET) << L", " << C(CLR_BOLD) << L"value=" << reference->GetFloatValue() << C(CLR_RESET) << std::endl;
          }
          break;

        case BYTE_ARY_PARM:
          if(reference->GetIndices()) {
            std::wcout << L"print: type=Byte, value=" << (void*)(uintptr_t)((unsigned char)reference->GetIntValue()) << std::endl;
          }
          else {
            std::wcout << L"print: type=Byte[], value=" << reference->GetIntValue() << L"(" << (void*)reference->GetIntValue() << L")";
            if(reference->GetArrayDimension()) {
              std::wcout << L", dimension=" << reference->GetArrayDimension() << L", size=" << reference->GetArraySize();
            }
            std::wcout << std::endl;
          }
          break;

        case CHAR_ARY_PARM:
          if(reference->GetIndices()) {
            std::wcout << L"print: type=Char, value=" << (wchar_t)reference->GetIntValue() << L"(" << (void*)expression->GetIntValue() << L")";
          }
          else {
            std::wcout << L"print: type=Char[], value=" << reference->GetIntValue() << L"(" << (void*)reference->GetIntValue() << L")";
            if(reference->GetArrayDimension()) {
              std::wcout << L", dimension=" << reference->GetArrayDimension() << L", size=" << reference->GetArraySize();
            }
            std::wcout << std::endl;
          }
          break;

        case INT_ARY_PARM:
          if(reference->GetIndices()) {
            const INT64_VALUE value = (INT64_VALUE)reference->GetIntValue();
            std::ios_base::fmtflags flags(std::wcout.flags());
            std::wcout << L"print: type=Int, value=" << value << L"(0x" << std::hex << value << L')' << std::endl;
            std::wcout.flags(flags);
          }
          else {
            std::wcout << L"print: type=Int[], value=" << reference->GetIntValue() << L"(" << (void*)reference->GetIntValue() << L")";
            if(reference->GetArrayDimension()) {
              std::wcout << L", dimension=" << reference->GetArrayDimension() << L", size=" << reference->GetArraySize();
            }
            std::wcout << std::endl;
          }
          break;

        case FLOAT_ARY_PARM:
          if(reference->GetIndices()) {
            std::wcout << L"print: " << C(CLR_BLUE) << L"type=Float" << C(CLR_RESET) << L", " << C(CLR_BOLD) << L"value=" << reference->GetFloatValue() << C(CLR_RESET) << std::endl;
          }
          else {
            std::wcout << L"print: type=Float[], value=" << reference->GetIntValue() << L"(" << (void*)reference->GetIntValue() << L")";
            if(reference->GetArrayDimension()) {
              std::wcout << L", dimension=" << reference->GetArrayDimension() << L", size=" << reference->GetArraySize();
            }
            std::wcout << std::endl;
          }
          break;

        case OBJ_PARM:
          if(ref_klass && ref_klass->GetName() == L"System.String") {
            size_t* instance = (size_t*)reference->GetIntValue();
            if(instance) {
              // DescribeObject reads the text length from the String's @pos;
              // the Char[] is a capacity buffer, so reading it NUL-terminated
              // truncates at an embedded NUL. The description arrives quoted.
              std::wcout << L"print: type=" << ref_klass->GetName() << L", value=" << BytesToUnicode(DescribeObject(instance, ref_klass)) << std::endl;
            }
            else {
              std::wcout << L"print: type=" << (ref_klass ? ref_klass->GetName() : L"System.Base") << L", value=" << (void*)reference->GetIntValue() << std::endl;
            }
          }
          //
          // start: Generic collections
          //
          else if(ref_klass && (ref_klass->GetName() == L"Collection.Vector" || ref_klass->GetName() == L"Collection.CompareVector" ||
                                ref_klass->GetName() == L"Collection.IntVector" || ref_klass->GetName() == L"Collection.FloatVector" ||
                                ref_klass->GetName() == L"Collection.IntMap" || ref_klass->GetName() == L"Collection.IntSet")) {
            size_t* instance = (size_t*)reference->GetIntValue();
            if(instance && !reference->GetIndices()) {
              // obj_layout.h owns the slot mapping; reading slots here is how
              // every Vector came to print size=1 (the backing array's
              // dimension count).
              long vector_size = 0;
              CollectionSize(ref_klass, instance, vector_size);
              std::wcout << L"print: type=" << ref_klass->GetName() << L", size=" << vector_size << std::endl;
            }
            else {
              std::wcout << L"print: type=" << (ref_klass ? ref_klass->GetName() : L"System.Base") << L", value=" << (void*)reference->GetIntValue() << std::endl;
            }
          }
          else if(ref_klass && (ref_klass->GetName() == L"Collection.List" || ref_klass->GetName() == L"Collection.CompareList")) {
            size_t* instance = (size_t*)reference->GetIntValue();
            if(instance && !reference->GetIndices()) {
              // List: @size at slot 0. Slot 0 holds the count itself, so the
              // old code cast that integer to a pointer and dereferenced it --
              // printing a list crashed the debugger.
              const long list_size = (long)instance[0];
              std::wcout << L"print: type=" << ref_klass->GetName() << L", size=" << list_size << std::endl;
            }
            else {
              std::wcout << L"print: type=" << (ref_klass ? ref_klass->GetName() : L"System.Base") << L", value=" << (void*)reference->GetIntValue() << std::endl;
            }
          }
          else if(ref_klass && ref_klass->GetName() == L"Collection.Hash") {
            size_t* instance = (size_t*)reference->GetIntValue();
            if(instance && !reference->GetIndices()) {
              // size comes from the shared layout; @capacity has no shared
              // accessor yet, so it is resolved by field name with the known
              // slot as the fallback
              long hash_size = 0;
              CollectionSize(ref_klass, instance, hash_size);
              int capacity_index;
              FieldIndex(ref_klass, L"@capacity", 2, capacity_index);
              const long hash_capacity = (long)instance[capacity_index];
              std::wcout << L"print: type=" << ref_klass->GetName() << L", size=" << hash_size << L", capacity=" << hash_capacity << std::endl;
            }
            else {
              std::wcout << L"print: type=" << (ref_klass ? ref_klass->GetName() : L"System.Base") << L", value=" << (void*)reference->GetIntValue() << std::endl;
            }
          }
          else if(ref_klass && ref_klass->GetName() == L"Collection.BitSet") {
            size_t* instance = (size_t*)reference->GetIntValue();
            if(instance && !reference->GetIndices()) {
              // size counts addressable bits; set counts the bits that are on
              long bit_size = 0;
              CollectionSize(ref_klass, instance, bit_size);
              std::wcout << L"print: type=" << ref_klass->GetName() << L", size=" << bit_size << L", set=" << BitSetCardinality(instance) << std::endl;
            }
            else {
              std::wcout << L"print: type=" << (ref_klass ? ref_klass->GetName() : L"System.Base") << L", value=" << (void*)reference->GetIntValue() << std::endl;
            }
          }
          else if(ref_klass && ref_klass->GetName() == L"Collection.Map") {
            size_t* instance = (size_t*)reference->GetIntValue();
            if(instance && !reference->GetIndices()) {
              // obj_layout.h knows @size sits at slot 2 on a Map
              long map_size = 0;
              CollectionSize(ref_klass, instance, map_size);
              std::wcout << L"print: type=" << ref_klass->GetName() << L", size=" << map_size << std::endl;
            }
            else {
              std::wcout << L"print: type=" << (ref_klass ? ref_klass->GetName() : L"System.Base") << L", value=" << (void*)reference->GetIntValue() << std::endl;
            }
          }
          //
          // end: Generic collections
          //
          else if(ref_klass && ref_klass->GetName() == L"System.IntRef") {
            size_t* instance = (size_t*)reference->GetIntValue();
            if(instance) {
              std::wcout << L"print: type=System.IntHolder, value=" << (long)instance[0] << std::endl;
            }
            else {
              std::wcout << L"print: type=" << (ref_klass ? ref_klass->GetName() : L"System.Base") << L", value=" << (void*)reference->GetIntValue() << std::endl;
            }
          }
          else if(ref_klass && ref_klass->GetName() == L"System.BoolRef") {
            size_t* instance = (size_t*)reference->GetIntValue();
            if(instance) {
              std::wcout << L"print: type=System.BoolHolder, value=" << (instance[0] ? L"true" : L"false") << std::endl;
            }
            else {
              std::wcout << L"print: type=" << (ref_klass ? ref_klass->GetName() : L"System.Base") << L", value=" << (void*)reference->GetIntValue() << std::endl;
            }
          }
          else if(ref_klass && ref_klass->GetName() == L"System.ByteRef") {
            size_t* instance = (size_t*)reference->GetIntValue();
            if(instance) {
              std::wcout << L"print: type=System.ByteHolder, value=" << (void*)(uintptr_t)((unsigned char)instance[0]) << std::endl;
            }
            else {
              std::wcout << L"print: type=" << (ref_klass ? ref_klass->GetName() : L"System.Base") << L", value=" << (void*)reference->GetIntValue() << std::endl;
            }
          }
          else if(ref_klass && ref_klass->GetName() == L"System.CharRef") {
            size_t* instance = (size_t*)reference->GetIntValue();
            if(instance) {
              std::wcout << L"print: type=System.CharHolder, value=" << (wchar_t)instance[0] << std::endl;
            }
            else {
              std::wcout << L"print: type=" << (ref_klass ? ref_klass->GetName() : L"System.Base") << L", value=" << (void*)reference->GetIntValue() << std::endl;
            }
          }
          else if(ref_klass && ref_klass->GetName() == L"System.FloatRef") {
            size_t* instance = (size_t*)reference->GetIntValue();
            if(instance) {
              FLOAT_VALUE value = *((FLOAT_VALUE*)(&instance[0]));
              std::wcout << L"print: type=System.FloatHolder, value=" << value << std::endl;
            }
            else {
              std::wcout << L"print: type=" << (ref_klass ? ref_klass->GetName() : L"System.Base") << L", value=" << (void*)reference->GetIntValue() << std::endl;
            }
          }
          else {
            // Every user-defined object used to bottom out here as a bare hex
            // address, so inspecting one meant already knowing its field names
            // and drilling in with '->' one at a time. DAP has expanded these
            // since data breakpoints landed; the CLI had no equivalent.
            std::wcout << L"print: type=" << (ref_klass ? ref_klass->GetName() : L"System.Base")
                       << L", value=" << (void*)reference->GetIntValue() << std::endl;
            PrintObjectFields((size_t*)reference->GetIntValue(), ref_klass);
          }
          break;

        case OBJ_ARY_PARM:
          if(reference->GetIndices()) {
            StackClass* klass = MemoryManager::GetClass((size_t*)reference->GetIntValue());
            if(klass) {
              size_t* instance = (size_t*)reference->GetIntValue();
              if(instance) {
                if(klass->GetName() == L"System.String") {
                  // length-aware read via the shared layout; arrives quoted
                  std::wcout << L"print: type=" << klass->GetName() << L", value=" << BytesToUnicode(DescribeObject(instance, klass)) << std::endl;
                }
                else if(klass->GetName() == L"System.IntRef") {
                  std::wcout << L"print: type=System.IntHolder, value=" << (long)instance[0] << std::endl;
                }
                else if(klass->GetName() == L"System.BoolRef") {
                  std::wcout << L"print: type=System.BoolHolder, value=" << (instance[0] ? L"true" : L"false") << std::endl;
                }
                else if(klass->GetName() == L"System.ByteRef") {
                  std::wcout << L"print: type=System.ByteHolder, value=" << (unsigned char)instance[0] << std::endl;
                }
                else if(klass->GetName() == L"System.CharRef") {
                  std::wcout << L"print: type=System.CharHolder, value=" << (wchar_t)instance[0] << std::endl;
                }
                else if(klass->GetName() == L"System.FloatRef") {
                  FLOAT_VALUE value = *((FLOAT_VALUE*)(&instance[0]));
                  std::wcout << L"print: type=System.FloatHolder, value=" << value << std::endl;
                }
                else {
                  std::wcout << L"print: type=" << klass->GetName() << L", value=" << (void*)reference->GetIntValue() << std::endl;
                }
              }
              else {
                std::wcout << L"print: type=System.Base, value=" << (void*)reference->GetIntValue() << std::endl;
              }
            }
            else {
              std::wcout << L"print: type=System.Base, value=" << (void*)reference->GetIntValue() << std::endl;
            }
          }
          else {
            std::wcout << L"print: type=System.Base[], value=" << (void*)reference->GetIntValue();
            if(reference->GetArrayDimension()) {
              std::wcout << L", dimension=" << reference->GetArrayDimension() << L", size=" << reference->GetArraySize();
            }
            std::wcout << std::endl;
          }
          break;

        case FUNC_PARM: {
          const size_t mthd_cls_id = reference->GetIntValue();
          if(mthd_cls_id > 0) {
            const long cls_id = (mthd_cls_id >> (16 * (1))) & 0xFFFF;
            const long mthd_id = (mthd_cls_id >> (16 * (0))) & 0xFFFF;
            StackClass* klass = cur_program->GetClass(cls_id);
            if(klass) {
              std::wcout << L"print: type=Function, class='" << klass->GetName() << L"', method='" << PrintMethod(klass->GetMethod(mthd_id)) << L"'" << std::endl;
            }
          }
          else {
            std::wcout << L"print: type=Function, class=<unknown>, method=<unknown>" << std::endl;
          }
        }
          break;
        }
      }
      else {
        std::wcout << L"program is not running." << std::endl;
        is_error = true;
      }
      break;

    case NIL_LIT_EXPR:
      std::wcout << L"print: type=Nil, value=Nil" << std::endl;
      break;

    case CHAR_LIT_EXPR:
      std::wcout << L"print: type=Char, value=" << (wchar_t)expression->GetIntValue() << L"(0x" << (void*)expression->GetIntValue() << L")" << std::endl;
      break;

    case INT_LIT_EXPR:
      std::wcout << L"print: type=Int, value=" << (INT64_VALUE)expression->GetIntValue() << L"(0x" << (void*)expression->GetIntValue() << L")" << std::endl;
      break;

    case FLOAT_LIT_EXPR:
      std::wcout << L"print: type=Float, value=" << expression->GetFloatValue() << std::endl;
      break;

    case BOOLEAN_LIT_EXPR:
      std::wcout << L"print: type=Bool, value=" << (expression->GetIntValue() ? "true" : "false" ) << std::endl;
      break;

    case AND_EXPR:
    case OR_EXPR:
    case EQL_EXPR:
    case NEQL_EXPR:
    case LES_EXPR:
    case GTR_EQL_EXPR:
    case LES_EQL_EXPR:
    case GTR_EXPR:
      std::wcout << L"print: type=Bool, value=" << (expression->GetIntValue() ? "true" : "false" ) << std::endl;
      break;

    case ADD_EXPR:
    case SUB_EXPR:
    case MUL_EXPR:
    case DIV_EXPR:
    case MOD_EXPR:
      if(expression->GetFloatEval()) {
        std::wcout << L"print: type=Float, value=" << expression->GetFloatValue() << std::endl;
      }
      else {
        std::wcout << L"print: type=Int, value=" << (INT64_VALUE)expression->GetIntValue() << L"(0x" << (void*)expression->GetIntValue() << L")" << std::endl;
      }
      break;

    case CHAR_STR_EXPR:
      std::wcout << L"print: type=System.String, value=\"" << static_cast<CharacterString*>(expression)->GetString()
                 << L"\"" << std::endl;
      break;
    }
  }
}

// Mirrors DapAdapter::ExpandObjectFields for the console: one line per instance
// field, using the same shared obj_layout formatter, so the CLI and the editor
// describe an object the same way.
void Runtime::Debugger::PrintObjectFields(size_t* instance, StackClass* klass)
{
  if(!instance || !klass || !klass->IsDebug()) {
    return;
  }

  const long count = klass->GetNumberInstanceDeclarations();
  if(count < 1) {
    return;
  }

  StackDclr** dclrs = klass->GetInstanceDeclarations();
  if(!dclrs) {
    return;
  }

  int mem_index = 0;
  for(long i = 0; i < count; ++i) {
    StackDclr* dclr = dclrs[i];
    if(!dclr) {
      continue;
    }

    // Declarations carry the qualified 'Class:field' name; only the leaf is
    // useful in a listing of one object's fields.
    const std::wstring full_name = dclr->name;
    const size_t sep = full_name.find_last_of(L':');
    const std::wstring name = (sep == std::wstring::npos) ? full_name : full_name.substr(sep + 1);

    if(!IsCompilerName(full_name)) {
      std::wcout << L"  " << C(CLR_GREEN) << name << C(CLR_RESET) << L" = "
                 << BytesToUnicode(FormatVariableValue(*dclr, instance, mem_index)) << std::endl;
    }

    mem_index++;
    // A function reference occupies two slots; miscounting here would shift
    // every field after it.
    if(dclr->type == FUNC_PARM) {
      mem_index++;
    }
  }
}

void Runtime::Debugger::EvaluateExpression(Expression* expression) {
  switch(expression->GetExpressionType()) {
  case REF_EXPR:
    if(interpreter) {
      Reference* reference = static_cast<Reference*>(expression);
      // what an earlier operand left behind must not say what this one is
      ref_mem = nullptr;
      ref_klass = nullptr;
      EvaluateReference(reference, LOCL);
      // 'a->b' is worth what its last part is. The first part kept the address of 'a', so 'a->b > 5' in a
      // condition and 'a->b + 1' in a print worked on that.
      Reference* head = static_cast<Reference*>(expression);
      Reference* last = LastReference(head);
      if(!is_error && last != head) {
        if(last->GetFloatEval()) {
          head->SetFloatValue(last->GetFloatValue());
        }
        else {
          head->SetIntValue(last->GetIntValue());
        }
      }
    }
    break;

  case NIL_LIT_EXPR:
    expression->SetIntValue(0);
    break;

  case CHAR_LIT_EXPR:
    expression->SetIntValue(static_cast<CharacterLiteral*>(expression)->GetValue());
    break;

  case INT_LIT_EXPR:
    expression->SetIntValue(static_cast<IntegerLiteral*>(expression)->GetValue());
    break;

  case FLOAT_LIT_EXPR:
    expression->SetFloatValue(static_cast<FloatLiteral*>(expression)->GetValue());
    break;

  case BOOLEAN_LIT_EXPR:
    // Was a FloatLiteral cast on a BooleanLiteral, writing a float. Unreachable
    // while nothing produced the node; a live type confusion the moment the
    // parser started making them.
    expression->SetIntValue(static_cast<BooleanLiteral*>(expression)->GetValue() ? 1 : 0);
    break;

  case AND_EXPR:
  case OR_EXPR:
  case EQL_EXPR:
  case NEQL_EXPR:
  case LES_EXPR:
  case GTR_EQL_EXPR:
  case LES_EQL_EXPR:
  case GTR_EXPR:
  case ADD_EXPR:
  case SUB_EXPR:
  case MUL_EXPR:
  case DIV_EXPR:
  case MOD_EXPR:
    EvaluateCalculation(static_cast<CalculatedExpression*>(expression));
    break;

  case CHAR_STR_EXPR:
    // Nothing numeric to compute -- the text is on the node. It is no longer a
    // silent no-op: 'print' renders it and the comparisons below read it.
    break;
  }
}

// The last name of 'a->b->c', which is the one a value belongs to.
Reference* Runtime::Debugger::LastReference(Reference* reference)
{
  while(reference->GetReference()) {
    reference = reference->GetReference();
  }
  return reference;
}

// The type of the value a reference evaluated to: that of the last name in it, or of an element when that name is
// indexed. False when it names no value.
bool Runtime::Debugger::ReferenceType(Reference* reference, ParamType& type)
{
  reference = LastReference(reference);
  type = reference->GetDeclaration().type;
  if(reference->GetIndices()) {
    switch(type) {
    case BYTE_ARY_PARM:
    case INT_ARY_PARM:
      type = INT_PARM;
      break;

    case CHAR_ARY_PARM:
      type = CHAR_PARM;
      break;

    case FLOAT_ARY_PARM:
      type = FLOAT_PARM;
      break;

    case OBJ_ARY_PARM:
      type = OBJ_PARM;
      break;

    default:
      return false;
    }
  }
  return true;
}

// Returns the text an expression stands for, if it stands for one: a literal
// directly, or a System.String instance read out of the heap. This is what lets
// a breakpoint condition compare against a string, which was impossible while
// CHAR_STR_EXPR evaluated to nothing.
bool Runtime::Debugger::StringTextOf(Expression* expression, std::wstring &out)
{
  if(!expression) {
    return false;
  }

  if(expression->GetExpressionType() == CHAR_STR_EXPR) {
    out = static_cast<CharacterString*>(expression)->GetString();
    return true;
  }

  // Only an object has a class to ask for: the class the evaluator met last can be that of an earlier operand,
  // and an Int read as a String is a wild pointer.
  ParamType type;
  if(expression->GetExpressionType() == REF_EXPR && ReferenceType(static_cast<Reference*>(expression), type) && type == OBJ_PARM) {
    size_t* instance = (size_t*)expression->GetIntValue();
    if(!instance) {
      return false;
    }
    StackClass* klass = MemoryManager::GetClass(instance);
    if(!klass || klass->GetName() != L"System.String") {
      return false;
    }

    // Same layout rule DescribeObject documents: the Char[] is a capacity
    // buffer, so the text length comes from the String's @pos, not the array.
    size_t* char_array = (size_t*)instance[0];
    if(!char_array) {
      out.clear();
      return true;
    }

    const size_t capacity = char_array[2];
    size_t len = instance[2];
    if(len > capacity) {
      len = capacity;
    }
    out.assign((const wchar_t*)(char_array + 3), len);
    return true;
  }

  return false;
}

// An evaluation error: the console prints it, DAP's evaluate answers with it.
void Runtime::Debugger::EvalError(const std::wstring& msg)
{
  if(!quiet_errors) {
    std::wcout << msg << std::endl;
  }
  eval_error_message = msg;
  is_error = true;
}

void Runtime::Debugger::EvaluateCalculation(CalculatedExpression* expression) {
  EvaluateExpression(expression->GetLeft());
  EvaluateExpression(expression->GetRight());

  Expression* left = expression->GetLeft();
  Expression* right = expression->GetRight();

  const ExpressionType op = expression->GetExpressionType();
  // against Nil the reference is compared, whatever it refers to
  const bool with_nil = left->GetExpressionType() == NIL_LIT_EXPR || right->GetExpressionType() == NIL_LIT_EXPR;
  if((op == EQL_EXPR || op == NEQL_EXPR) && !with_nil) {
    std::wstring left_text, right_text;
    const bool left_is_str = StringTextOf(left, left_text);
    const bool right_is_str = StringTextOf(right, right_text);
    if(left_is_str || right_is_str) {
      if(!left_is_str || !right_is_str) {
        EvalError(L"cannot compare a string with a non-string.");
        return;
      }
      const bool equal = (left_text == right_text);
      expression->SetIntValue((op == EQL_EXPR) == equal ? 1 : 0);
      return;
    }
  }

  // 'and', 'or' and the comparisons answer true or false, and that is an Int whatever was compared. They wrote
  // the answer to the float slot when an operand was a Float, where the Int that print, a condition and an
  // evaluate read was 0: 'x > 1.0' was false at every value of x.
  switch(expression->GetExpressionType()) {
  case AND_EXPR:
  case OR_EXPR:
  case EQL_EXPR:
  case NEQL_EXPR:
  case LES_EXPR:
  case GTR_EQL_EXPR:
  case LES_EQL_EXPR:
  case GTR_EXPR: {
    const bool as_float = left->GetFloatEval() || right->GetFloatEval();
    const double left_float = left->GetFloatEval() ? left->GetFloatValue() : (double)(INT64_VALUE)left->GetIntValue();
    const double right_float = right->GetFloatEval() ? right->GetFloatValue() : (double)(INT64_VALUE)right->GetIntValue();
    const INT64_VALUE left_int = (INT64_VALUE)left->GetIntValue();
    const INT64_VALUE right_int = (INT64_VALUE)right->GetIntValue();

    bool answer = false;
    switch(expression->GetExpressionType()) {
    case AND_EXPR:
      answer = as_float ? (left_float != 0.0 && right_float != 0.0) : (left_int != 0 && right_int != 0);
      break;
    case OR_EXPR:
      answer = as_float ? (left_float != 0.0 || right_float != 0.0) : (left_int != 0 || right_int != 0);
      break;
    case EQL_EXPR:
      answer = as_float ? left_float == right_float : left_int == right_int;
      break;
    case NEQL_EXPR:
      answer = as_float ? left_float != right_float : left_int != right_int;
      break;
    case LES_EXPR:
      answer = as_float ? left_float < right_float : left_int < right_int;
      break;
    case GTR_EQL_EXPR:
      answer = as_float ? left_float >= right_float : left_int >= right_int;
      break;
    case LES_EQL_EXPR:
      answer = as_float ? left_float <= right_float : left_int <= right_int;
      break;
    default:
      answer = as_float ? left_float > right_float : left_int > right_int;
      break;
    }
    expression->SetIntValue(answer ? 1 : 0);
    break;
  }

  case ADD_EXPR:
  case SUB_EXPR:
  case MUL_EXPR:
  case DIV_EXPR: {
    // An Int is signed: read as the unsigned slot it is kept in, '-6 / 2' was 9223372036854775805 and '-1 + 0.5'
    // was 1.84e+19. The integer sums wrap, as the program's own do.
    const bool as_float = left->GetFloatEval() || right->GetFloatEval();
    const double left_float = left->GetFloatEval() ? left->GetFloatValue() : (double)(INT64_VALUE)left->GetIntValue();
    const double right_float = right->GetFloatEval() ? right->GetFloatValue() : (double)(INT64_VALUE)right->GetIntValue();
    if(op == ADD_EXPR) {
      if(as_float) {
        expression->SetFloatValue(left_float + right_float);
      }
      else {
        expression->SetIntValue(left->GetIntValue() + right->GetIntValue());
      }
    }
    else if(op == SUB_EXPR) {
      if(as_float) {
        expression->SetFloatValue(left_float - right_float);
      }
      else {
        expression->SetIntValue(left->GetIntValue() - right->GetIntValue());
      }
    }
    else if(op == MUL_EXPR) {
      if(as_float) {
        expression->SetFloatValue(left_float * right_float);
      }
      else {
        expression->SetIntValue(left->GetIntValue() * right->GetIntValue());
      }
    }
    // Float division by zero is IEEE infinity, which is an answer rather than a crash
    else if(as_float) {
      expression->SetFloatValue(left_float / right_float);
    }
    // Integer division by zero used to fault the debugger process itself, which
    // takes the debuggee down with it.
    else if(!right->GetIntValue()) {
      EvalError(L"division by zero.");
    }
    // so does the smallest Int divided by -1; the negation wraps to itself
    else if((INT64_VALUE)right->GetIntValue() == -1) {
      expression->SetIntValue((size_t)0 - left->GetIntValue());
    }
    else {
      expression->SetIntValue((size_t)((INT64_VALUE)left->GetIntValue() / (INT64_VALUE)right->GetIntValue()));
    }
    break;
  }

  case MOD_EXPR:
    // What has to be excluded is a float operand and a zero divisor
    if(left->GetFloatEval() || right->GetFloatEval()) {
      EvalError(L"modulus operation requires integer values.");
    }
    else if(!right->GetIntValue()) {
      EvalError(L"modulus by zero.");
    }
    else if((INT64_VALUE)right->GetIntValue() == -1) {
      expression->SetIntValue(0);
    }
    else {
      expression->SetIntValue((size_t)((INT64_VALUE)left->GetIntValue() % (INT64_VALUE)right->GetIntValue()));
    }
    break;

  default:
    break;
  }
}

void Runtime::Debugger::EvaluateReference(Reference* &reference, MemoryContext context) {
  // a name the compiler wrote is not one the program has
  if(!reference->IsSelf() && IsCompilerName(reference->GetVariableName())) {
    EvalError(L"unknown variable (or no debug information available).");
    return;
  }

  // evaluate against the frame currently selected for inspection (frame/up/down)
  StackFrame* eframe = eval_frame ? eval_frame : cur_frame;
  StackMethod* method = eframe->method;
  //
  // instance reference
  //
  if(context != LOCL) {
    if(ref_mem && ref_klass) {
      // check reference name
      bool found;
      StackDclr dclr_value;
      if(context == INST) {
        found = ref_klass->GetInstanceDeclaration(reference->GetVariableName(), dclr_value);
      }
      else {
        found = ref_klass->GetClassDeclaration(reference->GetVariableName(), dclr_value);
      }

      // set reference
      if(found) {
        reference->SetDeclaration(dclr_value);
        if(!CheckReferenceShape(reference)) {
          return;
        }
        switch(dclr_value.type) {
        case CHAR_PARM:
        case INT_PARM:
          reference->SetIntValue(ref_mem[dclr_value.id]);
          ref_slot = &ref_mem[dclr_value.id];
          ref_slot_type = dclr_value.type;
          break;

        case FUNC_PARM:
          reference->SetIntValue((long)ref_mem[dclr_value.id]);
          reference->SetIntValue2(ref_mem[dclr_value.id]);
          break;

        case FLOAT_PARM: {
          FLOAT_VALUE value;
          memcpy(&value, &ref_mem[dclr_value.id], sizeof(FLOAT_VALUE));
          reference->SetFloatValue(value);
          ref_slot = &ref_mem[dclr_value.id];
          ref_slot_type = dclr_value.type;
        }
          break;

        case OBJ_PARM:
          EvaluateInstanceReference(reference, dclr_value.id);
          break;

        case BYTE_ARY_PARM:
          EvaluateArrayReference(reference, dclr_value.id);
          break;

        case CHAR_ARY_PARM:
          EvaluateArrayReference(reference, dclr_value.id);
          break;

        case INT_ARY_PARM:
          EvaluateArrayReference(reference, dclr_value.id);
          break;

        case OBJ_ARY_PARM:
          EvaluateArrayReference(reference, dclr_value.id);
          break;

        case FLOAT_ARY_PARM:
          EvaluateArrayReference(reference, dclr_value.id);
          break;
        }
      }
      else {
        EvalError(L"unknown variable (or no debug information available).");
      }
    }
    else {
      EvalError(L"unable to find reference.");
    }
  }
  //
  // method reference
  //
  else {
    ref_mem = eframe->mem;
    if(ref_mem) {
      StackDclr dclr_value;

      // process explicit '@self' reference
      if(reference->IsSelf()) {
        dclr_value.name = L"@self";
        dclr_value.type = OBJ_PARM;
        reference->SetDeclaration(dclr_value);
        EvaluateInstanceReference(reference, 0);
      }
      // process method reference
      else {
        // check reference name locally
        int offset = 1;
        MemoryContext context = LOCL;
        bool found = method->GetDeclaration(reference->GetVariableName(), dclr_value);
        if(!found) {
          // check reference name at instance and class levels
          found = method->GetClass()->GetDeclaration(reference->GetVariableName(), dclr_value, context);
          offset = 0;
        }
        reference->SetDeclaration(dclr_value);

        if(found) {
          if(context == LOCL && method->HasAndOr()) {
            dclr_value.id++;
          }
          else if(context == INST) {
            ref_mem = (size_t*)eframe->mem[0];
          }
          else if(context == CLS) {
            ref_mem = eframe->method->GetClass()->GetClassMemory();
          }
          // a function has no object of its own to read an instance variable from
          if(!ref_mem || (context == INST && !MemoryManager::GetClass(ref_mem))) {
            EvalError(L"unknown variable: an instance variable needs an instance method.");
            return;
          }
          if(!CheckReferenceShape(reference)) {
            return;
          }

          switch(dclr_value.type) {
          case CHAR_PARM:
          case INT_PARM:
            reference->SetIntValue(ref_mem[dclr_value.id + offset]);
            // capture slot for 'set'
            ref_slot = &ref_mem[dclr_value.id + offset];
            ref_slot_type = dclr_value.type;
            break;

          case FUNC_PARM:
            reference->SetIntValue((long)ref_mem[dclr_value.id + offset]);
            reference->SetIntValue2(ref_mem[dclr_value.id + 2]);
            break;

          case FLOAT_PARM: {
            FLOAT_VALUE value;
            memcpy(&value, &ref_mem[dclr_value.id + offset], sizeof(FLOAT_VALUE));
            reference->SetFloatValue(value);
            // capture slot for 'set'
            ref_slot = &ref_mem[dclr_value.id + offset];
            ref_slot_type = dclr_value.type;
          }
            break;

          case OBJ_PARM:
            EvaluateInstanceReference(reference, dclr_value.id + offset);
            break;

          case BYTE_ARY_PARM:
            EvaluateArrayReference(reference, dclr_value.id + offset);
            break;

          case CHAR_ARY_PARM:
            EvaluateArrayReference(reference, dclr_value.id + offset);
            break;

          case INT_ARY_PARM:
            EvaluateArrayReference(reference, dclr_value.id + offset);
            break;

          case OBJ_ARY_PARM:
            EvaluateArrayReference(reference, dclr_value.id + offset);
            break;

          case FLOAT_ARY_PARM:
            EvaluateArrayReference(reference, dclr_value.id + offset);
            break;
          }
        }
        else {
          // class for class reference
          StackClass* klass = cur_program->GetClass(reference->GetVariableName());
          if(klass) {
            dclr_value.name = klass->GetName();
            dclr_value.type = OBJ_PARM;
            reference->SetDeclaration(dclr_value);
            EvaluateClassReference(reference, klass, 0);
          }
          else {
            // process implicit '@self' reference
            Reference* next_reference = TreeFactory::Instance()->MakeReference();
            next_reference->SetReference(reference);
            reference = next_reference;
            // set declaration
            dclr_value.name = L"@self";
            dclr_value.type = OBJ_PARM;
            reference->SetDeclaration(dclr_value);
            EvaluateInstanceReference(reference, 0);
          }
        }
      }
    }
    else {
      EvalError(L"unable to de-reference empty frame.");
    }
  }
}

void Runtime::Debugger::EvaluateInstanceReference(Reference* reference, int index) {
  if(ref_mem) {
    reference->SetIntValue(ref_mem[index]);
    // an object is not a slot a number can be stored in
    ref_slot = nullptr;
    ref_mem =(size_t*)ref_mem[index];
    ref_klass = MemoryManager::GetClass(ref_mem);
    if(reference->GetReference()) {
      Reference* next_reference = reference->GetReference();
      EvaluateReference(next_reference, INST);
    }
  }
  else {
    EvalError(L"current object reference is Nil");
  }
}

void Runtime::Debugger::EvaluateClassReference(Reference* reference, StackClass* klass, [[maybe_unused]] int index) {
  size_t* cls_mem = klass->GetClassMemory();
  reference->SetIntValue((size_t)cls_mem);
  ref_mem = cls_mem;
  ref_klass = klass;
  if(reference->GetReference()) {
    Reference* next_reference = reference->GetReference();
    EvaluateReference(next_reference, CLS);
  }
}

// Whether what follows a name fits what the name is: only an array is indexed, and only an object, or an element of
// an object array, has members. Both used to be passed over, and the value shown was that of another expression.
bool Runtime::Debugger::CheckReferenceShape(Reference* reference)
{
  const ParamType type = reference->GetDeclaration().type;
  const bool is_array = type == BYTE_ARY_PARM || type == CHAR_ARY_PARM || type == INT_ARY_PARM ||
                        type == FLOAT_ARY_PARM || type == OBJ_ARY_PARM;
  if(reference->GetIndices() && !is_array) {
    EvalError(type == OBJ_PARM ? L"only an array can be indexed." : L"cannot reference scalar variable");
    return false;
  }
  if(reference->GetReference() && type != OBJ_PARM && !(type == OBJ_ARY_PARM && reference->GetIndices())) {
    EvalError(L"'" + reference->GetVariableName() + L"' is not an object and has no members.");
    return false;
  }
  return true;
}

// An array, or one element of it. Every element type takes this path: the header (the element count, the number of
// dimensions, the size of each) is the same, and only the width of an element differs. A Float is one slot, as an
// Int is; it was read as two, so 'f[1]' was f[2] and the second half of an array was read past its end.
void Runtime::Debugger::EvaluateArrayReference(Reference* reference, int index) {
  size_t* array = (size_t*)ref_mem[index];
  if(!array) {
    EvalError(L"current array value is Nil");
    return;
  }

  const INT64_VALUE max = (INT64_VALUE)array[0];
  const INT64_VALUE dim = (INT64_VALUE)array[1];
  ExpressionList* indices = reference->GetIndices();
  if(!indices) {
    // the address of the array
    reference->SetArrayDimension((int)dim);
    reference->SetArraySize((int)max);
    reference->SetIntValue((size_t)array);
    ref_slot = nullptr;
    return;
  }

  // An index is an expression of its own, and evaluating it moves what the evaluator is looking at
  std::vector<Expression*> expressions = indices->GetExpressions();
  std::vector<INT64_VALUE> values;
  for(size_t i = 0; i < expressions.size(); i++) {
    EvaluateExpression(expressions[i]);
    if(is_error) {
      return;
    }
    if(expressions[i]->GetFloatEval()) {
      EvalError(L"an array index must be an Int.");
      return;
    }
    values.push_back((INT64_VALUE)expressions[i]->GetIntValue());
  }
  ref_slot = nullptr;
  if(dim < 1 || (INT64_VALUE)values.size() != dim) {
    EvalError(L"array dimension mismatch.");
    return;
  }

  // unsigned, so that an absurd index wraps instead of overflowing; the bounds are checked on the result
  size_t* sizes = array + 2;
  INT64_VALUE j = dim - 1;
  uint64_t element = (uint64_t)values[j--];
  for(INT64_VALUE i = 1; i < dim; ++i) {
    element *= (uint64_t)sizes[i];
    element += (uint64_t)values[j--];
  }
  if(max < 0 || element >= (uint64_t)max) {
    EvalError(L"array index out of bounds.");
    return;
  }

  size_t* data = sizes + dim;
  switch(reference->GetDeclaration().type) {
  case BYTE_ARY_PARM:
    reference->SetIntValue(((char*)data)[element]);
    break;

  case CHAR_ARY_PARM:
    reference->SetIntValue(((wchar_t*)data)[element]);
    break;

  case FLOAT_ARY_PARM: {
    FLOAT_VALUE value;
    memcpy(&value, &data[element], sizeof(FLOAT_VALUE));
    reference->SetFloatValue(value);
    ref_slot = &data[element];
    ref_slot_type = FLOAT_PARM;
  }
    break;

  case OBJ_ARY_PARM:
    reference->SetIntValue(data[element]);
    // on into the object: 'points[1]->@x'
    if(reference->GetReference()) {
      ref_mem = (size_t*)data[element];
      ref_klass = MemoryManager::GetClass(ref_mem);
      Reference* next_reference = reference->GetReference();
      EvaluateReference(next_reference, INST);
    }
    break;

  default:
    reference->SetIntValue(data[element]);
    ref_slot = &data[element];
    ref_slot_type = INT_PARM;
    break;
  }
}

std::wstring Runtime::Debugger::ShownMethodName(const std::wstring& long_name)
{
  std::wstring name = long_name;
  // The function of a lambda is the user's code under a name of the compiler's ('#{L0}#'): say what it is
  const size_t lambda = name.find(L"#{L");
  const size_t lambda_end = lambda == std::wstring::npos ? lambda : name.find(L"}#", lambda);
  if(lambda_end != std::wstring::npos) {
    name = name.substr(0, lambda) + L"{lambda " + name.substr(lambda + 3, lambda_end - lambda - 3) + L"}" + name.substr(lambda_end + 2);
  }
  return name;
}

std::wstring Runtime::Debugger::PrintMethod(StackMethod* method)
{
  std::wstring name = ShownMethodName(method->GetName());
  // A model's function takes the trace of its run first, a parameter the compiler added: the user's are shown
  StackDclr** dclrs = method->GetDeclarations();
  if(dclrs && method->GetNumberDeclarations() > 0 && dclrs[0] && IsCompilerName(dclrs[0]->name)) {
    const std::wstring trace = L":o.System.AI.ProbTrace,";
    const size_t found = name.find(trace);
    if(found != std::wstring::npos) {
      return MethodFormatter::Format(name.substr(0, found + 1) + name.substr(found + trace.size()));
    }
  }
  return MethodFormatter::Format(std::move(name));
}

bool Runtime::Debugger::FileExists(const std::wstring&file_name, [[maybe_unused]] bool is_exe /*= false*/)
{
  const std::string name = UnicodeToBytes(file_name);
  const std::string ending = ".obl";
  if(ending.size() > name.size() && !equal(ending.rbegin(), ending.rend(), name.rbegin())) {
    return false;
  }

  std::ifstream touch(ToFsPath(file_name).c_str(), std::ios::binary);
  if(touch.is_open()) {
    touch.close();
    return true;
  }

  return false;
}

bool Runtime::Debugger::DirectoryExists(const std::wstring& wdir_name)
{
#ifdef _WIN32
  HANDLE file = CreateFileW(wdir_name.c_str(), GENERIC_READ,
                           FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS, nullptr);

  if(file == INVALID_HANDLE_VALUE) {
    return false;
  }
  CloseHandle(file);

  return true;
#else
  const std::string dir_name = UnicodeToBytes(wdir_name);
  DIR* dir = opendir(dir_name.c_str());
  if(dir) {
    closedir(dir);
    return true;
  }

  return false;
#endif
}

bool Runtime::Debugger::DeleteBreak(int line_num, const std::wstring& file_name)
{
  std::lock_guard<std::recursive_mutex> guard(state_lock);
  UserBreak* user_break = FindBreak(line_num, file_name);
  if(user_break) {
    breaks.remove(user_break);
    // remove() unlinks; it does not free. Every 'delete' leaked one UserBreak.
    delete user_break;
    SyncBreakWork();
    return true;
  }

  return false;
}

Runtime::UserBreak* Runtime::Debugger::FindBreak(int line_num)
{
  return FindBreak(line_num, cur_file_name);
}

Runtime::UserBreak* Runtime::Debugger::FindBreak(int line_num, const std::wstring& file_name, const std::wstring& class_name)
{
  std::lock_guard<std::recursive_mutex> guard(state_lock);
  for(std::list<UserBreak*>::iterator iter = breaks.begin(); iter != breaks.end(); iter++) {
    UserBreak* user_break = (*iter);
    if(user_break->line_num == line_num && BreakMatches(user_break, file_name, class_name)) {
      return *iter;
    }
  }

  return nullptr;
}

bool Runtime::Debugger::BreakMatches(const UserBreak* user_break, const std::wstring& file_name, const std::wstring& class_name)
{
  // the base name of the instruction's file, for the comparisons that use it
  std::wstring instr_basename = file_name;
  const size_t sep = file_name.find_last_of(L"/\\");
  if(sep != std::wstring::npos) {
    instr_basename = file_name.substr(sep + 1);
  }

  // A DAP breakpoint set on a file that exists here belongs to that file. The
  // compiled program records base names only, so the base name has to agree,
  // and when more than one known file has it the class the instruction belongs
  // to says which one it was written in. Matching on the base name alone made a
  // breakpoint in src/b/util.obs stop the program in src/a/util.obs too. When
  // the file cannot be told from another, the base name is all there is.
  if(!user_break->full_path.empty()) {
    if(user_break->file_name != instr_basename) {
      return false;
    }
    const std::wstring resolved = ResolveClassSource(file_name, class_name);
    return resolved.empty() || PathKey(resolved) == user_break->full_path;
  }

  const std::wstring base_file_name = base_path_param + user_break->file_name;
  return user_break->file_name == file_name || base_file_name == file_name || user_break->file_name == instr_basename;
}

bool Runtime::Debugger::AddBreak(int line_num, const std::wstring& file_name, Expression* condition, bool temporary, const std::wstring& log_message)
{
  return AddBreakEntry(line_num, file_name, L"", condition, temporary, log_message, 0) != nullptr;
}

Runtime::UserBreak* Runtime::Debugger::AddBreakEntry(int line_num, const std::wstring& file_name, const std::wstring& path_key,
                                                      Expression* condition, bool temporary, const std::wstring& log_message, int preferred_id,
                                                      bool is_function)
{
  std::lock_guard<std::recursive_mutex> guard(state_lock);
  if(line_num <= 0) {
    return nullptr;
  }

  // one breakpoint per place: the same file's key for a DAP one, the same file
  // by name (or resolved to the same path) for any other. A function breakpoint
  // is of a set of its own, which setBreakpoints does not replace, so it stands
  // beside a line's.
  if(is_function) {
    for(std::list<UserBreak*>::iterator iter = breaks.begin(); iter != breaks.end(); ++iter) {
      if((*iter)->is_function && (*iter)->line_num == line_num && (*iter)->file_name == file_name) {
        return nullptr;
      }
    }
  }
  else if(!path_key.empty()) {
    for(std::list<UserBreak*>::iterator iter = breaks.begin(); iter != breaks.end(); ++iter) {
      if((*iter)->line_num == line_num && (*iter)->full_path == path_key) {
        return nullptr;
      }
    }
  }
  else if(FindBreak(line_num, file_name)) {
    return nullptr;
  }

  // ids are never reused: a client keys its breakpoints on them
  int id = preferred_id;
  for(std::list<UserBreak*>::iterator iter = breaks.begin(); id > 0 && iter != breaks.end(); ++iter) {
    if((*iter)->id == id) {
      id = 0;
    }
  }
  if(id <= 0) {
    id = next_break_id++;
  }

  UserBreak* user_break = new UserBreak;
  user_break->id = id;
  user_break->line_num = line_num;
  user_break->file_name = file_name;
  user_break->full_path = path_key;
  user_break->is_function = is_function;
  user_break->condition = condition;
  user_break->enabled = true;
  user_break->temporary = temporary;
  user_break->ignore_count = 0;
  user_break->last_line = -1;
  user_break->last_pos = -1;
  user_break->log_message = log_message;
  breaks.push_back(user_break);
  SyncBreakWork();
  return user_break;
}

int Runtime::Debugger::AddSourceBreak(int line_num, const std::wstring& display_name, const std::wstring& path_key,
                                      Expression* condition, const std::wstring& log_message, int hit_count, int preferred_id)
{
  std::lock_guard<std::recursive_mutex> guard(state_lock);
  UserBreak* user_break = AddBreakEntry(line_num, display_name, path_key, condition, false, log_message, preferred_id);
  if(!user_break) {
    return 0;
  }

  // DAP's hitCondition, as a count, is the engine's ignore count plus one
  if(hit_count > 1) {
    user_break->ignore_count = hit_count - 1;
  }
  return user_break->id;
}

std::map<int, int> Runtime::Debugger::ClearSourceBreaks(const std::wstring& path_key, const std::wstring& file_name)
{
  std::lock_guard<std::recursive_mutex> guard(state_lock);
  std::map<int, int> removed;
  std::list<UserBreak*>::iterator iter = breaks.begin();
  while(iter != breaks.end()) {
    const UserBreak* user_break = *iter;
    const bool ours = !path_key.empty() ? user_break->full_path == path_key
                                         : (user_break->full_path.empty() && !user_break->is_function && user_break->file_name == file_name);
    if(ours) {
      removed[user_break->line_num] = user_break->id;
      delete *iter;
      iter = breaks.erase(iter);
    }
    else {
      ++iter;
    }
  }
  SyncBreakWork();
  return removed;
}

void Runtime::Debugger::RequestPause()
{
  pause_requested = true;
  SetWork(WORK_PAUSE, true);
}

// The program is ending the process it shares with the debugger (an error, or
// Runtime->Exit). For an editor that is the end of the program, not of the session.
static Runtime::DapAdapter* exit_hook_adapter = nullptr;

static void ProgramExitHook(int status)
{
  if(exit_hook_adapter) {
    exit_hook_adapter->OnProgramExit(status);
  }
}

void Runtime::Debugger::SetExitHook(DapAdapter* adapter)
{
  exit_hook_adapter = adapter;
  program_exit_hook = adapter ? ProgramExitHook : nullptr;
}

void Runtime::Debugger::RequestHaltAll()
{
  // a session can end before its program has run
  Runtime::StackInterpreter::InitializeThreadsLock();
  Runtime::StackInterpreter::HaltAllExcept(nullptr);
}

void Runtime::Debugger::CancelPause()
{
  pause_requested = false;
  SetWork(WORK_PAUSE, false);
}

// ---- paths ---------------------------------------------------------------

// forward declarations for file-scope helpers defined further below
static StackProgram* DbgProgram(StackProgram* cur_program, Loader* loader);
static StackFrame* DbgFrameAt(long pos, StackFrame* top, StackFrame** call_stack, long top_pos);
static std::wstring DbgBaseName(const std::wstring& f);

// whether 'path' names a file (not a directory) that can be looked at
static bool DbgIsFile(const std::wstring& path)
{
#ifdef _WIN32
  const DWORD attributes = GetFileAttributesW(path.c_str());
  return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
#else
  struct stat info;
  return stat(UnicodeToBytes(path).c_str(), &info) == 0 && S_ISREG(info.st_mode);
#endif
}

static bool DbgIsAbsolute(const std::wstring& path)
{
  return !path.empty() && (path[0] == L'/' || path[0] == L'\\' || (path.size() > 1 && path[1] == L':'));
}

std::wstring Runtime::Debugger::NormalizePath(const std::wstring& path)
{
  if(path.empty()) {
    return L"";
  }

  // a relative name is the source directory's before it is the working directory's
  std::wstring candidate = path;
  if(!DbgIsAbsolute(path) && DbgIsFile(base_path_param + path)) {
    candidate = base_path_param + path;
  }
  if(!DbgIsFile(candidate)) {
    return L"";
  }

#ifdef _WIN32
  wchar_t full[_MAX_PATH];
  if(_wfullpath(full, candidate.c_str(), _MAX_PATH)) {
    return full;
  }
#else
  char resolved[PATH_MAX];
  if(realpath(UnicodeToBytes(candidate).c_str(), resolved)) {
    return BytesToUnicode(std::string(resolved));
  }
#endif
  return candidate;
}

std::wstring Runtime::Debugger::PathKey(const std::wstring& normalized_path)
{
  std::wstring key = normalized_path;
#ifdef _WIN32
  // the file system ignores case, and a client may spell the drive in either
  for(wchar_t& ch : key) {
    if(ch == L'/') {
      ch = L'\\';
    }
    else {
      ch = (wchar_t)towlower(ch);
    }
  }
#endif
  return key;
}

// The identifiers that follow the declaring keywords in an Objeck source: the
// classes (and interfaces, enums, constants) the file defines. A tolerant scan,
// not a parse -- it skips comments and string literals and nothing else.
static std::set<std::wstring> DbgScanDeclaredClasses(const std::wstring& path)
{
  std::set<std::wstring> classes;
  std::string text;
  if(ReadWholeFile(path, text)) {
    return classes;
  }

  const size_t size = text.size();
  bool declares = false;      // the previous word was a declaring keyword
  size_t i = 0;
  while(i < size) {
    const char ch = text[i];
    if(ch == '#') {
      if(i + 1 < size && text[i + 1] == '~') {
        const size_t end = text.find("~#", i + 2);
        i = (end == std::string::npos) ? size : end + 2;
      }
      else {
        while(i < size && text[i] != '\n') {
          i++;
        }
      }
    }
    else if(ch == '"' || ch == '\'') {
      i++;
      while(i < size && text[i] != ch) {
        i += (text[i] == '\\' && i + 1 < size) ? 2 : 1;
      }
      i++;
      declares = false;
    }
    else if(isalpha((unsigned char)ch) || ch == '_') {
      const size_t start = i;
      while(i < size && (isalnum((unsigned char)text[i]) || text[i] == '_')) {
        i++;
      }
      const std::string word = text.substr(start, i - start);
      if(declares) {
        classes.insert(std::wstring(word.begin(), word.end()));
        declares = false;
      }
      else {
        declares = (word == "class" || word == "interface" || word == "enum" || word == "consts");
      }
    }
    else {
      if(!isspace((unsigned char)ch)) {
        declares = false;
      }
      i++;
    }
  }

  return classes;
}

// "Collection.Vector|Int,|" -> "Vector": the name a source file declares
static std::wstring DbgClassLeaf(const std::wstring& class_name)
{
  std::wstring name = class_name.substr(0, class_name.find_first_of(L"<|"));
  const size_t dot = name.find_last_of(L'.');
  return dot == std::wstring::npos ? name : name.substr(dot + 1);
}

const std::set<std::wstring>& Runtime::Debugger::DeclaredClasses(const std::wstring& full_path)
{
  std::lock_guard<std::recursive_mutex> guard(state_lock);
  std::unordered_map<std::wstring, std::set<std::wstring>>::iterator found = declared_classes.find(full_path);
  if(found == declared_classes.end()) {
    found = declared_classes.emplace(full_path, DbgScanDeclaredClasses(full_path)).first;
  }
  return found->second;
}

void Runtime::Debugger::NoteSourcePath(const std::wstring& normalized_path)
{
  if(normalized_path.empty()) {
    return;
  }

  std::lock_guard<std::recursive_mutex> guard(state_lock);
  const std::wstring base = DbgBaseName(normalized_path);
  std::vector<std::wstring>& known = known_sources[base];
  const bool first_of_its_name = known.empty();

  auto add = [&known](const std::wstring& path) {
    for(const std::wstring& have : known) {
      if(PathKey(have) == PathKey(path)) {
        return;
      }
    }
    known.push_back(path);
  };
  add(normalized_path);

  // a file system path as the wide string the rest of the debugger uses
  auto from_fs = [](const std::filesystem::path& path) {
#ifdef _WIN32
    return path.wstring();
#else
    return BytesToUnicode(path.string());
#endif
  };

  // The first time a name is seen, look for others of the name under the source
  // directory -- a file the client has not set a breakpoint in is still a file
  // the program may have been built from. Bounded: this runs on a request thread.
  if(first_of_its_name && !base_path_param.empty()) {
    std::error_code ec;
    std::filesystem::recursive_directory_iterator walk(ToFsPath(base_path_param),
                                                       std::filesystem::directory_options::skip_permission_denied, ec);
    size_t visited = 0;
    for(; !ec && walk != std::filesystem::recursive_directory_iterator() && visited < 20000; walk.increment(ec)) {
      visited++;
      if(walk.depth() > 8) {
        walk.disable_recursion_pending();
        continue;
      }
      if(PathKey(from_fs(walk->path().filename())) == PathKey(base)) {
        std::error_code regular_ec;
        if(walk->is_regular_file(regular_ec)) {
          const std::wstring other = NormalizePath(from_fs(walk->path()));
          if(!other.empty()) {
            add(other);
          }
        }
      }
    }
  }

  // what is known about the name changed, so what was worked out from it did too
  resolved_files.clear();
}

std::wstring Runtime::Debugger::ResolveClassSource(const std::wstring& instr_file_name, const std::wstring& class_name)
{
  std::lock_guard<std::recursive_mutex> guard(state_lock);
  const std::wstring cache_key = instr_file_name + L"\n" + class_name;
  const std::unordered_map<std::wstring, std::wstring>::iterator cached = resolved_files.find(cache_key);
  if(cached != resolved_files.end()) {
    return cached->second;
  }

  const std::wstring base = DbgBaseName(instr_file_name);
  std::wstring found;

  // A name with a directory in it says where the file is, and needs no guessing:
  // as written, or under the source directory.
  if(base != instr_file_name) {
    const std::wstring written[] = { instr_file_name, base_path_param + instr_file_name };
    for(size_t i = 0; found.empty() && i < 2; ++i) {
      if(DbgIsFile(written[i])) {
        found = NormalizePath(written[i]);
      }
    }
  }

  if(found.empty()) {
    // every file this base name could be: the ones the client named, and the one
    // in the source directory the editor's stack trace has always assumed
    std::vector<std::wstring> candidates;
    const std::map<std::wstring, std::vector<std::wstring>>::const_iterator known = known_sources.find(base);
    if(known != known_sources.end()) {
      candidates = known->second;
    }
    const std::wstring flat = DbgIsFile(base_path_param + base) ? NormalizePath(base_path_param + base) : L"";
    bool have_flat = flat.empty();
    for(size_t i = 0; !have_flat && i < candidates.size(); ++i) {
      have_flat = PathKey(candidates[i]) == PathKey(flat);
    }
    if(!have_flat) {
      candidates.push_back(flat);
    }

    if(candidates.size() == 1) {
      found = candidates[0];
    }
    else if(candidates.size() > 1 && !class_name.empty()) {
      // more than one: the one that declares the class
      const std::wstring leaf = DbgClassLeaf(class_name);
      size_t owners = 0;
      for(const std::wstring& candidate : candidates) {
        if(DeclaredClasses(candidate).count(leaf)) {
          found = candidate;
          owners++;
        }
      }
      if(owners != 1) {
        found.clear();
      }
    }
  }

  resolved_files[cache_key] = found;
  return found;
}

bool Runtime::Debugger::ResolveAssignable(Expression* target, size_t*& slot, int& slot_type, std::wstring& error)
{
  slot = nullptr;
  slot_type = -1;

  ref_slot = nullptr;
  ref_slot_type = -1;
  ref_mem = nullptr;
  ref_klass = nullptr;
  is_error = false;
  EvaluateExpression(target);
  if(is_error || !ref_slot) {
    is_error = false;
    error = L"target must be an assignable Int, Char or Float variable";
    return false;
  }

  // capture before the value is evaluated, which reuses ref_slot
  slot = ref_slot;
  slot_type = ref_slot_type;
  return true;
}

bool Runtime::Debugger::StoreNumber(size_t* slot, int slot_type, bool is_float, FLOAT_VALUE float_value, INT64_VALUE int_value, std::wstring& shown)
{
  std::wostringstream out;
  if(slot_type == FLOAT_PARM) {
    const FLOAT_VALUE fv = is_float ? float_value : (FLOAT_VALUE)int_value;
    memcpy(slot, &fv, sizeof(FLOAT_VALUE));
    out << fv;
  }
  else {
    const INT64_VALUE iv = is_float ? (INT64_VALUE)float_value : int_value;
    *slot = (size_t)iv;
    if(slot_type == CHAR_PARM) {
      out << (wchar_t)iv;
    }
    else {
      out << iv;
    }
  }
  shown = out.str();
  return true;
}

bool Runtime::Debugger::AssignSlot(size_t* slot, int slot_type, Expression* value, std::wstring& error, std::wstring& shown)
{
  if(!slot) {
    error = L"target must be an assignable Int, Char or Float variable";
    return false;
  }
  if(!value) {
    error = L"invalid value expression";
    return false;
  }

  // A string or Nil evaluates to no number; assigning one would mean
  // allocating a heap object, which the debugger cannot do. Refuse rather
  // than store the evaluator's zero-initialised 0.
  const ExpressionType value_type = value->GetExpressionType();
  if(value_type == CHAR_STR_EXPR || value_type == NIL_LIT_EXPR) {
    error = L"only Int, Char and Float values can be assigned";
    return false;
  }

  ref_mem = nullptr;
  ref_klass = nullptr;
  is_error = false;
  EvaluateExpression(value);
  if(is_error) {
    is_error = false;
    error = L"invalid value expression";
    return false;
  }

  return StoreNumber(slot, slot_type, value->GetFloatEval(), value->GetFloatValue(), value->GetIntValue(), shown);
}

bool Runtime::Debugger::AssignSlot(size_t* slot, int slot_type, const std::wstring& value_str, std::wstring& error, std::wstring& shown)
{
  // The DAP value is text. It goes through the same expression parser the CLI
  // and conditional breakpoints use, so 'count + 1', '0x10' and 'true' mean
  // what they mean everywhere else in the debugger; a bare number the
  // expression grammar does not take (a leading sign) is accepted as such.
  Expression* value = ParseCondition(value_str);
  if(value) {
    return AssignSlot(slot, slot_type, value, error, shown);
  }

  if(!slot) {
    error = L"target must be an assignable Int, Char or Float variable";
    return false;
  }

  // strtod and strtoll rather than std::stod and std::stoll, whose throws this
  // caught; the rules are theirs: the whole text, in range
  const std::string narrow = UnicodeToBytes(value_str);
  const bool is_float = narrow.find_first_of(".eE") != std::string::npos && narrow.compare(0, 2, "0x") != 0;
  if(is_float) {
    char* end = nullptr;
    errno = 0;
    const double fv = strtod(narrow.c_str(), &end);
    if(end != narrow.c_str() && errno != ERANGE && *end == '\0') {
      return StoreNumber(slot, slot_type, true, fv, 0, shown);
    }
  }
  else {
    int64_t iv = 0;
    if(objeck_parse::ToInt64(narrow.c_str(), 0, iv)) {
      return StoreNumber(slot, slot_type, false, 0.0, (INT64_VALUE)iv, shown);
    }
  }

  error = L"invalid value expression";
  return false;
}

bool Runtime::Debugger::SetVariableForDap(int frame_index, const std::wstring& name, const std::wstring& value_str, std::wstring& shown, std::wstring& error)
{
  if(!interpreter) {
    error = L"program is not running";
    return false;
  }

  // select the requested frame for evaluation
  StackFrame* saved_eval = eval_frame;
  const long saved_pos = eval_frame_pos;
  eval_frame = DbgFrameAt(frame_index, cur_frame, cur_call_stack, cur_call_stack_pos);
  eval_frame_pos = frame_index;

  size_t* slot = nullptr;
  int slot_type = -1;
  bool ok = ResolveAssignable(TreeFactory::Instance()->MakeReference(name), slot, slot_type, error);
  if(ok) {
    ok = AssignSlot(slot, slot_type, value_str, error, shown);
  }

  // restore the inspection frame to the stopped top
  is_error = false;
  eval_frame = saved_eval;
  eval_frame_pos = saved_pos;
  return ok;
}

bool Runtime::Debugger::SetFieldForDap(size_t* obj, StackClass* klass, const std::wstring& field_name, const std::wstring& value_str, std::wstring& shown, std::wstring& error)
{
  if(!interpreter) {
    error = L"program is not running";
    return false;
  }
  if(!obj || !klass) {
    error = L"the object is no longer available";
    return false;
  }

  int mem_index = 0;
  StackDclr* dclr = FindInstanceDeclaration(klass, field_name, mem_index);
  if(!dclr) {
    error = L"no field named '" + field_name + L"' on " + klass->GetName();
    return false;
  }
  if(dclr->type != INT_PARM && dclr->type != FLOAT_PARM && dclr->type != CHAR_PARM) {
    error = L"only Int, Char and Float fields are assignable; '" + field_name + L"' is not one";
    return false;
  }

  return AssignSlot(obj + mem_index, dclr->type, value_str, error, shown);
}

bool Runtime::Debugger::SetArrayElementForDap(size_t* array, int elem_type, long index, const std::wstring& value_str, std::wstring& shown, std::wstring& error)
{
  if(!interpreter) {
    error = L"program is not running";
    return false;
  }

  long size = 0;
  size_t* data = nullptr;
  if(!ArrayBody(array, size, data)) {
    error = L"the array is no longer available";
    return false;
  }
  if(index < 0 || index >= size) {
    error = L"index " + std::to_wstring(index) + L" is outside the array (size " + std::to_wstring(size) + L")";
    return false;
  }

  int slot_type;
  switch((ParamType)elem_type) {
  case INT_ARY_PARM:
    slot_type = INT_PARM;
    break;

  case FLOAT_ARY_PARM:
    slot_type = FLOAT_PARM;
    break;

  default:
    // Byte[] and Char[] are packed, not one slot per element, and an Object[]
    // element is a reference the debugger cannot create.
    error = L"only Int[] and Float[] elements are assignable";
    return false;
  }

  return AssignSlot(data + index, slot_type, value_str, error, shown);
}

bool Runtime::Debugger::AddMethodBreak(const std::wstring& spec, const std::wstring& condition_str)
{
  // if the symbol table isn't loaded yet (DAP sets these before the program
  // runs), queue the spec and resolve it once the program loads
  if(!DbgProgram(cur_program, loader)) {
    pending_method_breaks.push_back(std::make_pair(spec, condition_str));
    return true;
  }

  std::wstring cls_name;
  std::wstring mthd_name;

  const size_t arrow = spec.find(L"->");
  if(arrow != std::wstring::npos) {
    cls_name = spec.substr(0, arrow);
    mthd_name = spec.substr(arrow + 2);
  }
  else {
    const size_t dot = spec.find_last_of(L'.');
    if(dot != std::wstring::npos) {
      cls_name = spec.substr(0, dot);
      mthd_name = spec.substr(dot + 1);
    }
    else {
      mthd_name = spec;
    }
  }

  std::wstring file;
  int line = -1;
  bool resolved = false;
  if(!cls_name.empty()) {
    resolved = MethodEntryLocation(cls_name, mthd_name, file, line);
  }
  else {
    // bare method name: search all debug classes for a match
    StackProgram* prog = DbgProgram(cur_program, loader);
    if(prog) {
      StackClass** classes = prog->GetClasses();
      const long class_num = prog->GetClassNumber();
      for(long i = 0; i < class_num && !resolved; ++i) {
        if(classes[i]->IsDebug()) {
          resolved = MethodEntryLocation(classes[i]->GetName(), mthd_name, file, line);
        }
      }
    }
  }

  if(!resolved) {
    return false;
  }

  // a condition that does not parse is no condition: refused, not left out
  Expression* condition = nullptr;
  if(!condition_str.empty()) {
    condition = ParseCondition(condition_str);
    if(!condition) {
      return false;
    }
  }
  return AddBreakEntry(line, file, L"", condition, false, L"", 0, true) != nullptr;
}

void Runtime::Debugger::ClearMethodBreaks()
{
  pending_method_breaks.clear();
  std::lock_guard<std::recursive_mutex> guard(state_lock);
  std::list<UserBreak*>::iterator iter = breaks.begin();
  while(iter != breaks.end()) {
    if((*iter)->is_function) {
      delete *iter;
      iter = breaks.erase(iter);
    }
    else {
      ++iter;
    }
  }
  SyncBreakWork();
}

void Runtime::Debugger::ResolvePendingMethodBreaks()
{
  if(pending_method_breaks.empty() || !DbgProgram(cur_program, loader)) {
    return;
  }

  std::vector<std::pair<std::wstring, std::wstring>> pending;
  pending.swap(pending_method_breaks);
  for(size_t i = 0; i < pending.size(); ++i) {
    AddMethodBreak(pending[i].first, pending[i].second);
  }
}

void Runtime::Debugger::ListBreaks()
{
  std::wcout << L"breaks:" << std::endl;
  std::list<UserBreak*>::iterator iter;
  for(iter = breaks.begin(); iter != breaks.end(); iter++) {
    UserBreak* user_break = *iter;
    std::wcout << L"  break #" << user_break->id << L": file='" << C(CLR_CYAN) << user_break->file_name << L":" << user_break->line_num << C(CLR_RESET) << L"'";
    if(user_break->condition) {
      std::wcout << L" " << C(CLR_YELLOW) << L"[conditional]" << C(CLR_RESET);
    }
    if(user_break->temporary) {
      std::wcout << L" " << C(CLR_YELLOW) << L"[temporary]" << C(CLR_RESET);
    }
    if(!user_break->enabled) {
      std::wcout << L" " << C(CLR_RED) << L"[disabled]" << C(CLR_RESET);
    }
    if(user_break->ignore_count > 0) {
      std::wcout << L" " << C(CLR_YELLOW) << L"[ignore " << user_break->ignore_count << L"]" << C(CLR_RESET);
    }
    std::wcout << std::endl;
  }
}

// basename helper (strip directory components)
static std::wstring DbgBaseName(const std::wstring& f) {
  const size_t sep = f.find_last_of(L"/\\");
  return (sep == std::wstring::npos) ? f : f.substr(sep + 1);
}

// returns the loaded program (available after the binary is loaded, even pre-run)
static StackProgram* DbgProgram(StackProgram* cur_program, Loader* loader) {
  if(cur_program) {
    return cur_program;
  }
  return loader ? loader->GetProgram() : nullptr;
}

std::set<int> Runtime::Debugger::GetExecutableLines(const std::wstring& file_name) {
  std::set<int> lines;

  StackProgram* prog = DbgProgram(cur_program, loader);
  if(!prog) {
    return lines;
  }

  const std::wstring want = DbgBaseName(file_name);
  StackClass** classes = prog->GetClasses();
  const long class_num = prog->GetClassNumber();
  for(long i = 0; i < class_num; ++i) {
    StackClass* klass = classes[i];
    if(!klass->IsDebug() || DbgBaseName(klass->GetFileName()) != want) {
      continue;
    }

    StackMethod** methods = klass->GetMethods();
    const int mthd_num = klass->GetMethodCount();
    for(int m = 0; m < mthd_num; ++m) {
      StackMethod* method = methods[m];
      const long instr_num = method->GetInstructionCount();
      for(long k = 0; k < instr_num; ++k) {
        const int line_num = method->GetInstruction(k)->GetLineNumber();
        if(line_num > 0) {
          lines.insert(line_num);
        }
      }
    }
  }

  return lines;
}

bool Runtime::Debugger::LineHasInstruction(const std::wstring& file_name, int line_num) {
  StackProgram* prog = DbgProgram(cur_program, loader);
  if(!prog) {
    // can't validate without a loaded program; assume valid
    return true;
  }

  const std::wstring want = DbgBaseName(file_name);
  StackClass** classes = prog->GetClasses();
  const long class_num = prog->GetClassNumber();
  for(long i = 0; i < class_num; ++i) {
    StackClass* klass = classes[i];
    if(!klass->IsDebug() || DbgBaseName(klass->GetFileName()) != want) {
      continue;
    }
    StackMethod** methods = klass->GetMethods();
    const int mthd_num = klass->GetMethodCount();
    for(int m = 0; m < mthd_num; ++m) {
      StackMethod* method = methods[m];
      const long instr_num = method->GetInstructionCount();
      for(long k = 0; k < instr_num; ++k) {
        if(method->GetInstruction(k)->GetLineNumber() == line_num) {
          return true;
        }
      }
    }
  }

  return false;
}

int Runtime::Debugger::NearestExecutableLine(const std::wstring& file_name, int line_num) {
  StackProgram* prog = DbgProgram(cur_program, loader);
  if(!prog) {
    return -1;
  }

  const std::wstring want = DbgBaseName(file_name);
  int best = -1;
  int best_dist = INT_MAX;
  StackClass** classes = prog->GetClasses();
  const long class_num = prog->GetClassNumber();
  for(long i = 0; i < class_num; ++i) {
    StackClass* klass = classes[i];
    if(!klass->IsDebug() || DbgBaseName(klass->GetFileName()) != want) {
      continue;
    }
    StackMethod** methods = klass->GetMethods();
    const int mthd_num = klass->GetMethodCount();
    for(int m = 0; m < mthd_num; ++m) {
      StackMethod* method = methods[m];
      const long instr_num = method->GetInstructionCount();
      for(long k = 0; k < instr_num; ++k) {
        const int ln = method->GetInstruction(k)->GetLineNumber();
        // prefer the closest line at or after the requested line
        if(ln >= line_num && (ln - line_num) < best_dist) {
          best_dist = ln - line_num;
          best = ln;
        }
      }
    }
  }

  return best;
}

bool Runtime::Debugger::HasDebugInfo() {
  StackProgram* prog = DbgProgram(cur_program, loader);
  if(!prog) {
    return false;
  }
  StackClass** classes = prog->GetClasses();
  const long class_num = prog->GetClassNumber();
  for(long i = 0; i < class_num; ++i) {
    if(classes[i]->IsDebug()) {
      return true;
    }
  }
  return false;
}

static std::string NoCodeReason(bool has_debug_info) {
  return has_debug_info ? "There is no executable code in this file"
                        : "The program was not compiled with -debug, so it has no line information";
}

int Runtime::Debugger::ResolveBreakLine(const std::wstring& file_name, int line, std::string& why) {
  const std::set<int> executable = GetExecutableLines(file_name);
  if(executable.empty()) {
    why = NoCodeReason(HasDebugInfo());
    return 0;
  }
  const std::set<int>::const_iterator next = executable.lower_bound(line);
  if(next == executable.end()) {
    why = "There is no executable code at or after this line";
    return 0;
  }
  return *next;
}

std::vector<Runtime::Debugger::BreakResolution> Runtime::Debugger::ResolveLoadedBreaks() {
  std::vector<BreakResolution> changed;
  std::lock_guard<std::recursive_mutex> guard(state_lock);
  const bool has_debug = HasDebugInfo();
  std::map<std::wstring, std::set<int> > lines_by_file;

  for(std::list<UserBreak*>::iterator iter = breaks.begin(); iter != breaks.end(); ) {
    UserBreak* user_break = *iter;
    std::map<std::wstring, std::set<int> >::iterator found = lines_by_file.find(user_break->file_name);
    if(found == lines_by_file.end()) {
      found = lines_by_file.insert(std::make_pair(user_break->file_name, GetExecutableLines(user_break->file_name))).first;
    }
    const std::set<int>& executable = found->second;

    if(executable.count(user_break->line_num)) {
      ++iter;
      continue;
    }

    BreakResolution result;
    result.id = user_break->id;
    result.line = user_break->line_num;
    result.verified = false;

    const std::set<int>::const_iterator next = executable.lower_bound(user_break->line_num);
    if(executable.empty()) {
      result.message = NoCodeReason(has_debug);
    }
    else if(next == executable.end()) {
      result.message = "There is no executable code at or after this line";
    }
    else {
      bool taken = false;
      for(std::list<UserBreak*>::iterator other = breaks.begin(); other != breaks.end(); ++other) {
        if(*other != user_break && (*other)->line_num == *next && (*other)->full_path == user_break->full_path &&
           (*other)->file_name == user_break->file_name) {
          taken = true;
          break;
        }
      }
      if(taken) {
        result.message = "A breakpoint is already set on the next executable line";
      }
      else {
        user_break->line_num = *next;
        result.line = *next;
        result.verified = true;
        result.message = "Moved to the next line with executable code";
      }
    }

    changed.push_back(result);
    if(result.verified) {
      ++iter;
    }
    else {
      // it can never fire; leaving it would also keep the hook off its fast path
      delete user_break;
      iter = breaks.erase(iter);
    }
  }

  SyncBreakWork();
  return changed;
}

bool Runtime::Debugger::MethodEntryLocation(const std::wstring& cls_name, const std::wstring& mthd_name, std::wstring& out_file, int& out_line) {
  StackProgram* prog = DbgProgram(cur_program, loader);
  if(!prog) {
    return false;
  }

  StackClass* klass = prog->GetClass(cls_name);
  if(!klass || !klass->IsDebug()) {
    return false;
  }

  std::vector<StackMethod*> methods = klass->GetMethods(mthd_name);
  if(methods.empty()) {
    return false;
  }

  // first method overload; land on the first body line (skip the signature line
  // so parameters are live), falling back to the entry line if there is no body
  StackMethod* method = methods[0];
  const long instr_num = method->GetInstructionCount();
  int entry_line = -1;
  for(long k = 0; k < instr_num; ++k) {
    const int ln = method->GetInstruction(k)->GetLineNumber();
    if(ln <= 0) {
      continue;
    }
    if(entry_line < 0) {
      entry_line = ln;
    }
    else if(ln > entry_line) {
      out_file = DbgBaseName(klass->GetFileName());
      out_line = ln;
      return true;
    }
  }

  if(entry_line > 0) {
    out_file = DbgBaseName(klass->GetFileName());
    out_line = entry_line;
    return true;
  }

  return false;
}

// returns the StackFrame for a logical frame position (top == cur_call_stack_pos)
static StackFrame* DbgFrameAt(long pos, StackFrame* top, StackFrame** call_stack, long top_pos) {
  if(pos >= top_pos) {
    return top;
  }
  if(pos < 0) {
    return call_stack[0];
  }
  return call_stack[pos];
}

void Runtime::Debugger::ShowFrame() {
  if(!interpreter) {
    std::wcout << L"program is not running." << std::endl;
    return;
  }

  StackFrame* frame = DbgFrameAt(eval_frame_pos, cur_frame, cur_call_stack, cur_call_stack_pos);
  StackMethod* method = frame->method;
  // 'stack' guards this same access; 'frame N' did not, and a class-less frame
  // took the debugger down with a null dereference.
  if(!method || !method->GetClass()) {
    std::wcout << L"frame #" << eval_frame_pos << L": <no debug information>" << std::endl;
    return;
  }
  std::wcout << L"frame #" << eval_frame_pos << L": class='" << C(CLR_GREEN) << method->GetClass()->GetName()
             << C(CLR_RESET) << L"', method='" << C(CLR_GREEN) << PrintMethod(method) << C(CLR_RESET) << L"'";
  const int line_num = FrameLine(frame, eval_frame_pos);
  if(line_num > 0) {
    std::wcout << L", file=" << C(CLR_CYAN) << method->GetClass()->GetFileName() << L":" << line_num << C(CLR_RESET);
  }
  std::wcout << std::endl;
}

void Runtime::Debugger::ProcessFrame(Frame* frame) {
  if(!interpreter) {
    std::wcout << L"program is not running." << std::endl;
    return;
  }

  const int num = frame->GetFrameNumber();
  if(num >= 0) {
    if(num > cur_call_stack_pos) {
      std::wcout << L"no such frame (valid range 0.." << cur_call_stack_pos << L")." << std::endl;
      return;
    }
    if(IsHiddenMethod(DbgFrameAt(num, cur_frame, cur_call_stack, cur_call_stack_pos)->method)) {
      std::wcout << L"no such frame: the compiler wrote the code at #" << num << L", which has no source." << std::endl;
      return;
    }
    eval_frame_pos = num;
    eval_frame = DbgFrameAt(eval_frame_pos, cur_frame, cur_call_stack, cur_call_stack_pos);
  }
  ShowFrame();
}

void Runtime::Debugger::ProcessFrameShift(int delta) {
  if(!interpreter) {
    std::wcout << L"program is not running." << std::endl;
    return;
  }

  // the frames of compiler-written code are passed over, as 'stack' leaves them out
  long new_pos = eval_frame_pos + delta;
  while(new_pos > 0 && new_pos < cur_call_stack_pos && IsHiddenMethod(cur_call_stack[new_pos]->method)) {
    new_pos += delta;
  }
  if(new_pos < 0) {
    new_pos = 0;
    std::wcout << L"already at outermost frame." << std::endl;
  }
  else if(new_pos > cur_call_stack_pos) {
    new_pos = cur_call_stack_pos;
    std::wcout << L"already at innermost frame." << std::endl;
  }
  eval_frame_pos = new_pos;
  eval_frame = DbgFrameAt(eval_frame_pos, cur_frame, cur_call_stack, cur_call_stack_pos);
  ShowFrame();
}

void Runtime::Debugger::ProcessLocals() {
  if(!interpreter) {
    std::wcout << L"program is not running." << std::endl;
    return;
  }

  StackFrame* frame = DbgFrameAt(eval_frame_pos, cur_frame, cur_call_stack, cur_call_stack_pos);
  StackMethod* method = frame->method;
  StackDclr** dclrs = method->GetDeclarations();
  const long dclr_num = method->GetNumberDeclarations();
  if(dclr_num <= 0) {
    std::wcout << L"no locals in this frame." << std::endl;
    return;
  }

  std::wcout << L"locals (frame #" << eval_frame_pos << L"):" << std::endl;
  for(long i = 0; i < dclr_num; ++i) {
    const std::wstring& full = dclrs[i]->name;
    const std::wstring bare = full.substr(full.find_last_of(L':') + 1);
    // a name the compiler wrote is not the user's variable
    if(bare.empty() || IsCompilerName(full)) {
      continue;
    }
    std::wcout << L"  " << C(CLR_BOLD) << bare << C(CLR_RESET) << L" -> ";
    Reference* reference = TreeFactory::Instance()->MakeReference(bare);
    Print* print = TreeFactory::Instance()->MakePrint(reference);
    ProcessPrint(print);
  }
}

void Runtime::Debugger::ProcessSet(Set* set) {
  if(!interpreter) {
    std::wcout << L"program is not running." << std::endl;
    return;
  }

  // The same resolve/evaluate/store path the DAP setVariable request uses.
  size_t* slot = nullptr;
  int slot_type = -1;
  std::wstring error;
  std::wstring shown;
  if(!ResolveAssignable(set->GetReference(), slot, slot_type, error) ||
     !AssignSlot(slot, slot_type, set->GetValue(), error, shown)) {
    std::wcout << L"cannot set: " << error << L"." << std::endl;
    return;
  }

  std::wcout << L"set: " << C(CLR_BOLD) << L"value=" << shown;
  if(slot_type != FLOAT_PARM) {
    std::ios_base::fmtflags flags(std::wcout.flags());
    std::wcout << L"(0x" << std::hex << (long)*slot << L")";
    std::wcout.flags(flags);
  }
  std::wcout << C(CLR_RESET) << std::endl;
}

void Runtime::Debugger::ProcessEnableDisable(int id, bool enable) {
  if(breaks.empty()) {
    std::wcout << L"no breakpoints defined." << std::endl;
    return;
  }

  int count = 0;
  for(std::list<UserBreak*>::iterator iter = breaks.begin(); iter != breaks.end(); ++iter) {
    if(id < 0 || (*iter)->id == id) {
      (*iter)->enabled = enable;
      count++;
    }
  }

  if(count == 0) {
    std::wcout << L"no breakpoint with id #" << id << L"." << std::endl;
  }
  else {
    std::wcout << (enable ? L"enabled " : L"disabled ") << count << L" breakpoint(s)." << std::endl;
  }
}

void Runtime::Debugger::ProcessIgnore(int id, int count) {
  UserBreak* target = nullptr;
  for(std::list<UserBreak*>::iterator iter = breaks.begin(); iter != breaks.end(); ++iter) {
    if((*iter)->id == id) {
      target = *iter;
      break;
    }
  }

  if(!target) {
    std::wcout << L"no breakpoint with id #" << id << L"." << std::endl;
    return;
  }

  target->ignore_count = count;
  std::wcout << L"breakpoint #" << id << L" will be ignored for the next " << count << L" hit(s)." << std::endl;
}

void Runtime::Debugger::ProcessUntil(FilePostion* until_command) {
  if(!interpreter) {
    std::wcout << L"program is not running." << std::endl;
    return;
  }

  int line_num = until_command->GetLineNumber();
  if(line_num <= 0) {
    std::wcout << L"usage: until <line>" << std::endl;
    return;
  }

  std::wstring file_name = until_command->GetFileName();
  if(file_name.empty()) {
    file_name = cur_file_name;
  }

  until_line = line_num;
  until_file = file_name;
  continue_state = 1;
  std::wcout << L"running until " << C(CLR_CYAN) << DbgBaseName(file_name) << L":" << line_num << C(CLR_RESET) << std::endl;
}

void Runtime::Debugger::ProcessWatch(Watch* watch) {
  WatchPoint* wp = new WatchPoint;
  wp->id = next_watch_id++;
  wp->expression = watch->GetExpression();
  wp->text = watch->GetText();
  if(wp->text.empty()) {
    // The CLI parser has no expression printer, so recover the text from the
    // command line that produced it. Without this both 'watches' and the DAP
    // stop message name the watchpoint with an empty string.
    wp->text = Trim(last_cmd);
    const size_t space = wp->text.find_first_of(L" 	");
    wp->text = (space == std::wstring::npos) ? std::wstring() : Trim(wp->text.substr(space + 1));
  }
  wp->has_value = false;
  wp->is_float = false;
  wp->last_int = 0;
  wp->last_float = 0.0;
  {
    std::lock_guard<std::recursive_mutex> guard(state_lock);
    watches.push_back(wp);
    SyncWatchWork();
  }
  std::wcout << L"added watchpoint #" << wp->id << L"." << std::endl;
}

void Runtime::Debugger::ProcessUnwatch(int id) {
  // erase() already returns the next element, so the loop must NOT also advance
  // after a removal -- doing both skipped every second watchpoint and left
  // 'unwatch' reporting success for watches it had stepped over.
  int removed = 0;
  std::lock_guard<std::recursive_mutex> guard(state_lock);
  std::list<WatchPoint*>::iterator iter = watches.begin();
  while(iter != watches.end()) {
    if(id < 0 || (*iter)->id == id) {
      WatchPoint* wp = *iter;
      iter = watches.erase(iter);
      delete wp;
      ++removed;
      SyncWatchWork();
      if(id >= 0) {
        std::wcout << L"removed watchpoint #" << id << L"." << std::endl;
        return;
      }
    }
    else {
      ++iter;
    }
  }

  // Silence was the other half of the bug: an id that matched nothing used to
  // report nothing at all, which reads exactly like success.
  if(id >= 0) {
    std::wcout << L"no watchpoint #" << id << L"." << std::endl;
  }
  else if(removed > 0) {
    std::wcout << L"removed " << removed << L" watchpoint(s)." << std::endl;
  }
  else {
    std::wcout << L"no watchpoints defined." << std::endl;
  }
}

void Runtime::Debugger::ProcessWatches() {
  if(watches.empty()) {
    std::wcout << L"no watchpoints defined." << std::endl;
    return;
  }

  std::wcout << L"watches:" << std::endl;
  for(std::list<WatchPoint*>::iterator iter = watches.begin(); iter != watches.end(); ++iter) {
    std::wcout << L"  watch #" << (*iter)->id;
    if(!(*iter)->text.empty()) {
      std::wcout << L": " << (*iter)->text;
    }
    std::wcout << std::endl;
  }
}

bool Runtime::Debugger::CheckWatches(StackFrame* frame, [[maybe_unused]] StackFrame** call_stack, [[maybe_unused]] long call_stack_pos) {
  if(watches.empty()) {
    return false;
  }

  // evaluate each watch expression against the current (top) frame
  StackFrame* saved_eval = eval_frame;
  eval_frame = frame;

  // A watch that is not in scope in this frame is skipped, and that is no error to report: it was printed for every
  // line the program ran elsewhere.
  const bool saved_quiet = quiet_errors;
  quiet_errors = true;

  bool triggered = false;
  for(std::list<WatchPoint*>::iterator iter = watches.begin(); iter != watches.end(); ++iter) {
    WatchPoint* wp = *iter;
    if(!wp->expression) {
      continue;
    }

    ref_mem = nullptr;
    ref_klass = nullptr;
    is_error = false;
    EvaluateExpression(wp->expression);
    if(is_error) {
      // variable not in scope in this frame; skip
      is_error = false;
      continue;
    }

    const bool is_float = wp->expression->GetFloatEval();
    bool changed = false;
    size_t new_int = 0;
    FLOAT_VALUE new_float = 0.0;
    if(is_float) {
      new_float = wp->expression->GetFloatValue();
      changed = wp->has_value && (new_float != wp->last_float);
    }
    else {
      new_int = (size_t)wp->expression->GetIntValue();
      changed = wp->has_value && (new_int != wp->last_int);
    }

    // Record the change for whoever reports the stop. This used to happen only
    // on the CLI print path below, so a DAP client had no way to say which
    // watch fired or what it changed from.
    if(changed && mode == DebugMode::DAP) {
      std::wostringstream old_val;
      std::wostringstream new_val;
      if(is_float) {
        old_val << wp->last_float;
        new_val << new_float;
      }
      else {
        old_val << (long)wp->last_int;
        new_val << (long)new_int;
      }

      last_watch_text = wp->text;
      last_watch_old = old_val.str();
      last_watch_new = new_val.str();
    }

    if(changed && mode == DebugMode::CLI) {
      std::wcout << C(CLR_YELLOW) << L"watch #" << wp->id << L" changed: ";
      if(is_float) {
        std::wcout << L"old=" << wp->last_float << L", new=" << new_float;
      }
      else {
        std::wcout << L"old=" << (long)wp->last_int << L", new=" << (long)new_int;
      }
      std::wcout << C(CLR_RESET) << std::endl;
    }

    wp->is_float = is_float;
    wp->last_int = new_int;
    wp->last_float = new_float;
    wp->has_value = true;
    if(changed) {
      triggered = true;
    }
  }

  is_error = false;
  quiet_errors = saved_quiet;
  eval_frame = saved_eval;
  return triggered;
}

void Runtime::Debugger::PrintDeclarations(StackDclr** dclrs, int dclrs_num)
{
  for(int i = 0; i < dclrs_num; i++) {
    StackDclr* dclr = dclrs[i];
    if(IsCompilerName(dclr->name)) {
      continue;
    }

    // parse name
    size_t param_name_index = dclrs[i]->name.find_last_of(':');
    const std::wstring& param_name = dclrs[i]->name.substr(param_name_index + 1);
    std::wcout << L"    parameter: name='" << param_name << L"', ";

    // parse type
    switch(dclr->type) {
    case INT_PARM:
      std::wcout << (dclr->is_bool ? L"type=Bool" : L"type=Int") << std::endl;
      break;

    case CHAR_PARM:
      std::wcout << L"type=Char" << std::endl;
      break;

    case FLOAT_PARM:
      std::wcout << L"type=Float" << std::endl;
      break;

    case BYTE_ARY_PARM:
      std::wcout << L"type=Byte[]" << std::endl;
      break;

    case CHAR_ARY_PARM:
      std::wcout << L"type=Char[]" << std::endl;
      break;

    case INT_ARY_PARM:
      std::wcout << L"type=Int[]" << std::endl;
      break;

    case FLOAT_ARY_PARM:
      std::wcout << L"type=Float[]" << std::endl;
      break;

    case OBJ_PARM:
      std::wcout << L"type=Object" << std::endl;
      break;

    case OBJ_ARY_PARM:
      std::wcout << L"type=Object[]" << std::endl;
      break;

    case FUNC_PARM:
      std::wcout << L"type=Function" << std::endl;
      break;
    }
  }
}

Command* Runtime::Debugger::ProcessCommand(const std::wstring &line) {
#ifdef _DEBUG
  std::wcout << L"input: |" << line << L"|" << std::endl;
#endif

  // A leading space used to break every command: the '?' sentinel below became
  // "? break ...", and a lone '?' scans as an identifier rather than a keyword.
  const std::wstring trimmed = Trim(line);
  if(trimmed.empty()) {
    return nullptr;
  }

  // remember the command so an empty Enter can repeat it (gdb-style)
  last_cmd = trimmed;

  // parser input
  Parser parser;
  Command* command = parser.Parse(L"?" + trimmed);
  if(command) {
    switch(command->GetCommandType()) {
    case EXE_COMMAND:
      ProcessBin(static_cast<Load*>(command));
      break;

    case SRC_COMMAND:
      ProcessSrc(static_cast<Load*>(command));
      break;

    case ARGS_COMMAND:
      ProcessArgs(static_cast<Load*>(command));
      break;

    case QUIT_COMMAND:
      ClearBreaks();
      ClearProgram();
      std::wcout << C(CLR_RESET) << L"\nGoodbye..." << std::endl;
      exit(0);
      break;

    case LIST_COMMAND: {
      FilePostion* file_pos = static_cast<FilePostion*>(command);

      std::wstring file_name;
      if(file_pos->GetFileName().size() > 0) {
        file_name = file_pos->GetFileName();
      }
      else {
        file_name = cur_file_name;
      }

      int line_num;
      if(file_pos->GetLineNumber() > 0) {
        line_num = file_pos->GetLineNumber();
      }
      else {
        line_num = cur_line_num;
      }

      std::wstring path;
      if(FileExists(file_name)) {
        path = file_name;
      }
      else if(FileExists(base_path_param + file_name)) {
        path = base_path_param + file_name;
      }
      else {
        // try basename only (handles relative paths from compiler)
        std::wstring basename = file_name;
        size_t sep = file_name.find_last_of(L"/\\");
        if(sep != std::wstring::npos) {
          basename = file_name.substr(sep + 1);
        }
        path = base_path_param + basename;
      }

      if(line_num > 0 && FileExists(path)) {
        SourceFile src_file(path, cur_line_num, this);
        if(!src_file.IsLoaded()) {
          std::wcout << L"unable to read source file='" << path << L"'." << std::endl;
          is_error = true;
        }
        else if(!src_file.Print(line_num)) {
          std::wcout << L"invalid line number." << std::endl;
          is_error = true;
        }
      }
      else {
        std::wcout << L"source file or line number doesn't exist, ensure the program is running." << std::endl;
        is_error = true;
      }
    }
      break;

    case BREAK_COMMAND:
      ProcessBreak(static_cast<FilePostion*>(command));
      break;

    case BREAKS_COMMAND:
      ProcessBreaks();
      break;

    case PRINT_COMMAND:
      ProcessPrint(static_cast<Print*>(command));
      break;

    case RUN_COMMAND:
      if(!cur_program) {
        ProcessRun();
      }
      else {
        std::wcout << L"instance already running." << std::endl;
        is_error = true;
      }
      break;

    case CLEAR_COMMAND: {
      std::wcout << L"  are sure you want to clear all breakpoints? [y/n]" << std::endl << L"  ";
      std::wstring line;
      ReadLine(line);
      if(line == L"y" || line == L"yes") {
        ClearBreaks();
      }
    }
      break;

    case DELETE_COMMAND:
      ProcessDelete(static_cast<FilePostion*>(command));
      break;

    case DELETE_ID_COMMAND:
      ProcessDeleteById(static_cast<NumCommand*>(command)->GetId());
      break;

    case THREADS_COMMAND:
      ProcessThreads();
      break;

    case STEP_IN_COMMAND:
      if(interpreter) {
        is_step_into = true;
      }
      else {
        std::wcout << L"program is not running." << std::endl;
      }
      break;

    case NEXT_LINE_COMMAND:
      if(interpreter) {
        is_next_line = true;
      }
      else {
        std::wcout << L"program is not running." << std::endl;
      }
      break;

    case STEP_OUT_COMMAND:
      if(interpreter) {
        is_step_out = true;
        jump_stack_pos = cur_call_stack_pos;
      }
      else {
        std::wcout << L"program is not running." << std::endl;
      }
      break;

    case CONT_COMMAND:
      if(interpreter) {
        continue_state = 1;
      }
      else {
        std::wcout << L"program is not running." << std::endl;
      }
      break;

    case MEMORY_COMMAND:
      if(interpreter) {
        const size_t alloc_mem = MemoryManager::GetAllocationSize();
        const size_t max_mem = MemoryManager::GetMaxMemory();
        std::wcout << L"memory: allocated=" << ToFloat(alloc_mem) << L", collection=" << ToFloat(max_mem) << std::endl;
      }
      else {
        std::wcout << L"program is not running." << std::endl;
      }
      break;

    case INFO_COMMAND:
      ProcessInfo(static_cast<Info*>(command));
      break;

    case STACK_COMMAND:
      if(interpreter) {
        std::wcout << L"stack:" << std::endl;
        for(long pos = cur_call_stack_pos; pos >= 0; --pos) {
          StackFrame* frame = DbgFrameAt(pos, cur_frame, cur_call_stack, cur_call_stack_pos);
          StackMethod* method = frame ? frame->method : nullptr;
          if(!method || !method->GetClass() || IsHiddenMethod(method)) {
            continue;
          }
          std::wcout << L"  frame: pos=" << pos << L", class='" << method->GetClass()->GetName() << L"', method='" << PrintMethod(method) << L"'";
          const int line_num = FrameLine(frame, pos);
          if(line_num > 0) {
            std::wcout << L", file=" << method->GetClass()->GetFileName() << L":" << line_num;
          }
          std::wcout << std::endl;
        }
      }
      else {
        std::wcout << L"program is not running." << std::endl;
      }
      break;

    case FRAME_COMMAND:
      ProcessFrame(static_cast<Frame*>(command));
      break;

    case UP_COMMAND:
      ProcessFrameShift(-1);
      break;

    case DOWN_COMMAND:
      ProcessFrameShift(1);
      break;

    case LOCALS_COMMAND:
      ProcessLocals();
      break;

    case SET_COMMAND:
      ProcessSet(static_cast<Set*>(command));
      break;

    case TBREAK_COMMAND:
      ProcessBreak(static_cast<FilePostion*>(command));
      break;

    case ENABLE_COMMAND:
      ProcessEnableDisable(static_cast<NumCommand*>(command)->GetId(), true);
      break;

    case DISABLE_COMMAND:
      ProcessEnableDisable(static_cast<NumCommand*>(command)->GetId(), false);
      break;

    case IGNORE_COMMAND: {
      NumCommand* num_command = static_cast<NumCommand*>(command);
      ProcessIgnore(num_command->GetId(), num_command->GetCount());
    }
      break;

    case UNTIL_COMMAND:
      ProcessUntil(static_cast<FilePostion*>(command));
      break;

    case WATCH_COMMAND:
      ProcessWatch(static_cast<Watch*>(command));
      break;

    case WATCHES_COMMAND:
      ProcessWatches();
      break;

    case UNWATCH_COMMAND:
      ProcessUnwatch(static_cast<Watch*>(command)->GetId());
      break;

    case HELP_COMMAND:
      std::wcout << L"\n" << C(CLR_BOLD) << L"Commands:" << C(CLR_RESET) << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"r, run" << C(CLR_RESET) << L"                  Start/restart program" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"b, break" << C(CLR_RESET) << L" <file>:<line> [if <expr>]  Set breakpoint" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"b, break" << C(CLR_RESET) << L" <Class>-><Method>  Break at method entry" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"tbreak" << C(CLR_RESET) << L" <file>:<line>    Temporary (one-shot) breakpoint" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"enable/disable" << C(CLR_RESET) << L" [<id>]   Enable/disable breakpoint(s)" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"ignore" << C(CLR_RESET) << L" <id> <count>     Skip next <count> hits of a breakpoint" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"watch" << C(CLR_RESET) << L" <expr>            Break when <expr> changes" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"watches" << C(CLR_RESET) << L"                 List watchpoints" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"unwatch" << C(CLR_RESET) << L" [<id>]          Remove watchpoint(s)" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"until" << C(CLR_RESET) << L" <line>            Run until <line> in the current frame" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"frame" << C(CLR_RESET) << L" [<n>]             Show/select stack frame" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"up / down" << C(CLR_RESET) << L"               Move to caller / callee frame" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"locals" << C(CLR_RESET) << L"                  Print all locals in the current frame" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"set" << C(CLR_RESET) << L" <var> = <expr>      Assign a new value to a variable" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"breaks" << C(CLR_RESET) << L"                  List all breakpoints" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"d, delete" << C(CLR_RESET) << L" <file>:<line>  Remove breakpoint" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"clear" << C(CLR_RESET) << L"                   Clear all breakpoints" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"c, cont" << C(CLR_RESET) << L"                 Continue execution" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"s, step" << C(CLR_RESET) << L"                 Step into" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"n, next" << C(CLR_RESET) << L"                 Step over" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"j, jump" << C(CLR_RESET) << L"                 Step out" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"p, print" << C(CLR_RESET) << L" <expr>         Print expression value" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"l, list" << C(CLR_RESET) << L" [<file>:<line>]  List source code" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"stack" << C(CLR_RESET) << L"                   Show call stack" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"m, memory" << C(CLR_RESET) << L"               Show memory stats" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"i, info" << C(CLR_RESET) << L" [class=<C>]     Show program/class info" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"exe" << C(CLR_RESET) << L" <file>              Load binary file" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"src" << C(CLR_RESET) << L" <dir>               Set source directory" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"args" << C(CLR_RESET) << L" '<args>'           Set program arguments" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"h, help" << C(CLR_RESET) << L"                 Show this help" << std::endl;
      std::wcout << L"  " << C(CLR_GREEN) << L"q, quit" << C(CLR_RESET) << L"                 Exit debugger" << std::endl;
      std::wcout << std::endl;
      break;

    default:
      break;
    }

    is_error = false;
    ref_mem = nullptr;
    return command;
  }
  else {
    std::wcout << C(CLR_RED) << L"-- Unable to process command --" << C(CLR_RESET) << std::endl;
  }

  is_error = false;
  ref_mem = nullptr;
  return nullptr;
}

void Runtime::Debugger::ProcessInfo(Info* info) {
  const std::wstring &cls_name = info->GetClassName();
  const std::wstring &mthd_name = info->GetMethodName();

#ifdef _DEBUG
  std::wcout << L"--- info class='" << cls_name << L"', method='" << mthd_name << L"' ---" << std::endl;
#endif

  if(interpreter) {
    // method info
    if(cls_name.size() > 0 && mthd_name.size() > 0) {
      StackClass* klass = cur_program->GetClass(cls_name);
      if(klass && klass->IsDebug()) {
        std::vector<StackMethod*> methods = klass->GetMethods(mthd_name);
        if(methods.size() > 0) {
          for(size_t i = 0; i < methods.size(); i++) {
            StackMethod* method = methods[i];
            std::wcout << L"  class: type=" << klass->GetName() << L", method="
                  << PrintMethod(method) << std::endl;
            if(method->GetNumberDeclarations() > 0) {
              std::wcout << L"  parameters:" << std::endl;
              PrintDeclarations(method->GetDeclarations(), method->GetNumberDeclarations());
            }
          }
        }
        else {
          std::wcout << L"unable to find method." << std::endl;
          is_error = true;
        }
      }
      else {
        std::wcout << L"unable to find class." << std::endl;
        is_error = true;
      }
    }
    // class info
    else if(cls_name.size() > 0) {
      StackClass* klass = cur_program->GetClass(cls_name);
      if(klass && klass->IsDebug()) {
        std::wcout << L"  class: type=" << klass->GetName() << std::endl;
        // print
        std::wcout << L"  parameters:" << std::endl;
        // The class-declaration print used to be NESTED inside the instance
        // test, so a class holding only statics reported no fields at all.
        if(klass->GetNumberInstanceDeclarations() > 0) {
          PrintDeclarations(klass->GetInstanceDeclarations(), klass->GetNumberInstanceDeclarations());
        }
        if(klass->GetNumberClassDeclarations() > 0) {
          PrintDeclarations(klass->GetClassDeclarations(), klass->GetNumberClassDeclarations());
        }
      }
      else {
        std::wcout << L"unable to find class." << std::endl;
        is_error = true;
      }
    }
    // general info
    else {
      std::wcout << L"general info:" << std::endl;
      std::wcout << L"  program executable: file='" << program_file_param << L"'" << std::endl;

      // parse method and class names
      const std::wstring long_name = ShownMethodName(cur_frame->method->GetName());
      size_t end_index = long_name.find_last_of(':');
      const std::wstring &cls_mthd_name = long_name.substr(0, end_index);

      size_t mid_index = cls_mthd_name.find_last_of(':');
      const std::wstring &cls_name = cls_mthd_name.substr(0, mid_index);
      const std::wstring &mthd_name = cls_mthd_name.substr(mid_index + 1);

      // print
      std::wcout << L"  current file='" << cur_file_name << L":" << cur_line_num << L"', method='"
            << cls_name << L"->" << mthd_name << L"(..)'" << std::endl;
    }
  }
  else {
    std::wcout << L"program is not running." << std::endl;
  }
}

void Runtime::Debugger::ClearBreaks() {
  std::wcout << L"breakpoints cleared." << std::endl;
  std::lock_guard<std::recursive_mutex> guard(state_lock);
  while(!breaks.empty()) {
    UserBreak* tmp = breaks.front();
    breaks.erase(breaks.begin());
    // delete
    delete tmp;
    tmp = nullptr;
  }
  SyncBreakWork();
}

void Runtime::Debugger::ClearProgram(bool clear_loader) {
  // Quiesce the debuggee's threads before releasing anything they run against.
  // This method frees the bytecode image and the StackProgram, and below it
  // frees the entire GC heap -- while a debugged program can perfectly well
  // leave threads live when Main returns. A server parked in Accept() is the
  // ordinary case, not an edge one. Halt the others (not `interpreter`, the one
  // running teardown) and wait briefly for them to unwind and deregister; same
  // hazard and same handling as obr's, in vm.cpp.
  bool drained = true;
  if(interpreter) {
    Runtime::StackInterpreter::HaltAllExcept(interpreter);
    drained = Runtime::StackInterpreter::WaitForThreadsToDrain(interpreter, 2000);
  }

  // A thread that did not drain is parked in a blocking syscall where it cannot
  // observe Halt, and it is still live. Relinquish the program image rather than
  // free it out from under that thread: anything that later wakes it -- a client
  // connecting to the socket it is sitting on, or the WSACleanup that used to run
  // on the way out of main -- would send it executing against freed memory. The
  // leak is deliberate and bounded by the debug session.
  if(!drained && loader) {
    loader->Abandon();
  }

  if(clear_loader && loader) {
    delete loader;
    loader = nullptr;
  }

  if(interpreter) {
    // Deregister before deleting. obr builds one interpreter and keeps it to
    // process exit; obd builds a fresh one per run, so leaving the old pointer
    // in the registry would hand the next HaltAllExcept a dangling interpreter.
    Runtime::StackInterpreter::RemoveThread(interpreter);
    delete interpreter;
    interpreter = nullptr;
  }

  // freed with the interpreter, which owned it
  op_stack = nullptr;

  if(stack_pos) {
    delete stack_pos;
    stack_pos = nullptr;
  }

  // Clearing the heap is the other half of the same hazard: Clear() frees the
  // young region and every old-generation object, and deletes the locks the VM
  // takes on the way in. An undrained thread wakes into all three.
  if(loader && drained) {
    MemoryManager::Clear();
  }

  is_step_into = is_next_line = is_step_out = false;
  continue_state = 0;
  cur_line_num = -1;
  cur_frame = nullptr;
  cur_method = nullptr;
  cur_program = nullptr;
  program_ready = false;
  is_error = false;
  ref_mem = nullptr;
  ref_klass = nullptr;
  is_step_out = false;
  eval_frame = nullptr;
  eval_frame_pos = 0;
  run_id = NextRunId();
  {
    // Tried, not waited for: a thread that did not drain may hold the lock in a stop
    std::unique_lock<std::recursive_mutex> step_guard(hook_lock, std::try_to_lock);
    until_line = -1;
    until_file.clear();
    stop_thread = std::thread::id();
    stop_pos = stop_depth = -1;
    stop_frame_left = false;
  }
  {
    std::lock_guard<std::recursive_mutex> guard(state_lock);
    hidden_methods.clear();
  }

  // a pause asked for in the run that just ended is not one for the next
  CancelPause();
  SyncStepWork();

  // clear watchpoints
  std::lock_guard<std::recursive_mutex> guard(state_lock);
  while(!watches.empty()) {
    WatchPoint* tmp = watches.front();
    watches.erase(watches.begin());
    delete tmp;
    tmp = nullptr;
  }
  SyncWatchWork();
  // the source directory may have changed, and the next run has its own files
  resolved_files.clear();
}

// ============================================
// DAP support methods
// ============================================

void Runtime::Debugger::DapRun() {
  if(!EndsWith(program_file_param, L".obe")) {
    program_file_param += L".obe";
  }

  if(FileExists(program_file_param, true) && DirectoryExists(base_path_param)) {
    arguments.clear();
    arguments.push_back(L"obr");
    arguments.push_back(program_file_param);

    if(!args_param.empty()) {
      ProcessArgs(args_param);
    }

    {
      // the program image is replaced under this lock, which a request that reads it holds
      std::lock_guard<std::recursive_mutex> image_guard(image_lock);
      if(!ClearReload()) {
        return;
      }
      StackMethod* start = loader->GetStartMethod();
      if(start) {
        cur_file_name = start->GetClass()->GetFileName();
      }

      // Run the program
      if(!DoLoad()) {
        return;
      }
      cur_program = loader->GetProgram();
      if(dap_adapter) {
        dap_adapter->OnProgramLoaded();
      }
      // resolve any function breakpoints queued before load
      ResolvePendingMethodBreaks();

      // Breakpoints set before the program existed were reported verified on
      // trust. Now that its lines are known, move or drop the ones that cannot
      // fire, and say so when the program carries no line information at all.
      program_ready = true;
      if(dap_adapter) {
        dap_adapter->OnProgramLoaded(HasDebugInfo(), ResolveLoadedBreaks());
      }

      stack_pos = new size_t;
      (*stack_pos) = 0;

      interpreter = new Runtime::StackInterpreter(cur_program, this);
      op_stack = interpreter->GetOpStack();   // see the first run above
      Runtime::StackInterpreter::AddThread(interpreter);
    }

    // A restart or a disconnect that arrived while the program was loading found
    // no thread to halt
    if(!dap_adapter || (!dap_adapter->IsRestarting() && !dap_adapter->IsDisconnected())) {
      interpreter->Execute(op_stack, stack_pos, 0, cur_program->GetInitializationMethod(), nullptr, false);
    }

    std::lock_guard<std::recursive_mutex> image_guard(image_lock);
    ClearReload();
  }
  else {
    std::wcerr << L"unable to load executable='" << program_file_param << L"' at locate base path='" << base_path_param << L"'" << std::endl;
  }
}

Expression* Runtime::Debugger::ParseCondition(const std::wstring& expr_str)
{
  // Use the parser to parse the expression
  std::wstring cmd = L"?p " + expr_str;
  // under DAP the request that carries the expression is answered with the failure
  Parser parser(mode == DebugMode::DAP);
  Command* command = parser.Parse(cmd);
  if(command && command->GetCommandType() == PRINT_COMMAND) {
    Print* print = static_cast<Print*>(command);
    return print->GetExpression();
  }
  return nullptr;
}

// Format an object instance as "ClassName { field=val, ... }" for DAP hover/evaluate.
// Nested object fields show just the class name (one-level deep) to avoid recursion on cycles.
static std::wstring FormatObjectForDap(StackClass* klass, size_t* instance);

// Formats one raw slot for DAP hover/evaluate. 'nested' is a field of an object being shown.
static std::wstring FormatSlotForDap(ParamType type, bool is_bool, size_t value, bool nested)
{
  std::wstringstream wss;
  switch(type) {
  case CHAR_PARM:
    wss << (wchar_t)value;
    break;

  case INT_PARM:
    if(is_bool) {
      return value ? L"true" : L"false";
    }
    wss << (INT64_VALUE)value;
    break;

  case FLOAT_PARM: {
    double dval;
    memcpy(&dval, &value, sizeof(double));
    wss << dval;
    break;
  }

  case OBJ_PARM: {
    if(!value) {
      return L"Nil";
    }
    StackClass* klass = MemoryManager::GetClass((size_t*)value);
    if(!klass) {
      wss << L"object@0x" << std::hex << value;
    }
    else if(nested) {
      wss << klass->GetName();
    }
    else {
      return FormatObjectForDap(klass, (size_t*)value);
    }
    break;
  }

  case BYTE_ARY_PARM:
  case CHAR_ARY_PARM:
  case INT_ARY_PARM:
  case FLOAT_ARY_PARM:
  case OBJ_ARY_PARM:
    if(!value) {
      return L"Nil";
    }
    wss << L"[size=" << ((size_t*)value)[0] << L"]";
    break;

  case FUNC_PARM:
    return L"<function>";

  default:
    return L"<?>";
  }

  return wss.str();
}

static std::wstring FormatObjectForDap(StackClass* klass, size_t* instance)
{
  if(!klass || !instance) {
    return L"Nil";
  }

  std::wstringstream wss;
  wss << klass->GetName() << L" {";
  StackDclr** inst_dclrs = klass->GetInstanceDeclarations();
  const int inst_num = klass->GetNumberInstanceDeclarations();
  int inst_idx = 0;
  bool first = true;
  for(int j = 0; j < inst_num; j++) {
    StackDclr* idclr = inst_dclrs[j];
    if(!Runtime::IsCompilerName(idclr->name)) {
      if(!first) {
        wss << L", ";
      }
      first = false;
      const size_t ipos = idclr->name.find_last_of(L':');
      wss << (ipos == std::wstring::npos ? idclr->name : idclr->name.substr(ipos + 1)) << L"="
          << FormatSlotForDap(idclr->type, idclr->is_bool, instance[inst_idx], true);
    }

    inst_idx++;
    // A Float is ONE slot in the 64-bit layout; only funcs take two.
    if(idclr->type == FUNC_PARM) {
      inst_idx++;
    }
  }
  wss << L"}";
  return wss.str();
}

// Adds a watch from an expression string. The CLI builds these from a parsed
// `watch` command; DAP has only the text, so parse it the same way the
// expression evaluator does and keep the resulting Expression.
int Runtime::Debugger::AddDataWatch(const std::wstring& expr_str)
{
  if(expr_str.empty()) {
    return 0;
  }

  Expression* expression = ParseCondition(expr_str);
  if(!expression) {
    return 0;
  }

  WatchPoint* wp = new WatchPoint;
  wp->id = next_watch_id++;
  wp->expression = expression;
  wp->text = expr_str;
  wp->has_value = false;
  wp->is_float = false;
  wp->last_int = 0;
  wp->last_float = 0.0;
  std::lock_guard<std::recursive_mutex> guard(state_lock);
  watches.push_back(wp);
  SyncWatchWork();

  return wp->id;
}

void Runtime::Debugger::ClearDataWatches()
{
  std::lock_guard<std::recursive_mutex> guard(state_lock);
  for(std::list<WatchPoint*>::iterator iter = watches.begin(); iter != watches.end(); ++iter) {
    delete *iter;
  }
  watches.clear();
  SyncWatchWork();

  last_watch_text.clear();
  last_watch_old.clear();
  last_watch_new.clear();
}

std::vector<std::wstring> Runtime::Debugger::GetLoadedSourceFiles()
{
  std::vector<std::wstring> files;

  StackProgram* prog = DbgProgram(cur_program, loader);
  if(!prog) {
    return files;
  }

  StackClass** classes = prog->GetClasses();
  const long class_num = prog->GetClassNumber();
  for(long i = 0; i < class_num; ++i) {
    StackClass* klass = classes[i];
    // Only debug-compiled classes carry a usable file name.
    if(!klass || !klass->IsDebug()) {
      continue;
    }

    const std::wstring file_name = klass->GetFileName();
    if(file_name.empty()) {
      continue;
    }

    if(std::find(files.begin(), files.end(), file_name) == files.end()) {
      files.push_back(file_name);
    }
  }

  return files;
}

bool Runtime::Debugger::EvaluateForDapRaw(const std::wstring& expr_str, ParamType& out_type, size_t& out_value)
{
  out_type = OBJ_PARM;
  out_value = 0;

  if(!cur_frame) {
    return false;
  }

  Expression* expression = ParseCondition(expr_str);
  if(!expression) {
    return false;
  }

  is_error = false;
  EvaluateExpression(expression);
  if(is_error) {
    return false;
  }

  // Same guard as EvaluateForDap: only a REF_EXPR carries a declaration. This
  // sibling was missed, and HandleEvaluate calls it for every non-error result,
  // so evaluating '1 + 2' read a CalculatedExpression as a Reference.
  if(expression->GetExpressionType() != REF_EXPR) {
    return false;
  }
  // of an indexed array this is the element's type: an element taken for the array was read as an address
  if(!ReferenceType(static_cast<Reference*>(expression), out_type)) {
    return false;
  }
  out_value = (size_t)expression->GetIntValue();

  return true;
}

// Renders a value that is not a variable reference: a literal, or the result of
// a comparison or a calculation.
std::wstring Runtime::Debugger::FormatNonReferenceForDap(Expression* expression)
{
  switch(expression->GetExpressionType()) {
  case CHAR_STR_EXPR:
    return L'"' + static_cast<CharacterString*>(expression)->GetString() + L'"';

  case NIL_LIT_EXPR:
    return L"Nil";

  case BOOLEAN_LIT_EXPR:
  case AND_EXPR:
  case OR_EXPR:
  case EQL_EXPR:
  case NEQL_EXPR:
  case LES_EXPR:
  case GTR_EXPR:
  case LES_EQL_EXPR:
  case GTR_EQL_EXPR:
    return expression->GetIntValue() ? L"true" : L"false";

  case CHAR_LIT_EXPR: {
    std::wstringstream wss;
    wss << (wchar_t)expression->GetIntValue();
    return wss.str();
  }

  default: {
    std::wstringstream wss;
    if(expression->GetFloatEval()) {
      wss << expression->GetFloatValue();
    }
    else {
      wss << (INT64_VALUE)expression->GetIntValue();
    }
    return wss.str();
  }
  }
}

// Evaluate against a chosen stack frame. DAP's 'evaluate' carries a frameId and
// used to ignore it, so hovering a variable while a CALLER frame was selected
// silently read the top frame instead and reported someone else's value.
std::wstring Runtime::Debugger::EvaluateForDapInFrame(const std::wstring& expr_str, StackFrame* frame)
{
  StackFrame* saved = eval_frame;
  if(frame) {
    eval_frame = frame;
  }
  // errors go to the response's message, not to the console
  eval_error_message.clear();
  quiet_errors = true;
  const std::wstring result = EvaluateForDap(expr_str);
  quiet_errors = false;
  if(result == L"<error>" && eval_error_message.empty()) {
    eval_error_message = L"unknown variable (or no debug information available).";
  }
  // A failed lookup leaves is_error set. SetVariableForDap clears it before
  // restoring for the same reason: the flag is shared, and carrying it out of
  // here makes the NEXT evaluation fail for a reason that has nothing to do
  // with it -- which is what broke the '@' hover retry.
  is_error = false;
  eval_frame = saved;

  return result;
}

bool Runtime::Debugger::EvaluateForDapRawInFrame(const std::wstring& expr_str, StackFrame* frame,
                                                 ParamType& out_type, size_t& out_value)
{
  StackFrame* saved = eval_frame;
  if(frame) {
    eval_frame = frame;
  }
  quiet_errors = true;
  const bool ok = EvaluateForDapRaw(expr_str, out_type, out_value);
  quiet_errors = false;
  is_error = false;
  eval_frame = saved;

  return ok;
}

std::wstring Runtime::Debugger::EvaluateForDap(const std::wstring& expr_str)
{
  if(!cur_frame) {
    return L"<no frame>";
  }

  // Try the CLI expression evaluator first. The parser is quiet: its errors
  // become the evaluate response's message. Printed, they reached the debug
  // console as stray program output while the response claimed success.
  std::wstring cmd = L"?p " + expr_str;
  Parser parser(true);
  Command* command = parser.Parse(cmd);
  if(!command) {
    const std::vector<std::wstring>& errors = parser.GetErrors();
    eval_error_message = errors.empty() ? L"unable to parse the expression" : errors.front();
  }
  if(command && command->GetCommandType() == PRINT_COMMAND) {
    Print* print = static_cast<Print*>(command);
    Expression* expression = print->GetExpression();
    is_error = false;
    EvaluateExpression(expression);

    if(!is_error) {
      // Only a REF_EXPR carries a declaration. Every other shape -- a literal,
      // or an arithmetic/comparison result -- was static_cast to Reference* and
      // read through anyway, so 'p 1 + 2' in the debug console reinterpreted a
      // CalculatedExpression as a Reference. Now that true/false/Nil and string
      // literals parse, more shapes reach here, so this is answered directly.
      if(expression->GetExpressionType() != REF_EXPR) {
        return FormatNonReferenceForDap(expression);
      }

      Reference* reference = static_cast<Reference*>(expression);
      ParamType type;
      if(!ReferenceType(reference, type)) {
        return L"<error>";
      }
      size_t value = expression->GetIntValue();
      if(type == FLOAT_PARM) {
        const double float_value = expression->GetFloatValue();
        memcpy(&value, &float_value, sizeof(double));
      }
      // a Bool is an Int with a mark in the debug information; an element of a Bool[] is a Byte
      const bool is_bool = LastReference(reference)->GetDeclaration().is_bool;
      return FormatSlotForDap(type, is_bool, value, false);
    }
  }

  // Fallback: search frame declarations directly (handles inferred locals).
  // This must use the SELECTED frame, not cur_frame: reaching it after a caller
  // frame was chosen would otherwise answer from the top of the stack again,
  // undoing the frame selection for exactly the inferred locals that need it.
  // It matches the text as it was typed, so it asks for itself whether the name
  // is one the user can have.
  StackFrame* search_frame = eval_frame ? eval_frame : cur_frame;
  if(search_frame && search_frame->method && search_frame->mem && !IsCompilerName(expr_str)) {
    StackDclr** dclrs = search_frame->method->GetDeclarations();
    int dclrs_num = search_frame->method->GetNumberDeclarations();
    int offset = 1;
    if(search_frame->method->HasAndOr()) {
      offset++;
    }

    int mem_index = 0;
    for(int i = 0; i < dclrs_num; i++) {
      StackDclr* dclr = dclrs[i];

      // Match variable name (strip class prefix)
      const size_t name_pos = dclr->name.find_last_of(L':');
      if(!expr_str.empty() && dclr->name.compare(name_pos == std::wstring::npos ? 0 : name_pos + 1, std::wstring::npos, expr_str) == 0) {
        return FormatSlotForDap(dclr->type, dclr->is_bool, search_frame->mem[mem_index + offset], false);
      }

      mem_index++;
      // A Float is ONE slot in the 64-bit layout; only funcs take two.
      if(dclr->type == FUNC_PARM) {
        mem_index++;
      }
    }
  }

  return L"<error>";
}

// ============================================
// CLI mode
// ============================================

void Runtime::Debugger::Debug() {
  ColorInit();

  std::wcout << C(CLR_CYAN) << L"-------------------------------------" << C(CLR_RESET) << std::endl;
  std::wcout << C(CLR_BOLD) << L"Objeck " << VERSION_STRING << L" - Interactive Debugger" << C(CLR_RESET) << std::endl;
  std::wcout << C(CLR_CYAN) << L"-------------------------------------" << C(CLR_RESET) << std::endl << std::endl;

  if(!EndsWith(program_file_param, L".obe")) {
    program_file_param += L".obe";
  }

  if(FileExists(program_file_param, true) && DirectoryExists(base_path_param)) {
    std::wcout << L"loaded binary: '" << program_file_param << L"'" << std::endl;
    std::wcout << L"source file path: '" << base_path_param << L"'" << std::endl << std::endl;

    // clear arguments
    arguments.clear();
    arguments.push_back(L"obr");
    arguments.push_back(program_file_param);
  }
  else {
    std::wcerr << L"unable to load executable='" << program_file_param << "' at locate base path='" << base_path_param << L"'" << std::endl;
    exit(1);
  }

  // find starting file
  ClearReload();
  StackMethod* start = loader->GetStartMethod();
  if(start) {
    cur_file_name = start->GetClass()->GetFileName();
  }

  if(!args_param.empty()) {
    ProcessArgs(args_param);
  }

  // enter feedback loop
  while(true) {
    std::wstring line;
    ReadLine(line);
    // gdb-style: empty input repeats the previous command
    if(line.empty()) {
      line = last_cmd;
    }
    if(line.size() > 0) {
      ProcessCommand(line);
    }
  }
}

bool Runtime::SourceFile::Print(int start)
{
  const int window = 5;
  // checked before any window arithmetic: start + window * 2 overflows an int near INT_MAX
  if(start > (int)lines.size()) {
    return false;
  }

  int end = start + window * 2;
  start--;

  if(start >= end || start >= (int)lines.size()) {
    return false;
  }

  if(start - window > 0) {
    start -= window;
    end -= window;
  }
  else {
    start = 0;
    end = window * 2;
  }

  // find leading whitespace
  int leading = 160;
  for(int i = start; i < (int)lines.size() && i < (int)end; i++) {
    const std::wstring line = lines[i];
    int j = 0;
    while(j < (int)line.size() && (line[j] == L' ' || line[j] == L'\t')) {
      j++;
    }

    if(j != 0 && leading > j) {
      leading = j;
    }
  }

  for(int i = start; i < (int)lines.size() && i < (int)end; i++) {
    // trim leading whitespace
    std::wstring line = lines[i];
    const int line_size = (int)line.size();
    if(line_size > 0 && (line[0] == L' ' || line[0] == L'\t') && line_size > leading) {
      line = line.substr(leading);
    }

    const bool is_cur_line_num = i + 1 == cur_line_num;
    const bool is_break_point = debugger->FindBreak(i + 1);

    // Print line prefix (marker + line number) — ASCII only
    if(is_cur_line_num && is_break_point) {
      std::wcout << C(CLR_RED) << C(CLR_BOLD) << std::right << L"=>" << std::setw(window) << (i + 1) << L": " << C(CLR_RESET);
    }
    else if(is_cur_line_num) {
      std::wcout << C(CLR_YELLOW) << C(CLR_BOLD) << std::right << L"->" << std::setw(window) << (i + 1) << L": " << C(CLR_RESET);
    }
    else if(is_break_point) {
      std::wcout << C(CLR_RED) << std::right << L" #" << std::setw(window) << (i + 1) << L": " << C(CLR_RESET);
    }
    else {
      std::wcout << C(CLR_GRAY) << std::right << std::setw(window + 2) << (i + 1) << L": " << C(CLR_RESET);
    }
    std::wcout.flush();

    // Source line content, through wcout like everything else: on Windows
    // stdout is in _O_U8TEXT (see objeck_main), where narrow output is not
    // allowed and wide output reaches a console or a pipe correctly. Mixing
    // cout and wcout also caused buffering issues with expect-based capture.
    std::wcout << line << std::endl;
  }

  std::wcout.flush();
  return true;
}
