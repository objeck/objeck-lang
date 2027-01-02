/***************************************************************************
 * Provides runtime support for Windows (Win32) based systems.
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

#define BUFSIZE 256

#include "../../common.h"
#include <windows.h>
#include <io.h>
#include <share.h>
#include <tchar.h>
#include <userenv.h>
#include <sys/stat.h>
#include <stdio.h>
#include <strsafe.h>
#include <accctrl.h>
#include <aclapi.h>
#include <versionhelpers.h>
#include <filesystem>

#ifndef _MSYS2
#pragma comment(lib, "Ws2_32.lib")
#pragma comment(lib, "User32.lib")
#pragma comment(lib, "UserEnv.lib")
#pragma comment(lib, "shlwapi.lib")
#endif

typedef void (WINAPI *PGNSI)(LPSYSTEM_INFO);
typedef BOOL (WINAPI *PGPI)(DWORD, DWORD, DWORD, DWORD, PDWORD);

/****************************
 * File-system names
 *
 * Objeck strings are UTF-16 here, as Windows file-system names are, so a name
 * goes to the W APIs unchanged. Narrowing it to UTF-8 bytes for the ANSI APIs
 * (fopen, _stat, FindFirstFileA, ...) had them read the bytes in the active code
 * page, so any non-ASCII name -- 'données.txt', a user folder with an accent --
 * missed its file or hit another one. posix.h maps the same two calls to UTF-8.
 ****************************/
typedef std::wstring NativePath;

inline NativePath ToNativePath(const wchar_t* name) {
  return name;
}

inline std::wstring FromNativePath(const NativePath& name) {
  return name;
}

/****************************
 * File support class
 ****************************/
