/***************************************************************************
 * Language parser.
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

#include "scanner.h"
#include <random>

using namespace frontend;

// a function that must not be merged into its caller: see the note above Parser::ParseNilGuardStatement
#if defined(_MSC_VER)
#define PARSER_NO_INLINE __declspec(noinline)
#else
#define PARSER_NO_INLINE __attribute__((noinline))
#endif

#define SECOND_INDEX 1
#define THIRD_INDEX 2
#define DEFAULT_BUNDLE_NAME L"Default"

/****************************
 * Identifier position
 ****************************/
class IdentifierContext {
  std::wstring ident;
  int line_num;
  int line_pos;

public:
  IdentifierContext(const IdentifierContext &c) {
    ident = c.ident;
    line_num = c.line_num;
    line_pos = c.line_pos;
  }

  IdentifierContext(const std::wstring i, int l, int p) {
    ident = i;
    line_num = l;
    line_pos = p;
  }

  ~IdentifierContext() {

  }

  int GetLineNumber() {
    return line_num;
  }

  int GetLinePosition() {
    return line_pos;
  }

  const std::wstring GetIdentifier() {
    return ident;
  }
};

/****************************
 * Turns tokens into trees
 ****************************/
enum McpKind {
    MK_INT, MK_FLOAT, MK_BOOL, MK_BYTE, MK_CHAR, MK_STRING, MK_JSON, MK_ENUM, MK_RECORD, MK_JSONCLS, MK_ARRAY, MK_VECTOR, MK_MAP, MK_CALL
};


// what a parameter, a record field or a collection element is, as far as MCP is concerned
struct McpTy {
  McpKind kind = MK_STRING;
  bool boxed = false;               // IntRef, FloatRef, ...: an element of a collection
  std::wstring name;                // an enum or a record, as written in the source
  std::vector<std::wstring> items;  // the items of an enum, the fields of a record (in order)
  std::vector<McpTy> kids;          // the element of an array, Vector or Map; the types of a record's fields
  std::vector<bool> optional;       // a 'class : json' class: which fields are optional (same order as items)
  std::wstring text;                // the type as Objeck source text
};


// one tagged function seen in a class
struct McpCandidate {
  Method* method;
  ToolDoc doc;
};

// a class with tagged functions or a 'class : json', waiting for every file to be read
struct McpPending {
  Class* klass;
  ParsedBundle* bundle;
  std::vector<McpCandidate> tools;
  bool uses_mcp;   // its file has 'use API.MCP'
  bool is_json = false;                 // a 'class : json': its JsonSchema, JsonFill, FromJson and Ask are derived too
  int json_line = 0;
  std::vector<std::wstring> lib_uses;   // the 'use' names of its file
};


// One piece of the user's own text in an 'agent' declaration (docs/design/AGENT_SYNTAX.md): the parameter list
// or an expression, read in place by a second scanner started at (line, pos) of 'text'; or, with 'name' set, a
// class named in 'tools', which is put at (line, pos).
struct AgentSplice {
  std::wstring file_name;
  std::wstring text;
  std::wstring name;
  std::wstring what;
  int line = 0;
  int pos = 0;
  int kind = 0;   // SPLICE_PLAIN, or a piece of a 'model' declaration (docs/design/PROBABILISTIC_SYNTAX.md)
};

// what a placeholder of the class written for a declaration stands for
enum SpliceKind {
  SPLICE_PLAIN = 0,         // an 'agent' piece: a parameter list, an expression or a class name
  SPLICE_MODEL_PARAMS = 1,  // a model's parameter list, which gets the trace as its first parameter
  SPLICE_MODEL_BODY = 2     // a model's statements, in which 'sample' and 'observe' mean something
};

