/***************************************************************************
 * Provides runtime support for POSIX compliant systems i.e
 * Linux, OS X, etc.
 *
 * Copyright (c) 2008-2013, Randy Hollines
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

#ifndef __POSIX_H__
#define __POSIX_H__

#include "../../common.h"
#include <stdlib.h>
#include <sys/utsname.h>
#include <stdint.h>
#include <unistd.h>
#include <sys/stat.h>
#include <dirent.h>
#include <sys/types.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <netdb.h>
#include <poll.h>
#include <signal.h>
#include <fcntl.h>
#include <sys/un.h>
#include <pwd.h>
#include <grp.h>

#define SOCKET int

/****************************
 * File-system names
 *
 * POSIX names are bytes, which Objeck reads and writes as UTF-8; win32.h maps
 * the same two calls to UTF-16 for the W APIs.
 ****************************/
typedef std::string NativePath;

inline NativePath ToNativePath(const wchar_t* name) {
  return UnicodeToBytes(name);
}

inline std::wstring FromNativePath(const NativePath& name) {
  return BytesToUnicode(name);
}

/****************************
 * File support class
 ****************************/
class File {
 public:
  static std::string FullPathName(const std::string name) {
    char buffer[PATH_MAX] = "";
    if(!realpath(name.c_str(), buffer)) {
      return "";
    }

    return buffer;
  }

  static long FileSize(const char* name) {
    struct stat buf;
    if(stat(name, &buf)) {
      return -1;
    }

    return buf.st_size;
  }

  static std::string TempName() {
    char buffer[] = "/tmp/objeck-XXXXXX";
    const int fd = mkstemp(buffer);
    if(fd < 0) {
      return "";
    }
    // mkstemp returns an open descriptor; only the name is wanted here, and
    // every CommandOutput() call leaked one fd.
    close(fd);

    return buffer;
  }

  static bool FileExists(const char* name) {
    struct stat buf;
    if(stat(name, &buf)) {
      return false;
    }

    return S_IFREG & buf.st_mode;
  }

  static bool FileReadOnly(const char* name) {
    if(!access(name, R_OK) && access(name, W_OK) == EACCES) {
      return true;
    }

    return false;
  }

  static bool FileWriteOnly(const char* name) {
    if(!access(name, W_OK) && access(name, R_OK) == EACCES) {
      return true;
    }

    return false;
  }

  static bool FileReadWrite(const char* name) {
    if (!access(name, W_OK) && !access(name, R_OK)) {
      return true;
    }

    return false;
  }

  static time_t FileCreatedTime(const char* name) {
    struct stat buf;
    if(stat(name, &buf)) {
      return -1;
    }

    return buf.st_ctime;
  }

  static time_t FileModifiedTime(const char* name) {
    struct stat buf;
    if(stat(name, &buf)) {
      return -1;
    }

    return buf.st_mtime;
  }

  static time_t FileAccessedTime(const char* name) {
    struct stat buf;
    if(stat(name, &buf)) {
      return -1;
    }

    return buf.st_atime;
  }

  static FILE* FileOpen(const char* name, const char* mode) {
    return fopen(name, mode);
  }

  static std::wstring FileOwner(const char* name, bool is_account) {
    struct stat info;
    if(stat(name, &info)) {
      return L"";
    }

    // No passwd/group entry (containers, NFS, a deleted user) returns NULL;
    // dereferencing it segfaulted. Windows returns an empty owner; match it.
    if(is_account) {
      struct passwd* account = getpwuid(info.st_uid);
      return account ? BytesToUnicode(account->pw_name) : L"";
    }

    struct group * group = getgrgid(info.st_gid);
    return group ? BytesToUnicode(group->gr_name) : L"";
  }

  static bool MakeDir(const char* name) {
    if(mkdir(name, S_IRWXU | S_IRWXG | S_IROTH | S_IXOTH) < 0) {
      return false;
    }

    return true;
  }

  static bool DirExists(const char* name) {
    struct stat buf;
    if(stat(name, &buf)) {
      return false;
    }

    return S_IFDIR & buf.st_mode;
  }

  static  std::vector<std::string> ListDir(const char* path) {
     std::vector<std::string> files;

    struct dirent** names = nullptr;
    int n = scandir(path, &names, 0, alphasort);
    if(n > 0) {
      while(n--) {
        if((strcmp(names[n]->d_name, "..") != 0) && (strcmp(names[n]->d_name, ".") != 0)) {
          files.push_back(names[n]->d_name);
        }
        free(names[n]);
      }
      free(names);
    }

    return files;
  }
};

/****************************
 * Pipe support class
 ****************************/
class Pipe {
public:
  static bool Create(const char* name, int& client_pipe) {
    client_pipe = 0;

    int server_pipe = socket(AF_UNIX, SOCK_STREAM, 0);
    if(server_pipe < 0) {
      return false;
    }

    unlink(name);

    struct sockaddr_un server_addr;
    memset(&server_addr, 0, sizeof(struct sockaddr_un));
    server_addr.sun_family = AF_UNIX;
    strncpy(server_addr.sun_path, name, sizeof(server_addr.sun_path) - 1);

    const int len = sizeof(server_addr);
    if(bind(server_pipe, (struct sockaddr*) &server_addr, len) < 0) {
      close(server_pipe);
      return false;
    }

    if(listen(server_pipe, 4) < 0){
      close(server_pipe);
      return false;
    }

    struct sockaddr_un client_addr;
    memset(&client_addr, 0, sizeof(struct sockaddr_un));

    socklen_t client_len = 0;
    client_pipe = accept(server_pipe, (struct sockaddr*)&client_addr, &client_len);
    if(client_pipe < 0) {
      client_pipe = 0;
      close(server_pipe);
      return false;
    }
    close(server_pipe);

    return true;
  }

