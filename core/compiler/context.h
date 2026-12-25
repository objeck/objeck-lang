/***************************************************************************
 * Performs contextual analysis.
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

#include "linker.h"
#include "types.h"
#include "tree.h"

#define SYSTEM_BASE_NAME L"System.Base"
// The longest String literal copied from the operand stack; a longer one is built an
// element at a time (ContextAnalyzer::AnalyzeStaticArray).
//
// On the stack a literal costs a word for each element ON TOP of whatever its
// expression already holds there: the arguments of the calls it is nested in wait
// under it. At 512 a literal of 512 strings inside sixteen calls of 31 Ints each
// (496 words waiting) passed the verifier's 1,000 and the program would not load.
// So the stack form is kept only where it is worth something, and that is measured
// (Linux x64, the literal returned by a function called 3,000,000 / N times):
//   * both forms cost the same CPU, compiled and interpreted, within 2% up to 6
//     elements and within the noise of a shared machine above;
//   * the JIT does not compile the stack form from 7 elements ("no free integer
//     register": one for each string), so that method stays interpreted, where the
//     element form compiles at every length measured (to 512);
//   * the element form is 1 to 3 bytes an element larger in the image.
// At 6 a literal adds at most 8 words to the stack; the element form adds 3.
//
// Those few words still matter under some 996 waiting arguments, where they alone
// took a method past the verifier's 1,000: there, and only there, a literal of any
// length is built in the element form (the compiler counts the finished method and
// compiles it again: backend::StackDepth::Attempts, stack_depth.h).
#define STRING_LITERAL_STACK_MAX 6

using namespace frontend;

/****************************
 * Library method call resolution
 ****************************/
class LibraryMethodCallSelection {
  LibraryMethod* method;
  std::vector<Expression*> boxed_params;
  std::vector<int> parm_matches;

 public:
  LibraryMethodCallSelection(LibraryMethod* m, std::vector<Expression*>& b) {
    method = m;
    boxed_params = b;
  }

  ~LibraryMethodCallSelection() {
  }

  bool IsValid() {
    for(size_t i = 0; i < parm_matches.size(); ++i) {
      if(parm_matches[i] < 0) {
        return false;
      }
    }

    return true;
  }

  void AddParameterMatch(int p) {
    parm_matches.push_back(p);
  }

  std::vector<int> GetParameterMatches() {
    return parm_matches;
  }

  LibraryMethod* GetLibraryMethod() {
    return method;
  }

  const std::vector<Expression*> GetCallingParameters() {
    return boxed_params;
  }
};

/****************************
 * Picks among the methods that take a call's arguments when one of them
 * boxes or unboxes an argument. A parameter is matched 0 by an argument of
 * its type, 1 by one that converts to it (an Int for a Float, a class for
 * its parent), 2 by one boxed or unboxed to it (an Int for an IntRef, an
 * IntRef for an Int) and 3 by one converted and boxed or unboxed (an Int for
 * a FloatRef). The method chosen fits every argument at least as well as
 * each other method and one argument better.
 *
 * Returns its index, -1 when no method boxes or unboxes (the caller's own
 * rule applies) and -2 when no method is the best.
 ****************************/
template<typename S> int SelectBoxedMatch(const std::vector<S*> &valid)
{
  bool boxes = false;
  for(size_t i = 0; !boxes && i < valid.size(); ++i) {
    const std::vector<int> ranks = valid[i]->GetParameterMatches();
    for(size_t k = 0; k < ranks.size(); ++k) {
      if(ranks[k] > 1) {
        boxes = true;
      }
    }
  }

  if(!boxes) {
    return -1;
  }

  for(size_t i = 0; i < valid.size(); ++i) {
    const std::vector<int> ranks = valid[i]->GetParameterMatches();
    bool best = true;
    for(size_t j = 0; best && j < valid.size(); ++j) {
      if(i == j) {
        continue;
      }
      const std::vector<int> other_ranks = valid[j]->GetParameterMatches();
      bool better = false;
      for(size_t k = 0; best && k < ranks.size() && k < other_ranks.size(); ++k) {
        if(ranks[k] > other_ranks[k]) {
          best = false;
        }
        else if(ranks[k] < other_ranks[k]) {
          better = true;
        }
      }
      if(!better) {
        best = false;
      }
    }

    if(best) {
      return (int)i;
    }
  }

  return -2;
}

class LibraryMethodCallSelector {
  MethodCall* method_call;
  std::vector<LibraryMethodCallSelection*> matches;
  std::vector<LibraryMethodCallSelection*> valid_matches;
  bool is_ambiguous;

 public:
  LibraryMethodCallSelector(MethodCall* c, std::vector<LibraryMethodCallSelection*> &m) {
    method_call = c;
    matches = m;
    is_ambiguous = false;

    // weed out invalid matches
    for(size_t i = 0; i < matches.size(); ++i) {
      if(matches[i]->IsValid()) {
        valid_matches.push_back(matches[i]);
      }
    }
  }

  ~LibraryMethodCallSelector() {
    while(!matches.empty()) {
      LibraryMethodCallSelection* tmp = matches.front();
      matches.erase(matches.begin());
      // delete
      delete tmp;
      tmp = nullptr;
    }
  }

  // two methods fit a boxed or unboxed argument as well as each other
  bool IsAmbiguous() {
    return is_ambiguous;
  }

  std::vector<std::wstring> GetValidMethodNames() {
    std::vector<std::wstring> names;
    for(size_t i = 0; i < valid_matches.size(); ++i) {
      names.push_back(valid_matches[i]->GetLibraryMethod()->GetUserName());
    }

    return names;
  }

  std::vector<LibraryMethod*> GetAlternativeMethods() {
    std::vector<LibraryMethod*> alt_mthds;

    for(size_t i = 0; i < matches.size(); ++i) {
      alt_mthds.push_back(matches[i]->GetLibraryMethod());
    }

    return alt_mthds;
  }

  std::vector<std::wstring> GetAlternativeMethodNames() {
    std::vector<std::wstring> alt_names;

    for(size_t i = 0; i < matches.size(); ++i) {
      alt_names.push_back(matches[i]->GetLibraryMethod()->GetUserName());
    }

    return alt_names;
  }

  LibraryMethod* GetSelection();
};

/****************************
 * Method call resolution
 ****************************/
