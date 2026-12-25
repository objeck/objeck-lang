/***************************************************************************
* Debug Adapter Protocol (DAP) implementation for the Objeck debugger
*
* Implements the DAP specification over stdin/stdout using JSON-RPC
* with Content-Length framing. Launched via: obd --dap
*
* Copyright (c) 2026, Randy Hollines
* All rights reserved.
*
* See LICENSE file for full copyright notice.
***************************************************************************/

#include "dap.h"
#include <chrono>
#include <cstdlib>
#include <deque>
#include <set>

#ifdef _WIN32
#include <io.h>
#include <share.h>
#include <fcntl.h>
#include <stdio.h>
#include <windows.h>
#define DUP _dup
#define DUP2 _dup2
#define READ _read
#define WRITE _write
#define CLOSE _close
#define PIPE(fds) _pipe(fds, 4096, _O_BINARY)
#define FILENO _fileno
#else
#include <unistd.h>
#include <fcntl.h>
#include <stdio.h>
#define DUP dup
#define DUP2 dup2
#define READ read
#define WRITE write
#define CLOSE close
#define PIPE(fds) pipe(fds)
#define FILENO fileno
#endif

using namespace Runtime;

// ============================================
// Request arguments
// ============================================

// An argument a request cannot be carried out with. Run() answers the request
// with the message; the handler that threw has changed nothing yet.
struct DapArgError {
  std::string message;
};

// Every member of a request's 'arguments' is read through one of these. A
// member that is missing or null is optional and takes the default; one of the
// wrong type, or a number that does not fit, is refused by name. The JSON
// library's own readers answered with an internal error text at best, and an
// integer it converts without a range check became another number: 'start: -1'
// indexed an array with it, and 2^32 + 1 named line 1.
static const json& Member(const json& args, const char* name)
{
  static const json absent;
  if(!args.is_object()) {
    return absent;
  }
  const json::const_iterator found = args.find(name);
  return found == args.end() ? absent : *found;
}

static int64_t Int64Arg(const json& args, const char* name, int64_t missing, int64_t low, int64_t high)
{
  const json& value = Member(args, name);
  if(value.is_null()) {
    return missing;
  }
  if(!value.is_number_integer()) {
    throw DapArgError{std::string("'") + name + "' must be an integer"};
  }
  const bool too_large = value.is_number_unsigned() && value.get<uint64_t>() > (uint64_t)INT64_MAX;
  if(too_large || value.get<int64_t>() < low || value.get<int64_t>() > high) {
    throw DapArgError{std::string("'") + name + "' is out of range"};
  }
  return value.get<int64_t>();
}

static int IntArg(const json& args, const char* name, int missing, int low = 0)
{
  return (int)Int64Arg(args, name, missing, low, INT_MAX);
}

static bool BoolArg(const json& args, const char* name, bool missing)
{
  const json& value = Member(args, name);
  if(value.is_null()) {
    return missing;
  }
  if(!value.is_boolean()) {
    throw DapArgError{std::string("'") + name + "' must be true or false"};
  }
  return value.get<bool>();
}

static std::string StringArg(const json& args, const char* name, const std::string& missing = "")
{
  const json& value = Member(args, name);
  if(value.is_null()) {
    return missing;
  }
  if(!value.is_string()) {
    throw DapArgError{std::string("'") + name + "' must be a string"};
  }
  return value.get<std::string>();
}

static json ObjectArg(const json& args, const char* name)
{
  const json& value = Member(args, name);
  if(value.is_null()) {
    return json::object();
  }
  if(!value.is_object()) {
    throw DapArgError{std::string("'") + name + "' must be an object"};
  }
  return value;
}

// An array whose elements are all objects, or all strings
static json ArrayArg(const json& args, const char* name, bool of_objects = true)
{
  const json& value = Member(args, name);
  if(value.is_null()) {
    return json::array();
  }
  if(!value.is_array()) {
    throw DapArgError{std::string("'") + name + "' must be an array"};
  }
  for(const json& element : value) {
    if(of_objects ? !element.is_object() : !element.is_string()) {
      throw DapArgError{std::string("'") + name + "' must be an array of " + (of_objects ? "objects" : "strings")};
    }
  }
  return value;
}

// 'format: {hex: true}' of variables and evaluate
static bool HexArg(const json& args)
{
  return BoolArg(ObjectArg(args, "format"), "hex", false);
}

// A source line. A line that no file has is not a malformed request: the
// breakpoint on it is answered as one that cannot be set.
static int LineOf(const json& args, const char* name)
{
  const int64_t line = Int64Arg(args, name, 0, INT64_MIN, INT64_MAX);
  return line < 1 || line > INT_MAX ? 0 : (int)line;
}

// ============================================
// Construction
// ============================================

DapAdapter::DapAdapter()
{
  debugger = nullptr;
  seq = 1;
  is_initialized = false;
  is_launched = false;
  is_configured = false;
  is_started = false;
  worker_looping = false;
  is_terminated = false;
  is_stopped = false;
  resume_requested = false;
  step_into_requested = false;
  step_over_requested = false;
  step_out_requested = false;
  disconnect_requested = false;
  restart_requested = false;
  break_on_exception = false;
  client_supports_variable_paging = false;
  client_supports_progress = false;
  client_supports_invalidated = false;
  format_hex = false;
  current_request_seq = 0;
  startup_progress_open = false;
  stopped_frame = nullptr;
  stopped_call_stack = nullptr;
  stopped_call_stack_pos = 0;
  stopped_line = 0;
  dap_in_fd = -1;
  dap_out_fd = -1;
  prog_stdout_pipe[0] = prog_stdout_pipe[1] = -1;
  prog_stderr_pipe[0] = prog_stderr_pipe[1] = -1;
}

DapAdapter::~DapAdapter()
{
  if(debugger) {
    delete debugger;
    debugger = nullptr;
  }
}

// ============================================
// JSON-RPC Transport
// ============================================

// No editor sends a request anywhere near this; it keeps a damaged length from
// allocating gigabytes before the read fails.
static const size_t MAX_DAP_MESSAGE_SIZE = 64 * 1024 * 1024;

// Requests, in the order they arrived, plus the ids of those a 'cancel' named.
// The thread that reads the editor's input owns no adapter state, only this, which
// it shares with the adapter: that thread may still be blocked in read() after the
// adapter is gone (the process is on its way out), so it must not point into it.
struct DapAdapter::Inbox {
  std::mutex mtx;
  std::condition_variable cv;
  std::deque<std::string> queue;
  bool closed = false;
  std::set<int> cancelled;

  bool Pop(std::string& message) {
    std::unique_lock<std::mutex> lock(mtx);
    cv.wait(lock, [this]() { return !queue.empty() || closed; });
    if(queue.empty()) {
      return false;
    }
    message = std::move(queue.front());
    queue.pop_front();
    return true;
  }

  // the next message that has already arrived, without waiting for one
  bool TryPop(std::string& message) {
    std::lock_guard<std::mutex> lock(mtx);
    if(queue.empty()) {
      return false;
    }
    message = std::move(queue.front());
    queue.pop_front();
    return true;
  }

  bool IsCancelled(int request_seq) {
    std::lock_guard<std::mutex> lock(mtx);
    return cancelled.count(request_seq) > 0;
  }

  void Forget(int request_seq) {
    std::lock_guard<std::mutex> lock(mtx);
    cancelled.erase(request_seq);
  }
};

static std::string ReadFramedMessage(int fd);

// Reads requests until the channel closes. A 'cancel' is recorded here, the
// moment it is read, and not when the main thread gets to it: the request it
// names may be the one the main thread is working on right now.
static void ReadRequests(std::shared_ptr<DapAdapter::Inbox> inbox, int fd)
{
  while(true) {
    std::string message = ReadFramedMessage(fd);
    std::lock_guard<std::mutex> lock(inbox->mtx);
    if(message.empty()) {
      inbox->closed = true;
      inbox->cv.notify_all();
      return;
    }

    if(message.find("\"cancel\"") != std::string::npos) {
      try {
        json parsed = json::parse(message);
        // read as the main thread reads it; what it will refuse names nothing
        if(parsed.is_object() && StringArg(parsed, "command") == "cancel" && Member(ObjectArg(parsed, "arguments"), "requestId").is_number()) {
          const int request_id = IntArg(ObjectArg(parsed, "arguments"), "requestId", 0);
          // bounded: ids of requests that already finished are never taken back out
          if(inbox->cancelled.size() > 1024) {
            inbox->cancelled.clear();
          }
          inbox->cancelled.insert(request_id);
        }
      }
      catch(const json::exception&) {
        // not a request the main thread can answer either
      }
      catch(const DapArgError&) {
        // the main thread answers it with the error
      }
    }

    inbox->queue.push_back(std::move(message));
    inbox->cv.notify_all();
  }
}

std::string DapAdapter::ReadMessage()
{
  return ReadFramedMessage(dap_in_fd);
}

static std::string ReadFramedMessage(int dap_in_fd)
{
  // Read Content-Length header from the saved DAP input fd. We must
  // not use std::cin here because the underlying fd may be the same as
  // the program's redirected stdin in some configurations; the dup'd
  // dap_in_fd is the canonical channel.
  std::string header;
  while(true) {
    char ch;
    int n = READ(dap_in_fd, &ch, 1);
    if(n <= 0) {
      return "";
    }
    header += ch;
    if(header.size() >= 4 && header.substr(header.size() - 4) == "\r\n\r\n") {
      break;
    }
  }

  // Parse content length
  size_t pos = header.find("Content-Length: ");
  if(pos == std::string::npos) {
    return "";
  }
  // The value runs to the end of its line. It went through std::stoi, which
  // threw out of obd on text that was not a number or did not fit an int, and
  // a negative one reached std::string's size. A frame that cannot be read is
  // the end of the session, as a closed channel is.
  const size_t value_end = header.find('\r', pos + 16);
  std::string value = header.substr(pos + 16, value_end == std::string::npos ? std::string::npos : value_end - (pos + 16));
  while(!value.empty() && value.back() == ' ') {
    value.pop_back();
  }
  size_t declared = 0;
  if(!objeck_parse::ToIndex(value, declared) || declared > MAX_DAP_MESSAGE_SIZE) {
    return "";
  }
  const int length = (int)declared;

  // Read body
  std::string body(length, '\0');
  int total = 0;
  while(total < length) {
    int n = READ(dap_in_fd, &body[total], length - total);
    if(n <= 0) {
      return "";
    }
    total += n;
  }

  return body;
}

void DapAdapter::SendMessage(json& msg)
{
  // Serialize against output reader threads which also write framed
  // messages to dap_out_fd. Without this lock, the headers and bodies
  // of concurrent sends would interleave on the wire.
  std::lock_guard<std::mutex> lock(send_mtx);

  // The sequence number is taken here, under the same lock that orders the
  // frames. It used to be taken by SendResponse/SendEvent before this point,
  // as a plain int incremented from the request thread and both output readers:
  // two threads could read the same value (a duplicated seq), and one that took
  // 7 could be overtaken by another that took 8, putting 8 on the wire first.
  msg["seq"] = seq++;

  // 'replace', not the default 'strict': dump() throws type_error 316 on a byte
  // sequence that is not UTF-8, and this is reached from the output reader
  // threads, which have no handler -- the exception ends the whole process
  // (std::terminate) over a program that printed an unlucky byte. A bad
  // sequence is sent as U+FFFD instead; OutputReaderLoop keeps characters whole
  // across reads, so this is for what is genuinely not text.
  std::string body = msg.dump(-1, ' ', false, json::error_handler_t::replace);
  std::string header = "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n";
  // A short or failed write means the client went away mid-message. There is
  // no channel left to report that on -- this IS the channel -- so the result
  // is looked at and deliberately dropped rather than silently ignored.
  [[maybe_unused]] const auto header_written = WRITE(dap_out_fd, header.data(), (unsigned int)header.size());
  [[maybe_unused]] const auto body_written = WRITE(dap_out_fd, body.data(), (unsigned int)body.size());
}

// ============================================
// Stdio redirection (program stdout/stderr -> DAP output events)
// ============================================

void DapAdapter::RedirectProgramStdio()
{
  // Save the real DAP fds before we touch process stdio. After this
  // function, std::cout / std::cerr / printf / wprintf will all flow
  // into the capture pipes; only writes to dap_out_fd / dap_in_fd reach
  // the editor's DAP transport.
#ifdef _WIN32
  _setmode(_fileno(stdin), _O_BINARY);
  _setmode(_fileno(stdout), _O_BINARY);
#endif
  dap_out_fd = DUP(FILENO(stdout));
  dap_in_fd = DUP(FILENO(stdin));

  // The protocol reader owns the editor's stdin through dap_in_fd. Leaving fd 0
  // pointing at the same pipe let a debuggee that reads the console (ReadLine,
  // stdin.Read) take bytes of the next DAP request, corrupting the stream, and
  // starve the adapter of them. Point fd 0 at the null device instead: the
  // program sees end-of-input and the protocol stream is only ever read by us.
#ifdef _WIN32
  int null_in_fd = -1;
  if(_sopen_s(&null_in_fd, "NUL", _O_RDONLY | _O_BINARY, _SH_DENYNO, 0) != 0) {
    null_in_fd = -1;
  }
#else
  const int null_in_fd = open("/dev/null", O_RDONLY);
#endif
  if(null_in_fd >= 0) {
    DUP2(null_in_fd, FILENO(stdin));
    if(null_in_fd != FILENO(stdin)) {
      CLOSE(null_in_fd);
    }
    clearerr(stdin);
  }

  // Capture program stdout
  if(PIPE(prog_stdout_pipe) == 0) {
    std::wcout.flush();
    std::cout.flush();
    fflush(stdout);
    DUP2(prog_stdout_pipe[1], FILENO(stdout));
    CLOSE(prog_stdout_pipe[1]);
    prog_stdout_pipe[1] = -1;
    // unitbuf forces std::wcout / std::cout to flush after every
    // insertion. The C++ wide stream has its own buffer separate from
    // the C FILE*, so without unitbuf the user program's PrintLine
    // output sits in std::wcout's buffer and never reaches the pipe
    // until process exit.
    std::cout.setf(std::ios::unitbuf);
    std::wcout.setf(std::ios::unitbuf);
  }

  // Capture program stderr
  if(PIPE(prog_stderr_pipe) == 0) {
    std::wcerr.flush();
    std::cerr.flush();
    fflush(stderr);
    DUP2(prog_stderr_pipe[1], FILENO(stderr));
    CLOSE(prog_stderr_pipe[1]);
    prog_stderr_pipe[1] = -1;
    std::cerr.setf(std::ios::unitbuf);
    std::wcerr.setf(std::ios::unitbuf);
  }
}

