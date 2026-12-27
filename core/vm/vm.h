/***************************************************************************
* Defines the VM execution model.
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

#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#endif
#include "common.h"
#include "loader.h"
#include "interpreter.h"
#include <clocale>
#include <locale>
#ifdef __APPLE__
#include <codecvt>
#include <iostream>
#endif

extern "C"
{
#ifdef _WIN32
  __declspec(dllexport) int Execute(int argc, const char* argv[], bool is_stdio_binary, size_t gc_threshold);
#else
  int Execute(int argc, const char* argv[], size_t gc_threshold);
#endif
}

wchar_t** ProcessCommandLine(int &argc, const char* argv[]);
void CleanUpCommandLine(const int argc, wchar_t** wide_args);
void SetEnv();
// posix_main.cpp calls it, and the MSYS2 debugger build (obd) compiles
// posix_main.cpp with _WIN32 AND _MSYS2 defined -- so _MSYS2 needs it too.
#if !defined(_WIN32) || defined(_MSYS2)
// The locale std::wcout converts wide characters through, built from what
// setlocale(LC_ALL, "") returned (NULL included). Never throws: a name the C++
// library cannot construct falls back to one it can (see vm.cpp).
std::locale ConsoleLocale(const char* name);

// Puts the process in a UTF-8 locale and gives std::wcout the converter that
// writes wide characters as UTF-8. obr, and every tool that hosts the VM (the
// debugger), calls it first: with LANG unset the locale is "C", where a
// program's non-ASCII literal can neither be decoded nor printed.
void InitUtf8Console();
#ifdef __APPLE__
// libc++'s wide console streams convert one character at a time and stay failed, writing
// nothing more, when that fails. The locale's converter takes nothing from a NUL, and
// codecvt_utf8 refuses what UTF-8 cannot hold: this writes a NUL as it is, and U+FFFD for a
// lone surrogate or a value past U+10FFFF
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
class ConsoleCodecvt : public std::codecvt_utf8<wchar_t> {
protected:
  result do_out(state_type& state, const wchar_t* from, const wchar_t* from_end, const wchar_t*& from_next,
                char* to, char* to_end, char*& to_next) const override {
    from_next = from;
    to_next = to;
    while(from_next < from_end) {
      const uint32_t code = static_cast<uint32_t>(*from_next);
      const wchar_t next = (code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) ? L'\xFFFD' : *from_next;
      const wchar_t* used = nullptr;
      char* end = nullptr;
      const result status = std::codecvt_utf8<wchar_t>::do_out(state, &next, &next + 1, used, to_next, to_end, end);
      if(status != ok) {
        return status;
      }
      to_next = end;
      ++from_next;
    }
    return ok;
  }
};
#pragma GCC diagnostic pop

// std::wcout, in the locale given, and std::wcerr get the converter above. In this header
// because obi needs it too and cannot link vm.cpp, which has a SetEnv of its own
inline void ImbueConsole(const std::locale& out)
{
  std::wcout.imbue(std::locale(out, new ConsoleCodecvt));
  std::wcerr.imbue(std::locale(std::wcerr.getloc(), new ConsoleCodecvt));
}
#endif
#endif
