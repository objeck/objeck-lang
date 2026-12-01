/***************************************************************************
 * Language scanner.
 *
 * Copyright (c) 2025, Randy Hollines
 * All rights reserved.
 *
 * Reistribution and use in source and binary forms, with or without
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

#pragma once

#include "tree.h"
#include <unordered_map>
#ifdef _WIN32
#include <windows.h>
#endif

// comment
#define COMMENT L'#'
#define ALT_COMMENT L'/'
#define EXTENDED_COMMENT L'~'
#define ALT_EXTENDED_COMMENT L'*'

// look ahead value; PeekType()/PeekAfterParens() look further without buffering
#define LOOK_AHEAD 3
// white space
#define WHITE_SPACE (iswspace(cur_char) || cur_char == 0x200b || cur_char == 0xfeff)

/****************************
 * Token types
 ****************************/
enum ScannerTokenType {
  // misc
  TOKEN_END_OF_STREAM = -1000,
  TOKEN_NO_INPUT,
  TOKEN_UNKNOWN,
  // symbols
  TOKEN_TILDE,
  TOKEN_BACK_SLASH,
  TOKEN_PERIOD,
  TOKEN_COLON,
  TOKEN_SEMI_COLON,
  TOKEN_HAT,
  TOKEN_COMMA,
  TOKEN_ASSIGN,
  TOKEN_ADD_ADD,
  TOKEN_SUB_SUB,
  TOKEN_ADD_ASSIGN,
  TOKEN_SUB_ASSIGN,
  TOKEN_MUL_ASSIGN,
  TOKEN_DIV_ASSIGN,
  TOKEN_OPEN_BRACE,
  TOKEN_CLOSED_BRACE,
  TOKEN_OPEN_PAREN,
  TOKEN_CLOSED_PAREN,
  TOKEN_OPEN_BRACKET,
  TOKEN_CLOSED_BRACKET,
  TOKEN_ASSESSOR,
  TOKEN_LAMBDA,
  TOKEN_AND,
  TOKEN_OR,
  TOKEN_QUESTION,
  // Nil-safe operators. Deliberately placed here, outside the ordered token
  // ranges the parser scans as spans (TOKEN_LES..TOKEN_NEQL just below, and
  // TOKEN_MUL..TOKEN_XOR_ID further down) -- inserting inside either would
  // silently change what those range checks accept.
  TOKEN_QUESTION_QUESTION,   // ?? nil-coalesce
  TOKEN_SHR_UNSIGNED,        // >>> logical shift, desugars to a call
  TOKEN_NOT,
  // --- start logic ---
  TOKEN_LES,
  TOKEN_GTR,
  TOKEN_LEQL,
  TOKEN_GEQL,
  TOKEN_EQL,
  TOKEN_NEQL,
  // --- end logic ---
  TOKEN_ADD,
  TOKEN_SUB,
  // --- start factor ---
  TOKEN_MUL,
  TOKEN_DIV,
  TOKEN_MOD,
  TOKEN_SHL,
  TOKEN_SHR,
  TOKEN_AND_ID,
  TOKEN_OR_ID,
  TOKEN_XOR_ID,
  TOKEN_NOT_ID,
  // --- end: factor ---
  TOKEN_IDENT,
  // literals
  TOKEN_INT_LIT,
  TOKEN_FLOAT_LIT,
  TOKEN_CHAR_LIT,
  TOKEN_CHAR_STRING_LIT,
  TOKEN_BAD_CHAR_STRING_LIT,
  // an integer literal outside its range (#1184)
  TOKEN_BAD_INT_LIT,
  // a multi-digit integer literal with a leading zero ('010', '09'): once
  // read as octal, so '010' was silently 8; octal is written '0o10'
  TOKEN_LEADING_ZERO_INT_LIT,
  // a float literal that overflows to infinity or underflows to zero
  TOKEN_BAD_FLOAT_LIT,
  // reserved words
  TOKEN_NATIVE_ID,
  TOKEN_IF_ID,
  TOKEN_ELSE_ID,
  TOKEN_DO_ID,
  TOKEN_WHILE_ID,
  TOKEN_BREAK_ID,
  TOKEN_CONTINUE_ID,
  TOKEN_BOOLEAN_ID,
  TOKEN_TRUE_ID,
  TOKEN_FALSE_ID,
  TOKEN_USE_ID,
  TOKEN_BUNDLE_ID,
  TOKEN_VIRTUAL_ID,
  TOKEN_STATIC_ID,
  TOKEN_PUBLIC_ID,
  TOKEN_PRIVATE_ID,
  TOKEN_RETURN_ID,
  TOKEN_LEAVING_ID,
  TOKEN_AS_ID,
  TOKEN_TYPE_OF_ID,
  TOKEN_PARENT_ID,
  TOKEN_FROM_ID,
  TOKEN_FOR_ID,
  TOKEN_EACH_ID,
  TOKEN_IN_ID,
  TOKEN_REVERSE_ID,
  TOKEN_ENUM_ID,
  TOKEN_CONSTS_ID,
  TOKEN_SELECT_ID,
  TOKEN_OTHER_ID,
  TOKEN_LABEL_ID,
  TOKEN_NEW_ID,
  TOKEN_CLASS_ID,
  TOKEN_RECORD_ID,
  TOKEN_INTERFACE_ID,
  TOKEN_ALIAS_ID,
  TOKEN_READONLY_ID,
  TOKEN_IMPLEMENTS_ID,
  TOKEN_FUNCTION_ID,
  TOKEN_METHOD_ID,
  TOKEN_BYTE_ID,
  TOKEN_INT_ID,
  TOKEN_FLOAT_ID,
  TOKEN_CHAR_ID,
  TOKEN_NIL_ID,
  TOKEN_CRITICAL_ID,
#ifdef _SYSTEM
  S2I,
  S2F,
  I2S,
  F2S,
  LOAD_ARY_SIZE,
  CPY_BYTE_ARY,
  CPY_CHAR_ARY,
  CPY_INT_ARY,
  CPY_FLOAT_ARY,
  ZERO_BYTE_ARY,
  ZERO_CHAR_ARY,
  ZERO_INT_ARY,
  ZERO_FLOAT_ARY,
  FLOR_FLOAT,
  CEIL_FLOAT,
  TRUNC_FLOAT,
  SIN_FLOAT,
  COS_FLOAT,
  TAN_FLOAT,
  ASIN_FLOAT,
  ACOS_FLOAT,
  ATAN_FLOAT,
  LOG2_FLOAT,
  CBRT_FLOAT,
  ATAN2_FLOAT,
  ACOSH_FLOAT,
  ASINH_FLOAT,
  ATANH_FLOAT,
  COSH_FLOAT,
  SINH_FLOAT,
  TANH_FLOAT,
  MOD_FLOAT,
  LOG_FLOAT,
  ROUND_FLOAT,
  EXP_FLOAT,
  LOG10_FLOAT,
  POW_FLOAT,
  SQRT_FLOAT,
  GAMMA_FLOAT,
  RAND_FLOAT,
  LOAD_CLS_INST_ID,
  STRING_HASH_ID,
  LOAD_CLS_BY_INST,
  LOAD_NEW_OBJ_INST,
  LOAD_INST_UID,
  LOAD_MULTI_ARY_SIZE,
  // limits
  NAN_INT,
  INF_INT,
  NEG_INF_INT,
  NAN_FLOAT,
  INF_FLOAT,
  NEG_INF_FLOAT,
  // standard i/o
  STD_OUT_BOOL,
  STD_OUT_BYTE,
  STD_OUT_CHAR,
  STD_OUT_INT,
  STD_OUT_FLOAT,
	STD_INT_FMT,
	STD_FLOAT_FMT,
	STD_FLOAT_PER,
	STD_WIDTH,
	STD_FILL,
  STD_OUT_STRING,
  STD_IN_BYTE_ARY_LEN,
  STD_OUT_BYTE_ARY_LEN,
  STD_IN_CHAR_ARY_LEN,
  STD_OUT_CHAR_ARY_LEN,
  STD_IN_CHAR_ARY,
  STD_IN_STRING,
  STD_FLUSH,
  // standard error i/o
  STD_ERR_BOOL,
  STD_ERR_BYTE,
  STD_ERR_CHAR,
  STD_ERR_INT,
  STD_ERR_FLOAT,
  STD_ERR_STRING,
  STD_ERR_CHAR_ARY,
  STD_ERR_BYTE_ARY,
  STD_ERR_FLUSH,
  CRC32_BYTES,
  // compress
  COMPRESS_ZLIB_BYTES,
  UNCOMPRESS_ZLIB_BYTES,
  COMPRESS_GZIP_BYTES,
  UNCOMPRESS_GZIP_BYTES,
  COMPRESS_DEFLATE_BYTES,
  UNCOMPRESS_DEFLATE_BYTES,
  // file open/close
  FILE_OPEN_READ,
  FILE_OPEN_APPEND,
  FILE_OPEN_WRITE,
  FILE_OPEN_READ_WRITE,
  FILE_CLOSE,
  FILE_FLUSH,
  // file-in
  FILE_IN_BYTE,
  FILE_IN_BYTE_ARY,
  FILE_IN_CHAR_ARY,
  FILE_IN_STRING,
  // file-out
  FILE_OUT_BYTE,
  FILE_OUT_BYTE_ARY,
  FILE_OUT_CHAR_ARY,
  FILE_OUT_STRING,
  // file-operations
  FILE_EXISTS,
  FILE_CAN_READ_ONLY,
  FILE_CAN_WRITE_ONLY,
  FILE_CAN_READ_WRITE,
  FILE_IS_OPEN,
  FILE_SIZE,
  FILE_FULL_PATH,
  FILE_TEMP_NAME,
  FILE_SEEK,
  FILE_REWIND,
  FILE_EOF,
  FILE_DELETE,
  FILE_RENAME,
  FILE_COPY,
  // named pipe
  PIPE_OPEN,
  PIPE_CREATE,
  PIPE_IN_BYTE,
  PIPE_OUT_BYTE,
  PIPE_IN_BYTE_ARY,
  PIPE_IN_CHAR_ARY,
  PIPE_OUT_BYTE_ARY,
  PIPE_OUT_CHAR_ARY,
  PIPE_IN_STRING,
  PIPE_OUT_STRING,
  PIPE_CLOSE,
  // directory operations
  DIR_CREATE,
  DIR_SLASH,
  DIR_EXISTS,
  DIR_LIST,
  DIR_DELETE,
  DIR_COPY,
  DIR_GET_CUR,
  DIR_SET_CUR,
  // symbolic link operations
  SYM_LINK_CREATE,
  SYM_LINK_COPY,
  SYM_LINK_LOC,
  SYM_LINK_EXISTS,
  // hard link operations
  HARD_LINK_CREATE,
  // socket operations
  SOCK_TCP_CONNECT,
  SOCK_TCP_IS_CONNECTED,
  SOCK_TCP_CLOSE,
  // TCP socket server operations
  SOCK_TCP_BIND,
  SOCK_TCP_LISTEN,
  SOCK_TCP_ACCEPT,
  SOCK_TCP_SELECT,
  SOCK_IP_ERROR,
  // UDP socket server operations
  SOCK_UDP_CREATE,
  SOCK_UDP_BIND,
  SOCK_UDP_CLOSE,
  SOCK_UDP_IN_BYTE,
  SOCK_UDP_IN_BYTE_ARY,
  SOCK_UDP_IN_CHAR_ARY,
  SOCK_UDP_OUT_BYTE,
  SOCK_UDP_OUT_BYTE_ARY,
  SOCK_UDP_OUT_CHAR_ARY,
  SOCK_UDP_IN_STRING,
  SOCK_UDP_OUT_STRING,
	// secure socket server operations
  SOCK_TCP_SSL_LISTEN,
  SOCK_TCP_SSL_ACCEPT,
  SOCK_TCP_SSL_SELECT,
  SOCK_TCP_SSL_SRV_CERT,
  SOCK_TCP_SSL_ERROR,
  SOCK_TCP_SSL_SRV_CLOSE,
  // socket-in
  SOCK_TCP_IN_BYTE,
  SOCK_TCP_IN_BYTE_ARY,
  SOCK_TCP_IN_CHAR_ARY,
  SOCK_TCP_IN_STRING,
  // socket-out
  SOCK_TCP_OUT_BYTE,
  SOCK_TCP_OUT_BYTE_ARY,
  SOCK_TCP_OUT_CHAR_ARY,
  SOCK_TCP_OUT_STRING,
  SOCK_TCP_HOST_NAME,
  SOCK_TCP_RESOLVE_NAME,
  // secure socket operations
  SOCK_TCP_SSL_CONNECT,
  SOCK_TCP_SSL_ISSUER,
  SOCK_TCP_SSL_SUBJECT,
  SOCK_TCP_SSL_CLOSE,  
  // secure socket-in
  SOCK_TCP_SSL_IN_BYTE,
  SOCK_TCP_SSL_IN_BYTE_ARY,
  SOCK_TCP_SSL_IN_CHAR_ARY,
  SOCK_TCP_SSL_IN_STRING,
  // secure socket-out
  SOCK_TCP_SSL_OUT_BYTE,
  SOCK_TCP_SSL_OUT_BYTE_ARY,
  SOCK_TCP_SSL_OUT_CHAR_ARY,
  SOCK_TCP_SSL_OUT_STRING,
  // DTLS socket operations
  SOCK_DTLS_CONNECT,
  SOCK_DTLS_CLOSE,
  SOCK_DTLS_ISSUER,
  SOCK_DTLS_SUBJECT,
  SOCK_DTLS_SELECT,
  SOCK_DTLS_ERROR,
  // DTLS socket-in
  SOCK_DTLS_IN_BYTE,
  SOCK_DTLS_IN_BYTE_ARY,
  SOCK_DTLS_IN_CHAR_ARY,
  SOCK_DTLS_IN_STRING,
  // DTLS socket-out
  SOCK_DTLS_OUT_BYTE,
  SOCK_DTLS_OUT_BYTE_ARY,
  SOCK_DTLS_OUT_CHAR_ARY,
  SOCK_DTLS_OUT_STRING,
  // DTLS server operations
  SOCK_DTLS_LISTEN,
  SOCK_DTLS_ACCEPT,
  SOCK_DTLS_SRV_CERT,
  SOCK_DTLS_SRV_CLOSE,
  // TCP socket options
  SOCK_TCP_SET_KEEPALIVE,
  SOCK_TCP_SET_NODELAY,
  SOCK_TCP_SET_RECV_TIMEOUT,
  SOCK_TCP_SET_SEND_TIMEOUT,
  SOCK_TCP_SET_CONN_TIMEOUT,
  SOCK_TCP_SET_RCVBUF,
  SOCK_TCP_SET_SNDBUF,
  // SSL socket options
  SOCK_TCP_SSL_SET_KEEPALIVE,
  SOCK_TCP_SSL_SET_NODELAY,
  SOCK_TCP_SSL_SET_RECV_TIMEOUT,
  SOCK_TCP_SSL_SET_SEND_TIMEOUT,
  SOCK_TCP_SSL_SET_RCVBUF,
  SOCK_TCP_SSL_SET_SNDBUF,
  SOCK_TCP_SSL_SET_MIN_TLS,
  SOCK_TCP_SSL_SET_VERIFY_PEER,
  SOCK_TCP_SSL_GET_FINGERPRINT,
  // HTTP/2
  HTTP2_CONNECT,
  HTTP2_REQUEST,
  HTTP2_REQUEST_HDRS,
  HTTP2_CLOSE,
  // HTTP/3
  HTTP3_CONNECT,
  HTTP3_REQUEST,
  HTTP3_REQUEST_HDRS,
  HTTP3_CLOSE,
  FLOAT_TO_STR_PREC,
  FILE_IN_LINE,
  COND_NEW,
  COND_WAIT,
  COND_SIGNAL,
  RUNTIME_GET_ERROR,
  RUNTIME_GET_ERROR_KIND,
  RUNTIME_CLEAR_ERROR,
  RUNTIME_RAISE,
  RUNTIME_GET_LAST_ERROR,
  ARY_COPY,
  ARY_FILL_INT,
  ARY_FILL_FLOAT,
  FLOAT_TO_STR_SHORT,
  DESERL_BOOL_ARY,
  ARY_TO_BYTES,
  BYTES_TO_ARY,
  COMPRESS_ZLIB_LEVEL,
  FILE_CREATE_NEW,
  PROCESS_ID,
  PROCESS_ALIVE,
  UNCOMPRESS_DEFLATE_LIMIT,
  UNCOMPRESS_GZIP_LIMIT,
  SOCK_TCP_BIND_ADDR,
  SOCK_TCP_SSL_LISTEN_ADDR,
  SOCK_DTLS_LISTEN_ADDR,
  THREAD_CURRENT_ID,
  THREAD_IS_ALIVE,
  GC_TEST_ADDRESS,
  UNCOMPRESS_ZLIB_TRY,
  SOCK_TCP_SET_DEADLINE,
  SOCK_TCP_SHUTDOWN_SEND,
  STRING_EQUALS,
  STRING_COMPARE,
  // serialization
  SERL_CHAR,
  SERL_INT,
  SERL_FLOAT,
  SERL_OBJ_INST,
  SERL_BYTE_ARY,
  SERL_CHAR_ARY,
  SERL_INT_ARY,
  SERL_OBJ_ARY,
  SERL_FLOAT_ARY,
  DESERL_INT,
  DESERL_CHAR,
  DESERL_FLOAT,
  DESERL_OBJ_INST,
  DESERL_BYTE_ARY,
  DESERL_CHAR_ARY,
  DESERL_INT_ARY,
  DESERL_OBJ_ARY,
  DESERL_FLOAT_ARY,
  // shared library support
  EXT_LIB_LOAD,
  EXT_LIB_UNLOAD,
  EXT_LIB_FUNC_CALL,
  // thread management
  ASYNC_MTHD_CALL,
  THREAD_MUTEX,
  THREAD_SLEEP,
  THREAD_JOIN,
  // strings
  BYTES_TO_UNICODE,
  UNICODE_TO_BYTES,
  // time
  SYS_TIME,
  GMT_TIME,
  FILE_CREATE_TIME,
  FILE_MODIFIED_TIME,
  FILE_ACCESSED_TIME,
  FILE_ACCOUNT_OWNER,
  FILE_GROUP_OWNER,
  DATE_TIME_SET_1,
  DATE_TIME_SET_2,
  DATE_TIME_ADD_YEARS,
  DATE_TIME_ADD_DAYS,
  DATE_TIME_ADD_HOURS,
  DATE_TIME_ADD_MINS,
  DATE_TIME_ADD_SECS,
  DATE_TO_UNIX_TIME,
  DATE_FROM_UNIX_GMT_TIME,
  DATE_FROM_UNIX_LOCAL_TIME,
  TIMER_START,
  TIMER_END,
  TIMER_ELAPSED,
  // platform
  GET_PLTFRM,
  GET_UUID,
  GET_VERSION,
  GET_SYS_PROP,
  SET_SYS_PROP,
  GET_SYS_ENV,
  SET_SYS_ENV,
  ASSERT_TRUE,
  SYS_CMD,
  SYS_CMD_OUT,
  SET_SIGNAL,
  RAISE_SIGNAL,
  EXIT
#endif
};