class MethodCallSelection {
  Method* method;
  std::vector<Expression*> boxed_params;
  std::vector<int> parm_matches;

 public:
  MethodCallSelection(Method* m, std::vector<Expression*> &b) {
    method = m;
    boxed_params = b;
  }

  ~MethodCallSelection() {
  }

  bool IsValid() {
    for(size_t i = 0; i < parm_matches.size(); ++i) {
      if(parm_matches[i] < 0) {
        return false;
      }
    }

    return true;
  }

  void AddParameterMatch(int p) {
    parm_matches.push_back(p);
  }

  std::vector<int> GetParameterMatches() {
    return parm_matches;
  }

  Method* GetMethod() {
    return method;
  }

  const std::vector<Expression*> GetCallingParameters() {
    return boxed_params;
  }
};

class MethodCallSelector {
  MethodCall* method_call;
  std::vector<MethodCallSelection*> matches;
  std::vector<MethodCallSelection*> valid_matches;
  bool is_ambiguous;

 public:
  MethodCallSelector(MethodCall* c, std::vector<MethodCallSelection*> &m) {
    method_call = c;
    matches = m;
    is_ambiguous = false;

    // weed out invalid matches
    for(size_t i = 0; i < matches.size(); ++i) {
      if(matches[i]->IsValid()) {
        valid_matches.push_back(matches[i]);
      }
    }
  }

  ~MethodCallSelector() {
    while(!matches.empty()) {
      MethodCallSelection* tmp = matches.front();
      matches.erase(matches.begin());
      // delete
      delete tmp;
      tmp = nullptr;
    }
  }

  // two methods fit a boxed or unboxed argument as well as each other
  bool IsAmbiguous() {
    return is_ambiguous;
  }

  std::vector<std::wstring> GetValidMethodNames() {
    std::vector<std::wstring> names;
    for(size_t i = 0; i < valid_matches.size(); ++i) {
      names.push_back(valid_matches[i]->GetMethod()->GetUserName());
    }

    return names;
  }

  std::vector<Method*> GetAlternativeMethods() {
    std::vector<Method*> alt_mthds;

    for(size_t i = 0; i < matches.size(); ++i) {
      alt_mthds.push_back(matches[i]->GetMethod());
    }

    return alt_mthds;
  }

  std::vector<std::wstring> GetAlternativeMethodNames() {
    std::vector<std::wstring> alt_names;
    for(size_t i = 0; i < matches.size(); ++i) {
      alt_names.push_back(matches[i]->GetMethod()->GetUserName());
    }

    return alt_names;
  }

  Method* GetSelection();
};

/****************************
 * Trees to decorated trees
 ****************************/
// Where the expression of a string interpolation, "{$expression}", starts in the source: the
// line and column of the character after '{$'. Its tokens and the errors about it are placed
// from here (Scanner::PlaceAt).
struct InterpolationPlace {
  int line;
  int pos;
};

class ContextAnalyzer {
  ParsedProgram* program;
  ParsedBundle* bundle;
  Linker* linker;
  Class* current_class;
  Method* current_method;
  Method* capture_method;
  SymbolTable* current_table;
  SymbolTable* capture_table;
  SymbolTableManager* symbol_table;
  Lambda* capture_lambda;
  // one frame per lambda body being analyzed, outermost first: the lambda, the
  // method it is written in and that method's symbol table. A nested lambda
  // resolves a capture through every enclosing lambda (see ResolveCaptureEntry).
  struct CaptureFrame {
    Lambda* lambda;
    Method* method;
    SymbolTable* table;
  };
  std::vector<CaptureFrame> capture_frames;
  std::pair<Lambda*, MethodCall*> lambda_inferred;
  // the constructor call whose type arguments come from a declared type, and that type
  MethodCall* expected_new_call;
  Type* expected_new_type;
  // constructor calls written as the value of a map literal's entry, with the map's value type (TypeMapLiteral)
  std::map<MethodCall*, Type*> expected_entry_types;
  DiagnosticSink diagnostics;
// the statement, expression or declaration being analyzed: where a name it
  // resolves is written (see CheckAmbiguousUse)
  ParseNode* resolve_site;
  // >0 while a name is resolved in a class other than the one being analyzed
  // (a callee's declarations checked from its caller): that class's own
  // analysis checks the name, in its own scope
  int skip_use_check;
  bool in_use_check;
  // file + '\n' + name -> its candidates through that file's uses
  std::unordered_map<std::wstring, std::vector<std::wstring>> use_candidates;
  std::wstring BundleSuggestion(const std::wstring& name);
  // "Did you mean ...?" for a name no declaration matches: the variables in scope,
  // the classes the program and its libraries define
  std::wstring VariableSuggestion(const std::wstring& name);
  std::wstring ClassSuggestion(const std::wstring& name);
  // the method names of the class a failed call was made on
  std::wstring MethodSuggestion(const std::wstring& name);
  // how a type reads in a message: Int, String, Int[], Vector<Int>
  std::wstring DescribeType(Type* type);
  // how a failed call was made, and what the receiver offers instead
  std::wstring CallDetail(MethodCall* method_call);
  // the class a failed call was made on. An unqualified call is made on the current
  // class; the resolver also tries System.Base, which is not what the caller meant.
  void DiagReceiver(Class*& klass, LibraryClass*& lib_klass);
  // true for an error that only follows from an earlier one: a variable whose type
  // was never resolved because its initializer already failed
  bool IsCascade(SymbolEntry* entry);
  // the variables whose assignment already reported an error
  std::set<std::wstring> poisoned_variables;
  // an error made specific from what the analyzer knows when it is raised
  std::wstring Elaborate(ParseNode* node, const std::wstring& msg);
  // names already reported as undefined classes, so dependent
  // diagnostics about the same name can be suppressed
  std::set<std::wstring> undefined_classes;
std::vector<std::wstring> alt_error_method_names;
  // the call last reported as ambiguous between boxed overloads, and what was said
  MethodCall* ambiguous_call;
  std::wstring ambiguous_call_error;
  std::map<const std::wstring, Type*> type_map;
  std::unordered_set<std::wstring> holder_types;
  std::vector<Class*> anonymous_classes;
  bool main_found;
  bool is_lib;
  int char_str_index;
  int int_str_index;
  int float_str_index;
  int bool_str_index;
  int byte_str_index;
  bool use_static_check;
  int in_loop;
  // inside a 'finally' block: the loop count where it began, innermost last (#1247)
  std::vector<int> finally_loops;
  bool in_assignment;
  // analyzing the target of +=, -= and the like: it must already exist (#1184)
  bool in_operation_assignment = false;
  // one-shot: the next AnalyzeVariable is the target of 'name := value', the
  // only place an undeclared name declares a variable (#1184)
  bool in_assignment_target = false;
  bool in_return;
  // what a type-mismatch error is about, while the check runs: 1 = the assignment
  // to cast_subject, 2 = the return of method cast_subject
  int cast_kind = 0;
  std::wstring cast_subject;
  // the call being resolved and the class it was made on, for the detail of a failed call
  MethodCall* diag_call = nullptr;
  // A call that finds no method in its class is tried on the parent class, and its
  // arguments were analyzed by the attempt before: analyzing them again at each parent
  // made a call nested n deep cost 2^n when its method does not exist. Set for the
  // parent attempt, which takes it (a lambda argument is inferred from the method it
  // is passed to, so those are analyzed again).
  MethodCall* params_analyzed = nullptr;
  bool TakeParamsAnalyzed(MethodCall* method_call);
  // what the look at a run of '+' has found, for the analysis of the addition: see AnalyzeStringConcat
  Expression* probed_operand = nullptr;
  Expression* plain_addition = nullptr;
  // the links of call chains that have been analyzed: see AnalyzeExpressionMethodCall
  struct SettledLink {
    Expression* receiver = nullptr;
    MethodCall* next = nullptr;
    Method* method = nullptr;
    Lambda* lambda = nullptr;
    std::vector<Expression*> arguments;
    std::wstring key;
  };
  std::unordered_map<MethodCall*, SettledLink> settled_links;
  Class* diag_class = nullptr;
  LibraryClass* diag_lib_class = nullptr;
  // the next call analyzed is the same call, tried on a parent of its class: keep the receiver
  bool diag_parent_walk = false;
  // the enum whose array the call being resolved is made on, "" for any other array
  std::wstring enum_array_receiver;
  int expression_depth;
  int nested_call_depth;
  std::set<std::wstring> range_names;

#if defined(_DIAG_LIB) || defined(_MODULE)
  std::vector<Diagnostic> error_diagnostics;
#ifdef _DIAG_LIB
  std::vector<Diagnostic> warning_diagnostics;
  std::vector<Expression*> diagnostic_expressions;
#endif
#endif

