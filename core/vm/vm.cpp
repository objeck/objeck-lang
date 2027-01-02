/***************************************************************************
 * Starting point for the VM.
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

#include "vm.h"
#include <codecvt>

#define SUCCESS 0
#define USAGE_ERROR -1
// a program the loader refused (Loader::Load): obr exits 1, as when the loader
// called exit(1) itself
#define LOAD_ERROR 1

// The VM's line for a C++ exception that left the interpreter, or its setup:
// called from a catch, it rethrows to learn which. One copy, so the two places
// in Execute cannot drift (a spawned thread's are in ExecuteThreadBody,
// interpreter.cpp).
static void ReportEscapedException()
{
  try {
    throw;
  }
  catch(const std::bad_alloc&) {
    std::wcerr << L">>> virtual machine: out of memory <<<" << std::endl;
  }
  catch(const std::exception& e) {
    const std::string msg(e.what());
    std::wcerr << L">>> virtual machine: internal error: " << std::wstring(msg.begin(), msg.end()) << L" <<<" << std::endl;
  }
  catch(...) {
    std::wcerr << L">>> virtual machine: unexpected error <<<" << std::endl;
  }
}

// common execution point for all platforms
#ifdef _WIN32
int Execute(int argc, const char* argv[], bool is_stdio_binary, size_t gc_threshold)
#else
int Execute(int argc, const char* argv[], size_t gc_threshold)
#endif
{
  if(argc > 1) {
    wchar_t** commands = ProcessCommandLine(argc, argv);

    Loader loader(argc, commands);
    try {
      if(!loader.Load()) {
        // the loader's own message, and the status its exit(1) used to give
        std::wcerr << loader.GetError() << std::flush;
        CleanUpCommandLine(argc, commands);
        return LOAD_ERROR;
      }
    }
    catch(const std::exception& e) {
      const std::string msg(e.what());
      std::wcerr << L">>> load error: " << std::wstring(msg.begin(), msg.end()) << L" <<<" << std::endl;
      CleanUpCommandLine(argc, commands);
      return USAGE_ERROR;
    }
    catch(...) {
      std::wcerr << L">>> load error: unable to load program <<<" << std::endl;
      CleanUpCommandLine(argc, commands);
      return USAGE_ERROR;
    }

    // OBJECK_VERIFY_ONLY=1: load and verify the program, then stop without running
    // it. For checking that a program is accepted (or refused) without its side
    // effects: the loader's tests and the fuzz tools (docs/SECURITY_MODEL.md).
    {
#ifdef _WIN32
      char* value = nullptr;
      size_t length = 0;
      const bool verify_only = _dupenv_s(&value, &length, "OBJECK_VERIFY_ONLY") == 0 && value && strcmp(value, "1") == 0;
      free(value);
#else
      const char* value = getenv("OBJECK_VERIFY_ONLY");
      const bool verify_only = value && strcmp(value, "1") == 0;
#endif
      if(verify_only) {
        CleanUpCommandLine(argc, commands);
        return SUCCESS;
      }
    }

    // execute
    size_t* stack_pos = new size_t;
    (*stack_pos) = 0;

#ifdef _TIMING
    clock_t start = clock();
#endif
    // start the interpreter...
#ifdef _WIN32
    Runtime::StackInterpreter::SetBinaryStdio(is_stdio_binary);
#endif
    // The interpreter's call stack and operand stack are reserved here
    // (call_stack.h), and under a memory or address-space limit the reservation
    // throws. It is reported as the same failure during the run is. No program
    // thread exists yet, so there is nothing to stop before the loader frees the
    // program.
    Runtime::StackInterpreter* intpr = nullptr;
    size_t* op_stack = nullptr;
    try {
      intpr = new Runtime::StackInterpreter(Loader::GetProgram(), gc_threshold);
      // reserved with the interpreter's call stack, which owns it (call_stack.h)
      op_stack = intpr->GetOpStack();
    }
    catch(...) {
      ReportEscapedException();
      delete stack_pos;
      CleanUpCommandLine(argc, commands);
      return USAGE_ERROR;
    }
    Runtime::StackInterpreter::AddThread(intpr);

    // SUCCESS, or USAGE_ERROR when an exception left the interpreter. Either way
    // the program is over and what follows is the one way out: the catch used to
    // return on the spot, and `loader` then freed the program with every thread
    // the program had started still running in it.
    int status = SUCCESS;
    try {
      intpr->Execute(op_stack, stack_pos, 0, loader.GetProgram()->GetInitializationMethod(), nullptr, false);
    }
    catch(...) {
      ReportEscapedException();
      status = USAGE_ERROR;
    }

    // Quiesce any still-running VM threads (e.g. web-server request workers)
    // before `loader` destructs and frees the program. Otherwise a worker can be
    // mid auto-JIT (PatchCallSites walking the class tables) while ~StackProgram
    // frees them -> use-after-free crash at exit. Halt the others (not `intpr`,
    // which is this thread) and wait briefly for them to unwind and deregister.
    StackProgram::StopSignalDispatch();
    Runtime::StackInterpreter::HaltAllExcept(intpr);
    const bool threads_drained = Runtime::StackInterpreter::WaitForThreadsToDrain(intpr, 2000);
    // a test hook: silent unless OBJECK_THREAD_FAULT_STATS is set
    Runtime::StackInterpreter::ReportThreadFaultRegistry();
    const bool vm_threads_stopped = StackProgram::WaitSignalDispatchIdle(2000) && threads_drained;
    if(!vm_threads_stopped) {
      // A thread did not drain -- it is parked in a blocking syscall (a server
      // thread in accept(), a reader in recv()) where it cannot observe Halt, and
      // it is still live. Do not free the program out from under it: anything that
      // later wakes it -- on Windows the WSACleanup that used to run on the way
      // out of win_main -- would send it executing against a freed StackProgram.
      // Leak the image instead and let process teardown reclaim it.
      loader.Abandon();
    }
    else {
      // The program is over and no other VM thread runs: stop the threads the
      // native libraries started before the return from main runs exit() (see
      // UnloadNativeLibrariesAtExit). With a VM thread still live it is skipped,
      // as that thread may be inside one of those libraries. What the program printed
      // goes out first: a library's teardown may end the process (FlushOutputStreams)
      FlushOutputStreams();
      UnloadNativeLibrariesAtExit();
    }

    if(status != SUCCESS && !vm_threads_stopped) {
      // The run failed and a VM thread is still live (compiled code does not
      // observe Halt, nor does a thread parked in a syscall). Returning runs
      // exit(), whose teardown would run under that thread: the rule VmExit
      // follows for an error on any other path (#877) is to flush what the
      // program wrote and end the process without teardown. The status is the
      // one each entry point gives a failed run: 1 on POSIX (posix_main.cpp
      // turns Execute's -1 into it), -1 on Windows.
#ifdef _WIN32
      MemoryManager::EndProcess(status, false);
#else
      MemoryManager::EndProcess(1, false);
#endif
    }

#ifdef _DEBUG
    std::wcout << L"# final std::stack: pos=" << (*stack_pos) << L" #" << std::endl;
    if((*stack_pos) > 0) {
      for(int i = 0; i < (*stack_pos); ++i) {
        std::wcout << L"dump: value=" << op_stack[i] << std::endl;
      }
    }
#endif

    if(!vm_threads_stopped) {
      // A VM thread is still live, and not only one parked in a syscall: compiled
      // code does not observe Halt, so a thread in a compiled loop runs on through
      // the wait above. Returning from here runs exit(), whose teardown (static
      // destructors, the C runtime's own) would then run under that thread: two
      // threads printing in a compiled loop when Main returned ended the process
      // with an access violation, or the runtime's fast-fail, in about half the runs on
      // Windows x64. It is the rule VmExit already follows for an error or
      // Runtime->Exit with another thread registered (#877): flush what the
      // program wrote and end the process without teardown.
      MemoryManager::EndProcess(SUCCESS, false);
    }

#ifdef _SANITIZE
#ifdef _DEBUG
    std::wcout << L"# final std::stack: pos=" << (*stack_pos) << L" #" << std::endl;
    if((*stack_pos) > 0) {
      for(int i = 0; i < (*stack_pos); ++i) {
        std::wcout << L"dump: value=" << *(stack_pos + 1) << std::endl;
      }
    }
    assert(!(*stack_pos));
#endif


    Runtime::StackInterpreter::RemoveThread(intpr);
    Runtime::StackInterpreter::HaltAll();

    MemoryManager::Clear();

    delete intpr;
    intpr = nullptr;
#endif

    // clean up (the operand stack goes with the interpreter's call stack)
    op_stack = nullptr;

    delete stack_pos;
    stack_pos = nullptr;

#ifdef _TIMING
    clock_t end = clock();
    std::wcout << L"---------------------------" << std::endl;
    std::wcout << L"CPU Time: " << (double)(end - start) / CLOCKS_PER_SEC << L" second(s)." << std::endl;
#endif

    CleanUpCommandLine(argc, commands);

    return status;
  }
  else {
    return USAGE_ERROR;
  }
}

wchar_t** ProcessCommandLine(int &argc, const char* argv[])
{
  bool is_response_file = 0;

  wchar_t** wide_args = new wchar_t* [argc];
  for(int i = 0; i < argc; ++i) {
    // decoded as UTF-8, not widened byte by byte: each byte of a non-ASCII
    // argument (the program's path, or one of its args) became a character of
    // its own, sign-extended through a signed char
    const std::wstring arg = ArgumentToUnicode(argv[i]);
    const size_t len = arg.size();
    wchar_t* wide_arg = new wchar_t[len + 1];
    std::char_traits<wchar_t>::copy(wide_arg, arg.c_str(), len);
    wide_arg[len] = L'\0';

    if(argc == 3 && wcslen(wide_arg) > 0 && wide_arg[0] == L'@') {
      is_response_file = true;
    }
    wide_args[i] = wide_arg;
  }

  if(is_response_file) {
    // skip '@'
    std::string text;
    const int error = ReadWholeFile(wide_args[2] + 1, text);
    // no such file: the argument is not the name of one, and is passed as it is. A file that is
    // there and cannot be read whole is an error, not fewer arguments
    if(error && error != ENOENT && error != ENOTDIR && error != EINVAL && error != ENAMETOOLONG) {
      std::wcerr << L"Unable to read the argument file: '" << (wide_args[2] + 1) << L"'" << std::endl;
      VmExit(1);
    }

    if(!error) {
      // The text is UTF-8 on every system. Bytes that are not are refused: they became U+FFFD on
      // Windows, and an empty argument elsewhere. The mark some editors put before UTF-8 text is not
      // part of the first argument.
      const size_t invalid = FindInvalidUtf8(text);
      if(invalid != std::string::npos) {
        std::wcerr << L"Unable to read the argument file: invalid UTF-8 at byte " << (invalid + 1) << L": '"
          << (wide_args[2] + 1) << L"'" << std::endl;
        VmExit(1);
      }
      if(text.compare(0, 3, "\xEF\xBB\xBF") == 0) {
        text.erase(0, 3);
      }
      std::istringstream file_in(text);
      constexpr int ARG_OFFSET = 2;

      // copy vm and file parameters
      wchar_t* vm_name = wide_args[0];
      wchar_t* file_name = wide_args[1];
      wchar_t* file_name_at = wide_args[2];

      delete[] wide_args;
      wide_args = nullptr;

      // copy file parameters
      std::string line;
      std::vector<std::wstring> file_line_params;
      // A line ends in LF or CR LF, on every system, and the last one may end with the file. Every
      // other byte is the argument's: a CR anywhere else, one that ends the file included, and 0x1A,
      // which ended the file where the C library read it as text (Windows). A NUL cannot be in one.
      if(text.find('\0') != std::string::npos) {
        std::wcerr << L"The argument file holds a NUL byte: '" << (file_name_at + 1) << L"'" << std::endl;
        VmExit(1);
      }
      while(std::getline(file_in, line)) {
        // at the end of the file there was no LF for the CR to belong to
        if(!file_in.eof() && !line.empty() && line.back() == '\r') {
          line.pop_back();
        }
        file_line_params.push_back(BytesToUnicode(line));
      }

      // rebuilt command line with file parameters
      wide_args = new wchar_t*[file_line_params.size() + ARG_OFFSET];
      wide_args[0] = vm_name;
      wide_args[1] = file_name;

      const size_t response_file_size = file_line_params.size();
      for(size_t i = 0; i < response_file_size; ++i) {
        const std::wstring file_line_arg = file_line_params[i];
        wchar_t* wide_arg = new wchar_t[file_line_arg.size() + 1];
        // with its end: wcsncpy wrote none on POSIX, and the argument went on into whatever followed
        std::char_traits<wchar_t>::copy(wide_arg, file_line_arg.c_str(), file_line_arg.size() + 1);
        wide_args[i + ARG_OFFSET] = wide_arg;
      }
      argc = (int)response_file_size + ARG_OFFSET;
    }
  }

  return wide_args;
}

void CleanUpCommandLine(const int argc, wchar_t** wide_args)
{
  for(int i = 0; i < argc; ++i) {
    wchar_t* wide_arg = wide_args[i];
    delete[] wide_arg;
    wide_arg = nullptr;
  }

  delete[] wide_args;
  wide_args = nullptr;
}

// Also built for _MSYS2: the debugger (obd) compiles posix_main.cpp, which calls
// this, with _WIN32 defined (see vm.h).
#if !defined(_WIN32) || defined(_MSYS2)
// std::locale's constructor throws for a name the C++ library cannot build,
// and both POSIX entry points called it unguarded on whatever setlocale
// returned, so obr exited before the program ran. Two names get there: on
// macOS, the per-category composite the C library reports when only LC_CTYPE
// is set ("C/C.UTF-8/C/C/C/C" -- what Python 3 puts in every child's
// environment when LANG is unset, PEP 538), which libc++ cannot parse even
// though the C library set every category from it; and NULL, when the
// environment names a locale the system lacks (LANG=xx_YY.bogus) and no UTF-8
// locale could be substituted. Each candidate is tried in turn: the name
// itself; the LC_CTYPE category alone, which is the one that decides how wide
// characters are written and the one the composite was hiding; the UTF-8
// locales; and last the classic locale with a UTF-8 converter, which needs no
// locale data at all and so cannot fail. glibc names its composites
// "LC_CTYPE=C.UTF-8;LC_NUMERIC=C;..." and libstdc++ constructs from that form,
// so Linux takes the first candidate, as before.
std::locale ConsoleLocale(const char* name)
{
  std::string candidates[4];
  size_t count = 0;
  if(name) {
    candidates[count++] = name;
    // the C library accepted the environment, so its LC_CTYPE is what was asked for
    const char* ctype = setlocale(LC_CTYPE, nullptr);
    if(ctype) {
      candidates[count++] = ctype;
    }
  }
  candidates[count++] = "C.UTF-8";
  candidates[count++] = "en_US.UTF-8";

  // Only the candidate's character conversion is taken (the ctype category,
  // which carries codecvt): the rest stays classic. Imbuing the whole locale
  // gave wcout its digit grouping, so under en_US.UTF-8 an Int printed as
  // "9,000" on macOS and Linux.
  for(size_t i = 0; i < count; ++i) {
    try {
      return std::locale(std::locale::classic(), std::locale(candidates[i].c_str()), std::locale::ctype);
    }
    catch(const std::runtime_error&) {
      // not one this C++ library can build; the next is coarser
    }
  }

  // std::codecvt_utf8 is deprecated since C++17 with nothing standard in its
  // place for this use; the MSYS2 build above imbues its sibling already
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
  return std::locale(std::locale::classic(), new std::codecvt_utf8<wchar_t>);
#pragma GCC diagnostic pop
}

// Shared by posix_main.cpp (obr) and the debugger, which hosts the VM in-process.
void InitUtf8Console()
{
  // _DEBUGGER: the VM objects linked into obd are built without an architecture
  // define (Makefile.amd64.obd), and obd is 64-bit only; without it the
  // debugger fell to the 32-bit branch below, whose en_US.utf8 is not on every system
#if defined(_X64) || defined(_ARM64) || defined(_DEBUGGER)
  // setlocale returns a pointer into libc's internal buffer that the next
  // setlocale call (including the one inside ConsoleLocale) may overwrite, so
  // the name is copied before it is used again.
  const char* current = setlocale(LC_ALL, "");
  std::string locale_name(current ? current : "");
  bool have_locale = current != nullptr;
  // Bytecode string literals are UTF-8. If the ambient locale is not UTF-8
  // (e.g. LANG unset -> "C"), they can neither be decoded (BytesToUnicode ->
  // mbstowcs, at load) nor printed (wcout), so obr aborts with
  // ">>> Unable to read unicode std::string <<<". Switch to a UTF-8 locale:
  // "C.UTF-8" is always present on glibc and keeps '.' as the decimal
  // separator (LC_NUMERIC unchanged for float output); "UTF-8" is the macOS
  // spelling. An ambient UTF-8 locale is left untouched.
  {
    if(locale_name.find("UTF-8") == std::string::npos && locale_name.find("utf8") == std::string::npos &&
       locale_name.find("UTF8") == std::string::npos) {
      const char* utf8 = setlocale(LC_ALL, "C.UTF-8");
      if(!utf8) { utf8 = setlocale(LC_ALL, "en_US.UTF-8"); }
      if(!utf8) { utf8 = setlocale(LC_ALL, "UTF-8"); }  // macOS
      if(utf8) { locale_name = utf8; have_locale = true; }
    }
  }
  // Built by ConsoleLocale, which never throws: libc++ on macOS refuses the
  // per-category composite the C library returns when only LC_CTYPE is set
  // ("C/C.UTF-8/C/C/C/C", what Python 3 hands every child when LANG is unset),
  // and std::locale's constructor threw out of here with obr exiting before
  // the program ran.
  std::locale lollocale = ConsoleLocale(have_locale ? locale_name.c_str() : nullptr);
  setlocale(LC_ALL, have_locale ? locale_name.c_str() : nullptr);
  std::wcout.imbue(lollocale);
#ifdef __APPLE__
  // the facet lollocale carries stops the stream for good at a NUL, and wcerr's does too
  ImbueConsole(lollocale);
#endif
#else
  setlocale(LC_ALL, "en_US.utf8");
#endif
}
#endif

// Only win_main.cpp calls SetEnv; posix_main.cpp does its own setup and
// shares ConsoleLocale with the branches below.
void SetEnv() {
#ifdef _WIN32
#ifdef _MSYS2_CLANG
  std::ios_base::sync_with_stdio(false);
  std::locale utf8(std::locale(), new std::codecvt_utf8_utf16<wchar_t>);
  std::wcout.imbue(utf8);
  std::wcin.imbue(utf8);
#else
  SetConsoleCP(CP_UTF8);
  SetConsoleOutputCP(CP_UTF8);

  if (_setmode(_fileno(stdin), _O_U8TEXT) < 0) {
    std::wcerr << "Unable to initialize I/O subsystem" << std::endl;
    VmExit(1);
  }
  Runtime::StackInterpreter::AllowStdInByteSwitch();

  if (_setmode(_fileno(stdout), _O_U8TEXT) < 0) {
    std::wcerr << "Unable to initialize I/O subsystem" << std::endl;
    VmExit(1);
  }
#endif
#else
#if defined(_X64)
  // copy: ConsoleLocale calls setlocale again, invalidating the returned pointer
  const char* current = setlocale(LC_ALL, "");
  const std::string locale_name(current ? current : "");
  const char* locale = current ? locale_name.c_str() : nullptr;
  std::locale lollocale = ConsoleLocale(locale);
  std::setlocale(LC_ALL, locale);
  std::wcout.imbue(lollocale);
#elif defined(_ARM64)
  // copy: ConsoleLocale calls setlocale again, invalidating the returned pointer
  const char* current = setlocale(LC_ALL, "");
  const std::string locale_name(current ? current : "");
  const char* locale = current ? locale_name.c_str() : nullptr;
  std::locale lollocale = ConsoleLocale(locale);
  std::setlocale(LC_ALL, locale);
  std::wcout.imbue(lollocale);
  std::setlocale(LC_ALL, "en_US.utf8");
#else
  setlocale(LC_ALL, "en_US.utf8");
#endif
#endif
}
