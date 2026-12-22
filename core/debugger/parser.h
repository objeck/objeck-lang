/***************************************************************************
 * Debugger parser.
 *
 * Copyright (c) 2010-2013 Randy Hollines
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

#include "scanner.h"
#include "tree.h"

using namespace frontend;

#define SECOND_INDEX 1
#define THIRD_INDEX 2

/****************************
 * Parsers source files.
 ****************************/
class Parser {
  Scanner* scanner = nullptr;
  std::map<enum TokenType, std::wstring> error_msgs;
  std::vector<std::wstring> errors;
  // a quiet parser keeps its errors for GetErrors() instead of printing them
  bool quiet;
  // the size of the expression so far, against the limits of TooLarge
  static const int MAX_EXPRESSION_DEPTH = 600;
  static const int MAX_EXPRESSION_TERMS = 2000;
  int terms = 0;
  bool too_large = false;

  inline void NextToken() {
    scanner->NextToken();
  }

  inline bool Match(enum TokenType type, int index = 0) {
    return scanner->GetToken(index)->GetType() == type;
  }

  inline enum TokenType GetToken(int index = 0) {
    return scanner->GetToken(index)->GetType();
  }

  void Show(const std::wstring &msg, int depth) {
    for(int i = 0; i < depth; i++) {
      std::wcout << L"  ";
    }
    std::wcout << msg << std::endl;
  }

  inline std::wstring ToString(int v) {
    std::wostringstream str;
    str << v;
    return str.str();
  }

  // error processing
  void LoadErrorCodes();
  void ProcessError(const enum TokenType type);
  void ProcessError(const std::wstring &msg);
  int ReadLineNumber(const int64_t value);
  bool CheckErrors();

  // parsing operations
  Command* ParseLine(const std::wstring& file_name);
  Command* ParseStatement(int depth);
  Command* ParseLoad(CommandType type, int depth);
  Command* ParseList(int depth);
  Command* ParseBreakDelete(CommandType cmd_type, int depth);
  Command* ParsePrint(int depth);
  Command* ParseInfo(int depth);
  Command* ParseFrame(int depth);
  Command* ParseSet(int depth);
  Command* ParseNumCommand(CommandType type, int depth);
  Command* ParseUntil(int depth);
  Command* ParseWatch(int depth);
  Command* ParseUnwatch(int depth);
  bool TooLarge(int depth);
  ExpressionList* ParseIndices(int depth);
  Expression* ParseExpression(int depth);
  Expression* ParseLogic(int depth);
  Expression* ParseMathLogic(int depth);
  Expression* ParseTerm(int depth);
  Expression* ParseFactor(int depth);
  Expression* ParseSimpleExpression(int depth);
  Expression* ParseBadNumericLiteral(bool negate);
  Reference* ParseReference(int depth);
  Reference* ParseReference(const std::wstring &ident, int depth);
  void ParseReference(Reference* reference, int depth);

 public:
  Parser(bool q = false) : quiet(q) {
    LoadErrorCodes();
  }

  ~Parser() {
  }

  Command* Parse(const std::wstring &line);

  const std::vector<std::wstring>& GetErrors() const {
    return errors;
  }
};
