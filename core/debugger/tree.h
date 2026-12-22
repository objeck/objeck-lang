/***************************************************************************
* Debugger parse tree.
*
* Copyright (c) 2010-2013 Randy Hollines
* All rights reserved.
*
* Redistribution and uses in source and binary forms, with or without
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
#include "scanner.h"

#ifdef _WIN32
#undef HELP_COMMAND
#endif

namespace frontend {
  class TreeFactory;
  class Reference;
  class ExpressionList;

  /****************************
  * ParseNode base class
  ****************************/
  class ParseNode {
    bool is_error;

  public:
    ParseNode() {
      is_error = false;
    }

    virtual ~ParseNode() {
    }

    void SetError() {
      is_error = false;
    }

    bool IsError() {
      return is_error;
    }
  };

  /****************************
  * ExpressionType enum
  ****************************/
  enum ExpressionType {
    REF_EXPR = -100,
    NIL_LIT_EXPR,
    CHAR_LIT_EXPR,
    INT_LIT_EXPR,
    FLOAT_LIT_EXPR,
    BOOLEAN_LIT_EXPR,
    AND_EXPR,
    OR_EXPR,
    EQL_EXPR,
    NEQL_EXPR,
    LES_EXPR,
    GTR_EQL_EXPR,
    LES_EQL_EXPR,
    GTR_EXPR,
    ADD_EXPR,
    SUB_EXPR,
    MUL_EXPR,
    DIV_EXPR,
    MOD_EXPR,
    CHAR_STR_EXPR,
  };

  /****************************
  * Expression base class
  ****************************/
  class Expression : public ParseNode {
    friend class TreeFactory;
    bool is_float_eval;
    size_t int_value;
    size_t int_value2;
    double float_value;

  protected:
    Expression() : ParseNode() {
      int_value = 0;
      float_value = 0.0;
      is_float_eval = false;
    }

    virtual ~Expression() {
    }

  public:
    bool GetFloatEval() {
      return is_float_eval;
    }

    void SetIntValue(size_t i) {
      int_value = i;
    }

    size_t GetIntValue() {
      return int_value;
    }

    void SetIntValue2(size_t i) {
      int_value2 = i;
    }

    void SetFloatValue(double f) {
      float_value = f;
      is_float_eval = true;
    }

    double GetFloatValue() {
      return float_value;
    }

    virtual ExpressionType GetExpressionType() = 0;
  };

  /****************************
  * ExpressionList class
  ****************************/
  class ExpressionList {
    friend class TreeFactory;
    std::vector<Expression*> expressions;

    ExpressionList() {
    }

    ~ExpressionList() {
    }

  public:
    std::vector<Expression*> GetExpressions() {
      return expressions;
    }

    void AddExpression(Expression* e) {
      expressions.push_back(e);
    }
  };

  /****************************
  * CommandType enum
  ****************************/
  enum CommandType {
    EXE_COMMAND = -200,
    SRC_COMMAND,
    ARGS_COMMAND,
    QUIT_COMMAND,
    BREAK_COMMAND,
    BREAKS_COMMAND,
    PRINT_COMMAND,
    MEMORY_COMMAND,
    INFO_COMMAND,
    FRAME_COMMAND,
    RUN_COMMAND,
    CLEAR_COMMAND,
    DELETE_COMMAND,
    DELETE_ID_COMMAND,
    THREADS_COMMAND,
    STEP_IN_COMMAND,
    NEXT_LINE_COMMAND,
    CONT_COMMAND,
    LIST_COMMAND,
    STEP_OUT_COMMAND,
    STACK_COMMAND,
    HELP_COMMAND,
    LOCALS_COMMAND,
    SET_COMMAND,
    UP_COMMAND,
    DOWN_COMMAND,
    TBREAK_COMMAND,
    ENABLE_COMMAND,
    DISABLE_COMMAND,
    IGNORE_COMMAND,
    UNTIL_COMMAND,
    WATCH_COMMAND,
    WATCHES_COMMAND,
    UNWATCH_COMMAND,
  };

  /****************************
  * Command base class
  ****************************/
  class Command : public ParseNode {
    friend class TreeFactory;

  public:
    Command() : ParseNode() {
    }

    ~Command() {
    }

    virtual CommandType GetCommandType() = 0;
  };

  /****************************
  * BasicCommand class
  ****************************/
  class BasicCommand : public Command {
    CommandType type;

  public:
    BasicCommand(CommandType t) {
      type = t;
    }

    ~BasicCommand() {
    }

    CommandType GetCommandType() {
      return type;
    }
  };

  /****************************
  * Load class
  ****************************/
  class Load : public BasicCommand {
    std::wstring file_name;

  public:
    Load(CommandType t, const std::wstring &fn) : BasicCommand(t) {
      file_name = fn;
    }

    ~Load() {
    }

    const std::wstring& GetFileName() {
      return file_name;
    }
  };

  /****************************
  * FilePostion class
  ****************************/
  class FilePostion : public BasicCommand {
    std::wstring file_name;
    int line_num;
    Expression* condition;
    std::wstring mthd_name;

  public:
    FilePostion(CommandType t, const std::wstring &fn, int ln, Expression* cond = nullptr, const std::wstring &mn = L"") : BasicCommand(t) {
      file_name = fn;
      line_num = ln;
      condition = cond;
      mthd_name = mn;
    }

    ~FilePostion() {
    }

    const std::wstring& GetFileName() {
      return file_name;
    }

    int GetLineNumber() {
      return line_num;
    }

    Expression* GetCondition() {
      return condition;
    }

    // non-empty when the breakpoint targets a class/method rather than file:line
    const std::wstring& GetMethodName() {
      return mthd_name;
    }
  };

  /****************************
  * Info class
  ****************************/
  class Info : public Command {
    std::wstring cls_name;
    std::wstring mthd_name;

  public:
    Info(const std::wstring &c, const std::wstring &m) {
      cls_name = c;
      mthd_name = m;
    }

    ~Info() {
    }

    const std::wstring& GetClassName() {
      return cls_name;
    }

    const std::wstring& GetMethodName() {
      return mthd_name;
    }

    CommandType GetCommandType() {
      return INFO_COMMAND;
    }
  };

  /****************************
  * Print class
  ****************************/
  class Print : public Command {
    Expression* expression;

  public:
    Print(Expression *e) {
      expression = e;
    }

    ~Print() {
    }

    Expression* GetExpression() {
      return expression;
    }

    CommandType GetCommandType() {
      return PRINT_COMMAND;
    }
  };

  /****************************
  * Frame class
  ****************************/
  class Frame : public Command {
    int frame_num;

  public:
    Frame(int n = -1) {
      frame_num = n;
    }

    ~Frame() {
    }

    int GetFrameNumber() {
      return frame_num;
    }

    CommandType GetCommandType() {
      return FRAME_COMMAND;
    }
  };

  /****************************
  * Set class (set <ref> = <expr>)
  ****************************/
  class Set : public Command {
    Expression* reference;
    Expression* value;

  public:
    Set(Expression* r, Expression* v) {
      reference = r;
      value = v;
    }

    ~Set() {
    }

    Expression* GetReference() {
      return reference;
    }

    Expression* GetValue() {
      return value;
    }

    CommandType GetCommandType() {
      return SET_COMMAND;
    }
  };

  /****************************
  * NumCommand class (enable/disable/ignore/up/down by id/count)
  ****************************/
  class NumCommand : public Command {
    CommandType type;
    int id;
    int count;

  public:
    NumCommand(CommandType t, int i, int c = 0) {
      type = t;
      id = i;
      count = c;
    }

    ~NumCommand() {
    }

    int GetId() {
      return id;
    }

    int GetCount() {
      return count;
    }

    CommandType GetCommandType() {
      return type;
    }
  };

  /****************************
  * Watch class (watch <expr> / unwatch <id>)
  ****************************/
  class Watch : public Command {
    CommandType type;
    Expression* expression;
    std::wstring text;
    int id;

  public:
    Watch(CommandType t, Expression* e, const std::wstring& s, int i = -1) {
      type = t;
      expression = e;
      text = s;
      id = i;
    }

    ~Watch() {
    }

    Expression* GetExpression() {
      return expression;
    }

    const std::wstring& GetText() {
      return text;
    }

    int GetId() {
      return id;
    }

    CommandType GetCommandType() {
      return type;
    }
  };

  /****************************
  * CharacterString class
  ****************************/
  class CharacterString : public Expression {
    friend class TreeFactory;
    int id;
    std::wstring char_string;

    CharacterString(const std::wstring &orig) : Expression() {
      int skip = 2;
      for(size_t i = 0; i < orig.size(); i++) {
        wchar_t c = orig[i];
        if(skip > 1 && c == L'\\' && i + 1 < orig.size()) {
          wchar_t cc = orig[i + 1];
          switch(cc) {
          case L'"':
            char_string += L'\"';
            skip = 0;
            break;

          case L'\\':
            char_string += L'\\';
            skip = 0;
            break;

          case L'n':
            char_string += L'\n';
            skip = 0;
            break;

          case L'r':
            char_string += L'\r';
            skip = 0;
            break;

          case L't':
            char_string += L'\t';
            skip = 0;
            break;

          case L'0':
            char_string += L'\0';
            skip = 0;
            break;

          default:
            if(skip > 1) {
              char_string += c;
            } else {
              skip++;
            }
            break;
          }
        }

        if(skip > 1) {
          char_string += c;
        } else {
          skip++;
        }
      }
      id = -1;
    }

    ~CharacterString() {
    }

  public:
    // The text of a string in an expression, with the escapes the compiler has: \u takes exactly four hex
    // digits, \x two and an octal escape up to three. False when an escape is not one of them.
    // (The constructor reads file and method names too, where a backslash can be a Windows path's.)
    static bool Decode(const std::wstring &orig, std::wstring &text) {
      text.clear();
      for(size_t i = 0; i < orig.size(); ++i) {
        if(orig[i] != L'\\') {
          text += orig[i];
          continue;
        }

        const wchar_t c = ++i < orig.size() ? orig[i] : L'\0';
        const size_t width = c == L'u' ? 4 : c == L'x' || c == L'X' ? 2 : 0;
        if(width) {
          wchar_t value;
          if(!HexValue(orig.substr(i + 1, width), width, value)) {
            return false;
          }
          text += value;
          i += width;
        }
        else if(c >= L'0' && c <= L'7' && i < orig.size()) {
          int value = 0;
          const size_t end = std::min(orig.size(), i + 3);
          for(; i < end && orig[i] >= L'0' && orig[i] <= L'7'; ++i) {
            value = value * 8 + (orig[i] - L'0');
          }
          --i;
          text += (wchar_t)value;
        }
        else {
          switch(c) {
          case L'"': case L'\\': case L'$': text += c; break;
          case L'n': text += L'\n'; break;
          case L'r': text += L'\r'; break;
          case L't': text += L'\t'; break;
          case L'b': text += L'\b'; break;
          case L'a': text += L'\a'; break;
          case L'e': text += (wchar_t)0x1b; break;
          case L'f': text += L'\f'; break;
          default: return false;
          }
        }
      }

      return true;
    }

    ExpressionType GetExpressionType() {
      return CHAR_STR_EXPR;
    }

    void SetString(const std::wstring &text) {
      char_string = text;
    }

    void SetId(int i) {
      id = i;
    }

    int GetId() {
      return id;
    }

    const std::wstring& GetString() const {
      return char_string;
    }
  };

  /****************************
  * CalculatedExpression class
  ****************************/
  class CalculatedExpression : public Expression {
    friend class TreeFactory;
    ExpressionType type;
    Expression* left;
    Expression* right;

    CalculatedExpression(ExpressionType t) :
      Expression() {
        left = right = nullptr;
        type = t;
    }

    ~CalculatedExpression() {
    }

  public:
    ExpressionType GetExpressionType() {
      return type;
    }

    void SetLeft(Expression* l) {
      left = l;
    }

    Expression* GetLeft() {
      return left;
    }

    void SetRight(Expression* r) {
      right = r;
    }

    Expression* GetRight() {
      return right;
    }
  };

  /****************************
  * BooleanLiteral class
  ****************************/
  class BooleanLiteral : public Expression {
    friend class TreeFactory;
    bool value;

    BooleanLiteral(bool v) : Expression() {
      value = v;
    }

    ~BooleanLiteral() {
    }

  public:
    ExpressionType GetExpressionType() {
      return BOOLEAN_LIT_EXPR;
    }

    bool GetValue() {
      return value;
    }
  };

  /****************************
  * NilLiteral class
  ****************************/
  class NilLiteral : public Expression {
    friend class TreeFactory;

    NilLiteral([[maybe_unused]] const std::wstring &f, [[maybe_unused]] const int l) : Expression() {
    }

    ~NilLiteral() {
    }

  public:
    ExpressionType GetExpressionType() {
      return NIL_LIT_EXPR;
    }
  };

  /****************************
  * CharacterLiteral class
  ****************************/
  class CharacterLiteral : public Expression {
    friend class TreeFactory;
    wchar_t value;

    CharacterLiteral(wchar_t v) : Expression() {
      value = v;
    }

    ~CharacterLiteral() {
    }

  public:
    wchar_t GetValue() {
      return value;
    }

    ExpressionType GetExpressionType() {
      return CHAR_LIT_EXPR;
    }
  };

  /****************************
  * IntegerLiteral class
  ****************************/
  class IntegerLiteral : public Expression {
    friend class TreeFactory;
    // 64-bit end to end: 'long' is 32-bit on Windows, so 0x7fffffffff and any
    // ten-digit literal reached the evaluator as -1
    INT64_VALUE value;

    IntegerLiteral(INT64_VALUE v) : Expression() {
      value = v;
    }

    ~IntegerLiteral() {
    }

  public:
    INT64_VALUE GetValue() {
      return value;
    }

    ExpressionType GetExpressionType() {
      return INT_LIT_EXPR;
    }
  };

  /****************************
  * FloatLiteral class
  ****************************/
  class FloatLiteral : public Expression {
    friend class TreeFactory;
    double value;

    FloatLiteral(double v) : Expression() {
      value = v;
    }

    ~FloatLiteral() {
    }

  public:
    double GetValue() {
      return value;
    }

    ExpressionType GetExpressionType() {
      return FLOAT_LIT_EXPR;
    }
  };

  /****************************
  * Reference class
  ****************************/
  class Reference : public Expression {
    friend class TreeFactory;
    std::wstring variable_name;
    ExpressionList* indices;
    Reference* reference;
    StackDclr dclr;
    bool is_self;
    int array_size;
    int array_dim;

    Reference() : Expression() {
      variable_name = L"@self";
      is_self = true;
      reference  = nullptr;
      array_size = 0;
      array_dim = 0;
      indices = nullptr;
    }

    Reference(const std::wstring &v) : Expression() {
      variable_name = v;
      is_self = false;
      reference  = nullptr;
      indices = nullptr;
    }

    ~Reference() {
    }

  public:
    const std::wstring& GetVariableName() const {
      return variable_name;
    }

    void SetReference(Reference* call) {
      reference = call;
    }

    Reference* GetReference() {
      return reference;
    }

    void SetIndices(ExpressionList* l) {
      indices = l;
    }

    void SetDeclaration(StackDclr &d) {
      dclr = d;
    }

    const StackDclr& GetDeclaration() {
      return dclr;
    }

    ExpressionList* GetIndices() {
      return indices;
    }

    ExpressionType GetExpressionType() {
      return REF_EXPR;
    }

    bool IsSelf() {
      return is_self;
    }

    void SetArraySize(int s) {
      array_size = s;
    }

    int GetArraySize() {
      return array_size;
    }

    void SetArrayDimension(int d) {
      array_dim = d;
    }

    int GetArrayDimension() {
      return array_dim;
    }
  };

  /****************************
  * TreeFactory class
  ****************************/
  class TreeFactory {
    static TreeFactory* instance;

    std::vector<ParseNode*> nodes;
    std::vector<Expression*> expressions;
    std::vector<Reference*> calls;
    std::vector<ExpressionList*> expression_lists;

    TreeFactory() {
    }

    ~TreeFactory() {
    }

  public:
    static TreeFactory* Instance();

    void Clear() {
      while(!nodes.empty()) {
        ParseNode* tmp = nodes.front();
        nodes.erase(nodes.begin());
        // delete
        delete tmp;
        tmp = nullptr;
      }

      while(!expressions.empty()) {
        Expression* tmp = expressions.front();
        expressions.erase(expressions.begin());
        // delete
        delete tmp;
        tmp = nullptr;
      }

      while(!calls.empty()) {
        Reference* tmp = calls.front();
        calls.erase(calls.begin());
        // delete
        delete tmp;
        tmp = nullptr;
      }

      while(!expression_lists.empty()) {
        ExpressionList* tmp = expression_lists.front();
        expression_lists.erase(expression_lists.begin());
        // delete
        delete tmp;
        tmp = nullptr;
      }

      delete instance;
      instance = nullptr;
    }

    ExpressionList* MakeExpressionList() {
      ExpressionList* tmp = new ExpressionList;
      expression_lists.push_back(tmp);
      return tmp;
    }

    BasicCommand* MakeBasicCommand(CommandType t) {
      BasicCommand* tmp = new BasicCommand(t);
      nodes.push_back(tmp);
      return tmp;
    }

    FilePostion* MakeFilePostion(CommandType t, const std::wstring &file_name, int line_num, Expression* cond = nullptr, const std::wstring &mthd_name = L"") {
      FilePostion* tmp = new FilePostion(t, file_name, line_num, cond, mthd_name);
      nodes.push_back(tmp);
      return tmp;
    }

    Info* MakeInfo(const std::wstring &cls_name, const std::wstring &mthd_name) {
      Info* tmp = new Info(cls_name, mthd_name);
      nodes.push_back(tmp);
      return tmp;
    }

    Load* MakeLoad(CommandType type, const std::wstring &file_name) {
      Load* tmp = new Load(type, file_name);
      nodes.push_back(tmp);
      return tmp;
    }

    Print* MakePrint(Expression* e) {
      Print* tmp = new Print(e);
      nodes.push_back(tmp);
      return tmp;
    }

    Frame* MakeFrame(int n = -1) {
      Frame* tmp = new Frame(n);
      nodes.push_back(tmp);
      return tmp;
    }

    Set* MakeSet(Expression* r, Expression* v) {
      Set* tmp = new Set(r, v);
      nodes.push_back(tmp);
      return tmp;
    }

    NumCommand* MakeNumCommand(CommandType t, int id, int count = 0) {
      NumCommand* tmp = new NumCommand(t, id, count);
      nodes.push_back(tmp);
      return tmp;
    }

    Watch* MakeWatch(CommandType t, Expression* e, const std::wstring& s, int id = -1) {
      Watch* tmp = new Watch(t, e, s, id);
      nodes.push_back(tmp);
      return tmp;
    }

    CalculatedExpression* MakeCalculatedExpression(ExpressionType type) {
      CalculatedExpression* tmp = new CalculatedExpression(type);
      expressions.push_back(tmp);
      return tmp;
    }

    IntegerLiteral* MakeIntegerLiteral(INT64_VALUE value) {
      IntegerLiteral* tmp = new IntegerLiteral(value);
      expressions.push_back(tmp);
      return tmp;
    }

    FloatLiteral* MakeFloatLiteral(double value) {
      FloatLiteral* tmp = new FloatLiteral(value);
      expressions.push_back(tmp);
      return tmp;
    }

    CharacterLiteral* MakeCharacterLiteral(wchar_t value) {
      CharacterLiteral* tmp = new CharacterLiteral(value);
      expressions.push_back(tmp);
      return tmp;
    }

    CharacterString* MakeCharacterString(const std::wstring &char_string) {
      CharacterString* tmp = new CharacterString(char_string);
      expressions.push_back(tmp);
      return tmp;
    }

    NilLiteral* MakeNilLiteral(const std::wstring &file_name, const int line_num) {
      NilLiteral* tmp = new NilLiteral(file_name, line_num);
      expressions.push_back(tmp);
      return tmp;
    }

    BooleanLiteral* MakeBooleanLiteral(bool boolean) {
      BooleanLiteral* tmp = new BooleanLiteral(boolean);
      expressions.push_back(tmp);
      return tmp;
    }

    Reference* MakeReference() {
      Reference* tmp = new Reference();
      calls.push_back(tmp);
      return tmp;
    }

    Reference* MakeReference(const std::wstring &v) {
      Reference* tmp = new Reference(v);
      calls.push_back(tmp);
      return tmp;
    }
  };
}