// How many bytes at the end of 'data' begin a UTF-8 sequence that the bytes
// after them (not yet read) would have to complete. 0 when the data ends on a
// character boundary or in something that is not UTF-8 at all (that is left to
// the JSON encoder's 'replace' handler: waiting for more would never help).
#ifndef _WIN32
static size_t IncompleteUtf8Tail(const std::string& data)
{
  const size_t size = data.size();
  // a sequence is at most four bytes, so only the last three can be a lead byte
  // whose continuation bytes have not arrived
  for(size_t back = 1; back <= 3 && back <= size; ++back) {
    const unsigned char ch = (unsigned char)data[size - back];
    if((ch & 0xC0) == 0x80) {
      continue;                       // a continuation byte: keep looking for its lead
    }
    size_t need = 0;
    if(ch >= 0xC2 && ch <= 0xDF) {
      need = 2;
    }
    else if(ch >= 0xE0 && ch <= 0xEF) {
      need = 3;
    }
    else if(ch >= 0xF0 && ch <= 0xF4) {
      need = 4;
    }
    return need > back ? back : 0;
  }
  return 0;
}
#endif

void DapAdapter::OutputReaderLoop(int fd, const std::string& category)
{
  // Read raw bytes from the program's redirected stdio pipe and forward
  // each chunk as a DAP `output` event. On Windows the VM writes to
  // std::wcout, so the bytes in the pipe are UTF-16 LE wide chars; we
  // decode them to UTF-8 before sending the event so the editor displays
  // text correctly. On POSIX std::wcout converts to the locale encoding
  // (UTF-8 in modern setups), so we forward bytes as-is.
  //
  // A read returns whatever is in the pipe, up to the buffer size, so it can end
  // in the middle of a character: of a UTF-8 sequence on POSIX, of a UTF-16
  // surrogate pair on Windows. That tail is held back and joined to the next
  // read, so a character is never split across two `output` events (the JSON
  // encoder cannot represent half of one).
  char buf[2048];
  // bytes carried over from the previous read: an odd byte of a UTF-16 code
  // unit and a lone high surrogate (Windows), or the start of a UTF-8 sequence
  std::string pending;

  auto emit = [this, &category](const std::string& utf8) {
    if(!utf8.empty()) {
      json body;
      body["category"] = category;
      body["output"] = utf8;
      SendEvent("output", body);
    }
  };

#ifdef _WIN32
  // converts whole UTF-16 code units to UTF-8; 'wide' is 'wlen' units long
  auto convert = [&emit](const wchar_t* wide, int wlen) {
    if(wlen > 0) {
      int ulen = WideCharToMultiByte(CP_UTF8, 0, wide, wlen, nullptr, 0, nullptr, nullptr);
      if(ulen > 0) {
        std::string utf8(ulen, '\0');
        WideCharToMultiByte(CP_UTF8, 0, wide, wlen, &utf8[0], ulen, nullptr, nullptr);
        emit(utf8);
      }
    }
  };
#endif

  while(true) {
    int n = READ(fd, buf, sizeof(buf));
    if(n <= 0) {
      // Pipe closed (program ended) or error. Whatever is still held back is
      // all there will ever be of it: send it (an incomplete character becomes
      // U+FFFD) before the last chunk is declared sent, so whoever waits in
      // DrainProgramOutput may go on.
#ifdef _WIN32
      convert((const wchar_t*)pending.data(), (int)(pending.size() / 2));
#else
      emit(pending);
#endif
      CLOSE(fd);
      {
        // notify with the lock held: whoever waits for readers_running == 0 may destroy the
        // condition variable the moment it sees the count, so the notify must be finished by then
        std::lock_guard<std::mutex> lock(reader_mtx);
        readers_running--;
        reader_cv.notify_all();
      }
      return;
    }

    readers_forwarding++;
    readers_bytes += n;
    pending.append(buf, n);

#ifdef _WIN32
    // whole code units only, and not ending between the halves of a pair
    int wlen = (int)(pending.size() / 2);
    const wchar_t* wide = (const wchar_t*)pending.data();
    if(wlen > 0 && wide[wlen - 1] >= 0xD800 && wide[wlen - 1] <= 0xDBFF) {
      wlen--;
    }
    convert(wide, wlen);
    pending.erase(0, (size_t)wlen * 2);
#else
    const size_t keep = IncompleteUtf8Tail(pending);
    emit(pending.substr(0, pending.size() - keep));
    pending.erase(0, pending.size() - keep);
#endif
    readers_forwarding--;
  }
}

void DapAdapter::StartOutputReaders()
{
  if(prog_stdout_pipe[0] >= 0) {
    int fd = prog_stdout_pipe[0];
    {
      std::lock_guard<std::mutex> lock(reader_mtx);
      readers_running++;
    }
    stdout_reader_thread = std::thread([this, fd]() {
      this->OutputReaderLoop(fd, "stdout");
    });
    stdout_reader_thread.detach();
  }
  if(prog_stderr_pipe[0] >= 0) {
    int fd = prog_stderr_pipe[0];
    {
      std::lock_guard<std::mutex> lock(reader_mtx);
      readers_running++;
    }
    stderr_reader_thread = std::thread([this, fd]() {
      this->OutputReaderLoop(fd, "stderr");
    });
    stderr_reader_thread.detach();
  }
}

void DapAdapter::DrainProgramOutput()
{
  // What the program printed last may still be in its pipes, or in a reader
  // thread's hands, when the VM thread reports the end: the readers forward it
  // as `output` events on their own schedule, so a `terminated` sent now could
  // reach the editor before the output it is the end of -- run_dap_tests.py's
  // "program's non-ASCII output arrives in an output event" failed that way
  // on the macOS runners (runs 40249649989 and 40279448526). Flush the
  // streams, move the program's stdout and stderr onto fresh pipes (so a
  // restarted program is still captured), which closes the old pipes' only
  // write ends, wait for the readers to reach end-of-file and send what was
  // left, and read the new pipes from here on. A child process the program
  // left behind would hold the old write end open; two seconds is the most
  // the end of a session waits for it. A client that is slow to read is not
  // such a child: while a reader is still sending, the wait goes on, up to
  // more than the pipes can hold (a child that never stops printing).
  std::wcout.flush();
  std::cout.flush();
  fflush(stdout);
  std::wcerr.flush();
  std::cerr.flush();
  fflush(stderr);

  int out_pipe[2] = { -1, -1 };
  int err_pipe[2] = { -1, -1 };
  if(prog_stdout_pipe[0] >= 0 && PIPE(out_pipe) == 0) {
    DUP2(out_pipe[1], FILENO(stdout));
    CLOSE(out_pipe[1]);
  }
  if(prog_stderr_pipe[0] >= 0 && PIPE(err_pipe) == 0) {
    DUP2(err_pipe[1], FILENO(stderr));
    CLOSE(err_pipe[1]);
  }

  {
    const size_t most = readers_bytes + 256 * 1024;
    std::unique_lock<std::mutex> lock(reader_mtx);
    while(!reader_cv.wait_for(lock, std::chrono::seconds(2), [this]() { return readers_running == 0; }) &&
          readers_forwarding > 0 && readers_bytes < most) {
    }
  }

  // the old readers own the old read ends and close them on end-of-file; a
  // reader still waiting on a write end some child holds keeps its pipe
  if(out_pipe[0] >= 0) {
    prog_stdout_pipe[0] = out_pipe[0];
  }
  if(err_pipe[0] >= 0) {
    prog_stderr_pipe[0] = err_pipe[0];
  }
  if(out_pipe[0] >= 0 || err_pipe[0] >= 0) {
    StartOutputReaders();
  }
}

void DapAdapter::SendResponse(int request_seq, const std::string& command, const json& body, bool success, const std::string& message)
{
  json response;
  response["type"] = "response";
  response["request_seq"] = request_seq;
  response["command"] = command;
  response["success"] = success;

  if(!body.empty()) {
    response["body"] = body;
  }

  if(!message.empty()) {
    response["message"] = message;
  }

  SendMessage(response);
}

void DapAdapter::SendEvent(const std::string& event, const json& body)
{
  json evt;
  evt["type"] = "event";
  evt["event"] = event;

  if(!body.empty()) {
    evt["body"] = body;
  }

  SendMessage(evt);
}

// ============================================
// Main DAP Message Loop
// ============================================

void DapAdapter::Run()
{
  // Save real stdin/stdout and redirect process stdout/stderr to pipes
  // BEFORE we touch any DAP I/O. From this point on, std::cout and the
  // VM's print opcodes write to the capture pipes; only DAP framed
  // messages (via SendMessage / ReadMessage) reach the editor.
  RedirectProgramStdio();
  StartOutputReaders();
  session_thread = std::this_thread::get_id();
  Debugger::SetExitHook(this);

  // The editor's requests are read on a thread of their own; it is never joined
  // (it may be blocked in read() when the session ends) and keeps only the inbox.
  inbox = std::make_shared<Inbox>();
  std::thread(ReadRequests, inbox, dap_in_fd).detach();

  while(!disconnect_requested) {
    std::string msg_str;
    if(!inbox->Pop(msg_str)) {
      // The client is gone without a word, as an editor that crashed is. A stopped
      // program would wait for it for ever, and this process with it.
      EndSession();
      break;
    }

    json msg;
    std::string command;
    int request_seq = 0;
    try {
      msg = json::parse(msg_str);
      // Only a request is answered. This adapter sends none of its own, so a
      // response is to nothing, and a message that is no object has no seq.
      if(!msg.is_object() || StringArg(msg, "type", "request") != "request") {
        continue;
      }
      request_seq = IntArg(msg, "seq", 0);
      command = StringArg(msg, "command");
      const json args = ObjectArg(msg, "arguments");
      current_request_seq = request_seq;

      // A request cancelled before its turn is not started
      if(command != "cancel" && inbox->IsCancelled(request_seq)) {
        inbox->Forget(request_seq);
        SendResponse(request_seq, command, json::object(), false, "cancelled");
        continue;
      }

      if(command == "initialize") {
        HandleInitialize(request_seq, args);
      }
      else if(command == "launch") {
        HandleLaunch(request_seq, args);
      }
      else if(command == "setBreakpoints") {
        HandleSetBreakpoints(request_seq, args);
      }
      else if(command == "configurationDone") {
        HandleConfigurationDone(request_seq, args);
      }
      else if(command == "threads") {
        HandleThreads(request_seq);
      }
      else if(command == "stackTrace") {
        HandleStackTrace(request_seq, args);
      }
      else if(command == "scopes") {
        HandleScopes(request_seq, args);
      }
      else if(command == "variables") {
        HandleVariables(request_seq, args);
      }
      else if(command == "continue") {
        HandleContinue(request_seq, args);
      }
      else if(command == "next") {
        HandleNext(request_seq, args);
      }
      else if(command == "stepIn") {
        HandleStepIn(request_seq, args);
      }
      else if(command == "stepOut") {
        HandleStepOut(request_seq, args);
      }
      else if(command == "stepInTargets") {
        HandleStepInTargets(request_seq, args);
      }
      else if(command == "gotoTargets") {
        HandleGotoTargets(request_seq, args);
      }
      else if(command == "goto") {
        HandleGoto(request_seq, args);
      }
      else if(command == "cancel") {
        HandleCancel(request_seq, args);
      }
      else if(command == "disassemble") {
        HandleDisassemble(request_seq, args);
      }
      else if(command == "pause") {
        HandlePause(request_seq, args);
      }
      else if(command == "disconnect") {
        HandleDisconnect(request_seq, args);
      }
      else if(command == "evaluate") {
        HandleEvaluate(request_seq, args);
      }
      else if(command == "setVariable") {
        HandleSetVariable(request_seq, args);
      }
      else if(command == "setFunctionBreakpoints") {
        HandleSetFunctionBreakpoints(request_seq, args);
      }
      else if(command == "setExceptionBreakpoints") {
        HandleSetExceptionBreakpoints(request_seq, args);
      }
      else if(command == "restart") {
        HandleRestart(request_seq, args);
      }
      else if(command == "terminate") {
        HandleTerminate(request_seq, args);
      }
      else if(command == "breakpointLocations") {
        HandleBreakpointLocations(request_seq, args);
      }
      else if(command == "exceptionInfo") {
        HandleExceptionInfo(request_seq, args);
      }
      else if(command == "setExpression") {
        HandleSetExpression(request_seq, args);
      }
      else if(command == "completions") {
        HandleCompletions(request_seq, args);
      }
      else if(command == "modules") {
        HandleModules(request_seq, args);
      }
      else if(command == "loadedSources") {
        HandleLoadedSources(request_seq, args);
      }
      else if(command == "dataBreakpointInfo") {
        HandleDataBreakpointInfo(request_seq, args);
      }
      else if(command == "setDataBreakpoints") {
        HandleSetDataBreakpoints(request_seq, args);
      }
      else if(command == "attach") {
        // The catch-all below answered success, after which no Debugger was
        // ever constructed and the session hung with no diagnosis. This adapter
        // is launch-only; say that.
        SendResponse(request_seq, command, json::object(), false,
                     "Attach is not supported; use a launch configuration");
      }
      else {
        // A request this adapter does not implement. Answering success told the
        // client the request had been carried out, and any body it expected back
        // (a source's text, a goto's targets) was missing; DAP clients cope with
        // a failed optional request, and cannot cope with a false success.
        SendResponse(request_seq, command, json::object(), false,
                     "Unsupported request '" + command + "'");
      }
      inbox->Forget(request_seq);
    }
    catch(const json::parse_error&) {
      // garbled bytes: there is no seq to answer, so drop the message as before
      continue;
    }
    catch(const DapArgError& e) {
      // an argument the handler cannot work with; it said which
      SendResponse(request_seq, command, json::object(), false, e.message);
    }
    catch(const std::exception& e) {
      // Nothing one request does may end the session: an exception that unwinds
      // out of Run() ends the process. The arguments are checked before they
      // are used, so what arrives here is unforeseen (the JSON library's own
      // errors, no memory); answer with a DAP error and keep serving.
      SendResponse(request_seq, command, json::object(), false, e.what());
    }
  }

  // A client may have sent more before it saw the end: 'terminate' is commonly
  // followed by 'disconnect'. Each request that has arrived is answered.
  std::string late_message;
  while(disconnect_requested && inbox->TryPop(late_message)) {
    try {
      const json msg = json::parse(late_message);
      if(msg.is_object() && StringArg(msg, "type", "request") == "request") {
        const std::string command = StringArg(msg, "command");
        const bool ending = command == "disconnect" || command == "terminate";
        SendResponse(IntArg(msg, "seq", 0), command, json::object(), ending, ending ? "" : "The session has ended");
      }
    }
    catch(const std::exception&) {
      // no seq to answer
    }
    catch(const DapArgError&) {
    }
  }

  // Wait for the VM thread to finish before tearing anything down.
  // The VM checks IsDisconnected() at every breakpoint check, so once
  // disconnect_requested is true the VM will exit DapRun() within at
  // most one bytecode dispatch (typically microseconds). Joining
  // (rather than detaching) eliminates the race where the VM is still
  // executing while the C runtime tears down its state, which used to
  // cause an access violation (0xC0000005) on disconnect.
  {
    std::unique_lock<std::mutex> lock(mtx);
    cv.wait(lock, [this]() { return !vm_running || program_exited; });
  }
  if(program_exited) {
    // the program's thread is parked in OnProgramExit and cannot be joined
    if(vm_thread.joinable()) {
      vm_thread.detach();
    }
  }
  else if(vm_thread.joinable()) {
    vm_thread.join();
  }
  Debugger::SetExitHook(nullptr);

  // Restore the original stdout/stderr fds before returning so the C
  // runtime's static cleanup at process exit doesn't try to flush a
  // closed pipe (which triggers Windows __fastfail / 0xC0000409). The
  // output reader threads will see EOF on the pipe and exit cleanly.
  if(dap_out_fd >= 0) {
    fflush(stdout);
    DUP2(dap_out_fd, FILENO(stdout));
    fflush(stderr);
    DUP2(dap_out_fd, FILENO(stderr));
  }

  // The output readers are detached threads that use this object (its lock, its condition
  // variable, the message writer). The adapter is a local of the caller, so it is destroyed as
  // soon as Run() returns, and a reader still sending the program's last bytes would then run
  // against freed members while the process exits: an intermittent access violation at exit
  // (#1984, about 1 run in 60 with 131072 lines of output). The restore above closed the pipes'
  // last write ends, so each reader reaches end-of-file; wait for them. A child process the
  // program left behind can hold a write end open: two seconds is the most this waits, and then
  // the process ends without running destructors, like the halt watchdog does. A reader that is
  // only waiting for more has sent all it was given, so that is success; one still sending means
  // the program's output is being cut off, and the exit status says so.
  bool readers_done;
  {
    std::unique_lock<std::mutex> lock(reader_mtx);
    readers_done = reader_cv.wait_for(lock, std::chrono::seconds(2), [this]() { return readers_running == 0; });
  }
  if(!readers_done || program_exited) {
    const int status = !readers_done && readers_forwarding > 0 ? 1 : 0;
    std::cout.flush();
    std::wcout.flush();
    fflush(stdout);
    fflush(stderr);
    _exit(status);
  }
}

