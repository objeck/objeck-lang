/***************************************************************************
 * Debugger scanner.
 *
 * Copyright (c) 2010-2013 Randy Hollines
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

#include "../vm/common.h"
#include <unordered_map>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include "../shared/sys.h"

// The character of a \u or \x escape: false unless 'digits' is exactly 'width' hex digits
inline bool HexValue(const std::wstring &digits, size_t width, wchar_t &value) {
  if(digits.size() != width || digits.find_first_not_of(L"0123456789abcdefABCDEF") != std::wstring::npos) {
    return false;
  }

  value = (wchar_t)std::wcstol(digits.c_str(), nullptr, 16);
  return true;
}

// comment
#define COMMENT '#'
#define EXTENDED_COMMENT '~'

// look ahead value
#define LOOK_AHEAD 3
// white space
#define WHITE_SPACE (cur_char == ' ' || cur_char == '\t' || cur_char == '\r' || cur_char == '\n')

/****************************
 * Token types
 ****************************/
enum TokenType {
  // misc
  TOKEN_END_OF_STREAM = -1000,
  TOKEN_NO_INPUT,
  TOKEN_UNKNOWN,
  // symbols
  TOKEN_PERIOD,
  TOKEN_COLON,
  TOKEN_SEMI_COLON,
  TOKEN_COMMA,
  TOKEN_ASSIGN,
  TOKEN_OPEN_BRACE,
  TOKEN_CLOSED_BRACE,
  TOKEN_OPEN_PAREN,
  TOKEN_CLOSED_PAREN,
  TOKEN_OPEN_BRACKET,
  TOKEN_CLOSED_BRACKET,
  TOKEN_ASSESSOR,
  TOKEN_AND,
  TOKEN_OR,
  TOKEN_EQL,
  TOKEN_NEQL,
  TOKEN_LES,
  TOKEN_GTR,
  TOKEN_GEQL,
  TOKEN_LEQL,
  TOKEN_ADD,
  TOKEN_SUB,
  TOKEN_MUL,
  TOKEN_DIV,
  TOKEN_MOD,
  // literals
  TOKEN_IDENT,
  TOKEN_INT_LIT,
  TOKEN_FLOAT_LIT,
  TOKEN_CHAR_LIT,
  TOKEN_CHAR_STRING_LIT,
  // a number outside its type's range, as the compiler's scanner marks one
  TOKEN_BAD_INT_LIT,
  // a multi-digit integer literal with a leading zero ('010'), as the
  // compiler's scanner marks one
  TOKEN_LEADING_ZERO_INT_LIT,
  TOKEN_BAD_FLOAT_LIT,
  // reserved words
  TOKEN_RUN_ID,
  TOKEN_CLEAR_ID,
  TOKEN_DELETE_ID,
  TOKEN_EXE_ID,
  TOKEN_QUIT_ID,
  TOKEN_BREAK_ID,
  TOKEN_BREAKS_ID,
  TOKEN_PRINT_ID,
  TOKEN_MEMORY_ID,
  TOKEN_INFO_ID,
  TOKEN_FRAME_ID,
  TOKEN_CONT_ID,
  TOKEN_NEXT_ID,
  TOKEN_NEXT_LINE_ID,
  TOKEN_OUT_ID,
  TOKEN_STACK_ID,
  TOKEN_SELF_ID,
  TOKEN_LIST_ID,
  TOKEN_CLASS_ID,
  TOKEN_METHOD_ID,
  TOKEN_SRC_ID,
  TOKEN_ARGS_ID,
  TOKEN_HELP_ID,
  TOKEN_IF_ID,
  TOKEN_TRUE_ID,
  TOKEN_FALSE_ID,
  TOKEN_NIL_ID,
  TOKEN_THREADS_ID,
  TOKEN_UP_ID,
  TOKEN_DOWN_ID,
  TOKEN_LOCALS_ID,
  TOKEN_SET_ID,
  TOKEN_TBREAK_ID,
  TOKEN_ENABLE_ID,
  TOKEN_DISABLE_ID,
  TOKEN_IGNORE_ID,
  TOKEN_UNTIL_ID,
  TOKEN_WATCH_ID,
  TOKEN_WATCHES_ID,
  TOKEN_UNWATCH_ID,
};