class File {
  static bool GetAccountGroupOwner(const wchar_t* name, std::wstring &account, std::wstring &group) {
    PSID sid_owner = nullptr;
    PSECURITY_DESCRIPTOR security = nullptr;

    HANDLE handle = CreateFileW(name, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if(handle == INVALID_HANDLE_VALUE) {
      return false;
    }

    const DWORD flag = GetSecurityInfo(handle, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION,
                                       &sid_owner, nullptr, nullptr, nullptr, &security);
    CloseHandle(handle);
    if(flag != ERROR_SUCCESS) {
      return false;
    }

    // sizes first, then the names
    DWORD owner_size = 0;
    DWORD domain_size = 0;
    SID_NAME_USE use;
    LookupAccountSidW(nullptr, sid_owner, nullptr, &owner_size, nullptr, &domain_size, &use);

    std::vector<wchar_t> account_name(owner_size + 1, L'\0');
    std::vector<wchar_t> domain_name(domain_size + 1, L'\0');
    const BOOL found = LookupAccountSidW(nullptr, sid_owner, account_name.data(), &owner_size,
                                         domain_name.data(), &domain_size, &use);
    LocalFree(security);
    if(!found) {
      return false;
    }

    account = account_name.data();
    group = domain_name.data();

    return true;
  }

 public:
  static std::wstring TempName() {
    // Create the file, as mkstemp does on POSIX: File->GetTempName() used to
    // name a file here and create one there (#1180). CREATE_NEW also closes
    // the window in which another process could take the name.
    wchar_t buffer[MAX_PATH + 1];
    for(int attempt = 0; attempt < 8; ++attempt) {
      if(_wtmpnam_s(buffer, MAX_PATH)) {
        return L"";
      }

      HANDLE handle = CreateFileW(buffer, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
      if(handle != INVALID_HANDLE_VALUE) {
        CloseHandle(handle);
        return std::wstring(buffer);
      }
    }

    return L"";
  }

  static std::wstring FullPathName(const std::wstring& name) {
    const DWORD size = GetFullPathNameW(name.c_str(), 0, nullptr, nullptr);
    if(!size) {
      return L"";
    }

    std::vector<wchar_t> buffer(size + 1, L'\0');
    const DWORD length = GetFullPathNameW(name.c_str(), (DWORD)buffer.size(), buffer.data(), nullptr);
    if(!length || length >= buffer.size()) {
      return L"";
    }

    return std::wstring(buffer.data(), length);
  }

  static int64_t FileSize(const wchar_t* name) {
    struct _stat64 buf;
    if(_wstat64(name, &buf)) {
      return -1;
    }

    // _wstat64 reports a symbolic link's own size, which is 0, where POSIX stat
    // reports the size of the file it names: FileReader->ReadFile sizes its
    // buffer from this, so a file read through a link came back empty here.
    // file_size follows the link; an empty file is 0 either way.
    if(buf.st_size == 0 && (buf.st_mode & _S_IFREG)) {
      std::error_code error_code;
      const std::uintmax_t size = std::filesystem::file_size(name, error_code);
      if(!error_code) {
        return (int64_t)size;
      }
    }

    return buf.st_size;
  }

  // The times are those of the file a path names, as POSIX stat gives them. _wstat64 reports a
  // symbolic link's own, also when its target is gone, so a link is resolved first; one that
  // leads nowhere fails
  static int StatTarget(const wchar_t* name, struct _stat64& buf) {
#ifdef __GLIBCXX__
    // MinGW's libstdc++ knows no symbolic links: its is_symlink() is false for every one
    WIN32_FIND_DATAW found;
    const HANDLE search = FindFirstFileW(name, &found);
    if(search != INVALID_HANDLE_VALUE) {
      FindClose(search);
      if((found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && found.dwReserved0 == IO_REPARSE_TAG_SYMLINK) {
        // opening follows the link
        const HANDLE file = CreateFileW(name, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if(file == INVALID_HANDLE_VALUE) {
          return -1;
        }
        std::vector<wchar_t> path(32768, L'\0');
        const DWORD length = GetFinalPathNameByHandleW(file, path.data(), (DWORD)path.size(), FILE_NAME_NORMALIZED);
        CloseHandle(file);
        if(!length || length >= path.size()) {
          return -1;
        }
        // "\\?\C:\a" is "C:\a", and "\\?\UNC\server\a" is "\\server\a"
        std::wstring target(path.data(), length);
        if(target.rfind(L"\\\\?\\UNC\\", 0) == 0) {
          target.replace(0, 8, L"\\\\");
        }
        else if(target.rfind(L"\\\\?\\", 0) == 0) {
          target.erase(0, 4);
        }
        return _wstat64(target.c_str(), &buf);
      }
    }
#endif
    std::error_code error_code;
    if(std::filesystem::is_symlink(name, error_code)) {
      const std::filesystem::path target = std::filesystem::canonical(name, error_code);
      if(error_code) {
        return -1;
      }
      return _wstat64(target.c_str(), &buf);
    }

    return _wstat64(name, &buf);
  }

  static time_t FileCreatedTime(const wchar_t* name) {
    struct _stat64 buf;
    if(StatTarget(name, buf)) {
      return -1;
    }

    return buf.st_ctime;
  }

  static time_t FileModifiedTime(const wchar_t* name) {
    struct _stat64 buf;
    if(StatTarget(name, buf)) {
      return -1;
    }

    return buf.st_mtime;
  }

  static time_t FileAccessedTime(const wchar_t* name) {
    struct _stat64 buf;
    if(StatTarget(name, buf)) {
      return -1;
    }

    return buf.st_atime;
  }

  static bool FileExists(const wchar_t* name) {
    struct _stat64 buf;
    if(_wstat64(name, &buf)) {
      return false;
    }

    return _S_IFREG & buf.st_mode;
  }

  static bool FileReadOnly(const wchar_t* name) {
    if(!_waccess(name, 4)) {
      return true;
    }

    return false;
  }

  static bool FileWriteOnly(const wchar_t* name) {
    if (!_waccess(name, 2)) {
      return true;
    }

    return false;
  }

  static bool FileReadWrite(const wchar_t* name) {
    if (!_waccess(name, 6)) {
      return true;
    }

    return false;
  }

  static FILE* FileOpen(const wchar_t* name, const char* mode) {
    // the mode is ASCII ("rb", "w+b", ...)
    const std::wstring wmode(mode, mode + strlen(mode));
    FILE* file;

#ifdef _MINGW
    file = _wfopen(name, wmode.c_str());
#else
    // Shared, as files are on POSIX: fopen_s opens them unshared, so a file
    // open for writing could not be read by another handle (#1180)
    file = _wfsopen(name, wmode.c_str(), _SH_DENYNO);
    if(!file) {
      return nullptr;
    }
#endif

    return file;
  }

  static bool MakeDir(const wchar_t* name) {
    if(CreateDirectoryW(name, nullptr) == 0) {
      return false;
    }

    return true;
  }

  static std::wstring FileOwner(const wchar_t* name, bool is_account) {
    std::wstring account;  std::wstring group;

    if(GetAccountGroupOwner(name, account, group)) {
      if(is_account) {
        return account;
      }

      return group;
    }

    return L"";
  }

  static bool DirExists(const wchar_t* name) {
    struct _stat64 buf;
    if(_wstat64(name, &buf)) {
      return false;
    }

    return _S_IFDIR & buf.st_mode;
  }

  static std::vector<std::wstring> ListDir(const wchar_t* p) {
    std::vector<std::wstring> files;

    std::wstring path = p;
    if(path.size() > 0 && (path[path.size() - 1] == L'\\' || path[path.size() - 1] == L'/')) {
      path += L"*";
    }
    else {
      path += L"\\*";
    }

    WIN32_FIND_DATAW file_data;
    HANDLE find = FindFirstFileW(path.c_str(), &file_data);
    if(find == INVALID_HANDLE_VALUE) {
      return files;
    }

    // '.' and '..' are not entries; POSIX's ListDir has always left them out,
    // so Directory->List gave a different answer on each platform
    do {
      if(wcscmp(file_data.cFileName, L".") != 0 && wcscmp(file_data.cFileName, L"..") != 0) {
        files.push_back(file_data.cFileName);
      }
    }
    while(FindNextFileW(find, &file_data));
    FindClose(find);

    return files;
  }
};

/****************************
 * Pipe support class
 ****************************/
class Pipe {
  // One read or write that waits for its own completion. A pipe created here
  // is OVERLAPPED so that one thread can write while another is blocked
  // reading: Windows serializes synchronous I/O on a handle, so with a
  // synchronous pipe a reader parked in ReadFile held every WriteFile until the
  // peer sent something -- a language server reading on one thread could not
  // answer on another. Callers still see a blocking call. An OVERLAPPED
  // structure is also valid on a synchronous handle, where the call simply
  // completes before returning.
  static BOOL Transfer(HANDLE pipe, bool is_read, void* buffer, DWORD num, DWORD& done) {
    done = 0;

    OVERLAPPED overlapped;
    ZeroMemory(&overlapped, sizeof(overlapped));
    overlapped.hEvent = CreateEvent(nullptr, TRUE, FALSE, nullptr);
    if(!overlapped.hEvent) {
      return FALSE;
    }

    BOOL status = is_read ? ReadFile(pipe, buffer, num, nullptr, &overlapped) : WriteFile(pipe, buffer, num, nullptr, &overlapped);
    DWORD error = status ? ERROR_SUCCESS : GetLastError();
    if(status || error == ERROR_IO_PENDING || error == ERROR_MORE_DATA) {
      status = GetOverlappedResult(pipe, &overlapped, &done, TRUE);
      error = status ? ERROR_SUCCESS : GetLastError();
    }

    CloseHandle(overlapped.hEvent);
    SetLastError(error);

    return status;
  }

  // A pipe created here is message-mode. Reading less than a whole message
  // fails with ERROR_MORE_DATA, but the bytes WERE read and the rest of the
  // message is returned by the next read. Treating that as a failure dropped
  // the data: any message larger than the caller's buffer -- an 8 KB read
  // against a 56 KB LSP didOpen -- was lost.
  static bool ReadSucceeded(BOOL status) {
    return status || GetLastError() == ERROR_MORE_DATA;
  }

  // What a read that did not succeed returns: 0 when the pipe has ended, as recv() does for a closed
  // peer, and -1 for any other error. Both were 0, so a read that failed passed for the end of the data.
  static size_t EndOrFailure() {
    return ReadError() ? (size_t)-1 : 0;
  }

  // The system's error for a read that did not succeed, 0 when the pipe has ended
  static int ReadError() {
    const DWORD error = GetLastError();
    return error == ERROR_BROKEN_PIPE || error == ERROR_HANDLE_EOF ? 0 : (int)error;
  }

public:
  static bool Create(const wchar_t* name, HANDLE& pipe) {
    pipe = CreateNamedPipeW(name,
                           PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
                           PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
                           PIPE_UNLIMITED_INSTANCES,
                           65536, // output buffer size
                           65536, // input buffer size
                           0,
                           nullptr);
    if(pipe == INVALID_HANDLE_VALUE) {
      return false;
    }

    // an overlapped handle needs an OVERLAPPED connect, too
    OVERLAPPED overlapped;
    ZeroMemory(&overlapped, sizeof(overlapped));
    overlapped.hEvent = CreateEvent(nullptr, TRUE, FALSE, nullptr);
    if(!overlapped.hEvent) {
      CloseHandle(pipe);
      return false;
    }

    bool connected = false;
    if(ConnectNamedPipe(pipe, &overlapped)) {
      connected = true;
    }
    else {
      const DWORD error = GetLastError();
      if(error == ERROR_PIPE_CONNECTED) {
        connected = true;
      }
      else if(error == ERROR_IO_PENDING) {
        DWORD ignored = 0;
        connected = GetOverlappedResult(pipe, &overlapped, &ignored, TRUE) ? true : false;
      }
    }
    CloseHandle(overlapped.hEvent);

    if(connected) {
      return true;
    }

    CloseHandle(pipe);
    return false;
  }

  static bool Open(const wchar_t* name, HANDLE& pipe) {
    while(true) {
      pipe = CreateFileW(
        name,
        GENERIC_READ | GENERIC_WRITE,
        0,
        nullptr,
        OPEN_EXISTING,
        // as in Create: on a synchronous handle Close() waited for a read blocked on another
        // thread, and so did a write
        FILE_FLAG_OVERLAPPED,
        nullptr);

      if(pipe != INVALID_HANDLE_VALUE) {
        break;
      }

      // 15 second wait
      if(GetLastError() != ERROR_PIPE_BUSY || !WaitNamedPipeW(name, 15000)) {
        CloseHandle(pipe);
        pipe = 0;
        return false;
      }
    }

    return true;
  }

  static bool Close(HANDLE pipe) {
    // the handle's value may be handed out again: the next stream to have it starts clean
    DeferredLineFeed::Closing((size_t)pipe);
    if(CloseHandle(pipe)) {
      return false;
    }

    return true;
  }

  // error: the system's error for a read that failed, 0 when it worked and when the pipe has ended
  static bool ReadByte(char &value, HANDLE pipe, int& error) {
    DWORD read = 0;
    error = 0;

    if(ReadSucceeded(Transfer(pipe, true, &value, 1, read))) {
      // the first byte after a line that ended at a CR: an LF is the rest of that line end
      // (DeferredLineFeed in common.h), and the byte asked for is the one after it
      if(read == 1 && DeferredLineFeed::Take((size_t)pipe) && value == '\n') {
        read = 0;
        if(!ReadSucceeded(Transfer(pipe, true, &value, 1, read))) {
          error = ReadError();
          return false;
        }
      }
      return read == 1;
    }

    error = ReadError();
    return false;
  }

  static size_t ReadByteArray(char* buffer, size_t offset, size_t num, HANDLE pipe, int& error) {
    DWORD read = 0;
    error = 0;
    if(ReadSucceeded(Transfer(pipe, true, buffer + offset, (DWORD)num, read))) {
      // as ReadByte: an LF that follows a line's CR is not data. When it is all the read
      // returned the read is made again, since 0 would say the pipe had ended.
      if(read > 0 && DeferredLineFeed::Take((size_t)pipe) && buffer[offset] == '\n') {
        --read;
        memmove(buffer + offset, buffer + offset + 1, read);
        if(read == 0 && !ReadSucceeded(Transfer(pipe, true, buffer + offset, (DWORD)num, read))) {
          error = ReadError();
          return EndOrFailure();
        }
      }
      return read;
    }

    error = ReadError();
    return EndOrFailure();
  }

  // A line has just ended at a CR. An LF right after it belongs to the same line end: when the
  // next byte is already here it is looked at (PeekNamedPipe, which does not wait) and taken if it
  // is an LF. When nothing is here yet the line read does not wait for it -- the writer may be
  // waiting for the answer to the line -- and the next read drops the LF if one comes first
  // (DeferredLineFeed in common.h).
  //
  // True when nothing is here yet. Remembering the stream is then the caller's to do, where it can
  // tell whether the stream is still open (DeferredLineFeed::SetIf): this used to do it, by the
  // handle alone, and so for a handle another thread had closed while this one looked.
  //
  // error is set when the look failed, and is as it was otherwise.
  static bool EndLineAtReturn(HANDLE pipe, int& error) {
    char next = 0;
    DWORD peeked = 0;
    if(!PeekNamedPipe(pipe, &next, 1, &peeked, nullptr, nullptr) && GetLastError() != ERROR_MORE_DATA) {
      // the pipe has ended, or failed: nothing follows the line
      error = ReadError();
      return false;
    }
    if(peeked == 0) {
      return true;
    }
    if(next == '\n') {
      DWORD read = 0;
      if(!ReadSucceeded(Transfer(pipe, true, &next, 1, read))) {
        error = ReadError();
      }
    }
    return false;
  }

  // The pipe's next byte when it is in [lo, hi] (the values that still continue a UTF-8 character: see
  // ReadUtf8Tail), read into 'value': true then. Any other byte is looked at and left where it is
  // (PeekNamedPipe), for the read that follows; false for it, and when the pipe has ended or failed,
  // with the error of a failure in error as ReadByte leaves it.
  // PeekNamedPipe does not wait, so a pipe with nothing in it yet is asked again a millisecond later:
  // this is reached only by a Char[] read whose last character was cut by the count, whose other
  // bytes the writer has usually sent already.
  static bool ReadByteInRange(char &value, HANDLE pipe, unsigned char lo, unsigned char hi, int& error) {
    error = 0;
    while(true) {
      char next = 0;
      DWORD peeked = 0;
      if(!PeekNamedPipe(pipe, &next, 1, &peeked, nullptr, nullptr) && GetLastError() != ERROR_MORE_DATA) {
        error = ReadError();
        return false;
      }
      if(peeked == 1) {
        if((unsigned char)next < lo || (unsigned char)next > hi) {
          return false;
        }
        return ReadByte(value, pipe, error);
      }
      Sleep(1);
    }
  }

  // true when a byte can be read without waiting
  static bool HasByte(HANDLE pipe) {
    char next = 0;
    DWORD peeked = 0;
    return (PeekNamedPipe(pipe, &next, 1, &peeked, nullptr, nullptr) || GetLastError() == ERROR_MORE_DATA) && peeked == 1;
  }

  static size_t WriteByteArray(const char* buffer, size_t offset, size_t num, HANDLE pipe) {
    DWORD written = 0;
    if(Transfer(pipe, false, (void*)(buffer + offset), (DWORD)num, written)) {
      return written;
    }

    return 0;
  }

  static bool WriteByte(char value, HANDLE pipe) {
    DWORD written = 0;
    if(Transfer(pipe, false, &value, 1, written)) {
      return written == 1;
    }

    return false;
  }

  // One line: the bytes up to the first line end (a CR, an LF, a CR LF, or a zero byte, as on the
  // other platforms), which is taken with them. What follows stays in the pipe for the next read.
  //
  // This used to take everything one read returned and trim the line ends off its tail. One write
  // of "first", CR, "second", LF came back as the single line "first\rsecond", and of two lines
  // written together the second was never a line of its own (pipe_line_endings.obs). The pipe is
  // now looked at before it is read (PeekNamedPipe shows what one read would return: a write's
  // bytes, or what is left of them) and only the line and its end are taken.
  //
  // Kept as it was: a write that holds no line end at all is still a line by itself. A program
  // written for this platform alone may send its lines that way.
  //
  // ended_at_return: the line ended at a CR and no byte followed it yet (see EndLineAtReturn).
  //
  // whole: a zero byte is one of the line's bytes (PIPE_IN_LINE). Without it a zero ends the line and
  // is dropped, as PIPE_IN_STRING always read it: its caller takes the text up to the first zero.
  // full: set when the line was cut by the buffer and not by a line end or the end of what was
  // written, so the next read goes on in it.
  static std::string ReadString(HANDLE pipe, bool& ended_at_return, int& error, bool whole = false, bool* full = nullptr) {
    ended_at_return = false;
    error = 0;
    if(full) {
      *full = false;
    }
    std::string line;
    char buffer[MID_BUFFER_MAX];
    // the longest line: PIPE_IN_STRING fills an array of the library's
    const size_t limit = whole ? READ_LINE_MAX_BYTES : MID_BUFFER_MAX - 1;
    // the write being read holds more than has been looked at
    bool more_of_write = false;
    while(line.size() < limit) {
      const DWORD room = (DWORD)(limit - line.size() < sizeof(buffer) ? limit - line.size() : sizeof(buffer));
      DWORD peeked = 0;
      DWORD left_of_write = 0;
      if(!PeekNamedPipe(pipe, buffer, room, &peeked, nullptr, &left_of_write) && GetLastError() != ERROR_MORE_DATA) {
        // the pipe has ended or failed: the line is what there was
        error = ReadError();
        break;
      }

      if(peeked == 0) {
        if(!line.empty() && !more_of_write) {
          break;
        }
        // Nothing to read yet. A read of no bytes returns when there is, and takes nothing.
        DWORD read = 0;
        if(!ReadSucceeded(Transfer(pipe, true, buffer, 0, read))) {
          error = ReadError();
          break;
        }
        if(PeekNamedPipe(pipe, buffer, 1, &peeked, nullptr, nullptr) && peeked == 0) {
          // woken with nothing to see: a write of no bytes, which is read as the empty line it
          // always was. (A byte that arrives just now is the line's first.)
          if(!ReadSucceeded(Transfer(pipe, true, buffer, 1, read))) {
            error = ReadError();
            break;
          }
          if(read == 0) {
            break;
          }
          if(DeferredLineFeed::Take((size_t)pipe) && buffer[0] == '\n') {
            continue;
          }
          if(buffer[0] == '\r') {
            ended_at_return = EndLineAtReturn(pipe, error);
            break;
          }
          if(buffer[0] == '\n' || (!whole && buffer[0] == '\0')) {
            break;
          }
          line += buffer[0];
        }
        continue;
      }

      // the first byte after a line that ended at a CR: an LF is the rest of that line end
      if(DeferredLineFeed::Take((size_t)pipe) && buffer[0] == '\n') {
        DWORD read = 0;
        if(!ReadSucceeded(Transfer(pipe, true, buffer, 1, read))) {
          error = ReadError();
          break;
        }
        if(read == 0) {
          break;
        }
        continue;
      }

      // the line's bytes, and its end when it is here
      DWORD length = 0;
      while(length < peeked && buffer[length] != '\r' && buffer[length] != '\n' && (whole || buffer[length] != '\0')) {
        ++length;
      }
      const bool ended = length < peeked;
      const char end = ended ? buffer[length] : '\0';
      const bool line_feed_follows = end == '\r' && length + 1 < peeked && buffer[length + 1] == '\n';
      const bool more_follows = length + 1 < peeked;
      line.append(buffer, length);
      if(full) {
        *full = !ended && line.size() >= limit;
      }

      // taken from the pipe: what was looked at is there, so this does not wait
      DWORD read = 0;
      const DWORD take = length + (ended ? 1 : 0) + (line_feed_follows ? 1 : 0);
      if(!ReadSucceeded(Transfer(pipe, true, buffer, take, read))) {
        error = ReadError();
        break;
      }
      if(end == '\r' && !more_follows) {
        // the CR was the last byte here: an LF may still come
        ended_at_return = EndLineAtReturn(pipe, error);
      }
      // A write longer than the buffer goes on: it was ended where the buffer was full, and one
      // line read as two. A write that is all here and holds no line end is still a line by itself.
      if(!ended && whole) {
        more_of_write = left_of_write > 0;
        if(more_of_write || peeked == room) {
          continue;
        }
      }
      break;
    }

    return line;
  }

  static bool WriteString(const std::string& line, HANDLE pipe) {
    DWORD written = 0;
    const DWORD len = (DWORD)line.size();
    if(Transfer(pipe, false, (void*)line.c_str(), len, written)) {
      return written == len;
    }

    return false;
  }
};

/****************************
 * IP socket support class
 ****************************/
class IPSocket {
 public:
   static std::vector<std::string> Resolve(const char* address);

  //
  // Readies the process for sockets (Winsock 2.2), once: when the VM starts
  // (StackInterpreter::Initialize) and before each socket the VM opens. obr
  // and obd start Winsock in main, but a VM run in-process through the module
  // -- obi, an embedding host -- never did:
  // mbedtls_net_connect's net_prepare started it for a TLS client, and a plain
  // socket there failed with WSANOTINITIALISED. Like mbedtls, and like
  // win_main, it never calls WSACleanup (see win_main.cpp).
  //
  static void Startup();

  //
  // A connected client socket: each address the name resolves to is tried in
  // turn (IPv6 and IPv4 alike), and the first that connects is returned. A
  // timeout_ms above 0 bounds each attempt; 0 blocks. On failure returns
  // INVALID_SOCKET with the reason in error -- captured as each attempt failed,
  // since the closesocket() after it resets WSAGetLastError() to 0. When every
  // address failed the reason is the most informative one: an attempt the
  // network answered (refused, reset, timed out) over one that never left this
  // host (no route, an address family it lacks), and among answers of a kind
  // the first, the address the resolver preferred. A name that does not
  // resolve is a resolver error. type is SOCK_STREAM or SOCK_DGRAM.
  //
  // deadline_ms, when above 0, is an instant on the SocketNowMs clock that the
  // whole connect must not outlive: each attempt waits no longer than what is
  // left of it, and no further address is tried once it has passed ("timed
  // out"). It does not bound the name lookup, which getaddrinfo cannot be asked
  // to abandon.
  //
  static SOCKET Connect(const char* address, int port, int type, int timeout_ms, SocketError& error, long long deadline_ms = 0);

  // A TCP client socket (Connect), with the default receive timeout
  // (TCP_DEFAULT_RECV_TIMEOUT_MS, 30 seconds)
  static SOCKET Open(const char* address, int port, int timeout_ms, SocketError& error, long long deadline_ms = 0);

  // Writes, reads: error is the call's WSAGetLastError(), or 0 when it worked
  static int WriteByte(char value, SOCKET sock, int& error) {
    const int status = send(sock, &value, 1, 0);
    error = status == SOCKET_ERROR ? WSAGetLastError() : 0;
    return status == SOCKET_ERROR ? -1 : status;
  }

  static int WriteBytes(const char* values, int len, SOCKET sock, int& error) {
    // send() on a blocking socket is only obliged to accept SOME of the buffer.
    // Once the kernel send buffer fills it returns a short count, and a single
    // unlooped send() drops the remainder on the floor -- no error, no retry,
    // and callers here either push that partial count into Objeck or discard it
    // entirely (SockTcpOutString ignores the return). ReadBytes below has always
    // looped, and so has the TLS WriteBytes; only plain TCP did not.
    //
    // A failure part way still returns what was sent, with the reason in error.
    error = 0;
    int total = 0;
    while(total < len) {
      const int status = send(sock, values + total, len - total, 0);
      if(status == SOCKET_ERROR) {
        error = WSAGetLastError();
        return total > 0 ? total : -1;
      }
      if(status == 0) {
        break;
      }
      total += status;
    }

    return total;
  }

  //
  // Waits until sock can be read, no longer than the deadline (an instant on the
  // SocketNowMs clock, 0 for none) and read_ms (the longest wait for the peer, 0
  // for none) allow. true when a read will not block, or when there is no
  // deadline and the read is left to the socket's own receive timeout. false
  // with the reason in error (WSAETIMEDOUT when time ran out) otherwise.
  //
  // Called before every recv of a read that has a deadline, so a peer that sends
  // a byte at a time is held to the deadline: each wait is what is left of it, not
  // a fresh receive timeout.
  //
  // recv, for the reads below. For a socket a line read has remembered (DeferredLineFeed: a
  // line ended at a CR and nothing followed yet) the bytes are taken holding the gate a poll's
  // look at the socket holds too (SockTcpSelect, PeekBehindLineFeed in common.cpp): the wait for
  // the peer is made first, without it, and the socket is asked again once it is held, so that
  // what the other thread saw is still there when it looks. Winsock cannot look at a socket
  // without being willing to wait, and a poll that found its one byte taken by a read would
  // wait in its look. read_ms is the longest wait for the peer (0: none), as SO_RCVTIMEO is
  // for a plain recv. Any other socket: recv.
  static int Receive(SOCKET sock, char* values, int len, int read_ms) {
    if(!DeferredLineFeed::IsSet((size_t)sock)) {
      return recv(sock, values, len, 0);
    }

    while(true) {
      fd_set read_set;
      FD_ZERO(&read_set);
      FD_SET(sock, &read_set);
      struct timeval tv;
      tv.tv_sec = read_ms / 1000;
      tv.tv_usec = (read_ms % 1000) * 1000;
      const int ready = select(0, &read_set, nullptr, nullptr, read_ms > 0 ? &tv : nullptr);
      if(ready == 0) {
        WSASetLastError(WSAETIMEDOUT);
        return SOCKET_ERROR;
      }
      if(ready == SOCKET_ERROR) {
        return SOCKET_ERROR;
      }

      std::lock_guard<std::mutex> gate(DeferredLineFeed::Gate());
      FD_ZERO(&read_set);
      FD_SET(sock, &read_set);
      tv.tv_sec = 0;
      tv.tv_usec = 0;
      if(select(0, &read_set, nullptr, nullptr, &tv) > 0) {
        // readable, and nothing else can take it while the gate is held: this does not wait
        return recv(sock, values, len, 0);
      }
      // another read took what had arrived: wait again
    }
  }

  static bool WaitReadable(SOCKET sock, long long deadline_ms, int read_ms, int& error) {
    if(deadline_ms <= 0) {
      return true;
    }

    const int wait_ms = SocketWaitBudget(deadline_ms, read_ms);
    if(wait_ms == 0) {
      error = WSAETIMEDOUT;
      return false;
    }

    // select takes a timeval, where SO_RCVTIMEO takes a DWORD of milliseconds
    fd_set read_set;
    FD_ZERO(&read_set);
    FD_SET(sock, &read_set);
    struct timeval tv;
    tv.tv_sec = wait_ms / 1000;
    tv.tv_usec = (wait_ms % 1000) * 1000;
    const int ready = select(0, &read_set, nullptr, nullptr, &tv);
    if(ready == 0) {
      error = WSAETIMEDOUT;
      return false;
    }
    if(ready == SOCKET_ERROR) {
      error = WSAGetLastError();
      return false;
    }

    // readable, or closed or in error: the recv that follows reports which
    return true;
  }

  static char ReadByte(SOCKET sock, int &status, int& error, long long deadline_ms = 0, int read_ms = 0) {
    // zero when nothing was read: an orderly close (recv returns 0) leaves the byte
    // untouched, and a caller that looks only at the value, as SockTcpInByte does,
    // would otherwise read whatever was on the stack
    char value = '\0';
    if(!WaitReadable(sock, deadline_ms, read_ms, error)) {
      status = -1;
      return '\0';
    }
    status = Receive(sock, &value, 1, read_ms);
    if(status == SOCKET_ERROR) {
      error = WSAGetLastError();
      return '\0';
    }

    // the first byte after a line that ended at a CR: an LF is the rest of that line end
    // (DeferredLineFeed in common.h), and the byte asked for is the one after it
    if(status == 1 && DeferredLineFeed::Take((size_t)sock) && value == '\n') {
      return ReadByte(sock, status, error, deadline_ms, read_ms);
    }

    error = 0;
    return value;
  }

  // A line has just ended at a CR. An LF right after it belongs to the same line end: when the
  // next byte is already here it is looked at (MSG_PEEK) and taken if it is an LF. When nothing
  // is here yet the line read does not wait for it -- the peer may be waiting for the answer to
  // the line -- and the next read of the socket drops the LF if one comes first.
  //
  // True when nothing is here yet; remembering the socket is then the caller's to do (see
  // Pipe::EndLineAtReturn). error is set when the look failed, and is as it was otherwise.
  static bool EndLineAtReturn(SOCKET sock, int& error) {
    fd_set read_set;
    FD_ZERO(&read_set);
    FD_SET(sock, &read_set);
    struct timeval now;
    now.tv_sec = 0;
    now.tv_usec = 0;
    const int ready = select(0, &read_set, nullptr, nullptr, &now);
    if(ready == 0) {
      return true;
    }

    // readable, so this does not wait (a socket that was closed or reset answers at once)
    char next = 0;
    int read = ready < 0 ? SOCKET_ERROR : recv(sock, &next, 1, 2 /* MSG_PEEK */);
    if(read == 1 && next == '\n') {
      read = recv(sock, &next, 1, 0);
    }
    if(read == SOCKET_ERROR) {
      error = WSAGetLastError();
    }
    return false;
  }

  // The socket's next byte when it is in [lo, hi] (the values that still continue a UTF-8 character:
  // see ReadUtf8Tail), read into 'value': true then. Any other byte is looked at and left where it is
  // (MSG_PEEK), for the read that follows; false for it, and when the peer has closed or the wait
  // failed or timed out, with the reason in error as a read leaves it.
  static bool ReadByteInRange(char& value, SOCKET sock, unsigned char lo, unsigned char hi, int& error, long long deadline_ms = 0, int read_ms = 0) {
    error = 0;
    if(!WaitReadable(sock, deadline_ms, read_ms, error)) {
      return false;
    }
    char next;
    const int status = recv(sock, &next, 1, 2 /* MSG_PEEK; winsock2.h is not in this header's include set */);
    if(status == SOCKET_ERROR) {
      error = WSAGetLastError();
      return false;
    }
    if(status != 1 || (unsigned char)next < lo || (unsigned char)next > hi) {
      return false;
    }

    return recv(sock, &value, 1, 0) == 1;
  }

  // a failure part way still returns what was read, with the reason in error
  static int ReadBytes(char* values, int len, SOCKET sock, int& error, long long deadline_ms = 0, int read_ms = 0) {
    error = 0;
    int total = 0;
    while(total < len) {
      if(!WaitReadable(sock, deadline_ms, read_ms, error)) {
        return total > 0 ? total : -1;
      }
      int status = Receive(sock, values + total, len - total, read_ms);
      if(status == SOCKET_ERROR) {
        error = WSAGetLastError();
        return total > 0 ? total : -1;
      }
      if(status == 0) {
        break; // connection closed
      }
      // as ReadByte: an LF that follows a line's CR is not data
      if(DeferredLineFeed::Take((size_t)sock) && values[total] == '\n') {
        --status;
        memmove(values + total, values + total + 1, (size_t)status);
      }
      total += status;
    }
    return total;
  }

  static void Close(SOCKET sock) {
    // A bare closesocket() straight after send() discards whatever is still
    // queued in the kernel send buffer, so the HTTP server's "write the
    // response, close the socket" sequence delivered nothing at all on a good
    // fraction of connections -- the peer saw a reset with zero bytes read.
    // shutdown() hands the queued bytes off and sends FIN before the handle
    // goes away. Errors are ignored on purpose: the socket may already be
    // torn down by the peer, and there is nothing useful to do about it here.
    //
    // The handle's value may be handed out again: the next socket to have it starts clean
    // (DeferredLineFeed in common.h).
    DeferredLineFeed::Closing((size_t)sock);
    shutdown(sock, 1 /* SD_SEND; winsock2.h is not in this header's include set */);
    closesocket(sock);
  }

  // Ends this side's sending and leaves the socket open for reading: what was
  // written is handed off and followed by FIN, so the peer reads it and then
  // the end of the stream. Errors are ignored, as in Close: the peer may have
  // torn the connection down already.
  static void ShutdownSend(SOCKET sock) {
    shutdown(sock, 1 /* SD_SEND */);
  }

  static bool SetKeepAlive(SOCKET sock, bool enable) {
    BOOL val = enable ? TRUE : FALSE;
    return setsockopt(sock, SOL_SOCKET, SO_KEEPALIVE, (const char*)&val, sizeof(val)) == 0;
  }

  static bool SetNoDelay(SOCKET sock, bool enable) {
    BOOL val = enable ? TRUE : FALSE;
    return setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, (const char*)&val, sizeof(val)) == 0;
  }

  static bool SetRecvTimeout(SOCKET sock, int ms) {
    DWORD timeout = (DWORD)ms;
    return setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeout, sizeof(timeout)) == 0;
  }

  static bool SetSendTimeout(SOCKET sock, int ms) {
    DWORD timeout = (DWORD)ms;
    return setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, (const char*)&timeout, sizeof(timeout)) == 0;
  }

  static bool SetRecvBufSize(SOCKET sock, int bytes) {
    return setsockopt(sock, SOL_SOCKET, SO_RCVBUF, (const char*)&bytes, sizeof(bytes)) == 0;
  }

  static bool SetSendBufSize(SOCKET sock, int bytes) {
    return setsockopt(sock, SOL_SOCKET, SO_SNDBUF, (const char*)&bytes, sizeof(bytes)) == 0;
  }

  //
  // A wildcard server socket that takes IPv4 and IPv6 clients alike: an IPv6
  // socket on [::] with IPV6_V6ONLY off, so IPv4 clients arrive as mapped
  // addresses. Falls back to IPv4 0.0.0.0 where there is no IPv6 stack. This is
  // what every server binds, plain, TLS and DTLS, on every platform: the plain
  // server was IPv4 only everywhere, while the TLS and DTLS servers took the
  // first passive address getaddrinfo offered -- [::] with IPV6_V6ONLY on, so
  // IPv6 only, on Windows, and 0.0.0.0 on Linux -- so which clients could
  // reach a server depended on its kind and the platform.
  //
  // reuse_address false leaves SO_REUSEADDR off for a datagram server too (a
  // UDP server; DTLS needs it on, see BindAny in win32.cpp).
  //
  static SOCKET BindAny(int port, int type, bool reuse_address = true);

  //
  // A server socket bound to one local address: a literal ("127.0.0.1",
  // "::1") or a name resolved with getaddrinfo. An empty or null host is the
  // dual-stack wildcard (BindAny). A name can resolve to several addresses
  // and one socket binds one, so this binds the first IPv4 address that
  // binds, else the first IPv6 one: "localhost" is 127.0.0.1 on every
  // platform, whatever order the resolver lists its addresses in. An IPv6
  // address is bound IPv6-only, so "::1" takes ::1 clients and nothing else.
  // On failure returns INVALID_SOCKET with the reason in error (a name that
  // does not resolve is a resolver error). A name lookup can block: the
  // caller parks around it. reuse_address is as for BindAny.
  //
  static SOCKET BindAddress(const char* host, int port, int type, SocketError& error, bool reuse_address = true);

  //
  // A peer's numeric address and port. An IPv4 client of a dual-stack server
  // arrives as ::ffff:a.b.c.d and is reported as a.b.c.d, as it always was.
  //
  static void FormatAddress(const struct sockaddr* addr, char* buffer, size_t buffer_size, int& port);

  static SOCKET Bind(int port) {
    return BindAny(port, SOCK_STREAM);
  }

  static bool Listen(SOCKET server, int backlog) {
    if(listen(server, backlog) < 0) {
      return false;
    }

    return true;
  }

  static SOCKET Accept(SOCKET server, char* client_address, int& client_port);
};


/****************************
 * IP socket support class
 ****************************/
class IPSecureSocket {
 public:
  // Operator opt-out of TLS certificate verification for secure CLIENT sockets,
  // intended ONLY for testing against self-signed/dev servers. Default is OFF —
  // certificates are verified (chain + hostname). Enable for a test run with
  // OBJECK_TLS_INSECURE_SKIP_VERIFY=1. Cached on first read.
  // Said once, on stderr, the first time the mode takes effect: it turns off the one
  // thing that makes a TLS connection safe, for every secure client socket in the
  // process, and an exported variable outlives the test it was meant for.
  static void WarnInsecureSkipVerify() {
    fputs(">>> WARNING: OBJECK_TLS_INSECURE_SKIP_VERIFY is set: TLS server certificates are NOT verified"
          " for secure client sockets in this process. Use it only to test against self-signed servers;"
          " unset it for anything that sends credentials or API keys. <<<\n", stderr);
    fflush(stderr);
  }

