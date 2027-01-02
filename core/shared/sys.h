/***************************************************************************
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

// define windows type
#if defined(_WIN32)
#include <windows.h>
#include <stdint.h>
#include <fcntl.h>
#include <io.h>
#include <share.h>
#endif

#if !defined(_WIN32)
#include <dirent.h>
#include <unistd.h>
#include <sys/stat.h>
#include <limits.h>
#include <stdlib.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#endif

#include <math.h>
#include <zlib.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <iostream>
#include <fstream>
#include <string>
#include <vector>
#include <map>
#include <stdint.h>

#include "logger.h"
#include "utf8_args.h"

// memory size for local stack frames: the locals a method may declare, in
// bytes (the compiler's limit on mem_size)
#define LOCAL_SIZE 768
// an interpreter frame's buffer: those locals plus the two words ahead of
// them, mem[0] the instance and mem[1] the and/or temporary (local id 0)
#define FRAME_MEM_SIZE (LOCAL_SIZE + 2 * sizeof(size_t))
#define INT_VALUE int32_t
#define INT64_VALUE int64_t
#define FLOAT_VALUE double
#define COMPRESS_BUFFER_LIMIT 2 << 28 // 512 MB

#define SMALL_BUFFER_MAX 1024
#define MID_BUFFER_MAX 8192
#define LARGE_BUFFER_MAX 32768

namespace instructions {
  // vm types
  enum MemoryType {
    NIL_TYPE = 1000,
    BYTE_ARY_TYPE,
    CHAR_ARY_TYPE,
    INT_TYPE,
    FLOAT_TYPE,
    FUNC_TYPE,
    // An Int[] (GC roots phase 6): its elements are never references, so the
    // collector neither marks nor relocates them. INT_TYPE stays the tag of an
    // object array, and of an Int array a native or a trap allocates, which
    // the collector scans as it always did.
    INT_ARY_TYPE
  };

  // garbage types
  enum ParamType {
    CHAR_PARM = -1500,
    INT_PARM,
    FLOAT_PARM,
    BYTE_ARY_PARM,
    CHAR_ARY_PARM,
    INT_ARY_PARM,
    FLOAT_ARY_PARM,
    OBJ_PARM,
    OBJ_ARY_PARM,
    FUNC_PARM,
  };

  // A program built with debug symbols writes a Bool local, parameter or field as INT_PARM plus this, so a debugger
  // can show it as true or false and not as 0 or 1. Only the loader and the linker see it: they take it off, and
  // the type everything else works with is INT_PARM, as it always was.
  const int BOOL_PARM_MARK = 100;

  // What a program writes beside an object's or an object array's declaration, and
  // for a method that returns one, when it is not the id of a class:
  // the declaration does not say (a type parameter, a jagged array's row, a
  // temporary that holds objects of several classes)
  const int DCLR_CLASS_UNSAID = -1;
  // a class the program does not hold, as nothing in it makes or calls one: the
  // only value such a variable can have is Nil
  const int DCLR_CLASS_ABSENT = -2;
  // (a method's return only) an enum, which is an Int
  const int DCLR_CLASS_ENUM = -3;
  // from here down, the types a program lists after its classes: a generic class with
  // its type arguments, or a type parameter
  const int DCLR_TYPE_FIRST = -16;

  // the most type parameters a class record may say a class has
  const int MAX_TYPE_PARAMETERS = 64;
}

/**
 * Hashes a UTF-8 Unicode string
 */
inline size_t HashString(const wchar_t* char_ary, const size_t char_ary_pos) {
  if(!char_ary || !char_ary_pos) {
    return 0;
  }

  size_t hash = 14695981039346656037ull; // FNV offset basis (64-bit)

  for(size_t i = 0; i < char_ary_pos; ++i) {
    hash ^= static_cast<size_t>(char_ary[i]);
    hash *= 1099511628211ull; // FNV prime (64-bit)
  }

  return hash;
}

inline size_t HashString(const wchar_t* char_ary) {
  return HashString(char_ary, wcslen(char_ary));
}

/**
 * Decodes the UTF-8 character at the start of 'in' and returns its size in bytes, or 0 if the bytes
 * there are not one: a stray or unknown byte, a sequence cut short, an overlong form, a surrogate, or a
 * code point above U+10FFFF. The rule is the same on every system.
 */
inline size_t Utf8Character(const char* in, size_t len, char32_t &cp) {
  const unsigned char* b = reinterpret_cast<const unsigned char*>(in);
  if(!len) {
    return 0;
  }

  size_t size;
  char32_t least;   // the smallest code point that needs this many bytes
  if(b[0] < 0x80) {
    cp = b[0];
    return 1;
  }
  else if((b[0] & 0xE0) == 0xC0) {
    size = 2; least = 0x80; cp = b[0] & 0x1F;
  }
  else if((b[0] & 0xF0) == 0xE0) {
    size = 3; least = 0x800; cp = b[0] & 0x0F;
  }
  else if((b[0] & 0xF8) == 0xF0) {
    size = 4; least = 0x10000; cp = b[0] & 0x07;
  }
  else {
    return 0;
  }

  if(len < size) {
    return 0;
  }
  for(size_t i = 1; i < size; ++i) {
    if((b[i] & 0xC0) != 0x80) {
      return 0;
    }
    cp = (cp << 6) | (b[i] & 0x3F);
  }

  return cp < least || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF) ? 0 : size;
}

/**
 * The index of the first byte that is not part of a UTF-8 character, or npos if the text is UTF-8.
 * For text that has to be refused: BytesToUnicode puts U+FFFD in the place of such bytes.
 */
inline size_t FindInvalidUtf8(const std::string &in) {
  char32_t cp;
  for(size_t i = 0; i < in.size();) {
    const size_t size = Utf8Character(in.data() + i, in.size() - i, cp);
    if(!size) {
      return i;
    }
    i += size;
  }

  return std::string::npos;
}