/****************************
 * Token class
 ****************************/
class Token {
 private:
  enum TokenType token_type;
  std::wstring ident;

  // 64-bit: an Objeck Int is 64-bit, and INT_VALUE is int32_t
  INT64_VALUE int_lit;
  FLOAT_VALUE double_lit;
  wchar_t char_lit;
  char byte_lit;

 public:

  inline void Copy(Token* token) {
    char_lit = token->GetCharLit();
    int_lit = token->GetIntLit();
    double_lit = token->GetFloatLit();
    ident = token->GetIdentifier();
    token_type = token->GetType();
  }

  inline void  SetIntLit(INT64_VALUE i) {
    int_lit = i;
  }

  inline void SetFloatLit(FLOAT_VALUE d) {
    double_lit = d;
  }

  inline void SetByteLit(char b) {
    byte_lit = b;
  }

  inline void SetCharLit(wchar_t c) {
    char_lit = c;
  }

  inline void SetIdentifier(std::wstring i) {
    ident = i;
  }

  inline INT64_VALUE GetIntLit() {
    return int_lit;
  }

  inline FLOAT_VALUE GetFloatLit() {
    return double_lit;
  }

  inline char GetByteLit() {
    return byte_lit;
  }

  inline wchar_t GetCharLit() {
    return char_lit;
  }

  inline const std::wstring GetIdentifier() {
    return ident;
  }

  inline enum TokenType GetType() {
    return token_type;
  }

  inline void SetType(enum TokenType t) {
    token_type = t;
  }
};

/**********************************
 * Token scanner with k lookahead
 * tokens
 **********************************/
class Scanner {
 private:
  // input buffer
  wchar_t* buffer;
  // buffer size
  std::streamoff buffer_size;
  // input buffer position
  int buffer_pos;
  // start marker position
  int start_pos;
  // end marker position
  int end_pos;
  // input characters
  wchar_t cur_char, nxt_char, nxt_nxt_char;
  // map of reserved identifiers
  std::unordered_map<std::wstring, enum TokenType> ident_map;
  // array of tokens for lookahead
  Token* tokens[LOOK_AHEAD];

  // warning message
  void ProcessWarning() {
    std::wcout << L"Parse warning: Unknown token: '" << cur_char << L"'" << std::endl;
  }

  // parsers a character std::wstring
  inline void CheckString(int index) {
    // copy std::wstring
    const int length = end_pos - start_pos;
    std::wstring char_string(buffer + start_pos, length);
    // set std::wstring
    tokens[index]->SetType(TOKEN_CHAR_STRING_LIT);
    tokens[index]->SetIdentifier(char_string);
  }