  static bool InsecureSkipVerify() {
    // a function-local static initializes once, even with several threads connecting at the start
    static const bool cached = []() {
      size_t len = 0;
      char val[8] = { 0 };
      const bool on = !getenv_s(&len, val, sizeof(val), "OBJECK_TLS_INSECURE_SKIP_VERIFY") && len > 0 &&
                      (val[0] == '1' || val[0] == 't' || val[0] == 'T' || val[0] == 'y' || val[0] == 'Y');
      if(on) {
        WarnInsecureSkipVerify();
      }
      return on;
    }();
    return cached;
  }

  // The receive timeout every TLS client socket starts with, in milliseconds.
  // A plain TCP client gets 30 seconds (IPSocket::Open), but TLS connects went
  // through IPSocket::Connect and got none, so a peer that went quiet without
  // closing left a read blocked forever. TLS is given 300 seconds rather than
  // 30: API.OpenAI and API.Google wait on non-streaming HTTPS requests while a
  // model reasons, often silently for longer than 30 seconds. 0 means no
  // timeout. OBJECK_TLS_RECV_TIMEOUT (milliseconds) overrides it. Cached on
  // first read: a function-local static, which initializes once however many
  // threads connect at the start. It was an int tested and assigned by hand,
  // and set to the default BEFORE the variable was read, so a second thread
  // connecting in that window took the default and ignored the override for
  // its socket (and ThreadSanitizer reported the unsynchronised write).
  static int DefaultRecvTimeoutMs() {
    static const int cached = []() {
      int timeout_ms = TLS_DEFAULT_RECV_TIMEOUT_MS;
      size_t len = 0;
      char val[16] = { 0 };
      if(!getenv_s(&len, val, sizeof(val), "OBJECK_TLS_RECV_TIMEOUT") && len > 0) {
        char* end = nullptr;
        const long ms = strtol(val, &end, 10);
        if(end != val && *end == '\0' && ms >= 0 && ms <= 0x7fffffffL) {
          timeout_ms = (int)ms;
        }
      }
      return timeout_ms;
    }();
    return cached;
  }