/****************************
 * Token class
 ****************************/
class Token {
 private:
  ScannerTokenType token_type;
  int line_nbr;
  int line_pos;
  std::wstring filename;
  std::wstring ident;
  // '?->' scans as TOKEN_ASSESSOR carrying this flag rather than as its own
  // token type, so the parser's many Match(TOKEN_ASSESSOR) sites keep working
  // unchanged and only the place that builds the call consults it.
  bool nil_safe = false;
  // Why the scanner rejected this token (TOKEN_UNKNOWN, or a string it could not
  // read), and where, when that is not the token's own position. Empty for a
  // token that scanned cleanly. The parser reports it in place of a generic
  // "unexpected token", so the cause is not lost between the two.
  std::wstring error_msg;
  int error_line = 0;
  int error_pos = 0;
  // For a string literal: the line and column of the first character of its text, the one
  // after the opening quote. The token's own position is on the line the string ENDS on,
  // which says nothing of where a multi-line string began; an interpolation inside it is
  // located from here. 0 for every other token.
  int text_line = 0;
  int text_pos = 0;
  // index of the Scanner's tool doc comment that directly precedes this token, -1 for none (nearly always)
  int doc_id = -1;

  union {
    INT64_VALUE int64_lit;
    FLOAT_VALUE double_lit;
    wchar_t char_lit;
    char byte_lit;
  } kind;