  inline void Debug(const std::wstring &msg, const int line_num, int depth) {
    GetLogger() << std::setw(4) << line_num << L": ";
    for(int i = 0; i < depth; ++i) {
      GetLogger() << L"  ";
    }
    GetLogger() << msg << std::endl;
  }

  // returns true if expression is not an array
  bool IsScalar(Expression* expression, bool check_last = true);
  bool IsWholeArray(Expression* expression);

  // returns true if expression is of boolean type
  bool IsBooleanExpression(Expression* expression);

  // returns true if expression is of boolean type
  bool IsEnumExpression(Expression* expression);

  // returns true if expression is of integer or enum type
  bool IsIntegerExpression(Expression* expression);

  // returns true if expression is a character string

  // returns true if expression is a string literal with nothing interpolated or called on it
  bool IsStringConstant(Expression* expression);

  // reports an integer or character select label that has a call on it, or that labels a string select
  void CheckSelectIntegerLabel(Expression* expression, bool is_str_select);

  // returns true if entry static context is not valid
  bool DuplicateParentEntries(SymbolEntry* entry, Class* klass);

  // returns true if this entry is duplicated in parent classes
  inline bool InvalidStatic(SymbolEntry* entry) {
    // a closure copy entry stands in for a local captured by an enclosing
    // method; it lives in closure memory rather than the lambda's frame, so it
    // is neither local nor static, yet referencing it from the (always static)
    // lambda is valid. Both MethodCall overloads of InvalidStatic already make
    // this exemption -- see InvalidStatic(MethodCall*, Method*).
    return current_method->IsStatic() && !entry->IsLocal() && !entry->IsStatic() && !entry->IsClosureEntry();
  }

  // returns true name match a 'Range' class name
  bool IsRangeName(const std::wstring value) {
    return range_names.find(value) != range_names.end();
  }

  // returns true if a duplicate value is found in the list
  bool DuplicateCaseItem(const std::map<INT64_VALUE, StatementList*>& label_statements, INT64_VALUE value);

  // returns true if method static context is not valid
  bool InvalidStatic(MethodCall* method_call, Method* method);
  bool InvalidStatic(MethodCall* method_call, LibraryMethod* lib_method);

  // returns a symbol table entry by name
  SymbolEntry* GetEntry(std::wstring name, bool is_parent = false);
  SymbolEntry* ResolveCaptureEntry(const std::wstring& name, size_t frame_index);
  bool CaptureLambdaSelf(Variable* variable, SymbolEntry* entry);
  SymbolEntry* ResolveCapturedVariable(const std::wstring& name, ParseNode* node, const int depth);

  // returns a symbol table entry by name for a given method
  SymbolEntry* GetEntry(MethodCall* method_call, const std::wstring &variable_name, int depth);
  // what a failed call says when its receiver is a variable that has the name of a class
  std::wstring NameClashDetail(MethodCall* method_call);
  void CheckTypeOfVariable(Variable* variable, Expression* expression);

  // returns a type expression
  Type* GetExpressionType(Expression* expression, int depth);

  // checks for a valid downcast
  bool ValidDownCast(const std::wstring &cls_name, Class* class_tmp, LibraryClass* lib_class_tmp);

  // checks for a valid upcast
  bool ValidUpCast(const std::wstring &to, Class* from_klass);

  // checks for a valid upcast
  bool ValidUpCast(const std::wstring &to, LibraryClass* from_klass);

  // string encodes type
  const std::wstring EncodeType(Type* type);
  std::wstring EncodeResolvedGenerics(Type* type);

  // resolves type reference for class or enum
  inline bool ResolveClassEnumType(Type* type) {
    return ResolveClassEnumType(type, current_class);
  }

  // formats a class type string
  std::wstring FormatTypeString(const std::wstring name);

  // resolves type reference for class or enum
  bool ResolveClassEnumType(Type* type, Class* context_klass);