  //
  // Connects net for mbedTLS as mbedtls_net_connect does -- each address the
  // name resolves to, in turn -- returning 0 or the error it would return, with
  // the OS reason in reason. mbedtls_net_connect closes each failed attempt
  // before trying the next, and on Windows that close resets WSAGetLastError()
  // to 0: a refused TLS connect could only say "the connection failed".
  //
  // connect_ms above 0 bounds each connect attempt, and deadline_ms (an instant on the
  // SocketNowMs clock, 0 for none) the connect as a whole (see IPSocket::Connect).
  static int ConnectNet(mbedtls_net_context& net, const char* address, int port, int type, SocketError& reason, int connect_ms = 0, long long deadline_ms = 0) {
    const SOCKET sock = IPSocket::Connect(address, port, type, connect_ms, reason, deadline_ms);
    if(sock == INVALID_SOCKET) {
      return reason.resolver ? MBEDTLS_ERR_NET_UNKNOWN_HOST : MBEDTLS_ERR_NET_CONNECT_FAILED;
    }

    // mbedtls keeps a Winsock handle as an int, as mbedtls_net_connect does
    net.fd = (int)sock;

    // a stream socket starts with the TLS default receive timeout (best effort,
    // as IPSocket::Open's is): without it a quiet peer blocks a read forever
    const int recv_ms = DefaultRecvTimeoutMs();
    if(type == SOCK_STREAM && recv_ms > 0) {
      const DWORD timeout = (DWORD)recv_ms;
      if(setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeout, sizeof(timeout)) == SOCKET_ERROR) {
        WSASetLastError(0);
      }
    }
    return 0;
  }