 public:
   // every field starts defined: a token is reused from a look-ahead slot and a
   // path that forgot one field used to read what the allocator left there
   Token() : token_type(TOKEN_UNKNOWN), line_nbr(0), line_pos(0) {
     kind.int64_lit = 0;
   }

  inline void Copy(Token* token) {
    line_nbr = token->line_nbr;
    line_pos = token->line_pos;
    kind.char_lit = token->kind.char_lit;
    kind.int64_lit = token->kind.int64_lit;
    kind.double_lit = token->kind.double_lit;
    ident = token->ident;
    token_type = token->token_type;
    filename = token->filename;
    nil_safe = token->nil_safe;
    error_msg = token->error_msg;
    error_line = token->error_line;
    error_pos = token->error_pos;
    text_line = token->text_line;
    text_pos = token->text_pos;
    doc_id = token->doc_id;
  }

  inline void SetDocId(int id) {
    doc_id = id;
  }

  inline int GetDocId() const {
    return doc_id;
  }

  inline void SetError(const std::wstring& msg, int line = 0, int pos = 0) {
    error_msg = msg;
    error_line = line;
    error_pos = pos;
  }

  inline const std::wstring& GetError() {
    return error_msg;
  }

  inline void SetTextStart(int line, int pos) {
    text_line = line;
    text_pos = pos;
  }