// The 'model' whose body is being parsed: a 'sample' or an 'observe ... ~' is given the next number of its
// sites, which names the random choice to the trace (docs/design/PROBABILISTIC_SYNTAX.md). Null at any
// other time, so outside a model 'sample' and 'observe' are ordinary names.
struct ModelState {
  std::wstring name;
  int sites = 0;
  bool observing = false;  // reading the value of an 'observe', where '~' names its distribution
};

// a class named in 'tools' of an 'agent' declaration, checked when every file has been parsed
struct AgentToolClass {
  std::wstring file_name;
  std::wstring class_name;
  std::wstring agent_name;
  int line = 0;
  int pos = 0;
};


class Parser {
  bool alt_syntax;
  ParsedProgram* program;
  ParsedBundle* current_bundle;
  Class* current_class;
  // the 'use' names of the file being parsed, while ParseBundle reads it (null otherwise)
  std::vector<std::wstring>* current_lib_uses = nullptr;
  Method* current_method;
  // classes with '@tool' functions, derived when every file has been read; and the files that did not parse
  std::vector<McpPending> mcp_pending;
  std::set<std::wstring> mcp_broken_files;
  // the records and json classes whose fields are being read (McpAnalyze): one found again holds itself
  std::vector<Class*> mcp_class_stack;
  // the method being parsed: its type parameters and their bounds, as they erase (#1242)
  std::map<std::wstring, std::wstring> method_generic_bounds;
  // the bounds each has after its first, 'T : Named & Aged'
  std::map<std::wstring, std::vector<std::wstring> > method_generic_more_bounds;
  std::vector<std::pair<std::wstring, std::vector<Type*> > > method_bound_arguments;
  // constructor parameters written '@name' that fill the field of that name (field promotion)
  std::vector<std::wstring> promoted_fields;
  bool ClassDeclaresField(const std::wstring& name);
  // 'x := E ?? return V;' / 'x := E ?? { ...; return };': the statements that run when E is Nil,
  // taken by the assignment that owns the expression (see ParseNilGuardBail, ParseAssignment)
  StatementList* nil_guard_bail = nullptr;
  StatementList* ParseNilGuardBail(int depth);
  If* MakeNilGuard(Variable* target, StatementList* bail);
  Variable* MakeNilGuardElement(Variable* target);
  Method* prev_method;
  // true while the class of a 'spawn' is being parsed
  bool spawn_class;
  Scanner* scanner;
  SymbolTableManager* symbol_table;
  std::map<ScannerTokenType, std::wstring> error_msgs;
  DiagnosticSink diagnostics;
  std::wstring src_path;
  std::vector<std::pair<std::wstring, std::wstring> > programs;
  // '>' still owed by a '>>' or '>>>' that closed several generics at once
  int pending_generic_closes;
  // type argument and type parameter lists being read: what a '>>' may close
  int generic_open_lists = 0;
  struct OpenGenericList {
    int &count;
    OpenGenericList(int &c) : count(c) { ++count; }
    ~OpenGenericList() { --count; }
  };
  bool is_semi_colon;
  // one-shot: the next ParseMethodCall(IdentifierContext&) is inside a Try() region
  bool next_call_try_guarded = false;
  // line of the token NextToken() last consumed: two statements on one line
  // need a ';' between them (#1184)
  int prev_token_line = -1;
  // tokens NextToken() has consumed: a statement list compares it before and
  // after each statement, so one that reads nothing cannot repeat forever
  size_t tokens_consumed = 0;
  // hidden declarations a statement needs to run before it, such as the local
  // that 'GetCells()[0] := 99' stores through; the enclosing list takes them
  std::vector<Statement*> pending_statements;
  // the copies back after a statement with 'ref' arguments (#1243)
  std::vector<Statement*> trailing_statements;
  int hidden_local_id = 0;
  // above zero while the condition of an 'if' is read: 'is' ends a name there
  int in_if_condition = 0;
  // true while the type of 'value is Type name' is read: its name ends before 'name'
  bool in_type_test_type = false;
  // set once the scanner has rejected a token: the parse is skipped ahead to
  // the next ';', and what it reports at the end of the file after that is
  // the same mistake again (a skipped '{' or '}' leaves a block unbalanced)
  bool lexical_error_seen = false;
  // true from a lexical error until the next ';' is consumed: the errors raised
  // while the parser finds its footing again are echoes of the first
  bool lexical_recovery = false;
  // true from a syntax error until a declaration ('function', 'method', 'class'...)
  // starts a line: once an error has broken the structure of a body, what the parser
  // reports before it finds a declaration again is follow-on noise (a missing '{' or
  // ')' makes every later line "unexpected"), so a broken declaration reports once
  bool syntax_quiet = false;
  // set by the first syntax error: a file that has lost its structure to it reads as garbage at
  // the top level afterwards, and those "expected a class" complaints are all follow-ons
  bool syntax_error_seen = false;