  // helper function for method call method matching
  bool IsClassEnumParameterMatch(Type* calling_type, Type* method_type);

  // resolve enum reference
  void ResolveEnumCall(LibraryEnum* lib_eenum, const std::wstring &item_name, MethodCall* method_call);

  // get the enum for an expression
  Enum* GetExpressionEnum(Type* type, Expression* expression, int depth);

  // validate character string
  void AnalyzeCharacterStringVariable(SymbolEntry* entry, CharacterString* char_str, const InterpolationPlace& at, int depth);

  // validate character string expression (for interpolated method calls, array access, etc.)
  void AnalyzeCharacterStringExpression(const std::wstring& expr_text, CharacterString* char_str, const InterpolationPlace& at, int depth);

  // validate a single interpolation token: dispatches to format-spec, expression, or variable
  void AnalyzeInterpolatedToken(const std::wstring& token, CharacterString* char_str, const InterpolationPlace& at, int depth);

  // validate an interpolation token carrying a format specifier, e.g. "pi:.2"
  void AnalyzeCharacterStringFormat(const std::wstring& expr_text, const std::wstring& spec_text, CharacterString* char_str, const InterpolationPlace& at, int depth);
  void ProcessError(CharacterString* char_str, const InterpolationPlace& at, const std::wstring& msg);

  // split an interpolation token into expression / format-spec at a top-level ':'
  // (ignores ':' inside parens/brackets/quotes and ternary '?:'); returns true if a spec was found
  bool SplitFormatSpec(const std::wstring& token, std::wstring& expr_out, std::wstring& spec_out);

  // check if token contains expression operators (method call, array access, etc.)
  bool IsComplexExpression(const std::wstring& token);
  bool IsInterpolatedLiteral(const std::wstring& token);

  // checks for sting concatenation
  StringConcat* AnalyzeStringConcat(Expression* expression, int depth);
  StringConcat* MakeStringConcat(Expression* expression, Expression* first, int depth);

  // validate variable cast
  void AnalyzeVariableCast(Type* to_type, Expression* expression);

  // validate parameters for dynamic function
  void AnalyzeVariableFunctionParameters(Type* func_type, ParseNode* node) {
    AnalyzeVariableFunctionParameters(func_type, node, current_class);
  }

  // validate parameters for dynamic function
  // whether a function value of one type can be used as another
  bool FunctionPartFits(Type* to, Type* from);
  bool FunctionTypesFit(Type* to, Type* from);
  std::wstring DescribeFunctionType(Type* type);
  void AnalyzeVariableFunctionParameters(Type* func_type, ParseNode* node, Class* klass);

  // add method parameter
  void AddMethodParameter(MethodCall* method_call, SymbolEntry* entry, int depth);

  // resolve generic type
  Type* ResolveGenericType(Type* generic_type, MethodCall* method_call, Class* klass, LibraryClass* lib_klass, bool is_rtrn);

  Type* ResolveGenericType(Type* type, Expression* expression, Class* left_klass, LibraryClass* lib_left_klass);
  Type* MapReturnGenerics(Type* rtrn, MethodCall* method_call, Class* klass, LibraryClass* lib_klass);
  Type* ResolveGenericParam(Type* param_type, MethodCall* method_call, Class* klass, LibraryClass* lib_klass, bool is_rtrn);

  // validates mapping of generic to concrete types
  void ValidateGenericConcreteMapping(const std::vector<Type*> concrete_types, LibraryClass* lib_klass, ParseNode* node, Class* scope = nullptr);

  void ValidateGenericConcreteMapping(const std::vector<Type*> concrete_types, Class* klass, ParseNode* node, Class* scope = nullptr);

  void ValidateConcretes(Type* from_concrete_type, Type* to_concrete_type, MethodCall* method_call);

  // validates the backing class for a generic deceleration
  void ValidateGenericBacking(Type* type, const std::wstring backing_inf_name, Expression * expression);

  // validate concrete type
  // 'scope' is the class whose type parameters are in view, when that is not
  // current_class: a callee's parameter declarations are checked from its
  // caller (#1182)
  void ValidateConcrete(Type* cls_type, Type* concrete_type, ParseNode* node, const int depth, Class* scope = nullptr);

  // An unqualified name that two 'use'd bundles both declare -- two different
  // classes or enums, program or library -- is a compile error at the site
  // being analyzed (resolve_site); every search below checks for it, so no
  // resolution path can quietly take the first 'use'. A name the current
  // bundle or class declares, or one already qualified, is not checked.
  void CheckAmbiguousUse(const std::wstring &name);
  // an enum another class of the current bundle declares, by its short name
  Enum* SearchBundleClassEnums(const std::wstring &eenum_name);
  // 'Klass#Name' enums of one bundle by short name, in class order; filled on first use (the loop over every
  // class of the bundle ran once per type lookup, which is quadratic in a bundle's class count)
  std::unordered_map<const void*, std::unordered_map<std::wstring, std::vector<Enum*> > > bundle_enum_cache;
  // the error for an ambiguous name and its "'Bundle.Name' (where)" candidates
  std::wstring AmbiguousUseMessage(const std::wstring &name, const std::vector<std::wstring> &candidates);
  // the named bundle declared in 'file_name' around 'line_num', or null
  ParsedBundle* GetBundleAt(const std::wstring &file_name, int line_num);
  // an alias's member types, resolved in the alias's bundle and file
  void ResolveAliasTypes(Alias* alias);
  void ResolveAliasType(Type* type, const std::wstring &file_name);
  // the bundle a program class is declared in
  ParsedBundle* GetClassBundle(Class* klass);
  // ... when that class is not the one being analyzed; otherwise null
  ParsedBundle* OtherClassBundle(Class* klass) {
    return klass && klass != current_class ? GetClassBundle(klass) : nullptr;
  }
  // the class whose scope a type declared in 'klass' (a callee) resolves in:
  // 'klass', except for one of its type parameters, which resolved as the
  // callee's would be renamed to its bound on the callee's own declaration
  Class* DeclaredTypeContext(Type* type, Class* klass) {
    if(klass && !(klass->HasGenerics() && klass->GetGenericClass(type->GetName()))) {
      return klass;
    }
    return current_class;
  }
  // the distinct classes and enums 'name' reaches through the uses of 'file_name'
  const std::vector<std::wstring>& UseCandidates(const std::wstring &name, const std::wstring &file_name);