  inline int GetTextLine() const {
    return text_line;
  }

  inline int GetTextPosition() const {
    return text_pos;
  }

  inline int GetErrorLine() {
    return error_line > 0 ? error_line : line_nbr;
  }

  inline int GetErrorPos() {
    return error_line > 0 ? error_pos : line_pos;
  }

  inline bool IsNilSafe() {
    return nil_safe;
  }

  inline void SetNilSafe(bool n) {
    nil_safe = n;
  }

  inline std::wstring GetFileName() {
    return filename;
  }

  inline void SetFileName(std::wstring f) {
    filename = f;
  }

  inline int GetLineNumber() {
    return line_nbr;
  }

  inline int GetLinePosition() {
    return line_pos;
  }

  inline void SetLineNbr(int l) {
    line_nbr = l;
  }

  inline void SetLinePos(int p) {
    line_pos = p;
  }

  inline void  SetInt64Lit(INT64_VALUE i) {
    kind.int64_lit = i;
  }

  inline void SetFloatLit(FLOAT_VALUE d) {
    kind.double_lit = d;
  }

  inline void SetByteLit(char b) {
    kind.byte_lit = b;
  }

  inline void SetCharLit(wchar_t c) {
    kind.char_lit = c;
  }

  inline void SetIdentifier(std::wstring i) {
    ident = i;
  }