  // The parser is recursive, so nesting that is deeper than the stack can hold
  // (thousands of '(' or '{' in a row, a generated 'else if' ladder) would crash the
  // compiler. Each level costs a different amount of stack (a call nests more heavily
  // than a '('), so the limit is the stack itself: a parse that has used this much of
  // it is an error instead. Real code nests a few dozen levels, far under it. The
  // later passes recurse over the tree that the parse built, so they stay in bounds too.
  static const size_t STACK_BUDGET = 400 * 1024;
  // where the parse began, the high end of the stack it grows down from
  const char* stack_base = nullptr;
  static const int MAX_CHAIN_OPERATORS = 2000;
  // operators chained in the statement being parsed ('a + b + c ...' builds a tree as deep as it is long)
  int chain_operators = 0;
  int logic_parent_op = 0;  // see ParseLogic
  struct NestingTooDeep {};
  // each statement counts its own chained operators (a lambda's body is a statement too)
  struct ChainScope {
    int& ref;
    int saved;
    explicit ChainScope(int& r) : ref(r), saved(r) { ref = 0; }
    ~ChainScope() { ref = saved; }
  };
  // A piece of text read with a scanner of its own (the class written for an 'agent', a piece of
  // the user's text inside it, a generated function, the class of a 'spawn'). Declared before the
  // piece's scanner is made: that scanner is released and the parser's own put back when the
  // reading ends (Restore, or the end of the scope), and also when it is given up, by the
  // NestingTooDeep that an expression too long or too deep inside the piece throws. Done only by
  // hand after the reading, that exception left the piece's scanner as the parser's, so the
  // scanners under it were never released, and what the reading had set (StateScope) stayed set.
  struct ScannerScope {
    Scanner*& slot;
    Scanner* saved;
    explicit ScannerScope(Scanner*& s) : slot(s), saved(s) {}
    ~ScannerScope() { Restore(); }
    void Restore() {
      if(slot != saved) {
        delete slot;
        slot = saved;
      }
    }
    ScannerScope(const ScannerScope&) = delete;
    ScannerScope& operator=(const ScannerScope&) = delete;
  };
  // parser state that is set for such a reading, put back when the scope ends
  template<typename T> struct StateScope {
    T& slot;
    T saved;
    explicit StateScope(T& s) : slot(s), saved(s) {}
    ~StateScope() { slot = saved; }
    StateScope(const StateScope&) = delete;
    StateScope& operator=(const StateScope&) = delete;
  };
  void CheckDepth(int depth);
  // branches of ParseStatement and ParseIf kept out of their stack frames
  Statement* ParseNilGuardStatement(int line_num, int line_pos, int depth);
  Statement* ParseMatchStatement(int line_num, int line_pos, int depth);
  bool IsTypeTestStart();
  bool DeclareTypeTestName(SymbolEntry* bind_entry, Assignment* bind_assign);
  void PrependTypeTestBinding(StatementList* if_statements, SymbolEntry* bind_entry, Assignment* bind_assign);
  void CheckChain();