// ============================================
// DAP Request Handlers
// ============================================

void DapAdapter::HandleInitialize(int request_seq, const json& args)
{
  // Client capabilities travel on the initialize request; remember the ones
  // that change what we may send back.
  const bool paging = BoolArg(args, "supportsVariablePaging", false);
  const bool progress = BoolArg(args, "supportsProgressReporting", false);
  const bool invalidated = BoolArg(args, "supportsInvalidatedEvent", false);
  client_supports_variable_paging = paging;
  client_supports_progress = progress;
  client_supports_invalidated = invalidated;

  json capabilities;
  capabilities["supportsConditionalBreakpoints"] = true;
  // Implemented since hitCondition was bridged to the engine's ignore counts
  // (see SetIgnoreCountForDap below), but never advertised -- and a client that
  // does not see this capability hides the hit-count field in its breakpoint UI.
  // So the feature worked, had a regression fixture, and no user could reach it.
  capabilities["supportsHitConditionalBreakpoints"] = true;
  capabilities["supportsConfigurationDoneRequest"] = true;
  capabilities["supportsEvaluateForHovers"] = true;
  capabilities["supportsStepBack"] = false;
  capabilities["supportsSetVariable"] = true;
  capabilities["supportsFunctionBreakpoints"] = true;
  capabilities["supportsRestartRequest"] = true;
  capabilities["supportsLogPoints"] = true;
  capabilities["supportsTerminateRequest"] = true;
  capabilities["supportsBreakpointLocationsRequest"] = true;
  capabilities["supportsExceptionInfoRequest"] = true;
  capabilities["supportsSetExpression"] = true;
  capabilities["supportsModulesRequest"] = true;
  capabilities["supportsLoadedSourcesRequest"] = true;
  capabilities["supportsDataBreakpoints"] = true;
  capabilities["supportsCompletionsRequest"] = true;
  capabilities["supportsStepInTargetsRequest"] = true;
  capabilities["supportsGotoTargetsRequest"] = true;
  capabilities["supportsCancelRequest"] = true;
  capabilities["supportsDisassembleRequest"] = true;
  // implemented (the stackTrace request pages with startFrame/levels/totalFrames and every variable
  // carries its type), but clients only use them when told
  capabilities["supportsDelayedStackTraceLoading"] = true;
  capabilities["supportsVariableType"] = true;
  // integers in hexadecimal on request (`format: {hex: true}` on variables and evaluate)
  capabilities["supportsValueFormattingOptions"] = true;

  // Offer completions as soon as a word or an instance-variable sigil starts.
  capabilities["completionTriggerCharacters"] = json::array({"@", "."});

  // exception breakpoints: break on an uncaught Objeck runtime error
  json filter;
  filter["filter"] = "uncaught";
  filter["label"] = "Uncaught Runtime Errors";
  filter["default"] = false;
  capabilities["exceptionBreakpointFilters"] = json::array({filter});

  SendResponse(request_seq, "initialize", capabilities);

  // Send initialized event, once: it starts the client's configuration, which
  // ends in a configurationDone, and there is one of those in a session
  if(!is_initialized) {
    SendEvent("initialized");
    is_initialized = true;
  }
}

void DapAdapter::HandleLaunch(int request_seq, const json& args)
{
  // Extract launch parameters
  std::string program = StringArg(args, "program");
  std::string source = StringArg(args, "sourceDir", ".");
  std::string prog_args = StringArg(args, "args");

  // The program of a session is launched once: the second one replaced the
  // debugger the first was running under.
  if(is_launched) {
    SendResponse(request_seq, "launch", json::object(), false, "A program has already been launched in this session");
    return;
  }

  if(program.empty()) {
    SendResponse(request_seq, "launch", json::object(), false, "No program specified");
    return;
  }

  program_path = BytesToUnicode(program);
  source_dir = BytesToUnicode(source);
  program_args = BytesToUnicode(prog_args);

  // Loading the debugger is the 'build' of a launch; tell a client that shows
  // progress. The program itself starts at configurationDone (startup progress).
  std::string program_name = std::move(program);  // `program` is not used again
  const size_t program_sep = program_name.find_last_of("/\\");
  if(program_sep != std::string::npos) {
    program_name = program_name.substr(program_sep + 1);
  }
  SendProgressStart("objeck-launch", "Launching " + program_name, "Preparing the debug session", request_seq);

  // Ensure source dir ends with separator
#ifdef _WIN32
  if(source_dir.size() > 0 && source_dir.back() != L'\\') {
    source_dir += L'\\';
  }
#else
  if(source_dir.size() > 0 && source_dir.back() != L'/') {
    source_dir += L'/';
  }
#endif

  // Create debugger instance
  SendProgressUpdate("objeck-launch", "Loading the debugger");
  debugger = new Debugger(program_path, source_dir, program_args);
  debugger->SetDapAdapter(this);

  is_launched = true;
  SendProgressEnd("objeck-launch", "Ready");
  SendResponse(request_seq, "launch");

  // Send thread started event
  json thread_body;
  thread_body["reason"] = "started";
  thread_body["threadId"] = 1;
  SendEvent("thread", thread_body);

  // the client may end its configuration before the launch is through
  if(is_configured) {
    StartProgram(request_seq);
  }
}

void DapAdapter::HandleSetBreakpoints(int request_seq, const json& args)
{
  json source = ObjectArg(args, "source");
  std::string path = StringArg(source, "path");
  json breakpoints_json = ArrayArg(args, "breakpoints");

  // Read the whole request before anything is changed: a breakpoint that cannot
  // be read refuses the request, and those that are set stay.
  struct Requested {
    int line;
    std::string condition;
    std::string log_message;
    std::string hit_condition;
  };
  std::vector<Requested> requested;
  for(const auto& bp : breakpoints_json) {
    requested.push_back({LineOf(bp, "line"), StringArg(bp, "condition"), StringArg(bp, "logMessage"), StringArg(bp, "hitCondition")});
  }

  std::unique_lock<std::recursive_mutex> image_guard;
  if(debugger) {
    image_guard = std::unique_lock<std::recursive_mutex>(debugger->ImageLock());
  }

  // Extract just the filename from the path
  std::string file_name = path;
  size_t sep_pos = path.find_last_of("/\\");
  if(sep_pos != std::string::npos) {
    file_name = path.substr(sep_pos + 1);
  }

  std::wstring wfile_name = BytesToUnicode(file_name);

  // The file is identified by its path, not its name: src/a/util.obs and
  // src/b/util.obs are two files. A path that exists on this machine is
  // normalized to a key the debugger matches the program's own files against.
  // One that does not (the client and the program see different file systems)
  // has only its base name to go on, as every breakpoint used to.
  std::wstring path_key;
  if(debugger && !path.empty()) {
    const std::wstring normalized = debugger->NormalizePath(BytesToUnicode(path));
    if(!normalized.empty()) {
      path_key = Debugger::PathKey(normalized);
      debugger->NoteSourcePath(normalized);
    }
  }

  // Replace the breakpoints this request names the file's whole set of. Their
  // ids are kept for lines that stay, so the client's breakpoint keeps its id
  // across edits to the others.
  std::map<int, int> prior_ids;
  if(debugger) {
    prior_ids = debugger->ClearSourceBreaks(path_key, wfile_name);
  }

  // Add new breakpoints
  json verified_breakpoints = json::array();
  for(const Requested& bp : requested) {
    int line = bp.line;
    const std::string& condition_str = bp.condition;
    const std::string& log_message_str = bp.log_message;
    // The engine has had ignore counts all along (UserBreak::ignore_count, set
    // from the CLI's 'ignore'); nothing bridged them, so a hit-count breakpoint
    // set in the editor quietly became an unconditional one.
    const std::string& hit_condition_str = bp.hit_condition;

    int id = 0;
    std::string failure;
    if(debugger && line > 0) {
      // A condition that does not parse used to leave 'condition' null, which
      // AddBreak reads as "no condition": the breakpoint was added, reported
      // verified, and stopped on every hit -- the opposite of what the user
      // asked for, with nothing to say so. Refuse it instead and say why.
      Expression* condition = nullptr;
      bool condition_ok = true;
      if(!condition_str.empty()) {
        condition = debugger->ParseCondition(BytesToUnicode(condition_str));
        if(!condition) {
          condition_ok = false;
          failure = "Cannot parse the condition '" + condition_str + "'";
        }
      }

      // With the program loaded the line can be checked: bind to the next line
      // that carries an instruction, or refuse. Before load (the usual order:
      // breakpoints arrive ahead of configurationDone) nothing can be known and
      // OnProgramLoaded corrects the breakpoint afterwards.
      int bind_line = line;
      if(condition_ok && debugger->ProgramReady()) {
        bind_line = debugger->ResolveBreakLine(wfile_name, line, failure);
        if(bind_line <= 0) {
          condition_ok = false;
        }
      }

      if(condition_ok) {
        // DAP leaves the hitCondition syntax open; VS Code's own UI produces a
        // bare count meaning "stop on the Nth hit", which is our ignore_count + 1.
        // An expression form we do not implement (">= 5") is not a count: leave
        // it unconditional rather than guessing at one.
        int hits = 0;
        if(log_message_str.empty() && !hit_condition_str.empty()) {
          std::string count_text = hit_condition_str;
          while(!count_text.empty() && count_text.back() == ' ') {
            count_text.pop_back();
          }
          if(!objeck_parse::ToInt(count_text, hits)) {
            hits = 0;
          }
        }

        // a logpoint logs and carries on instead of stopping
        const std::map<int, int>::const_iterator prior = prior_ids.find(bind_line);
        id = debugger->AddSourceBreak(bind_line, wfile_name, path_key, condition, BytesToUnicode(log_message_str), hits,
                                      prior == prior_ids.end() ? 0 : prior->second);
        if(id > 0) {
          line = bind_line;
        }
      }
    }
    const bool added = id > 0;

    if(!added && failure.empty()) {
      failure = !debugger ? "The program has not been launched" :
                (line > 0 ? "A breakpoint is already set on this line" : "Invalid line number");
    }

    // The id is the breakpoint's own: unique for the session, and the same one
    // again when the line is set again. (It used to be the line number, so two
    // files' breakpoints on one line were indistinguishable to the client.)
    json bp_result;
    if(added) {
      bp_result["id"] = id;
    }
    bp_result["line"] = line;
    bp_result["verified"] = added;
    if(!added) {
      bp_result["message"] = failure;
    }
    verified_breakpoints.push_back(bp_result);
  }

  json body;
  body["breakpoints"] = verified_breakpoints;
  SendResponse(request_seq, "setBreakpoints", body);
}

void DapAdapter::HandleConfigurationDone(int request_seq, [[maybe_unused]] const json& args)
{
  // It starts the program, so it is taken once. A second one put a new thread
  // where the first was still running, which ends the process.
  if(is_configured) {
    SendResponse(request_seq, "configurationDone", json::object(), false, "The configuration has already been done");
    return;
  }
  is_configured = true;
  SendResponse(request_seq, "configurationDone");

  // before the launch there is no program yet; HandleLaunch starts it then
  if(is_launched) {
    StartProgram(request_seq);
  }
}

// Starts the program on a background thread, after configurationDone and again
// when a restart finds that it has ended. The thread is a member so that Run()
// can join it on shutdown -- detaching would let the VM race the C runtime
// teardown and access-violate.
void DapAdapter::StartProgram(int request_seq)
{
  // a worker that has left its loop is only reporting the end of its program
  if(vm_thread.joinable()) {
    vm_thread.join();
  }

  startup_progress_open = true;
  SendProgressStart("objeck-startup", "Starting the program", "Loading the program", request_seq);

  is_started = true;
  is_terminated = false;
  worker_looping = true;
  vm_running = true;
  vm_thread = std::thread([this]() {
    // Re-run on restart from this same thread. The current run is halted
    // cleanly (RequestHalt via the disconnect path), so a fresh DapRun
    // re-loads the program from scratch — equivalent to a CLI re-run.
    bool again = true;
    while(again) {
      debugger->DapRun();

      // Decide whether to loop under the lock so a restart request that
      // arrives while DapRun is unwinding isn't lost or double-counted.
      std::lock_guard<std::mutex> lock(mtx);
      again = restart_requested && !disconnect_requested;
      restart_requested = false;
      if(again) {
        // clear the stop flags for the fresh run
        is_stopped = false;
        is_terminated = false;
      }
      else {
        // from here on a restart starts a new worker
        worker_looping = false;
      }
    }

    // Program finished naturally — only fire `terminated` if the user
    // didn't already request disconnect (otherwise the editor sees a
    // late terminated event after it expects us to be gone).
    // a program that never loaded must not leave its progress report open
    OnProgramLoaded();
    if(!disconnect_requested) {
      OnTerminated();
    }
    std::lock_guard<std::mutex> lock(mtx);
    vm_running = false;
    cv.notify_all();
  });
}