  inline INT64_VALUE GetInt64Lit() {
    return kind.int64_lit;
  }

  inline FLOAT_VALUE GetFloatLit() {
    return kind.double_lit;
  }

  inline char GetByteLit() {
    return kind.byte_lit;
  }

  inline wchar_t GetCharLit() {
    return kind.char_lit;
  }

  inline std::wstring GetIdentifier() {
    return ident;
  }

  inline ScannerTokenType GetType() {
    return token_type;
  }

  inline void SetType(ScannerTokenType t) {
    token_type = t;
    // Tokens are reused as the scanner advances, so clear the nil-safe flag
    // here; the '?->' case sets it immediately after calling SetType.
    nil_safe = false;
    // likewise a reason belongs to the token it was raised for, not the next
    error_msg.clear();
    error_line = 0;
    error_pos = 0;
  }
};

/**********************************
 * Token scanner with k lookahead
 * tokens
 **********************************/
// A '#~ ... ~#' comment that has a line starting with '@tool' and sits directly before a token: the text
// between the markers, and where the comment starts. Every other comment is still discarded.
struct ToolDoc {
  size_t offset;
  std::wstring text;
  int line;
  int pos;
};

class Scanner {
 private:
  // syntax
  bool alt_syntax;
  // input file name
  std::wstring filename;
  // input buffer
  wchar_t* buffer;
  // buffer size
  size_t buffer_size;
  // input buffer position
  size_t buffer_pos;
  bool is_first_token;
  // start marker position
  size_t start_pos;
  // end marker position
  size_t end_pos;
  // input characters
  wchar_t cur_char, nxt_char, nxt_nxt_char;
  // map of reserved identifiers
  // Hashed, keyed by the word: the keyword table is consulted for every
  // identifier in the source, and CheckIdentifier now treats it as the one
  // source of truth.
  std::unordered_map<std::wstring, ScannerTokenType> ident_map;
  // array of tokens for lookahead
  Token* tokens[LOOK_AHEAD];
  // line number
  int line_nbr;
  size_t line_pos;
  // where the token being scanned starts (1-based), for errors that belong at its first character
  int tok_line = 1;
  int tok_pos = 1;
  