  // the linker's class and enum searches, with the check above
  LibraryClass* SearchLibraryClasses(const std::wstring &name, const std::vector<std::wstring> &uses) {
    CheckAmbiguousUse(name);
    return linker->SearchClassLibraries(name, uses);
  }

  LibraryEnum* SearchLibraryEnums(const std::wstring &name, const std::vector<std::wstring> &uses) {
    CheckAmbiguousUse(name);
    return linker->SearchEnumLibraries(name, uses);
  }

  // finds the first class match; note multiple matches may exist
  Class* SearchProgramClasses(const std::wstring &klass_name);

  // finds the first enum match; note multiple matches may exist
  Enum* SearchProgramEnums(const std::wstring &eenum_name);

  // the full name of the enum 'eenum_name' declared in 'klass' or the nearest
  // of its parents ('Bb#Type'), or empty; innermost scope first
  std::wstring SearchScopedEnumName(const std::wstring &eenum_name, Class* klass);

  inline std::vector<Type*> GetConcreteTypes(MethodCall* method_call) {
    if(!method_call->GetConcreteTypes().empty()) {
      return method_call->GetConcreteTypes();
    }
    else if(method_call->GetEvalType() && method_call->GetEntry()) {
      return method_call->GetEvalType()->GetGenerics();
    }
    else if(method_call->GetEvalType()) {
      return method_call->GetEvalType()->GetGenerics();
    }
    else if(method_call->GetEntry()) {
      return method_call->GetEntry()->GetType()->GetGenerics();
    }

    return std::vector<Type*>();
  }

  // get expanded generic type name
  void AppendGenericNames(std::wstring &type_name, std::vector<Type*> &type_generics) {
    type_name += L'|';
    for(Type* type_generic : type_generics) {
      // get fully qualified name
      ResolveClassEnumType(type_generic);

      if(type_generic->HasGenerics()) {
        std::vector<Type*> type_generics_generics = type_generic->GetGenerics();
        AppendGenericNames(type_name, type_generics_generics);
      }
      type_name += type_generic->GetName() + L'|';
    }
    type_name.pop_back();
  }

  // helper function for program enum searches
  inline bool HasProgramOrLibraryEnum(const std::wstring &n) {
    return SearchProgramEnums(n) || SearchLibraryEnums(n, program->GetLibUses(current_class->GetFileName()));
  }

  // helper function for program class searches
  inline bool HasProgramOrLibraryClass(const std::wstring &n) {
    return SearchProgramClasses(n) || SearchLibraryClasses(n, program->GetLibUses(current_class->GetFileName()));
  }

  // class query by name
  bool GetProgramOrLibraryClass(const std::wstring &cls_name, Class*& klass, LibraryClass* &lib_klass);

  // search and cache class type query
  bool GetProgramOrLibraryClass(Type* type, Class* &klass, LibraryClass* &lib_klass);

  // resolve program or library class name
  std::wstring GetProgramOrLibraryClassName(const std::wstring &n);

  // determines if name equals class
  bool ClassEquals(const std::wstring &left_name, Class* right_klass, LibraryClass* right_lib_klass);

  // string utility functions
  std::wstring ToString(int64_t v) {
    std::wostringstream str;
    str << v;
    return str.str();
  }

  inline bool EndsWith(const std::wstring& value, const std::wstring& ending) {
    if(ending.size() > value.size()) {
      return false;
    }

    return equal(ending.rbegin(), ending.rend(), value.rbegin());
  }

  // string replacement
  std::wstring ReplaceSubstring(std::wstring s, const std::wstring& f, const std::wstring& r);

  void ReplaceAllSubstrings(std::wstring &str, const std::wstring &from, const std::wstring &to);

  // returns true of signature matches holder type
  inline bool IsHolderType(const std::wstring &n) {
    std::unordered_set<std::wstring>::const_iterator result = holder_types.find(n);
    return result != holder_types.end();
  }

  // maps lambda decelerations to parameter list
  ExpressionList* MapLambdaDeclarations(DeclarationList* declarations);

  // error processing
  void ProcessError(const std::wstring& fn, int ln, int lp, const std::wstring& msg);
  void ProcessError(ParseNode* n, const std::wstring& msg);
  // records the error, then throws CompilerFatal with the same located text
  [[noreturn]] void ProcessFatalError(ParseNode* n, const std::wstring& msg);
  void CheckStack(ParseNode* node);
  void ProcessWarning(ParseNode* n, const std::wstring& msg);
  void ProcessErrorAlternativeMethods(std::wstring &message);
  bool ReportJsonLiteralValue(MethodCall* method_call);
  bool ReportMapLiteralEntry(MethodCall* method_call);
  void ProcessAmbiguousCall(MethodCall* method_call, const std::vector<std::wstring> &names);
  void ProcessError(const std::wstring &fn, const std::wstring &msg);
  bool CheckErrorsWarnings();