void DapAdapter::HandleThreads(int request_seq)
{
  // This used to answer a fixed {id: 1, "Main Thread"} under a comment saying
  // Objeck was single-threaded from the debugger's perspective. It was not --
  // spawned threads simply ran with no debugger attached, so they were
  // invisible rather than absent. Report what the debugger has actually seen.
  json body;
  json threads = json::array();
  if(debugger) {
    for(const Debugger::ThreadInfo& info : debugger->ListThreads()) {
      json thread;
      thread["id"] = info.id;
      thread["name"] = UnicodeToBytes(info.name);
      threads.push_back(thread);
    }
  }
  if(threads.empty()) {
    // Before the program runs nothing has reached the hook; DAP requires at
    // least one thread, so report the thread the program will start on.
    json thread;
    thread["id"] = 1;
    thread["name"] = "main";
    threads.push_back(thread);
  }
  body["threads"] = threads;
  SendResponse(request_seq, "threads", body);
}

std::string DapAdapter::ResolveSourcePath(const std::wstring& file_name, const std::wstring& class_name)
{
  // The file the class was written in, as the breakpoints see it: so a stack
  // frame in src/b/util.obs opens that file, not whichever util.obs the source
  // directory has directly in it.
  if(debugger && !class_name.empty()) {
    const std::wstring resolved_file = debugger->ResolveClassSource(file_name, class_name);
    if(!resolved_file.empty()) {
      return UnicodeToBytes(resolved_file);
    }
  }

  // Extract basename from file_name
  std::wstring basename = file_name;
  size_t sep = file_name.find_last_of(L"/\\");
  if(sep != std::wstring::npos) {
    basename = file_name.substr(sep + 1);
  }

  // Try source_dir + basename first
  std::wstring combined = source_dir + basename;
  std::string candidate = UnicodeToBytes(combined);

#ifdef _WIN32
  // the W calls: the A ones read the UTF-8 name in the ANSI code page
  wchar_t resolved[_MAX_PATH];
  if(_wfullpath(resolved, combined.c_str(), _MAX_PATH)) {
    // Verify file exists
    if(GetFileAttributesW(resolved) != INVALID_FILE_ATTRIBUTES) {
      return UnicodeToBytes(resolved);
    }
  }
#else
  char resolved[PATH_MAX];
  if(realpath(candidate.c_str(), resolved)) {
    return std::string(resolved);
  }
#endif

  return candidate;
}

// One frame of the stopped program as DAP describes it. A frame of a library
// built without debug symbols has no source to open and no line.
json DapAdapter::DescribeFrame(long pos)
{
  StackFrame* stack_frame = GetFrameByIndex((int)pos);
  StackMethod* method = stack_frame->method;
  StackClass* klass = method->GetClass();
  const bool is_top = pos == stopped_call_stack_pos;
  const int line = is_top ? stopped_line : debugger->FrameLine(stack_frame, pos);

  json frame;
  frame["id"] = (int)pos;
  frame["name"] = UnicodeToBytes(debugger->PrintMethodPublic(method));
  if(klass->IsDebug() && line > 0) {
    json source;
    const std::string resolved = ResolveSourcePath(klass->GetFileName(), klass->GetName());
    // Extract basename for display name
    const size_t last_sep = resolved.find_last_of("/\\");
    source["name"] = last_sep == std::string::npos ? resolved : resolved.substr(last_sep + 1);
    source["path"] = resolved;
    source["sourceReference"] = 0;
    frame["source"] = source;
    frame["line"] = line;
    frame["column"] = 1;
  }
  else {
    frame["line"] = 0;
    frame["column"] = 0;
    frame["presentationHint"] = "subtle";
  }

  // the instruction the frame is at: a caller's saved position is the one after its call
  const long ip = is_top ? debugger->GetStopIp() : stack_frame->ip - 1;
  if(ip >= 0 && ip < method->GetInstructionCount()) {
    frame["instructionPointerReference"] = EncodeAddress(klass->GetId(), method->GetId(), ip);
  }

  return frame;
}

void DapAdapter::HandleStackTrace(int request_seq, const json& args)
{
  std::lock_guard<std::mutex> lock(mtx);

  // The request may ask for a window of the stack: startFrame frames from the
  // top are skipped and at most levels returned (0 or absent: all of them).
  // A call stack is up to --call-depth frames deep (16384 by default, 256
  // before), and a client asks for the top 20 first and pages on demand.
  // totalFrames always counts every frame, so the client knows there is more.
  IntArg(args, "threadId", 0, INT_MIN);
  const long start_frame = IntArg(args, "startFrame", 0);
  const long levels = IntArg(args, "levels", 0);

  json frames = json::array();
  long total_frames = 0;
  if(is_stopped && stopped_frame && debugger) {
    // GetFrameByIndex leaves out the frames of compiler-written code
    for(long pos = stopped_call_stack_pos; pos >= 0; --pos) {
      StackFrame* frame = GetFrameByIndex((int)pos);
      if(!frame) {
        continue;
      }
      const long index = total_frames++;
      if(index >= start_frame && (levels == 0 || index - start_frame < levels)) {
        frames.push_back(DescribeFrame(pos));
      }
    }
  }

  json body;
  body["stackFrames"] = frames;
  body["totalFrames"] = (int)total_frames;
  SendResponse(request_seq, "stackTrace", body);
}

// The frame a request names, by position; the innermost one when it names none.
// (Position 0 is the OUTERMOST frame, so that is no default.)
int DapAdapter::FrameArg(const json& args)
{
  const int frame_index = IntArg(args, "frameId", (int)stopped_call_stack_pos, INT_MIN);
  if(!GetFrameByIndex(frame_index)) {
    throw DapArgError{"Unknown frame " + std::to_string(frame_index)};
  }
  return frame_index;
}

void DapAdapter::HandleScopes(int request_seq, const json& args)
{
  std::lock_guard<std::mutex> lock(mtx);
  if(!is_stopped) {
    // the arguments are checked all the same
    IntArg(args, "frameId", 0, INT_MIN);
    SendResponse(request_seq, "scopes", json::object(), false, "Not stopped");
    return;
  }
  const int frame_id = FrameArg(args);

  json scopes_arr = json::array();
  json local_scope;
  local_scope["name"] = "Locals";
  local_scope["presentationHint"] = "locals";
  local_scope["variablesReference"] = SCOPE_HANDLE_BASE + frame_id;
  local_scope["expensive"] = false;
  scopes_arr.push_back(local_scope);

  if(is_stopped) {
    StackFrame* frame = GetFrameByIndex(frame_id);
    if(frame && frame->method) {
      StackClass* klass = frame->method->GetClass();
      if(klass) {
        // Instance variables scope (only for instance methods with valid @self)
        if(klass->GetNumberInstanceDeclarations() > 0 && frame->mem && frame->mem[0] &&
           MemoryManager::GetClass((size_t*)frame->mem[0])) {
          json inst_scope;
          inst_scope["name"] = "Instance";
          inst_scope["variablesReference"] = INST_SCOPE_HANDLE_BASE + frame_id;
          inst_scope["expensive"] = false;
          scopes_arr.push_back(inst_scope);
        }
        // Class variables scope
        if(klass->GetNumberClassDeclarations() > 0 && klass->GetClassMemory()) {
          json cls_scope;
          cls_scope["name"] = "Class";
          cls_scope["variablesReference"] = CLS_SCOPE_HANDLE_BASE + frame_id;
          cls_scope["expensive"] = false;
          scopes_arr.push_back(cls_scope);
        }
      }
    }
  }

  json body;
  body["scopes"] = scopes_arr;
  SendResponse(request_seq, "scopes", body);
}

// Declarations are stored fully qualified ("Class:method:name"); clients want
// just the trailing name.
std::string DapAdapter::ShortDeclarationName(const std::wstring& full_name)
{
  const size_t name_index = full_name.find_last_of(L':');
  return UnicodeToBytes(name_index == std::wstring::npos ? full_name : full_name.substr(name_index + 1));
}

void DapAdapter::ClearVarHandles()
{
  var_handles.clear();
}

int DapAdapter::AllocVarHandle(int kind, size_t* ptr, StackClass* klass, int elem_type, int depth)
{
  // Depth and table caps keep a cyclic structure (a Vector holding itself)
  // from expanding forever.
  if(!ptr || depth >= MAX_EXPANSION_DEPTH || var_handles.size() >= MAX_VAR_HANDLES) {
    return 0;
  }

  VarHandle handle;
  handle.kind = kind;
  handle.ptr = ptr;
  handle.klass = klass;
  handle.elem_type = elem_type;
  handle.depth = depth;
  var_handles.push_back(handle);

  return DYN_HANDLE_BASE + (int)var_handles.size() - 1;
}

// Returns a child handle for anything worth drilling into, or 0 for a leaf.
int DapAdapter::MakeChildRef(ParamType type, size_t raw_value, int depth)
{
  if(raw_value == 0) {
    return 0;
  }

  switch(type) {
  case OBJ_PARM: {
    StackClass* klass = MemoryManager::GetClass((size_t*)raw_value);
    if(!klass) {
      return 0;
    }
    // A string or a boxed scalar already shows its whole value; expanding it
    // into a backing array and capacity fields is just noise.
    if(IsLeafObject(klass)) {
      return 0;
    }
    return AllocVarHandle(CollectionKind(klass), (size_t*)raw_value, klass, 0, depth);
  }

  case INT_ARY_PARM:
  case FLOAT_ARY_PARM:
  case OBJ_ARY_PARM:
    return AllocVarHandle(VAR_ARRAY, (size_t*)raw_value, nullptr, (int)type, depth);

    // Char arrays already render as a string preview, and byte arrays are
    // packed rather than one element per slot; neither is expanded.
  default:
    return 0;
  }
}









// Number of indexed children a value has, so a client can page through a
// large container instead of pulling it whole. 0 means "not indexed".
int DapAdapter::IndexedChildCount(ParamType type, size_t raw_value)
{
  if(raw_value == 0) {
    return 0;
  }

  switch(type) {
  case INT_ARY_PARM:
  case FLOAT_ARY_PARM:
  case OBJ_ARY_PARM: {
    const long size = (long)((size_t*)raw_value)[0];
    return size > 0 ? (int)size : 0;
  }

  case OBJ_PARM: {
    StackClass* klass = MemoryManager::GetClass((size_t*)raw_value);
    if(!klass || IsLeafObject(klass)) {
      return 0;
    }
    long size;
    if(!CollectionSize(klass, (size_t*)raw_value, size)) {
      return 0;
    }
    // a BitSet's children are its set bits, not its addressable ones
    if(CollectionKind(klass) == VAR_BIT_SET) {
      size = BitSetCardinality((size_t*)raw_value);
    }
    return size > 0 ? (int)size : 0;
  }

  default:
    return 0;
  }
}

void DapAdapter::AnnotateChildCount(json& var, ParamType type, size_t raw_value)
{
  if(!client_supports_variable_paging) {
    return;
  }

  const int count = IndexedChildCount(type, raw_value);
  if(count > 0) {
    var["indexedVariables"] = count;
  }
}


// An integer slot as 0x... (two's complement, 64 bits): what a client asks for with format.hex
std::string DapAdapter::HexText(size_t value)
{
  char text[32];
  snprintf(text, sizeof(text), "0x%llx", (unsigned long long)value);
  return text;
}

std::string DapAdapter::ClientValue(StackDclr& dclr, size_t* mem, int index)
{
  if(format_hex && dclr.type == INT_PARM && !dclr.is_bool && mem && index >= 0) {
    return HexText(mem[index]);
  }

  return FormatVariableValue(dclr, mem, index);
}

// Builds one child entry, giving it its own handle when it is expandable.
json DapAdapter::MakeChildVariable(const std::string& name, ParamType type, size_t* mem, int index, int depth)
{
  StackDclr dclr;
  dclr.name = L"";
  dclr.type = type;
  dclr.id = 0;

  json var;
  var["name"] = name;
  var["value"] = ClientValue(dclr, mem, index);
  var["type"] = FormatVariableType(dclr);
  var["variablesReference"] = MakeChildRef(type, mem[index], depth);
  AnnotateChildCount(var, type, mem[index]);

  return var;
}



void DapAdapter::ExpandObjectFields(size_t* obj_mem, StackClass* klass, int depth, json& variables)
{
  if(!obj_mem || !klass) {
    return;
  }

  StackDclr** dclrs = klass->GetInstanceDeclarations();
  const int dclrs_num = (int)klass->GetNumberInstanceDeclarations();
  if(!dclrs) {
    return;
  }

  int mem_index = 0;
  for(int i = 0; i < dclrs_num && (int)variables.size() < MAX_CHILDREN; ++i) {
    StackDclr* dclr = dclrs[i];
    if(!dclr) {
      continue;
    }

    const std::wstring full_name = dclr->name;
    const size_t name_index = full_name.find_last_of(L':');
    const std::string name = UnicodeToBytes((name_index == std::wstring::npos) ? full_name : full_name.substr(name_index + 1));

    if(!IsCompilerName(full_name)) {
      json var;
      var["name"] = name;
      var["value"] = ClientValue(*dclr, obj_mem, mem_index);
      var["type"] = FormatVariableType(*dclr);
      var["variablesReference"] = MakeChildRef(dclr->type, obj_mem[mem_index], depth);
      variables.push_back(var);
    }

    mem_index++;
    if(dclr->type == FUNC_PARM) {
      mem_index++;
    }
  }
}

void DapAdapter::ExpandArrayElements(size_t* array, int elem_type, int depth, json& variables)
{
  long size;
  size_t* data;
  if(!ArrayBody(array, size, data)) {
    return;
  }

  ParamType element_type;
  switch((ParamType)elem_type) {
  case INT_ARY_PARM:
    element_type = INT_PARM;
    break;

  case FLOAT_ARY_PARM:
    element_type = FLOAT_PARM;
    break;

  case OBJ_ARY_PARM:
    element_type = OBJ_PARM;
    break;

  default:
    return;
  }

  // at most MAX_CHILDREN, so the index and its (int) cast cannot overflow
  const int shown = size < 0 ? 0 : (size < MAX_CHILDREN ? (int)size : MAX_CHILDREN);

  for(int i = 0; i < shown; ++i) {
    variables.push_back(MakeChildVariable(ElementName(i), element_type, data, (int)i, depth));
  }

  if(size > shown) {
    json more;
    more["name"] = "...";
    std::ostringstream oss;
    oss << (size - shown) << " more";
    more["value"] = oss.str();
    more["variablesReference"] = 0;
    variables.push_back(more);
  }
}

void DapAdapter::ExpandVector(size_t* obj, StackClass* klass, int depth, json& variables)
{
  // Vector: @values at slot 0, @size at slot 1.
  int values_index;
  int size_index;

  if(!obj || !FieldIndex(klass, L"@values", 0, values_index) ||
     !FieldIndex(klass, L"@size", 1, size_index)) {
    ExpandObjectFields(obj, klass, depth, variables);
    return;
  }

  size_t* values = (size_t*)obj[values_index];
  const long size = (long)obj[size_index];
  if(!values || size <= 0) {
    return;
  }

  // The backing array is usually larger than the vector; only report the
  // elements actually in use.
  long capacity;
  size_t* data;
  if(!ArrayBody(values, capacity, data)) {
    return;
  }

  const long wanted = size < capacity ? size : capacity;
  // at most MAX_CHILDREN, so the index and its (int) cast cannot overflow
  const int shown = wanted < 0 ? 0 : (wanted < MAX_CHILDREN ? (int)wanted : MAX_CHILDREN);

  for(int i = 0; i < shown; ++i) {
    variables.push_back(MakeChildVariable(ElementName(i), OBJ_PARM, data, (int)i, depth));
  }
}