  // marks a token the scanner cannot read, saying why (and where, if not at the token)
  void Reject(int index, const std::wstring& msg, int line = 0, int pos = 0);
  // the text of the number being scanned, from its first character to the current one
  std::wstring NumberText();
  // how a character is shown in a message: 'x' for a printable one, U+XXXX otherwise
  static std::wstring DescribeChar(wchar_t c);
  // parsers a character string
  void CheckString(int index, bool is_lit, bool is_valid);
  // parse an integer
  void ParseInteger(int index, int base = 10);
  // parse a double
  void ParseDouble(int index);
  // true if a float literal's mantissa has a nonzero digit
  static bool HasNonZeroMantissa(const std::wstring& ident);
  // parsers an Unicode character
  void ParseUnicodeChar(int index);
  // read input file into memory
  void ReadFile();
  // ignore white space
  void Whitespace();
  // ignore comments
  void Comments();
  // the tool doc comments seen so far (see ToolDoc), in source order
  std::vector<ToolDoc> tool_docs;
  // the tool doc comment that Comments() left directly before the next token, or -1
  int pending_doc = -1;
  // records the comment [start, end) of a '#~' comment when it holds an '@tool' line
  void NoteToolDoc(size_t start, size_t end, int line, int pos);
  // next character
  void NextChar();
  // load reserved keywords
  void LoadKeywords();
  // parses a new token
  void ParseToken(int index);
  // check identifier
  void CheckIdentifier(int index);
  // Everything ParseToken() changes: the read position, the start/end marks,
  // the three current characters, the line/column counters and the token it
  // fills (the last lookahead slot, when peeking). Keyword lookups do not
  // modify ident_map, and alt_syntax, filename and the buffer are read-only.
  struct PeekState {
    size_t buffer_pos;
    size_t start_pos;
    size_t end_pos;
    wchar_t cur_char;
    wchar_t nxt_char;
    wchar_t nxt_nxt_char;
    int line_nbr;
    size_t line_pos;
    Token token;
  };
  void SavePeekState(PeekState& state);
  void RestorePeekState(PeekState& state);