  static bool Open(const char* name, int& client_pipe) {
    client_pipe = socket(AF_UNIX, SOCK_STREAM, 0);
    if(client_pipe < 0) {
      return false;
    }

    struct sockaddr_un client_addr;
    memset(&client_addr, 0, sizeof(struct sockaddr_un));
    client_addr.sun_family = AF_UNIX;
    strncpy(client_addr.sun_path, name, sizeof(client_addr.sun_path) - 1);

    const int len = sizeof(client_addr);
    if(connect(client_pipe, (struct sockaddr*)&client_addr, len) < 0) {
		close(client_pipe);
      return false;
    }

    return true;
  }

  static void Close(int pipe) {
    // the number may be handed out again: the next stream to have it starts clean
    DeferredLineFeed::Closing((size_t)pipe);
    close(pipe);
  }

  // error: the errno of a read that failed, 0 when it worked and when the pipe has ended
  static bool ReadByte(char &value, int pipe, int& error) {
    ssize_t read = recv(pipe, &value, 1, 0);
    error = read < 0 ? errno : 0;
    if(read != 1) {
        return false;
    }
    // the first byte after a line that ended at a CR: an LF is the rest of that line end
    // (DeferredLineFeed in common.h), and the byte asked for is the one after it
    if(DeferredLineFeed::Take((size_t)pipe) && value == '\n') {
      read = recv(pipe, &value, 1, 0);
      error = read < 0 ? errno : 0;
      return read == 1;
    }

    return true;
  }

  static size_t ReadByteArray(char* buffer, size_t offset, size_t num, int pipe, int& error) {
    ssize_t read = recv(pipe, buffer + offset, num, 0);
    // as ReadByte: an LF that follows a line's CR is not data. When it is all that had arrived
    // the read is made again, since 0 would say the pipe had ended.
    if(read > 0 && DeferredLineFeed::Take((size_t)pipe) && buffer[offset] == '\n') {
      --read;
      memmove(buffer + offset, buffer + offset + 1, (size_t)read);
      if(read == 0) {
        read = recv(pipe, buffer + offset, num, 0);
      }
    }
    error = read < 0 ? errno : 0;
    return read;
  }

  // A line has just ended at a CR. An LF right after it belongs to the same line end: when the
  // next byte is already here it is looked at (the pipe is a stream socket, so MSG_PEEK) and taken
  // if it is an LF. When nothing is here yet the line read does not wait for it -- the writer may
  // be waiting for the answer to the line -- and the next read drops the LF if one comes first
  // (DeferredLineFeed in common.h).
  //
  // True when nothing is here yet. Remembering the stream is then the caller's to do, where it can
  // tell whether the stream is still open (DeferredLineFeed::SetIf): this used to do it, by the
  // number alone, and so for a number another thread had closed while this one looked.
  //
  // error is set when the look failed, and is as it was otherwise. A reset is reported once: taken
  // here and not told, the next read finds a pipe or socket that ended as it should.
  static bool EndLineAtReturn(int pipe, int& error) {
    struct pollfd pfd;
    pfd.fd = pipe;
    pfd.events = POLLIN;
    pfd.revents = 0;
    int ready;
    do {
      ready = poll(&pfd, 1, 0);
    }
    while(ready < 0 && errno == EINTR);
    if(ready == 0) {
      return true;
    }

    char next = 0;
    ssize_t read = ready < 0 ? -1 : recv(pipe, &next, 1, MSG_PEEK | MSG_DONTWAIT);
    if(read == 1 && next == '\n') {
      // take the LF without waiting: if another thread took it between the peek and here the byte is
      // gone (EAGAIN, or 0 for a closed peer) and there is nothing to take; no retry
      read = recv(pipe, &next, 1, MSG_DONTWAIT);
    }
    if(read < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
      error = errno;
    }
    return false;
  }

  // The pipe's next byte when it is in [lo, hi] (the values that still continue a UTF-8 character:
  // see ReadUtf8Tail), read into 'value': true then. Any other byte is looked at and left where it is
  // (the pipe is a stream socket, so MSG_PEEK), for the read that follows; false for it, and when the
  // pipe has ended or failed, with the errno of a failure in error as ReadByte leaves it.
  static bool ReadByteInRange(char &value, int pipe, unsigned char lo, unsigned char hi, int& error) {
    char next;
    ssize_t status;
    do {
      status = recv(pipe, &next, 1, MSG_PEEK);
    }
    while(status < 0 && errno == EINTR);
    error = status < 0 ? errno : 0;
    if(status != 1 || (unsigned char)next < lo || (unsigned char)next > hi) {
      return false;
    }

    status = recv(pipe, &value, 1, 0);
    error = status < 0 ? errno : 0;
    return status == 1;
  }

  static size_t WriteByteArray(const char* buffer, size_t offset, size_t num, int pipe) {
    return send(pipe, buffer + offset, num, 0);
  }

  static bool WriteByte(char value, int pipe) {
    // send() returns -1 on failure, which converted to bool is TRUE, so a
    // failed write reported success straight onto the Objeck stack. Windows
    // returns written == 1; match it.
    return send(pipe, &value, 1, 0) == 1;
  }

  // ended_at_return: the line ended at a CR and no byte followed it yet (see EndLineAtReturn)
  //
  // whole: a zero byte is one of the line's bytes (PIPE_IN_LINE). Without it a zero ends the line and
  // is dropped, as PIPE_IN_STRING always read it: its caller takes the text up to the first zero.
  // full: set when the line was cut by the buffer and not by a line end, so the next read goes on in it.
  static std::string ReadString(int pipe, bool& ended_at_return, int& error, bool whole = false, bool* full = nullptr) {
    ended_at_return = false;
    // the longest line: PIPE_IN_STRING fills an array of the library's
    const size_t limit = whole ? READ_LINE_MAX_BYTES : MID_BUFFER_MAX - 1;
    std::string line;

    char value = '\0';
    bool done = false;
    // the pipe ended or failed: there is no byte to look at after the line
    bool failed = false;
    do {
      // through ReadByte: the first byte after a line that ended at a CR is not this line's
      // when it is an LF
      if(!ReadByte(value, pipe, error)) {
        done = failed = true;
      }
      else if((whole || value != '\0') && value != '\r' && value != '\n') {
        line.push_back(value);
      }
      else {
        done = true;
      }
    }
    while(!done && line.size() < limit);
    if(full) {
      *full = !done;
    }

    // A CR ends the line, and an LF right after it belongs to the same line end. The byte after the
    // CR used to be taken whatever it was, so "abc", CR, "X" lost the X: it is looked at first and
    // taken only when it is an LF (as SockTcpInString in common.cpp does). It is not waited for:
    // that held the line back from a reader whose answer the writer was waiting for.
    if(!failed && value == '\r') {
      ended_at_return = EndLineAtReturn(pipe, error);
    }

    // by its length: the bytes of a whole line can hold a zero
    return line;
  }