// In-order walk so entries come out sorted by key, which is the order the
// Map itself iterates in.
void DapAdapter::WalkTreeNode(size_t* node, int depth, json& variables, int& count)
{
  if(!node || count >= MAX_CHILDREN || depth >= MAX_EXPANSION_DEPTH) {
    return;
  }

  StackClass* node_class = MemoryManager::GetClass(node);
  if(!node_class) {
    return;
  }

  // TreeNode: @key, @value, @left, @right, @level.
  int key_index;
  int value_index;
  int left_index;
  int right_index;

  if(!FieldIndex(node_class, L"@key", 0, key_index) ||
     !FieldIndex(node_class, L"@value", 1, value_index) ||
     !FieldIndex(node_class, L"@left", 2, left_index) ||
     !FieldIndex(node_class, L"@right", 3, right_index)) {
    return;
  }

  WalkTreeNode((size_t*)node[left_index], depth + 1, variables, count);

  if(count < MAX_CHILDREN) {
    variables.push_back(MakeChildVariable(FormatSlot(OBJ_PARM, node, key_index), OBJ_PARM, node, value_index, depth));
    count++;
  }

  WalkTreeNode((size_t*)node[right_index], depth + 1, variables, count);
}

void DapAdapter::ExpandMap(size_t* obj, StackClass* klass, int depth, json& variables)
{
  // Map: @root at slot 0, @last at 1, @size at 2.
  int root_index;

  if(!obj || !FieldIndex(klass, L"@root", 0, root_index)) {
    ExpandObjectFields(obj, klass, depth, variables);
    return;
  }

  int count = 0;
  WalkTreeNode((size_t*)obj[root_index], depth, variables, count);
}

void DapAdapter::ExpandHash(size_t* obj, StackClass* klass, int depth, json& variables)
{
  // Hash is open-addressed over parallel arrays: @keys at slot 0 and @values at
  // slot 4 (gen_collect.obs). A slot is in use when its key is not Nil; entries
  // are listed in slot order, which is the order Hash->GetKeys() returns.
  int keys_index;
  int values_index;

  if(!obj || !FieldIndex(klass, L"@keys", 0, keys_index) || !FieldIndex(klass, L"@values", 4, values_index)) {
    ExpandObjectFields(obj, klass, depth, variables);
    return;
  }

  long key_count;
  size_t* key_data;
  long value_count;
  size_t* value_data;
  if(!ArrayBody((size_t*)obj[keys_index], key_count, key_data) ||
     !ArrayBody((size_t*)obj[values_index], value_count, value_data)) {
    return;
  }

  for(long i = 0; i < key_count && i < value_count && (int)variables.size() < MAX_CHILDREN; ++i) {
    if(key_data[i]) {
      variables.push_back(MakeChildVariable(FormatSlot(OBJ_PARM, key_data, (int)i), OBJ_PARM, value_data, (int)i, depth));
    }
  }
}

void DapAdapter::ExpandPrimitiveVector(size_t* obj, StackClass* klass, int depth, json& variables)
{
  // IntVector/FloatVector: @values at slot 0 (Int[] or Float[]), @size at 1.
  long size;
  long capacity;
  size_t* data;
  if(!obj || !CollectionSize(klass, obj, size) || !ArrayBody((size_t*)obj[0], capacity, data)) {
    ExpandObjectFields(obj, klass, depth, variables);
    return;
  }

  const ParamType element_type = ClassLeafName(klass) == L"FloatVector" ? FLOAT_PARM : INT_PARM;
  const long wanted = size < capacity ? size : capacity;
  // at most MAX_CHILDREN, so the index and its (int) cast cannot overflow
  const int shown = wanted < 0 ? 0 : (wanted < MAX_CHILDREN ? (int)wanted : MAX_CHILDREN);

  for(int i = 0; i < shown; ++i) {
    variables.push_back(MakeChildVariable(ElementName(i), element_type, data, (int)i, depth));
  }
}

void DapAdapter::ExpandIntTable(size_t* obj, StackClass* klass, int depth, bool has_values, json& variables)
{
  // IntMap: @keys (0), @size (1), @values (2), @used (3). IntSet: @keys (0),
  // @size (1), @used (2). @used is a Bool[], which is stored as a byte array.
  const int used_slot = has_values ? 3 : 2;
  long key_count;
  size_t* key_data;
  long used_count;
  size_t* used_data;
  if(!obj || !ArrayBody((size_t*)obj[0], key_count, key_data) || !ArrayBody((size_t*)obj[used_slot], used_count, used_data)) {
    ExpandObjectFields(obj, klass, depth, variables);
    return;
  }

  long value_count = 0;
  size_t* value_data = nullptr;
  if(has_values && !ArrayBody((size_t*)obj[2], value_count, value_data)) {
    ExpandObjectFields(obj, klass, depth, variables);
    return;
  }

  const unsigned char* used = (const unsigned char*)used_data;
  long shown = 0;
  for(long i = 0; i < key_count && i < used_count && (int)variables.size() < MAX_CHILDREN; ++i) {
    if(!used[i]) {
      continue;
    }

    if(has_values && i < value_count) {
      // key -> value, as a Hash entry is shown
      variables.push_back(MakeChildVariable(FormatSlot(INT_PARM, key_data, (int)i), INT_PARM, value_data, (int)i, depth));
    }
    else {
      variables.push_back(MakeChildVariable(ElementName(shown), INT_PARM, key_data, (int)i, depth));
    }
    shown++;
  }
}

void DapAdapter::ExpandBitSet(size_t* obj, StackClass* klass, int depth, json& variables)
{
  // BitSet: @words (0, an Int[] of 64-bit words), @size (1, bits). Lists the
  // indexes of the set bits.
  long size;
  long word_count;
  size_t* words;
  if(!obj || !CollectionSize(klass, obj, size) || !ArrayBody((size_t*)obj[0], word_count, words)) {
    ExpandObjectFields(obj, klass, depth, variables);
    return;
  }

  long shown = 0;
  for(long w = 0; w < word_count && (int)variables.size() < MAX_CHILDREN; ++w) {
    uint64_t word = (uint64_t)words[w];
    for(int b = 0; word && b < 64 && (int)variables.size() < MAX_CHILDREN; ++b, word >>= 1) {
      if(word & 1) {
        json bit;
        bit["name"] = ElementName(shown++);
        bit["value"] = std::to_string(w * 64 + b);
        bit["variablesReference"] = 0;
        variables.push_back(bit);
      }
    }
  }
}

void DapAdapter::ExpandHandle(const VarHandle& handle, json& variables)
{
  const int child_depth = handle.depth + 1;

  switch(handle.kind) {
  case VAR_ARRAY:
    ExpandArrayElements(handle.ptr, handle.elem_type, child_depth, variables);
    break;

  case VAR_VECTOR:
    ExpandVector(handle.ptr, handle.klass, child_depth, variables);
    break;

  case VAR_MAP:
    ExpandMap(handle.ptr, handle.klass, child_depth, variables);
    break;

  case VAR_HASH:
    ExpandHash(handle.ptr, handle.klass, child_depth, variables);
    break;

  case VAR_PRIM_VECTOR:
    ExpandPrimitiveVector(handle.ptr, handle.klass, child_depth, variables);
    break;

  case VAR_INT_MAP:
    ExpandIntTable(handle.ptr, handle.klass, child_depth, true, variables);
    break;

  case VAR_INT_SET:
    ExpandIntTable(handle.ptr, handle.klass, child_depth, false, variables);
    break;

  case VAR_BIT_SET:
    ExpandBitSet(handle.ptr, handle.klass, child_depth, variables);
    break;

  default:
    ExpandObjectFields(handle.ptr, handle.klass, child_depth, variables);
    break;
  }
}

void DapAdapter::HandleVariables(int request_seq, const json& args)
{
  // before the lock: a slow request must not hold up the VM's own stop
  if(DelayForTest()) {
    SendResponse(request_seq, "variables", json::object(), false, "cancelled");
    return;
  }

  std::lock_guard<std::mutex> lock(mtx);

  const bool hex = HexArg(args);
  const int ref = IntArg(args, "variablesReference", 0, INT_MIN);
  // Paging: a client that asked for a window gets just that slice. 'count' 0 is all of them, as DAP has it.
  const int start = IntArg(args, "start", 0);
  const int count = IntArg(args, "count", 0);
  StringArg(args, "filter");

  if(!is_stopped) {
    SendResponse(request_seq, "variables", json::object(), false, "Not stopped");
    return;
  }

  format_hex = hex;
  json variables = json::array();

  int frame_index = -1;
  if(ref >= DYN_HANDLE_BASE && (size_t)(ref - DYN_HANDLE_BASE) < var_handles.size()) {
    // Drill-down into an object, array or collection captured at this stop. (By value: expanding it adds handles.)
    const VarHandle handle = var_handles[(size_t)(ref - DYN_HANDLE_BASE)];
    ExpandHandle(handle, variables);
  }
  else if(ScopeFrame(ref, SCOPE_HANDLE_BASE, frame_index)) {
    // Methods with and/or have an additional hidden variable; mem[0] is @self
    StackFrame* frame = GetFrameByIndex(frame_index);
    ExpandDeclarations(frame->method->GetDeclarations(), frame->method->GetNumberDeclarations(),
                       frame->mem, frame->method->HasAndOr() ? 2 : 1, frame->method->GetMemorySize() + 2, variables);
  }
  else if(ScopeFrame(ref, INST_SCOPE_HANDLE_BASE, frame_index)) {
    StackFrame* frame = GetFrameByIndex(frame_index);
    StackClass* klass = frame->method->GetClass();
    if(klass && frame->mem && frame->mem[0] && MemoryManager::GetClass((size_t*)frame->mem[0])) {
      ExpandDeclarations(klass->GetInstanceDeclarations(), klass->GetNumberInstanceDeclarations(),
                         (size_t*)frame->mem[0], 0, LONG_MAX, variables);
    }
  }
  else if(ScopeFrame(ref, CLS_SCOPE_HANDLE_BASE, frame_index)) {
    StackClass* klass = GetFrameByIndex(frame_index)->method->GetClass();
    if(klass) {
      ExpandDeclarations(klass->GetClassDeclarations(), klass->GetNumberClassDeclarations(),
                         klass->GetClassMemory(), 0, LONG_MAX, variables);
    }
  }
  else {
    SendResponse(request_seq, "variables", json::object(), false, "Unknown variablesReference " + std::to_string(ref));
    return;
  }

  if(start > 0 || count > 0) {
    json page = json::array();
    const size_t first = (size_t)start;
    for(size_t i = first; i < variables.size() && (count == 0 || i - first < (size_t)count); ++i) {
      page.push_back(variables[i]);
    }
    variables = page;
  }

  // the expansion above is bounded, but it is the part of this request that can
  // take a while on a large structure; an answer nobody wants is not sent
  if(Cancelled()) {
    SendResponse(request_seq, "variables", json::object(), false, "cancelled");
    return;
  }

  json body;
  body["variables"] = variables;
  SendResponse(request_seq, "variables", body);
}

// Whether a reference is to a scope of the kind 'base' is for, and of which
// frame. The bases are far enough apart for any depth of call stack: 1000 apart,
// the locals of frame 1000 were taken for another scope of frame 0.
bool DapAdapter::ScopeFrame(int ref, int base, int& frame_index)
{
  if(ref < base || ref - base >= SCOPE_HANDLE_SPAN || !GetFrameByIndex(ref - base)) {
    return false;
  }
  frame_index = ref - base;
  return true;
}

// The variables of a scope: what a method, an instance or a class declares, from
// the memory it keeps them in. 'offset' is the slot of the first one, 'slots' how
// many there are.
void DapAdapter::ExpandDeclarations(StackDclr** dclrs, long dclrs_num, size_t* mem, int offset, long slots, json& variables)
{
  int slot = offset;
  for(long i = 0; i < dclrs_num && dclrs && mem; ++i) {
    StackDclr* dclr = dclrs[i];

    // A name the compiler wrote is not the user's variable: the trace a model's function is given (prob$trace), the
    // hidden locals of an expression (#index#), and the pieces of an agent. A library built without debug symbols
    // has no names at all. The slot is still counted, so the variables after it stay on their own.
    const std::string name = ShortDeclarationName(dclr->name);
    if(!name.empty() && !IsCompilerName(dclr->name)) {
      json var;
      var["name"] = name;
      var["type"] = FormatVariableType(*dclr);
      var["variablesReference"] = 0;
      if(slot < slots) {
        var["value"] = ClientValue(*dclr, mem, slot);
        var["variablesReference"] = MakeChildRef(dclr->type, mem[slot], 0);
        AnnotateChildCount(var, dclr->type, mem[slot]);
      }
      else {
        var["value"] = "<out of scope>";
      }
      variables.push_back(var);
    }

    // a Float is ONE slot in the 64-bit layout; only funcs take two
    slot += dclr->type == FUNC_PARM ? 2 : 1;
  }
}

// Every resume clears the expansion handles: they hold raw object pointers and
// the collector moves objects, so none may outlive the stop that produced them.
void DapAdapter::Resume(bool into, bool over, bool out)
{
  std::lock_guard<std::mutex> lock(mtx);
  step_into_requested = into;
  step_over_requested = over;
  step_out_requested = out;
  resume_requested = true;
  is_stopped = false;
  ClearVarHandles();
  cv.notify_all();
}

// A continue or a step is for a stopped program. One that runs, or has not
// started or has ended, was told the request had been carried out. True when the
// request has been answered.
bool DapAdapter::RefuseResume(int request_seq, const std::string& command, const json& args)
{
  IntArg(args, "threadId", 0, INT_MIN);
  if(is_stopped && debugger) {
    return false;
  }
  SendResponse(request_seq, command, json::object(), false, "Not stopped");
  return true;
}

void DapAdapter::HandleContinue(int request_seq, const json& args)
{
  if(RefuseResume(request_seq, "continue", args)) {
    return;
  }

  SendResponse(request_seq, "continue", {{"allThreadsContinued", true}});

  Resume(false, false, false);
}

void DapAdapter::HandleNext(int request_seq, const json& args)
{
  if(RefuseResume(request_seq, "next", args)) {
    return;
  }

  SendResponse(request_seq, "next");

  Resume(false, true, false);
}