  // true for a token that can only begin a declaration, never appear inside a body
  static inline bool IsDeclarationStart(ScannerTokenType type) {
    return type == TOKEN_FUNCTION_ID || type == TOKEN_METHOD_ID || type == TOKEN_CLASS_ID ||
           type == TOKEN_INTERFACE_ID || type == TOKEN_ENUM_ID || type == TOKEN_CONSTS_ID ||
           type == TOKEN_ALIAS_ID || type == TOKEN_BUNDLE_ID || type == TOKEN_USE_ID;
  }

#if defined(_DIAG_LIB) || defined(_MODULE)
  std::vector<Diagnostic> error_diagnostics;
#endif

  // gets the scanner token
  inline void NextToken() {
    if(lexical_recovery && scanner->GetToken()->GetType() == TOKEN_SEMI_COLON) {
      lexical_recovery = false;
    }
    prev_token_line = scanner->GetToken()->GetLineNumber();
    scanner->NextToken();
    ++tokens_consumed;
    if(syntax_quiet && IsDeclarationStart(scanner->GetToken()->GetType()) &&
       scanner->GetToken()->GetLineNumber() > prev_token_line) {
      syntax_quiet = false;
    }
  }
  // returns true of scanner token matches
  // expected token, false otherwise
  inline bool Match(ScannerTokenType type, int index = 0) {
    return scanner->GetToken(index)->GetType() == type;
  }
  // return true if basic type, false otherwise
  bool IsBasicType(ScannerTokenType type);

  // True for the operators ParseFactor chains together. '>>>' is checked
  // separately because it sits outside the ordered TOKEN_MUL..TOKEN_XOR_ID span
  // on purpose -- see the note in scanner.h.
  inline bool IsFactorOperator() {
    return (GetToken() >= TOKEN_MUL && GetToken() <= TOKEN_XOR_ID) || Match(TOKEN_SHR_UNSIGNED);
  }
  // get token by index
  inline ScannerTokenType GetToken(int index = 0) {
    return scanner->GetToken(index)->GetType();
  }
  // get line number of current token
  inline int GetLineNumber() {
    return scanner->GetToken()->GetLineNumber();
  }
  // get line position of current token
  inline int GetLinePosition() {
    const int line_pos = scanner->GetToken()->GetLinePosition();
    return line_pos > -1 ? line_pos : 0;
  }
  // get filename of current token
  inline const std::wstring GetFileName() {
    return scanner->GetToken()->GetFileName();
  }
  // gets the symbol table's name for the current scope
  const std::wstring GetScopeName(const std::wstring &ident);
  // gets the enum scope name
  // a class's enum is 'Klass#Name'; with 'in_bundle', a bundle-level enum is
  // named with its bundle, as a class is: 'Bundle.Name'
  const std::wstring GetEnumScopeName(const std::wstring &ident, bool in_bundle = false);

  // helper functions
  void Debug(const std::wstring &msg, int depth) {
    GetLogger() << std::setw(4) << GetLineNumber() << L": ";
    for(int i = 0; i < depth; ++i) {
      GetLogger() << L"  ";
    }
    GetLogger() << msg << std::endl;
  }

  inline std::wstring ToString(int v) {
    std::wostringstream str;
    str << v;
    return str.str();
  }

  std::wstring ParseBundleName();

  Declaration* AddDeclaration(IdentifierContext &context, Type* type, bool is_static, Declaration* child,
                              const int line_num, const int line_pos, int depth);