 public:
  // default constructor
  Scanner(std::wstring f, bool a, const std::wstring c = L"");
  // default destructor
  ~Scanner();

  // next token
  void NextToken();

  // token accessor
  Token* GetToken(int index = 0);

  // the tool doc comment with this id (Token::GetDocId), or null
  const ToolDoc* GetToolDoc(int id) const {
    return id >= 0 && (size_t)id < tool_docs.size() ? &tool_docs[id] : nullptr;
  }

  // token type at any lookahead distance, including past the fixed buffer
  ScannerTokenType PeekType(int index);

  // with tokens[index - 1] an open parenthesis, the type of the token after its
  // matching closing parenthesis (TOKEN_END_OF_STREAM if there is none); one
  // pass, however long the list
  ScannerTokenType PeekAfterParens(int index);

  // whether, from tokens[index] on, a '{' is met before the statement ends (a ';', a ','
  // or a closing ')', ']' or '}' of something opened earlier, or a value followed with no
  // operator between them by a name, a literal or a reserved word, which starts the next
  // statement where the ';' was left out); what parentheses and brackets opened on the way
  // hold is skipped
  bool PeekBlockAhead(int index);

  // whether a string literal's token opens on 'line' (a string over several lines has its
  // token on its last line)
  bool StringOpensOnLine(Token* token, int line);