void DapAdapter::HandleStepIn(int request_seq, const json& args)
{
  // A targetId names one of the calls stepInTargets listed: step into that one,
  // over the others. The ids are positions in the statement's call list, which
  // does not change while the program is stopped, so a client that never asked
  // for the list can still name a call by its position.
  const bool has_target = !Member(args, "targetId").is_null();
  const int target_id = IntArg(args, "targetId", 0, INT_MIN);
  if(RefuseResume(request_seq, "stepIn", args)) {
    return;
  }
  if(has_target) {
    std::vector<Debugger::StepInTargetInfo> targets;
    {
      std::lock_guard<std::mutex> lock(mtx);
      debugger->GetStepInTargets(targets);
    }
    if(!debugger->SetStepInTarget(target_id)) {
      SendResponse(request_seq, "stepIn", json::object(), false,
                   "Unknown step-in target " + std::to_string(target_id) + "; the statement has " +
                   std::to_string(targets.size()) + " call(s) to step into");
      return;
    }
  }

  SendResponse(request_seq, "stepIn");

  Resume(true, false, false);
}

// The calls on the stopped statement that stepIn can enter, in the order they run.
void DapAdapter::HandleStepInTargets(int request_seq, const json& args)
{
  std::lock_guard<std::mutex> lock(mtx);

  IntArg(args, "frameId", 0, INT_MIN);
  if(!is_stopped || !debugger) {
    SendResponse(request_seq, "stepInTargets", json::object(), false, "Not stopped");
    return;
  }

  json targets = json::array();
  // Only the innermost frame has a statement still to run: a caller frame is
  // already inside the call that led to the frame above it.
  const int frame_id = FrameArg(args);
  if(frame_id == (int)stopped_call_stack_pos) {
    std::vector<Debugger::StepInTargetInfo> found;
    debugger->GetStepInTargets(found);
    for(const Debugger::StepInTargetInfo& info : found) {
      json target;
      target["id"] = info.id;
      target["label"] = UnicodeToBytes(info.label);
      target["line"] = info.line;
      targets.push_back(target);
    }
  }

  json body;
  body["targets"] = targets;
  SendResponse(request_seq, "stepInTargets", body);
}

// Where a statement starting on a line can be found, for 'goto' (next statement).
void DapAdapter::HandleGotoTargets(int request_seq, const json& args)
{
  std::lock_guard<std::mutex> lock(mtx);

  const std::string path = StringArg(ObjectArg(args, "source"), "path");
  const int line = LineOf(args, "line");
  if(!is_stopped || !debugger) {
    SendResponse(request_seq, "gotoTargets", json::object(), false, "Not stopped");
    return;
  }

  if(path.empty() || Member(args, "line").is_null()) {
    SendResponse(request_seq, "gotoTargets", json::object(), false, "A source path and a line are required");
    return;
  }

  std::vector<Debugger::GotoTargetInfo> found;
  debugger->GetGotoTargets(BytesToUnicode(path), line, found);

  json targets = json::array();
  for(const Debugger::GotoTargetInfo& info : found) {
    json target;
    target["id"] = info.id;
    target["label"] = UnicodeToBytes(info.label);
    target["line"] = info.line;
    targets.push_back(target);
  }

  json body;
  body["targets"] = targets;
  SendResponse(request_seq, "gotoTargets", body);
}

// Sets the next statement of the stopped thread. The program stays stopped: the
// new position is where it continues from on the next continue or step.
void DapAdapter::HandleGoto(int request_seq, const json& args)
{
  std::lock_guard<std::mutex> lock(mtx);

  const int target_id = IntArg(args, "targetId", -1, INT_MIN);
  const int thread_id = IntArg(args, "threadId", 0, INT_MIN);
  if(!is_stopped || !debugger) {
    SendResponse(request_seq, "goto", json::object(), false, "Not stopped");
    return;
  }
  if(Member(args, "targetId").is_null()) {
    SendResponse(request_seq, "goto", json::object(), false, "A targetId from gotoTargets is required");
    return;
  }

  // The stopped thread is the only one with a position to move.
  const int stopped_id = debugger->StoppedThreadId() > 0 ? debugger->StoppedThreadId() : 1;
  if(!Member(args, "threadId").is_null() && thread_id != stopped_id) {
    SendResponse(request_seq, "goto", json::object(), false,
                 "Cannot set the next statement of thread " + std::to_string(thread_id) +
                 ": only the stopped thread (" + std::to_string(stopped_id) + ") can be moved");
    return;
  }

  int new_line = 0;
  std::wstring error;
  if(!debugger->GotoTarget(target_id, true, new_line, error)) {
    SendResponse(request_seq, "goto", json::object(), false, UnicodeToBytes(error));
    return;
  }

  stopped_line = new_line;
  stop_reason = "goto";
  SendResponse(request_seq, "goto");

  // a goto is answered with a stopped event: the thread is at a new place
  SendInvalidated();
  json body;
  body["reason"] = "goto";
  body["threadId"] = stopped_id;
  body["allThreadsStopped"] = true;
  SendEvent("stopped", body);
}

// The main loop has already marked what the request names (the reader thread did
// it the moment the 'cancel' arrived); there is nothing left to do but say so.
void DapAdapter::HandleCancel(int request_seq, const json& args)
{
  IntArg(args, "requestId", 0);
  StringArg(args, "progressId");
  SendResponse(request_seq, "cancel");
}

std::string DapAdapter::EncodeAddress(long cls_id, long mthd_id, long ip)
{
  // 19 bits of class, 20 of method, 24 of instruction index: 63 bits, so a
  // signed 64-bit client still reads it as positive
  const unsigned long long packed = ((unsigned long long)(cls_id & 0x7FFFF) << 44) |
                                    ((unsigned long long)(mthd_id & 0xFFFFF) << 24) |
                                    (unsigned long long)(ip & 0xFFFFFF);
  char text[32];
  snprintf(text, sizeof(text), "0x%llx", packed);
  return text;
}

bool DapAdapter::DecodeAddress(const std::string& text, long& cls_id, long& mthd_id, long& ip)
{
  if(text.size() < 3 || text.size() > 18 || text[0] != '0' || (text[1] != 'x' && text[1] != 'X')) {
    return false;
  }
  unsigned long long packed = 0;
  for(size_t i = 2; i < text.size(); ++i) {
    const char ch = text[i];
    unsigned digit;
    if(ch >= '0' && ch <= '9') {
      digit = ch - '0';
    }
    else if(ch >= 'a' && ch <= 'f') {
      digit = ch - 'a' + 10;
    }
    else if(ch >= 'A' && ch <= 'F') {
      digit = ch - 'A' + 10;
    }
    else {
      return false;
    }
    packed = (packed << 4) | digit;
  }
  cls_id = (long)((packed >> 44) & 0x7FFFF);
  mthd_id = (long)((packed >> 24) & 0xFFFFF);
  ip = (long)(packed & 0xFFFFFF);
  return true;
}

// One instruction as text: its opcode, then the operands that mean something
// for it (the table in shared/instr_info.h says which and what they are).
std::string DapAdapter::DescribeInstruction(StackMethod* method, long ip)
{
  StackInstr* instr = method->GetInstruction(ip);
  const instructions::info::InstrInfo& info = instructions::info::Info(instr->GetType());
  std::ostringstream out;
  out << info.name;

  using instructions::info::Role;
  using instructions::info::Wide;
  const Role roles[3] = { info.op1, info.op2, info.op3 };
  const long values[3] = { instr->GetOperand(), instr->GetOperand2(), instr->GetOperand3() };
  bool first = true;
  for(int i = 0; i < 3; ++i) {
    if(!instructions::info::InstrInfo::InFile(roles[i])) {
      continue;
    }
    out << (first ? " " : ", ");
    first = false;
    switch(roles[i]) {
    case Role::R_CTX:
      out << (values[i] == LOCL ? "LOCL" : values[i] == INST ? "INST" : values[i] == CLS ? "CLS" : std::to_string(values[i]));
      break;

    case Role::R_LABEL:
      // a jump's target, as the index of the instruction that runs next
      out << "-> " << values[i];
      break;

    case Role::R_CHAR:
      out << "'" << (char)(values[i] > 31 && values[i] < 127 ? values[i] : '?') << "' (" << values[i] << ")";
      break;

    default:
      out << values[i];
      break;
    }
  }
  if(info.wide == Wide::W_I64) {
    out << instr->GetInt64Operand();
  }
  else if(info.wide == Wide::W_F64) {
    out << instr->GetFloatOperand();
  }

  // a call says who it calls
  if(instr->GetType() == MTHD_CALL && debugger && debugger->GetLoadedProgram()) {
    StackClass* cls = debugger->GetLoadedProgram()->GetClass(instr->GetOperand());
    StackMethod* callee = cls ? cls->GetMethod(instr->GetOperand2()) : nullptr;
    if(callee) {
      out << "    ; " << UnicodeToBytes(debugger->PrintMethodPublic(callee));
    }
  }

  return out.str();
}

// The bytecode of a method: the instructions the VM runs, which the source line
// of a statement compiles to. The reference is an address from a stack frame's
// instructionPointerReference or from an earlier disassembly.
void DapAdapter::HandleDisassemble(int request_seq, const json& args)
{
  // Each instruction is one address unit, so a byte offset and an instruction
  // offset move by the same amount.
  const int64_t limit = (int64_t)1 << 32;
  const std::string reference = StringArg(args, "memoryReference");
  const int64_t offset = Int64Arg(args, "offset", 0, -limit, limit) + Int64Arg(args, "instructionOffset", 0, -limit, limit);
  const int64_t count = Int64Arg(args, "instructionCount", 0, INT64_MIN, INT64_MAX);
  const bool with_symbols = BoolArg(args, "resolveSymbols", true);

  std::unique_lock<std::recursive_mutex> image_guard;
  if(debugger) {
    image_guard = std::unique_lock<std::recursive_mutex>(debugger->ImageLock());
  }
  StackProgram* program = debugger ? debugger->GetLoadedProgram() : nullptr;
  if(!program) {
    SendResponse(request_seq, "disassemble", json::object(), false, "The program is not loaded");
    return;
  }

  long cls_id, mthd_id, ip;
  if(!DecodeAddress(reference, cls_id, mthd_id, ip)) {
    SendResponse(request_seq, "disassemble", json::object(), false,
                 "memoryReference must be an address from a stack frame or an earlier disassembly");
    return;
  }

  StackClass* cls = program->GetClass(cls_id);
  StackMethod* method = cls ? cls->GetMethod(mthd_id) : nullptr;
  if(!method || method->GetInstructionCount() < 1) {
    SendResponse(request_seq, "disassemble", json::object(), false, "The address names no method with bytecode");
    return;
  }

  const int64_t start = ip + offset;
  if(count < 1 || count > 10000) {
    SendResponse(request_seq, "disassemble", json::object(), false, "instructionCount must be between 1 and 10000");
    return;
  }
  if(start < -10000000 || start > 0xFFFFFF) {
    SendResponse(request_seq, "disassemble", json::object(), false, "The requested range is outside the method");
    return;
  }

  const std::string source_path = ResolveSourcePath(cls->GetFileName(), cls->GetName());
  std::string source_name = source_path;
  const size_t last_sep = source_name.find_last_of("/\\");
  if(last_sep != std::string::npos) {
    source_name = source_name.substr(last_sep + 1);
  }

  json listing = json::array();
  // both ends were checked above, so a position fits a long wherever that is 32 bits
  for(long at = (long)start; at < (long)(start + count); ++at) {
    json entry;
    // outside the method there is nothing to show; the placeholders keep the
    // count and the positions the client asked for
    if(at < 0 || at >= method->GetInstructionCount()) {
      entry["address"] = EncodeAddress(cls_id, mthd_id, at < 0 ? 0 : (at & 0xFFFFFF));
      entry["instruction"] = "??";
      entry["presentationHint"] = "invalid";
      listing.push_back(entry);
      continue;
    }

    entry["address"] = EncodeAddress(cls_id, mthd_id, at);
    entry["instruction"] = DescribeInstruction(method, at);
    if(with_symbols && at == 0) {
      entry["symbol"] = UnicodeToBytes(debugger->PrintMethodPublic(method));
    }
    const int line = method->GetInstruction(at)->GetLineNumber();
    if(line > 0) {
      json location;
      location["name"] = source_name;
      location["path"] = source_path;
      entry["location"] = location;
      entry["line"] = line;
    }
    listing.push_back(entry);
  }

  json body;
  body["instructions"] = listing;
  SendResponse(request_seq, "disassemble", body);
}

bool DapAdapter::Cancelled()
{
  return inbox && current_request_seq != 0 && inbox->IsCancelled(current_request_seq);
}

bool DapAdapter::DelayForTest()
{
  static long delay_ms = -1;
  if(delay_ms < 0) {
    delay_ms = 0;
#ifdef _WIN32
    char text[32];
    size_t length = 0;
    if(getenv_s(&length, text, sizeof(text), "OBJECK_DAP_TEST_DELAY_MS") == 0 && length > 0) {
      delay_ms = atol(text);
    }
#else
    const char* text = getenv("OBJECK_DAP_TEST_DELAY_MS");
    if(text) {
      delay_ms = atol(text);
    }
#endif
  }

  // wall-clock, not a count of sleeps: a loaded machine oversleeps each 10 ms,
  // and a count turned a 2 s hold into many seconds
  const std::chrono::steady_clock::time_point until = std::chrono::steady_clock::now() + std::chrono::milliseconds(delay_ms);
  while(std::chrono::steady_clock::now() < until && !Cancelled()) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return Cancelled();
}

void DapAdapter::SendProgressStart(const std::string& id, const std::string& title, const std::string& message, int request_seq)
{
  if(!client_supports_progress) {
    return;
  }
  json body;
  body["progressId"] = id;
  body["title"] = title;
  body["message"] = message;
  body["cancellable"] = false;
  if(request_seq > 0) {
    body["requestId"] = request_seq;
  }
  SendEvent("progressStart", body);
}

void DapAdapter::SendProgressUpdate(const std::string& id, const std::string& message)
{
  if(!client_supports_progress) {
    return;
  }
  json body;
  body["progressId"] = id;
  body["message"] = message;
  SendEvent("progressUpdate", body);
}

void DapAdapter::SendProgressEnd(const std::string& id, const std::string& message)
{
  if(!client_supports_progress) {
    return;
  }
  json body;
  body["progressId"] = id;
  body["message"] = message;
  SendEvent("progressEnd", body);
}

void DapAdapter::OnProgramLoaded()
{
  if(startup_progress_open.exchange(false)) {
    SendProgressEnd("objeck-startup", "The program is running");
  }
}

void DapAdapter::SendInvalidated()
{
  if(!client_supports_invalidated) {
    return;
  }
  json body;
  body["areas"] = json::array({"variables"});
  const int thread_id = debugger ? debugger->StoppedThreadId() : 0;
  if(thread_id > 0) {
    body["threadId"] = thread_id;
  }
  SendEvent("invalidated", body);
}

void DapAdapter::HandleStepOut(int request_seq, const json& args)
{
  if(RefuseResume(request_seq, "stepOut", args)) {
    return;
  }

  SendResponse(request_seq, "stepOut");

  Resume(false, false, true);
}