#ifndef _WIN32
/**
 * Locale-independent UTF-8 <-> wide conversion (POSIX wchar_t is 32-bit, so it
 * holds any Unicode code point). Replaces mbstowcs()/wcstombs(), which decode
 * per the process LC_CTYPE and therefore reject every non-ASCII byte when the
 * ambient locale is "C"/"POSIX" (e.g. LANG unset). Strict: malformed input
 * (truncated/overlong sequences, surrogates, out-of-range) fails, matching the
 * behavior mbstowcs already had in a correct UTF-8 locale.
 */
inline bool Utf8ToWide(const char* in, size_t len, std::wstring& out) {
  size_t i = 0;
  while(i < len) {
    char32_t cp;
    const size_t size = Utf8Character(in + i, len - i, cp);
    if(!size) {
      return false;
    }
    out.push_back(static_cast<wchar_t>(cp));
    i += size;
  }
  return true;
}

inline bool WideToUtf8(const wchar_t* in, size_t len, std::string& out) {
  for(size_t i = 0; i < len; ++i) {
    const char32_t cp = static_cast<char32_t>(in[i]);
    if(cp < 0x80) {
      out.push_back(static_cast<char>(cp));
    }
    else if(cp < 0x800) {
      out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    else if(cp < 0x10000) {
      if(cp >= 0xD800 && cp <= 0xDFFF) { return false; }    // unpaired surrogate
      out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    else if(cp <= 0x10FFFF) {
      out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    else {
      return false;                                         // out of Unicode range
    }
  }
  return true;
}

/**
 * UTF-8 to wide for text that has to be kept: bytes that are not UTF-8 become U+FFFD and everything
 * around them is still decoded. It never fails. The strict Utf8ToWide above gave nothing at all for
 * text with one such byte, so a line of Latin-1 read from a file or a socket came back empty here
 * and with U+FFFD in it on Windows.
 *
 * Where the U+FFFD go is what MultiByteToWideChar(CP_UTF8, 0, ...) does (Windows 11, held to it
 * over every string of one to three bytes and 69 million longer ones), so the same bytes are the same
 * number of characters on every system:
 *  - a byte that starts nothing (a lone continuation byte 80..BF, C0, C1, F5..FF) is one U+FFFD;
 *  - a lead byte and the continuation bytes after it that can still belong to its character are
 *    one U+FFFD when the character is not finished: cut short by the end of the text or by a byte
 *    that does not continue it, which is then decoded on its own (E2 82 41 is U+FFFD, 'A');
 *  - after E0, ED, F0 and F4 the second byte has a narrower range (an overlong form, a
 *    surrogate, a value past U+10FFFF). A continuation byte outside it is taken with the lead
 *    byte, the two are one U+FFFD, and each byte after that is on its own: E0 80 80 is two,
 *    ED A0 80 is two, F0 80 80 80 and F4 90 80 80 are three.
 * A zero byte is the character U+0000.
 */
inline void Utf8ToWideLossy(const char* in, size_t len, std::wstring& out) {
  const unsigned char* b = reinterpret_cast<const unsigned char*>(in);
  out.reserve(out.size() + len);
  size_t i = 0;
  while(i < len) {
    const unsigned char lead = b[i];
    if(lead < 0x80) {
      out.push_back(static_cast<wchar_t>(lead));
      ++i;
      continue;
    }

    size_t whole;
    char32_t cp;
    if(lead >= 0xC2 && lead <= 0xDF) {
      whole = 2; cp = lead & 0x1F;
    }
    else if(lead >= 0xE0 && lead <= 0xEF) {
      whole = 3; cp = lead & 0x0F;
    }
    else if(lead >= 0xF0 && lead <= 0xF4) {
      whole = 4; cp = lead & 0x07;
    }
    else {
      out.push_back(static_cast<wchar_t>(0xFFFD));
      ++i;
      continue;
    }

    size_t have = 1;
    while(have < whole && i + have < len) {
      unsigned char lo = 0x80;
      unsigned char hi = 0xBF;
      if(have == 1) {
        if(lead == 0xE0) { lo = 0xA0; }
        else if(lead == 0xED) { hi = 0x9F; }
        else if(lead == 0xF0) { lo = 0x90; }
        else if(lead == 0xF4) { hi = 0x8F; }
      }
      const unsigned char next = b[i + have];
      if(next < lo || next > hi) {
        // a second byte that is a continuation byte, and not one this lead byte can have
        if(have == 1 && (next & 0xC0) == 0x80) {
          have = 2;
        }
        break;
      }
      cp = (cp << 6) | (next & 0x3F);
      ++have;
    }
    // (after the narrow second byte 'whole' is 3 or 4, so two bytes are never a whole character)
    out.push_back(static_cast<wchar_t>(have == whole ? cp : 0xFFFD));
    i += have;
  }
}

/**
 * Wide to UTF-8 for text that has to be kept: a character that has no UTF-8 form (half of a
 * surrogate pair, a value past U+10FFFF) is written as U+FFFD, EF BF BD, and the rest of the
 * text with it. It never fails. The strict WideToUtf8 above gave nothing for text with one such
 * character, so a String holding one was written to a file or a socket as no bytes at all here,
 * and with EF BF BD in its place on Windows (WideCharToMultiByte). A high half followed by its
 * low half is the character the two spell, as on Windows, where that is what a String holds.
 */
inline void WideToUtf8Lossy(const wchar_t* in, size_t len, std::string& out) {
  for(size_t i = 0; i < len; ++i) {
    char32_t cp = static_cast<char32_t>(in[i]);
    if(cp >= 0xD800 && cp <= 0xDBFF && i + 1 < len) {
      const char32_t low = static_cast<char32_t>(in[i + 1]);
      if(low >= 0xDC00 && low <= 0xDFFF) {
        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
        ++i;
      }
    }
    if((cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF) {
      cp = 0xFFFD;
    }
    const wchar_t one = static_cast<wchar_t>(cp);
    WideToUtf8(&one, 1, out);
  }
}

/**
 * True when every character has a UTF-8 form: for a writer that has to refuse the others, as the
 * strict WideToUtf8 does, where UnicodeToBytes now writes U+FFFD for them.
 */
inline bool HasUtf8Form(const wchar_t* in, size_t len) {
  for(size_t i = 0; i < len; ++i) {
    const char32_t cp = static_cast<char32_t>(in[i]);
    if((cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF) {
      return false;
    }
  }
  return true;
}
#endif

/**
 * Converts UTF-8 bytes a
 * Unicode string
 */
inline bool BytesToUnicode(const std::string &in, std::wstring &out) {
#ifdef _WIN32
  // allocate space
  const int wsize = MultiByteToWideChar(CP_UTF8, 0, in.c_str(), -1, nullptr, 0);
  if(wsize == 0) {
    return false;
  }
  wchar_t* buffer = new wchar_t[wsize];

  // convert
  const int check = MultiByteToWideChar(CP_UTF8, 0, in.c_str(), -1, buffer, wsize);
  if(check == 0) {
    delete[] buffer;
    buffer = nullptr;
    return false;
  }

  // create string
  out.append(buffer, static_cast<std::basic_string<wchar_t, std::char_traits<wchar_t>, std::allocator<wchar_t>>::size_type>(wsize) - 1);

  // clean up
  delete[] buffer;
  buffer = nullptr;
#else
  // Locale-independent UTF-8 decode (mbstowcs honors LC_CTYPE and fails outside
  // a UTF-8 locale, e.g. when LANG is unset). Bytes that are not UTF-8 are U+FFFD,
  // placed as the Windows call above places them: the text was dropped whole.
  Utf8ToWideLossy(in.data(), in.size(), out);
#endif

  return true;
}

inline std::wstring BytesToUnicode(const std::string &in) {
  std::wstring out;
  if(BytesToUnicode(in, out)) {
    return out;
  }

  return L"";
}

/**
 * Converts UTF-8 bytes to a Unicode character
 */
inline bool BytesToCharacter(const std::string &in, wchar_t &out) {
  std::wstring buffer;
  if(!BytesToUnicode(in, buffer)) {
    return false;
  }

  if(buffer.size() != 1) {
#if defined(_ARM64) && defined(_OSX)
    // Decode the UTF-8 input as a single code point. Replaces the deprecated
    // std::wstring_convert/std::codecvt_utf8 (removed in C++26). On macOS
    // wchar_t is 32-bit, so any Unicode code point fits.
    const unsigned char* bytes = reinterpret_cast<const unsigned char*>(in.data());
    const size_t len = in.size();
    char32_t cp = 0;
    size_t consumed = 0;
    if(len >= 1 && bytes[0] < 0x80) {
      cp = bytes[0];
      consumed = 1;
    }
    else if(len >= 2 && (bytes[0] & 0xE0) == 0xC0 && (bytes[1] & 0xC0) == 0x80) {
      cp = (static_cast<char32_t>(bytes[0] & 0x1F) << 6) | (bytes[1] & 0x3F);
      consumed = 2;
    }
    else if(len >= 3 && (bytes[0] & 0xF0) == 0xE0 && (bytes[1] & 0xC0) == 0x80 && (bytes[2] & 0xC0) == 0x80) {
      cp = (static_cast<char32_t>(bytes[0] & 0x0F) << 12) | (static_cast<char32_t>(bytes[1] & 0x3F) << 6) | (bytes[2] & 0x3F);
      consumed = 3;
    }
    else if(len >= 4 && (bytes[0] & 0xF8) == 0xF0 && (bytes[1] & 0xC0) == 0x80 && (bytes[2] & 0xC0) == 0x80 && (bytes[3] & 0xC0) == 0x80) {
      cp = (static_cast<char32_t>(bytes[0] & 0x07) << 18) | (static_cast<char32_t>(bytes[1] & 0x3F) << 12) | (static_cast<char32_t>(bytes[2] & 0x3F) << 6) | (bytes[3] & 0x3F);
      consumed = 4;
    }
    else {
      return false;
    }

    // require the whole input to be exactly one character
    if(consumed != len) {
      return false;
    }

    out = static_cast<wchar_t>(cp);
    return true;
#else
    return false;
#endif
  }

  out = buffer[0];
  return true;
}

/**
 * Converts a Unicode character to UTF-8 bytes
 */
inline bool UnicodeToBytes(const std::wstring &in, std::string &out) {
#ifdef _WIN32
  // allocate space
  const int size = WideCharToMultiByte(CP_UTF8, 0, in.c_str(), -1, nullptr, 0, nullptr, nullptr);
  if(size == 0) {
    return false;
  }
  char* buffer = new char[size];

  // convert string
  const int check = WideCharToMultiByte(CP_UTF8, 0, in.c_str(), -1, buffer, size, nullptr, nullptr);
  if(check == 0) {
    delete[] buffer;
    buffer = nullptr;
    return false;
  }

  // append output
  out.append(buffer, static_cast<std::basic_string<char, std::char_traits<char>, std::allocator<char>>::size_type>(size) - 1);

  // clean up
  delete[] buffer;
  buffer = nullptr;
#else
  // Locale-independent UTF-8 encode (wcstombs honors LC_CTYPE and fails outside
  // a UTF-8 locale). A character with no UTF-8 form is U+FFFD, as the Windows
  // call above writes it: the text was dropped whole.
  WideToUtf8Lossy(in.data(), in.size(), out);
#endif

  return true;
}

inline std::string UnicodeToBytes(const std::wstring &in) {
  std::string out;
  if(UnicodeToBytes(in, out)) {
    return out;
  }

  return "";
}

/**
 * Converts a Unicode character to UTF-8 bytes
 */
inline bool CharacterToBytes(wchar_t in, std::string &out) {
  if(in == L'\0') {
    return true;
  }

  wchar_t buffer[2];
  buffer[0] = in;
  buffer[1] = L'\0';

  if(!UnicodeToBytes(buffer, out)) {
    return false;
  }

  return true;
}

/**
 * A file name as the file streams take it; pass its c_str() to the stream. On
 * Windows names are UTF-16 and go through as they are: the narrow overloads
 * read bytes in the ANSI code page, so a UTF-8 name with any non-ASCII
 * character missed its file. MSVC's streams take a wide name, and so do
 * MinGW's (libstdc++ and libc++ both take a const wchar_t* there, though
 * neither takes a std::wstring -- hence c_str()). POSIX names are bytes, which
 * the tools write as UTF-8. Not std::filesystem::path: native libraries include
 * this header and several build below C++17.
 */
#ifdef _WIN32
inline std::wstring ToFsPath(const std::wstring &name) {
  return name;
}
#else
inline std::string ToFsPath(const std::wstring &name) {
  return UnicodeToBytes(name);
}
#endif

/**
 * Converts a program argument to a wide string. Arguments are UTF-8 (on Windows
 * the tools convert the CRT's UTF-16 argv once, at entry; see Utf8Args). Bytes
 * that are not UTF-8 are taken one by one, as unsigned values, rather than lost.
 */
inline std::wstring ArgumentToUnicode(const char* arg) {
  const std::string bytes(arg);
  std::wstring out;
#ifdef _WIN32
  const bool valid = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.c_str(), -1, nullptr, 0) > 0 &&
    BytesToUnicode(bytes, out);
#else
  // (BytesToUnicode does not fail for such bytes: it puts U+FFFD in their place)
  const bool valid = FindInvalidUtf8(bytes) == std::string::npos && BytesToUnicode(bytes, out);
#endif
  if(!valid) {
    out.clear();
    for(const char c : bytes) {
      out += (wchar_t)(unsigned char)c;
    }
  }

  return out;
}

#ifdef _WIN32
/**
 * Reads an environment variable as UTF-16; false if it is not set. The narrow
 * getenv_s answers in the ANSI code page.
 */
inline bool GetEnvironmentValue(const std::wstring &name, std::wstring &value) {
  size_t size = 0;
  if(_wgetenv_s(&size, nullptr, 0, name.c_str()) || size == 0) {
    return false;
  }

  std::vector<wchar_t> buffer(size + 1, L'\0');
  if(_wgetenv_s(&size, buffer.data(), buffer.size(), name.c_str())) {
    return false;
  }

  value = buffer.data();
  return true;
}
#endif

/**
 * UnicodeToBytes and BytesToUnicode for text that may hold NULs, such as a string
 * literal in bytecode: on Windows the conversions above stop at the first one
 */
inline bool UnicodeToBytesWithNul(const std::wstring &in, std::string &out) {
  size_t start = 0;
  for(;;) {
    const size_t end = in.find(L'\0', start);
    std::string piece;
    if(!UnicodeToBytes(in.substr(start, end == std::wstring::npos ? end : end - start), piece)) {
      return false;
    }
    out += piece;

    if(end == std::wstring::npos) {
      return true;
    }
    out.push_back('\0');
    start = end + 1;
  }
}

inline bool BytesToUnicodeWithNul(const std::string &in, std::wstring &out) {
  size_t start = 0;
  for(;;) {
    const size_t end = in.find('\0', start);
    const std::string bytes = in.substr(start, end == std::string::npos ? end : end - start);
    std::wstring piece;
    // an empty run of bytes converts to nothing, and is an error to the Windows call
    if(!bytes.empty() && !BytesToUnicode(bytes, piece)) {
      return false;
    }
    out += piece;

    if(end == std::string::npos) {
      return true;
    }
    out.push_back(L'\0');
    start = end + 1;
  }
}

/**
 * Byte output stream buffer
 */
class OutputStream {
  std::wstring file_name;
  std::vector<char> out_buffer;

public:
  OutputStream(const std::wstring &n = L"") {
    file_name = n;
  }

  ~OutputStream() {
  }

  // 'level' is the zlib level the image is deflated at. A library is written once
  // and shipped, so it takes Z_BEST_COMPRESSION; an executable is written by every
  // compile, where level 9 was more than half of the whole run for a small program
  // (hello: 47 ms of 85 ms; a 640 KB image, 209 ms) for a file about 7% smaller
  // than Z_DEFAULT_COMPRESSION gives in 6 ms and 18 ms. The image inside is the
  // same bytes at any level, and the readers (Loader::Load, the linker's
  // InflateLibrary) take any zlib header.
  bool WriteFile(int level = Z_BEST_COMPRESSION) {
    std::ofstream file_out(ToFsPath(file_name).c_str(), std::ofstream::binary);
    if(!file_out.is_open()) {
      std::wcerr << L"Unable to write file: '" << file_name << L"'" << std::endl;
      return false;
    }

    unsigned long dest_len;
    char* compressed = CompressZlib(out_buffer.data(), (unsigned long)out_buffer.size(), dest_len, level);
    if(!compressed) {
      std::wcerr << L"Unable to compress file: '" << file_name << L"'" << std::endl;
      file_out.close();
      return false;
    }
#ifdef _DEBUG
    double compress_ratio = (double)out_buffer.size() / (double)dest_len;
    GetLogger() << L"[file out: uncompressed=" << out_buffer.size() << L", compressed=" << dest_len << L", ratio = " << round(compress_ratio) << L"x]" << std::endl;
#endif
    // prepend uncompressed size so loaders can allocate exactly
    const uint32_t uncmp_size = (uint32_t)out_buffer.size();
    file_out.write(reinterpret_cast<const char*>(&uncmp_size), sizeof(uncmp_size));
    file_out.write(compressed, dest_len);
    free(compressed);
    compressed = nullptr;

    file_out.close();

    return true;
  }

  char* Get(size_t &size) {
    size = out_buffer.size();

    char* buffer = (char*)malloc(size);
    if(buffer) {
      memcpy(buffer, out_buffer.data(), size);
      return buffer;
    }

    return nullptr;
  }

  inline void WriteString(const std::wstring &in) {
    std::string out;
#ifndef _WIN32
    // an image is refused a character with no UTF-8 form, as it was: not written as U+FFFD
    if(!HasUtf8Form(in.data(), in.size())) {
      std::wcerr << L">>> Unable to write unicode string <<<" << std::endl;
      exit(1);
    }
#endif
    if(!UnicodeToBytesWithNul(in, out)) {
      std::wcerr << L">>> Unable to write unicode string <<<" << std::endl;
      exit(1);
    }
    WriteInt((int)out.size());

    for(size_t i = 0; i < out.size(); ++i) {
      out_buffer.push_back(out[i]);
    }
  }

  inline void WriteByte(uint8_t value) {
    out_buffer.push_back(value);
  }

  inline void WriteInt(int32_t value) {
    char temp[sizeof(value)];
    memcpy(temp, &value, sizeof(value));
    std::copy(std::begin(temp), std::end(temp), std::back_inserter(out_buffer));
  }

  inline void WriteInt64(int64_t value) {
    char temp[sizeof(value)];
    memcpy(temp, &value, sizeof(value));
    std::copy(std::begin(temp), std::end(temp), std::back_inserter(out_buffer));
  }

  inline void WriteUnsigned(int32_t value) {
    char temp[sizeof(value)];
    memcpy(temp, &value, sizeof(value));
    std::copy(std::begin(temp), std::end(temp), std::back_inserter(out_buffer));
  }

  inline void WriteChar(wchar_t value) {
    std::string buffer;
#ifndef _WIN32
    // as in WriteString
    if(!HasUtf8Form(&value, 1)) {
      std::wcerr << L">>> Unable to write character <<<" << std::endl;
      exit(1);
    }
#endif
    if(!CharacterToBytes(value, buffer)) {
      std::wcerr << L">>> Unable to write character <<<" << std::endl;
      exit(1);
    }

    // write bytes
    if(buffer.size()) {
      WriteInt((int)buffer.size());
      for(size_t i = 0; i < buffer.size(); ++i) {
        out_buffer.push_back(buffer[i]);
      }
    }
    else {
      WriteInt(0);
    }
  }

  inline void WriteDouble(FLOAT_VALUE value) {
    char temp[sizeof(value)];
    memcpy(temp, &value, sizeof(value));
    std::copy(std::begin(temp), std::end(temp), std::back_inserter(out_buffer));
  }

  //
  // zlib stream compression
  //
  static char* CompressZlib(const char* src, unsigned long src_len, unsigned long &out_len, int level = Z_BEST_COMPRESSION) {
    const unsigned long buffer_max = compressBound(src_len);
    char* buffer = (char*)malloc(buffer_max);

    out_len = buffer_max;
    const int status = compress2((Bytef*)buffer, &out_len, (Bytef*)src, src_len, level);
    if(status != Z_OK) {
      free(buffer);
      buffer = nullptr;
      return nullptr;
    }

    return buffer;
  }

  static char* UncompressZlib(const char* src, unsigned long src_len, unsigned long &out_len, unsigned long hint = 0) {
    // use the stored uncompressed size when available; fall back to heuristic
    unsigned long buffer_max = (hint > 0) ? hint : (src_len << 2);
    if(buffer_max < 256) {
      buffer_max = 256;
    }
    else if(buffer_max > COMPRESS_BUFFER_LIMIT) {
      buffer_max = COMPRESS_BUFFER_LIMIT;
    }
    char* buffer = (char*)malloc(buffer_max);

    bool success = false;
    do {
      out_len = buffer_max;
      const int status = uncompress((Bytef*)buffer, &out_len, (Bytef*)src, src_len);
      switch(status) {
      case Z_OK: // caller frees buffer
        return buffer;

      case Z_BUF_ERROR:
        free(buffer);
        buffer_max <<= 1;
        buffer = (char*)malloc(buffer_max);
        break;

      case Z_MEM_ERROR:
      case Z_DATA_ERROR:
        free(buffer);
        buffer = nullptr;
        return nullptr;
      }
    }
    while(buffer_max < COMPRESS_BUFFER_LIMIT && !success);

    free(buffer);
    buffer = nullptr;
    return nullptr;
  }

  //
  // inflates a whole gzip (window_bits = MAX_WBITS | 16) or raw deflate (-MAX_WBITS)
  // stream; nullptr for damaged, truncated or over-limit input, never partial output.
  // 'limit' bounds the output (at most COMPRESS_BUFFER_LIMIT); when it is passed,
  // 'over_limit' tells a stream that would inflate past it from a damaged one, and the
  // buffer never grows beyond limit + 1 bytes, so a zip bomb costs the caller's bound
  // and not the VM's.
  //
  static char* InflateStream(const char* src, unsigned long src_len, int window_bits, unsigned long& out_len,
                             unsigned long limit = (COMPRESS_BUFFER_LIMIT), bool* over_limit = nullptr) {
    if(over_limit) {
      *over_limit = false;
    }

    // one byte of room past the limit, so output beyond it is seen
    const bool has_limit = limit < (unsigned long)(COMPRESS_BUFFER_LIMIT);
    const unsigned long cap = has_limit ? limit + 1 : (unsigned long)(COMPRESS_BUFFER_LIMIT);

    z_stream stream = {};
    stream.next_in = (Bytef*)src;
    stream.avail_in = (uInt)src_len;
    if(inflateInit2(&stream, window_bits) != Z_OK) {
      return nullptr;
    }

    // an empty input gave a zero-byte buffer that could never grow
    unsigned long buffer_max = src_len << 2;
    if(buffer_max < 256) {
      buffer_max = 256;
    }
    if(buffer_max > cap) {
      buffer_max = cap;
    }

    char* buffer = (char*)calloc(buffer_max, sizeof(char));
    if(!buffer) {
      inflateEnd(&stream);
      return nullptr;
    }

    while(true) {
      if(stream.total_out >= buffer_max) {
        if(buffer_max >= cap) {
          if(has_limit && over_limit) {
            *over_limit = true;
          }
          break;
        }

        unsigned long next_max = buffer_max << 1;
        if(next_max > cap || next_max < buffer_max) {
          next_max = cap;
        }

        char* temp = (char*)calloc(static_cast<size_t>(next_max), sizeof(char));
        if(!temp) {
          break;
        }

        memcpy(temp, buffer, buffer_max);
        buffer_max = next_max;
        free(buffer);
        buffer = temp;
      }

      stream.next_out = (Bytef*)(buffer + stream.total_out);
      stream.avail_out = (uInt)(buffer_max - stream.total_out);

      const int status = inflate(&stream, Z_SYNC_FLUSH);
      if(status == Z_STREAM_END) {
        inflateEnd(&stream);
        if(has_limit && stream.total_out > limit) {
          if(over_limit) {
            *over_limit = true;
          }
          free(buffer);
          return nullptr;
        }

        out_len = stream.total_out;
        return buffer;
      }
      else if(status != Z_OK) {
        break;
      }
    }

    inflateEnd(&stream);
    free(buffer);
    return nullptr;
  }

  //
  // gzip stream compression
  //
  static char* CompressGzip(const char* src, unsigned long src_len, unsigned long& out_len) {
    // setup stream
    z_stream stream = {};
    if(deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, MAX_WBITS | 16, MAX_MEM_LEVEL, Z_DEFAULT_STRATEGY) != Z_OK) {
      return nullptr;
    }

    // deflateBound() counts the gzip header and trailer (18 bytes); compressBound()
    // assumes zlib's 6-byte wrapper, which left small inputs without room to finish
    const unsigned long buffer_max = deflateBound(&stream, src_len);
    char* buffer = (char*)calloc(buffer_max, sizeof(char));
    if(!buffer) {
      deflateEnd(&stream);
      return nullptr;
    }

    // input
    stream.next_in = (Bytef*)src;
    stream.avail_in = (uInt)src_len;

    // output
    stream.next_out = (Bytef*)buffer;
    stream.avail_out = (uInt)buffer_max;

    out_len = buffer_max;
    if(deflate(&stream, Z_FINISH) != Z_STREAM_END) {
      deflateEnd(&stream);
      free(buffer);
      buffer = nullptr;
      return nullptr;
    }

    if(deflateEnd(&stream) != Z_OK) {
      free(buffer);
      buffer = nullptr;
      return nullptr;
    }

    out_len = stream.total_out;
    return buffer;
  }

  static char* UncompressGzip(const char* src, unsigned long src_len, unsigned long& out_len) {
    return InflateStream(src, src_len, MAX_WBITS | 16, out_len);
  }

  //
  // raw deflate (RFC 1951): no zlib header or Adler-32 trailer, windowBits -15.
  // This is not Brotli (RFC 7932) and not HTTP's "deflate" coding, which is the
  // zlib format (RFC 1950, CompressZlib).
  //
  static char* CompressDeflate(const char* src, unsigned long src_len, unsigned long& out_len) {
    // compressBound() counts zlib's 6-byte wrapper, which raw deflate does not write
    const unsigned long buffer_max = compressBound(src_len);
    char* buffer = (char*)calloc(buffer_max, sizeof(char));
    if(!buffer) {
      return nullptr;
    }

    // setup stream
    z_stream stream = {};

    // input
    stream.next_in = (Bytef*)src;
    stream.avail_in = (uInt)src_len;

    // output
    stream.next_out = (Bytef*)buffer;
    stream.avail_out = (uInt)buffer_max;

    out_len = buffer_max;
    if(deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, MAX_MEM_LEVEL, Z_DEFAULT_STRATEGY) != Z_OK) {
      free(buffer);
      buffer = nullptr;
      return nullptr;
    }

    if(deflate(&stream, Z_FINISH) != Z_STREAM_END) {
      deflateEnd(&stream);
      free(buffer);
      buffer = nullptr;
      return nullptr;
    }

    if(deflateEnd(&stream) != Z_OK) {
      free(buffer);
      buffer = nullptr;
      return nullptr;
    }

    out_len = stream.total_out;
    return buffer;
  }

  static char* UncompressDeflate(const char* src, unsigned long src_len, unsigned long& out_len) {
    return InflateStream(src, src_len, -MAX_WBITS, out_len);
  }
};

/**
 * Result structure for command line parsing
 */
struct CommandLineParseResult {
  std::map<const std::wstring, std::wstring> arguments;
  std::vector<std::wstring> errors;
  std::wstring reconstructed_path;
};

/**
 * Enhanced command line parser with GNU-style syntax support
 * Supports:
 *   - Legacy: -key value
 *   - GNU long: --long-option value, --long-option=value
 *   - GNU short: -s value, -s=value
 *   - Boolean flags: --flag (stored as empty string)
 *   - Quoted values: --option 'value with spaces'
 */
inline CommandLineParseResult ParseCommandLine(int argc, const char* argv[]) {
  CommandLineParseResult result;

  // Reconstruct command line. The text parsed below wraps an argument that holds spaces in a
  // character no one types, so a quote inside it ('a' in inline code) does not end the value.
  const char wrap = '\x01';
  std::string path;
  std::string line;
  for(int i = 1; i < 1024 && i < argc; ++i) {
    path += ' ';
    line += ' ';
    const char* cmd_param = argv[i];
    if(strlen(cmd_param) > 0 && cmd_param[0] != '\'' && (strrchr(cmd_param, ' ') || strrchr(cmd_param, '\t'))) {
      path += '\'';
      path += cmd_param;
      path += '\'';
      line += wrap;
      line += cmd_param;
      line += wrap;
    }
    else {
      path += cmd_param;
      line += cmd_param;
    }
  }
  result.reconstructed_path = BytesToUnicode(path);
  const std::wstring parsed = BytesToUnicode(line);

  size_t pos = 0;
  size_t end = parsed.size();

  while(pos < end) {
    // Skip leading whitespace
    while(pos < end && (parsed[pos] == L' ' || parsed[pos] == L'\t')) {
      pos++;
    }

    if(pos >= end) {
      break;
    }

    // Check for option starting with '-'
    if(parsed[pos] == L'-') {
      size_t key_start = pos;
      pos++; // Skip first '-'

      // Determine option format: --long, -short, or legacy -key
      bool is_gnu_long = false;
      if(pos < end && parsed[pos] == L'-') {
        is_gnu_long = true;
        pos++; // Skip second '-'
      }

      // Parse key name
      size_t key_name_start = pos;
      while(pos < end && parsed[pos] != L' ' &&
            parsed[pos] != L'\t' &&
            parsed[pos] != L'=') {
        pos++;
      }

      if(key_name_start == pos) {
        // Empty key name
        result.errors.push_back(L"Empty option name at position " + std::to_wstring(key_start));
        continue;
      }

      std::wstring key = parsed.substr(key_name_start, pos - key_name_start);

      // Check for '=' separator
      bool has_equals = (pos < end && parsed[pos] == L'=');
      if(has_equals) {
        pos++; // Skip '='
      }

      // Skip whitespace before value
      while(pos < end && (parsed[pos] == L' ' || parsed[pos] == L'\t')) {
        pos++;
      }

      // Parse value
      std::wstring value;
      bool has_value = false;

      // Check if next token is a value (not another option)
      if(pos < end && parsed[pos] != L'-') {
        has_value = true;
        size_t value_start = pos;

        // Check for quoted value
        if(parsed[pos] == L'\'' || parsed[pos] == L'\x01') {
          const wchar_t quote = parsed[pos];
          value_start++;
          pos++;

          // Find closing quote
          while(pos < end && parsed[pos] != quote) {
            pos++;
          }

          if(pos >= end) {
            result.errors.push_back(L"Unclosed quote for option: " + key);
          }

          value = parsed.substr(value_start, pos - value_start);

          if(pos < end && parsed[pos] == quote) {
            pos++; // Skip closing quote
          }
        }
        else {
          // Unquoted value - read until whitespace
          while(pos < end && parsed[pos] != L' ' && parsed[pos] != L'\t') {
            pos++;
          }
          value = parsed.substr(value_start, pos - value_start);
        }
      }
      else if(has_equals) {
        // Had '=' but no value - empty value
        has_value = true;
        value = L"";
      }

      // For GNU-style options without value, store as boolean flag (empty string)
      if(!has_value && (is_gnu_long || (!is_gnu_long && key.length() == 1))) {
        value = L"";
      }

      // Handle duplicate keys - concatenate with comma (backward compatible behavior)
      auto found = result.arguments.find(key);
      if(found != result.arguments.end()) {
        value = found->second + L"," + value;
      }

      result.arguments[key] = value;
    }
    else {
      // Not an option, skip this character
      pos++;
    }
  }

  return result;
}

/**
 * Get command line argument checking multiple aliases (for short/long form support)
 * Returns the value of the first matching alias, or default_value if none found
 */
inline std::wstring GetCommandLineArgumentWithAliases(
    const std::map<const std::wstring, std::wstring>& args,
    const std::vector<std::wstring>& aliases,
    const std::wstring& default_value = L"") {
  for(const auto& alias : aliases) {
    auto found = args.find(alias);
    if(found != args.end()) {
      return found->second;
    }
  }
  return default_value;
}

/**
 * Check if any of the provided aliases exists in arguments
 */
inline bool HasCommandLineArgumentWithAliases(
    const std::map<const std::wstring, std::wstring>& args,
    const std::vector<std::wstring>& aliases) {
  for(const auto& alias : aliases) {
    if(args.find(alias) != args.end()) {
      return true;
    }
  }
  return false;
}

/**
 * The library directory that sits beside the running executable's directory
 * (<exe dir>/../lib/), or empty when the executable cannot be located or that
 * directory does not exist. Resolved once and cached: the answer cannot change
 * while the process runs, and it must not depend on the working directory,
 * which is whatever the caller happened to be in when it started the tool.
 * No std::filesystem: native libraries include this header and several build
 * below C++17.
 */
inline const std::wstring& ExecutableLibraryPath() {
  static const std::wstring cached = []() -> std::wstring {
    std::wstring exe_dir;
#if defined(_WIN32)
    wchar_t buffer[MAX_PATH];
    const DWORD len = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    if(len == 0 || len >= MAX_PATH) {
      return std::wstring();
    }
    exe_dir.assign(buffer, len);
    const wchar_t separator = L'\\';
#else
    char buffer[4096];
    buffer[0] = '\0';
#if defined(__APPLE__)
    uint32_t size = sizeof(buffer);
    char raw_path[4096];
    if(_NSGetExecutablePath(raw_path, &size) != 0 || !realpath(raw_path, buffer)) {
      return std::wstring();
    }
#else
    const ssize_t len = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if(len <= 0) {
      return std::wstring();
    }
    buffer[len] = '\0';
#endif
    exe_dir = BytesToUnicode(std::string(buffer));
    const wchar_t separator = L'/';
#endif

    // <install>/bin/obr -> <install>/bin -> <install>/lib/
    size_t sep = exe_dir.find_last_of(separator);
    if(sep == std::wstring::npos) {
      return std::wstring();
    }
    exe_dir.resize(sep);
    sep = exe_dir.find_last_of(separator);
    if(sep == std::wstring::npos || sep == 0) {
      return std::wstring();
    }
    const std::wstring lib_dir = exe_dir.substr(0, sep + 1) + L"lib";
#if defined(_WIN32)
    const DWORD attrs = GetFileAttributesW(lib_dir.c_str());
    if(attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
      return std::wstring();
    }
#else
    struct stat info;
    if(stat(UnicodeToBytes(lib_dir).c_str(), &info) != 0 || !S_ISDIR(info.st_mode)) {
      return std::wstring();
    }
#endif
    return lib_dir + separator;
  }();

  return cached;
}

inline std::wstring GetLibraryPath() {
  std::wstring path;

#ifdef _WIN32
  // UTF-16: getenv_s answers in the ANSI code page, which BytesToUnicode then
  // read as UTF-8, so an install directory with a non-ASCII name was lost
  std::wstring env_path;
  if(GetEnvironmentValue(L"OBJECK_LIB_PATH", env_path) && !env_path.empty()) {
    path = env_path;
#else
  const char* path_str = getenv("OBJECK_LIB_PATH");
  if(path_str && *path_str) {
    path = BytesToUnicode(path_str);
#endif
  }

  if(!path.empty()) {
#ifdef _WIN32
    if(path[path.size() - 1] != '\\') {
      path += L"\\";
    }
#else
    if(path[path.size() - 1] != '/') {
      path += L'/';
    }
#endif
  }
  else {
    // no OBJECK_LIB_PATH: the install the running executable belongs to, so a tool
    // started from another directory still finds its libraries. Only when that
    // cannot be resolved does the old working-directory-relative guess apply.
    path = ExecutableLibraryPath();
    if(path.empty()) {
#ifdef _WIN32
      path += L"..\\lib\\";
#else
      path += L"../lib/";
#endif
    }
  }

  return path;
}

/**
 * Reads the whole of a file: 0, or the errno of what went wrong. A stream (std::ifstream) does not
 * tell a read that failed from the end of the file, and then the part that was read passes for all.
 */
template<typename Bytes>
int ReadWholeFile(const std::wstring &filename, Bytes &data)
{
  errno = 0;
#ifdef _WIN32
  FILE* file = _wfsopen(filename.c_str(), L"rb", _SH_DENYNO);
#else
  FILE* file = fopen(ToFsPath(filename).c_str(), "rb");
#endif
  if(!file) {
    return errno ? errno : EIO;
  }

  char buffer[8192];
  size_t read;
  while((read = fread(buffer, 1, sizeof(buffer), file)) > 0) {
    data.insert(data.end(), buffer, buffer + read);
  }
  const int error = ferror(file) ? (errno ? errno : EIO) : 0;
  fclose(file);
  return error;
}

/**
 * Load a UTF-8 text into memory.
 */
inline wchar_t* LoadFileBuffer(const std::wstring &filename, size_t& buffer_size)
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
      return nullptr;
    }

    in.read(buffer, buffer_size);
    const bool whole = (size_t)in.gcount() == buffer_size;
    in.close();
    // the part that was read, with zeros after it, is not the file
    if(!whole) {
      free(buffer);
      return nullptr;
    }
  }
  else {
    return nullptr;
  }

  // convert Unicode
#ifdef _WIN32
  // The byte count, not -1: a length of -1 reads to the first NUL byte, so a NUL
  // in the middle of a source file silently dropped everything after it (the
  // POSIX branch below always kept the whole file).
  const int byte_count = (int)buffer_size;
  const int wsize = byte_count > 0 ? MultiByteToWideChar(CP_UTF8, 0, buffer, byte_count, nullptr, 0) : 0;
  if(byte_count > 0 && wsize == 0) {
    free(buffer);
    return nullptr;
  }
  wchar_t* wbuffer = new wchar_t[wsize + 1];
  if(wsize > 0) {
    const int check = MultiByteToWideChar(CP_UTF8, 0, buffer, byte_count, wbuffer, wsize);
    if(check == 0) {
      delete[] wbuffer;
      free(buffer);
      return nullptr;
    }
  }
  wbuffer[wsize] = L'\0';
  // Report the wide-char count. Callers (Scanner::NextChar) read buffer_size
  // elements out of 'wbuffer', so leaving the byte count here over-runs it for
  // any multibyte source -- the same defect already fixed on the POSIX branch below.
  buffer_size = (size_t)wsize;
#else
  // Locale-independent UTF-8 decode of the source bytes. mbstowcs honors
  // LC_CTYPE and rejects every non-ASCII byte outside a UTF-8 locale (LANG
  // unset), which surfaced as the misleading "Unable to open source file".
  std::wstring wstr;
  if(!Utf8ToWide(buffer, buffer_size, wstr)) {
    free(buffer);
    return nullptr;
  }
  wchar_t* wbuffer = new wchar_t[wstr.size() + 1];
  std::char_traits<wchar_t>::copy(wbuffer, wstr.c_str(), wstr.size());
  wbuffer[wstr.size()] = L'\0';
  // Report the wide-char count (was left as the byte count, which over-runs the
  // wide buffer for any multibyte source).
  buffer_size = wstr.size();
#endif

  free(buffer);
  return wbuffer;
}