  // context operations
  void AnalyzeEnum(Enum* eenum, const int depth);
  void AnalyzeClass(Class* klass, const int id, const int depth);
  void CheckParent(Class* klass, const int depth);
  void AnalyzeInterfaces(Class* klass, const int depth);
  void AnalyzeGenerics(Class* klass, const int depth);
  void AnalyzeDuplicateClasses(std::vector<ParsedBundle*>& bundles);
  void AnalyzeDuplicateEntries(std::vector<Class*> &classes, const int depth);
  void AddDefaultParameterMethods(ParsedBundle* bundle, Class* klass, Method* method);
  void GenerateParameterMethods(ParsedBundle* bundle, Class* klass, Method* method);
  void GenerateNamedForwarders(ParsedBundle* bundle, Class* klass, Method* method);
  void GenerateMaskForwarder(ParsedBundle* bundle, Class* klass, Method* method);
  Expression* NamedPlaceholder(Type* type, Expression* at);
  bool BindNamedLibraryArguments(LibraryClass* klass, MethodCall* method_call, const int depth);
  bool MapNamedArguments(Method* method, const std::vector<std::wstring> &shape, std::vector<size_t> &order, std::wstring &error);
  std::wstring NamedForwarderName(const std::wstring &name, const std::vector<size_t> &order);
  std::wstring ParameterNames(Method* method);
  bool BindNamedArguments(Class* klass, MethodCall* method_call);
  void AnalyzeArrayClassCast(Type* left, Type* right, Expression* expression, const int depth);
  void AnalyzeMethods(Class* klass, const int depth);
  bool AnalyzeVirtualMethods(Class* impl_class, Class* lib_parent, const int depth);
  bool AnalyzeVirtualMethods(Class* impl_class, LibraryClass* lib_parent, const int depth);
  void AnalyzeVirtualMethod(Class* impl_class, MethodType impl_mthd_type, Type* impl_return,
                            bool impl_is_static, bool impl_is_virtual, Method* virtual_method);
  void AnalyzeVirtualMethod(Class* impl_class, MethodType impl_mthd_type, Type* impl_return,
                            bool impl_is_static, bool impl_is_virtual, LibraryMethod* virtual_method);
  bool AnalyzeReturnPaths(StatementList* statement_list, const int depth);
  bool AnalyzeDeadReturns(StatementList* statement_list, const int depth);
  bool AnalyzeReturnPaths(If* if_stmt, bool nested, const int depth);
  bool AnalyzeReturnPaths(Select* select_stmt, const int depth);
  void AnalyzeMethod(Method* method, const int depth);
  void CheckUnreferencedVariables(Method* method);
  void AnalyzeStatements(StatementList* statements, const int depth);
  void AnalyzeStatement(Statement* statement, const int depth);
  void AnalyzeIndices(ExpressionList* indices, const int depth);
  void AnalyzeExpressions(ExpressionList* parameters, const int depth);
  void AnalyzeExpression(Expression* expression, const int depth);
  void AnalyzeLambda(Lambda* param1, const int depth);
  Expression* WrapBareLambdaInFuncRef(Expression* expression, Type* expected, const int depth);
  Expression* WrapMethodReferenceInFuncRef(Expression* expression, Type* expected, const int depth);
  Expression* WrapCollectionLiteral(Expression* expression, Type* expected, const int depth);
  MethodCall* MapLiteralConstructor(Expression* expression);
  void TypeMapLiteral(Expression* expression, Type* expected);
  bool DerivedFuncRefLambdaArg(MethodCall* lambda_inferred_call, Type* resolved_param);
  Type* ResolveAlias(const std::wstring& name, const std::wstring& fn, int ln, int lp);
  Type* ResolveAlias(const std::wstring& name, ParseNode* node) {
    return ResolveAlias(name, node->GetFileName(), node->GetLineNumber(), node->GetLinePosition());
  }
  LibraryMethod* DerivedLambdaFunction(std::vector<LibraryMethod*>& alt_mthds);
  Method* DerivedLambdaFunction(std::vector<Method*>& alt_mthds);
  void BuildLambdaFunction(Lambda* lambda, Type* lambda_type, const int depth);
  bool HasInferredLambdaTypes(const std::wstring lambda_name);
  void CheckLambdaInferredTypes(MethodCall* method_call, int depth);
  void AnalyzeVariable(Variable* variable, SymbolEntry* entry, const int depth);
  void AnalyzeVariable(Variable* variable, const int depth);
  void AnalyzeEnumCall(MethodCall* method_call, bool regress, const int depth);
  void AnalyzeCharacterString(CharacterString* char_str, const int depth);
  void AnalyzePromptHole(MethodCall* method_call, const int depth);
  void AnalyzeConditional(Cond* conditional, const int depth);
  void AnalyzeSequence(SequenceExpression* sequence, const int depth);
  void AnalyzeTryIntrinsic(MethodCall* method_call, Expression* expression, const int depth);
  void AnalyzeLinkCast(MethodCall* method_call, const int depth);
  void AnalyzeOtherwiseIntrinsic(MethodCall* method_call, Expression* expression, const int depth);
  void AnalyzeStaticArray(StaticArray* array, const int depth);
  void AnalyzeDynamicArray(StaticArray* array, const int depth);
  void AnalyzeJaggedAccess(Variable* variable, Type* array_type, const int depth);
  void AnalyzeCast(Expression* expression, const int depth);
  Type* OwnValueType(Expression* expression, bool &is_array);
  void CheckConversion(Expression* expression);
  bool CheckOperationAssignment(Assignment* assignment, Expression* expression, StatementType type, const int depth);
  void AnalyzeClassCast(Type* left, Expression* expression, const int depth);
  void AnalyzeClassCast(Type* left, Type* right, Expression* expression, bool generic_check, const int depth);
  bool CheckGenericEqualTypes(Type* left, Type* right, Expression* expression, bool check_only = false, bool left_is_target = true);
  void CheckImplicitDeclaration(Variable* variable, bool is_target);
  void AnalyzeAssignment(Assignment * assignment, StatementType type, const int depth);
  void AnalyzeAssignmentBody(Assignment * assignment, StatementType type, const int depth);
  void AnalyzeSimpleStatement(SimpleStatement* simple, const int depth);
  void AnalyzeIf(If* if_stmt, const int depth);
  void AnalyzeDoWhile(DoWhile* do_while_stmt, const int depth);
  void AnalyzeWhile(While* while_stmt, const int depth);
  void AnalyzeSelect(Select* select_stmt, const int depth);
  void AnalyzeSelectSubjectEnum(Expression* expression, Enum*& eenum, LibraryEnum*& lib_eenum);
  void AnalyzeSelectCoverage(Select* select_stmt, Enum* eenum, LibraryEnum* lib_eenum);
  void AnalyzeSelectValues(Select* select_stmt, const int depth);
  void AnalyzeCritical(CriticalSection* mutex, const int depth);
  void AnalyzeTry(Try* try_stmt, const int depth);
  void AnalyzeUsing(Using* using_stmt, const int depth);
  void AnalyzeFor(For* for_stmt, const int depth);
  void AnalyzeReturn(Return* rtrn, const int depth);
  void AnalyzeLeaving(Leaving* leaving_stmt, const int depth);
  Expression* AnalyzeRightCast(Variable* variable, Expression* expression, bool is_scalar, const int depth);
  Expression* AnalyzeRightCast(Type* left, Expression* expression, bool is_scalar, const int depth);
  bool HasIntegralCast(Expression* expression);
  Expression* AnalyzeRightCast(Type* left, Type* right, Expression* expression, bool is_scalar, const int depth);
  Expression* BoxExpression(Type* type, Expression* expression, int depth);
  Expression* UnboxingExpression(Type* right, Expression* expression, bool is_cast, int depth);
  void AnalyzeCalculation(CalculatedExpression* expression, const int depth);
  void AnalyzeCalculationOperands(CalculatedExpression* expression, const int depth);
  void AnalyzeCalculationCast(CalculatedExpression* expression, const int depth);
  bool UnboxingCalculation(Type* type, Expression* expression, CalculatedExpression* calc_expression, bool set_left, const int depth);
  // a holder (IntRef, FloatRef, BoolRef, CharRef, ByteRef) where a primitive is wanted, and the reverse
  bool HolderPrimitive(Type* type, EntryType &primitive);
  bool PrimitiveConverts(EntryType to, EntryType from);
  int BoxingRank(Type* method_type, Expression* expr_param, const int depth);
  Expression* UnboxAs(Type* to_type, Expression* last, bool integral_only, bool &unboxed, const int depth);
  Expression* UnboxCondition(Expression* expression, const int depth);
  void UnboxedArgument(MethodCall* method_call, const size_t index, Expression* argument, Type* parameter, Expression* unboxed);
  // an argument's types before a method is tried against it
  struct ArgumentTypes {
    Expression* expression;
    Type* base_type;
    Type* eval_type;
    Type* cast_type;
    Class* to_class;
    LibraryClass* to_lib_class;
  };
  std::vector<ArgumentTypes> SaveArgumentTypes(const std::vector<Expression*> &arguments);
  void RestoreArgumentTypes(const std::vector<ArgumentTypes> &saved);
  MethodCall* BoxUnboxingReturn(Type* to_type, Expression* from_expr, const int depth);
  void AnalyzeDeclaration(Declaration * declaration, Class * klass, const int depth);
  // checks for method calls, which includes new array and object allocation
  void AnalyzeExpressionMethodCall(Expression* expression, const int depth);
  void AnalyzeChainLink(Expression* expression, MethodCall* method_call, const int depth);
  std::wstring LinkKey(Expression* expression, MethodCall* method_call);
  bool IsLinkSettled(Expression* expression, MethodCall* method_call);
  void SettleLink(Expression* expression, MethodCall* method_call);
  bool AnalyzeExpressionMethodCall(SymbolEntry* entry, std::wstring &encoding, Class* &klass, LibraryClass* &lib_klass);
  bool AnalyzeExpressionMethodCall(Expression* expression, std::wstring &encoding, Class* &klass, LibraryClass* &lib_klass, bool &is_enum_call);
  bool AnalyzeExpressionMethodCall(Type* type, const int dimension, std::wstring &encoding, Class* &klass, LibraryClass* &lib_klass, bool &is_enum_call);
  void AnalyzeMethodCall(MethodCall* method_call, const int depth);
  void AnalyzeCallIndices(MethodCall* method_call, const int depth);
  void AnalyzeNewArrayCall(MethodCall* method_call, const int depth);
  void AnalyzeParentCall(MethodCall* method_call, const int depth);
  void RogueReturn(MethodCall* method_call);
  LibraryClass* AnalyzeLibraryMethodCall(MethodCall* method_call, std::wstring &encoding, const int depth);
  Class* AnalyzeProgramMethodCall(MethodCall* method_call, std::wstring &encoding, const int depth);
  void AnalyzeMethodCall(Class* klass, MethodCall* method_call, bool is_expr, std::wstring &encoding, const int depth);
  void AnalyzeMethodCall(LibraryClass* klass, MethodCall* method_call, bool is_expr, std::wstring &encoding, bool is_parent, const int depth);
  void AnalyzeMethodCall(LibraryMethod* lib_method, MethodCall* method_call, bool is_virtual, bool is_expr, const int depth);
  std::wstring EncodeMethodCall(ExpressionList * calling_params, const int depth);
  Method* ResolveMethodCall(Class* klass, MethodCall* method_call, const int depth, Type* receiver = nullptr);
  LibraryMethod* ResolveMethodCall(LibraryClass* klass, MethodCall* method_call, const int depth, Type* receiver = nullptr);
  Type* ReceiverParameterType(const std::wstring &encoding);
  bool IsGenericMethod(Method* method);
  bool UnifyMethodGeneric(Type* param, Type* arg, int arg_dimension, std::map<std::wstring, Type*> &bindings,
                          std::map<std::wstring, std::wstring> &bounds, std::wstring &error);
  bool InferMethodGenerics(Method* method, const std::vector<Expression*> &arguments,
                           std::map<std::wstring, Type*> &bindings, std::wstring &error, const int depth);
  Type* SubstituteMethodGenerics(Type* type, const std::map<std::wstring, Type*> &bindings);
  bool InferLibraryMethodGenerics(LibraryMethod* method, const std::vector<Expression*> &arguments, const size_t offset,
                                  std::map<std::wstring, Type*> &bindings, std::wstring &error, const int depth);
  Type* BoxedBindingType(Type* type);
  // type arguments a constructor call leaves out
  void ExpectNewType(Expression* expression, Type* type, bool is_element);
  Type* WrittenTypeArgument(Type* type);
  bool UnifyClassGeneric(Type* param, Type* arg, int arg_dimension, Class* klass, LibraryClass* lib_klass,
                         std::vector<Type*> &bindings, std::wstring &error);
  void MarkAssertedArguments(MethodCall* method_call, Type* rtrn, Class* klass, LibraryClass* lib_klass);
  Type* SubstituteClassGenerics(Type* param, Class* klass, LibraryClass* lib_klass, const std::vector<Type*> &bindings);
  bool ArgumentMayFit(Type* param, Type* arg, int arg_dimension, Expression* argument, Class* klass);
  bool GenericArgumentsMayFit(Type* param, Type* arg, Class* klass, LibraryClass* lib_klass, Class* context);
  bool GenericArgumentMayFit(Type* param_argument, Type* argument_argument, GenericVariance variance, Class* context);
  bool InferNewTypeArguments(Class* klass, LibraryClass* lib_klass, MethodCall* method_call, const int depth);
  Type* SubstituteAlong(Type* original, Type* resolved, const std::map<std::wstring, Type*> &bindings);
  Type* LambdaResultType(Lambda* lambda);
  bool ResolveConcatToString(const std::wstring &cls_name, Method* &method, LibraryMethod* &lib_method);
  bool IsReceiverParameter(Type* parameter, Type* receiver);
  int MatchCallingParameter(Expression* calling_param, Type* method_type, Class* klass, LibraryClass* lib_klass, const int depth);
  std::wstring EncodeFunctionType(std::vector<Type*> func_params, Type* func_rtrn);
  std::wstring EncodeFunctionReference(ExpressionList* calling_params, const int depth);
  void AnalyzeVariableFunctionCall(MethodCall* method_call, const int depth);
  void AnalyzeFunctionValueCall(MethodCall* method_call, SymbolEntry* entry, const std::wstring& call_name, const int depth);
  void AnalyzeCurriedCall(Expression* expression, MethodCall* method_call, const int depth);
  void AnalyzeFunctionReference(Class* klass, MethodCall* method_call, std::wstring &encoding, const int depth);
  void AnalyzeFunctionReference(LibraryClass* klass, MethodCall* method_call, std::wstring &encoding, const int depth);