void DapAdapter::HandlePause(int request_seq, const json& args)
{
  IntArg(args, "threadId", 0, INT_MIN);
  // This used to answer an error ("Pause is not supported") because nothing in
  // the VM could be interrupted from outside. Every thread now passes through the
  // debugger's per-instruction hook, so a pause is a flag that the first thread
  // to run an instruction with a source position takes, and it stops there like a
  // breakpoint, with every other thread parked (reason "pause").
  if(is_stopped) {
    SendResponse(request_seq, "pause", json::object(), false, "Already stopped");
    return;
  }

  if(!debugger || !vm_running || is_terminated) {
    SendResponse(request_seq, "pause", json::object(), false, "The program is not running");
    return;
  }

  debugger->RequestPause();
  SendResponse(request_seq, "pause");
}

void DapAdapter::HaltProgramAndWatch()
{
  // A stopped program is released by resume_requested; a RUNNING one never looks
  // at it (with no breakpoint the debugger hook returns on its fast path), so
  // halt every VM thread directly.
  if(debugger) {
    debugger->RequestHaltAll();
  }

  if(!vm_running) {
    return;
  }

  // A thread asleep or blocked in a syscall (Sleep, Accept, a read) never sees
  // the halt, and Run() would then wait in vm_thread.join() until the editor
  // killed obd. Give the program two seconds to unwind, then end the process.
  std::thread([this]() {
    for(int i = 0; i < 40 && vm_running; i++) {
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if(vm_running) {
      std::cout.flush();
      std::wcout.flush();
      fflush(stdout);
      fflush(stderr);
      // let the output reader threads forward what the program last printed
      std::this_thread::sleep_for(std::chrono::milliseconds(200));
      // as at the end of Run(): output still on its way to a client that is not reading is lost
      _exit(readers_forwarding > 0 ? 1 : 0);
    }
  }).detach();
}

void DapAdapter::HandleDisconnect(int request_seq, const json& args)
{
  BoolArg(args, "restart", false);
  BoolArg(args, "terminateDebuggee", false);
  BoolArg(args, "suspendDebuggee", false);

  EndSession();

  SendResponse(request_seq, "disconnect");
}

void DapAdapter::EndSession()
{
  // If stopped, resume so the VM thread can exit
  {
    std::lock_guard<std::mutex> lock(mtx);
    disconnect_requested = true;
    restart_requested = false;   // a disconnect must never trigger a re-run
    resume_requested = true;
    is_stopped = false;
    cv.notify_all();
  }
  HaltProgramAndWatch();
}

void DapAdapter::HandleEvaluate(int request_seq, const json& args)
{
  if(DelayForTest()) {
    SendResponse(request_seq, "evaluate", json::object(), false, "cancelled");
    return;
  }

  std::string expression = StringArg(args, "expression");
  StringArg(args, "context");
  const bool hex = HexArg(args);
  IntArg(args, "frameId", 0, INT_MIN);

  if(expression.empty() || !is_stopped) {
    SendResponse(request_seq, "evaluate", json::object(), false, "Cannot evaluate");
    return;
  }

  // Honour frameId. HandleScopes, HandleCompletions and HandleSetExpression all
  // read it; this one did not, so evaluating with a CALLER frame selected in the
  // editor silently answered from the top frame instead -- a wrong value rather
  // than an error, and 'supportsEvaluateForHovers' is advertised true.
  //
  // Without one it is the top frame (see FrameArg); one that names no frame is
  // refused, where it used to be answered from the top frame too.
  StackFrame* frame = GetFrameByIndex(FrameArg(args));

  std::wstring wexpr = BytesToUnicode(expression);
  std::wstring resolved = wexpr;
  std::wstring result = debugger->EvaluateForDapInFrame(wexpr, frame);
  // why the expression as written failed; the '@' retry below must not replace it
  const std::wstring error_message = debugger->GetEvalErrorMessage();

  // For hover: if lookup failed and name doesn't start with '@',
  // retry as an instance variable (editors strip the '@' prefix)
  if(result == L"<error>" && !expression.empty() && expression[0] != '@') {
    std::wstring retry = L"@" + wexpr;
    std::wstring retry_result = debugger->EvaluateForDapInFrame(retry, frame);
    if(retry_result != L"<error>") {
      result = retry_result;
      resolved = retry;
    }
  }

  // A failed evaluation is a failed request, as the DAP spec has it: success
  // false and a message the client shows (in the debug console, or as the
  // watch's value). It used to answer success with the result '<error>', and
  // the reason went to the debug console as stray program output.
  if(result == L"<error>") {
    SendResponse(request_seq, "evaluate", json::object(), false, UnicodeToBytes(error_message));
    return;
  }

  // Hand back an expandable reference when the expression resolves to an
  // object or array, so watch and hover results drill down like the
  // Variables pane rather than dead-ending on a summary line. Skip it when the
  // value could not be read at all, and resolve the same text that produced
  // the result above -- the '@' retry may have been the one that worked.
  int child_ref = 0;
  if(result != L"<error>") {
    ParamType raw_type;
    size_t raw_value;
    if(debugger->EvaluateForDapRawInFrame(resolved, frame, raw_type, raw_value)) {
      child_ref = MakeChildRef(raw_type, raw_value, 0);
    }
  }

  // format.hex: an Int result in hexadecimal
  std::string result_text = UnicodeToBytes(result);
  int64_t number = 0;
  if(hex && objeck_parse::ToInt64(result_text.c_str(), 10, number)) {
    result_text = HexText((size_t)number);
  }

  json body;
  body["result"] = result_text;
  body["variablesReference"] = child_ref;
  SendResponse(request_seq, "evaluate", body);
}

// Debug-console completion. Offers the variables visible in the selected
// frame -- locals, then instance, then class -- filtered by whatever word the
// caret sits on.
void DapAdapter::HandleCompletions(int request_seq, const json& args)
{
  std::lock_guard<std::mutex> lock(mtx);

  json targets = json::array();

  const std::string text = StringArg(args, "text");
  IntArg(args, "line", 0, INT_MIN);
  IntArg(args, "frameId", 0, INT_MIN);
  // DAP columns are 1-based and address the position after the typed text; one
  // outside it is taken for the nearest end. (A message is at most 64 MB, so the
  // size fits an int.)
  const int64_t end_column = (int64_t)text.size() + 1;
  const int64_t asked_column = Int64Arg(args, "column", end_column, INT64_MIN, INT64_MAX);
  const int column = (int)(asked_column < 1 ? 1 : (asked_column > end_column ? end_column : asked_column));

  // Walk back over the word being typed so the client can replace just it.
  int word_start = column - 1;
  while(word_start > 0) {
    const char c = text[word_start - 1];
    if(isalnum((unsigned char)c) || c == '_' || c == '@') {
      word_start--;
    }
    else {
      break;
    }
  }
  const std::string prefix = text.substr(word_start, (column - 1) - word_start);

  if(is_stopped) {
    StackFrame* frame = GetFrameByIndex(FrameArg(args));

    // a name the compiler wrote is not offered: evaluate refuses it
    std::vector<std::string> names;
    auto offer = [this, &names](StackDclr* dclr) {
      if(dclr && !IsCompilerName(dclr->name)) {
        names.push_back(ShortDeclarationName(dclr->name));
      }
    };

    // Locals
    if(frame && frame->method) {
      StackDclr** dclrs = frame->method->GetDeclarations();
      const int dclrs_num = frame->method->GetNumberDeclarations();
      for(int i = 0; i < dclrs_num && dclrs; ++i) {
        offer(dclrs[i]);
      }
    }

    // Instance and class variables of the enclosing class
    if(frame && frame->method && frame->method->GetClass()) {
      StackClass* klass = frame->method->GetClass();

      StackDclr** inst_dclrs = klass->GetInstanceDeclarations();
      const int inst_num = (int)klass->GetNumberInstanceDeclarations();
      for(int i = 0; i < inst_num && inst_dclrs; ++i) {
        offer(inst_dclrs[i]);
      }

      StackDclr** cls_dclrs = klass->GetClassDeclarations();
      const int cls_num = (int)klass->GetNumberClassDeclarations();
      for(int i = 0; i < cls_num && cls_dclrs; ++i) {
        offer(cls_dclrs[i]);
      }
    }

    for(size_t i = 0; i < names.size() && targets.size() < 100; ++i) {
      const std::string& name = names[i];
      if(name.empty()) {
        continue;
      }
      if(!prefix.empty() && name.compare(0, prefix.size(), prefix) != 0) {
        continue;
      }

      json target;
      target["label"] = name;
      target["type"] = "variable";
      target["start"] = word_start;
      target["length"] = (int)prefix.size();
      targets.push_back(target);
    }
  }

  json body;
  body["targets"] = targets;
  SendResponse(request_seq, "completions", body);
}

void DapAdapter::HandleModules(int request_seq, [[maybe_unused]] const json& args)
{
  json modules = json::array();

  // Objeck links everything into one executable, so the program is the only
  // module there is to report.
  if(is_launched && !program_path.empty()) {
    std::wstring name = program_path;
    const size_t sep_pos = name.find_last_of(L"/\\");
    if(sep_pos != std::wstring::npos) {
      name = name.substr(sep_pos + 1);
    }

    json module;
    module["id"] = "objeck-program";
    module["name"] = UnicodeToBytes(name);
    module["path"] = UnicodeToBytes(program_path);
    module["isOptimized"] = false;
    module["isUserCode"] = true;
    modules.push_back(module);
  }

  json body;
  body["modules"] = modules;
  body["totalModules"] = (int)modules.size();
  SendResponse(request_seq, "modules", body);
}

void DapAdapter::HandleLoadedSources(int request_seq, [[maybe_unused]] const json& args)
{
  json sources = json::array();

  if(debugger) {
    std::lock_guard<std::recursive_mutex> image_guard(debugger->ImageLock());
    const std::vector<std::wstring> files = debugger->GetLoadedSourceFiles();
    for(size_t i = 0; i < files.size(); ++i) {
      json source;
      source["name"] = UnicodeToBytes(files[i]);
      source["path"] = ResolveSourcePath(files[i]);
      sources.push_back(source);
    }
  }

  json body;
  body["sources"] = sources;
  SendResponse(request_seq, "loadedSources", body);
}

// Mints the dataId a client needs before it can set a data breakpoint. The
// id is just the expression to watch, so "Break on Value Change" on a variable
// in the Variables pane becomes a watch on that name.
void DapAdapter::HandleDataBreakpointInfo(int request_seq, const json& args)
{
  std::lock_guard<std::mutex> lock(mtx);

  const std::string name = StringArg(args, "name");
  IntArg(args, "variablesReference", 0, INT_MIN);
  IntArg(args, "frameId", 0, INT_MIN);

  json body;
  const bool is_hidden = IsCompilerName(BytesToUnicode(name));
  if(!is_stopped || name.empty() || is_hidden) {
    // A null dataId tells the client this variable cannot be watched.
    body["dataId"] = nullptr;
    body["description"] = name.empty() ? "no variable selected" : (is_hidden ? "no variable of this name" : "not stopped");
    SendResponse(request_seq, "dataBreakpointInfo", body);
    return;
  }

  body["dataId"] = name;
  body["description"] = name + " (breaks when the value changes)";
  // Reads are not tracked: the watch is a value comparison after each
  // instruction, which cannot see a read that leaves the value alone.
  body["accessTypes"] = json::array({"write"});
  body["canPersist"] = false;

  SendResponse(request_seq, "dataBreakpointInfo", body);
}

void DapAdapter::HandleSetDataBreakpoints(int request_seq, const json& args)
{
  std::lock_guard<std::mutex> lock(mtx);

  // read all of it before the set is replaced
  std::vector<std::string> data_ids;
  for(const auto& bp : ArrayArg(args, "breakpoints")) {
    data_ids.push_back(StringArg(bp, "dataId"));
  }

  // The request carries the complete set, so replace rather than append.
  if(debugger) {
    debugger->ClearDataWatches();
  }
  json breakpoints = json::array();
  for(const std::string& data_id : data_ids) {
    json verified;
    verified["verified"] = debugger && !data_id.empty() && debugger->AddDataWatch(BytesToUnicode(data_id)) != 0;
    if(!verified["verified"].get<bool>()) {
      verified["message"] = debugger ? "cannot watch this expression" : "The program has not been launched";
    }
    breakpoints.push_back(verified);
  }

  json body;
  body["breakpoints"] = breakpoints;
  SendResponse(request_seq, "setDataBreakpoints", body);
}

void DapAdapter::HandleTerminate(int request_seq, const json& args)
{
  BoolArg(args, "restart", false);
  SendResponse(request_seq, "terminate");

  // Graceful counterpart to disconnect: let the client ask the program to
  // stop, then report termination as usual.
  {
    std::lock_guard<std::mutex> lock(mtx);
    disconnect_requested = true;
    resume_requested = true;
    is_stopped = false;
    ClearVarHandles();
    cv.notify_all();
  }
  HaltProgramAndWatch();

  if(!is_terminated.exchange(true)) {
    SendEvent("terminated");
  }
}

void DapAdapter::HandleBreakpointLocations(int request_seq, const json& args)
{
  std::string path = StringArg(ObjectArg(args, "source"), "path");

  std::string file_name = path;
  const size_t sep_pos = path.find_last_of("/\\");
  if(sep_pos != std::string::npos) {
    file_name = path.substr(sep_pos + 1);
  }

  const int64_t start_line = LineOf(args, "line");
  const int64_t asked_end = Int64Arg(args, "endLine", start_line, INT64_MIN, INT64_MAX);
  // at most 1000 lines of an answer
  const int64_t end_line = start_line > 0 && asked_end - start_line > 999 ? start_line + 999 : asked_end;

  json locations = json::array();
  if(start_line > 0) {
    const std::wstring wfile_name = BytesToUnicode(file_name);
    // Nothing can be validated until a program is loaded -- and the debugger
    // itself does not exist before launch -- so stay permissive rather than
    // tell the editor that none of the file is breakpointable.
    const bool can_validate = is_launched && debugger;

    // One pass over the file's instructions; asking per line walked every
    // class and method in the program again for each of up to 1000 lines.
    std::set<int> executable;
    if(can_validate) {
      std::lock_guard<std::recursive_mutex> image_guard(debugger->ImageLock());
      executable = debugger->GetExecutableLines(wfile_name);
    }

    for(int64_t line = start_line; line <= end_line && line <= INT_MAX; ++line) {
      // Otherwise report only lines that actually carry an instruction, so
      // the client never offers a breakpoint that could not bind.
      if(!can_validate || executable.count((int)line)) {
        json location;
        location["line"] = line;
        locations.push_back(location);
      }
    }
  }

  json body;
  body["breakpoints"] = locations;
  SendResponse(request_seq, "breakpointLocations", body);
}

void DapAdapter::HandleExceptionInfo(int request_seq, const json& args)
{
  IntArg(args, "threadId", 0, INT_MIN);
  std::lock_guard<std::mutex> lock(mtx);

  if(!is_stopped || stop_reason != "exception") {
    SendResponse(request_seq, "exceptionInfo", json::object(), false, "Not stopped on an exception");
    return;
  }

  json body;
  body["exceptionId"] = "uncaught";
  body["breakMode"] = "unhandled";
  body["description"] = "Uncaught runtime error";

  json details;
  details["message"] = "Uncaught runtime error";
  std::ostringstream oss;
  // an error no frame of which has a line is placed by its method
  if(stopped_line > 0) {
    oss << UnicodeToBytes(stopped_file) << ':' << stopped_line;
  }
  else if(stopped_frame && stopped_frame->method) {
    oss << UnicodeToBytes(debugger->PrintMethodPublic(stopped_frame->method));
  }
  details["stackTrace"] = oss.str();
  body["details"] = details;

  SendResponse(request_seq, "exceptionInfo", body);
}

void DapAdapter::HandleSetExpression(int request_seq, const json& args)
{
  const std::string expression = StringArg(args, "expression");
  const std::string value = StringArg(args, "value");
  HexArg(args);
  IntArg(args, "frameId", 0, INT_MIN);

  if(!is_stopped || !debugger) {
    SendResponse(request_seq, "setExpression", json::object(), false, "Not stopped");
    return;
  }

  if(expression.empty()) {
    SendResponse(request_seq, "setExpression", json::object(), false, "No expression");
    return;
  }
  const int frame_id = FrameArg(args);

  // setVariable works by name within a frame; an lvalue expression that is a
  // plain variable maps onto it directly.
  std::wstring shown;
  std::wstring error;
  if(!debugger->SetVariableForDap(frame_id, BytesToUnicode(expression), BytesToUnicode(value), shown, error)) {
    SendResponse(request_seq, "setExpression", json::object(), false, "Cannot assign: " + UnicodeToBytes(error));
    return;
  }

  json body;
  body["value"] = UnicodeToBytes(shown);
  body["variablesReference"] = 0;
  SendResponse(request_seq, "setExpression", body);
  SendInvalidated();
}

void DapAdapter::HandleSetVariable(int request_seq, const json& args)
{
  const int ref = IntArg(args, "variablesReference", 0, INT_MIN);
  const std::wstring name = BytesToUnicode(StringArg(args, "name"));
  const std::wstring value = BytesToUnicode(StringArg(args, "value"));
  HexArg(args);

  if(!is_stopped || !debugger) {
    SendResponse(request_seq, "setVariable", json::object(), false, "Not stopped");
    return;
  }

  if(name.empty()) {
    SendResponse(request_seq, "setVariable", json::object(), false, "Invalid variable reference");
    return;
  }

  std::wstring shown;
  std::wstring error;
  bool ok = false;

  int frame_index = -1;
  if(ref >= DYN_HANDLE_BASE && ref < SCOPE_HANDLE_BASE) {
    // A child of an expanded object or array. This used to fall into the
    // class-scope arm below -- it had no upper bound -- and decode 100000+ as
    // a frame index that DbgFrameAt then CLAMPED to the top frame, so editing
    // obj.count silently overwrote a top-frame local named count and reported
    // success. The handle knows the object and class (or array and element
    // type) it was expanded from; assign through it.
    const size_t handle_index = (size_t)(ref - DYN_HANDLE_BASE);
    if(handle_index >= var_handles.size()) {
      SendResponse(request_seq, "setVariable", json::object(), false, "Invalid variable reference");
      return;
    }

    const VarHandle& handle = var_handles[handle_index];
    switch(handle.kind) {
    case VAR_ARRAY: {
      // element names are "[7]", as ElementName() renders them
      long index = -1;
      size_t element = 0;
      if(name.size() > 2 && name.front() == L'[' && name.back() == L']' &&
         objeck_parse::ToIndex(name.substr(1, name.size() - 2), element) && element <= (size_t)LONG_MAX) {
        index = (long)element;
      }
      if(index < 0) {
        error = L"'" + name + L"' is not an array element";
      }
      else {
        ok = debugger->SetArrayElementForDap(handle.ptr, handle.elem_type, index, value, shown, error);
      }
      break;
    }

    case VAR_VECTOR:
    case VAR_MAP:
    case VAR_HASH:
      error = L"elements of a Vector, Map or Hash are not assignable through the debugger; expand the element and assign its fields";
      break;

    case VAR_PRIM_VECTOR:
    case VAR_INT_MAP:
    case VAR_INT_SET:
    case VAR_BIT_SET:
      error = L"elements of an IntVector, FloatVector, IntMap, IntSet or BitSet are not assignable through the debugger";
      break;

    default:
      ok = debugger->SetFieldForDap(handle.ptr, handle.klass, name, value, shown, error);
      break;
    }
  }
  else {
    // a scope handle maps back to a frame index
    if(!ScopeFrame(ref, SCOPE_HANDLE_BASE, frame_index) && !ScopeFrame(ref, INST_SCOPE_HANDLE_BASE, frame_index) &&
       !ScopeFrame(ref, CLS_SCOPE_HANDLE_BASE, frame_index)) {
      SendResponse(request_seq, "setVariable", json::object(), false, "Invalid variable reference");
      return;
    }
    ok = debugger->SetVariableForDap(frame_index, name, value, shown, error);
  }

  if(!ok) {
    SendResponse(request_seq, "setVariable", json::object(), false, "Cannot set variable: " + UnicodeToBytes(error));
    return;
  }

  json body;
  body["value"] = UnicodeToBytes(shown);
  body["variablesReference"] = 0;
  SendResponse(request_seq, "setVariable", body);
  SendInvalidated();
}

void DapAdapter::HandleSetFunctionBreakpoints(int request_seq, const json& args)
{
  // read all of it before the set is replaced
  std::vector<std::pair<std::string, std::string>> requested;
  for(const auto& bp : ArrayArg(args, "breakpoints")) {
    requested.push_back(std::make_pair(StringArg(bp, "name"), StringArg(bp, "condition")));
    StringArg(bp, "hitCondition");
  }

  std::unique_lock<std::recursive_mutex> image_guard;
  if(debugger) {
    image_guard = std::unique_lock<std::recursive_mutex>(debugger->ImageLock());
    // the request names the whole set, as setBreakpoints does for a file: one
    // that was taken away in the editor used to go on stopping the program
    debugger->ClearMethodBreaks();
  }

  json verified = json::array();
  for(const std::pair<std::string, std::string>& bp : requested) {
    std::string failure;
    if(!debugger) {
      failure = "The program has not been launched";
    }
    else if(bp.first.empty()) {
      failure = "No function is named";
    }
    else if(!bp.second.empty() && !debugger->ParseCondition(BytesToUnicode(bp.second))) {
      failure = "Cannot parse the condition '" + bp.second + "'";
    }
    else if(!debugger->AddMethodBreak(BytesToUnicode(bp.first), BytesToUnicode(bp.second))) {
      failure = "No function of this name has a line to stop on";
    }

    json bp_result;
    bp_result["verified"] = failure.empty();
    if(!failure.empty()) {
      bp_result["message"] = failure;
    }
    verified.push_back(bp_result);
  }

  json body;
  body["breakpoints"] = verified;
  SendResponse(request_seq, "setFunctionBreakpoints", body);
}

void DapAdapter::HandleSetExceptionBreakpoints(int request_seq, const json& args)
{
  // enable break-on-error if the "uncaught" filter is selected
  bool uncaught = false;
  for(const auto& f : ArrayArg(args, "filters", false)) {
    uncaught = uncaught || f.get<std::string>() == "uncaught";
  }
  break_on_exception = uncaught;

  SendResponse(request_seq, "setExceptionBreakpoints");
}

void DapAdapter::HandleRestart(int request_seq, [[maybe_unused]] const json& args)
{
  if(!is_started) {
    SendResponse(request_seq, "restart", json::object(), false, "The program has not been started");
    return;
  }

  if(program_exited) {
    // its thread is still in the call that ended it
    SendResponse(request_seq, "restart", json::object(), false, "The program ended its process; start a new session to run it again");
    return;
  }

  // Ask the VM worker thread to end the current run and loop back into DapRun.
  // We set restart_requested (NOT disconnect_requested) so the parked run halts
  // via RequestHalt while the adapter's main loop keeps serving requests.
  // Breakpoints persist in the Debugger across runs.
  bool looping;
  {
    std::lock_guard<std::mutex> lock(mtx);
    looping = worker_looping;
    if(looping) {
      restart_requested = true;
      resume_requested = true;
      is_stopped = false;
      is_terminated = false;
      ClearVarHandles();
      cv.notify_all();
    }
  }

  SendResponse(request_seq, "restart");
  if(looping) {
    debugger->RequestHaltAll();
  }
  else {
    // The program has ended, and its worker with it: nothing was left to see the
    // flag, and a restart that was answered with success never ran.
    StartProgram(request_seq);
  }
}

void DapAdapter::EmitLogPoint(const std::wstring& message)
{
  // interpolate {expr} fragments by evaluating each in the current frame
  std::wstring out;
  size_t i = 0;
  while(i < message.size()) {
    if(message[i] == L'{') {
      const size_t end = message.find(L'}', i);
      if(end != std::wstring::npos) {
        const std::wstring expr = message.substr(i + 1, end - i - 1);
        // quiet: a failed fragment shows as <error> in the line, not as console noise
        std::wstring value = debugger ? debugger->EvaluateForDapInFrame(expr, nullptr) : L"<error>";
        out += value;
        i = end + 1;
        continue;
      }
    }
    out += message[i++];
  }
  out += L"\n";

  json body;
  body["category"] = "console";
  body["output"] = UnicodeToBytes(out);
  SendEvent("output", body);
}

// ============================================
// Callbacks from Debugger
// ============================================

void DapAdapter::OnStopped(const std::string& reason, int line, const std::wstring& file,
                           StackFrame* frame, StackFrame** call_stack, long call_stack_pos)
{
  // While draining the current run for a disconnect/restart, don't surface
  // breakpoint stops to the client.
  if(disconnect_requested) {
    return;
  }

  {
    std::lock_guard<std::mutex> lock(mtx);
    is_stopped = true;
    resume_requested = false;
    step_into_requested = false;
    step_over_requested = false;
    step_out_requested = false;
    // Handles from the previous stop describe memory that may have moved.
    ClearVarHandles();
    stopped_line = line;
    stopped_file = file;
    stop_reason = reason;
    stopped_frame = frame;
    stopped_call_stack = call_stack;
    stopped_call_stack_pos = call_stack_pos;
  }

  // Send stopped event
  json body;
  body["reason"] = reason;
  // The thread that actually hit the breakpoint. All-stop is now genuinely
  // true: every other VM thread blocks in the hook until this one resumes.
  const int stopped_id = debugger ? debugger->StoppedThreadId() : 0;
  body["threadId"] = stopped_id > 0 ? stopped_id : 1;
  body["allThreadsStopped"] = true;

  // Name the watch that fired and what it changed from, otherwise the client
  // just says "paused" with no indication of which value moved.
  if(reason == "data breakpoint" && debugger) {
    const std::string text = UnicodeToBytes(debugger->GetLastWatchText());
    const std::string old_value = UnicodeToBytes(debugger->GetLastWatchOld());
    const std::string new_value = UnicodeToBytes(debugger->GetLastWatchNew());
    body["description"] = text + " changed";
    body["text"] = text + ": " + old_value + " -> " + new_value;
  }

  SendEvent("stopped", body);

  // Block the VM thread until DAP sends continue/step
  std::unique_lock<std::mutex> lock(mtx);
  cv.wait(lock, [this]() { return resume_requested || disconnect_requested; });
}

void DapAdapter::OnProgramLoaded(bool has_debug_info, const std::vector<Debugger::BreakResolution>& changed)
{
  if(!has_debug_info) {
    json body;
    body["category"] = "console";
    body["output"] = "warning: the program was not compiled with -debug, so it has no line information: "
                     "breakpoints cannot bind and stepping will not work. Recompile with obc -debug.\n";
    SendEvent("output", body);
  }

  for(const Debugger::BreakResolution& result : changed) {
    json bp;
    bp["id"] = result.id;
    bp["line"] = result.line;
    bp["verified"] = result.verified;
    bp["message"] = result.message;

    json body;
    body["reason"] = "changed";
    body["breakpoint"] = bp;
    SendEvent("breakpoint", body);
  }
}

// The program ends the process: an error nothing recovered, or Runtime->Exit. The
// process is the adapter's too, and it used to go without a word: no `terminated`,
// the output of the last moments lost, and what the client asked next unanswered.
// So the session ends as it does for any program, and the thread stays here until
// the client is done; Run() then ends the process.
void DapAdapter::OnProgramExit(int status)
{
  if(std::this_thread::get_id() == session_thread) {
    return;
  }

  bool first;
  {
    std::lock_guard<std::mutex> lock(mtx);
    first = !program_exited && !disconnect_requested;
    program_exited = true;
    is_stopped = false;
    ClearVarHandles();
  }
  if(first) {
    // the program's other threads end with it
    if(debugger) {
      debugger->RequestHaltAll();
    }
    OnTerminated(&status);
  }
  {
    std::lock_guard<std::mutex> lock(mtx);
    vm_running = false;
    cv.notify_all();
  }

  while(true) {
    std::this_thread::sleep_for(std::chrono::hours(1));
  }
}

void DapAdapter::OnTerminated(const int* exit_status)
{
  if(!is_terminated.exchange(true)) {
    // every `output` event of the run goes out before the `exited` and `terminated` that end it
    DrainProgramOutput();
    if(exit_status) {
      json body;
      body["exitCode"] = *exit_status;
      SendEvent("exited", body);
    }
    SendEvent("terminated");

    json thread_body;
    thread_body["reason"] = "exited";
    thread_body["threadId"] = 1;
    SendEvent("thread", thread_body);
  }
}

// ============================================
// Frame Lookup
// ============================================

StackFrame* DapAdapter::GetFrameByIndex(int frame_index)
{
  StackFrame* frame = nullptr;
  if(frame_index == (int)stopped_call_stack_pos) {
    frame = stopped_frame;
  }
  else if(frame_index >= 0 && frame_index < (int)stopped_call_stack_pos) {
    frame = stopped_call_stack[frame_index];
  }
  // the frame of a method the compiler wrote is no frame a client can name
  // (nor is the VM's own, at the bottom of the stack: it belongs to no class)
  if(!frame || !frame->method || !frame->method->GetClass() || !debugger || debugger->IsHiddenMethod(frame->method)) {
    return nullptr;
  }
  return frame;
}

// ============================================
// Variable Formatting
// ============================================



std::string DapAdapter::FormatVariableType(StackDclr& dclr)
{
  switch(dclr.type) {
    case CHAR_PARM:
      return "Char";
    case INT_PARM:
      return dclr.is_bool ? "Bool" : "Int";
    case FLOAT_PARM:
      return "Float";
    case BYTE_ARY_PARM:
      return "Byte[]";
    case CHAR_ARY_PARM:
      return "Char[]";
    case INT_ARY_PARM:
      return "Int[]";
    case FLOAT_ARY_PARM:
      return "Float[]";
    case OBJ_PARM:
      return "Object";
    case OBJ_ARY_PARM:
      return "Object[]";
    case FUNC_PARM:
      return "Function";
    default:
      return "unknown";
  }
}