  // gets the file name
  std::wstring GetFileName() {
    return filename;
  }

  // The text of a 1-based source line, without its line ending; empty past the end.
  std::wstring GetSourceLine(int line) const;

  // That line with a caret under a 1-based column, laid out as an indented detail
  // of a message (two indented lines: the text, then the caret); empty when the
  // line is not known.
  std::wstring Excerpt(int line, int pos) const;

  // The source before a 1-based (line, column): the text a second scanner is given to
  // read one piece of this source in place, with StartAt (an 'agent' declaration's
  // parameters and expressions, docs/design/AGENT_SYNTAX.md).
  std::wstring GetSourceBefore(int line, int pos) const;

  // Before the first token is read: start at a 1-based (line, column) of the text
  // instead of its beginning, so every token keeps the place it has in the source.
  void StartAt(int line, int pos);

  // Before the first token is read: the text is a piece cut out of a source (the expression
  // of a string interpolation), and its first character stands at this 1-based (line, column)
  // there. Tokens are then placed where they are in that source rather than on line 1 of the
  // piece. Columns on later lines of the piece are the piece's own, which are the source's
  // when the piece was cut after a line break.
  void PlaceAt(int line, int pos);

  // whether the source file was read, and how many characters it holds
  bool HasSource() const { return buffer != nullptr; }
  size_t SourceSize() const { return buffer ? buffer_size : 0; }

  // How a token reads in a message ("identifier 'x'", "';'", "keyword 'class'", "end of
  // file"); empty when there is nothing useful to say, so the caller adds nothing.
  std::wstring DescribeToken(Token* token) const;

  // The '{' that were opened and never closed: one pass over the source that skips
  // comments, strings and character literals. A '}' closes the nearest open '{'
  // that sits at the same indentation, so a missing brace is blamed on the block
  // that lost it rather than on the outermost one. The most likely culprit comes
  // first; the rest follow in source order. Used when the parser runs into the end
  // of the file, so the message can name the opener.
  struct OpenBrace {
    int line;
    int pos;
  };
  std::vector<OpenBrace> FindUnclosedBraces() const;

  // A string literal that closed on a later line than it opened on. A missing closing
  // quote often reads this way (the string runs on to the next quote in the file), and
  // the errors that follow are then reported where the string ends, not where it should.
  struct MultiLineString {
    int line;
    int pos;
    int end_line;
  };
  std::vector<MultiLineString> multiline_strings;
  // tokens rejected so far: the first few get a source excerpt, a flood of them does not
  int reject_count = 0;
  // NUL bytes in the source were replaced by U+2400 so the scanner, which reads NUL
  // as the end of the file, does not stop at them without a word
  bool nul_replaced = false;
  // the multi-line string that ends on 'line', or null
  const MultiLineString* FindMultiLineStringEndingOn(int line) const {
    for(size_t i = 0; i < multiline_strings.size(); ++i) {
      if(multiline_strings[i].end_line == line) {
        return &multiline_strings[i];
      }
    }
    return nullptr;
  }

  // The first string that opens on a line above 'before_line' and is not closed on
  // that line, as 1-based (line, column). Strings do not normally span lines, so
  // this is where an unterminated string most likely began.
  bool FindUnpairedQuote(int before_line, int& line, int& pos) const;
};