  static bool OpenH2(const char* address, int port, const std::string& pem_file, SecureSocketCtx*& sctx) {
    TlsLibraryLock library_lock;
    sctx = new SecureSocketCtx();

    const char* pers = "objeck_ssl_h2_client";
    int ret = mbedtls_ctr_drbg_seed(&sctx->ctr_drbg, mbedtls_entropy_func, &sctx->entropy,
                                     (const unsigned char*)pers, strlen(pers));
    if(ret != 0) { sctx->SetError(ret); delete sctx; sctx = nullptr; return false; }

    std::string cert_path = pem_file.empty()
      ? UnicodeToBytes(GetLibraryPath()) + CACERT_PEM_FILE : pem_file;
    ret = TlsParseCertFile(&sctx->cacert, cert_path);
    if(ret < 0) { sctx->SetError(ret); delete sctx; sctx = nullptr; return false; }

    SocketError reason;
    {
      // a connect waits on the network, and on a name lookup before it
      TlsLibraryUnlock library_unlock;
      ret = ConnectNet(sctx->net, address, port, SOCK_STREAM, reason);
    }
    if(ret != 0) { sctx->SetError(ret, reason); delete sctx; sctx = nullptr; return false; }

    ret = mbedtls_ssl_config_defaults(&sctx->conf, MBEDTLS_SSL_IS_CLIENT,
                                       MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if(ret != 0) { sctx->SetError(ret); delete sctx; sctx = nullptr; return false; }

    // REQUIRED by default: abort the handshake on any certificate failure
    // (untrusted CA, expired, hostname mismatch). With OPTIONAL the handshake
    // completes and the result must be checked manually via
    // mbedtls_ssl_get_verify_result(); that check was absent here, so any
    // certificate was accepted (MITM). OPTIONAL is used only when the operator
    // opts into insecure mode for testing (see InsecureSkipVerify()).
    mbedtls_ssl_conf_authmode(&sctx->conf,
      InsecureSkipVerify() ? MBEDTLS_SSL_VERIFY_OPTIONAL : MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&sctx->conf, &sctx->cacert, nullptr);
    TlsVerifyIpSan(&sctx->conf, &sctx->ip_name, address);
    mbedtls_ssl_conf_rng(&sctx->conf, mbedtls_ctr_drbg_random, &sctx->ctr_drbg);

    static const char* alpn_list[] = { "h2", "http/1.1", nullptr };
    mbedtls_ssl_conf_alpn_protocols(&sctx->conf, alpn_list);

    ret = mbedtls_ssl_setup(&sctx->ssl, &sctx->conf);
    if(ret != 0) { sctx->SetError(ret); delete sctx; sctx = nullptr; return false; }

    ret = mbedtls_ssl_set_hostname(&sctx->ssl, address);
    if(ret != 0) { sctx->SetError(ret); delete sctx; sctx = nullptr; return false; }

    mbedtls_ssl_set_bio(&sctx->ssl, &sctx->net, TlsNetSend, TlsNetRecv, nullptr);

    while((ret = mbedtls_ssl_handshake(&sctx->ssl)) != 0) {
      if(ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) {
        sctx->SetError(ret); delete sctx; sctx = nullptr; return false;
      }
    }

    const char* alpn = mbedtls_ssl_get_alpn_protocol(&sctx->ssl);
    if(!alpn || strcmp(alpn, "h2") != 0) {
      // the server does not speak HTTP/2; this failure was the only one unrecorded
#ifdef MBEDTLS_ERR_SSL_NO_APPLICATION_PROTOCOL
      sctx->SetError(MBEDTLS_ERR_SSL_NO_APPLICATION_PROTOCOL);
#else
      sctx->SetError(MBEDTLS_ERR_SSL_FEATURE_UNAVAILABLE);
#endif
      delete sctx; sctx = nullptr; return false;
    }

    return true;
  }

  //
  // A TLS client connection. connect_ms above 0 bounds the TCP connect and the TLS
  // handshake each (a quiet peer ends the handshake with "timed out" rather than
  // the socket's receive timeout); deadline_ms, an instant on the SocketNowMs clock
  // (0 for none), bounds the connect, the handshake and every read after it, until
  // the socket's deadline is changed (SecureSocketCtx::deadline_ms).
  //
  static bool Open(const char* address, int port, const std::string &pem_file, SecureSocketCtx* &sctx, int connect_ms = 0, long long deadline_ms = 0, int read_ms = 0) {
    TlsLibraryLock library_lock;
    sctx = new SecureSocketCtx();

    // Seed the random number generator
    const char* pers = "objeck_ssl_client";
    int ret = mbedtls_ctr_drbg_seed(&sctx->ctr_drbg, mbedtls_entropy_func, &sctx->entropy,
                                     (const unsigned char*)pers, strlen(pers));
    if(ret != 0) {
      sctx->SetError(ret);
      delete sctx;
      sctx = nullptr;
      return false;
    }

    // Load CA certificates
    std::string cert_path;
    if(!pem_file.empty()) {
      cert_path = pem_file;
    }
    else {
      cert_path = UnicodeToBytes(GetLibraryPath()) + CACERT_PEM_FILE;
    }

    ret = TlsParseCertFile(&sctx->cacert, cert_path);
    if(ret < 0) {
      sctx->SetError(ret);
      std::wcerr << L">>> Unable to find/read cryptographic PEM file : '" << BytesToUnicode(cert_path) << L"' <<<" << std::endl;
      delete sctx;
      sctx = nullptr;
      return false;
    }

    // Connect to server
    std::string addr_str = address;
    if(addr_str.size() < 1 || port < 0) {
      // recorded: this failure alone left GetLastError() at Nil
      sctx->SetError(MBEDTLS_ERR_NET_BAD_INPUT_DATA);
      delete sctx;
      sctx = nullptr;
      return false;
    }

    SocketError reason;
    {
      // a connect waits on the network, and on a name lookup before it
      TlsLibraryUnlock library_unlock;
      ret = ConnectNet(sctx->net, address, port, SOCK_STREAM, reason, connect_ms, deadline_ms);
    }
    if(ret != 0) {
      sctx->SetError(ret, reason);
      delete sctx;
      sctx = nullptr;
      return false;
    }

    // Configure SSL
    ret = mbedtls_ssl_config_defaults(&sctx->conf, MBEDTLS_SSL_IS_CLIENT,
                                       MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if(ret != 0) {
      sctx->SetError(ret);
      delete sctx;
      sctx = nullptr;
      return false;
    }

    // REQUIRED by default so an untrusted/self-signed certificate aborts the
    // handshake (prevents MITM). Operators can opt into accepting self-signed
    // certs for testing via OBJECK_TLS_INSECURE_SKIP_VERIFY (see below).
    const bool insecure_skip_verify = InsecureSkipVerify();
    mbedtls_ssl_conf_authmode(&sctx->conf,
      insecure_skip_verify ? MBEDTLS_SSL_VERIFY_OPTIONAL : MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&sctx->conf, &sctx->cacert, nullptr);
    TlsVerifyIpSan(&sctx->conf, &sctx->ip_name, address);
    mbedtls_ssl_conf_rng(&sctx->conf, mbedtls_ctr_drbg_random, &sctx->ctr_drbg);

    ret = mbedtls_ssl_setup(&sctx->ssl, &sctx->conf);
    if(ret != 0) {
      sctx->SetError(ret);
      delete sctx;
      sctx = nullptr;
      return false;
    }

    // Set SNI hostname
    ret = mbedtls_ssl_set_hostname(&sctx->ssl, address);
    if(ret != 0) {
      sctx->SetError(ret);
      delete sctx;
      sctx = nullptr;
      return false;
    }

    // reads go through TlsBioRecv, which holds them to the deadline and the read timeout. A
    // read timeout of the caller's holds the handshake's reads too
    if(read_ms > 0) {
      SetRecvTimeout(sctx, read_ms);
    }
    else {
      sctx->read_ms = DefaultRecvTimeoutMs();
    }
    sctx->deadline_ms = deadline_ms;
    mbedtls_ssl_set_bio(&sctx->ssl, sctx, TlsBioSend, TlsBioRecv, nullptr);
    sctx->can_probe = true;

    // The handshake: a connect timeout bounds it as well, as it does in an HTTP client
    // that has one (the TCP connect and the handshake are one "connect"), and the
    // deadline bounds it whatever the connect timeout is.
    if(connect_ms > 0) {
      const long long handshake_end = SocketNowMs() + connect_ms;
      if(sctx->deadline_ms <= 0 || handshake_end < sctx->deadline_ms) {
        sctx->deadline_ms = handshake_end;
      }
      sctx->read_ms = connect_ms;
    }

    // Perform TLS handshake
    while((ret = mbedtls_ssl_handshake(&sctx->ssl)) != 0) {
      if(ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) {
        sctx->SetError(ret);
        delete sctx;
        sctx = nullptr;
        return false;
      }
    }

    // the handshake's bound is spent: reads after it answer to the deadline and the
    // read timeout alone
    sctx->deadline_ms = deadline_ms;
    sctx->read_ms = read_ms > 0 ? read_ms : DefaultRecvTimeoutMs();

    // In the default (secure) mode the handshake already enforced verification
    // via VERIFY_REQUIRED, so reaching here means the cert is valid. In insecure
    // test mode we used VERIFY_OPTIONAL, so accept an untrusted/self-signed cert
    // but still reject other failures (e.g. hostname mismatch, expiry).
    if(insecure_skip_verify) {
      uint32_t flags = mbedtls_ssl_get_verify_result(&sctx->ssl);
      if(flags != 0 && flags != MBEDTLS_X509_BADCERT_NOT_TRUSTED) {
        sctx->SetError(MBEDTLS_ERR_X509_CERT_VERIFY_FAILED);
        delete sctx;
        sctx = nullptr;
        return false;
      }
    }

    return true;
  }

  // true when the byte was written; it returned nothing, and the trap answered
  // true whatever happened. A failure is recorded for GetLastError.
  static bool WriteByte(char value, SecureSocketCtx* sctx) {
    TlsLibraryLock library_lock;
    int ret;
    do {
      ret = mbedtls_ssl_write(&sctx->ssl, (const unsigned char*)&value, 1);
    }
    while(ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE);

    if(ret < 0) {
      sctx->SetError(ret);
      return false;
    }

    return ret > 0;
  }

  static int WriteBytes(const char* values, int len, SecureSocketCtx* sctx) {
    TlsLibraryLock library_lock;
    int written = 0;
    while(written < len) {
      int ret = mbedtls_ssl_write(&sctx->ssl, (const unsigned char*)values + written, len - written);
      if(ret < 0) {
        if(ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
          continue;
        }
        sctx->SetError(ret);
        return -1;
      }
      written += ret;
    }
    return written;
  }

  static char ReadByte(SecureSocketCtx* sctx, int &status) {
    TlsLibraryLock library_lock;
    unsigned char value;
    // a byte a read gave back comes first (SecureSocketCtx::pushback)
    if(sctx->pushback >= 0) {
      value = (unsigned char)sctx->pushback;
      sctx->pushback = -1;
      status = 1;
      return (char)value;
    }
    // the end of the session, found by Select: returned at once, and from now on
    // (SecureSocketCtx::ended)
    if(sctx->ended) {
      status = sctx->end_status;
      if(status < 0) {
        sctx->SetError(status);
      }
      return '\0';
    }
    do {
      status = mbedtls_ssl_read(&sctx->ssl, &value, 1);
    } while(status == MBEDTLS_ERR_SSL_WANT_READ || status == MBEDTLS_ERR_SSL_WANT_WRITE);
    if(status <= 0) {
      if(status < 0) {
        sctx->SetError(status);
      }
      return '\0';
    }
    // the first byte after a line that ended at a CR: an LF is the rest of that line end
    // (SecureSocketCtx::skip_line_feed), and the byte asked for is the one after it
    if(sctx->skip_line_feed) {
      sctx->skip_line_feed = false;
      if(value == '\n') {
        return ReadByte(sctx, status);
      }
    }
    return (char)value;
  }

  static int ReadBytes(char* values, int len, SecureSocketCtx* sctx) {
    TlsLibraryLock library_lock;
    int total = 0;
    // a byte a read gave back comes first (SecureSocketCtx::pushback)
    if(len > 0 && sctx->pushback >= 0) {
      values[total++] = (char)sctx->pushback;
      sctx->pushback = -1;
    }
    // the end of the session, found by Select: nothing more is read (SecureSocketCtx::ended)
    if(total < len && sctx->ended) {
      if(total > 0 || sctx->end_status == 0) {
        return total;
      }
      sctx->SetError(sctx->end_status);
      return -1;
    }
    while(total < len) {
      int status = mbedtls_ssl_read(&sctx->ssl, (unsigned char*)values + total, len - total);
      if(status < 0) {
        if(status == MBEDTLS_ERR_SSL_WANT_READ || status == MBEDTLS_ERR_SSL_WANT_WRITE) {
          continue;
        }
        sctx->SetError(status);
        return total > 0 ? total : -1;
      }
      if(status == 0) {
        break; // connection closed
      }
      // as ReadByte: an LF that follows a line's CR is not data
      if(sctx->skip_line_feed) {
        sctx->skip_line_feed = false;
        if(values[total] == '\n') {
          --status;
          memmove(values + total, values + total + 1, (size_t)status);
        }
      }
      total += status;
    }
    return total;
  }

  // Closing is the trap's (SocketCtxDetach and SocketCtxFinish in common.cpp): a context is freed by
  // its last user, which a Close(sctx) here that deleted it could not know.

  // Ends this side's sending and leaves the session open for reading: the
  // close_notify alert tells the peer no more data follows (its read ends
  // cleanly rather than as a truncation), and the FIN after it ends the stream
  // for a peer that does not look. Close then sends no second alert.
  static void ShutdownSend(SecureSocketCtx* sctx) {
    TlsLibraryLock library_lock;
    if(sctx && !sctx->send_closed) {
      mbedtls_ssl_close_notify(&sctx->ssl);
      shutdown((SOCKET)sctx->net.fd, 1 /* SD_SEND */);
      sctx->send_closed = true;
    }
  }

  static bool SetMinTLSVersion(SecureSocketCtx* sctx, int ver) {
    if(!sctx) return false;
    mbedtls_ssl_conf_min_tls_version(&sctx->conf, (mbedtls_ssl_protocol_version)ver);
    return true;
  }

  // Verification is fixed when the handshake runs, in New(): REQUIRED unless
  // the process is in insecure test mode (OBJECK_TLS_INSECURE_SKIP_VERIFY).
  // This used to set the mode of an already-verified connection, where
  // strict=false read as "verification off" but changed nothing that
  // mattered -- and would have weakened any later handshake on the same
  // context. It now only confirms: true when verification is required,
  // false (and nothing changed) when asked to relax it.
  static bool SetVerifyPeer(SecureSocketCtx*, bool strict) {
    // the policy is the process's, so it answers for a socket that never connected too
    return strict && !InsecureSkipVerify();
  }

  static std::string GetCertFingerprint(SecureSocketCtx* sctx) {
    if(!sctx) return "";
    const mbedtls_x509_crt* cert = mbedtls_ssl_get_peer_cert(&sctx->ssl);
    if(!cert) return "";
    unsigned char hash[32];
    if(mbedtls_sha256(cert->raw.p, cert->raw.len, hash, 0) != 0) return "";
    char hex[65];
    for(int i = 0; i < 32; i++) snprintf(hex + i * 2, 3, "%02x", hash[i]);
    return std::string(hex, 64);
  }

  static bool SetKeepAlive(SecureSocketCtx* sctx, bool enable) {
    if(!sctx) return false;
    BOOL val = enable ? TRUE : FALSE;
    return setsockopt((SOCKET)sctx->net.fd, SOL_SOCKET, SO_KEEPALIVE, (const char*)&val, sizeof(val)) == 0;
  }

  static bool SetNoDelay(SecureSocketCtx* sctx, bool enable) {
    if(!sctx) return false;
    BOOL val = enable ? TRUE : FALSE;
    return setsockopt((SOCKET)sctx->net.fd, IPPROTO_TCP, TCP_NODELAY, (const char*)&val, sizeof(val)) == 0;
  }

  static bool SetRecvTimeout(SecureSocketCtx* sctx, int ms) {
    if(!sctx) return false;
    sctx->read_ms = ms > 0 ? ms : 0;
    DWORD timeout = (DWORD)ms;
    return setsockopt((SOCKET)sctx->net.fd, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeout, sizeof(timeout)) == 0;
  }

  static bool SetSendTimeout(SecureSocketCtx* sctx, int ms) {
    if(!sctx) return false;
    DWORD timeout = (DWORD)ms;
    return setsockopt((SOCKET)sctx->net.fd, SOL_SOCKET, SO_SNDTIMEO, (const char*)&timeout, sizeof(timeout)) == 0;
  }

  static bool SetRecvBufSize(SecureSocketCtx* sctx, int bytes) {
    if(!sctx) return false;
    return setsockopt((SOCKET)sctx->net.fd, SOL_SOCKET, SO_RCVBUF, (const char*)&bytes, sizeof(bytes)) == 0;
  }

  static bool SetSendBufSize(SecureSocketCtx* sctx, int bytes) {
    if(!sctx) return false;
    return setsockopt((SOCKET)sctx->net.fd, SOL_SOCKET, SO_SNDBUF, (const char*)&bytes, sizeof(bytes)) == 0;
  }
};

class IPDtlsSocket {
 public:
  static bool Open(const char* address, int port, const std::string &pem_file, DtlsSocketCtx* &sctx, bool verify = true) {
    TlsLibraryLock library_lock;
    sctx = new DtlsSocketCtx();

    const char* pers = "objeck_dtls_client";
    int ret = mbedtls_ctr_drbg_seed(&sctx->ctr_drbg, mbedtls_entropy_func, &sctx->entropy,
                                     (const unsigned char*)pers, strlen(pers));
    if(ret != 0) {
      sctx->SetError(ret);
      delete sctx;
      sctx = nullptr;
      return false;
    }

    std::string cert_path;
    if(!pem_file.empty()) {
      cert_path = pem_file;
    }
    else {
      cert_path = UnicodeToBytes(GetLibraryPath()) + CACERT_PEM_FILE;
    }

    ret = TlsParseCertFile(&sctx->cacert, cert_path);
    if(ret < 0) {
      sctx->SetError(ret);
      std::wcerr << L">>> Unable to find/read cryptographic PEM file : '" << BytesToUnicode(cert_path) << L"' <<<" << std::endl;
      delete sctx;
      sctx = nullptr;
      return false;
    }

    std::string addr_str = address;
    if(addr_str.size() < 1 || port < 0) {
      // recorded: this failure alone left GetLastError() at Nil
      sctx->SetError(MBEDTLS_ERR_NET_BAD_INPUT_DATA);
      delete sctx;
      sctx = nullptr;
      return false;
    }

    SocketError reason;
    {
      // a connect waits on the network, and on a name lookup before it
      TlsLibraryUnlock library_unlock;
      ret = IPSecureSocket::ConnectNet(sctx->net, address, port, SOCK_DGRAM, reason);
    }
    if(ret != 0) {
      sctx->SetError(ret, reason);
      delete sctx;
      sctx = nullptr;
      return false;
    }

    ret = mbedtls_ssl_config_defaults(&sctx->conf, MBEDTLS_SSL_IS_CLIENT,
                                       MBEDTLS_SSL_TRANSPORT_DATAGRAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if(ret != 0) {
      sctx->SetError(ret);
      delete sctx;
      sctx = nullptr;
      return false;
    }

    // Verify by default (chain + hostname), consistent with the TCP/HTTP-2/3
    // clients. An explicit verify=true always enforces it; otherwise it is still
    // enforced unless the operator opts into insecure mode for testing.
    const bool require_cert = verify || !IPSecureSocket::InsecureSkipVerify();
    mbedtls_ssl_conf_authmode(&sctx->conf,
      require_cert ? MBEDTLS_SSL_VERIFY_REQUIRED : MBEDTLS_SSL_VERIFY_OPTIONAL);
    mbedtls_ssl_conf_ca_chain(&sctx->conf, &sctx->cacert, nullptr);
    TlsVerifyIpSan(&sctx->conf, &sctx->ip_name, address);
    mbedtls_ssl_conf_rng(&sctx->conf, mbedtls_ctr_drbg_random, &sctx->ctr_drbg);

    ret = mbedtls_ssl_setup(&sctx->ssl, &sctx->conf);
    if(ret != 0) {
      sctx->SetError(ret);
      delete sctx;
      sctx = nullptr;
      return false;
    }

    ret = mbedtls_ssl_set_hostname(&sctx->ssl, address);
    if(ret != 0) {
      sctx->SetError(ret);
      delete sctx;
      sctx = nullptr;
      return false;
    }

    // record I/O that notices a peer the network has refused (see DtlsBioSend)
    mbedtls_ssl_set_bio(&sctx->ssl, sctx, DtlsBioSend, DtlsBioRecv, DtlsBioRecvTimeout);
    mbedtls_ssl_set_timer_cb(&sctx->ssl, &sctx->timer, mbedtls_timing_set_delay, mbedtls_timing_get_delay);

    while((ret = mbedtls_ssl_handshake(&sctx->ssl)) != 0) {
      if(ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) {
        sctx->SetError(ret);
        delete sctx;
        sctx = nullptr;
        return false;
      }
    }

    uint32_t flags = mbedtls_ssl_get_verify_result(&sctx->ssl);
    if(require_cert && flags != 0) {
      sctx->SetError(MBEDTLS_ERR_X509_CERT_VERIFY_FAILED);
      delete sctx;
      sctx = nullptr;
      return false;
    }

    return true;
  }

  // true when the byte was written; it returned nothing, and the trap answered
  // true whatever happened. A failure is recorded for GetLastError.
  static bool WriteByte(char value, DtlsSocketCtx* sctx) {
    TlsLibraryLock library_lock;
    int ret;
    do {
      ret = mbedtls_ssl_write(&sctx->ssl, (const unsigned char*)&value, 1);
    }
    while(ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE);

    if(ret < 0) {
      sctx->SetError(ret);
      return false;
    }

    return ret > 0;
  }

  static int WriteBytes(const char* values, int len, DtlsSocketCtx* sctx) {
    TlsLibraryLock library_lock;
    int written = 0;
    while(written < len) {
      int ret = mbedtls_ssl_write(&sctx->ssl, (const unsigned char*)values + written, len - written);
      if(ret < 0) {
        if(ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
          continue;
        }
        sctx->SetError(ret);
        return -1;
      }
      written += ret;
    }
    return written;
  }

  static char ReadByte(DtlsSocketCtx* sctx, int &status) {
    TlsLibraryLock library_lock;
    unsigned char value;
    // a byte a line read gave back comes first (DtlsSocketCtx::pushback)
    if(sctx->pushback >= 0) {
      value = (unsigned char)sctx->pushback;
      sctx->pushback = -1;
      status = 1;
      return (char)value;
    }
    status = mbedtls_ssl_read(&sctx->ssl, &value, 1);
    if(status <= 0) {
      if(status < 0) {
        sctx->SetError(status);
      }
      return '\0';
    }
    return (char)value;
  }

  // One datagram's worth. DTLS keeps message boundaries, so a read returns
  // what one record carried, as a UDP read does: looping to fill 'len', the
  // way the TLS stream does, waited forever for records the peer never sent.
  static int ReadBytes(char* values, int len, DtlsSocketCtx* sctx) {
    TlsLibraryLock library_lock;
    int status;
    // A byte a line read gave back comes first (DtlsSocketCtx::pushback), with what is left of the
    // datagram it came from; nothing is waited for, since the caller already has a byte.
    if(len > 0 && sctx->pushback >= 0) {
      values[0] = (char)sctx->pushback;
      sctx->pushback = -1;
      int total = 1;
      if(len > 1 && mbedtls_ssl_get_bytes_avail(&sctx->ssl) > 0) {
        status = mbedtls_ssl_read(&sctx->ssl, (unsigned char*)values + 1, len - 1);
        if(status > 0) {
          total += status;
        }
      }
      return total;
    }
    do {
      status = mbedtls_ssl_read(&sctx->ssl, (unsigned char*)values, len);
    }
    while(status == MBEDTLS_ERR_SSL_WANT_READ || status == MBEDTLS_ERR_SSL_WANT_WRITE);

    if(status == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) {
      return 0;
    }
    if(status < 0) {
      sctx->SetError(status);
      return -1;
    }
    return status;
  }

  // For a context no socket object points to yet (an accept whose handshake failed). A socket's
  // Close() is the trap's (SocketCtxDetach and SocketCtxFinish in common.cpp), which frees a context
  // only when its last user has let go.
  static void Close(DtlsSocketCtx* sctx) {
    TlsLibraryLock library_lock;
    if(sctx) {
      mbedtls_ssl_close_notify(&sctx->ssl);
      delete sctx;
    }
  }
};

/****************************
 * System operations
 ****************************/
class System {
 public:
   // The lines of a command's output, without their line ends; false when a read failed
   static bool ReadOutputLines(FILE* file, std::vector<std::string>& output) {
     std::string line;
     bool in_line = false;
     int c;
     while((c = fgetc(file)) != EOF) {
       in_line = c != '\n';
       if(in_line) {
         line.push_back((char)c);
         continue;
       }
       if(!line.empty() && line.back() == '\r') {
         line.pop_back();
       }
       output.push_back(line);
       line.clear();
     }
     if(in_line) {
       output.push_back(line);
     }
     return !ferror(file);
   }

   static std::vector<std::string> CommandOutput(const char* c, int &status) {
     std::vector<std::string> output;

     // create temporary file; its name is UTF-16, as is the command once the
     // caller's UTF-8 is decoded, so _wsystem sees both as written rather than
     // read through the ANSI code page
     const std::wstring tmp_file_name = File::TempName();
     FILE* file = File::FileOpen(tmp_file_name.c_str(), "wb");
     if(file) {
       fclose(file);

       // The temp path is quoted, so a temp directory with a space (a user
       // folder such as 'C:\Users\Ana Lima') stays one word. Then the whole
       // line is quoted once more: cmd /c drops a line's first and last quote
       // whenever it has more than two, so without the outer pair a command
       // that began with a quoted program path lost its opening quote.
       std::wstring str_cmd = L"\"";
       str_cmd += BytesToUnicode(c);
       str_cmd += L" > \"";
       str_cmd += tmp_file_name;
       str_cmd += L"\" 2>&1\"";
       status = _wsystem(str_cmd.c_str());

       // read file output; as bytes, for in text mode a 0x1A in it was the end
       // of it. Output that cannot be read is not a command that said nothing
       FILE* file_out = File::FileOpen(tmp_file_name.c_str(), "rb");
       if(!file_out || !ReadOutputLines(file_out, output)) {
         status = status ? status : -1;
       }
       if(file_out) {
         fclose(file_out);
       }

       // delete file
       _wremove(tmp_file_name.c_str());
     }
     else {
       // the command did not run
       status = -1;
     }

     return output;
   }

   static BOOL GetUserDirectory(char* buf, DWORD len) {
    HANDLE handle;

    if(!OpenProcessToken(GetCurrentProcess(), TOKEN_READ, &handle)) {
      return FALSE;
    }

    if(!GetUserProfileDirectory(handle, buf, &len)) {
      return FALSE;
    }

    CloseHandle(handle);
    return TRUE;
  }

  static std::string GetPlatform() {
    std::string platform;

    TCHAR buffer[BUFSIZE];
    if(GetOSDisplayString(buffer)) {
      platform = buffer;
    }
    else {
      platform = "Windows 2000 or earlier";
    }

    return platform;
  }

  static BOOL GetOSDisplayString(LPTSTR buffer)
  {
    if(IsWindows11OrGreater()) {
      StringCchCopy(buffer, BUFSIZE, TEXT("Windows 11"));
      return TRUE;
    }
    else if(IsWindows10OrGreater()) {
      StringCchCopy(buffer, BUFSIZE, TEXT("Windows 10"));
      return TRUE;
    }
    else if(IsWindows8Point1OrGreater()) {
      StringCchCopy(buffer, BUFSIZE, TEXT("Windows 8.1"));
      return TRUE;
    }
    else if(IsWindows8OrGreater()) {
      StringCchCopy(buffer, BUFSIZE, TEXT("Windows 8"));
      return TRUE;
    }
    else if(IsWindows7OrGreater()) {
      StringCchCopy(buffer, BUFSIZE, TEXT("Windows 7"));
      return TRUE;
    }
    else if (IsWindowsVistaOrGreater()) {
      StringCchCopy(buffer, BUFSIZE, TEXT("Windows Vista"));
      return TRUE;
    }
    else if(IsWindowsXPOrGreater()) {
      StringCchCopy(buffer, BUFSIZE, TEXT("Windows XP"));
      return TRUE;
    }

    return FALSE;
  }


  //
  // Chuck Walbourn
  // https://github.com/walbourn/walbourn.github.io
  //
  static BOOL IsWindows11OrGreater()
  {
    OSVERSIONINFOEXW osvi = { sizeof(osvi), 0, 0, 0, 0, {0}, 0, 0 };
    DWORDLONG const dwlConditionMask = VerSetConditionMask(VerSetConditionMask(VerSetConditionMask(0, VER_MAJORVERSION, VER_GREATER_EQUAL), VER_MINORVERSION, VER_GREATER_EQUAL), VER_BUILDNUMBER, VER_GREATER_EQUAL);

    osvi.dwMajorVersion = HIBYTE(_WIN32_WINNT_WIN10);
    osvi.dwMinorVersion = LOBYTE(_WIN32_WINNT_WIN10);
    osvi.dwBuildNumber = 22000;

    return VerifyVersionInfoW(&osvi, VER_MAJORVERSION | VER_MINORVERSION | VER_BUILDNUMBER, dwlConditionMask) != FALSE;
  }
};