  // parse an integer
  inline void ParseInteger(int index, int base = 10) {
    // copy std::wstring
    int length = end_pos - start_pos;
    std::wstring ident(buffer + start_pos, length);

    // A decimal literal with a leading zero ('010', '09') is an error, as in
    // the compiler. It was read as octal: 'p 010' printed 8, and 'p 09'
    // printed 0, since the scan stopped at the '9' and nothing checked.
    if(base == 10 && ident.size() > 1 && ident[0] == L'0') {
      tokens[index]->SetType(TOKEN_LEADING_ZERO_INT_LIT);
      tokens[index]->SetIdentifier(ident);
      tokens[index]->SetIntLit(0);
      return;
    }

    // '0b' and '0o' prefixes: the digits follow them
    const bool is_prefixed = base == 2 || base == 8;
    const wchar_t* digits = is_prefixed ? ident.c_str() + 2 : ident.c_str();

    // set token. wcstoll: 'long' is 32-bit on Windows, so 0x100000000 and
    // any ten-digit literal came back clamped. Hex, octal and binary are
    // bit-pattern notation and read unsigned, as the compiler reads them:
    // 0xFFFFFFFFFFFFFFFF is -1, not a saturated maximum.
    wchar_t* end = nullptr;
    errno = 0;
    if(base == 16 || is_prefixed) {
      tokens[index]->SetIntLit((INT64_VALUE)wcstoull(digits, &end, base));
    }
    else {
      tokens[index]->SetIntLit(wcstoll(digits, &end, base));
    }

    // a digit outside the base ('0o8', '0b2'), or a bare prefix
    if(end == digits || (end && *end)) {
      tokens[index]->SetType(TOKEN_UNKNOWN);
      return;
    }

    // A literal past Int's range saturated silently. It is an error, as in
    // the compiler, except that 9223372036854775808 (2^63) is Int's minimum
    // once negated: the value INT64_MIN marks it for the parser.
    if(errno == ERANGE) {
      tokens[index]->SetType(TOKEN_BAD_INT_LIT);
      tokens[index]->SetIdentifier(ident);
      INT64_VALUE magnitude_marker = 0;
      if(base == 10) {
        errno = 0;
        wchar_t* unsigned_end = nullptr;
        const unsigned long long magnitude = wcstoull(ident.c_str(), &unsigned_end, base);
        if(errno != ERANGE && magnitude == 0x8000000000000000ULL) {
          magnitude_marker = INT64_MIN;
        }
      }
      tokens[index]->SetIntLit(magnitude_marker);
    }
    else {
      tokens[index]->SetType(TOKEN_INT_LIT);
    }
  }

  // parse a double
  inline void ParseDouble(int index) {
    // copy std::wstring
    const int length = end_pos - start_pos;
    std::wstring wident(buffer + start_pos, length);
    // set token
    wchar_t* end = nullptr;
    const double value = wcstod(wident.c_str(), &end);
    tokens[index]->SetFloatLit(value);

    // A literal past the double range (1.0e999) or a nonzero one below it
    // (1.0e-999) is an error, as in the compiler. The value decides, not
    // errno: C libraries differ on whether a subnormal result sets ERANGE,
    // and a subnormal is a valid double.
    bool nonzero_mantissa = false;
    for(const wchar_t c : wident) {
      if(c == L'e' || c == L'E') {
        break;
      }
      if(c >= L'1' && c <= L'9') {
        nonzero_mantissa = true;
        break;
      }
    }

    if(std::isinf(value) || (value == 0.0 && nonzero_mantissa)) {
      tokens[index]->SetType(TOKEN_BAD_FLOAT_LIT);
      tokens[index]->SetIdentifier(wident);
    }
    else {
      tokens[index]->SetType(TOKEN_FLOAT_LIT);
    }
  }

  // parsers an unicode character
  inline void ParseUnicodeChar(int index) {
    // copy std::wstring
    const int length = end_pos - start_pos;
    std::wstring ident(buffer + start_pos, length);
    // exactly four digits after \u and two after \x, as in the compiler
    wchar_t value;
    if(HexValue(ident, buffer[start_pos - 1] == L'u' ? 4 : 2, value)) {
      tokens[index]->SetType(TOKEN_CHAR_LIT);
      tokens[index]->SetCharLit(value);
    }
    else {
      tokens[index]->SetType(TOKEN_UNKNOWN);
    }
  }

  // reads a line as input
  void ReadLine(const std::wstring &line);
  // ignore white space
  void Whitespace();
  // next character
  void NextChar();
  // load reserved keywords
  void LoadKeywords();
  // parses a new token
  void ParseToken(int index);
  // check identifier
  void CheckIdentifier(int index);

 public:
  // default constructor
  Scanner(const std::wstring &line);
  // default destructor
  ~Scanner();

  // next token
  void NextToken();

  // token accessor
  Token* GetToken(int index = 0);
};