  // error processing
  void LoadErrorCodes();
  void ProcessError(const ScannerTokenType type);
  void ProcessError(const std::wstring &msg);
  void ProcessError(const std::wstring &msg, ParseNode * node);
  void ProcessError(const std::wstring &msg, const ScannerTokenType sync);
  // an error at the top of a file, where a file that has lost its structure to an earlier
  // syntax error reads as garbage: once one was reported it says nothing more (see
  // syntax_error_seen). Carried by the call, not read back out of the message text.
  void ProcessTopLevelError(const std::wstring &msg);
  void ProcessTopLevelError(const std::wstring &msg, const ScannerTokenType sync);
  // each file starts with none of the previous file's recovery state
  void ResetErrorState();
  // reports the scanner's reason when the current token was rejected; true if it did
  // 'panic' also holds back the errors that follow until the next ';' (for a parse that
  // skips ahead); a parse that recovers on the spot passes false
  bool ReportLexicalError(bool panic = true);
  // a rejected token where an expression starts: the scanner's reason is reported and the
  // parse goes on as if the token had been valid, so one mistake is one error
  Expression* ParseRejectedToken(int depth, const std::wstring &file_name, int line_num, int line_pos);
  // an "Expected X" message made specific: what was found instead, and at the end
  // of the file, which '{' is still open
  std::wstring Elaborate(const std::wstring &msg);
  std::wstring ElaborateExpected(const std::wstring &msg);
  // true when an error here would only repeat a string that never ended
  bool IsEchoOfLexicalError();
  void EnterSyntaxQuiet();
  void ReportSyntaxError(const std::wstring &msg, bool top_level = false);
  // A diagnosis the parser makes of a rejected token itself, in place of the scanner's
  // reason: reported at the place the scanner found wrong, with the source line.
  void ProcessTokenError(const std::wstring &msg, const ScannerTokenType sync);
  Expression* ParseBadNumericLiteral(bool negate, const std::wstring &file_name, const int line_num, const int line_pos);
  bool CheckErrors();

  // parsing operations
  void ParseFile(const std::wstring &file_name);
  void ParseText(std::pair<std::wstring, std::wstring>& progam);
  void ParseBundle(int depth);
  Class* ParseClass(const std::wstring& bundle_id, int depth);
  void GenerateRecordMethods(Class* klass, const std::wstring& file_name, int line_num, int line_pos, int depth);
  void GenerateFieldAccessors(Class* klass, const std::wstring& file_name, int line_num, int line_pos, int depth);
  // '@tool' functions (docs/design/MCP_FIRST_CLASS.md): the functions written for a class that has some
  void GenerateMcpTools(Class* klass, std::vector<McpCandidate>& tools, bool uses_mcp, int depth);
  void GeneratePendingMcpTools();
  // a McpMain(args : String[]) that 'obr --mcp' could not start and that is not an error where it
  // is declared (a method, or a file without 'use API.MCP'): an error only when the program has a
  // tagged function (RefuseMcpEntry, ReportMcpEntries)
  struct McpEntryRefusal {
    std::wstring file_name;
    int line = 0;
    int pos = 0;
    std::wstring message;
  };
  std::vector<McpEntryRefusal> mcp_entry_refusals;
  void RefuseMcpEntry(const std::wstring& file_name, int line_num, int line_pos, const std::wstring& message, bool is_function);
  void ReportMcpEntries();
  Method* McpAddFunction(Class* klass, const std::wstring& code, int line, int depth, const wchar_t* needed_by = nullptr);
  bool McpAnalyzeFields(Class* record, McpTy& element, std::wstring& why, int depth);
  void GenerateJsonClass(Class* klass, int line, int depth);
  bool McpAnalyze(Type* type, McpTy& out, std::wstring& why, bool in_collection, int depth);
  Enum* McpFindEnum(const std::wstring& name);
  Class* McpFindClass(const std::wstring& name);
  // a tagged doc comment before something that is not a function
  void RejectToolDoc(const wchar_t* what);
  // 'prompt "..."' (docs/design/AGENT_SYNTAX.md): the word 'prompt' directly before a string literal that
  // opens on the same line (IsPromptStringOnWordLine)
  inline bool IsPromptLiteral() {
    return Match(TOKEN_IDENT) && (Match(TOKEN_CHAR_STRING_LIT, 1) || Match(TOKEN_BAD_CHAR_STRING_LIT, 1)) &&
           scanner->GetToken()->GetIdentifier() == L"prompt" && IsPromptStringOnWordLine();
  }
  bool IsPromptStringOnWordLine();
  Expression* ParsePromptLiteral(int depth);
  // 'agent Name {' or 'agent Name(' where a class may be declared (docs/design/AGENT_SYNTAX.md)
  inline bool IsAgentDeclaration() {
    return Match(TOKEN_IDENT) && Match(TOKEN_IDENT, 1) && (Match(TOKEN_OPEN_BRACE, 2) || Match(TOKEN_OPEN_PAREN, 2)) &&
           scanner->GetToken()->GetIdentifier() == L"agent";
  }
  // the pieces of the 'agent' declaration being parsed; null at any other time
  std::vector<AgentSplice>* agent_splices = nullptr;
  // a placeholder for one of those pieces, in the class written for the declaration
  inline bool IsAgentSplice() {
    return agent_splices && IsAgentSpliceName();
  }
  // Out of line on purpose: the token's text is a copy, and inline the copy would sit in the frame of each
  // caller, which are the functions that recurse once per nesting level (the nesting limit is a stack budget).
  bool IsAgentSpliceName();