  static bool WriteString(const std::string& line, int pipe) {
    const size_t num = line.size();
    return send(pipe, line.c_str(), num, 0) == (int)num;
  }
};

/****************************
 * IP socket support class
 ****************************/
class IPSocket {
public:
  static  std::vector<std::string> Resolve(const char* address) {
    Startup();
    std::vector<std::string> addresses;

    // getaddrinfo does not assign result unless it succeeds, so freeing it on the
    // failure path handed freeaddrinfo an uninitialised pointer.
    struct addrinfo* result = nullptr;
    if(getaddrinfo(address, nullptr, nullptr, &result)) {
      return  std::vector<std::string>();
    }

    struct addrinfo* res;
    for(res = result; res != nullptr; res = res->ai_next) {
      char hostname[NI_MAXHOST] = { 0 };
      if(getnameinfo(res->ai_addr, (socklen_t)res->ai_addrlen, hostname, NI_MAXHOST, nullptr, 0, 0)) {
	freeaddrinfo(result);
	return  std::vector<std::string>();
      }

      if(*hostname != '\0') {
	addresses.push_back(hostname);
      }
    }

    freeaddrinfo(result);
    return addresses;
  }

  //
  // Readies the process for sockets and pipes, once: when the VM starts
  // (StackInterpreter::Initialize, which obr, obd, obi and an embedding host
  // all reach), and again, harmlessly, before each socket the VM opens.
  // A write to a peer that has gone away -- a socket's, or a Pipe's, which is a
  // UNIX socket -- raises SIGPIPE, which ends the process, rather than failing
  // with EPIPE. mbedtls_net_connect ignores the signal, process-wide, the first
  // time it runs (its net_prepare), and the VM had relied on that without
  // knowing: only a process that had made a TLS client connect survived a
  // write to a closed peer. Ignored only when sockets were first opened (#1371),
  // a program using pipes alone was still killed. It is ignored from the start
  // now, so the write fails and returns a short count, and GetLastError says
  // "Broken pipe". Native libraries' writes get the same protection, which a
  // per-call MSG_NOSIGNAL could not give.
  //
  static void Startup() {
    static const bool ignored = (signal(SIGPIPE, SIG_IGN), true);
    (void)ignored;
  }

  //
  // A connected client socket: each address the name resolves to is tried in
  // turn (IPv6 and IPv4 alike), and the first that connects is returned. A
  // timeout_ms above 0 bounds each attempt; 0 blocks. On failure returns -1
  // with the reason in error, captured as each attempt failed: errno means
  // nothing once the cleanup close() and the next attempt have run. When every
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
  static SOCKET Connect(const char* address, int port, int type, int timeout_ms, SocketError& error, long long deadline_ms = 0) {
    Startup();
    error = { 0, false };

    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = type;
    hints.ai_protocol = type == SOCK_DGRAM ? IPPROTO_UDP : IPPROTO_TCP;

    struct addrinfo* result = nullptr;
    const std::string port_str = std::to_string(port);
    const int status = getaddrinfo(address, port_str.c_str(), &hints, &result);
    if(status != 0) {
      // the EAI_* codes are not errno values; EAI_SYSTEM means errno says why
      if(status == EAI_SYSTEM && errno != 0) {
        error = { errno, false };
      }
      else {
        error = { status, true };
      }
      return -1;
    }

    SOCKET sock = -1;
    int kept_rank = 0;
    for(struct addrinfo* ptr = result; ptr != nullptr && sock < 0; ptr = ptr->ai_next) {
      int attempt_error = 0;
      int attempt_ms = timeout_ms;
      if(deadline_ms > 0) {
        const long long left = deadline_ms - SocketNowMs();
        if(left <= 0) {
          // out of time: no further address is tried, and this is the reason
          error = { ETIMEDOUT, false };
          kept_rank = 2;
          break;
        }
        if(attempt_ms <= 0 || left < attempt_ms) {
          attempt_ms = left > INT_MAX ? INT_MAX : (int)left;
        }
      }
      sock = ConnectAttempt(ptr, attempt_ms, attempt_error);
      if(sock >= 0 && ConnectedToItself(sock)) {
        // connect again while the first socket still holds that port, so the system
        // must pick another: this one reaches the peer, or hears that there is none
        const SOCKET itself = sock;
        sock = ConnectAttempt(ptr, attempt_ms, attempt_error);
        close(itself);
      }
      if(sock < 0) {
        const int rank = ConnectErrorRank(attempt_error);
        if(rank > kept_rank) {
          kept_rank = rank;
          error = { attempt_error, false };
        }
      }
    }
    freeaddrinfo(result);

    if(sock >= 0) {
      // an earlier address that failed is not this connect's failure
      error = { 0, false };
    }
    else if(error.code == 0) {
      error = { EADDRNOTAVAIL, false };
    }

    return sock;
  }

  // A TCP client socket (Connect), with the default receive timeout
  // (TCP_DEFAULT_RECV_TIMEOUT_MS, 30 seconds)
  static SOCKET Open(const char* address, int port, int timeout_ms, SocketError& error, long long deadline_ms = 0) {
    const SOCKET sock = Connect(address, port, SOCK_STREAM, timeout_ms, error, deadline_ms);

    // Set the default receive timeout
    if(sock >= 0) {
      struct timeval tv;
      tv.tv_sec = TCP_DEFAULT_RECV_TIMEOUT_MS / 1000;
      tv.tv_usec = (TCP_DEFAULT_RECV_TIMEOUT_MS % 1000) * 1000;
      // Best-effort default, left non-fatal: SO_RCVTIMEO is not honored on every
      // platform and the connection is otherwise usable. The consequence is worth
      // knowing though -- without it a recv here can block indefinitely, so a
      // caller that needs the guarantee should use SetReceiveTimeout, which
      // reports failure.
      if(setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) < 0) {
        errno = 0;
      }
    }