/****************************
 * Lists a directory's entries.
 *
 * Lives here rather than in compiler.cpp because linker.cpp needs it and is
 * compiled into three targets -- compiler, module and diags -- only two of
 * which build compiler.cpp. A definition there links on Windows (diags is a
 * DLL that would fail, but objeck.sln does not build diag.sln) and fails on
 * the POSIX legs, which is a red CI leg for a diagnostic.
 ****************************/
#ifdef _WIN32
inline std::vector<std::wstring> ListDir(const std::wstring& p)
{
  std::vector<std::wstring> files;

  std::wstring path = p;
  if(path.size() > 0 && (path[path.size() - 1] == L'\\' || path[path.size() - 1] == L'/')) {
    path += L"*";
  }
  else {
    path += L"\\*";
  }

  // The W variants explicitly, never the FindFirstFile/WIN32_FIND_DATA macros:
  // those follow UNICODE, which this header cannot assume (compiler.cpp builds
  // without it; vm, module and diags define it). The A variants read the name
  // in the ANSI code page, so a directory with a non-ASCII name was not found.
  WIN32_FIND_DATAW file_data;
  HANDLE find = FindFirstFileW(path.c_str(), &file_data);
  if(find == INVALID_HANDLE_VALUE) {
    return files;
  }

  do {
    // '.' and '..' are not entries, as on POSIX
    if(wcscmp(file_data.cFileName, L".") != 0 && wcscmp(file_data.cFileName, L"..") != 0) {
      files.push_back(file_data.cFileName);
    }
  }
  while(FindNextFileW(find, &file_data));
  FindClose(find);

  return files;
}
#else
inline std::vector<std::wstring> ListDir(const std::wstring& p) {
  std::vector<std::wstring> files;

  const std::string path = UnicodeToBytes(p);
  struct dirent** names = nullptr;
  int n = scandir(path.c_str(), &names, 0, alphasort);
  if(n > 0) {
    while(n--) {
      if((strcmp(names[n]->d_name, "..") != 0) && (strcmp(names[n]->d_name, ".") != 0)) {
        files.push_back(BytesToUnicode(names[n]->d_name));
      }
      free(names[n]);
    }
    free(names);
  }

  return files;
}
#endif