  // 'model Name(' or 'model Name ~' where a class may be declared (docs/design/PROBABILISTIC_SYNTAX.md)
  inline bool IsModelDeclaration() {
    return Match(TOKEN_IDENT) && Match(TOKEN_IDENT, 1) && (Match(TOKEN_OPEN_PAREN, 2) || Match(TOKEN_TILDE, 2) || Match(TOKEN_OPEN_BRACE, 2) ||
            Match(TOKEN_PERIOD, 2)) && scanner->GetToken()->GetIdentifier() == L"model";
  }
  // the model whose body is being parsed; null at any other time
  ModelState* model_state = nullptr;
  inline bool InModel() {
    return model_state != nullptr;
  }
  // a word that is a keyword only in a model's body: 'sample', 'observe'
  inline bool IsModelWord(const wchar_t* word) {
    return Match(TOKEN_IDENT) && scanner->GetToken()->GetIdentifier() == word;
  }
  // a name followed by a name on its own line. The ';' between statements is optional, so a name that starts
  // the next line starts the next statement
  inline bool IsNameOnSameLine() {
    return Match(TOKEN_IDENT) && Match(TOKEN_IDENT, 1) && scanner->GetToken()->GetLineNumber() == scanner->GetToken(1)->GetLineNumber();
  }
  // 'infer Name(': a contextual keyword, taken where a name could not follow a name.
  // 'infer is Type' tests the type of a value named 'infer'
  inline bool IsInferStart() {
    return IsNameOnSameLine() && scanner->GetToken()->GetIdentifier() == L"infer" && scanner->GetToken(1)->GetIdentifier() != L"is";
  }
  // 'sample' and 'observe' as a name in a model's body: reported, at the name
  void ReportModelWord(const std::wstring& word, int line_num, int line_pos);
  // the same, for a name about to be declared; true when it was one of the two
  bool RejectModelWord(const std::wstring& name, int line_num, int line_pos);
  bool IsNameUse();
  void SkipToSemiColon();
  int CurrentSpliceKind();
  Class* ParseModel(const std::wstring& bundle_name, int depth);
  DeclarationList* ParseModelParameters(int depth);
  void ParseModelBody(StatementList* statements, int depth);
  Expression* ParseSample(int depth);
  Statement* ParseObserve(int depth);
  Expression* ParseInfer(int depth);
  Class* ParseAgent(const std::wstring& bundle_name, int depth);
  Expression* ParseAgentSplice(DeclarationList** declarations, int depth);
  Statement* ParseAgentName(int depth);
  std::vector<AgentToolClass> agent_tool_classes;
  void CheckAgentToolClasses();
  Class* ParseInterface(const std::wstring &bundle_id, int depth);
  Method* ParseMethod(bool is_function, bool virtual_required, int depth);
  Lambda* ParseLambda(int depth, Type* block_type = nullptr);
  bool IsSpawn();
  MethodCall* ParseSpawn(int depth);
  Variable* ParseVariable(IdentifierContext &context, int depth);
  std::vector<Type*> ParseGenericTypes(int depth);
  bool PrimitiveTypeArgumentAhead();
  std::vector<Class*> ParseGenericClasses(const std::wstring &bundle_name, int depth);
  MethodCall* ParseMethodCall(int depth);
  MethodCall* ParseMethodCall(IdentifierContext &context, int depth);
  void ParseMethodCall(Expression* expression, int depth, bool guard = false);
  MethodCall* ParseMethodCall(Variable* variable, int depth, bool guard = false);
  bool IsCurriableCall(MethodCall* method_call);
  MethodCall* ParseCurriedCalls(MethodCall* method_call, int depth);
  bool IsOperationAssignToken();
  Statement* ParseVariableOperation(Variable* variable, int line_num, int line_pos, const std::wstring& file_name, int depth);
  Statement* ParseCallElementOperation(MethodCall* head, int line_num, int line_pos, const std::wstring& file_name, int depth);
  void TakePendingStatements(StatementList* statements);
  // the hidden local a SequenceExpression leaves its value in
  SymbolEntry* AddHiddenLocal(const std::wstring& what, std::wstring& ident, int line_num, int line_pos);
  void TakeTrailingStatements(StatementList* statements, Statement* statement);
  Expression* ParseReferenceArgument(Expression* expression);
  void CheckStatementSeparator(Statement* statement);
  void ParseAnonymousClass(MethodCall* method_call, int depth);
  StatementList* ParseStatementList(int depth);
  Statement* ParseStatement(int depth, bool semi_colon = true);
  Statement* ParseIdentifierStatement(const std::wstring& ident, int line_num, int line_pos, const std::wstring& file_name, int depth);
  Statement* ParsePrefixOperatorStatement(int line_num, int line_pos, const std::wstring& file_name, int depth);
  Statement* ParseControlFlowStatement(int line_num, int line_pos, const std::wstring& file_name, int depth);
  Assignment* ParseAssignment(Variable* variable, int depth);
  StaticArray* ParseStaticArray(int depth);
  // 'json{"name": value, "list": [a, b], "inner": {...}}': a Data.JSON.JsonElement built in place
  bool IsJsonLiteralStart();
  Expression* ParseJsonObject(int depth);
  Expression* ParseJsonArray(int depth);
  Expression* ParseJsonValue(int depth);
  Expression* MakeJsonElement(const std::wstring& json_type, int line_num, int line_pos);
  SequenceExpression* MakeJsonContainer(const std::wstring& json_type, std::wstring& ident, int line_num, int line_pos);
  // '{key: value, ...}': a Map or Hash, typed by what it is assigned to
  Expression* ParseMapLiteral(int depth);
  If* ParseIf(int depth);
  // 'if(value is Type name) { ... }': the test, and the declaration of 'name' its block starts with
  Expression* ParseTypeTest(Expression* subject, SymbolEntry*& bind_entry, Assignment*& bind_assign, int depth);
  DoWhile* ParseDoWhile(int depth);
  While* ParseWhile(int depth);
  Select* ParseSelect(int depth);
  // 'match subject { pattern | pattern => ..., other => ... }' and 'select' as a value
  bool IsMatchStart();
  Select* ParseMatch(bool is_statement, std::wstring& value_ident, int depth);
  Expression* ParseMatchExpression(int depth);
  Expression* ParseSelectExpression(int depth);
  StatementList* MakeValueArm(const std::wstring& value_ident, Expression* value, int line_num, int line_pos);
  Expression* MakeValueSelect(Select* select, const std::wstring& value_ident, int line_num, int line_pos);
  Enum* ParseEnum(int depth);
  Alias* ParseLambdas(int depth);
  Enum* ParseConsts(int depth);
  void CalculateConst(Expression* expression, std::stack<INT64_VALUE> &values, int depth);
  For* ParseFor(int depth);
  For* ParseEach(int depth);
  CriticalSection* ParseCritical(int depth);
  Try* ParseTry(int depth);
  // 'assert E : "label";' (contextual): desugars to a check that calls System.Test->Fail
  Expression* ClonePureOperand(Expression* expression, const std::wstring& file_name, int line_num, int line_pos);
  bool IsAssertStatement();
  std::wstring AssertSourceText(int start_line, int start_pos, int end_line, int end_pos);
  Statement* ParseAssert(int depth);
  // 'using(w := E) { ... }' (contextual)
  Using* ParseUsing(int depth);
  For* ParseEach(bool reverse, int depth);
  Expression* HoistEachCollection(Expression* collection, const std::wstring& bound_ident, StatementList* pre_statements,
                                  const int line_num, const int line_pos, int depth);
  Return* ParseReturn(int depth);
  Leaving* ParseLeaving(int depth);
  Declaration* ParseDeclaration(IdentifierContext &context, bool is_stmt, int depth);
  DeclarationList* ParseDecelerationList(int depth);
  ExpressionList* ParseExpressionList(int& end_pos, int depth, ScannerTokenType open = TOKEN_OPEN_PAREN,
                                      ScannerTokenType close = TOKEN_CLOSED_PAREN, bool allow_named = false);
  ExpressionList* ParseCallArguments(int& end_pos, int depth, const std::wstring &method_name);
  ExpressionList* ParseIndices(int depth);
  Expression* ParseCastTypeOf(Expression* expression, int depth);
  Expression* TypeOfReceiver(Expression* expression);
  Expression* ParenthesisedValue(Expression* expression);
  bool IsCastAhead();
  Expression* ParseChainedCasts(Expression* expression, int depth);
  MethodCall* ParseCastOfValue(Expression* value, int line_num, int line_pos, const std::wstring& file_name, int depth);
  Expression* ParseNilCoalesce(Expression* expression, int line_num, int line_pos, int depth, bool allow_bail);
  Expression* ParseBranch(int depth);
  Type* ParseType(int depth);
  Expression* ParseExpression(int depth);
  Expression* ParseLogic(int depth);
  Expression* ParseMathLogic(int depth);
  Expression* ParseTerm(int depth);
  Expression* ParseFactor(int depth);
  Expression* ParseSimpleExpression(int depth);
  Type* ExpressionToType(Expression* expression);

 public:
  Parser(const std::wstring &s, bool a, std::vector<std::pair<std::wstring, std::wstring> > &p) {
    src_path = s;
    alt_syntax = a;
    programs = p;
    program = new ParsedProgram;
    LoadErrorCodes();
    current_class = nullptr;
    current_method = prev_method = nullptr;
    spawn_class = false;
    pending_generic_closes = 0;
    is_semi_colon = false;
  }

  ~Parser() {
#ifndef _DIAG_LIB
    if(program) {
      delete program;
      program = nullptr;
    }
#endif
  }

  bool Parse();

  ParsedProgram* GetProgram() {
    return program;
  }

  SymbolTableManager* GetSymbolTable() {
    return symbol_table;
  }

  // Parses an expression from a text string (used for string interpolation)
  // Parses the text of a string interpolation. Null when it is not one expression; 'reason'
  // then holds why when the scanner rejected a token in it (a malformed literal, say).
  static Expression* ParseExpressionText(const std::wstring& text, const std::wstring& filename, int line_num, int line_pos, Class* context_class = nullptr,
                                         std::wstring* reason = nullptr);

#ifdef _MODULE
  std::vector<std::wstring> GetErrors();
#endif
};