    return sock;
  }

  // Closes a socket that failed to bind or listen without losing why: errno
  // is only meaningful straight after the failing call, and the caller reads
  // it after this cleanup.
  static void CloseKeepingError(SOCKET sock) {
    const int error = errno;
    close(sock);
    errno = error;
  }

  //
  // SO_REUSEADDR is for a server that names its port: it lets a restart bind while
  // the old connections sit in TIME_WAIT. On macOS, for port 0, where the system
  // chooses, it only does harm: a socket with the option set is checked for a
  // conflict against the exact address it binds and no other, when the system picks
  // its port as much as when the program names one. So a server on port 0 could be
  // handed a port another socket already listened on at another of the machine's
  // addresses; both listened, and a client reached the more specific one, whoever
  // owned it. Leaving the option off cures that for ::1 (BindAny also needs a second
  // step for 127.0.0.1, see there). macOS hands ports out in turn, so this shows only
  // once it has come round to a port still held.
  //
  // macOS only: Linux never picks a port in use, and there a restart on the number a
  // server got from port 0 needs the option to have been on that first server too.
  // Stream sockets only: a DTLS server binds a datagram socket per client on its one
  // port and needs the option on each of them for that.
  //
  static bool ReuseAddressFor(int port, int type, bool reuse_address) {
#ifdef __APPLE__
    return reuse_address && (port != 0 || type != SOCK_STREAM);
#else
    return reuse_address;
#endif
  }

  // the local port a socket is bound to, 0 when it cannot be read
  static int BoundPortOf(SOCKET sock) {
    struct sockaddr_storage address;
    socklen_t size = sizeof(address);
    if(getsockname(sock, (struct sockaddr*)&address, &size) < 0) {
      return 0;
    }
    return ntohs(address.ss_family == AF_INET6 ? ((struct sockaddr_in6*)&address)->sin6_port
                                               : ((struct sockaddr_in*)&address)->sin_port);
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
  // reuse_address false leaves SO_REUSEADDR off: for a UDP server it would
  // let a second server bind the same port.
  //
  static SOCKET BindAny(int port, int type, bool reuse_address = true) {
    Startup();
    reuse_address = ReuseAddressFor(port, type, reuse_address);
#ifdef __APPLE__
    // Leaving the option off is not enough here: macOS picks a port for [::] without
    // looking at IPv4 sockets bound to one address, so it hands out a port held at
    // 127.0.0.1. A bind that names the number is checked against those too, so let the
    // system pick, then bind that number by name, and pick again if it is refused. Each
    // pick moves the system on to the next port.
    if(port == 0 && type == SOCK_STREAM) {
      for(int tries = 0; tries < 1024; ++tries) {
        const SOCKET pick = BindAnyOnce(0, type, false);
        if(pick < 0) {
          return -1;
        }
        const int picked = BoundPortOf(pick);
        close(pick);
        const SOCKET named = BindAnyOnce(picked, type, false);
        if(named >= 0 || errno != EADDRINUSE) {
          return named;
        }
      }
      return -1;
    }
#endif
    return BindAnyOnce(port, type, reuse_address);
  }

  // BindAny's one attempt
  static SOCKET BindAnyOnce(int port, int type, bool reuse_address) {
    const int protocol = type == SOCK_DGRAM ? IPPROTO_UDP : IPPROTO_TCP;
    int reuse = 1;

    SOCKET server = socket(AF_INET6, type, protocol);
    if(server >= 0) {
      int v6_only = 0;
      if(setsockopt(server, IPPROTO_IPV6, IPV6_V6ONLY, &v6_only, sizeof(v6_only)) < 0) {
        close(server);
        server = -1;
      }
    }

    if(server >= 0) {
      // non-fatal, as in Bind: a restart inside TIME_WAIT then fails at bind()
      if(reuse_address && setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) < 0) {
        errno = 0;
      }

      struct sockaddr_in6 sin6;
      memset(&sin6, 0, sizeof(sin6));
      sin6.sin6_family = AF_INET6;
      sin6.sin6_addr = in6addr_any;
      sin6.sin6_port = htons(port);
      if(::bind(server, (struct sockaddr*)&sin6, sizeof(sin6)) < 0) {
        CloseKeepingError(server);
        return -1;
      }

      return server;
    }

    // no IPv6 stack
    server = socket(AF_INET, type, protocol);
    if(server < 0) {
      return -1;
    }
    if(reuse_address && setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) < 0) {
      errno = 0;
    }

    struct sockaddr_in sin;
    memset(&sin, 0, sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_addr.s_addr = INADDR_ANY;
    sin.sin_port = htons(port);
    if(::bind(server, (struct sockaddr*)&sin, sizeof(sin)) < 0) {
      CloseKeepingError(server);
      return -1;
    }

    return server;
  }

  //
  // A server socket bound to one local address: a literal ("127.0.0.1",
  // "::1") or a name resolved with getaddrinfo. An empty or null host is the
  // dual-stack wildcard (BindAny). A name can resolve to several addresses
  // and one socket binds one, so this binds the first IPv4 address that
  // binds, else the first IPv6 one: "localhost" is 127.0.0.1 on every
  // platform, whatever order the resolver lists its addresses in. An IPv6
  // address is bound IPv6-only, so "::1" takes ::1 clients and nothing else.
  // On failure returns -1 with the reason in error (a name that does not
  // resolve is a resolver error). A name lookup can block: the caller parks
  // around it. reuse_address is as for BindAny.
  //
  static SOCKET BindAddress(const char* host, int port, int type, SocketError& error, bool reuse_address = true) {
    Startup();
    reuse_address = ReuseAddressFor(port, type, reuse_address);
    error = { 0, false };
    if(!host || !*host) {
      // BindAny keeps its failure in errno across its cleanup
      const SOCKET server = BindAny(port, type, reuse_address);
      if(server < 0) {
        error = { errno, false };
      }
      return server;
    }

    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = type;
    hints.ai_protocol = type == SOCK_DGRAM ? IPPROTO_UDP : IPPROTO_TCP;
    hints.ai_flags = AI_PASSIVE;

    struct addrinfo* result = nullptr;
    const std::string port_str = std::to_string(port);
    const int status = getaddrinfo(host, port_str.c_str(), &hints, &result);
    if(status != 0) {
      // the EAI_* codes are not errno values; EAI_SYSTEM means errno says why
      if(status == EAI_SYSTEM && errno != 0) {
        error = { errno, false };
      }
      else {
        error = { status, true };
      }
      return -1;
    }

    SOCKET server = -1;
    int last_error = EADDRNOTAVAIL;
    const int families[] = { AF_INET, AF_INET6 };
    for(int i = 0; i < 2 && server < 0; ++i) {
      for(struct addrinfo* ptr = result; ptr != nullptr; ptr = ptr->ai_next) {
        if(ptr->ai_family != families[i]) {
          continue;
        }

        SOCKET sock = socket(ptr->ai_family, ptr->ai_socktype, ptr->ai_protocol);
        if(sock < 0) {
          last_error = errno;
          continue;
        }

        if(ptr->ai_family == AF_INET6) {
          // Linux defaults to off: then "::" would take IPv4 clients too
          int v6_only = 1;
          if(setsockopt(sock, IPPROTO_IPV6, IPV6_V6ONLY, &v6_only, sizeof(v6_only)) < 0) {
            errno = 0;
          }
        }

        // non-fatal, as in BindAny; reuse_address false leaves it off (a UDP server)
        int reuse = 1;
        if(reuse_address && setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) < 0) {
          errno = 0;
        }

        if(::bind(sock, ptr->ai_addr, ptr->ai_addrlen) < 0) {
          last_error = errno;
          close(sock);
          continue;
        }

        server = sock;
        break;
      }
    }
    freeaddrinfo(result);

    if(server < 0) {
      error = { last_error, false };
    }

    return server;
  }

  //
  // A peer's numeric address and port. An IPv4 client of a dual-stack server
  // arrives as ::ffff:a.b.c.d and is reported as a.b.c.d, as it always was.
  //
  static void FormatAddress(const struct sockaddr* addr, char* buffer, size_t buffer_size, int& port) {
    buffer[0] = '\0';
    port = -1;
    if(addr->sa_family == AF_INET6) {
      const struct sockaddr_in6* addr6 = (const struct sockaddr_in6*)addr;
      if(IN6_IS_ADDR_V4MAPPED(&addr6->sin6_addr)) {
        inet_ntop(AF_INET, (const void*)&addr6->sin6_addr.s6_addr[12], buffer, buffer_size);
      }
      else {
        inet_ntop(AF_INET6, (const void*)&addr6->sin6_addr, buffer, buffer_size);
      }
      port = ntohs(addr6->sin6_port);
    }
    else if(addr->sa_family == AF_INET) {
      const struct sockaddr_in* addr4 = (const struct sockaddr_in*)addr;
      inet_ntop(AF_INET, (const void*)&addr4->sin_addr, buffer, buffer_size);
      port = ntohs(addr4->sin_port);
    }
  }

  static SOCKET Bind(int port) {
    return BindAny(port, SOCK_STREAM);
  }

  static bool Listen(SOCKET server, int backlog) {
    if(listen(server, backlog) < 0) {
      return false;
    }

    return true;
  }

  static SOCKET Accept(SOCKET server, char* client_address, int &client_port) {
    struct sockaddr_storage pin;
    socklen_t addrlen = sizeof(pin);

    SOCKET client = accept(server, (struct sockaddr*)&pin, &addrlen);
    if(client < 0) {
      client_address[0] = '\0';
      client_port = -1;
      return -1;
    }

    // Same default receive timeout Open() gives a connected socket. An
    // accepted socket had none, so a read on it blocked forever -- harmless
    // while a handler served one request and closed, but a server that holds
    // the connection open for a second request would park its thread on an
    // idle peer permanently. Best-effort: the connection is usable either way.
    struct timeval timeout;
    timeout.tv_sec = TCP_DEFAULT_RECV_TIMEOUT_MS / 1000;
    timeout.tv_usec = (TCP_DEFAULT_RECV_TIMEOUT_MS % 1000) * 1000;
    if(setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) < 0) {
      errno = 0;
    }

    // client_address holds INET6_ADDRSTRLEN (see SockTcpAccept)
    FormatAddress((struct sockaddr*)&pin, client_address, INET6_ADDRSTRLEN, client_port);

    return client;
  }

  // Writes, reads: error is the call's errno, or 0 when it worked
  static int WriteByte(const char value, SOCKET sock, int& error) {
    const int status = static_cast<int>(send(sock, &value, 1, 0));
    error = status < 0 ? errno : 0;
    return status;
  }

  static int WriteBytes(const char* values, int len, SOCKET sock, int& error) {
    // send() on a blocking socket is only obliged to accept SOME of the buffer.
    // Once the kernel send buffer fills it returns a short count, and a single
    // unlooped send() drops the remainder on the floor -- no error, no retry,
    // and callers here either push that partial count into Objeck or discard it
    // entirely (SockTcpOutString ignores the return). ReadBytes below has always
    // looped, and so has the TLS WriteBytes; only plain TCP did not.
    //
    // The buffer fills exactly when the peer is slow to drain it, which is the
    // normal case for an Objeck client and an Objeck server sharing a process:
    // the reader is not scheduled while the writer runs. That is why this showed
    // up as a large in-process transfer arriving short or not at all.
    //
    // A failure part way still returns what was sent, with the reason in error.
    error = 0;
    int total = 0;
    while(total < len) {
      const int status = static_cast<int>(send(sock, values + total, len - total, 0));
      if(status < 0) {
        error = errno;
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
  // with the reason in error (ETIMEDOUT when time ran out) otherwise.
  //
  // Called before every recv of a read that has a deadline, so a peer that sends
  // a byte at a time is held to the deadline: each wait is what is left of it, not
  // a fresh receive timeout.
  //
  static bool WaitReadable(SOCKET sock, long long deadline_ms, int read_ms, int& error) {
    if(deadline_ms <= 0) {
      return true;
    }

    const int wait_ms = SocketWaitBudget(deadline_ms, read_ms);
    if(wait_ms == 0) {
      error = ETIMEDOUT;
      return false;
    }

    struct pollfd pfd;
    pfd.fd = sock;
    pfd.events = POLLIN;
    pfd.revents = 0;
    int ready;
    do {
      ready = poll(&pfd, 1, wait_ms);
    }
    while(ready < 0 && errno == EINTR);

    if(ready == 0) {
      error = ETIMEDOUT;
      return false;
    }
    if(ready < 0) {
      error = errno;
      return false;
    }

    // readable, or hung up or in error: the recv that follows reports which
    return true;
  }

  // A read that SO_RCVTIMEO ended is EAGAIN on a blocking socket: reported as the
  // timeout it is, so a timed out read has one reason whichever limit ended it.
  static int ReadError(int error) {
    return error == EAGAIN || error == EWOULDBLOCK ? ETIMEDOUT : error;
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
    status = static_cast<int>(recv(sock, &value, 1, 0));
    if(status < 0) {
      error = ReadError(errno);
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
  // True when nothing is here yet: see Pipe::EndLineAtReturn.
  static bool EndLineAtReturn(SOCKET sock, int& error) {
    return Pipe::EndLineAtReturn(sock, error);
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
    const int status = static_cast<int>(recv(sock, &next, 1, MSG_PEEK));
    if(status < 0) {
      error = ReadError(errno);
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
      int status = static_cast<int>(recv(sock, values + total, len - total, 0));
      if(status < 0) {
        error = ReadError(errno);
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
    // the number may be handed out again: the next socket to have it starts clean
    DeferredLineFeed::Closing((size_t)sock);

    // A bare close() straight after send() can drop whatever is still queued in
    // the kernel send buffer, so the HTTP server's "write the response, close
    // the socket" sequence delivers nothing and the peer sees a reset with zero
    // bytes read. shutdown() hands the queued bytes off and sends FIN before the
    // descriptor goes away. Errors are ignored on purpose: the peer may already
    // have torn the connection down, and there is nothing useful to do here.
    //
    // A listening socket is another matter: it has nothing to send, and a thread
    // may be blocked in accept() on it. On Linux close() does not wake that
    // thread -- the blocked call keeps the socket alive and goes on waiting for a
    // client that can no longer be told the port -- and SHUT_WR does nothing to a
    // listener. So a server's accept loop never saw its Stop(): the thread stayed
    // parked until the process ended, and every program that ran a server waited
    // out the VM's two-second thread drain on its way out and left with a thread
    // still live. Shutting down the receiving side is what ends a blocked
    // accept() on Linux (it returns EINVAL), so a listener gets that first.
    // Connected sockets close exactly as before.
    int listening = 0;
    socklen_t listening_len = sizeof(listening);
    if(getsockopt(sock, SOL_SOCKET, SO_ACCEPTCONN, &listening, &listening_len) == 0 && listening) {
      shutdown(sock, SHUT_RDWR);
    }
    else {
      shutdown(sock, SHUT_WR);
    }
    close(sock);
  }

  // Ends this side's sending and leaves the socket open for reading: what was
  // written is handed off and followed by FIN, so the peer reads it and then
  // the end of the stream. Errors are ignored, as in Close: the peer may have
  // torn the connection down already.
  static void ShutdownSend(SOCKET sock) {
    shutdown(sock, SHUT_WR);
  }

  static bool SetKeepAlive(SOCKET sock, bool enable) {
    int val = enable ? 1 : 0;
    return setsockopt(sock, SOL_SOCKET, SO_KEEPALIVE, &val, sizeof(val)) == 0;
  }

  static bool SetNoDelay(SOCKET sock, bool enable) {
    int val = enable ? 1 : 0;
    return setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &val, sizeof(val)) == 0;
  }

  static bool SetRecvTimeout(SOCKET sock, int ms) {
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    return setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) == 0;
  }

  static bool SetSendTimeout(SOCKET sock, int ms) {
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    return setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) == 0;
  }

  static bool SetRecvBufSize(SOCKET sock, int bytes) {
    return setsockopt(sock, SOL_SOCKET, SO_RCVBUF, &bytes, sizeof(bytes)) == 0;
  }

  static bool SetSendBufSize(SOCKET sock, int bytes) {
    return setsockopt(sock, SOL_SOCKET, SO_SNDBUF, &bytes, sizeof(bytes)) == 0;
  }

private:
  // One connect attempt to one resolved address; -1 with the reason in error
  // when it fails, taken before the close() that cleans up.
  // A socket connected to itself: its own address and port are the ones it connected
  // to. The system picks a client's port from the same range a server's port of 0
  // comes from, so a client sent to a port nobody holds any more can be given that
  // very port. A UDP client then reads back the datagrams it sends, and a TCP client
  // completes a connection with itself, where both should hear that nobody is there
  // (100,000 UDP clients sent to a port just released on Linux: 5 read their own
  // datagram).
  static bool ConnectedToItself(SOCKET sock) {
    struct sockaddr_storage local, peer;
    socklen_t local_len = sizeof(local);
    socklen_t peer_len = sizeof(peer);
    memset(&local, 0, sizeof(local));
    memset(&peer, 0, sizeof(peer));
    if(getsockname(sock, (struct sockaddr*)&local, &local_len) != 0 || getpeername(sock, (struct sockaddr*)&peer, &peer_len) != 0) {
      return false;
    }
    if(local.ss_family != peer.ss_family) {
      return false;
    }
    if(local.ss_family == AF_INET) {
      const struct sockaddr_in* a = (const struct sockaddr_in*)&local;
      const struct sockaddr_in* b = (const struct sockaddr_in*)&peer;
      return a->sin_port == b->sin_port && memcmp(&a->sin_addr, &b->sin_addr, sizeof(a->sin_addr)) == 0;
    }
    if(local.ss_family == AF_INET6) {
      const struct sockaddr_in6* a = (const struct sockaddr_in6*)&local;
      const struct sockaddr_in6* b = (const struct sockaddr_in6*)&peer;
      return a->sin6_port == b->sin6_port && memcmp(&a->sin6_addr, &b->sin6_addr, sizeof(a->sin6_addr)) == 0;
    }
    return false;
  }

  static SOCKET ConnectAttempt(const struct addrinfo* addr, int timeout_ms, int& error) {
    SOCKET sock = socket(addr->ai_family, addr->ai_socktype, addr->ai_protocol);
    if(sock < 0) {
      error = errno;
      return -1;
    }

    if(timeout_ms <= 0) {
      if(connect(sock, addr->ai_addr, addr->ai_addrlen) < 0) {
        error = errno;
        close(sock);
        return -1;
      }
      return sock;
    }

    // Bounded: connect without blocking, then wait up to timeout_ms. F_GETFL
    // is checked as well: -1 | O_NONBLOCK is still -1, which would request
    // every flag bit here and then be "restored" onto the socket after.
    const int flags = fcntl(sock, F_GETFL, 0);
    if(flags < 0 || fcntl(sock, F_SETFL, flags | O_NONBLOCK) < 0) {
      error = errno;
      close(sock);
      return -1;
    }

    if(connect(sock, addr->ai_addr, addr->ai_addrlen) < 0) {
      if(errno != EINPROGRESS) {
        error = errno;
        close(sock);
        return -1;
      }

      // poll, not select: select cannot take a descriptor at or above FD_SETSIZE
      struct pollfd pfd;
      pfd.fd = sock;
      pfd.events = POLLOUT;
      pfd.revents = 0;
      int ready;
      do {
        ready = poll(&pfd, 1, timeout_ms);
      }
      while(ready < 0 && errno == EINTR);

      if(ready == 0) {
        error = ETIMEDOUT;
        close(sock);
        return -1;
      }
      if(ready < 0) {
        error = errno;
        close(sock);
        return -1;
      }

      // SO_ERROR is the connect's outcome. Unchecked, a failing getsockopt
      // leaves so_error at 0 and a connect that never completed reads as
      // successful.
      int so_error = 0;
      socklen_t len = sizeof(so_error);
      if(getsockopt(sock, SOL_SOCKET, SO_ERROR, &so_error, &len) < 0) {
        error = errno;
        close(sock);
        return -1;
      }
      if(so_error != 0) {
        error = so_error;
        close(sock);
        return -1;
      }
    }

    // Back to blocking. A failed restore leaves the socket non-blocking, so a
    // caller expecting a blocking read gets spurious EAGAIN instead of data --
    // fail the attempt rather than hand back that socket.
    if(fcntl(sock, F_SETFL, flags) < 0) {
      error = errno;
      close(sock);
      return -1;
    }

    return sock;
  }

  // how much a failed attempt's reason says (see Connect)
  static int ConnectErrorRank(int error) {
    switch(error) {
    case ECONNREFUSED:
    case ECONNRESET:
    case ETIMEDOUT:
      return 2;

    default:
      return 1;
    }
  }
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
      const char* v = getenv("OBJECK_TLS_INSECURE_SKIP_VERIFY");
      const bool on = v && (v[0] == '1' || v[0] == 't' || v[0] == 'T' || v[0] == 'y' || v[0] == 'Y');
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
      const char* val = getenv("OBJECK_TLS_RECV_TIMEOUT");
      if(val && *val) {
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
  // before trying the next, and the reason does not survive it: a refused TLS
  // connect could only say "the connection failed".
  //
  // connect_ms above 0 bounds each connect attempt, and deadline_ms (an instant on the
  // SocketNowMs clock, 0 for none) the connect as a whole (see IPSocket::Connect).
  static int ConnectNet(mbedtls_net_context& net, const char* address, int port, int type, SocketError& reason, int connect_ms = 0, long long deadline_ms = 0) {
    const SOCKET sock = IPSocket::Connect(address, port, type, connect_ms, reason, deadline_ms);
    if(sock < 0) {
      return reason.resolver ? MBEDTLS_ERR_NET_UNKNOWN_HOST : MBEDTLS_ERR_NET_CONNECT_FAILED;
    }

    net.fd = (int)sock;

    // TLS writes its handshake, and a client often its request, as several small records.
    // With Nagle's algorithm each waits for the ACK of the one before, which the peer holds
    // back some 40 ms: a handshake over loopback took 100 ms. Off for a TLS stream from the
    // start (best effort); TCPSecureSocket->SetNoDelay(false) turns it back on
    if(type == SOCK_STREAM && !IPSocket::SetNoDelay(sock, true)) {
      errno = 0;
    }

    // a stream socket starts with the TLS default receive timeout (best effort,
    // as IPSocket::Open's is): without it a quiet peer blocks a read forever
    const int recv_ms = DefaultRecvTimeoutMs();
    if(type == SOCK_STREAM && recv_ms > 0) {
      struct timeval tv;
      tv.tv_sec = recv_ms / 1000;
      tv.tv_usec = (recv_ms % 1000) * 1000;
      if(setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) < 0) {
        errno = 0;
      }
    }
    return 0;
  }

  static bool OpenH2(const char* address, int port, std::string& pem_file, SecureSocketCtx*& sctx) {
    TlsLibraryLock library_lock;
    sctx = new SecureSocketCtx();

    const char* pers = "objeck_ssl_h2_client";
    int ret = mbedtls_ctr_drbg_seed(&sctx->ctr_drbg, mbedtls_entropy_func, &sctx->entropy,
                                     (const unsigned char*)pers, strlen(pers));
    if(ret != 0) { sctx->SetError(ret); delete sctx; sctx = nullptr; return false; }

    std::string cert_path = pem_file.empty()
      ? UnicodeToBytes(GetLibraryPath()) + CACERT_PEM_FILE : pem_file;
    ret = mbedtls_x509_crt_parse_file(&sctx->cacert, cert_path.c_str());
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

    // ALPN: prefer h2, fallback to http/1.1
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

    // Verify h2 was negotiated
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
  static bool Open(const char* address, int port, std::string& pem_file, SecureSocketCtx*& sctx, int connect_ms = 0, long long deadline_ms = 0, int read_ms = 0) {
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

    ret = mbedtls_x509_crt_parse_file(&sctx->cacert, cert_path.c_str());
    if(ret < 0) {
      sctx->SetError(ret);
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
    status = mbedtls_ssl_read(&sctx->ssl, &value, 1);
    // These sockets are blocking.  When SO_RCVTIMEO expires, mbedtls_net_recv
    // maps EAGAIN/EWOULDBLOCK to WANT_READ; retrying here would turn a bounded
    // read into an infinite loop.  WANT_WRITE can arise from TLS protocol work
    // while reading, so only that condition is safe to retry.
    while(status == MBEDTLS_ERR_SSL_WANT_WRITE) {
      status = mbedtls_ssl_read(&sctx->ssl, &value, 1);
    }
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
        // On a blocking POSIX socket WANT_READ is also how mbedtls_net_recv
        // reports expiry of SO_RCVTIMEO.  Propagate it so callers can honor
        // their timeout instead of spinning forever.
        if(status == MBEDTLS_ERR_SSL_WANT_WRITE) {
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
      shutdown(sctx->net.fd, SHUT_WR);
      sctx->send_closed = true;
    }
  }

  static bool SetMinTLSVersion(SecureSocketCtx* sctx, int ver) {
    if(!sctx) return false;
    // ver: 12 = TLS 1.2, 13 = TLS 1.3
#if defined(MBEDTLS_VERSION_NUMBER) && MBEDTLS_VERSION_NUMBER >= 0x03000000
    mbedtls_ssl_conf_min_tls_version(&sctx->conf, (mbedtls_ssl_protocol_version)ver);
#else
    int minor = (ver == 13) ? MBEDTLS_SSL_MINOR_VERSION_4 : MBEDTLS_SSL_MINOR_VERSION_3;
    mbedtls_ssl_conf_min_version(&sctx->conf, MBEDTLS_SSL_MAJOR_VERSION_3, minor);
#endif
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
    const mbedtls_md_info_t* md_info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if(!md_info || mbedtls_md(md_info, cert->raw.p, cert->raw.len, hash) != 0) return "";

    char hex[65];
    for(int i = 0; i < 32; i++) {
      snprintf(hex + i * 2, 3, "%02x", hash[i]);
    }
    return std::string(hex, 64);
  }

  static bool SetKeepAlive(SecureSocketCtx* sctx, bool enable) {
    if(!sctx) return false;
    int val = enable ? 1 : 0;
    return setsockopt(sctx->net.fd, SOL_SOCKET, SO_KEEPALIVE, &val, sizeof(val)) == 0;
  }

  static bool SetNoDelay(SecureSocketCtx* sctx, bool enable) {
    if(!sctx) return false;
    int val = enable ? 1 : 0;
    return setsockopt(sctx->net.fd, IPPROTO_TCP, TCP_NODELAY, &val, sizeof(val)) == 0;
  }

  static bool SetRecvTimeout(SecureSocketCtx* sctx, int ms) {
    if(!sctx) return false;
    sctx->read_ms = ms > 0 ? ms : 0;
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    return setsockopt(sctx->net.fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) == 0;
  }

  static bool SetSendTimeout(SecureSocketCtx* sctx, int ms) {
    if(!sctx) return false;
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    return setsockopt(sctx->net.fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) == 0;
  }

  static bool SetRecvBufSize(SecureSocketCtx* sctx, int bytes) {
    if(!sctx) return false;
    return setsockopt(sctx->net.fd, SOL_SOCKET, SO_RCVBUF, &bytes, sizeof(bytes)) == 0;
  }

  static bool SetSendBufSize(SecureSocketCtx* sctx, int bytes) {
    if(!sctx) return false;
    return setsockopt(sctx->net.fd, SOL_SOCKET, SO_SNDBUF, &bytes, sizeof(bytes)) == 0;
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

    ret = mbedtls_x509_crt_parse_file(&sctx->cacert, cert_path.c_str());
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
   static  std::vector<std::string> CommandOutput(const char* c, int& status) {
      std::vector<std::string> output;

     // create temporary file
     const std::string tmp_file_name = File::TempName();
     FILE* file = File::FileOpen(tmp_file_name.c_str(), "wb");
     if(file) {
       fclose(file);

       std::string str_cmd(c);
       // quoted, so a temp path with a space stays one word (mkstemp's
       // template has no quote of its own)
       str_cmd += " > '";
       str_cmd += tmp_file_name;
       str_cmd += "'";
       // Windows appends 2>&1, so Runtime->Command() captured stderr there and
       // silently dropped it on Linux/macOS.
       str_cmd += " 2>&1";

       status = std::system(str_cmd.c_str());

       // read file output
       std::ifstream file_out(tmp_file_name.c_str());
       if(file_out.is_open()) {
         std::string line_out;
         while(getline(file_out, line_out)) {
           output.push_back(line_out);
         }
       }
       // output that cannot be read is not a command that said nothing
       if(!file_out.is_open() || file_out.bad()) {
         status = status ? status : -1;
       }
       file_out.close();

       // delete file
       remove(tmp_file_name.c_str());
     }
     else {
       // the command did not run
       status = -1;
     }

     return output;
   }

  static std::string GetPlatform() {
    std::string platform;
    struct utsname uts;

    if(uname(&uts) < 0) {
      platform = "Unknown";
    }
    else {
      platform += uts.sysname;
      platform += " ";
      platform += uts.release;
      platform += ", ";
      platform += uts.machine;
    }

    return platform;
  }
};

#endif