 public:
  ContextAnalyzer(ParsedProgram* p, std::wstring lib_path, bool l) {
    program = p;
    is_lib = l;
    main_found = false;
    bundle = nullptr;
    current_class = nullptr;
    current_method = nullptr;
    resolve_site = nullptr;
    ambiguous_call = nullptr;
    expected_new_call = nullptr;
    expected_new_type = nullptr;
    skip_use_check = 0;
    in_use_check = false;
    // initialize linker
    linker = new Linker(lib_path);
    program->SetLinker(linker);
    char_str_index = int_str_index = bool_str_index = byte_str_index = float_str_index= 0;
    in_loop = nested_call_depth = 0;
    in_assignment = in_return = use_static_check = false;
    expression_depth = 0;

    // setup type map
    type_map[L"Byte"] = TypeFactory::Instance()->MakeType(frontend::BYTE_TYPE, L"System.Byte");
    type_map[L"Char"] = TypeFactory::Instance()->MakeType(frontend::CHAR_TYPE, L"System.Char");
    type_map[L"Int"] = TypeFactory::Instance()->MakeType(frontend::INT_TYPE, L"System.Int");
    type_map[L"Float"] = TypeFactory::Instance()->MakeType(frontend::FLOAT_TYPE, L"System.Float");
    type_map[L"Bool"] = TypeFactory::Instance()->MakeType(frontend::BOOLEAN_TYPE, L"System.Bool");
    type_map[L"String"] = TypeFactory::Instance()->MakeType(CLASS_TYPE, L"System.String");

    // type holders
    holder_types.insert(L"System.BoolRef");
    holder_types.insert(L"System.ByteRef");
    holder_types.insert(L"System.CharRef");
    holder_types.insert(L"System.IntRef");
    holder_types.insert(L"System.FloatRef");

    range_names.insert(L"System.CharRange");
    range_names.insert(L"System.IntRange");
    range_names.insert(L"System.FloatRange");
    range_names.insert(L"CharRange");
    range_names.insert(L"IntRange");
    range_names.insert(L"FloatRange");

    capture_method = nullptr;
    capture_table = nullptr;
    capture_lambda = nullptr;
  }

  ~ContextAnalyzer() {
    delete linker;
    linker = nullptr;
  }

  bool Analyze() {
    return Analyze(false);
  }
  bool Analyze(bool is_lib);

#ifdef _MODULE
  std::vector<std::wstring> GetErrors();
#endif

  //
  // diagnostics operations
  //
#ifdef _DIAG_LIB


  SymbolTableManager* MethodTables(Method* method);

  bool GetCompletion(ParsedProgram* program, Method* method, const std::wstring var_str, const std::wstring mthd_str,
                     const int line_num, const int line_pos, std::vector<std::pair<int, std::wstring> >& found_completion);

  void GetCompletionMethods(MethodCall* mthd_call, const std::wstring mthd_str, std::set<std::wstring> unique_names, std::vector<std::pair<int, std::wstring> >& found_completion);

  void GetCompletionEnumItems(ParsedProgram* program, Class* context_klass, const std::wstring& var_str, const std::wstring& mthd_str,
                              std::set<std::wstring>& unique_names, std::vector<std::pair<int, std::wstring> >& found_completion);

  void FindCompletionMethods(Class* klass, LibraryClass* lib_klass, const std::wstring mthd_str, std::vector<Method*>& found_methods, std::vector<LibraryMethod*>& found_lib_methods);

  bool GetSignature(Method* method, const std::wstring var_str, const std::wstring mthd_str, std::vector<Method*>& found_methods, std::vector<LibraryMethod*>& found_lib_methods);
  void FindSignatureClass(Type* type, const std::wstring mthd_str, Class* context_klass, std::vector<Method*>& found_methods, std::vector<LibraryMethod*>& found_lib_methods, bool is_completion);
  void FindSignatureMethods(Class* klass, LibraryClass* lib_klass, const std::wstring mthd_str, std::vector<Method*>& found_methods, std::vector<LibraryMethod*>& found_lib_methods);

  std::vector<Expression*> FindExpressions(Method* method, const int line_num, const int line_pos, bool& is_var, bool& is_cls);
  Declaration* FindDeclaration(Class* klass, const int line_num, const int line_pos);

  bool GetDeclaration(Method* method, const int line_num, const int line_pos, std::wstring& found_name, int& found_line, int& found_start_pos, int& found_end_pos);

  bool GetHover(Method* method, const int line_num, const int line_pos, std::wstring& found_name, int& found_line, int& found_start_pos, int& found_end_pos,
                Expression* &found_expression, SymbolEntry* &found_entry);

  bool GetDefinition(Method* &method, const int line_num, const int line_pos, std::wstring& found_name, int& found_line, int& found_start_pos, int& found_end_pos,
                     Class*& klass, Enum*& eenum, EnumItem*& eenum_item);
  bool GetDefinition(Class* klass, const int line_num, const int line_pos, Class*& found_klass);

  bool LocateExpression(Method* method, const int line_num, const int line_pos, Expression*& found_expression, std::wstring& found_name, bool& is_alt, std::vector<Expression*>& all_expressions);
  bool LocateExpression(Class* klass, const int line_num, const int line_pos, Expression*& found_expression, std::wstring& found_name, bool& is_alt, std::vector<Expression*>& all_expressions);

  void GetMethodCallExpressions(const int line_num, const int line_pos, bool &is_var, std::vector<Expression*> &matched_expressions);

#endif
  //
  // end: diagnostics operations
  //
};
