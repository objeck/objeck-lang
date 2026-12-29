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
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRAN.TIES, INCLUDING, BUT NOT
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

#include <climits>
#include "context.h"
#include "linker.h"
#include "parser.h"
#include "../shared/instrs.h"

namespace {
  // sets a pointer for a scope (when given one) and restores it on every
  // return: the node being analyzed, where a name it resolves is written
  // (ContextAnalyzer::CheckAmbiguousUse), or the bundle a name resolves in
  template<class T> struct PointerScope {
    T*& slot;
    T* saved;

    PointerScope(T*& s, T* n) : slot(s), saved(s) {
      if(n) {
        slot = n;
      }
    }

    ~PointerScope() {
      slot = saved;
    }
  };
  typedef PointerScope<ParseNode> ResolveSiteScope;

  // counts a scope in, and out on every return
  struct CountScope {
    int& count;
    const bool on;

    CountScope(int& c, bool o) : count(c), on(o) {
      if(on) {
        ++count;
      }
    }

    ~CountScope() {
      if(on) {
        --count;
      }
    }
  };

  // A name written in a class other than the one being analyzed -- a callee's
  // declared parameter or return type, an interface's return type -- resolves
  // in that class's bundle, where a name the bundle declares wins. Its
  // ambiguity check is left to that class's own analysis, in its own file.
  struct OtherClassScope {
    CountScope skip;
    PointerScope<ParsedBundle> bundle;

    OtherClassScope(int& skip_count, ParsedBundle*& bundle_slot, ParsedBundle* other_bundle) :
      skip(skip_count, other_bundle != nullptr), bundle(bundle_slot, other_bundle) {
    }
  };
}

#ifdef _SYSTEM
/****************************
 * Whether a system-library body
 * runs a trap (a trap leaves the
 * method's return value itself)
 ****************************/
static bool HasSystemStatement(StatementList* statement_list)
{
  if(!statement_list) {
    return false;
  }

  const std::vector<Statement*> statements = statement_list->GetStatements();
  for(Statement* statement : statements) {
    if(statement->GetStatementType() == SYSTEM_STMT) {
      return true;
    }
  }

  return false;
}
#endif

/****************************
 * Maps expression type to
 * operator symbol string
 ****************************/
static const std::wstring ExpressionTypeToOperator(ExpressionType type)
{
  switch(type) {
  case ADD_EXPR:
    return L"+";
  case SUB_EXPR:
    return L"-";
  case MUL_EXPR:
    return L"*";
  case DIV_EXPR:
    return L"/";
  case MOD_EXPR:
    return L"%";
  case EQL_EXPR:
    return L"=";
  case NEQL_EXPR:
    return L"<>";
  case LES_EXPR:
    return L"<";
  case GTR_EXPR:
    return L">";
  case LES_EQL_EXPR:
    return L"<=";
  case GTR_EQL_EXPR:
    return L">=";
  case AND_EXPR:
    return L"&";
  case OR_EXPR:
    return L"|";
  case BIT_AND_EXPR:
    return L"and";
  case BIT_OR_EXPR:
    return L"or";
  case BIT_XOR_EXPR:
    return L"xor";
  case SHL_EXPR:
    return L"<<";
  case SHR_EXPR:
    return L">>";
  default:
    return L"?";
  }
}

/****************************
 * Returns short type name
 * from frontend type enum
 ****************************/
static const std::wstring ShortTypeName(frontend::Type* type)
{
  switch(type->GetType()) {
  case BYTE_TYPE:
    return L"Byte";
  case CHAR_TYPE:
    return L"Char";
  case INT_TYPE:
    return L"Int";
  case FLOAT_TYPE:
    return L"Float";
  case BOOLEAN_TYPE:
    return L"Bool";
  case NIL_TYPE:
    return L"Nil";
  case VAR_TYPE:
    return L"Var";
  case FUNC_TYPE:
    return L"Function";
  case CLASS_TYPE:
    return type->GetName();
  default:
    return type->GetName();
  }
}

// Renders a type the way the user wrote it — e.g. "Hash<String, IntRef>" or
// "Vector<Pair<String, IntRef>>[]" — for diagnostics. Recurses through generic
// arguments and appends array dimensions. Used only in error text.
static std::wstring FormatGenericType(frontend::Type* type)
{
  if(!type) {
    return L"<unknown>";
  }
  std::wstring out = ShortTypeName(type);
  if(type->HasGenerics()) {
    out += L'<';
    const std::vector<frontend::Type*> args = type->GetGenerics();
    for(size_t i = 0; i < args.size(); ++i) {
      if(i > 0) {
        out += L", ";
      }
      out += FormatGenericType(args[i]);
    }
    out += L'>';
  }
  for(int i = 0; i < type->GetDimension(); ++i) {
    out += L"[]";
  }
  return out;
}

// Structural equality of two already-resolved (bound-/concrete-substituted)
// generic argument types: same base name, same array dimension, and recursively
// equal type arguments. Replaces the previous approach of building "<Name|Arg>"
// strings and comparing them — same acceptance, but robust to name formatting
// and free of per-comparison string allocation.
static bool StructuralGenericEquals(frontend::Type* a, frontend::Type* b)
{
  if(!a || !b) {
    return a == b;
  }
  if(a->GetName() != b->GetName()) {
    return false;
  }
  if(a->GetDimension() != b->GetDimension()) {
    return false;
  }
  const std::vector<frontend::Type*> a_args = a->GetGenerics();
  const std::vector<frontend::Type*> b_args = b->GetGenerics();
  if(a_args.size() != b_args.size()) {
    return false;
  }
  for(size_t i = 0; i < a_args.size(); ++i) {
    if(!StructuralGenericEquals(a_args[i], b_args[i])) {
      return false;
    }
  }
  return true;
}

/****************************
 * Emits an error
 ****************************/
static bool StartsWith(const std::wstring& text, const wchar_t* prefix);

void ContextAnalyzer::ProcessError(ParseNode* node, const std::wstring &msg)
{
  // what only follows, on the same line, from an error about a call's type
  // arguments that has been reported as that (ProcessPrimaryError)
  if(!primary_error_lines.empty() &&
     primary_error_lines.find(node->GetFileName() + L':' + std::to_wstring(node->GetLineNumber())) != primary_error_lines.end() &&
     (StartsWith(msg, L"Generic size mismatch") || StartsWith(msg, L"Invalid generic to concrete type mismatch") ||
      StartsWith(msg, L"Generic type mismatch for class") || StartsWith(msg, L"Incompatible generic type arguments"))) {
    return;
  }
  // (and that the call is undefined, where the method it names was reported
  // for a type parameter nothing fixes)
  if(node == unbound_reported_node && StartsWith(msg, L"Undefined function/method call")) {
    return;
  }

  diagnostics.Error(node->GetFileName(), node->GetLineNumber(), node->GetLinePosition(), Elaborate(node, msg));
}

/****************************
 * An error that says what is wrong with the type arguments of a call: the
 * mismatches it leaves on its line say the same thing a second time
 ****************************/
void ContextAnalyzer::ProcessPrimaryError(ParseNode* node, const std::wstring &msg)
{
  ProcessError(node, msg);
  primary_error_lines.insert(node->GetFileName() + L':' + std::to_wstring(node->GetLineNumber()));
}

/****************************
 * An error about an interpolation, "{$expression}", at the expression: where it
 * is in the source rather than where its string literal is (for a string of
 * several lines, the last of them).
 ****************************/
void ContextAnalyzer::ProcessError(CharacterString* char_str, const InterpolationPlace& at, const std::wstring& msg)
{
  diagnostics.Error(char_str->GetFileName(), at.line, at.pos, msg);
}

/****************************
 * An analysis that cannot continue: the error is recorded as usual and then
 * thrown, where it used to be recorded and the process ended without printing
 * it. The text is the located form ProcessError stores.
 ****************************/
void ContextAnalyzer::ProcessFatalError(ParseNode* node, const std::wstring& msg)
{
  ProcessError(node, msg);
  throw CompilerFatal(node->GetFileName() + L":(" + ToString(node->GetLineNumber()) + L',' + ToString(node->GetLinePosition()) + L"): " + msg);
}

/****************************
 * Before a pass goes a level down: the
 * tree is refused, not followed, when it is
 * deeper than the stack (see StackIsLow)
 ****************************/
void ContextAnalyzer::CheckStack(ParseNode* node)
{
  if(StackIsLow()) {
    ProcessFatalError(node, STACK_IS_LOW_MESSAGE);
  }
}

/****************************
 * Emits an error
 ****************************/
void ContextAnalyzer::ProcessError(const std::wstring& fn, int ln, int lp, const std::wstring& msg)
{
  diagnostics.Error(fn, ln, lp, msg);
}

/****************************
 * Emits an error
 ****************************/
void ContextAnalyzer::ProcessError(const std::wstring& fn, const std::wstring& msg)
{
  diagnostics.Error(fn, msg);
}

/****************************
 * A bundle that defines an unresolved short class name, when one exists and is
 * not already in scope. "Undefined class: 'Vector'" is most often a missing
 * 'use', and the linker already knows which bundle every library class is in.
 ****************************/
std::wstring ContextAnalyzer::BundleSuggestion(const std::wstring& name)
{
  // an already-qualified name is a different mistake
  if(name.empty() || name.find(L'.') != std::wstring::npos || !linker) {
    return L"";
  }

  std::vector<std::wstring> uses;
  if(current_class) {
    uses = program->GetLibUses(current_class->GetFileName());
  }

  std::set<std::wstring> bundles;
  const std::unordered_map<std::wstring, LibraryClass*>& klasses = linker->GetAllClassesMap();
  for(std::unordered_map<std::wstring, LibraryClass*>::const_iterator iter = klasses.begin(); iter != klasses.end(); ++iter) {
    const std::wstring& full_name = iter->first;
    const size_t dot = full_name.find_last_of(L'.');
    if(dot == std::wstring::npos || full_name.substr(dot + 1) != name) {
      continue;
    }

    // Already used and still unresolved means the bundle is not the problem,
    // so suggesting it would send the reader the wrong way.
    const std::wstring bundle = full_name.substr(0, dot);
    if(std::find(uses.begin(), uses.end(), bundle) == uses.end()) {
      bundles.insert(bundle);
    }
  }

  if(bundles.empty()) {
    return L"";
  }

  std::wstring message = L"\n\t'" + name + L"' is defined in ";
  if(bundles.size() == 1) {
    message += L"bundle '" + *bundles.begin() + L"' -- add: use " + *bundles.begin() + L";";
  }
  else {
    message += L"bundles: ";
    for(std::set<std::wstring>::const_iterator iter = bundles.begin(); iter != bundles.end(); ++iter) {
      if(iter != bundles.begin()) {
        message += L", ";
      }
      message += *iter;
    }
    message += L" -- add a 'use' for the one you want.";
  }

  return message;
}

/****************************
 * Name suggestions: the names that
 * are one slip away from a misspelling
 ****************************/
static std::wstring LowerCase(std::wstring text)
{
  for(size_t i = 0; i < text.size(); ++i) {
    text[i] = (wchar_t)towlower(text[i]);
  }

  return text;
}

// optimal string alignment distance: an insertion, a deletion, a substitution or
// the swap of two neighbours each cost one
static size_t EditDistance(const std::wstring& a, const std::wstring& b)
{
  const size_t n = a.size();
  const size_t m = b.size();
  std::vector<std::vector<size_t> > d(n + 1, std::vector<size_t>(m + 1, 0));
  for(size_t i = 0; i <= n; ++i) {
    d[i][0] = i;
  }
  for(size_t j = 0; j <= m; ++j) {
    d[0][j] = j;
  }

  for(size_t i = 1; i <= n; ++i) {
    for(size_t j = 1; j <= m; ++j) {
      const size_t cost = a[i - 1] == b[j - 1] ? 0 : 1;
      // (std::min) in parentheses: <windows.h> defines min and max as macros
      size_t best = (std::min)((std::min)(d[i - 1][j] + 1, d[i][j - 1] + 1), d[i - 1][j - 1] + cost);
      if(i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) {
        best = (std::min)(best, d[i - 2][j - 2] + 1);
      }
      d[i][j] = best;
    }
  }

  return d[n][m];
}

// every letter of 'shorter' appears in 'longer', in order: how an abbreviation reads
static bool IsSubsequence(const std::wstring& shorter, const std::wstring& longer)
{
  size_t at = 0;
  for(size_t i = 0; i < longer.size() && at < shorter.size(); ++i) {
    if(longer[i] == shorter[at]) {
      at++;
    }
  }

  return at == shorter.size();
}

// up to three of the candidates that a misspelling of 'name' could be, closest first
static std::vector<std::wstring> CloseNames(const std::wstring& name, const std::vector<std::wstring>& candidates)
{
  std::vector<std::pair<size_t, std::wstring> > scored;
  const std::wstring lower_name = LowerCase(name);
  for(size_t i = 0; i < candidates.size(); ++i) {
    const std::wstring& candidate = candidates[i];
    if(candidate.empty() || candidate == name) {
      continue;
    }

    // a name more than three letters longer or shorter is no misspelling or abbreviation of this one
    if(candidate.size() + 3 < name.size() || name.size() + 3 < candidate.size()) {
      continue;
    }

    const std::wstring lower_candidate = LowerCase(candidate);
    size_t score = 100;
    if(lower_candidate == lower_name) {
      score = 0;
    }
    else {
      const size_t longest = (std::max)(name.size(), candidate.size());
      const size_t limit = longest >= 8 ? 3 : longest >= 5 ? 2 : longest >= 3 ? 1 : 0;
      const size_t distance = EditDistance(lower_name, lower_candidate);
      const std::wstring& shorter = lower_name.size() < lower_candidate.size() ? lower_name : lower_candidate;
      const std::wstring& longer = lower_name.size() < lower_candidate.size() ? lower_candidate : lower_name;
      if(distance <= limit) {
        score = distance;
      }
      // an abbreviation: 'cnt' for 'count'
      else if(shorter.size() >= 2 && longer.size() - shorter.size() <= 3 && IsSubsequence(shorter, longer)) {
        score = longer.size() - shorter.size() + 1;
      }
    }

    if(score < 100) {
      scored.push_back(std::make_pair(score, candidate));
    }
  }

  std::sort(scored.begin(), scored.end());
  std::vector<std::wstring> names;
  for(size_t i = 0; i < scored.size() && names.size() < 3; ++i) {
    if(std::find(names.begin(), names.end(), scored[i].second) == names.end()) {
      names.push_back(scored[i].second);
    }
  }

  return names;
}

static std::wstring FormatSuggestion(const std::wstring& name, const std::vector<std::wstring>& names)
{
  if(names.empty()) {
    return L"";
  }

  if(names.size() == 1) {
    if(LowerCase(names[0]) == LowerCase(name)) {
      return L"\n\tDid you mean '" + names[0] + L"'? Names are case-sensitive.";
    }
    return L"\n\tDid you mean '" + names[0] + L"'?";
  }

  std::wstring list;
  for(size_t i = 0; i < names.size(); ++i) {
    list += (i > 0 ? L", '" : L"'") + names[i] + L"'";
  }

  return L"\n\tDid you mean one of: " + list + L"?";
}

// the method name of an encoded 'Class:Method:params' signature
static std::wstring MethodNameOf(const std::wstring& encoded)
{
  const size_t first = encoded.find(L':');
  if(first == std::wstring::npos) {
    return encoded;
  }

  const size_t second = encoded.find(L':', first + 1);
  return encoded.substr(first + 1, second == std::wstring::npos ? std::wstring::npos : second - first - 1);
}

// the name between the first pair of quotes in a message
static std::wstring QuotedName(const std::wstring& msg)
{
  const size_t open = msg.find(L'\'');
  if(open == std::wstring::npos) {
    return L"";
  }

  const size_t close = msg.find(L'\'', open + 1);
  return close == std::wstring::npos ? L"" : msg.substr(open + 1, close - open - 1);
}

static bool StartsWith(const std::wstring& text, const wchar_t* prefix)
{
  return text.compare(0, wcslen(prefix), prefix) == 0;
}

static std::wstring PlainTypeName(const std::wstring& name)
{
  return StartsWith(name, L"System.") ? name.substr(7) : name;
}

// True for a name the compiler wrote and the user did not: the trace and the lambda parameter of a 'model'
// ('prob$trace', 'prob$t'), the pieces of an 'agent' ('agent$b', ...), and the hidden locals of an expression
// ('#index#'). A '$' inside a name and a leading '#' are what no program can spell, so a program's own name
// (even 'prob__total') is never taken for one. The debugger (IsCompilerName in dap.cpp) holds the same rule.
static bool IsCompilerName(const std::wstring& name)
{
  return (!name.empty() && name[0] == L'#') || name.find(L'$', 1) != std::wstring::npos;
}

/****************************
 * The variables in scope that a
 * misspelled name could be
 ****************************/
std::wstring ContextAnalyzer::VariableSuggestion(const std::wstring& name)
{
  std::vector<std::wstring> names;
  const bool wants_field = !name.empty() && name[0] == L'@';

  if(current_table && current_method && !wants_field) {
    const std::wstring prefix = current_method->GetName() + L':';
    const std::vector<SymbolEntry*> entries = current_table->GetEntries();
    for(size_t i = 0; i < entries.size(); ++i) {
      const std::wstring& entry_name = entries[i]->GetName();
      if(StartsWith(entry_name, prefix.c_str())) {
        const std::wstring local = entry_name.substr(prefix.size());
        if(!local.empty() && !IsCompilerName(local) && local[0] != L'@') {
          names.push_back(local);
        }
      }
    }
  }

  if(wants_field && current_class) {
    SymbolTable* table = symbol_table->GetSymbolTable(current_class->GetName());
    if(table) {
      const std::wstring prefix = current_class->GetName() + L':';
      const std::vector<SymbolEntry*> entries = table->GetEntries();
      for(size_t i = 0; i < entries.size(); ++i) {
        const std::wstring& entry_name = entries[i]->GetName();
        if(StartsWith(entry_name, prefix.c_str())) {
          const std::wstring field = entry_name.substr(prefix.size());
          if(!field.empty() && field[0] == L'@') {
            names.push_back(field);
          }
        }
      }
    }
  }

  return FormatSuggestion(name, CloseNames(name, names));
}

/****************************
 * The classes a misspelled
 * class name could be
 ****************************/
std::wstring ContextAnalyzer::ClassSuggestion(const std::wstring& name)
{
  if(name.empty() || name.find(L'.') != std::wstring::npos) {
    return L"";
  }

  std::vector<std::wstring> names;
  if(bundle) {
    const std::vector<Class*> classes = bundle->GetClasses();
    for(size_t i = 0; i < classes.size(); ++i) {
      const std::wstring& full = classes[i]->GetName();
      const size_t dot = full.find_last_of(L'.');
      names.push_back(dot == std::wstring::npos ? full : full.substr(dot + 1));
    }
  }

  if(linker) {
    const std::unordered_map<std::wstring, LibraryClass*>& klasses = linker->GetAllClassesMap();
    for(std::unordered_map<std::wstring, LibraryClass*>::const_iterator iter = klasses.begin(); iter != klasses.end(); ++iter) {
      const std::wstring& full = iter->first;
      const size_t dot = full.find_last_of(L'.');
      names.push_back(dot == std::wstring::npos ? full : full.substr(dot + 1));
    }
  }

  return FormatSuggestion(name, CloseNames(name, names));
}

/****************************
 * The class a failed call was
 * made on
 ****************************/
void ContextAnalyzer::DiagReceiver(Class*& klass, LibraryClass*& lib_klass)
{
  klass = diag_class;
  lib_klass = diag_lib_class;
  if(lib_klass && PlainTypeName(lib_klass->GetName()) == L"Base" && current_class) {
    klass = current_class;
    lib_klass = nullptr;
  }
}

/****************************
 * An error that only follows from
 * an earlier one
 ****************************/
bool ContextAnalyzer::IsCascade(SymbolEntry* entry)
{
  if(!entry) {
    return false;
  }

  if(poisoned_variables.find(entry->GetName()) != poisoned_variables.end()) {
    return true;
  }

  return entry->GetType() && entry->GetType()->GetType() == VAR_TYPE && diagnostics.HasErrors();
}

/****************************
 * The methods of the receiver
 * that a misspelled call could mean
 ****************************/
std::wstring ContextAnalyzer::MethodSuggestion(const std::wstring& name)
{
  Class* receiver_class = nullptr;
  LibraryClass* receiver_lib = nullptr;
  DiagReceiver(receiver_class, receiver_lib);

  std::vector<std::wstring> names;
  if(receiver_class) {
    const std::vector<Method*> methods = receiver_class->GetMethods();
    for(size_t i = 0; i < methods.size(); ++i) {
      names.push_back(MethodNameOf(methods[i]->GetName()));
    }
  }
  else if(receiver_lib) {
    const std::map<const std::wstring, LibraryMethod*>& methods = receiver_lib->GetMethods();
    for(std::map<const std::wstring, LibraryMethod*>::const_iterator iter = methods.begin(); iter != methods.end(); ++iter) {
      names.push_back(MethodNameOf(iter->first));
    }
  }

  return FormatSuggestion(name, CloseNames(name, names));
}

/****************************
 * How a type reads in a message
 ****************************/
std::wstring ContextAnalyzer::DescribeType(Type* type)
{
  if(!type) {
    return L"?";
  }

  std::wstring text;
  switch(type->GetType()) {
  case NIL_TYPE: text = L"Nil"; break;
  case BOOLEAN_TYPE: text = L"Bool"; break;
  case BYTE_TYPE: text = L"Byte"; break;
  case CHAR_TYPE: text = L"Char"; break;
  case INT_TYPE: text = L"Int"; break;
  case FLOAT_TYPE: text = L"Float"; break;
  case CLASS_TYPE: text = PlainTypeName(FormatTypeString(type->GetName())); break;
  case FUNC_TYPE: text = L"function"; break;
  default: text = L"?"; break;
  }

  for(int i = 0; i < type->GetDimension(); ++i) {
    text += L"[]";
  }

  return text;
}

/****************************
 * A failed call: how it was made,
 * and what the receiver offers
 ****************************/
std::wstring ContextAnalyzer::CallDetail(MethodCall* method_call)
{
  const std::wstring name = method_call->GetMethodName();
  if(name.empty()) {
    return L"";
  }

  Class* receiver_class = nullptr;
  LibraryClass* receiver_lib = nullptr;
  DiagReceiver(receiver_class, receiver_lib);

  std::wstring receiver;
  if(receiver_class) {
    receiver = PlainTypeName(receiver_class->GetName());
  }
  else if(receiver_lib) {
    receiver = PlainTypeName(receiver_lib->GetName());
  }

  // how it was called
  std::wstring args;
  ExpressionList* params = method_call->GetCallingParameters();
  if(params) {
    const std::vector<Expression*> expressions = params->GetExpressions();
    // a generated call can pass thousands: name the first few
    const size_t shown = (std::min)(expressions.size(), (size_t)8);
    for(size_t i = 0; i < shown; ++i) {
      args += (i > 0 ? L", " : L"") + DescribeType(expressions[i]->GetEvalType());
    }
    if(expressions.size() > shown) {
      args += L", ... (" + std::to_wstring(expressions.size()) + L" arguments)";
    }
  }

  std::wstring detail = L"\n\tCalled as " + (receiver.empty() ? L"" : receiver + L"->") + name + L"(" + args + L")";

  // the overloads the receiver does have under that name
  std::vector<std::wstring> overloads;
  if(receiver_class) {
    // the receiver's own methods and those it inherits from the program's classes
    for(Class* owner = receiver_class; owner; owner = owner->GetParent()) {
      const std::vector<Method*> methods = owner->GetMethods();
      for(size_t i = 0; i < methods.size(); ++i) {
        if(MethodNameOf(methods[i]->GetName()) == name) {
          overloads.push_back(methods[i]->GetUserName());
        }
      }
    }
  }
  else if(receiver_lib) {
    const std::map<const std::wstring, LibraryMethod*>& methods = receiver_lib->GetMethods();
    for(std::map<const std::wstring, LibraryMethod*>::const_iterator iter = methods.begin(); iter != methods.end(); ++iter) {
      if(MethodNameOf(iter->first) == name) {
        overloads.push_back(iter->second->GetUserName());
      }
    }
  }

  if(!overloads.empty()) {
    detail += L"\n\t" + (receiver.empty() ? L"The" : receiver) + L" has " + std::to_wstring(overloads.size()) +
              (overloads.size() == 1 ? L" method" : L" methods") + L" named '" + name + L"', none of which takes those arguments:";
    for(size_t i = 0; i < overloads.size() && i < 6; ++i) {
      detail += L"\n\t\t" + overloads[i];
    }
    if(overloads.size() > 6) {
      detail += L"\n\t\t...";
    }
  }
  else if(!receiver.empty()) {
    detail += L"\n\t" + receiver + L" has no method named '" + name + L"'" + MethodSuggestion(name);
  }

  return detail;
}

/****************************
 * A name before '->' is a variable before it
 * is a class. When the call then fails, say
 * which of the two was meant
 ****************************/
std::wstring ContextAnalyzer::NameClashDetail(MethodCall* method_call)
{
  std::wstring name = method_call->GetVariableName();
  SymbolEntry* entry = nullptr;
  if(method_call->GetVariable()) {
    name = method_call->GetVariable()->GetName();
    entry = method_call->GetVariable()->GetEntry();
  }
  else if(!name.empty() && !method_call->HasNoVariableReceiver() && current_method) {
    entry = GetEntry(name);
  }

  if(!entry || !entry->GetType() || name.empty() || !HasProgramOrLibraryClass(name)) {
    return L"";
  }

  return L"\n\t'" + name + L"' is the variable (" + DescribeType(entry->GetType()) + L") here, not the class '" + name +
    L"': a variable comes before a class of the same name. Rename the variable to call the class";
}

// what a value in a JSON literal can be (see Parser::ParseJsonObject)
static const wchar_t* const JSON_VALUE_KINDS = L"a String, Int, Float, Bool, Nil, JsonElement, or a nested { } or [ ]";

/****************************
 * Makes an error specific from what
 * the analyzer knows when it raises it
 ****************************/
std::wstring ContextAnalyzer::Elaborate(ParseNode* node, const std::wstring& msg)
{
  if(msg.find(L"Did you mean") != std::wstring::npos) {
    return msg;
  }

  // A Char or Byte among the values of a JSON literal matches the JsonElement
  // overload of the literal's Insert or Add and then fails that cast. The call
  // is the compiler's: the message is about the value.
  const std::wstring json_cast = L"Invalid cast with classes: Data.JSON.JsonElement and ";
  if(StartsWith(msg, json_cast.c_str()) && diag_call && StartsWith(diag_call->GetVariableName(), L"#json_") && diag_call->GetCallingParameters()) {
    const std::vector<Expression*> args = diag_call->GetCallingParameters()->GetExpressions();
    for(size_t i = 0; i < args.size(); ++i) {
      if(node == static_cast<ParseNode*>(args[i])) {
        const std::wstring found = PlainTypeName(msg.substr(json_cast.size(), msg.find(L'\n') == std::wstring::npos ? std::wstring::npos : msg.find(L'\n') - json_cast.size()));
        return std::wstring(diag_call->GetMethodName() == L"Add" ? L"An element of a JSON array is " : L"The value of a JSON member is ") +
          JSON_VALUE_KINDS + L"; this one is " + found;
      }
    }
  }

  // Only the first few errors are ever shown, and a suggestion searches every name in scope:
  // past this many a file of undefined names would spend its time on text nobody reads.
  if(diagnostics.ErrorCount() >= 200) {
    return msg;
  }

  if(StartsWith(msg, L"Undefined variable: '")) {
    return msg + VariableSuggestion(QuotedName(msg));
  }

  if(StartsWith(msg, L"Undefined class: '") || StartsWith(msg, L"Undefined class or interface: '") ||
     StartsWith(msg, L"Undefined class or enum: '")) {
    // the class exists in a bundle that is not in use: that is the answer, not a lookalike
    if(msg.find(L"is defined in bundle") != std::wstring::npos) {
      return msg;
    }
    return msg + ClassSuggestion(QuotedName(msg));
  }

  // This call was reported as ambiguous between boxed overloads
  // (ProcessAmbiguousCall). The paths that go on to look for it elsewhere end
  // by saying that no method takes its arguments, which is not so: they say
  // the same thing again instead, and the repeat is dropped.
  if(StartsWith(msg, L"Undefined function/method call: '") && ambiguous_call &&
     node == static_cast<ParseNode*>(static_cast<Expression*>(ambiguous_call))) {
    return ambiguous_call_error;
  }

  if(StartsWith(msg, L"Undefined function/method call: '") && diag_call &&
     node == static_cast<ParseNode*>(static_cast<Expression*>(diag_call))) {
    std::wstring head = msg;
    while(!head.empty() && head[head.size() - 1] == L'\n') {
      head.erase(head.size() - 1);
    }
    return head + CallDetail(diag_call) + NameClashDetail(diag_call);
  }

  // an operator between a String and a number: say how to convert
  if(StartsWith(msg, L"Invalid operation '") && msg.find(L'\n') == std::wstring::npos) {
    const size_t between = msg.find(L"' between types: ");
    if(between != std::wstring::npos) {
      const std::wstring op = msg.substr(19, between - 19);
      const std::wstring rest = msg.substr(between + 17);
      const size_t split = rest.find(L" and ");
      if(split != std::wstring::npos) {
        const std::wstring left = PlainTypeName(rest.substr(0, split));
        const std::wstring right = PlainTypeName(rest.substr(split + 5));
        const bool left_text = left == L"String";
        const bool right_text = right == L"String";
        const bool left_number = left == L"Int" || left == L"Float" || left == L"Char" || left == L"Byte";
        const bool right_number = right == L"Int" || right == L"Float" || right == L"Char" || right == L"Byte";
        if((left_text && right_number) || (left_number && right_text)) {
          const std::wstring number = left_text ? right : left;
          const std::wstring article = number == L"Int" ? L"an " : L"a ";
          if(op == L"+") {
            return msg + L"\n\t'+' cannot add a String and " + article + number +
                   L". To join them as text, convert the number: value->ToString(); to add numbers, convert the string: text->ToInt() or text->ToFloat()";
          }
          if(op == L"=" || op == L"<>" || op == L"<" || op == L">" || op == L"<=" || op == L">=") {
            return msg + L"\n\t'" + op + L"' cannot compare a String with " + article + number +
                   L". Convert one side to the other's type first: text->ToInt(), text->ToFloat() or number->ToString()";
          }
          return msg + L"\n\t'" + op + L"' cannot be applied to a String and " + article + number +
                 L". Convert the string with text->ToInt() or text->ToFloat(), or the number with number->ToString()";
        }
      }
    }
  }

  // a type mismatch says what was being assigned or returned
  if(cast_kind != 0 && StartsWith(msg, L"Invalid cast with classes: ") && msg.find(L'\n') == std::wstring::npos) {
    const std::wstring rest = msg.substr(27);
    const size_t split = rest.find(L" and ");
    if(split != std::wstring::npos) {
      const std::wstring left = PlainTypeName(rest.substr(0, split));
      const std::wstring right = PlainTypeName(rest.substr(split + 5));
      std::wstring detail;
      // an arm of a 'match' or 'select' used as a value is assigned to a hidden
      // local: the message is about the arms, not about a variable nobody wrote
      const bool is_value_arm = cast_kind == 1 && (StartsWith(cast_subject, L"#match_") || StartsWith(cast_subject, L"#select_"));
      if(is_value_arm) {
        const std::wstring keyword = StartsWith(cast_subject, L"#match_") ? L"match" : L"select";
        detail = L"The arms of a '" + keyword + L"' used as a value agree in type: this one is " + right + L", an earlier one is " + left;
      }
      else if(cast_kind == 1) {
        detail = L"\n\tCannot assign a value of type " + right + L" to '" + cast_subject + L"', which is " + left + L".";
      }
      else {
        detail = L"\n\t" + cast_subject + L" is declared to return " + left + L", but this returns " + right + L".";
      }

      // the conversions the language offers between the common types
      if(left == L"Int" && right == L"String") {
        detail += L"\n\tConvert the string explicitly, as in value->ToInt()";
      }
      else if(left == L"Float" && right == L"String") {
        detail += L"\n\tConvert the string explicitly, as in value->ToFloat()";
      }
      else if(left == L"String" && (right == L"Int" || right == L"Float")) {
        detail += L"\n\tConvert the number explicitly, as in value->ToString()";
      }
      else if((left == L"Int" && right == L"Float") || (left == L"Float" && right == L"Int")) {
        detail += L"\n\tConvert explicitly, as in value->As(" + left + L")";
      }

      if(is_value_arm) {
        return detail;
      }
      return msg + detail;
    }
  }

  return msg;
}

/****************************
 * The identifier behind an expression, when it is a plain variable reference.
 * Empty for anything else, so a caller can fall back to a type-only message.
 ****************************/
static std::wstring NamedVariable(Expression* expr)
{
  if(expr && expr->GetExpressionType() == VAR_EXPR) {
    return static_cast<Variable*>(expr)->GetName();
  }

  return L"";
}

/****************************
 * Formats possible alternative
 * methods
 ****************************/
void ContextAnalyzer::ProcessErrorAlternativeMethods(std::wstring &message)
{
  if(alt_error_method_names.size() > 0) {
    message += L"\n\tPossible alternative(s):\n";
    for(size_t i = 0; i < alt_error_method_names.size(); ++i) {
      message += L"\t\t" + alt_error_method_names[i] + L'\n';
    }
    alt_error_method_names.clear();
  }
}

/****************************
 * A Char or a Byte written as a value in a JSON literal. Neither is a JSON
 * value, a string or a number, until the program says which, and the literal
 * says so (ReportJsonLiteralValue). It is asked of the value itself: either
 * converts to the Int that JsonElement's Insert and Add take, and the call
 * was refused only because a method that does not take the value, the one for
 * a JsonElement, was counted when the method to call was chosen. Returns the
 * value, with the error to give, or nullptr.
 ****************************/
Expression* ContextAnalyzer::JsonLiteralNumberValue(MethodCall* method_call, std::wstring &error)
{
  if(!StartsWith(method_call->GetVariableName(), L"#json_") || !method_call->GetCallingParameters()) {
    return nullptr;
  }

  const std::vector<Expression*> args = method_call->GetCallingParameters()->GetExpressions();
  Expression* value = nullptr;
  if(method_call->GetMethodName() == L"Insert" && args.size() == 2) {
    value = args[1];
  }
  else if(method_call->GetMethodName() == L"Add" && args.size() == 1) {
    value = args[0];
  }
  if(!value) {
    return nullptr;
  }

  // the type at the end of a call chain is the value's
  Expression* last = value;
  while(last->GetMethodCall()) {
    last = last->GetMethodCall();
  }
  Type* type = last->GetCastType() ? last->GetCastType() : last->GetEvalType();
  if(!type || (type->GetType() != CHAR_TYPE && type->GetType() != BYTE_TYPE)) {
    return nullptr;
  }
  // (an element, 'chars[0]' or 'name->ToCharArray()[0]': the type of the
  // variable, or of the call, is the array's. Only an indexed variable was
  // taken for one, and an indexed call's Char went in as its number.)
  if(type->GetDimension() > 0) {
    if(last->GetCastType() || !IsScalar(last, false)) {
      return nullptr;
    }
    type = TypeFactory::Instance()->MakeType(type->GetType());
  }

  error = std::wstring(method_call->GetMethodName() == L"Add" ? L"An element of a JSON array is " : L"The value of a JSON member is ") +
    JSON_VALUE_KINDS + L"; this one is " + DescribeType(type);
  return value;
}

/****************************
 * A member or an element of a JSON literal that no 'Insert' or 'Add' of
 * JsonElement takes. The call on the literal's hidden local is the compiler's;
 * the error is about the name or value the programmer wrote, and is reported
 * there. False when the call is not a JSON literal's.
 ****************************/
bool ContextAnalyzer::ReportJsonLiteralValue(MethodCall* method_call)
{
  if(!StartsWith(method_call->GetVariableName(), L"#json_") || !method_call->GetCallingParameters()) {
    return false;
  }

  // the type at the end of a call chain is the value's
  // (an element, 'names[0]' or 'Names()[0]', is one value: the type of the
  // variable, or of the call, is the array's)
  auto value_type = [this](Expression* expression) {
    while(expression->GetMethodCall()) {
      expression = expression->GetMethodCall();
    }
    Type* type = expression->GetCastType() ? expression->GetCastType() : expression->GetEvalType();
    if(type && type->GetDimension() > 0 && !expression->GetCastType() && IsScalar(expression, false)) {
      type = TypeFactory::Instance()->MakeType(type);
      type->SetDimension(0);
    }
    return type;
  };

  alt_error_method_names.clear();
  const std::wstring kinds = JSON_VALUE_KINDS;
  const std::vector<Expression*> args = method_call->GetCallingParameters()->GetExpressions();
  if(method_call->GetMethodName() == L"Insert" && args.size() == 2) {
    Type* name_type = value_type(args[0]);
    if(!name_type || name_type->GetType() != CLASS_TYPE || name_type->GetDimension() > 0 || name_type->GetName() != L"System.String") {
      ProcessError(args[0], L"The name of a JSON member is a String; this one is " + DescribeType(name_type));
    }
    else {
      ProcessError(args[1], L"The value of a JSON member is " + kinds + L"; this one is " + DescribeType(value_type(args[1])));
    }
    return true;
  }

  if(method_call->GetMethodName() == L"Add" && args.size() == 1) {
    ProcessError(args[0], L"An element of a JSON array is " + kinds + L"; this one is " + DescribeType(value_type(args[0])));
    return true;
  }

  return false;
}

/****************************
 * An entry of a map literal whose key or value the map does not take. The
 * 'Insert' on the literal's hidden local is the compiler's; the error is
 * about the entry the programmer wrote. False when the call is not a map
 * literal's.
 ****************************/
bool ContextAnalyzer::ReportMapLiteralEntry(MethodCall* method_call)
{
  if(!StartsWith(method_call->GetVariableName(), L"#map_") || method_call->GetMethodName() != L"Insert" || !method_call->GetCallingParameters()) {
    return false;
  }

  const std::vector<Expression*> args = method_call->GetCallingParameters()->GetExpressions();
  if(args.size() != 2) {
    return false;
  }

  // the type at the end of a call chain is the value's
  auto value_type = [](Expression* expression) {
    while(expression->GetMethodCall()) {
      expression = expression->GetMethodCall();
    }
    return expression->GetCastType() ? expression->GetCastType() : expression->GetEvalType();
  };

  alt_error_method_names.clear();
  std::wstring wanted;
  SymbolEntry* entry = GetEntry(method_call->GetVariableName());
  if(entry && entry->GetType()) {
    const std::vector<Type*> generics = entry->GetType()->GetGenerics();
    if(generics.size() == 2) {
      wanted = L"An entry of this map literal is " + DescribeType(generics[0]) + L": " + DescribeType(generics[1]) + L"; ";
    }
    else {
      wanted = L"An entry of this map literal is Int: Int; ";
    }
  }
  ProcessError(static_cast<Expression*>(method_call), wanted + L"this one is " + DescribeType(value_type(args[0])) + L": " + DescribeType(value_type(args[1])));

  return true;
}

/****************************
 * More than one method takes a
 * call's arguments once one is
 * boxed or unboxed, and none fits
 * better than the rest
 ****************************/
void ContextAnalyzer::ProcessAmbiguousCall(MethodCall* method_call, const std::vector<std::wstring> &names)
{
  std::wstring message = L"Ambiguous function/method call: '" + method_call->GetMethodName() +
    L"(..)' boxes or unboxes an argument to fit, and more than one method fits as well"
    L"\n\tWrite the conversion ('IntRef->New(..)' or '->Get()') to choose one of:\n";
  for(size_t i = 0; i < names.size(); ++i) {
    message += L"\t\t" + names[i] + L'\n';
  }

  ambiguous_call = method_call;
  ambiguous_call_error = message;
  ProcessError(static_cast<Expression*>(method_call), message);
}

/****************************
 * More than one method takes a call's arguments and none of them is nearer
 * to the arguments than the rest: 'Pick(Mammal, Creature)' and
 * 'Pick(Creature, Mammal)' for two Dogs. None is chosen, and the call is
 * looked for in the parent, which has fewer of them. What it finds there may
 * be one that both of these beat, the parent's 'Pick(Creature, Creature)':
 * the method farthest from the arguments was called because two nearer ones
 * were declared. Such a call is refused, as it is in a class with no parent
 * to look in.
 ****************************/
void ContextAnalyzer::ProcessTiedCall(MethodCall* method_call, const std::vector<std::pair<Method*, LibraryMethod*> > &methods)
{
  std::wstring message = L"Ambiguous function/method call: '" + method_call->GetMethodName() +
    L"(..)': more than one method takes these arguments, and none is closer to them than the rest"
    L"\n\tCast an argument ('->As(..)') to choose one of:\n";
  for(size_t i = 0; i < methods.size(); ++i) {
    message += L"\t\t" + (methods[i].first ? methods[i].first->GetUserName() : methods[i].second->GetUserName()) + L'\n';
  }

  ambiguous_call = method_call;
  ambiguous_call_error = message;
  ProcessError(static_cast<Expression*>(method_call), message);
}

/****************************
 * A method's parameters as its encoded name spells them, without its class:
 * what a method of a parent and the one that declares it again have alike
 ****************************/
static std::wstring MethodSignature(const std::wstring &encoded_name)
{
  const size_t start = encoded_name.find(L':');
  return start == std::wstring::npos ? encoded_name : encoded_name.substr(start);
}

/****************************
 * The search in the parent has ended for a call that more than one method of
 * the class takes, none of them chosen. A method it found is one they beat,
 * or one of them: the parent's 'Far(Mammal, Animal)' that ties with the
 * child's 'Far(Animal, Mammal)' for two Pups was called, the parent having
 * no other. The call is refused. (A function held by a variable, which is no
 * method, is called as before.)
 ****************************/
void ContextAnalyzer::RefuseBeatenByTied(MethodCall* method_call, const std::vector<std::pair<Method*, LibraryMethod*> > &methods, const std::set<std::wstring> &among)
{
  std::wstring found;
  if(method_call->GetMethod()) {
    found = method_call->GetMethod()->GetEncodedName();
  }
  else if(method_call->GetLibraryMethod()) {
    found = method_call->GetLibraryMethod()->GetName();
  }

  if(!found.empty()) {
    ProcessTiedCall(method_call, methods);
  }
}

/****************************
 * Emits an error
 ****************************/
void ContextAnalyzer::ProcessWarning(ParseNode* node, const std::wstring& msg)
{
  diagnostics.Warning(node->GetFileName(), node->GetLineNumber(), node->GetLinePosition(), msg);
}

/****************************
 * Check for errors detected
 * during the contextual
 * analysis process.
 ****************************/
bool ContextAnalyzer::CheckErrorsWarnings()
{
  bool status = true;

  // check and process errors
  if(diagnostics.HasErrors()) {
    // Repeats are dropped before anything is shown (DiagnosticSink).
    const std::vector<Diagnostic> unique_errors = diagnostics.UniqueErrors();
    for(size_t i = 0; i < unique_errors.size(); ++i) {
#if defined(_DIAG_LIB) || defined(_MODULE)
      error_diagnostics.push_back(unique_errors[i]);
#else
      std::wcerr << unique_errors[i].Format() << std::endl;
#endif
    }

#ifdef _DIAG_LIB
    program->SetErrorDiagnostics(error_diagnostics);
#endif

    status = false;
  }

#ifndef _MODULE
  // check and process warnings (once: a compilation made again for its String
  // literals, ParsedProgram::IsStringLiteralRetry, showed them the first time)
  if(diagnostics.HasWarnings() && !program->IsStringLiteralRetry()) {
    const std::vector<Diagnostic> unique_warnings = diagnostics.UniqueWarnings();
    for(size_t i = 0; i < unique_warnings.size(); ++i) {
#ifdef _DIAG_LIB
      warning_diagnostics.push_back(unique_warnings[i]);
#else
      std::wcerr << unique_warnings[i].Format() << std::endl;
#endif
    }

#ifdef _DIAG_LIB
    program->SetWarningDiagnostics(warning_diagnostics);
#endif
  }
#endif

  return status;
}

#ifdef _MODULE
std::vector<std::wstring> ContextAnalyzer::GetErrors()
{
  std::vector<std::wstring> lines;
  for(size_t i = 0; i < error_diagnostics.size(); ++i) {
    lines.push_back(error_diagnostics[i].Format());
  }

  return lines;
}
#endif

/****************************
 * Starts the analysis process
 ****************************/
bool ContextAnalyzer::Analyze(bool is_lib)
{
#ifdef _DEBUG
  GetLogger() << L"\n--------- Contextual Analysis ---------" << std::endl;
#endif

  // Analysis allocates types and nodes (generic instantiations, inferred types,
  // synthesized method calls) that belong to this program, not to whichever one
  // another thread happens to be analyzing (issue #659).
  ScopedProgramFactories scoped_factories(program);
  int class_id = 0;

  // The LSP diags layer re-runs Analyze on every request over the same
  // ParsedProgram. ScopeTable::child_pos advances during scope traversal
  // and never resets — without this, the second walk's NewScope() returns
  // nullptr and lookups silently fail. Reset every cached SymbolTable's
  // iter_ptr now. (This is necessary but not sufficient on its own — the
  // diags layer also needs to keep the previous ContextAnalyzer alive
  // across requests so that Linker-owned LibraryClass/LibraryMethod
  // pointers in the AST don't dangle.)
  std::vector<ParsedBundle*> reset_bundles = program->GetBundles();
  for(size_t i = 0; i < reset_bundles.size(); ++i) {
    SymbolTableManager* mgr = reset_bundles[i]->GetSymbolTableManager();
    if(mgr) {
      mgr->ResetAllIterations();
    }
  }

#ifndef _SYSTEM
  // process libraries classes
  linker->Load(is_lib);
#endif

  // check uses
  const std::wstring file_name = program->GetFileName();
  std::vector<std::wstring> program_uses = program->GetLibUses();
  for(size_t i = 0; i < program_uses.size(); ++i) {
    const std::wstring &name = program_uses[i];
    if(!program->HasBundleName(name) && !linker->HasBundleName(name)) {
      std::wstring message = L"Bundle name '" + name + L"' not defined in program or linked libraries";

      // name the library that would supply it, as an unresolved class already does
      std::vector<std::wstring> supplying;
      try {
        supplying = linker->LibrariesDefiningBundle(name);
      }
      catch(const CompilerFatal&) {
        // a stale library in the path cannot be probed; the undefined bundle is still reported
      }

      if(!supplying.empty()) {
        message += L"\n\tAdd it with '-lib ";
        for(size_t j = 0; j < supplying.size(); ++j) {
          if(j) {
            message += L',';
          }
          message += supplying[j];
        }
        message += L"' (or to \"libs\" in build.json)";
      }

      ProcessError(file_name, message);
    }
  }

  // an alias's member types, in the alias's own bundle
  std::vector<ParsedBundle*> alias_bundles = program->GetBundles();
  for(size_t i = 0; i < alias_bundles.size(); ++i) {
    std::vector<Alias*> aliases = alias_bundles[i]->GetAliases();
    for(size_t j = 0; j < aliases.size(); ++j) {
      ResolveAliasTypes(aliases[j]);
    }
  }

  // resolve alias types
  std::vector<Type*>& types = TypeFactory::Instance()->GetTypes();
  for(size_t i = 0; i < types.size(); ++i) {
    Type* type = types[i];
    if(type->GetType() == ALIAS_TYPE) {
      Type* resloved_type = ResolveAlias(type->GetName(), type->GetFileName(), type->GetLineNumber(), type->GetLinePosition());
      if(resloved_type) {
        type->Set(resloved_type);
      }
    }
  }

  // add methods for default parameters
  std::vector<ParsedBundle*> bundles = program->GetBundles();
  for(size_t i = 0; i < bundles.size(); ++i) {
    ParsedBundle* bundle = bundles[i];
    std::vector<Class*> classes = bundle->GetClasses();
    for(size_t j = 0; j < classes.size(); ++j) {
      Class* klass = classes[j];
      std::vector<Method*> methods = klass->GetMethods();
      for(size_t k = 0; k < methods.size(); ++k) {
        AddDefaultParameterMethods(bundle, klass, methods[k]);
        GenerateNamedForwarders(bundle, klass, methods[k]);
        // a library's callers name its arguments through one mask forwarder (#1244)
        if(is_lib) {
          GenerateMaskForwarder(bundle, klass, methods[k]);
        }
      }
    }
  }
  // re-encode method signatures; i.e. fully expand class names
  for(size_t i = 0; i < bundles.size(); ++i) {
    // methods
    ParsedBundle* bundle = bundles[i];
    std::vector<Class*> classes = bundle->GetClasses();
    for(size_t j = 0; j < classes.size(); ++j) {
      Class* klass = classes[j];
      std::vector<Method*> methods = klass->GetMethods();
      // The encoded name is what a method IS once compiled: a library's calls
      // name their target by it, a virtual call finds its implementation by
      // it, and a library class is read back into a table keyed by it. The
      // parser refuses two methods of one class by their names as written,
      // so two that differ only in spelling got through: 'Mx<T>(x : T)'
      // beside 'Mx(x : Base)' (a type parameter is encoded as its first
      // bound), or 'Mx(x : Dog)' beside 'Mx(x : Pets.Dog)'. From source a
      // direct call still reached the one chosen, though a call through a
      // base class or a function reference reached the first; as a library
      // one of the two was dropped on loading while calls were still numbered
      // for both, and the program was refused at load ("method id out of range").
      std::map<std::wstring, Method*> encoded_names;
      for(size_t k = 0; k < methods.size(); ++k) {
        Method* method = methods[k];
        if(!method->IsLambda()) {
          method->EncodeSignature(klass, program, linker);
          std::pair<std::map<std::wstring, Method*>::iterator, bool> added =
            encoded_names.insert(std::pair<std::wstring, Method*>(method->GetEncodedName(), method));
          if(!added.second) {
            if(IsGenericMethod(method) || IsGenericMethod(added.first->second)) {
              ProcessError(method, L"Method/function already defined or overloaded '" + method->GetName() +
                           L"': its parameters are those of another '" + method->GetName() +
                           L"' once type parameters are replaced by their bounds");
            }
            else {
              ProcessError(method, L"Method/function already defined or overloaded '" + method->GetName() + L"'");
            }
          }
        }
      }
    }

    // aliases
    std::vector<Alias*> aliases = bundle->GetAliases();
    for(size_t j = 0; j < aliases.size(); ++j) {
      aliases[j]->EncodeSignature(program, linker);
    }
  }

  // associate re-encoded method signatures with methods
  for(size_t i = 0; i < bundles.size(); ++i) {
    bundle = bundles[i];
    std::vector<Class*> classes = bundle->GetClasses();
    for(size_t j = 0; j < classes.size(); ++j) {
      Class* klass = classes[j];
      std::wstring parent_name = klass->GetParentName();
#ifdef _SYSTEM
      if(parent_name.size() == 0 && klass->GetName() != SYSTEM_BASE_NAME) {
#else
      if(parent_name.size() == 0) {
#endif
        parent_name = SYSTEM_BASE_NAME;
        klass->SetParentName(SYSTEM_BASE_NAME);
      }

      if(parent_name.size()) {
        // 'from Base' is written in this class: its scope decides an ambiguous name
        ResolveSiteScope site_scope(resolve_site, klass);
        current_class = klass;
        Class* parent = SearchProgramClasses(parent_name);
        current_class = nullptr;
        if(parent) {
          klass->SetParent(parent);
          parent->AddChild(klass);
        }
        else {
          LibraryClass* lib_parent = SearchLibraryClasses(parent_name, program->GetLibUses(klass->GetFileName()));
          if(lib_parent) {
            klass->SetLibraryParent(lib_parent);
            lib_parent->AddChild(klass);
          }
          else {
            ProcessError(klass, L"Cannot inherit from an undefined class type");
          }
        }
      }
    }
  }

  // a method that implements a virtual one with its bounds in another order
  // is encoded as that one is; then the methods are listed by their names
  for(size_t i = 0; i < bundles.size(); ++i) {
    bundle = bundles[i];
    std::vector<Class*> classes = bundle->GetClasses();
    for(size_t j = 0; j < classes.size(); ++j) {
      AdoptVirtualBoundOrder(classes[j]);
    }
  }
  for(size_t i = 0; i < bundles.size(); ++i) {
    bundle = bundles[i];
    std::vector<Class*> classes = bundle->GetClasses();
    for(size_t j = 0; j < classes.size(); ++j) {
      classes[j]->AssociateMethods();
    }
  }

  // process bundles
  bundles = program->GetBundles();
  AnalyzeDuplicateClasses(bundles);

  for(size_t i = 0; i < bundles.size(); ++i) {
    bundle = bundles[i];
    symbol_table = bundle->GetSymbolTableManager();

    // process enums
    std::vector<Enum*> enums = bundle->GetEnums();
    for(size_t j = 0; j < enums.size(); ++j) {
      AnalyzeEnum(enums[j], 0);
    }

    // process classes
    std::vector<Class*> classes = bundle->GetClasses();
    for(size_t j = 0; j < classes.size(); ++j) {
      AnalyzeClass(classes[j], class_id++, 0);
    }

    // check for duplicate instance and class level variables
    AnalyzeDuplicateEntries(classes, 0);

    // process class methods
    for(size_t j = 0; j < classes.size(); ++j) {
      AnalyzeMethods(classes[j], 0);
    }
  }

  // check for entry points
  if(!main_found && !is_lib) {
    ProcessError(program->GetFileName(), L"The 'Main(args)' function was not defined");
  }

#ifdef _DEBUG
  assert(!nested_call_depth);
#endif

  // (no choice of two unrelated classes is left taken for accepted)
  for(Expression* key : pending_choices) {
    auto found = choices.find(key);
    if(found != choices.end() && found->second.pending) {
      ProcessError(key, L"Invalid cast between classes: '" + FormatTypeString(found->second.first_type->GetName()) + L"' and '" +
                   FormatTypeString(found->second.second_type->GetName()) + L"'");
    }
  }
  pending_choices.clear();

  return CheckErrorsWarnings();
}

/****************************
 * The encoded names, less the class, of the virtual methods of a name that
 * a class takes from the classes it derives from and the interfaces it and
 * they implement
 ****************************/
void ContextAnalyzer::CollectVirtualNames(Class* klass, LibraryClass* lib_klass, const std::wstring &method_name,
                                          std::set<std::wstring> &names, std::set<const void*> &seen, bool own)
{
  for(int levels = 0; (klass || lib_klass) && levels < 256; ++levels) {
    if(!seen.insert(klass ? static_cast<const void*>(klass) : static_cast<const void*>(lib_klass)).second) {
      return;
    }

    std::vector<std::wstring> interface_names;
    std::vector<std::wstring> uses;
    if(klass) {
      if(!own) {
        const std::vector<Method*> methods = klass->GetMethods();
        for(size_t i = 0; i < methods.size(); ++i) {
          const std::wstring name = methods[i]->GetEncodedName();
          const size_t start = name.find(L':');
          const size_t end = start == std::wstring::npos ? start : name.find(L':', start + 1);
          if(methods[i]->IsVirtual() && end != std::wstring::npos && name.substr(start + 1, end - start - 1) == method_name) {
            names.insert(name.substr(start));
          }
        }
      }
      interface_names = klass->GetInterfaceNames();
      uses = program->GetLibUses(klass->GetFileName());
    }
    else {
      const std::vector<LibraryMethod*> methods = lib_klass->GetUnqualifiedMethods(method_name);
      for(size_t i = 0; i < methods.size(); ++i) {
        const std::wstring &name = methods[i]->GetName();
        const size_t start = name.find(L':');
        if(methods[i]->IsVirtual() && start != std::wstring::npos) {
          names.insert(name.substr(start));
        }
      }
      interface_names = lib_klass->GetInterfaceNames();
      uses = program->GetLibUses(current_class ? current_class->GetFileName() : L"");
    }

    for(size_t i = 0; i < interface_names.size(); ++i) {
      Class* inf_klass = klass ? SearchProgramClasses(interface_names[i]) : nullptr;
      LibraryClass* inf_lib_klass = inf_klass ? nullptr : SearchLibraryClasses(interface_names[i], uses);
      if(inf_klass || inf_lib_klass) {
        CollectVirtualNames(inf_klass, inf_lib_klass, method_name, names, seen, false);
      }
    }

    // the class it derives from
    if(klass) {
      lib_klass = klass->GetParent() ? nullptr : klass->GetLibraryParent();
      klass = klass->GetParent();
    }
    else {
      lib_klass = lib_klass->GetParentName().empty() ? nullptr : SearchLibraryClasses(lib_klass->GetParentName(), uses);
    }
    own = false;
  }
}

/****************************
 * A type parameter of a method is encoded as its first bound, and a virtual
 * method is implemented by the one of its encoded name. So 'Score<T : Named
 * & Aged>(x : T)' implemented 'Score<U : Aged & Named>(x : U)', the same
 * bounds in another order, was encoded 'Score:o.Aged,' for 'Score:o.Named,'
 * and reported missing. Where a method with two bounds or more on a type
 * parameter has the encoded name of no virtual method it could implement,
 * and has one with another of its bounds standing first, it is encoded with
 * that one (Method::SetEncodedBound). Whether it does implement the virtual
 * method, bound for bound, is checked where every implementation is.
 ****************************/
void ContextAnalyzer::AdoptVirtualBoundOrder(Class* klass)
{
  const std::vector<Method*> methods = klass->GetMethods();
  for(size_t i = 0; i < methods.size(); ++i) {
    Method* method = methods[i];
    if(method->IsLambda() || method->IsVirtual()) {
      continue;
    }

    // the type parameters with a choice of bound
    std::vector<std::pair<std::wstring, size_t> > choices;
    size_t orders = 1;
    const std::map<std::wstring, std::vector<std::wstring> > &all_bounds = method->GetGenericBounds();
    for(std::map<std::wstring, std::vector<std::wstring> >::const_iterator iter = all_bounds.begin(); iter != all_bounds.end(); ++iter) {
      if(iter->second.size() > 1) {
        choices.push_back(std::make_pair(iter->first, iter->second.size()));
        orders *= iter->second.size();
      }
    }
    if(choices.empty() || orders > 256) {
      continue;
    }

    const std::wstring written_name = method->GetEncodedName();
    const size_t start = written_name.find(L':');
    const size_t end = start == std::wstring::npos ? start : written_name.find(L':', start + 1);
    if(end == std::wstring::npos) {
      continue;
    }

    std::set<std::wstring> virtual_names;
    std::set<const void*> seen;
    Class* prev_class = current_class;
    current_class = klass;
    {
      ResolveSiteScope site_scope(resolve_site, klass);
      CollectVirtualNames(klass, nullptr, written_name.substr(start + 1, end - start - 1), virtual_names, seen, true);
    }
    current_class = prev_class;
    if(virtual_names.empty() || virtual_names.find(written_name.substr(start)) != virtual_names.end()) {
      continue;
    }

    bool adopted = false;
    for(size_t order = 1; !adopted && order < orders; ++order) {
      method->ClearEncodedBounds();
      size_t rest = order;
      for(size_t j = 0; j < choices.size(); ++j) {
        if(rest % choices[j].second) {
          method->SetEncodedBound(choices[j].first, rest % choices[j].second);
        }
        rest /= choices[j].second;
      }
      method->EncodeSignature(klass, program, linker);
      const std::wstring name = method->GetEncodedName();
      if(virtual_names.find(name.substr(start)) != virtual_names.end()) {
        // (unless another method of the class has that name already)
        adopted = true;
        for(size_t j = 0; adopted && j < methods.size(); ++j) {
          adopted = methods[j] == method || methods[j]->IsLambda() || methods[j]->GetEncodedName() != name;
        }
      }
    }
    if(!adopted) {
      method->ClearEncodedBounds();
      method->EncodeSignature(klass, program, linker);
    }
  }
}

/****************************
 * Analyzes a class
 ****************************/
void ContextAnalyzer::AnalyzeEnum(Enum* eenum, const int depth)
{
  ResolveSiteScope site_scope(resolve_site, eenum);
#ifdef _DEBUG
  std::wstring msg = L"[enum: name='" + eenum->GetName() + L"']";
  Debug(msg, eenum->GetLineNumber(), depth);
#endif

  // enums are analyzed before any class, so there is no current class: use the enum's own file
  if(!SearchProgramEnums(eenum->GetName()) &&
     !SearchLibraryEnums(eenum->GetName(), program->GetLibUses(eenum->GetFileName()))) {
    ProcessError(eenum, L"Undefined enum: '" + FormatTypeString(eenum->GetName()) + L"'"
                 L"\n\tEnsure the enum is declared or add a 'use' statement for external bundles.");
  }

  if(SearchLibraryClasses(eenum->GetName(), program->GetLibUses(eenum->GetFileName())) ||
     SearchLibraryEnums(eenum->GetName(), program->GetLibUses(eenum->GetFileName()))) {
    ProcessError(eenum, L"Enum '" + FormatTypeString(eenum->GetName()) + L"' defined in program and shared libraries");
  }
}

/****************************
 * Find duplicate classes
 ****************************/
void ContextAnalyzer::AnalyzeDuplicateClasses(std::vector<ParsedBundle*>& bundles)
{
  for(size_t i = 0; i < bundles.size(); ++i) {
    std::vector<Class*> classes = bundles[i]->GetClasses();
    for(size_t j = 0; j < classes.size(); ++j) {
      Class* klass = classes[j];
      for(size_t k = 0; k < bundles.size(); ++k) {
        if(k != i) {
          if(bundles[k]->GetClass(klass->GetName())) {
            ProcessError(klass, L"Class '" + klass->GetName() + L"' defined in another bundle");
          }
        }
      }
    }
  }
}

/****************************
 * Checks for duplicate instance
 * and class level variables
 ****************************/
void ContextAnalyzer::AnalyzeDuplicateEntries(std::vector<Class*> &classes, const int depth)
{
  for(size_t i = 0; i < classes.size(); ++i) {
    // declarations
    Class* klass = classes[i];
    std::vector<Statement*> statements = klass->GetStatements();
    for(size_t j = 0; j < statements.size(); ++j) {
      Declaration* declaration = static_cast<Declaration*>(statements[j]);
      SymbolEntry* entry = declaration->GetEntry();
      if(entry) {
        // duplicate parent
        if(DuplicateParentEntries(entry, klass)) {
          size_t offset = entry->GetName().find(L':');
          if(offset != std::wstring::npos) {
            ++offset;
            const std::wstring short_name = entry->GetName().substr(offset, entry->GetName().size() - offset);
            ProcessError(declaration, L"Declaration name '" + short_name + L"' defined in a parent class");
          }
          else {
            ProcessFatalError(declaration, L"Internal compiler error: Invalid entry name");
          }
        }
      }
    }
  }
}

/****************************
 * Expands and validates methods with
 * default parameters
 ****************************/
void ContextAnalyzer::AddDefaultParameterMethods(ParsedBundle* bundle, Class* klass, Method* method)
{
  // declarations
  std::vector<Declaration*> declarations = method->GetDeclarations()->GetDeclarations();
  if(declarations.size() > 0 && declarations[declarations.size() - 1]->GetAssignment()) {
    bool default_params = true;
    for(int i = (int)declarations.size() - 1; i >= 0; --i) {
      if(declarations[i]->GetAssignment()) {
        if(method->IsVirtual()) {
          ProcessError(method, L"Virtual methods and interfaces cannot contain default parameter values");
          return;
        }

        if(!default_params) {
          ProcessError(declarations[0], L"Only trailing parameters may have default values");
          return;
        }
      }
      else {
        default_params = false;
      }
    }

    GenerateParameterMethods(bundle, klass, method);
  }
}

/****************************
 * Generates alternative methods for
 * method with default parameter values
 ****************************/
void ContextAnalyzer::GenerateParameterMethods(ParsedBundle* bundle, Class* klass, Method* method)
{
  // find initial parameter offset: the first parameter with a default, which may be the
  // first parameter (so 0 cannot mean 'not found', or 'F()' is never generated)
  std::vector<Declaration*> declarations = method->GetDeclarations()->GetDeclarations();
  size_t inital_param_offset = declarations.size();
  for(size_t i = 0; i < declarations.size(); ++i) {
    if(declarations[i]->GetAssignment()) {
      inital_param_offset = i;
      break;
    }
  }

  // build alternative methods
  while(inital_param_offset < declarations.size()) {
    Method* alt_method = TreeFactory::Instance()->MakeMethod(method->GetFileName(), method->GetLineNumber(), method->GetLinePosition(), method->GetEndLineNumber(), method->GetEndLinePosition(),
                                                             method->GetName(), method->GetMethodType(), method->IsStatic(), method->IsNative());
    alt_method->SetReturn(method->GetReturn());

    DeclarationList* alt_declarations = TreeFactory::Instance()->MakeDeclarationList();
    StatementList* alt_statements = TreeFactory::Instance()->MakeStatementList();

    bundle->GetSymbolTableManager()->NewParseScope();

    for(size_t i = 0; i < declarations.size(); ++i) {
      Declaration* declaration = declarations[i]->Copy();
      if(i < inital_param_offset) {
        alt_declarations->AddDeclaration(declaration);
        bundle->GetSymbolTableManager()->CurrentParseScope()->AddEntry(declaration->GetEntry());
      }
      else {
        Assignment* assignment = declaration->GetAssignment();
        assignment->GetVariable()->WasAlt();
        assignment->GetExpression()->SetEvalType(declaration->GetEntry()->GetType(), true);
        alt_statements->AddStatement(assignment);
      }
    }
    inital_param_offset++;

    // set statements
    alt_method->SetStatements(alt_statements);
    alt_method->SetDeclarations(alt_declarations);
    alt_method->SetOriginal(method);
    bundle->GetSymbolTableManager()->PreviousParseScope(alt_method->GetParsedName());

    // add method
    if(!klass->AddMethod(alt_method)) {
      ProcessError(method, L"Method or function already overloaded '" + method->GetUserName() + L"'");
    }
  }
}

/****************************
 * A library method with two or
 * more default values gets a
 * mask forwarder, 'F$m' (#1244,
 * phase 2): every parameter, then
 * an Int whose bit j says the
 * caller gave parameter j. It
 * assigns each default the caller
 * skipped, in the callee's context,
 * and calls the original. One per
 * method, not one per subset: a
 * caller in another binary cannot
 * generate its own.
 ****************************/
void ContextAnalyzer::GenerateMaskForwarder(ParsedBundle* bundle, Class* klass, Method* method)
{
  if(method->IsAlt() || method->IsVirtual()) {
    return;
  }

  std::vector<Declaration*> declarations = method->GetDeclarations()->GetDeclarations();
  int defaults = 0;
  for(size_t i = 0; i < declarations.size(); ++i) {
    if(declarations[i]->GetAssignment()) {
      defaults++;
    }
  }
  if(defaults < 2 || declarations.size() > 62) {
    return;
  }

  const std::wstring forwarder_name = method->GetName() + L"$m";
  Method* forwarder = TreeFactory::Instance()->MakeMethod(method->GetFileName(), method->GetLineNumber(), method->GetLinePosition(),
                                                          method->GetEndLineNumber(), method->GetEndLinePosition(),
                                                          forwarder_name, method->GetMethodType(), method->IsStatic(), method->IsNative());
  forwarder->SetReturn(method->GetReturn());

  DeclarationList* forwarder_declarations = TreeFactory::Instance()->MakeDeclarationList();
  StatementList* forwarder_statements = TreeFactory::Instance()->MakeStatementList();
  std::vector<Declaration*> forwarded_declarations;
  std::vector<Assignment*> forwarded_defaults(declarations.size(), nullptr);

  bundle->GetSymbolTableManager()->NewParseScope();

  // every parameter, scoped to the forwarder so its body can read and set them
  const std::wstring file_name = method->GetFileName();
  const int line_num = method->GetLineNumber();
  const int line_pos = method->GetLinePosition();
  for(size_t i = 0; i < declarations.size(); ++i) {
    const std::wstring scoped = declarations[i]->GetEntry()->GetName();
    const size_t start = scoped.find_last_of(L':');
    const std::wstring bare = start == std::wstring::npos ? scoped : scoped.substr(start + 1);

    SymbolEntry* entry = TreeFactory::Instance()->MakeSymbolEntry(file_name, line_num, line_pos, forwarder_name + L':' + bare,
                                                                  TypeFactory::Instance()->MakeType(declarations[i]->GetEntry()->GetType()),
                                                                  false, true);
    Declaration* declaration = TreeFactory::Instance()->MakeDeclaration(file_name, line_num, line_pos, line_num, line_pos,
                                                                        entry, (Declaration*)nullptr, (Assignment*)nullptr);
    forwarder_declarations->AddDeclaration(declaration);
    bundle->GetSymbolTableManager()->CurrentParseScope()->AddEntry(entry);
    forwarded_declarations.push_back(declaration);
  }

  // the mask
  SymbolEntry* mask_entry = TreeFactory::Instance()->MakeSymbolEntry(file_name, line_num, line_pos, forwarder_name + L":$mask",
                                                                     TypeFactory::Instance()->MakeType(INT_TYPE), false, true);
  forwarder_declarations->AddDeclaration(TreeFactory::Instance()->MakeDeclaration(file_name, line_num, line_pos, line_num, line_pos,
                                                                                  mask_entry, (Declaration*)nullptr, (Assignment*)nullptr));
  bundle->GetSymbolTableManager()->CurrentParseScope()->AddEntry(mask_entry);

  // 'if(($mask and bit) = 0) { p := default; }' for each parameter with a default
  for(size_t i = 0; i < declarations.size(); ++i) {
    Assignment* original = declarations[i]->GetAssignment();
    if(!original) {
      continue;
    }

    const std::wstring scoped = declarations[i]->GetEntry()->GetName();
    const size_t start = scoped.find_last_of(L':');
    const std::wstring bare = start == std::wstring::npos ? scoped : scoped.substr(start + 1);

    Variable* mask = TreeFactory::Instance()->MakeVariable(file_name, line_num, line_pos, L"$mask");
    IntegerLiteral* bit = TreeFactory::Instance()->MakeIntegerLiteral(file_name, line_num, line_pos, ((INT64_VALUE)1) << i);
    CalculatedExpression* masked = TreeFactory::Instance()->MakeCalculatedExpression(file_name, line_num, line_pos, BIT_AND_EXPR, mask, bit);
    IntegerLiteral* zero = TreeFactory::Instance()->MakeIntegerLiteral(file_name, line_num, line_pos, 0);
    CalculatedExpression* skipped = TreeFactory::Instance()->MakeCalculatedExpression(file_name, line_num, line_pos, EQL_EXPR, masked, zero);

    Variable* target = TreeFactory::Instance()->MakeVariable(file_name, line_num, line_pos, bare);
    Assignment* assignment = TreeFactory::Instance()->MakeAssignment(file_name, line_num, line_pos, line_num, line_pos,
                                                                     target, original->GetExpression());
    // the if's block is a scope of its own, as the parser would make it: the
    // analyzer walks a method's scopes in the order they were made
    bundle->GetSymbolTableManager()->CurrentParseScope()->NewParseScope();
    StatementList* then_statements = TreeFactory::Instance()->MakeStatementList();
    then_statements->AddStatement(assignment);
    bundle->GetSymbolTableManager()->CurrentParseScope()->PreviousParseScope();
    forwarder_statements->AddStatement(TreeFactory::Instance()->MakeIf(file_name, line_num, line_pos, line_num, line_pos,
                                                                       skipped, then_statements));
  }

  forwarder->SetStatements(forwarder_statements);
  forwarder->SetDeclarations(forwarder_declarations);
  forwarder->SetOriginal(method);
  forwarder->SetForwardedParameters(forwarded_declarations, forwarded_defaults);
  bundle->GetSymbolTableManager()->PreviousParseScope(forwarder->GetParsedName());

  // one forwarder per original method, so its parsed name cannot repeat; a refusal here is a
  // compiler fault and would otherwise leave callers with a missing method
  if(!klass->AddMethod(forwarder)) {
    ProcessError(method, L"Mask forwarder already defined for '" + method->GetUserName() + L"'");
  }
}

/****************************
 * A parameter's name as written:
 * entries are scoped, e.g.
 * 'Class:Method:name'
 ****************************/
static std::wstring BareParameterName(Declaration* declaration)
{
  if(!declaration || !declaration->GetEntry()) {
    return L"";
  }
  const std::wstring name = declaration->GetEntry()->GetName();
  const size_t start = name.find_last_of(L':');
  return start == std::wstring::npos ? name : name.substr(start + 1);
}

/****************************
 * The method's parameter names,
 * for an error message
 ****************************/
std::wstring ContextAnalyzer::ParameterNames(Method* method)
{
  std::wstring names;
  std::vector<Declaration*> declarations = method->GetDeclarations()->GetDeclarations();
  for(size_t i = 0; i < declarations.size(); ++i) {
    if(i > 0) {
      names += L", ";
    }
    names += BareParameterName(declarations[i]);
  }
  return names.empty() ? L"none" : names;
}

/****************************
 * Maps a call's argument shape
 * ("" for each positional argument,
 * then the names written) onto a
 * method's parameters: 'order' is
 * the parameter each argument binds
 * to, in written order (#1244)
 ****************************/
bool ContextAnalyzer::MapNamedArguments(Method* method, const std::vector<std::wstring> &shape, std::vector<size_t> &order, std::wstring &error)
{
  std::vector<Declaration*> declarations = method->GetDeclarations()->GetDeclarations();
  std::vector<bool> given(declarations.size(), false);
  order.clear();

  for(size_t i = 0; i < shape.size(); ++i) {
    size_t index = declarations.size();
    if(shape[i].empty()) {
      if(i >= declarations.size()) {
        error = L"Too many arguments for '" + method->GetUserName() + L"'";
        return false;
      }
      index = i;
    }
    else {
      for(size_t j = 0; j < declarations.size(); ++j) {
        if(BareParameterName(declarations[j]) == shape[i]) {
          index = j;
          break;
        }
      }
      if(index == declarations.size()) {
        error = L"No parameter named '" + shape[i] + L"'; the parameters are: " + ParameterNames(method);
        return false;
      }
    }

    if(given[index]) {
      error = L"Parameter '" + BareParameterName(declarations[index]) + L"' is given both by position and by name";
      return false;
    }
    given[index] = true;
    order.push_back(index);
  }

  for(size_t j = 0; j < declarations.size(); ++j) {
    if(!given[j] && !declarations[j]->GetAssignment()) {
      error = L"Parameter '" + BareParameterName(declarations[j]) + L"' has no default value and is not given";
      return false;
    }
  }

  return true;
}

/****************************
 * The forwarder a named call
 * binds to: a name no source can
 * spell, so it never collides
 * with an overload
 ****************************/
std::wstring ContextAnalyzer::NamedForwarderName(const std::wstring &name, const std::vector<size_t> &order)
{
  std::wstring forwarder = name + L"$n";
  for(size_t i = 0; i < order.size(); ++i) {
    if(i > 0) {
      forwarder += L'_';
    }
    forwarder += ToString((int)order[i]);
  }
  return forwarder;
}

/****************************
 * Generates a forwarder for each
 * named-call shape this method
 * accepts (#1244). It takes the
 * arguments in written order,
 * assigns the defaults of those
 * not given in the callee's
 * context -- as a default
 * alternate does -- and calls
 * the original.
 ****************************/
void ContextAnalyzer::GenerateNamedForwarders(ParsedBundle* bundle, Class* klass, Method* method)
{
  if(method->IsAlt() || method->IsVirtual()) {
    return;
  }

  const std::wstring full_name = method->GetName();
  const size_t start = full_name.find(L':');
  const std::wstring name = start == std::wstring::npos ? full_name : full_name.substr(start + 1);

  const std::set<std::vector<std::wstring> > shapes = program->GetNamedCallShapes(name);
  for(std::set<std::vector<std::wstring> >::const_iterator iter = shapes.begin(); iter != shapes.end(); ++iter) {
    std::vector<size_t> order;
    std::wstring error;
    if(!MapNamedArguments(method, *iter, order, error)) {
      continue;
    }

    std::vector<Declaration*> declarations = method->GetDeclarations()->GetDeclarations();
    Method* forwarder = TreeFactory::Instance()->MakeMethod(method->GetFileName(), method->GetLineNumber(), method->GetLinePosition(),
                                                            method->GetEndLineNumber(), method->GetEndLinePosition(),
                                                            NamedForwarderName(full_name, order), method->GetMethodType(),
                                                            method->IsStatic(), method->IsNative());
    forwarder->SetReturn(method->GetReturn());

    DeclarationList* forwarder_declarations = TreeFactory::Instance()->MakeDeclarationList();
    StatementList* forwarder_statements = TreeFactory::Instance()->MakeStatementList();
    std::vector<Declaration*> forwarded_declarations(declarations.size(), nullptr);
    std::vector<Assignment*> forwarded_defaults(declarations.size(), nullptr);

    bundle->GetSymbolTableManager()->NewParseScope();

    // the arguments, in the order the call writes them
    std::vector<bool> given(declarations.size(), false);
    for(size_t i = 0; i < order.size(); ++i) {
      Declaration* declaration = declarations[order[i]]->Copy();
      forwarder_declarations->AddDeclaration(declaration);
      bundle->GetSymbolTableManager()->CurrentParseScope()->AddEntry(declaration->GetEntry());
      forwarded_declarations[order[i]] = declaration;
      given[order[i]] = true;
    }

    // the defaults of the rest, evaluated here as a default alternate does
    for(size_t j = 0; j < declarations.size(); ++j) {
      if(!given[j]) {
        Declaration* declaration = declarations[j]->Copy();
        // a fresh assignment and variable: Copy() shares the original's, so the
        // default alternates and every forwarder would bind one variable, and a
        // forwarder -- whose slots differ -- would store and load the default
        // through another method's entry. The default expression stays shared,
        // as it is between the alternates.
        Assignment* shared = declaration->GetAssignment();
        Variable* shared_variable = shared->GetVariable();
        Variable* variable = TreeFactory::Instance()->MakeVariable(shared_variable->GetFileName(), shared_variable->GetLineNumber(),
                                                                   shared_variable->GetLinePosition(), shared_variable->GetName());
        Assignment* assignment = TreeFactory::Instance()->MakeAssignment(shared->GetFileName(), shared->GetLineNumber(), shared->GetLinePosition(),
                                                                         shared->GetEndLineNumber(), shared->GetEndLinePosition(),
                                                                         variable, shared->GetExpression());
        assignment->GetVariable()->WasAlt();
        assignment->GetExpression()->SetEvalType(declaration->GetEntry()->GetType(), true);
        forwarder_statements->AddStatement(assignment);
        forwarded_defaults[j] = assignment;
      }
    }

    forwarder->SetStatements(forwarder_statements);
    forwarder->SetDeclarations(forwarder_declarations);
    forwarder->SetOriginal(method);
    forwarder->SetForwardedParameters(forwarded_declarations, forwarded_defaults);
    bundle->GetSymbolTableManager()->PreviousParseScope(forwarder->GetParsedName());

    // overloads with the same parameter types under one shape are one forwarder: a
    // refused duplicate is expected here, not an error to report
    (void)klass->AddMethod(forwarder);
  }
}

/****************************
 * Binds a call with named
 * arguments to the forwarder
 * generated for its shape
 * (#1244). False, with an error
 * reported, when no overload
 * takes it.
 ****************************/
/****************************
 * Whether the arguments of a call with names, each at the parameter it was
 * mapped to, may be those the parameters take (their types where they are
 * known: a lambda's, or a method's own type parameter, may)
 ****************************/
bool ContextAnalyzer::NamedArgumentsMayFit(const std::vector<Type*> &params, const std::vector<size_t> &order,
                                           const std::vector<Expression*> &written, Class* klass)
{
  for(size_t k = 0; k < order.size() && k < written.size(); ++k) {
    if(order[k] >= params.size() || !written[k] || written[k]->GetExpressionType() == LAMBDA_EXPR) {
      continue;
    }
    Expression* last = written[k];
    while(last->GetMethodCall()) {
      last = last->GetMethodCall();
    }
    Type* argument = last->GetCastType() ? last->GetCastType() : last->GetEvalType();
    Type* param = params[order[k]];
    if(!argument || !param || param->HasMethodGeneric()) {
      continue;
    }
    if(!ArgumentMayFit(param, argument, IsScalar(written[k]) ? 0 : argument->GetDimension(), written[k], klass)) {
      return false;
    }
  }

  return true;
}

bool ContextAnalyzer::BindNamedArguments(Class* klass, MethodCall* method_call)
{
  ExpressionList* call_params = method_call->GetCallingParameters();
  const std::vector<std::wstring> shape = call_params->GetNames();
  const std::wstring name = method_call->GetMethodName();

  std::set<std::wstring> forwarders;
  // (those whose parameters may take the arguments, by their types)
  std::set<std::wstring> fitting;
  const std::vector<Expression*> written = call_params->GetExpressions();
  std::wstring first_error;
  bool virtual_target = false;
  std::vector<Method*> candidates = klass->GetAllUnqualifiedMethods(name);
  // not a method of this class (a function value, say): the call's own path
  // reports the named arguments it cannot take
  if(candidates.empty()) {
    return true;
  }

  for(size_t i = 0; i < candidates.size(); ++i) {
    Method* candidate = candidates[i];
    if(candidate->IsAlt()) {
      continue;
    }

    std::vector<size_t> order;
    std::wstring error;
    if(MapNamedArguments(candidate, shape, order, error)) {
      if(candidate->IsVirtual()) {
        virtual_target = true;
      }
      else {
        forwarders.insert(NamedForwarderName(name, order));
        std::vector<Type*> params;
        const std::vector<Declaration*> declarations = candidate->GetDeclarations()->GetDeclarations();
        for(size_t j = 0; j < declarations.size(); ++j) {
          params.push_back(declarations[j]->GetEntry() ? declarations[j]->GetEntry()->GetType() : nullptr);
        }
        if(NamedArgumentsMayFit(params, order, written, klass)) {
          fitting.insert(NamedForwarderName(name, order));
        }
      }
    }
    else if(first_error.empty()) {
      first_error = error;
    }
  }

  call_params->ClearNames();
  if(forwarders.empty()) {
    if(virtual_target) {
      ProcessError(static_cast<Expression*>(method_call), L"Named arguments are not supported for virtual methods yet");
    }
    else if(!first_error.empty()) {
      ProcessError(static_cast<Expression*>(method_call), first_error);
    }
    else {
      ProcessError(static_cast<Expression*>(method_call), L"Undefined function/method call: '" + name + L"(..)'");
    }
    return false;
  }

  // More than one only where more than one may take the arguments: with
  // 'Pick(first : Int, second : String)' beside 'Pick(second : Float, first :
  // Float)', 'Pick(first : 1, second : "x")' names the parameters of both and
  // was refused, though the second takes no String.
  if(forwarders.size() > 1 && fitting.size() == 1) {
    forwarders = fitting;
  }

  if(forwarders.size() > 1) {
    ProcessError(static_cast<Expression*>(method_call), L"Named arguments match more than one overload of '" + name +
                 L"'; pass the ambiguous ones by position");
    return false;
  }

  method_call->SetMethodName(*forwarders.begin());
  return true;
}

/****************************
 * Analyzes a class
 ****************************/
void ContextAnalyzer::AnalyzeClass(Class* klass, const int id, const int depth)
{
  ResolveSiteScope site_scope(resolve_site, klass);
#ifdef _DEBUG
  std::wstring msg = L"[class: name='" + klass->GetName() + L"'; id=" + ToString(id) +
    L"; virtual=" + (klass->IsVirtual() ? L"true" : L"false") + L"]";
  Debug(msg, klass->GetLineNumber(), depth);
#endif

  current_class = klass;
  current_class->SetCalled(true);

  klass->SetSymbolTable(symbol_table->GetSymbolTable(klass->GetName()));
  if(!HasProgramOrLibraryClass(klass->GetName())) {
    ProcessError(klass, L"Undefined class: '" + klass->GetName() + L"'" + BundleSuggestion(klass->GetName()));
    undefined_classes.insert(klass->GetName());
  }

  if(SearchLibraryClasses(klass->GetName(), program->GetLibUses(klass->GetFileName())) ||
     SearchLibraryEnums(klass->GetName(), program->GetLibUses(klass->GetFileName()))) {
    ProcessError(klass, L"Class '" + klass->GetName() + L"' defined in shared libraries");
  }

  // check generics
  AnalyzeGenerics(klass, depth);

  // check parent class
  CheckParent(klass, depth);

  // check interfaces
  AnalyzeInterfaces(klass, depth);

  // declarations
  std::vector<Statement*> statements = klass->GetStatements();
  for(size_t i = 0; i < statements.size(); ++i) {
    current_method = nullptr;
    AnalyzeDeclaration(static_cast<Declaration*>(statements[i]), current_class, depth + 1);
  }
  FlushPendingChoices(0, depth);

#ifdef _DIAG_LIB
  current_class->SetExpressions(diagnostic_expressions);
  diagnostic_expressions.clear();
#endif
}

void ContextAnalyzer::CheckParent(Class* klass, [[maybe_unused]] const int depth)
{
  Class* parent_klass = klass->GetParent();
  if(parent_klass && (parent_klass->IsInterface() || parent_klass->HasGenerics())) {
    ProcessError(klass, L"Class '" + klass->GetName() + L"' cannot be derived from a generic or interface");
  }
  else {
    LibraryClass* parent_lib_klass = klass->GetLibraryParent();
    if(parent_lib_klass && parent_lib_klass->IsInterface()) {
      ProcessError(klass, L"Classes cannot be derived from interfaces");
    }
  }
}

/****************************
 * Analyzes methods
 ****************************/
void ContextAnalyzer::AnalyzeMethods(Class* klass, const int depth)
{
  ResolveSiteScope site_scope(resolve_site, klass);
#ifdef _DEBUG
  std::wstring msg = L"[class: name='" + klass->GetName() + L"]";
  Debug(msg, klass->GetLineNumber(), depth);
#endif

  current_class = klass;
  current_table = symbol_table->GetSymbolTable(current_class->GetName());

  // methods
  std::vector<Method*> methods = klass->GetMethods();
  for(size_t i = 0; i < methods.size(); ++i) {
    AnalyzeMethod(methods[i], depth + 1);
  }

  // look for parent virtual methods
  if(current_class->GetParent() && current_class->GetParent()->IsVirtual()) {
    AnalyzeVirtualMethods(current_class, current_class->GetParent(), depth);
  }
  else if(current_class->GetLibraryParent() && current_class->GetLibraryParent()->IsVirtual()) {
    AnalyzeVirtualMethods(current_class, current_class->GetLibraryParent(), depth);
  }

  // collect anonymous classes
  if(klass->GetAnonymousCall()) {
    anonymous_classes.push_back(klass);
  }
}

/*****************************************************************
 * Check for generic classes and backing interfaces
 *****************************************************************/
void ContextAnalyzer::AnalyzeGenerics(Class* klass, [[maybe_unused]] const int depth)
{
  const std::vector<Class*> generic_classes = klass->GetGenericClasses();
  // (what a class record holds and the VM will load: instructions::MAX_TYPE_PARAMETERS)
  if(generic_classes.size() > (size_t)instructions::MAX_TYPE_PARAMETERS) {
    ProcessError(klass, L"Class '" + FormatTypeString(klass->GetName()) + L"' has " + std::to_wstring(generic_classes.size()) +
                 L" type parameters; a class may have at most " + std::to_wstring(instructions::MAX_TYPE_PARAMETERS));
  }
  for(size_t i = 0; i < generic_classes.size(); ++i) {
    Class* generic_class = generic_classes[i];
    // check generic class
    const std::wstring generic_class_name = generic_class->GetName();
    if(HasProgramOrLibraryClass(generic_class_name)) {
      ProcessError(klass, L"Type parameter '" + generic_class_name + L"' of class '" + FormatTypeString(klass->GetName()) +
                   L"' has the name of a class, '" + generic_class_name + L"': in '" + FormatTypeString(klass->GetName()) +
                   L"' the name would mean both. Rename the type parameter or the class");
    }
    // 'Pair<T, T>': the second was never reachable by its name
    for(size_t j = 0; j < i; ++j) {
      if(generic_classes[j]->GetName() == generic_class_name) {
        ProcessError(klass, L"Type parameter '" + generic_class_name + L"' is declared twice");
        break;
      }
    }
    // check backing interface(s) — every bound of a compound constraint (A & B)
    if(generic_class->HasGenericInterface()) {
      const std::vector<Type*> bounds = generic_class->GetAllGenericInterfaces();
      for(size_t b = 0; b < bounds.size(); ++b) {
        Type* generic_inf_type = bounds[b];
        Class* klass_generic_inf = nullptr; LibraryClass* lib_klass_generic_inf = nullptr;
        if(GetProgramOrLibraryClass(generic_inf_type, klass_generic_inf, lib_klass_generic_inf)) {
          if(klass_generic_inf) {
            generic_inf_type->SetName(klass_generic_inf->GetName());
          }
          else {
            generic_inf_type->SetName(lib_klass_generic_inf->GetName());
          }
          GenericClassAsBound(generic_class_name, klass_generic_inf, lib_klass_generic_inf, klass);
        }
        else {
          const std::wstring generic_inf_name = generic_inf_type->GetName();
          ProcessError(klass, L"Undefined backing generic interface: '" + generic_inf_name + L"'");
        }
      }
    }
    CheckBoundArguments(generic_class->GetBoundArguments(), klass, nullptr, klass, generic_class_name);
  }
}

/****************************
 * The type arguments written in a type parameter's bound, 'T : Compare<T>'.
 * The bound is met as the bare class, and they were read and dropped: a 'T :
 * Compare<NoSuchType>' was accepted. Each names a class, an enum or a type
 * parameter in scope, and a bound that is a generic class takes as many as
 * it has parameters.
 ****************************/
bool ContextAnalyzer::IsBoundArgumentKnown(Type* type, Class* klass, Method* method)
{
  if(!type) {
    return true;
  }

  if(type->GetType() == FUNC_TYPE) {
    const std::vector<Type*> func_params = type->GetFunctionParameters();
    for(size_t i = 0; i < func_params.size(); ++i) {
      if(!IsBoundArgumentKnown(func_params[i], klass, method)) {
        return false;
      }
    }
    return IsBoundArgumentKnown(type->GetFunctionReturn(), klass, method);
  }

  if(type->GetType() != CLASS_TYPE) {
    return true;
  }

  const bool is_parameter = !type->GetMethodGeneric().empty() || (klass && klass->GetGenericClass(type->GetName())) ||
    (method && method->HasGenericName(type->GetName()));
  if(!is_parameter) {
    Type* named = TypeFactory::Instance()->MakeType(CLASS_TYPE, type->GetName());
    if(!ResolveClassEnumType(named, klass)) {
      unknown_bound_argument = type->GetName();
      bound_argument_error = L"";
      return false;
    }
    // (as many type arguments as the class has parameters, at any depth:
    // 'Outer<Inner<String, String>>' for an Inner of one)
    Class* named_klass = nullptr; LibraryClass* named_lib_klass = nullptr;
    if(GetProgramOrLibraryClass(named, named_klass, named_lib_klass)) {
      const size_t takes = named_klass ? named_klass->GetGenericClasses().size() : named_lib_klass->GetGenericClasses().size();
      if(takes != type->GetGenerics().size()) {
        unknown_bound_argument = type->GetName();
        bound_argument_error = L"Generic type mismatch for class '" + FormatTypeString(named->GetName()) + L"': expected " + ToString((int)takes) +
          L" type parameter(s), got " + ToString((int)type->GetGenerics().size());
        return false;
      }
    }
  }

  const std::vector<Type*> type_args = type->GetGenerics();
  for(size_t i = 0; i < type_args.size(); ++i) {
    if(!IsBoundArgumentKnown(type_args[i], klass, method)) {
      return false;
    }
  }

  return true;
}

/****************************
 * A bound is met by a class, by its name: 'T : Named' by any class that is a
 * Named. A generic class is not one type but one for each set of type
 * arguments, and a bound holds none: with 'T : Base & Cell<Dog>' a Cell<Cat>
 * met it, and in the body the T was read as a Cell<Dog> (or, with the bound
 * written 'Cell', as a Cell of anything). No class can extend or implement
 * one with type arguments either, so the bound could only name the generic
 * class itself. It is refused where it is declared.
 ****************************/
void ContextAnalyzer::GenericClassAsBound(const std::wstring &parameter, Class* bound_klass, LibraryClass* bound_lib_klass, ParseNode* node)
{
  if(bound_klass ? bound_klass->HasGenerics() : (bound_lib_klass && bound_lib_klass->HasGenerics())) {
    const std::wstring bound_name = FormatTypeString(bound_klass ? bound_klass->GetName() : bound_lib_klass->GetName());
    ProcessError(node, L"Type parameter '" + parameter + L"' cannot be bound by the generic class '" + bound_name +
                 L"': a bound does not hold type arguments, so every '" + bound_name +
                 L"<..>' would meet it. Bound it by an interface or a class without type parameters");
  }
}

void ContextAnalyzer::CheckBoundArguments(const std::vector<std::pair<std::wstring, std::vector<Type*> > > &bound_arguments,
                                          Class* klass, Method* method, ParseNode* node, const std::wstring &parameter)
{
  for(size_t i = 0; i < bound_arguments.size(); ++i) {
    const std::vector<Type*> &written = bound_arguments[i].second;
    // (a method's are kept as 'T:Bound', with the parameter that is bound)
    std::wstring owner = parameter;
    std::wstring bound_text = bound_arguments[i].first;
    const size_t owner_end = bound_text.find(L':');
    if(owner_end != std::wstring::npos) {
      owner = bound_text.substr(0, owner_end);
      bound_text = bound_text.substr(owner_end + 1);
    }
    // On a bound that takes no type arguments the one thing written is the
    // parameter itself, 'T : Compare<T>', which says what it already means.
    // Anything else read as a rule and was none: 'T : Compare<Dog>' took a Cat.
    {
      Type* plain = TypeFactory::Instance()->MakeType(CLASS_TYPE, bound_text);
      Class* plain_klass = nullptr; LibraryClass* plain_lib_klass = nullptr;
      if(ResolveClassEnumType(plain, klass) && GetProgramOrLibraryClass(plain, plain_klass, plain_lib_klass) &&
         !(plain_klass ? plain_klass->HasGenerics() : plain_lib_klass->HasGenerics())) {
        const bool is_self = written.size() == 1 && written[0] && written[0]->GetType() == CLASS_TYPE && !written[0]->HasGenerics() &&
          written[0]->GetDimension() == 0 &&
          (written[0]->GetMethodGeneric() == owner || (written[0]->GetMethodGeneric().empty() &&
                                                         (written[0]->GetName() == owner || written[0]->GetClassGeneric() == owner)));
        if(!is_self) {
          ProcessError(node, L"Class '" + FormatTypeString(plain->GetName()) + L"' takes no type arguments, in the bound '" +
                       FormatTypeString(bound_text) + L"<..>': only the type parameter itself may be written there, 'T : " +
                       FormatTypeString(bound_text) + L"<T>'");
          return;
        }
        continue;
      }
    }
    for(size_t j = 0; j < written.size(); ++j) {
      if(!IsBoundArgumentKnown(written[j], klass, method)) {
        ProcessError(node, (bound_argument_error.empty() ? L"Undefined class or enum: '" + FormatTypeString(unknown_bound_argument) + L"'" :
                            bound_argument_error) + L", in the bound '" + FormatTypeString(bound_text) + L"<..>'");
        return;
      }
    }

    Type* bound = TypeFactory::Instance()->MakeType(CLASS_TYPE, bound_text);
    Class* bound_klass = nullptr; LibraryClass* bound_lib_klass = nullptr;
    if(ResolveClassEnumType(bound, klass) && GetProgramOrLibraryClass(bound, bound_klass, bound_lib_klass)) {
      const size_t takes = bound_klass ? bound_klass->GetGenericClasses().size() : bound_lib_klass->GetGenericClasses().size();
      if(takes > 0 && takes != written.size()) {
        ProcessError(node, L"Generic type mismatch for class '" + FormatTypeString(bound->GetName()) + L"': expected " + ToString((int)takes) +
                     L" type parameter(s), got " + ToString((int)written.size()));
        return;
      }
    }
  }
}

/****************************
 * Whether a type of a method's signature names a type parameter, the
 * method's own or one of 'klass', at any depth
 ****************************/
bool ContextAnalyzer::NamesTypeParameter(Type* type, Class* klass)
{
  if(!type) {
    return false;
  }

  if(type->GetType() == FUNC_TYPE) {
    const std::vector<Type*> func_params = type->GetFunctionParameters();
    for(size_t i = 0; i < func_params.size(); ++i) {
      if(NamesTypeParameter(func_params[i], klass)) {
        return true;
      }
    }
    return NamesTypeParameter(type->GetFunctionReturn(), klass);
  }

  if(type->GetType() != CLASS_TYPE) {
    return false;
  }

  if(!type->GetMethodGeneric().empty() || !type->GetClassGeneric().empty() || (klass && klass->GetGenericClass(type->GetName()))) {
    return true;
  }

  const std::vector<Type*> type_args = type->GetGenerics();
  for(size_t i = 0; i < type_args.size(); ++i) {
    if(NamesTypeParameter(type_args[i], klass)) {
      return true;
    }
  }

  return false;
}

/****************************
 * A copy of a type of a method's signature with its classes by their full
 * names, at every depth; nullptr where part of it is no class to name (a type
 * parameter, of a class or a method)
 ****************************/
Type* ContextAnalyzer::ResolvedSignatureType(Type* type, Class* scope)
{
  if(!type) {
    return nullptr;
  }

  Type* copy = TypeFactory::Instance()->MakeType(type);
  if(type->GetType() == FUNC_TYPE) {
    std::vector<Type*> func_params = type->GetFunctionParameters();
    for(size_t i = 0; i < func_params.size(); ++i) {
      func_params[i] = ResolvedSignatureType(func_params[i], scope);
      if(!func_params[i]) {
        return nullptr;
      }
    }
    copy->SetFunctionParameters(func_params);
    Type* func_rtrn = ResolvedSignatureType(type->GetFunctionReturn(), scope);
    if(!func_rtrn) {
      return nullptr;
    }
    copy->SetFunctionReturn(func_rtrn);
    return copy;
  }

  if(type->GetType() != CLASS_TYPE) {
    return copy;
  }

  if(!type->GetMethodGeneric().empty() || !type->GetClassGeneric().empty() || (scope && scope->GetGenericClass(type->GetName())) ||
     IsRowTypeName(type->GetName())) {
    return nullptr;
  }

  std::vector<Type*> type_args = type->GetGenerics();
  for(size_t i = 0; i < type_args.size(); ++i) {
    type_args[i] = ResolvedSignatureType(type_args[i], scope);
    if(!type_args[i]) {
      return nullptr;
    }
  }
  copy->SetGenerics(type_args);
  Class* klass = nullptr; LibraryClass* lib_klass = nullptr;
  if(!GetProgramOrLibraryClass(copy, klass, lib_klass)) {
    // (an enum is a type of its own: with no class found nothing was
    // compared, and a '() ~ Shade' implemented a '() ~ Color')
    if(type_args.empty() && (scope ? ResolveClassEnumType(copy, scope) : ResolveClassEnumType(copy))) {
      return copy;
    }
    return nullptr;
  }
  copy->SetName(klass ? klass->GetName() : lib_klass->GetName());

  return copy;
}

/****************************
 * Whether two resolved signature types (ResolvedSignatureType) are known to
 * be different types
 ****************************/
bool ContextAnalyzer::SignatureTypesDiffer(Type* left, Type* right)
{
  if(!left || !right) {
    return false;
  }

  if(left->GetType() != right->GetType() || left->GetDimension() != right->GetDimension()) {
    return true;
  }

  if(left->GetType() == FUNC_TYPE) {
    const std::vector<Type*> left_params = left->GetFunctionParameters();
    const std::vector<Type*> right_params = right->GetFunctionParameters();
    if(left_params.size() != right_params.size()) {
      return true;
    }
    for(size_t i = 0; i < left_params.size(); ++i) {
      if(SignatureTypesDiffer(left_params[i], right_params[i])) {
        return true;
      }
    }
    return SignatureTypesDiffer(left->GetFunctionReturn(), right->GetFunctionReturn());
  }

  if(left->GetType() != CLASS_TYPE) {
    return false;
  }

  if(left->GetName() != right->GetName()) {
    return true;
  }

  const std::vector<Type*> left_args = left->GetGenerics();
  const std::vector<Type*> right_args = right->GetGenerics();
  if(left_args.size() != right_args.size()) {
    return true;
  }
  for(size_t i = 0; i < left_args.size(); ++i) {
    if(SignatureTypesDiffer(left_args[i], right_args[i])) {
      return true;
    }
  }

  return false;
}

/****************************
 * A method that implements a virtual one is what runs when the virtual one
 * is called, so it returns what that one says: the same type, or a class
 * derived from it. Only the kind of type was compared (and two classes never,
 * by a test no pair of them met), so 'Give() ~ Cat' implemented 'Give() ~
 * Dog', and 'Give() ~ Vector<Cat>' a 'Give() ~ Vector<Dog>': the program
 * compiled, and the loader refused it.
 ****************************/
/****************************
 * Whether an implementing method's type stands to its own type parameters
 * as the virtual method's does to its: where the virtual method names one,
 * the implementation names one, the same one each time and another for
 * another. They are erased in the name the two are matched by, so a virtual
 * 'Pick<T, U>(x : T, y : U) ~ T' was implemented '~ U', and a call through
 * the base got its second argument as the type of its first.
 ****************************/
bool ContextAnalyzer::MethodGenericsCorrespond(Type* virtual_type, Type* impl_type, std::map<std::wstring, std::wstring> &to_impl,
                                               std::map<std::wstring, std::wstring> &to_virtual)
{
  if(!virtual_type || !impl_type) {
    return true;
  }

  const std::wstring &virtual_name = virtual_type->GetMethodGeneric();
  if(!virtual_name.empty()) {
    const std::wstring &impl_name = impl_type->GetMethodGeneric();
    if(impl_name.empty() || virtual_type->GetDimension() != impl_type->GetDimension()) {
      return false;
    }
    // With the same bounds: a call through the base is checked against the
    // virtual method's, so 'Map<T : Named>' implemented 'Map<T : Named &
    // Aged>' was handed an OnlyNamed and called Age() on it.
    std::set<std::wstring> virtual_bounds, impl_bounds;
    for(int side = 0; side < 2; ++side) {
      Type* of = side == 0 ? virtual_type : impl_type;
      std::vector<std::wstring> names = of->GetMethodGenericBounds();
      names.push_back(of->GetName());
      for(size_t i = 0; i < names.size(); ++i) {
        Type* bound = TypeFactory::Instance()->MakeType(CLASS_TYPE, names[i]);
        ResolveClassEnumType(bound);
        if(!bound->GetName().empty() && bound->GetName() != L"System.Base") {
          (side == 0 ? virtual_bounds : impl_bounds).insert(bound->GetName());
        }
      }
    }
    if(virtual_bounds != impl_bounds) {
      return false;
    }
    std::map<std::wstring, std::wstring>::iterator found = to_impl.find(virtual_name);
    if(found != to_impl.end()) {
      return found->second == impl_name;
    }
    if(to_virtual.find(impl_name) != to_virtual.end()) {
      return false;
    }
    to_impl[virtual_name] = impl_name;
    to_virtual[impl_name] = virtual_name;
    return true;
  }

  // Where the virtual method names a class the implementation may put a type
  // parameter of its own, bound by that class and nothing more: it is erased
  // to its first bound and matched as that, so a 'Score(x : Named)' was
  // implemented 'Score<T : Named & Aged>(x : T)' and called Age() on any Named.
  if(!impl_type->GetMethodGeneric().empty()) {
    Type* named = TypeFactory::Instance()->MakeType(CLASS_TYPE, virtual_type->GetName());
    ResolveClassEnumType(named);
    const std::vector<std::wstring> &more = impl_type->GetMethodGenericBounds();
    for(size_t i = 0; i < more.size(); ++i) {
      Type* bound = TypeFactory::Instance()->MakeType(CLASS_TYPE, more[i]);
      ResolveClassEnumType(bound);
      if(!bound->GetName().empty() && bound->GetName() != L"System.Base" && bound->GetName() != named->GetName()) {
        return false;
      }
    }
    return virtual_type->GetDimension() == impl_type->GetDimension();
  }

  if(virtual_type->GetType() == FUNC_TYPE) {
    if(impl_type->GetType() != FUNC_TYPE) {
      return true;
    }
    const std::vector<Type*> virtual_params = virtual_type->GetFunctionParameters();
    const std::vector<Type*> impl_params = impl_type->GetFunctionParameters();
    for(size_t i = 0; i < virtual_params.size() && i < impl_params.size(); ++i) {
      if(!MethodGenericsCorrespond(virtual_params[i], impl_params[i], to_impl, to_virtual)) {
        return false;
      }
    }
    return MethodGenericsCorrespond(virtual_type->GetFunctionReturn(), impl_type->GetFunctionReturn(), to_impl, to_virtual);
  }

  const std::vector<Type*> virtual_args = virtual_type->GetGenerics();
  const std::vector<Type*> impl_args = impl_type->GetGenerics();
  for(size_t i = 0; i < virtual_args.size() && i < impl_args.size(); ++i) {
    if(!MethodGenericsCorrespond(virtual_args[i], impl_args[i], to_impl, to_virtual)) {
      return false;
    }
  }

  return true;
}

/****************************
 * Whether an implementation's return is the virtual method's, apart from the
 * places where the virtual method's own type parameters stand (those are
 * matched by MethodGenericsCorrespond)
 ****************************/
/****************************
 * Whether a type parameter of an implementing method or of its class may
 * stand where the virtual method names a class: one of its bounds is that
 * class or derives from it (every parameter is a Base). 1 or 0, and -1 where
 * 'impl_type' is not a type parameter.
 ****************************/
int ContextAnalyzer::OverrideParameterFits(Type* virtual_type, Type* impl_type, Class* virtual_class, Class* impl_class)
{
  if(!virtual_type || !impl_type || impl_type->GetType() != CLASS_TYPE || virtual_type->GetType() != CLASS_TYPE) {
    return -1;
  }

  const bool is_methods = !impl_type->GetMethodGeneric().empty();
  Class* generic_class = is_methods || !impl_class ? nullptr :
    impl_class->GetGenericClass(impl_type->GetClassGeneric().empty() ? impl_type->GetName() : impl_type->GetClassGeneric());
  if(!is_methods && !generic_class) {
    return -1;
  }

  if(impl_type->HasGenerics() || virtual_type->HasGenerics()) {
    return 0;
  }

  Type* virtual_named = TypeFactory::Instance()->MakeType(CLASS_TYPE, virtual_type->GetName());
  {
    OtherClassScope other_scope(skip_use_check, bundle, virtual_class ? OtherClassBundle(virtual_class) : nullptr);
    if(IsRowTypeName(virtual_named->GetName()) || !ResolveClassEnumType(virtual_named, virtual_class ? virtual_class : impl_class)) {
      return 0;
    }
  }
  if(virtual_named->GetName() == L"System.Base") {
    return 1;
  }

  std::vector<std::wstring> bound_names;
  if(is_methods) {
    bound_names = impl_type->GetMethodGenericBounds();
    bound_names.push_back(impl_type->GetName());
  }
  else {
    const std::vector<Type*> bounds = generic_class->GetAllGenericInterfaces();
    for(size_t i = 0; i < bounds.size(); ++i) {
      bound_names.push_back(bounds[i]->GetName());
    }
  }
  for(size_t i = 0; i < bound_names.size(); ++i) {
    Type* bound = TypeFactory::Instance()->MakeType(CLASS_TYPE, bound_names[i]);
    Class* bound_klass = nullptr; LibraryClass* bound_lib_klass = nullptr;
    if(ResolveClassEnumType(bound, impl_class) && GetProgramOrLibraryClass(bound, bound_klass, bound_lib_klass) &&
       ValidDownCast(virtual_named->GetName(), bound_klass, bound_lib_klass)) {
      return 1;
    }
  }

  return 0;
}

bool ContextAnalyzer::OverrideReturnShape(Type* virtual_type, Type* impl_type, Class* virtual_class, Class* impl_class, int path)
{
  if(!virtual_type || !impl_type) {
    return virtual_type == impl_type;
  }

  if(!virtual_type->GetMethodGeneric().empty()) {
    return true;
  }

  if(virtual_type->GetType() != impl_type->GetType() || virtual_type->GetDimension() != impl_type->GetDimension()) {
    return false;
  }

  if(virtual_type->GetType() == FUNC_TYPE) {
    const std::vector<Type*> virtual_params = virtual_type->GetFunctionParameters();
    const std::vector<Type*> impl_params = impl_type->GetFunctionParameters();
    if(virtual_params.size() != impl_params.size()) {
      return false;
    }
    // (what a function gives stands as the function does, what it takes the
    // other way round: a '() ~ Pair<U, Dog>' is a '() ~ Pair<T, Animal>' and
    // a '(Source<Animal>) ~ Int' a '(Source<Dog>) ~ Int'. Both were held to
    // the one type, as under a class that is neither 'out' nor 'in'.)
    for(size_t i = 0; i < virtual_params.size(); ++i) {
      if(!OverrideReturnShape(virtual_params[i], impl_params[i], virtual_class, impl_class, -path)) {
        return false;
      }
    }
    return OverrideReturnShape(virtual_type->GetFunctionReturn(), impl_type->GetFunctionReturn(), virtual_class, impl_class, path);
  }

  if(virtual_type->GetType() != CLASS_TYPE) {
    return true;
  }

  // A type parameter of the implementation's, its method's or its class's,
  // where the virtual method names a class: it is known by its bounds, and
  // any of them will do where the path to it lets the type narrow ('out' all
  // the way). A 'Source<T>' of a 'Child<T : Animal>' is a Source<Animal>;
  // a 'Cell<T>' is not a Cell<Animal>, nor a 'Sink<T>' a Sink<Animal>.
  if(!(virtual_class && NamesTypeParameter(virtual_type, virtual_class))) {
    const int fits = OverrideParameterFits(virtual_type, impl_type, virtual_class, impl_class);
    if(fits > -1) {
      // (an array is of one class and no other: a T[] is not an Animal[])
      return path > 0 && fits == 1 && impl_type->GetDimension() == 0;
    }
  }
  else if(!impl_type->GetMethodGeneric().empty()) {
    // (for a type parameter of the virtual method's class: as MethodGenericsCorrespond holds it)
    return true;
  }

  Type* virtual_named = TypeFactory::Instance()->MakeType(CLASS_TYPE, virtual_type->GetName());
  Type* impl_named = TypeFactory::Instance()->MakeType(CLASS_TYPE, impl_type->GetName());
  bool resolved = false;
  {
    OtherClassScope other_scope(skip_use_check, bundle, virtual_class ? OtherClassBundle(virtual_class) : nullptr);
    resolved = !IsRowTypeName(virtual_named->GetName()) && ResolveClassEnumType(virtual_named, virtual_class ? virtual_class : impl_class);
  }
  if(resolved && ResolveClassEnumType(impl_named, impl_class) && virtual_named->GetName() != impl_named->GetName()) {
    // Another class, where the path lets the type narrow or widen: what a
    // returned function gives may be a class derived from the one named, '()
    // ~ Dog' for '() ~ Animal', and what it takes one the named class derives
    // from, as where a function is assigned. (Not an array, which is of one
    // class, nor a class with type arguments, held to them above.)
    if(path != 0 && virtual_type->GetDimension() == 0 && !virtual_type->HasGenerics() && !impl_type->HasGenerics()) {
      Class* virtual_klass = nullptr; LibraryClass* virtual_lib_klass = nullptr;
      Class* impl_klass = nullptr; LibraryClass* impl_lib_klass = nullptr;
      if(GetProgramOrLibraryClass(virtual_named, virtual_klass, virtual_lib_klass) && GetProgramOrLibraryClass(impl_named, impl_klass, impl_lib_klass)) {
        return path > 0 ? ValidDownCast(virtual_named->GetName(), impl_klass, impl_lib_klass) :
          ValidDownCast(impl_named->GetName(), virtual_klass, virtual_lib_klass);
      }
    }
    return false;
  }

  const std::vector<Type*> virtual_args = virtual_type->GetGenerics();
  const std::vector<Type*> impl_args = impl_type->GetGenerics();
  if(virtual_args.size() != impl_args.size()) {
    return false;
  }
  // (the class's own 'out' and 'in' hold where no type parameter of the
  // virtual method stands: with a 'Pair<X, out Y>' a '~ Pair<T, Animal>' is
  // implemented '~ Pair<U, Dog>', as a '~ Source<Animal>' is '~ Source<Dog>')
  Class* same_klass = nullptr; LibraryClass* same_lib_klass = nullptr;
  if(resolved) {
    GetProgramOrLibraryClass(impl_named, same_klass, same_lib_klass);
  }
  for(size_t i = 0; i < virtual_args.size(); ++i) {
    GenericVariance variance = GENERIC_INVARIANT;
    if(same_klass && i < same_klass->GetGenericClasses().size()) {
      variance = same_klass->GetGenericClasses()[i]->GetVariance();
    }
    else if(same_lib_klass && i < same_lib_klass->GetGenericClasses().size()) {
      variance = same_lib_klass->GetGenericClasses()[i]->GetVariance();
    }
    // (along the path to it: an invariant class above stops the variance,
    // 'Cell<Pair<T, Animal>>' is not a 'Cell<Pair<U, Dog>>', and an 'in'
    // turns it round, 'Sink<Pair<T, Dog>>' is a 'Sink<Pair<U, Animal>>')
    // (and so does an array: a 'Source[]<Dog>' is not a 'Source[]<Animal>',
    // as where one is passed or assigned)
    int inner_path = 0;
    if(virtual_type->GetDimension() > 0) {
      inner_path = 0;
    }
    else if(variance == GENERIC_COVARIANT) {
      inner_path = path;
    }
    else if(variance == GENERIC_CONTRAVARIANT) {
      inner_path = -path;
    }
    variance = inner_path > 0 ? GENERIC_COVARIANT : inner_path < 0 ? GENERIC_CONTRAVARIANT : GENERIC_INVARIANT;
    if(variance != GENERIC_INVARIANT && !virtual_args[i]->HasMethodGeneric() && !impl_args[i]->HasMethodGeneric() &&
       !NamesTypeParameter(impl_args[i], impl_class) && !(virtual_class && NamesTypeParameter(virtual_args[i], virtual_class))) {
      Type* impl_arg = TypeFactory::Instance()->MakeType(impl_args[i]);
      Type* virtual_arg = TypeFactory::Instance()->MakeType(virtual_args[i]);
      bool both = ResolveGenericArguments(impl_arg);
      if(both) {
        OtherClassScope other_scope(skip_use_check, bundle, virtual_class ? OtherClassBundle(virtual_class) : nullptr);
        both = ResolveGenericArguments(virtual_arg);
      }
      if(both && (FormatGenericType(impl_arg) == FormatGenericType(virtual_arg) ||
                  GenericArgumentMayFit(virtual_arg, impl_arg, variance, impl_class, false))) {
        continue;
      }
      if(both) {
        return false;
      }
    }
    if(!OverrideReturnShape(virtual_args[i], impl_args[i], virtual_class, impl_class, inner_path)) {
      return false;
    }
  }

  return true;
}

void ContextAnalyzer::CheckOverrideReturn(Class* impl_class, Method* impl_method, Type* virtual_return, const std::wstring &virtual_name, Class* virtual_class,
                                          const std::vector<Type*> &virtual_params)
{
  Type* impl_return = impl_method->GetReturn();

  // the virtual method's own type parameters, where they stand in its
  // parameters and its return
  {
    std::map<std::wstring, std::wstring> to_impl, to_virtual;
    const std::vector<Declaration*> impl_params = impl_method->GetDeclarations()->GetDeclarations();
    bool corresponds = true;
    for(size_t i = 0; corresponds && i < virtual_params.size() && i < impl_params.size(); ++i) {
      if(impl_params[i]->GetEntry()) {
        corresponds = MethodGenericsCorrespond(virtual_params[i], impl_params[i]->GetEntry()->GetType(), to_impl, to_virtual);
      }
    }
    if(corresponds && virtual_return && impl_return) {
      corresponds = MethodGenericsCorrespond(virtual_return, impl_return, to_impl, to_virtual);
    }
    if(!corresponds) {
      ProcessError(impl_method, L"A method uses its type parameters as the virtual method it implements does, each with the same bounds: '" +
                   impl_method->GetUserName() + L"' implements '" + virtual_name + L"'");
      return;
    }
  }

  if(!impl_return || !virtual_return || impl_return->GetType() != virtual_return->GetType()) {
    return;
  }

  // Around the virtual method's own type parameters the return is the same
  // type, position by position: a 'Make<T>(x : T) ~ Pair<T, Dog>' was
  // implemented '~ Pair<U, Cat>', the whole type passed over for naming one.
  if(virtual_return->HasMethodGeneric() && !OverrideReturnShape(virtual_return, impl_return, virtual_class, impl_class, 1)) {
    ProcessError(impl_method, L"A method returns what the virtual method it implements does: '" + impl_method->GetUserName() +
                 L"' implements '" + virtual_name + L"'");
    return;
  }

  // (a type parameter in the virtual method's own return is its own business)
  if(NamesTypeParameter(virtual_return, virtual_class)) {
    return;
  }

  bool differs = impl_return->GetDimension() != virtual_return->GetDimension();
  if(!differs && impl_return->GetType() == FUNC_TYPE) {
    // A function is returned as the one type the virtual method names, all
    // of it: '(String) ~ String' implemented '(Int) ~ Int', a '(Cell<Cat>) ~
    // Int' a '(Cell<Dog>) ~ Int', and in a 'Sub<T>' a '() ~ T' a '() ~ Dog'.
    // (With a type parameter of the implementing class in it, it is the
    // function a caller of the virtual method is given where the parameter's
    // bounds and the place it stands in let it be: in a 'Child<T : Dog>' a
    // '() ~ T' for a '() ~ Animal', and not a '(T) ~ Int' for a '(Dog) ~ Int'.
    // Every one was refused as soon as the parameter was found.)
    if(NamesTypeParameter(impl_return, impl_class)) {
      differs = !OverrideReturnShape(virtual_return, impl_return, virtual_class, impl_class, 1);
    }
    else {
      Type* impl_type = ResolvedSignatureType(impl_return, impl_class);
      Type* virtual_type = nullptr;
      {
        OtherClassScope other_scope(skip_use_check, bundle, virtual_class ? OtherClassBundle(virtual_class) : nullptr);
        virtual_type = ResolvedSignatureType(virtual_return, virtual_class ? virtual_class : impl_class);
      }
      // (but for the 'out' and 'in' of the classes in it, as where the
      // virtual method's own type parameters stand in it: OverrideReturnShape)
      differs = SignatureTypesDiffer(impl_type, virtual_type) && !OverrideReturnShape(virtual_return, impl_return, virtual_class, impl_class, 1);
    }
  }
  else if(!differs && impl_return->GetType() == CLASS_TYPE) {
    Type* virtual_named = TypeFactory::Instance()->MakeType(CLASS_TYPE, virtual_return->GetName());
    {
      OtherClassScope other_scope(skip_use_check, bundle, virtual_class ? OtherClassBundle(virtual_class) : nullptr);
      if(IsRowTypeName(virtual_named->GetName()) || !ResolveClassEnumType(virtual_named)) {
        return;
      }
    }

    // A type parameter, the implementing method's or its class's, is known
    // only by its bounds: in a 'Sub<T>' a 'Give() ~ T' implemented 'Give() ~
    // Dog', and a Sub<Cat> gave its Cat to a caller that asked for a Dog.
    const bool is_methods = !impl_return->GetMethodGeneric().empty();
    Class* generic_class = is_methods ? nullptr :
      impl_class->GetGenericClass(impl_return->GetClassGeneric().empty() ? impl_return->GetName() : impl_return->GetClassGeneric());
    if(is_methods || generic_class) {
      // (an array is of one class and no other, as a 'Dog[]' is refused for
      // an 'Animal[]': a 'T[]' of a 'T : Dog' was taken for one)
      if(impl_return->GetDimension() > 0) {
        ProcessError(impl_method, L"A method returns what the virtual method it implements does: '" + impl_method->GetUserName() +
                     L"' implements '" + virtual_name + L"'");
        return;
      }
      if(virtual_named->GetName() == L"System.Base") {
        return;
      }
      std::vector<std::wstring> bound_names;
      if(is_methods) {
        bound_names = impl_return->GetMethodGenericBounds();
        bound_names.push_back(impl_return->GetName());
      }
      else {
        const std::vector<Type*> bounds = generic_class->GetAllGenericInterfaces();
        for(size_t i = 0; i < bounds.size(); ++i) {
          bound_names.push_back(bounds[i]->GetName());
        }
      }
      differs = true;
      for(size_t i = 0; differs && i < bound_names.size(); ++i) {
        Type* bound = TypeFactory::Instance()->MakeType(CLASS_TYPE, bound_names[i]);
        Class* bound_klass = nullptr; LibraryClass* bound_lib_klass = nullptr;
        if(ResolveClassEnumType(bound, impl_class) && GetProgramOrLibraryClass(bound, bound_klass, bound_lib_klass) &&
           ValidDownCast(virtual_named->GetName(), bound_klass, bound_lib_klass)) {
          differs = false;
        }
      }
      if(differs) {
        ProcessError(impl_method, L"A method returns what the virtual method it implements does: '" + impl_method->GetUserName() +
                     L"' implements '" + virtual_name + L"'");
      }
      return;
    }

    // one generic class, with a type parameter among its arguments where the
    // virtual method names classes
    if(NamesTypeParameter(impl_return, impl_class)) {
      Type* impl_named = TypeFactory::Instance()->MakeType(CLASS_TYPE, impl_return->GetName());
      if(ResolveClassEnumType(impl_named, impl_class) && impl_named->GetName() == virtual_named->GetName()) {
        // (position by position, each type parameter by its bounds under
        // the variance of the path to it: every one was refused, the
        // 'Source<T>' of a 'Child<T : Animal>' for a Source<Animal> too)
        if(!OverrideReturnShape(virtual_return, impl_return, virtual_class, impl_class, 1)) {
          ProcessError(impl_method, L"A method returns what the virtual method it implements does: '" + impl_method->GetUserName() +
                       L"' implements '" + virtual_name + L"'");
        }
        return;
      }
      // Another class than the virtual method's: one derived from it, or not
      // the same thing at all. With a type parameter of the method among its
      // arguments nothing more was asked, and a 'Make<U>(x : U) ~ Source<U>'
      // implemented a 'Make<T>(x : T) ~ Cell<Dog>'; with one of the class's,
      // the arguments were resolved first and the check left where that failed.
      if(impl_named->GetName() != virtual_named->GetName() && !impl_named->GetName().empty()) {
        Class* other_klass = nullptr; LibraryClass* other_lib_klass = nullptr;
        if(GetProgramOrLibraryClass(impl_named, other_klass, other_lib_klass)) {
          if(differs || !ValidDownCast(virtual_named->GetName(), other_klass, other_lib_klass)) {
            ProcessError(impl_method, L"A method returns what the virtual method it implements does: '" + impl_method->GetUserName() +
                         L"' implements '" + virtual_name + L"'");
          }
          return;
        }
      }
      if(impl_return->HasMethodGeneric()) {
        return;
      }
    }

    Type* impl_type = TypeFactory::Instance()->MakeType(impl_return);
    Type* virtual_type = TypeFactory::Instance()->MakeType(virtual_return);
    if(!ResolveGenericArguments(impl_type)) {
      return;
    }
    {
      // the virtual method's return type, in its own class's bundle
      OtherClassScope other_scope(skip_use_check, bundle, virtual_class ? OtherClassBundle(virtual_class) : nullptr);
      if(!ResolveGenericArguments(virtual_type)) {
        return;
      }
    }

    if(impl_type->GetName() != virtual_type->GetName()) {
      Class* impl_klass = nullptr; LibraryClass* impl_lib_klass = nullptr;
      differs = impl_type->GetDimension() > 0 || !GetProgramOrLibraryClass(impl_type, impl_klass, impl_lib_klass) ||
        !ValidDownCast(virtual_type->GetName(), impl_klass, impl_lib_klass);
    }
    else {
      differs = FormatGenericType(impl_type) != FormatGenericType(virtual_type);
      // By the class's own 'out' and 'in', as the value would be converted
      // where it is returned: a 'Get() ~ Source<Animal>' is implemented
      // '~ Source<Dog>', and not the other way.
      Class* same_klass = nullptr; LibraryClass* same_lib_klass = nullptr;
      const std::vector<Type*> impl_args = impl_type->GetGenerics();
      const std::vector<Type*> virtual_args = virtual_type->GetGenerics();
      if(differs && impl_type->GetDimension() == 0 && impl_args.size() == virtual_args.size() &&
         GetProgramOrLibraryClass(impl_type, same_klass, same_lib_klass)) {
        bool fits = true;
        bool varies = false;
        for(size_t i = 0; fits && i < impl_args.size(); ++i) {
          GenericVariance variance = GENERIC_INVARIANT;
          if(same_klass && i < same_klass->GetGenericClasses().size()) {
            variance = same_klass->GetGenericClasses()[i]->GetVariance();
          }
          else if(same_lib_klass && i < same_lib_klass->GetGenericClasses().size()) {
            variance = same_lib_klass->GetGenericClasses()[i]->GetVariance();
          }
          if(variance == GENERIC_INVARIANT) {
            fits = FormatGenericType(impl_args[i]) == FormatGenericType(virtual_args[i]);
          }
          else {
            varies = true;
            fits = GenericArgumentMayFit(virtual_args[i], impl_args[i], variance, impl_class, false);
          }
        }
        differs = !(fits && varies);
      }
    }
  }

  if(differs) {
    ProcessError(impl_method, L"A method returns what the virtual method it implements does: '" + impl_method->GetUserName() +
                 L"' implements '" + virtual_name + L"'");
  }
}

/****************************
 * Checks for virtual method
 * implementations
 ****************************/
bool ContextAnalyzer::AnalyzeVirtualMethods(Class* impl_class, Class* virtual_class, [[maybe_unused]] const int depth)
{
  std::wstring error_msg;

  std::vector<Method*> virtual_class_methods = virtual_class->GetMethods();
  for(size_t i = 0; i < virtual_class_methods.size(); ++i) {
    Method* virtual_method = virtual_class_methods[i];
    if(virtual_method->IsVirtual()) {
      const std::wstring virtual_method_name = virtual_method->GetEncodedName();
      // search for implementation method via signature
      const size_t offset = virtual_method_name.find(':');
      if(offset != std::wstring::npos) {
        const std::wstring encoded_name = impl_class->GetName() + virtual_method_name.substr(offset);
        Method* impl_method = impl_class->GetMethod(encoded_name);
        if(impl_method) {
          AnalyzeVirtualMethod(impl_class, impl_method->GetMethodType(), impl_method->GetReturn(),
                               impl_method->IsStatic(), impl_method->IsVirtual(), virtual_method);
          {
            std::vector<Type*> virtual_params;
            const std::vector<Declaration*> virtual_declarations = virtual_method->GetDeclarations()->GetDeclarations();
            for(size_t j = 0; j < virtual_declarations.size(); ++j) {
              virtual_params.push_back(virtual_declarations[j]->GetEntry() ? virtual_declarations[j]->GetEntry()->GetType() : nullptr);
            }
            CheckOverrideReturn(impl_class, impl_method, virtual_method->GetReturn(), virtual_method->GetUserName(), virtual_method->GetClass(), virtual_params);
          }
        }
        else {
          error_msg += L"\n\tMissing: '";
          error_msg += virtual_method->GetUserName();
          error_msg += L'\'';
        }
      }
    }
  }

  const bool success = error_msg.empty();
  if(!success) {
    ProcessError(impl_class, L"Virtual methods/functions from '" + virtual_class->GetName() +
                 L"' have not been implemented:" + error_msg);
  }

  return success;
}

/****************************
 * Checks for interface
 * implementations
 ****************************/
void ContextAnalyzer::AnalyzeInterfaces(Class* klass, const int depth)
{
  ResolveSiteScope site_scope(resolve_site, klass);
  const std::vector<std::wstring> interface_names = klass->GetInterfaceNames();
  std::vector<Class*> interfaces;
  std::vector<LibraryClass*> lib_interfaces;
  for(size_t i = 0; i < interface_names.size(); ++i) {
    const std::wstring &interface_name = interface_names[i];
    Class* inf_klass = SearchProgramClasses(interface_name);
    if(inf_klass) {
      if(!inf_klass->IsInterface()) {
        ProcessError(klass, L"Expected an interface type");
        return;
      }

      // ensure interface methods are virtual
      std::vector<Method*> methods = inf_klass->GetMethods();
      for(size_t i = 0; i < methods.size(); ++i) {
        if(!methods[i]->IsVirtual()) {
          ProcessError(methods[i], L"Interface method must be defined as 'virtual'");
        }
      }
      // ensure implementation
      if(!AnalyzeVirtualMethods(klass, inf_klass, depth)) {
        ProcessError(klass, L"Not all methods have been implemented for the interface: " + inf_klass->GetName());
      }
      else {
        // add interface
        inf_klass->SetCalled(true);
        inf_klass->AddChild(klass);
        interfaces.push_back(inf_klass);
      }
    }
    else {
      LibraryClass* inf_lib_klass = SearchLibraryClasses(interface_name, program->GetLibUses(current_class->GetFileName()));
      if(inf_lib_klass) {
        if(!inf_lib_klass->IsInterface()) {
          ProcessError(klass, L"Expected an interface type");
          return;
        }

        // ensure interface methods are virtual
        std::map<const std::wstring, LibraryMethod*> lib_methods = inf_lib_klass->GetMethods();
        std::map<const std::wstring, LibraryMethod*>::iterator iter;
        for(iter = lib_methods.begin(); iter != lib_methods.end(); ++iter) {
          LibraryMethod* lib_method = iter->second;
          if(!lib_method->IsVirtual()) {
            ProcessError(klass, L"Interface method must be defined as 'virtual'");
          }
        }
        // ensure implementation
        if(!AnalyzeVirtualMethods(klass, inf_lib_klass, depth)) {
          ProcessError(klass, L"Not all methods have been implemented for the interface: '" +
                       inf_lib_klass->GetName() + L"'");
        }
        else {
          // add interface
          inf_lib_klass->SetCalled(true);
          inf_lib_klass->AddChild(klass);
          lib_interfaces.push_back(inf_lib_klass);
        }
      }
      else {
        ProcessError(klass, L"Undefined interface: '" + interface_name + L"'");
      }
    }
  }
  // save interfaces
  klass->SetInterfaces(interfaces);
  klass->SetLibraryInterfaces(lib_interfaces);
}

/****************************
 * Analyzes virtual method, which
 * are made when compiling shared
 * libraries.
 ****************************/
void ContextAnalyzer::AnalyzeVirtualMethod(Class* impl_class, MethodType impl_mthd_type, Type* impl_return,
                                           bool impl_is_static, [[maybe_unused]] bool impl_is_virtual, Method* virtual_method)
{
  // check method types
  const std::wstring virtual_class_name = (virtual_method->GetClass() ? virtual_method->GetClass()->GetName() : impl_class->GetName());
  if(impl_mthd_type != virtual_method->GetMethodType()) {
    ProcessError(impl_class, L"Not all virtual methods have been defined for class/interface: " +
                 virtual_class_name);
  }
  // check method returns
  Type* virtual_return = virtual_method->GetReturn();
  if(!virtual_return) {
    return;
  }
  if(impl_return->GetType() != virtual_return->GetType()) {
    ProcessError(impl_class, L"Not all virtual methods have been defined for class/interface: " +
                 virtual_class_name);
  }
  else if(impl_return->GetType() == CLASS_TYPE &&
          impl_return->GetName() != virtual_return->GetName()) {
    Class* impl_cls = SearchProgramClasses(impl_return->GetName());
    Class* virtual_cls = nullptr;
    {
      // the interface's return type, in the interface's bundle
      OtherClassScope other_scope(skip_use_check, bundle, OtherClassBundle(virtual_method->GetClass()));
      virtual_cls = SearchProgramClasses(virtual_return->GetName());
    }
    if(impl_cls && virtual_cls && impl_cls != virtual_cls) {
      LibraryClass* impl_lib_cls = SearchLibraryClasses(impl_return->GetName(),
                                                                program->GetLibUses(current_class->GetFileName()));
      LibraryClass* virtual_lib_cls = SearchLibraryClasses(virtual_return->GetName(),
                                                                   program->GetLibUses(current_class->GetFileName()));
      if(impl_lib_cls && virtual_lib_cls && impl_lib_cls != virtual_lib_cls) {
        ProcessError(impl_class, L"Not all virtual methods have been defined for class/interface: " +
                     virtual_method->GetClass()->GetName());
      }
    }
  }
  // check function vs. method
  if(impl_is_static != virtual_method->IsStatic()) {
    ProcessError(impl_class, L"Not all virtual methods have been defined for class/interface: " +
                 virtual_method->GetClass()->GetName());
  }
}

/****************************
 * Analyzes virtual method, which
 * are made when compiling shared
 * libraries.
 ****************************/
bool ContextAnalyzer::AnalyzeVirtualMethods(Class* impl_class, LibraryClass* lib_virtual_class, [[maybe_unused]] const int depth)
{
  std::wstring error_msg;

  std::map<const std::wstring, LibraryMethod*>::iterator iter;
  std::map<const std::wstring, LibraryMethod*> lib_virtual_class_methods = lib_virtual_class->GetMethods();
  for(iter = lib_virtual_class_methods.begin(); iter != lib_virtual_class_methods.end(); ++iter) {
    LibraryMethod* virtual_method = iter->second;
    if(virtual_method->IsVirtual()) {
      const std::wstring virtual_method_name = virtual_method->GetName();
      // search for implementation method via signature
      const size_t offset = virtual_method_name.find(':');
      if(offset != std::wstring::npos) {
        const std::wstring encoded_name = impl_class->GetName() + virtual_method_name.substr(offset);
        Method* impl_method = impl_class->GetMethod(encoded_name);
        if(impl_method) {
          AnalyzeVirtualMethod(impl_class, impl_method->GetMethodType(), impl_method->GetReturn(),
                               impl_method->IsStatic(), impl_method->IsVirtual(), virtual_method);
          CheckOverrideReturn(impl_class, impl_method, virtual_method->GetReturn(), virtual_method->GetUserName(), nullptr, virtual_method->GetDeclarationTypes());
        }
        else {
          error_msg += L"\n\tMissing: '";
          error_msg += virtual_method->GetUserName();
          error_msg += L'\'';
        }
      }
    }
  }

  const bool success = error_msg.empty();
  if(!success) {
    ProcessError(impl_class, L"Virtual methods/functions from '" + lib_virtual_class->GetName() +
                 L"' have not been implemented:" + error_msg);
  }

  return success;
}

/****************************
 * Analyzes virtual method, which
 * are made when compiling shared
 * libraries.
 ****************************/
void ContextAnalyzer::AnalyzeVirtualMethod(Class* impl_class, MethodType impl_mthd_type, Type* impl_return,
                                           bool impl_is_static, bool impl_is_virtual, LibraryMethod* virtual_method)
{
  // check method types
  if(impl_mthd_type != virtual_method->GetMethodType()) {
    ProcessError(impl_class, L"Not all virtual methods have been defined for class/interface: " +
                 virtual_method->GetLibraryClass()->GetName());
  }
  // check method returns
  Type* virtual_return = virtual_method->GetReturn();
  if(impl_return->GetType() != virtual_return->GetType()) {
    ProcessError(impl_class, L"Not all virtual methods have been defined for class/interface: " +
                 virtual_method->GetLibraryClass()->GetName());
  }
  else if(impl_return->GetType() == CLASS_TYPE &&
          impl_return->GetName() != virtual_return->GetName()) {
    Class* impl_cls = SearchProgramClasses(impl_return->GetName());
    Class* virtual_cls = SearchProgramClasses(virtual_return->GetName());
    if(impl_cls && virtual_cls && impl_cls != virtual_cls) {
      LibraryClass* impl_lib_cls = SearchLibraryClasses(impl_return->GetName(),
                                                                program->GetLibUses(current_class->GetFileName()));
      LibraryClass* virtual_lib_cls = SearchLibraryClasses(virtual_return->GetName(),
                                                                   program->GetLibUses(current_class->GetFileName()));
      if(impl_lib_cls && virtual_lib_cls && impl_lib_cls != virtual_lib_cls) {
        ProcessError(impl_class, L"Not all virtual methods have been defined for class/interface: " +
                     virtual_method->GetLibraryClass()->GetName());
      }
    }
  }
  // check function vs. method
  if(impl_is_static != virtual_method->IsStatic()) {
    ProcessError(impl_class, L"Not all virtual methods have been defined for class/interface: " +
                 virtual_method->GetLibraryClass()->GetName());
  }
  // check virtual
  if(impl_is_virtual) {
    ProcessError(impl_class, L"Implementation method cannot be virtual");
  }
}

/****************************
 * Analyzes a method
 ****************************/
void ContextAnalyzer::AnalyzeMethod(Method* method, const int depth)
{
  ResolveSiteScope site_scope(resolve_site, method);
#ifdef _DEBUG
  std::wstring msg = L"(method: name='" + method->GetName() + L"; parsed='" + method->GetParsedName() + L"')";
  Debug(msg, method->GetLineNumber(), depth);
#endif

#ifdef _DIAG_LIB
  diagnostic_expressions.clear();
#endif
  method->SetId();
  current_method = method;
  current_table = symbol_table->GetSymbolTable(method->GetParsedName());
  method->SetSymbolTable(current_table);

  // declarations
  std::vector<Declaration*> declarations = method->GetDeclarations()->GetDeclarations();

  // 'Sum<T : Named & Aged>': the bounds after the first, by their full names,
  // in the method and where 'T' stands in its signature (a library keeps them
  // there for its callers)
  if(!method->IsLambda() && !method->GetGenericBounds().empty()) {
    const std::map<std::wstring, std::vector<std::wstring> > all_bounds = method->GetGenericBounds();
    for(std::map<std::wstring, std::vector<std::wstring> >::const_iterator iter = all_bounds.begin(); iter != all_bounds.end(); ++iter) {
      std::vector<std::wstring> resolved;
      for(size_t i = 0; i < iter->second.size(); ++i) {
        Type* bound = TypeFactory::Instance()->MakeType(CLASS_TYPE, iter->second[i]);
        Class* bound_klass = nullptr; LibraryClass* bound_lib_klass = nullptr;
        // (the first is what the parameter was erased to, and is checked where it stands)
        if(i == 0) {
          resolved.push_back(ResolveClassEnumType(bound, current_class) ? bound->GetName() : iter->second[i]);
          if(GetProgramOrLibraryClass(bound, bound_klass, bound_lib_klass)) {
            GenericClassAsBound(iter->first, bound_klass, bound_lib_klass, method);
          }
          else if(!iter->second[i].empty() && iter->second[i] != L"System.Base" && iter->second[i] != L"Base") {
            // (a parameter that stands nowhere in the signature had its
            // bound looked up nowhere: 'Count<T : NoSuchBound>() ~ Int')
            ProcessError(method, L"Undefined backing generic interface: '" + FormatTypeString(iter->second[i]) + L"'");
          }
        }
        else if(method->HasGenericName(bound->GetName()) || current_class->GetGenericClass(bound->GetName()) ||
                !ResolveClassEnumType(bound, current_class) || !GetProgramOrLibraryClass(bound, bound_klass, bound_lib_klass)) {
          ProcessError(method, L"Undefined backing generic interface: '" + FormatTypeString(iter->second[i]) + L"'");
        }
        else {
          resolved.push_back(bound->GetName());
          GenericClassAsBound(iter->first, bound_klass, bound_lib_klass, method);
        }
      }
      method->SetGenericBounds(iter->first, resolved);
    }
    for(size_t i = 0; i < declarations.size(); ++i) {
      if(declarations[i]->GetEntry()) {
        ResolveMethodGenericBounds(declarations[i]->GetEntry()->GetType(), method);
      }
    }
    ResolveMethodGenericBounds(method->GetReturn(), method);
  }
  if(!method->IsLambda()) {
    CheckBoundArguments(method->GetBoundArguments(), current_class, method, method, L"");
    // A method's type parameter with the name of one of its class: the two
    // read as one, so in a 'Box<T>' a 'Pick<T>(x : T) ~ T' returned the
    // class's '@value' and a Box<Cat> gave a caller its Dog. (A function has
    // no instance, and the class's are not in it.)
    // Nor the name of the class itself, in a method or a function: in a
    // 'Token' a 'Value<Token>(x : Token)' takes anything where it reads as
    // taking a Token, and the class cannot be named in it.
    {
      const std::wstring class_name = current_class->GetName();
      const size_t class_start = class_name.find_last_of(L'.');
      const std::wstring short_name = class_start == std::wstring::npos ? class_name : class_name.substr(class_start + 1);
      const std::map<std::wstring, std::vector<std::wstring> > own = method->GetGenericBounds();
      for(std::map<std::wstring, std::vector<std::wstring> >::const_iterator iter = own.begin(); iter != own.end(); ++iter) {
        if(iter->first == class_name || iter->first == short_name) {
          ProcessError(method, L"Type parameter '" + iter->first + L"' of '" + method->GetUserName() + L"' has the name of its class '" +
                       FormatTypeString(class_name) + L"': in the method the name would mean both. Rename the type parameter");
        }
      }
    }
    if(!method->IsStatic()) {
      const std::map<std::wstring, std::vector<std::wstring> > own = method->GetGenericBounds();
      for(std::map<std::wstring, std::vector<std::wstring> >::const_iterator iter = own.begin(); iter != own.end(); ++iter) {
        if(current_class->GetGenericClass(iter->first)) {
          ProcessError(method, L"Type parameter '" + iter->first + L"' of '" + method->GetUserName() + L"' has the name of a type parameter of its class '" +
                       FormatTypeString(current_class->GetName()) + L"': in the method the name would mean both. Rename one of them");
        }
      }
    }
  }
  for(size_t i = 0; i < declarations.size(); ++i) {
    Declaration* declaration = declarations[i];
    AnalyzeDeclaration(declaration, current_class, depth + 1);
    declaration->SetParameter();
  }

  // the return type's generic classes are held to their parameters, as a
  // parameter's are: '~ Tagged<Dog>' was declared for a Dog that is not Named
  Type* declared_rtrn = method->GetReturn();
  FunctionUsesClassParameter(declared_rtrn, method);
  // ('~ Cell<T<Dog>>', '~ () ~ T<Dog>': a type parameter is not a generic
  // class, in a return type as in a declaration's)
  if(!TypeParameterWithArguments(declared_rtrn, current_class).empty()) {
    ProcessError(method, L"Type parameter '" + TypeParameterWithArguments(declared_rtrn, current_class) + L"' takes no type arguments");
  }
  else if(!PlainClassWithArguments(declared_rtrn).empty()) {
    ProcessError(method, L"Class '" + FormatTypeString(PlainClassWithArguments(declared_rtrn)) + L"' takes no type arguments");
  }
  if(declared_rtrn && declared_rtrn->GetType() == CLASS_TYPE && declared_rtrn->HasGenerics() &&
     ResolveClassEnumType(declared_rtrn, current_class)) {
    ValidateConcrete(declared_rtrn, declared_rtrn, method, depth, current_class);
  }
  else if(declared_rtrn && declared_rtrn->GetType() == FUNC_TYPE) {
    AnalyzeVariableFunctionParameters(declared_rtrn, method, current_class);
    ValidateFunctionConcretes(declared_rtrn, method, depth, current_class);
  }

  // 'out' and 'in' type parameters, where this method takes and gives them. A
  // constructor is not called on a value of the class, so it may take either.
  bool has_variance = false;
  for(Class* generic_class : current_class->GetGenericClasses()) {
    if(generic_class->GetVariance() != GENERIC_INVARIANT) {
      has_variance = true;
    }
  }
  // (nor is a private method called from outside, and inside it is held to
  // this instance where it takes or gives one against its side: SelfOnlyCall)
  if(has_variance && method->GetMethodType() != NEW_PUBLIC_METHOD && method->GetMethodType() != NEW_PRIVATE_METHOD && !method->IsLambda() &&
     !(method->GetMethodType() == PRIVATE_METHOD && !method->IsStatic())) {
    for(size_t i = 0; i < declarations.size(); ++i) {
      if(declarations[i]->GetEntry()) {
        CheckVariancePlace(declarations[i]->GetEntry()->GetType(), -1, method, current_class);
      }
    }
    CheckVariancePlace(method->GetReturn(), 1, method, current_class);
  }

  // process statements if function/method is not virtual
  if(!method->IsVirtual()) {
    // statements
    std::vector<Statement*> statements = method->GetStatements()->GetStatements();
    for(size_t i = 0; i < statements.size(); ++i) {
      AnalyzeStatement(statements[i], depth + 1);
    }
    FlushPendingChoices(0, depth);

    // check for parent call
    if((method->GetMethodType() == NEW_PUBLIC_METHOD || method->GetMethodType() == NEW_PRIVATE_METHOD) &&
       (current_class->GetParent() || (current_class->GetLibraryParent() && current_class->GetLibraryParent()->GetName() != SYSTEM_BASE_NAME))) {
      if(statements.size() == 0 || statements.front()->GetStatementType() != METHOD_CALL_STMT) {
        if(!method->IsAlt() && !current_class->IsInterface()) {
          ProcessError(method, L"Parent call required");
        }
      }
      else {
        MethodCall* mthd_call = static_cast<MethodCall*>(statements.front());
        if(mthd_call->GetCallType() != PARENT_CALL && !current_class->IsInterface()) {
          ProcessError(method, L"Parent call required");
        }
      }
    }

    // check for return
    if(method->GetMethodType() != NEW_PUBLIC_METHOD && method->GetMethodType() != NEW_PRIVATE_METHOD &&
       method->GetReturn() && method->GetReturn()->GetType() != NIL_TYPE) {
#ifdef _SYSTEM
      // The system library is exempt only where the check cannot see the
      // return: a trap leaves the method's value itself, and a compiler
      // intrinsic (Base->Try) has no body. It used to be exempt outright, so
      // lang.obs shipped Runtime->CommandOutput(c), Alarm->GetInterval() and
      // UDPSocketServer->Bind() with a return type and no return, and a call
      // to the first crashed.
      const bool exempt = method->GetStatements()->GetStatements().empty() ||
        HasSystemStatement(method->GetStatements());
#else
      const bool exempt = false;
#endif
      // an alternate forwards to the original, which returns; a named-argument
      // forwarder that only reorders has no statements at all (#1244)
      if(!exempt && !method->IsAlt() && !AnalyzeReturnPaths(method->GetStatements(), depth + 1)) {
        ProcessError(method, L"All method/function paths must return a value");
      }

#ifndef _SYSTEM
      AnalyzeDeadReturns(method->GetStatements(), depth + 1);
#endif
    }

    // check program main
    const std::wstring main_str = current_class->GetName() + L":Main:o.System.String*,";
    if(method->GetEncodedName() == main_str) {
      if(main_found) {
        ProcessError(method, L"The 'Main(args)' function has already been defined");
      }
      else if(method->IsStatic()) {
        current_class->SetCalled(true);
        program->SetStart(current_class, method);
        main_found = true;
      }

      if(main_found && (is_lib)) {
        ProcessError(method, L"Libraries and web applications may not define a 'Main(args)' function");
      }
    }
  }

  // check for unreferenced variables
  CheckUnreferencedVariables(method);

#ifdef _DIAG_LIB
  current_method->SetExpressions(diagnostic_expressions);
#endif
}

/****************************
 * Check for unreferenced variables
 ****************************/
void ContextAnalyzer::CheckUnreferencedVariables(Method* method)
{
  std::vector<SymbolEntry*> entries = current_table->GetEntries();
  for(size_t i = 0; i < entries.size(); ++i) {
    SymbolEntry* entry = entries[i];
    if(entry->IsLocal()) {
      // check for unreferenced variables
      std::vector<Variable*> variables = entry->GetVariables();
      if(!entry->IsParameter() && !entry->IsLoaded()) {
        const int start_line = method->GetLineNumber();
        const int end_line = method->GetEndLineNumber();
        for(size_t j = 0; j < variables.size(); ++j) {
          Variable* variable = variables[j];
          // range check required for method overloading (not ideal)
          if(variable->GetLineNumber() >= start_line && variable->GetLineNumber() < end_line) {
            ProcessWarning(variable, L"Variable '" + variable->GetName() + L"' is unreferenced");
          }
        }
      }
    }
  }
}

/****************************
 * Auto-wraps a bare lambda `\(...) => body` into `FuncRef->New(lambda)<R>`
 * when it appears where a FuncRef<R> is expected (assignment, return, etc.),
 * so the lambda body's return type is inferred from R. Returns the original
 * expression unchanged when no wrapping applies.
 ****************************/
Expression* ContextAnalyzer::WrapBareLambdaInFuncRef(Expression* expression, Type* expected, const int depth)
{
  // the expected type may carry the short ("FuncRef") or qualified
  // ("System.FuncRef") name depending on where it was resolved
  if(expression && expression->GetExpressionType() == LAMBDA_EXPR && expected &&
     expected->GetType() == CLASS_TYPE &&
     (expected->GetName() == L"System.FuncRef" || expected->GetName() == L"FuncRef")) {
    Lambda* lambda = static_cast<Lambda*>(expression);
    // only bare lambdas: no explicit `~ R :` signature and no alias name
    if(!lambda->GetLambdaType() && lambda->GetName().empty()) {
      const std::vector<Type*> generics = expected->GetGenerics();
      if(generics.size() == 1) {
        const std::wstring file_name = lambda->GetFileName();
        const int line_num = lambda->GetLineNumber();
        const int line_pos = lambda->GetLinePosition();

        ExpressionList* args = TreeFactory::Instance()->MakeExpressionList();
        args->AddExpression(lambda);
        MethodCall* wrap = TreeFactory::Instance()->MakeMethodCall(
          file_name, line_num, line_pos, line_num, line_pos, NEW_INST_CALL, L"FuncRef", args);

        std::vector<Type*> concrete;
        concrete.push_back(TypeFactory::Instance()->MakeType(generics[0]));
        wrap->SetConcreteTypes(concrete);
        return wrap;
      }
    }
  }

  return expression;
}

/****************************
 * Method reference without ceremony: `Class->Function` (no argument list, no
 * `~ R`) where a function value is wanted becomes
 * `FuncNRef->New(Class->Function(T1, ...) ~ R)<T1, ..., R>`, the signature read
 * from the function itself. The rewrite is the long form the programmer would
 * have written, so everything after it is the existing, tested path.
 * `expected` is the target type when the context has one (assignment, return)
 * and null for a call argument; with a target it must be a FuncRef class.
 * Anything that is not clearly a reference to one static function of a class
 * is returned unchanged.
 ****************************/
Expression* ContextAnalyzer::WrapMethodReferenceInFuncRef(Expression* expression, Type* expected, const int depth)
{
  if(!expression || expression->GetExpressionType() != METHOD_CALL_EXPR) {
    return expression;
  }

  MethodCall* ref = static_cast<MethodCall*>(expression);
  if(ref->GetCallType() != ENUM_CALL || ref->GetCallingParameters() || ref->IsFunctionDefinition() ||
     ref->GetMethodCall() || ref->GetVariable() || ref->GetCastType() || ref->GetTypeOf() ||
     ref->GetMethodName().empty() || ref->GetVariableName().empty()) {
    return expression;
  }

  if(expected && !(expected->GetType() == CLASS_TYPE && expected->GetDimension() == 0 &&
     (expected->GetName() == L"System.FuncRef" || expected->GetName() == L"FuncRef" ||
      expected->GetName() == L"System.Func2Ref" || expected->GetName() == L"Func2Ref" ||
      expected->GetName() == L"System.Func3Ref" || expected->GetName() == L"Func3Ref" ||
      expected->GetName() == L"System.Func4Ref" || expected->GetName() == L"Func4Ref"))) {
    return expression;
  }

  // the left side must name a class (a variable of that name is a field or local access)
  Class* klass = nullptr;
  LibraryClass* lib_klass = nullptr;
  if(!GetProgramOrLibraryClass(ref->GetVariableName(), klass, lib_klass)) {
    return expression;
  }

  // the candidate functions: those named so, in the class itself
  std::vector<Type*> param_types;
  Type* rtrn_type = nullptr;
  size_t named = 0;
  bool all_static = true;
  if(klass) {
    const std::vector<Method*> methods = klass->GetUnqualifiedMethods(ref->GetMethodName());
    named = methods.size();
    for(Method* method : methods) {
      all_static = all_static && method->IsStatic();
    }
    if(named == 1 && all_static && !methods[0]->IsVirtual() && !methods[0]->IsLambda()) {
      for(Declaration* dclr : methods[0]->GetDeclarations()->GetDeclarations()) {
        param_types.push_back(dclr->GetEntry() ? dclr->GetEntry()->GetType() : nullptr);
      }
      rtrn_type = methods[0]->GetReturn();
    }
  }
  else if(lib_klass) {
    const std::vector<LibraryMethod*> methods = lib_klass->GetUnqualifiedMethods(ref->GetMethodName());
    named = methods.size();
    for(LibraryMethod* method : methods) {
      all_static = all_static && method->IsStatic();
    }
    if(named == 1 && all_static && !methods[0]->IsVirtual()) {
      param_types = methods[0]->GetDeclarationTypes();
      rtrn_type = methods[0]->GetReturn();
    }
  }

  // not a function of that class: an enum item, a constant, ... as before
  if(named == 0 || !all_static) {
    return expression;
  }

  const std::wstring long_form = L"write the full reference: Func2Ref->New(" + ref->GetVariableName() + L"->" +
    ref->GetMethodName() + L"(<types>) ~ <type>)<<types>>";
  if(named > 1) {
    ProcessError(expression, L"'" + ref->GetVariableName() + L"->" + ref->GetMethodName() +
                 L"' is overloaded, so the reference is ambiguous; " + long_form);
    return expression;
  }

  // a FuncRef takes plain class types (the long form cannot spell a generic one
  // either): not primitives, arrays, generics or Nil, and at most 3 arguments
  bool shaped = rtrn_type && param_types.size() <= 3 && rtrn_type->GetType() == CLASS_TYPE && rtrn_type->GetDimension() == 0 &&
    rtrn_type->GetGenerics().empty();
  for(size_t i = 0; shaped && i < param_types.size(); ++i) {
    shaped = param_types[i] && param_types[i]->GetType() == CLASS_TYPE && param_types[i]->GetDimension() == 0 &&
      param_types[i]->GetGenerics().empty();
  }
  if(!shaped) {
    ProcessError(expression, L"Cannot take '" + ref->GetVariableName() + L"->" + ref->GetMethodName() +
                 L"' as a function reference: its arguments and return must be plain classes, not Int/Float/arrays/generics (at most 3 arguments); " + long_form);
    return expression;
  }

  const std::wstring file_name = expression->GetFileName();
  const int line_num = expression->GetLineNumber();
  const int line_pos = expression->GetLinePosition();

  std::vector<Type*> concrete;
  ExpressionList* func_params = TreeFactory::Instance()->MakeExpressionList();
  for(Type* param_type : param_types) {
    Type* copy = TypeFactory::Instance()->MakeType(param_type);
    ResolveClassEnumType(copy);
    Variable* name = TreeFactory::Instance()->MakeVariable(file_name, line_num, line_pos, copy->GetName());
    func_params->AddExpression(name);
    concrete.push_back(copy);
  }
  Type* rtrn_copy = TypeFactory::Instance()->MakeType(rtrn_type);
  ResolveClassEnumType(rtrn_copy);
  concrete.push_back(rtrn_copy);

  MethodCall* func_def = TreeFactory::Instance()->MakeMethodCall(file_name, line_num, line_pos, line_num, line_pos,
                           line_num, line_pos,
                           ref->GetVariableName(), ref->GetMethodName(), func_params);
  func_def->SetFunctionalReturn(TypeFactory::Instance()->MakeType(rtrn_copy));

  static const wchar_t* const wrappers[] = { L"FuncRef", L"Func2Ref", L"Func3Ref", L"Func4Ref" };
  ExpressionList* args = TreeFactory::Instance()->MakeExpressionList();
  args->AddExpression(func_def);
  MethodCall* wrap = TreeFactory::Instance()->MakeMethodCall(file_name, line_num, line_pos, line_num, line_pos,
                                                             NEW_INST_CALL, wrappers[param_types.size()], args);
  wrap->SetConcreteTypes(concrete);
  return wrap;
}

/****************************
 * Collection literal: an array literal `[a, b, c]` where a Vector, CompareVector,
 * IntVector or FloatVector is wanted (a declaration or assignment target, a
 * `return`) is `Vector->New([a, b, c])<T>`, the constructor those classes already
 * have for an array. The literal is typed by the target, so `v : Vector<IntRef> := [x, y]`
 * needs neither the `->New(..)<IntRef>` nor an AddBack per element. The result is
 * the long form the programmer would have written; anything else is unchanged.
 ****************************/
Expression* ContextAnalyzer::WrapCollectionLiteral(Expression* expression, Type* expected, const int depth)
{
  if(!expression || expression->GetExpressionType() != STAT_ARY_EXPR || !expected ||
     expected->GetType() != CLASS_TYPE || expected->GetDimension() != 0) {
    return expression;
  }

  const std::wstring name = expected->GetName();
  const size_t dot = name.rfind(L'.');
  const std::wstring bare = dot == std::wstring::npos ? name : name.substr(dot + 1);
  const std::wstring scope = dot == std::wstring::npos ? L"" : name.substr(0, dot);
  if(!(scope.empty() || scope == L"Collection") ||
     !(bare == L"Vector" || bare == L"CompareVector" || bare == L"IntVector" || bare == L"FloatVector")) {
    return expression;
  }

  const bool generic = bare == L"Vector" || bare == L"CompareVector";
  const std::vector<Type*> generics = expected->GetGenerics();
  if(generic != (generics.size() == 1)) {
    return expression;
  }

  // The elements take their type from the target too.
  if(generic && static_cast<StaticArray*>(expression)->GetDimension() == 1) {
    Type* element_type = TypeFactory::Instance()->MakeType(generics[0]);
    EntryType held = NIL_TYPE;
    const std::wstring& element_name = element_type->GetName();
    if(HolderPrimitive(element_type, held)) {
      // A Vector of a holder ('v : Vector<IntRef> := [1, n, 3];'): each number is boxed as
      // that holder where the array is built (AnalyzeDynamicArray), by the rule that boxes
      // an argument: 'IntRef->New(1)'. Left as written, the array was an Int[] and the
      // constructor's error said nothing of the elements.
      static_cast<StaticArray*>(expression)->SetBoxAs(element_type);
    }
    else if(element_name == L"System.FuncRef" || element_name == L"FuncRef" ||
            element_name == L"System.Func2Ref" || element_name == L"Func2Ref" ||
            element_name == L"System.Func3Ref" || element_name == L"Func3Ref" ||
            element_name == L"System.Func4Ref" || element_name == L"Func4Ref") {
      // A Vector of function values ('[Text->Upper, Text->Twice]'): an element that names a
      // function is the reference it would be as an argument (WrapMethodReferenceInFuncRef).
      // One that cannot be (an overloaded name, a signature a FuncRef does not take) has been
      // reported there; the literal is then replaced by Nil so that error is all there is.
      ExpressionList* element_list = static_cast<StaticArray*>(expression)->GetElements();
      const std::vector<Expression*> elements = element_list ? element_list->GetExpressions() : std::vector<Expression*>();
      const size_t errors_before = diagnostics.ErrorCount();
      for(size_t i = 0; i < elements.size(); ++i) {
        Expression* reference = WrapMethodReferenceInFuncRef(elements[i], element_type, depth);
        // elements is empty when element_list is null, so the loop never runs without a list
        if(element_list && reference != elements[i]) {
          element_list->SetExpression(reference, (int)i);
        }
      }
      if(diagnostics.ErrorCount() != errors_before) {
        return TreeFactory::Instance()->MakeNilLiteral(expression->GetFileName(), expression->GetLineNumber(), expression->GetLinePosition());
      }
      // an element built here is not a literal: the array is made when it is evaluated
      static_cast<StaticArray*>(expression)->SetDynamic();
    }
  }

  ExpressionList* args = TreeFactory::Instance()->MakeExpressionList();
  args->AddExpression(expression);
  MethodCall* wrap = TreeFactory::Instance()->MakeMethodCall(expression->GetFileName(), expression->GetLineNumber(),
    expression->GetLinePosition(), expression->GetLineNumber(), expression->GetLinePosition(), NEW_INST_CALL, name, args);
  if(generic) {
    std::vector<Type*> concrete;
    concrete.push_back(TypeFactory::Instance()->MakeType(generics[0]));
    wrap->SetConcreteTypes(concrete);
  }
  return wrap;
}

/****************************
 * The constructor call of a map literal ('{key: value, ...}', see
 * Parser::ParseMapLiteral): the call its hidden local is declared with. Nil
 * when the expression is not a map literal.
 ****************************/
MethodCall* ContextAnalyzer::MapLiteralConstructor(Expression* expression)
{
  if(!expression || expression->GetExpressionType() != STMT_SEQ_EXPR) {
    return nullptr;
  }

  const std::vector<Statement*>& statements = static_cast<SequenceExpression*>(expression)->GetStatements();
  if(statements.empty() || statements.front()->GetStatementType() != DECLARATION_STMT) {
    return nullptr;
  }

  Assignment* assignment = static_cast<Declaration*>(statements.front())->GetAssignment();
  if(!assignment || !assignment->GetExpression() || assignment->GetExpression()->GetExpressionType() != METHOD_CALL_EXPR) {
    return nullptr;
  }

  MethodCall* constructor = static_cast<MethodCall*>(assignment->GetExpression());
  if(constructor->GetCallType() != NEW_INST_CALL) {
    return nullptr;
  }

  const std::wstring& name = constructor->GetVariableName();
  return name == MAP_LITERAL_MARKER || name == MAP_LITERAL_REJECTED || constructor->IsMapLiteral() ? constructor : nullptr;
}

/****************************
 * Gives a map literal its type: '{key: value, ...}' where a Map, Hash,
 * OrderedHash, MultiMap, MultiHash, BiMap or IntMap is wanted (a declaration
 * or assignment target, a 'return') constructs that class with the target's
 * type arguments, as 'Map->New()<K, V>' written out would. The Insert calls
 * are then resolved against it like any others, so a key or value of the
 * wrong type is the error the long form gives. A map that keeps one value per
 * key rejects a literal that writes the same constant key twice.
 ****************************/
void ContextAnalyzer::TypeMapLiteral(Expression* expression, Type* expected)
{
  MethodCall* constructor = MapLiteralConstructor(expression);
  if(!constructor || constructor->GetVariableName() != MAP_LITERAL_MARKER || !expected || expected->GetType() == VAR_TYPE) {
    return;
  }

  std::wstring bare;
  bool generic = true;
  if(expected->GetType() == CLASS_TYPE && expected->GetDimension() == 0) {
    const std::wstring name = expected->GetName();
    const size_t dot = name.rfind(L'.');
    const std::wstring scope = dot == std::wstring::npos ? L"" : name.substr(0, dot);
    if(scope.empty() || scope == L"Collection") {
      bare = dot == std::wstring::npos ? name : name.substr(dot + 1);
    }
  }

  bool unique_keys = true;
  if(bare == L"MultiMap" || bare == L"MultiHash") {
    unique_keys = false;
  }
  else if(bare == L"IntMap") {
    generic = false;
  }
  else if(bare != L"Map" && bare != L"Hash" && bare != L"OrderedHash" && bare != L"BiMap") {
    bare.clear();
  }

  const std::vector<Type*> generics = expected->GetGenerics();
  if(bare.empty() || (generic ? generics.size() != 2 : !generics.empty())) {
    constructor->SetVariableName(MAP_LITERAL_REJECTED);
    ProcessError(expression, L"A map literal makes a Map, Hash, OrderedHash, MultiMap, MultiHash, BiMap or IntMap; here it is wanted as " +
                 DescribeType(expected));
    // typed as what was wanted, so the assignment has nothing to add
    expression->SetEvalType(expected, false);
    return;
  }

  constructor->SetVariableName(expected->GetName());
  constructor->SetMapLiteral();
  if(generic) {
    std::vector<Type*> concrete;
    concrete.push_back(TypeFactory::Instance()->MakeType(generics[0]));
    concrete.push_back(TypeFactory::Instance()->MakeType(generics[1]));
    constructor->SetConcreteTypes(concrete);
  }

  // A constructor call that is the value of an entry and leaves out its type arguments
  // ('{"odds": Vector->New()}') is stored into the map as its value type, which is declared:
  // the call takes its type arguments from there, as 'v : Vector<IntRef> := Vector->New();'
  // takes them from 'v' (InferNewTypeArguments, rule 1). The entries are analyzed later, as the
  // statements of the literal, so each call is noted with the type it is stored as.
  if(generic && generics[1]->GetType() == CLASS_TYPE && generics[1]->GetDimension() == 0 && generics[1]->HasGenerics()) {
    const std::vector<Statement*>& entries = static_cast<SequenceExpression*>(expression)->GetStatements();
    for(size_t i = 1; i < entries.size(); ++i) {
      if(entries[i]->GetStatementType() != METHOD_CALL_STMT) {
        continue;
      }
      ExpressionList* entry_args = static_cast<MethodCall*>(entries[i])->GetCallingParameters();
      if(!entry_args || entry_args->GetExpressions().size() != 2 || entry_args->GetExpressions()[1]->GetExpressionType() != METHOD_CALL_EXPR) {
        continue;
      }

      // only the constructed object itself, as for a declared variable (ExpectNewType)
      MethodCall* value = static_cast<MethodCall*>(entry_args->GetExpressions()[1]);
      if(value->GetCallType() == NEW_INST_CALL && value->GetConcreteTypes().empty() && !value->GetMethodCall() && !value->GetCastType()) {
        expected_entry_types[value] = generics[1];
      }
    }
  }

  // the same constant key twice: the second would replace the first without a word
  if(unique_keys) {
    std::set<std::wstring> seen;
    const std::vector<Statement*>& statements = static_cast<SequenceExpression*>(expression)->GetStatements();
    for(size_t i = 1; i < statements.size(); ++i) {
      if(statements[i]->GetStatementType() != METHOD_CALL_STMT) {
        continue;
      }
      ExpressionList* args = static_cast<MethodCall*>(statements[i])->GetCallingParameters();
      if(!args || args->GetExpressions().empty()) {
        continue;
      }

      Expression* key = args->GetExpressions().front();
      if(key->GetMethodCall() || key->GetCastType()) {
        continue;
      }

      std::wstring text;
      switch(key->GetExpressionType()) {
      case CHAR_STR_EXPR:
        // an interpolated string is not a constant
        if(static_cast<CharacterString*>(key)->GetString().find(L"{$") == std::wstring::npos) {
          text = L'"' + static_cast<CharacterString*>(key)->GetString() + L'"';
        }
        break;

      case INT_LIT_EXPR:
        text = std::to_wstring(static_cast<IntegerLiteral*>(key)->GetValue());
        break;

      case CHAR_LIT_EXPR:
        text = std::wstring(L"'") + static_cast<CharacterLiteral*>(key)->GetValue() + L"'";
        break;

      default:
        break;
      }

      if(!text.empty() && !seen.insert(text).second) {
        ProcessError(key, L"This map literal has the key " + text + L" twice");
      }
    }
  }
}

/****************************
 * Analyzes a lambda function
 ****************************/
void ContextAnalyzer::AnalyzeLambda(Lambda* lambda, const int depth)
{
  ResolveSiteScope site_scope(resolve_site, lambda);
  // already been checked
  if(lambda->GetMethodCall()) {
    return;
  }

  // by type
  Type* lambda_type = nullptr;
  const std::wstring lambda_name = lambda->GetName();
  bool is_inferred = HasInferredLambdaTypes(lambda_name);

  if(lambda->GetLambdaType()) {
    lambda_type = lambda->GetLambdaType();
  }
  // a bare lambda `\(...) => body` whose type cannot be inferred here (a ternary
  // branch, one of several call arguments, a function-typed variable, ...);
  // resolving its empty alias name only produced "Invalid alias"
  else if(!is_inferred && lambda_name.empty()) {
    ProcessError(lambda, L"Cannot infer the type of a bare lambda here; wrap it as FuncRef->New(\\(...) => ...)<R> or give it an explicit signature \\(...) ~ R : (...) => ...");
    return;
  }
  // by name
  else if(!is_inferred) {
    lambda_type = ResolveAlias(lambda_name, lambda);
  }

  if(lambda_type) {
    BuildLambdaFunction(lambda, lambda_type, depth);
  }
  // derived type
  else if(is_inferred) {
    lambda_inferred.first = lambda;
  }
  else {
    ProcessError(lambda, L"Invalid lambda type");
  }
}

Type* ContextAnalyzer::ResolveAlias(const std::wstring& name, const std::wstring& fn, int ln, int lp) {
  Type* alias_type = nullptr;

  std::wstring alias_name;
  const size_t middle = name.find(L'#');
  if(middle != std::wstring::npos) {
    alias_name = name.substr(0, middle);
  }

  std::wstring type_name;
  if(middle + 1 < name.size()) {
    type_name = name.substr(middle + 1);
  }

  // the alias as written ('Bundle.Funcs', or one in the unnamed bundle), then
  // the current bundle's, then through the file's uses: two of those is an
  // ambiguous name, as for a class or an enum (CheckAmbiguousUse)
  Alias* alias = program->GetAlias(alias_name);
  LibraryAlias* lib_alias = nullptr;
  if(!alias) {
    const std::unordered_map<std::wstring, LibraryAlias*>& lib_aliases = linker->GetAllAliasesMap();
    std::unordered_map<std::wstring, LibraryAlias*>::const_iterator lib_hit = lib_aliases.find(alias_name);
    if(lib_hit != lib_aliases.end()) {
      lib_alias = lib_hit->second;
    }
    else if(!alias_name.empty() && alias_name.find(L'.') == std::wstring::npos) {
      ParsedBundle* own_bundle = GetBundleAt(fn, ln);
      if(own_bundle && !own_bundle->GetName().empty()) {
        alias = program->GetAlias(own_bundle->GetName() + L'.' + alias_name);
      }

      if(!alias) {
        std::vector<std::wstring> candidates;
        std::set<std::wstring> seen;
        const std::vector<std::wstring>& uses = program->GetLibUses(fn);
        for(size_t i = 0; i < uses.size(); ++i) {
          const std::wstring full_name = uses[i] + L'.' + alias_name;
          if(uses[i].empty() || uses[i].back() == L'#' || !seen.insert(full_name).second) {
            continue;
          }

          Alias* use_alias = program->GetAlias(full_name);
          lib_hit = lib_aliases.find(full_name);
          if(use_alias) {
            alias = alias ? alias : use_alias;
            candidates.push_back(L"'" + full_name + L"' (" + use_alias->GetFileName() + L':' + ToString(use_alias->GetLineNumber()) + L')');
          }
          else if(lib_hit != lib_aliases.end()) {
            lib_alias = lib_alias ? lib_alias : lib_hit->second;
            candidates.push_back(L"'" + full_name + L"' (library)");
          }
        }

        if(candidates.size() > 1) {
          ProcessError(fn, ln, lp, AmbiguousUseMessage(alias_name, candidates));
          return nullptr;
        }
        else if(alias) {
          lib_alias = nullptr;
        }
      }
    }
  }

  if(alias) {
    alias_type = alias->GetType(type_name);
    if(alias_type) {
      alias_type = TypeFactory::Instance()->MakeType(alias_type);
    }
    else {
      if(name.empty()) {
        ProcessError(fn, ln, lp, L"Invalid alias");
      }
      else {
        ProcessError(fn, ln, lp, L"Undefined alias: '" + FormatTypeString(name) + L"'");
      }
    }
  }
  else {
    if(lib_alias) {
      alias_type = lib_alias->GetType(type_name);
      if(alias_type) {
        alias_type = TypeFactory::Instance()->MakeType(alias_type);
      }
      else {
        if(name.empty()) {
          ProcessError(fn, ln, lp, L"Invalid alias");
        }
        else {
          ProcessError(fn, ln, lp, L"Undefined alias: '" + FormatTypeString(name) + L"'");
        }
      }
    }
    else {
      if(name.empty()) {
        ProcessError(fn, ln, lp, L"Invalid alias");
      }
      else {
        ProcessError(fn, ln, lp, L"Undefined alias: '" + FormatTypeString(name) + L"'");
      }
    }
  }

  if(alias_type && alias_type->GetType() == ALIAS_TYPE) {
    ProcessError(fn, ln, lp, L"Invalid nested alias reference");
    return nullptr;
  }

  return alias_type;
}

/****************************
 * Wraps the deferred bare-lambda argument of a method call into
 * FuncRef->New(lambda)<R>, replaces it in the call's parameters, and analyzes
 * the wrap (which builds the lambda via the normal FuncRef->New(...)<R> path).
 * Returns true when the argument was wrapped.
 ****************************/
bool ContextAnalyzer::DerivedFuncRefLambdaArg(MethodCall* lambda_inferred_call, Type* resolved_param)
{
  Expression* bare_lambda = static_cast<Expression*>(lambda_inferred.first);
  Expression* wrap = WrapBareLambdaInFuncRef(bare_lambda, resolved_param, 0);
  if(wrap == bare_lambda) {
    return false;
  }

  ExpressionList* call_params = lambda_inferred_call->GetCallingParameters();
  if(!call_params) {
    return false;
  }

  const std::vector<Expression*> exprs = call_params->GetExpressions();
  for(size_t i = 0; i < exprs.size(); ++i) {
    if(exprs[i] == bare_lambda) {
      call_params->SetExpression(wrap, i);
      // re-analyzing the wrap re-enters the inferred-lambda machinery for the
      // FuncRef->New(...) call, which builds the lambda from its `<R>` generic
      lambda_inferred.first = nullptr;
      lambda_inferred.second = nullptr;
      AnalyzeExpression(wrap, 0);
      // consumed: a later bare lambda must not see this call as its context
      lambda_inferred.first = nullptr;
      lambda_inferred.second = nullptr;
      return true;
    }
  }

  return false;
}

Method* ContextAnalyzer::DerivedLambdaFunction(std::vector<Method*>& alt_mthds)
{
  if(lambda_inferred.first && lambda_inferred.second && alt_mthds.size() == 1) {
    MethodCall* lambda_inferred_call = lambda_inferred.second;
    Method* alt_mthd = alt_mthds[0];
    std::vector<Declaration*> alt_mthd_types = alt_mthd->GetDeclarations()->GetDeclarations();
    // a bare lambda passed where the sole parameter resolves to FuncRef<R>
    // auto-wraps into FuncRef->New(lambda)<R> (mirrors the assign/return wrap).
    // Resolve generics first -- a collection element type is often a generic
    // placeholder (`@T`) that resolves to FuncRef<R>.
    if(alt_mthd_types.size() == 1 && alt_mthd_types[0]->GetEntry()) {
      Type* resolved_param = ResolveGenericType(alt_mthd_types[0]->GetEntry()->GetType(), lambda_inferred_call, alt_mthd->GetClass(), nullptr);
      if(resolved_param && resolved_param->GetType() == CLASS_TYPE &&
         (resolved_param->GetName() == L"System.FuncRef" || resolved_param->GetName() == L"FuncRef")) {
        if(DerivedFuncRefLambdaArg(lambda_inferred_call, resolved_param)) {
          return alt_mthd;
        }
      }
    }
    if(alt_mthd_types.size() == 1 && alt_mthd_types[0]->GetEntry() &&
       alt_mthd_types[0]->GetEntry()->GetType()->GetType() == FUNC_TYPE) {
      // set parameters
      std::vector<Type*> inferred_type_params;
      Type* alt_mthd_type = alt_mthd_types[0]->GetEntry()->GetType();
      const std::vector<Type*> func_params = alt_mthd_type->GetFunctionParameters();
      for(size_t i = 0; i < func_params.size(); ++i) {
        inferred_type_params.push_back(ResolveGenericType(func_params[i], lambda_inferred_call, alt_mthd->GetClass(), nullptr));
      }
      // set return
      Type* inferred_type_rtrn = ResolveGenericType(alt_mthd_type->GetFunctionReturn(), lambda_inferred_call, alt_mthd->GetClass(), nullptr);

      Type* inferred_type = TypeFactory::Instance()->MakeType(FUNC_TYPE);
      inferred_type->SetFunctionParameters(inferred_type_params);
      inferred_type->SetFunctionReturn(inferred_type_rtrn);

      // build lambda function; the inferred state is consumed first so the
      // lambda body (and any later bare lambda) starts from a clean state
      Lambda* inferred_lambda = lambda_inferred.first;
      lambda_inferred.first = nullptr;
      lambda_inferred.second = nullptr;
      BuildLambdaFunction(inferred_lambda, inferred_type, 0);
      return alt_mthd;
    }
  }

  return nullptr;
}

LibraryMethod*ContextAnalyzer::DerivedLambdaFunction(std::vector<LibraryMethod*>& alt_mthds)
{
  if(lambda_inferred.first && lambda_inferred.second && alt_mthds.size() == 1) {
    MethodCall* lambda_inferred_call = lambda_inferred.second;
    LibraryMethod* alt_mthd = alt_mthds[0];
    std::vector<frontend::Type*> alt_mthd_types = alt_mthd->GetDeclarationTypes();
    // bare lambda passed where the sole parameter resolves to FuncRef<R>
    // auto-wraps (resolve generics first -- collection element types are often
    // a generic placeholder `@T` that resolves to FuncRef<R>)
    if(alt_mthd_types.size() == 1) {
      Type* resolved_param = ResolveGenericType(alt_mthd_types[0], lambda_inferred_call, nullptr, alt_mthd->GetLibraryClass());
      if(resolved_param && resolved_param->GetType() == CLASS_TYPE &&
         (resolved_param->GetName() == L"System.FuncRef" || resolved_param->GetName() == L"FuncRef")) {
        if(DerivedFuncRefLambdaArg(lambda_inferred_call, resolved_param)) {
          return alt_mthd;
        }
      }
    }
    if(alt_mthd_types.size() == 1 && alt_mthd_types[0]->GetType() == FUNC_TYPE) {
      // set parameters
      std::vector<Type*> inferred_type_params;
      Type* alt_mthd_type = alt_mthd_types[0];
      const std::vector<Type*> func_params = alt_mthd_type->GetFunctionParameters();
      for(size_t i = 0; i < func_params.size(); ++i) {
        inferred_type_params.push_back(ResolveGenericType(func_params[i], lambda_inferred_call, NULL, alt_mthd->GetLibraryClass()));
      }
      // set return
      Type* inferred_type_rtrn = ResolveGenericType(alt_mthd_type->GetFunctionReturn(), lambda_inferred_call, NULL, alt_mthd->GetLibraryClass());

      Type* inferred_type = TypeFactory::Instance()->MakeType(FUNC_TYPE);
      inferred_type->SetFunctionParameters(inferred_type_params);
      inferred_type->SetFunctionReturn(inferred_type_rtrn);

      // build lambda function (inferred state consumed first, as above)
      Lambda* inferred_lambda = lambda_inferred.first;
      lambda_inferred.first = nullptr;
      lambda_inferred.second = nullptr;
      BuildLambdaFunction(inferred_lambda, inferred_type, 0);

      // a result typed by the method's own type parameter -- Map<R>((H) ~ R) --
      // is bound by what the lambda's body returns (#1242)
      Type* declared_rtrn = alt_mthd_type->GetFunctionReturn();
      if(declared_rtrn && !declared_rtrn->GetMethodGeneric().empty()) {
        Type* result_type = LambdaResultType(inferred_lambda);
        if(result_type) {
          std::map<std::wstring, Type*> bindings = lambda_inferred_call->GetMethodGenericBindings();
          Type* binding = TypeFactory::Instance()->MakeType(BoxedBindingType(result_type));
          binding->SetScopeGeneric(TypeParameterName(result_type));
          binding->SetMethodGeneric(L"");
          ResolveClassEnumType(binding);
          bindings[declared_rtrn->GetMethodGeneric()] = binding;
          lambda_inferred_call->SetMethodGenericBindings(bindings);
        }
      }
      return alt_mthd;
    }
  }

  return nullptr;
}

/****************************
 * The type a lambda's body returns:
 * the expression of its last return
 * (#1242)
 ****************************/
Type* ContextAnalyzer::LambdaResultType(Lambda* lambda)
{
  Method* method = lambda->GetMethod();
  if(!method || !method->GetStatements()) {
    return nullptr;
  }
  std::vector<Statement*> statements = method->GetStatements()->GetStatements();
  for(size_t i = statements.size(); i > 0; --i) {
    if(statements[i - 1]->GetStatementType() == RETURN_STMT) {
      Expression* expression = static_cast<Return*>(statements[i - 1])->GetExpression();
      if(expression) {
        Expression* last = expression;
        while(last->GetMethodCall()) {
          last = last->GetMethodCall();
        }
        return last->GetEvalType();
      }
      return nullptr;
    }
  }
  return nullptr;
}

void ContextAnalyzer::BuildLambdaFunction(Lambda* lambda, Type* lambda_type, const int depth)
{
  // set return
  Method* method = lambda->GetMethod();
  current_method->SetAndOr(true);
  method->SetReturn(lambda_type->GetFunctionReturn());

  // update declarations
  std::vector<Type*> types = lambda_type->GetFunctionParameters();
  DeclarationList* declaration_list = method->GetDeclarations();
  std::vector<Declaration*> declarations = declaration_list->GetDeclarations();
  if(types.size() == declarations.size()) {
    // encode lookup
    method->EncodeSignature();

    for(size_t i = 0; i < declarations.size(); ++i) {
      declarations[i]->GetEntry()->SetType(types[i]);
    }

    // AddMethod returns false when the signature collides. Ignoring it meant the
    // lambda was silently not registered while the code below went on to encode
    // and associate it, so a duplicate produced no diagnostic at all.
    if(!current_class->AddMethod(method)) {
      ProcessError(lambda, L"Method/function already defined or overloaded '" + method->GetName() + L"'");
      return;
    }
    method->EncodeSignature(current_class, program, linker);
    current_class->AssociateMethod(method);

    // The names the signature was just written with. Analyzing the body gives
    // a parameter of a bounded type parameter of the class, 'T : Dog', its
    // bound's name, in place, and the reference to the function below was then
    // written with 'Dog' for a function encoded with 'T': a '\(T) ~ T' in a
    // 'G<T : Dog>' was "Undefined function/method call: '#{L0}#(..)'".
    //
    // Only those names are kept. Every other is read after the body, as it
    // was, when it is the full one the signature has: an enum of the class,
    // 'Mode' for 'Demo#Mode', kept as written here made a '\(Mode) ~ Int'
    // undefined.
    std::vector<std::wstring> encoded_names;
    for(size_t i = 0; i < declarations.size(); ++i) {
      Type* declared = declarations[i]->GetEntry()->GetType();
      // (and a parameter that is a function naming one, '\((T) ~ T) ~ T'. It is written as the
      // signature above has it, by the signature's own encoder: beside the 'T' it may name an enum
      // of the class, '\((Mode, T) ~ Int) ~ Int', that the signature has in full, 'Choice#Mode',
      // and with that as written here the reference was to a function that does not exist.)
      if(declared && declared->GetType() == FUNC_TYPE) {
        encoded_names.push_back(NamesClassTypeParameter(declared) ? method->EncodeParameterType(declared, current_class, program, linker) : L"");
      }
      else {
        encoded_names.push_back(declared && NamesClassTypeParameter(declared) ? declared->GetName() : L"");
      }
    }

    // check method and restore context; a lambda nested in a lambda body re-enters
    // here, so the enclosing lambda's capture state is saved and restored
    Lambda* prev_capture_lambda = capture_lambda;
    Method* prev_capture_method = capture_method;
    SymbolTable* prev_capture_table = capture_table;
    capture_lambda = lambda;
    capture_method = current_method;
    capture_table = current_table;
    // The enclosing method's type parameters are the lambda's too. Without
    // them a lambda's body was checked as if 'A' and 'B' were their bounds:
    // in 'Later<A, B>(a : A, b : B)' the lambda '\() ~ A : () => b' compiled.
    if(current_method) {
      method->AddGenericNames(current_method);
    }
    capture_frames.push_back({ lambda, current_method, current_table });

#ifdef _DIAG_LIB
    // AnalyzeMethod clears diagnostic_expressions on entry and hands the list
    // to whichever method it is analyzing. Analyzing a lambda body re-enters
    // it, so without this the enclosing method loses every expression recorded
    // before the lambda -- go-to-definition, references and rename then miss
    // those statements. current_method is already saved and restored here; the
    // expression list needs the same treatment.
    std::vector<Expression*> capture_expressions = diagnostic_expressions;
#endif

    // The lambda body is its own method, but it is analyzed from inside the
    // enclosing statement (a return, an assignment or a call argument). Left
    // set, those flags made RogueReturn() treat every standalone call in the
    // body as a used value, so its result was never popped and the
    // interpreter's operand stack came back unbalanced from the lambda.
    const int capture_in_loop = in_loop;
    const bool capture_in_assignment = in_assignment;
    const bool capture_in_return = in_return;
    const int capture_expression_depth = expression_depth;
    const int capture_nested_call_depth = nested_call_depth;
    in_loop = expression_depth = nested_call_depth = 0;
    in_assignment = in_return = false;

    AnalyzeMethod(method, depth + 1);

    in_loop = capture_in_loop;
    in_assignment = capture_in_assignment;
    in_return = capture_in_return;
    expression_depth = capture_expression_depth;
    nested_call_depth = capture_nested_call_depth;

#ifdef _DIAG_LIB
    diagnostic_expressions = capture_expressions;
#endif

    capture_frames.pop_back();
    current_table = capture_table;
    capture_table = prev_capture_table;

    current_method = capture_method;
    capture_method = prev_capture_method;
    capture_lambda = prev_capture_lambda;

    const std::wstring full_method_name = method->GetName();
    const size_t offset = full_method_name.find(':');
    if(offset != std::wstring::npos) {
      const std::wstring method_name = full_method_name.substr(offset + 1);

      // create method call
      MethodCall* method_call = TreeFactory::Instance()->MakeMethodCall(method->GetFileName(), method->GetLineNumber(), method->GetLinePosition(),
                                                                        -1, -1, method->GetEndLineNumber(), method->GetEndLinePosition(),
                                                                        current_class->GetName(), method_name, MapLambdaDeclarations(declaration_list, &encoded_names));
      method_call->SetFunctionalReturn(method->GetReturn());
      method_call->SetClassReceiver();   // this class, also where a variable has its name
      AnalyzeMethodCall(method_call, depth + 1);
      // The lambda's type is read back from the signature of its function,
      // where a type parameter of the enclosing method is spelled as its
      // bound: the parameters of a '\(T) ~ T' came back as '(System.Base) ~
      // T', and it was refused where a '(T) ~ T' is returned or passed. They
      // stand for 'T' where the lambda's written type says so.
      Type* built_type = method_call->GetEvalType();
      if(built_type && built_type->GetType() == FUNC_TYPE) {
        const std::vector<Type*> built_params = built_type->GetFunctionParameters();
        for(size_t i = 0; i < built_params.size() && i < types.size(); ++i) {
          if(built_params[i] && types[i] && types[i]->HasMethodGeneric()) {
            std::vector<std::pair<std::wstring, std::wstring> > marks;
            types[i]->GetMethodGenericMarks(L"", marks);
            for(size_t j = 0; j < marks.size(); ++j) {
              built_params[i]->SetMethodGenericAt(marks[j].first, marks[j].second);
            }
          }
        }
      }
      lambda->SetMethodCall(method_call);
      lambda->SetTypes(method_call->GetEvalType());
    }
    else {
      throw CompilerFatal(L"Internal compiler error: Invalid method name.");
    }
  }
  else {
    ProcessError(lambda, L"Declaration and parameter size mismatch");
  }
}

/****************************
 * maps lambda decelerations
 * to parameter std::list
 ****************************/
std::wstring ContextAnalyzer::LambdaFunctionIdent(Type* func_type)
{
  const std::wstring func_name = func_type->GetName();
  if(func_name.empty()) {
    return L"m." + EncodeFunctionType(func_type->GetFunctionParameters(), func_type->GetFunctionReturn());
  }
  else if(func_name.compare(0, 2, L"m.") == 0) {
    return func_name;
  }

  return L"m." + func_name;
}

/****************************
 * Whether a type is a type parameter of the class being analyzed, or a
 * function type that names one
 ****************************/
bool ContextAnalyzer::NamesClassTypeParameter(Type* type)
{
  if(!type || !current_class) {
    return false;
  }

  if(type->GetType() == CLASS_TYPE) {
    return current_class->GetGenericClass(type->GetName()) != nullptr;
  }

  if(type->GetType() == FUNC_TYPE) {
    const std::vector<Type*> params = type->GetFunctionParameters();
    for(size_t i = 0; i < params.size(); ++i) {
      if(NamesClassTypeParameter(params[i])) {
        return true;
      }
    }
    return NamesClassTypeParameter(type->GetFunctionReturn());
  }

  return false;
}

ExpressionList* ContextAnalyzer::MapLambdaDeclarations(DeclarationList* declarations, const std::vector<std::wstring>* encoded_names)
{
  ExpressionList* expressions = TreeFactory::Instance()->MakeExpressionList();

  const std::vector<Declaration*> dclrs = declarations->GetDeclarations();
  for(size_t i = 0; i < dclrs.size(); ++i) {
    std::wstring ident;
    Type* dclr_type = dclrs[i]->GetEntry()->GetType();
    switch(dclr_type->GetType()) {
    case NIL_TYPE:
    case VAR_TYPE:
      break;

    case BOOLEAN_TYPE:
      ident = BOOL_CLASS_ID;
      break;

    case BYTE_TYPE:
      ident = BYTE_CLASS_ID;
      break;

    case CHAR_TYPE:
      ident = CHAR_CLASS_ID;
      break;

    case INT_TYPE:
      ident = INT_CLASS_ID;
      break;

    case  FLOAT_TYPE:
      ident = FLOAT_CLASS_ID;
      break;

    case CLASS_TYPE:
      // (by the name the function's signature has: see BuildLambdaFunction)
      ident = encoded_names && i < encoded_names->size() && !(*encoded_names)[i].empty() ? (*encoded_names)[i] : dclr_type->GetName();
      break;

    // A function-typed parameter, e.g. \((Int) ~ Int, Int) ~ Int : (fn, a) => ...
    // A parsed `(Int) ~ Int` has no name, so the parameter was silently dropped,
    // the lookup key lost an argument and the lambda's own method '#{Ln}#' was
    // reported undefined. Pass the `m.(...)~R` encoding instead, which
    // EncodeFunctionReference maps back to the function type; it matches the
    // "m." encoding Method::EncodeType gives the parameter in the signature.
    case FUNC_TYPE:
      ident = encoded_names && i < encoded_names->size() && !(*encoded_names)[i].empty() ? (*encoded_names)[i] : LambdaFunctionIdent(dclr_type);
      break;

    case ALIAS_TYPE:
      break;
    }

    if(!ident.empty()) {
      Variable* param = TreeFactory::Instance()->MakeVariable(dclrs[i]->GetFileName(), dclrs[i]->GetLineNumber(), dclrs[i]->GetLinePosition(), ident);
      // and its type arguments: the lambda's method is '#{L0}#:o.Collection.Vector<Thing>,',
      // and a reference to it without them, '(Vector)', found no method
      if(dclr_type->GetType() == CLASS_TYPE && dclr_type->HasGenerics()) {
        std::vector<Type*> type_args = dclr_type->GetGenerics();
        param->SetConcreteTypes(type_args);
      }
      // an array parameter keeps its dimension, as `Int[]` parses: one empty
      // index slot per dimension. Without it \(Int[]) ~ Int looked up
      // '#{L0}#(i)' for a method encoded '(i*)' and was undefined (#1183).
      if(dclr_type->GetType() != FUNC_TYPE && dclr_type->GetDimension() > 0) {
        ExpressionList* slots = TreeFactory::Instance()->MakeExpressionList();
        for(int j = 0; j < dclr_type->GetDimension(); ++j) {
          slots->AddExpression(TreeFactory::Instance()->MakeVariable(dclrs[i]->GetFileName(), dclrs[i]->GetLineNumber(), dclrs[i]->GetLinePosition(), L"#"));
        }
        param->SetIndices(slots);
      }
      expressions->AddExpression(param);
    }
  }

  return expressions;
}

/****************************
 * Check to determine if lambda
 * concrete types are inferred
 ****************************/
bool ContextAnalyzer::HasInferredLambdaTypes(const std::wstring lambda_name)
{
  return lambda_inferred.second && lambda_name.empty();
}

void ContextAnalyzer::CheckLambdaInferredTypes(MethodCall* method_call, int depth)
{
  ExpressionList* call_params = method_call->GetCallingParameters();
  const std::vector<Expression*> expressions = call_params->GetExpressions();
  if(expressions.size() == 1 && expressions.at(0)->GetExpressionType() == LAMBDA_EXPR) {
    lambda_inferred.second = method_call;
  }
  else {
    lambda_inferred.first = nullptr;
    lambda_inferred.second = nullptr;
  }
}

/****************************
 * A subscripted jagged array
 * (#1246): 'rows[i]' is a row,
 * an array value; each further
 * group, 'rows[i][j]', indexes
 * into the array before it.
 ****************************/
void ContextAnalyzer::AnalyzeJaggedAccess(Variable* variable, Type* array_type, const int depth)
{
  if(!array_type || array_type->GetType() != CLASS_TYPE || !IsRowTypeName(array_type->GetName())) {
    if(!variable->GetChainedIndices().empty()) {
      ProcessError(variable, L"Only a jagged array's element takes a second subscript");
    }
    return;
  }

  // the row the first group selects
  Type* current = RowElementType(array_type);
  ResolveClassEnumType(current);

  std::vector<Type*> chained_types;
  const std::vector<ExpressionList*> chained = variable->GetChainedIndices();
  for(size_t i = 0; i < chained.size(); ++i) {
    ExpressionList* group = chained[i];
    if(current->GetDimension() == 0) {
      ProcessError(variable, L"Too many subscripts for this jagged array");
      return;
    }
    if((int)group->GetExpressions().size() != current->GetDimension()) {
      ProcessError(variable, L"Dimension size mismatch in a jagged array subscript");
      return;
    }
    AnalyzeIndices(group, depth + 1);
    chained_types.push_back(current);

    if(current->GetType() == CLASS_TYPE && IsRowTypeName(current->GetName())) {
      current = RowElementType(current);
      ResolveClassEnumType(current);
    }
    else {
      current = TypeFactory::Instance()->MakeType(current);
      current->SetDimension(0);
    }
  }
  variable->SetChainedTypes(chained_types);

  // A row (an array) is a value of its own type; an element read through
  // chained groups is a scalar of the last array's element type.
  if(current->GetDimension() > 0) {
    variable->SetRowValue(true);
    variable->SetEvalType(current, false);
  }
  else {
    Type* last = chained_types.back();
    variable->SetEvalType(last, false);
  }
}

/****************************
 * Analyzes method return
 * paths
 ****************************/
bool ContextAnalyzer::AnalyzeReturnPaths(StatementList* statement_list, const int depth)
{
  std::vector<Statement*> statements = statement_list->GetStatements();
  if(statements.size() == 0) {
    ProcessError(current_method, L"All method/function paths must return a value");
  }
  else {
    Statement* last_statement = statements.back();
    switch(last_statement->GetStatementType()) {
    case SELECT_STMT:
      return AnalyzeReturnPaths(static_cast<Select*>(last_statement), depth + 1);

    case IF_STMT:
      return AnalyzeReturnPaths(static_cast<If*>(last_statement), false, depth + 1);

    case RETURN_STMT:
      return true;

    // the body is the statement's value: it closes on the way out and returns
    case USING_STMT:
      return AnalyzeReturnPaths(static_cast<Using*>(last_statement)->GetBody(), depth + 1);

    case TRY_STMT: {
      // an error no handler takes is raised again, so only the body and the
      // handlers need to return (#1247)
      Try* try_stmt = static_cast<Try*>(last_statement);
      bool returns = AnalyzeReturnPaths(try_stmt->GetBody(), depth + 1);
      const std::vector<TryHandler*> &handlers = try_stmt->GetHandlers();
      for(size_t i = 0; returns && i < handlers.size(); ++i) {
        returns = AnalyzeReturnPaths(handlers[i]->statements, depth + 1);
      }
      return returns;
    }

    case EMPTY_STMT: {
      std::vector<Statement*>::reverse_iterator rev_iter = statements.rbegin();
      while(rev_iter != statements.rend() && (*rev_iter)->GetStatementType() == EMPTY_STMT) {
        ++rev_iter;
      }

      if(rev_iter == statements.rend()) {
        return false;
      }

      return (*rev_iter)->GetStatementType() == RETURN_STMT;
    }
      break;

    default:
      if(!current_method->IsAlt()) {
        ProcessError(current_method, L"All method/function paths must return a value");
      }
      break;
    }
  }

  return false;
}

/****************************
 * Detects dead return
 ****************************/
bool ContextAnalyzer::AnalyzeDeadReturns(StatementList* statement_list, const int depth)
{
  size_t count = 0;
  Statement* orig_return_stmt = nullptr;

  std::vector<Statement*> statements = statement_list->GetStatements();
  for(const auto& statement : statements) {
    switch (statement->GetStatementType()) {
    case RETURN_STMT:
      ++count;
      if(!orig_return_stmt) {
        orig_return_stmt = statement;
      }
      break;

    default:
      break;
    }
  }

  if(count > 1) {
    ProcessWarning(orig_return_stmt, L"Code after this statement will not execute");
  }

  return false;
}

bool ContextAnalyzer::AnalyzeReturnPaths(If* if_stmt, bool nested, const int depth)
{
  bool if_ok = false;
  bool if_else_ok = false;
  bool else_ok = false;

  // 'if' statements
  StatementList* if_list = if_stmt->GetIfStatements();
  if(if_list) {
    if_ok = AnalyzeReturnPaths(if_list, depth + 1);
  }

  If* next = if_stmt->GetNext();
  if(next) {
    if_else_ok = AnalyzeReturnPaths(next, true, depth);
  }

  // 'else'
  StatementList* else_list = if_stmt->GetElseStatements();
  if(else_list) {
    else_ok = AnalyzeReturnPaths(else_list, depth + 1);
  }
  else if(!if_else_ok) {
    return false;
  }

  // if and else
  if(!next) {
    return if_ok && (else_ok || if_else_ok);
  }

  // if, else-if and else
  if(if_ok && if_else_ok) {
    return true;
  }

  return false;
}

bool ContextAnalyzer::AnalyzeReturnPaths(Select* select_stmt, const int depth)
{
  std::map<ExpressionList*, StatementList*> statements = select_stmt->GetStatements();
  std::map<int, StatementList*> label_statements;
  for(std::map<ExpressionList*, StatementList*>::iterator iter = statements.begin(); iter != statements.end(); ++iter) {
    if(!AnalyzeReturnPaths(iter->second, depth + 1)) {
      return false;
    }
  }

  StatementList* other_stmts = select_stmt->GetOther();
  if(other_stmts) {
    if(!AnalyzeReturnPaths(other_stmts, depth + 1)) {
      return false;
    }
  }
  // Without 'other' a value no label names falls out of the statement, so it
  // does not return on every path -- unless it is a 'match' on an enum whose
  // arms were found to name every item (AnalyzeSelectCoverage). That check
  // accepted such a match and this one then refused the method: 'All
  // method/function paths must return a value'.
  else if(!select_stmt->IsExhaustive()) {
    return false;
  }

  return true;
}

/****************************
 * Analyzes a statements
 ****************************/
void ContextAnalyzer::AnalyzeStatements(StatementList* statement_list, const int depth)
{
  current_table->NewScope();
  std::vector<Statement*> statements = statement_list->GetStatements();
  for(size_t i = 0; i < statements.size(); ++i) {
    AnalyzeStatement(statements[i], depth + 1);
  }
  current_table->PreviousScope();
}

/****************************
 * Analyzes a statement
 ****************************/
void ContextAnalyzer::AnalyzeStatement(Statement* statement, const int depth)
{
  ResolveSiteScope site_scope(resolve_site, statement);
  // (a choice of two unrelated classes that nothing in the statement took as a parent of both)
  struct PendingChoiceScope {
    ContextAnalyzer* analyzer; size_t mark; int depth; int uncaught;
    ~PendingChoiceScope() {
      if(std::uncaught_exceptions() == uncaught) {
        analyzer->FlushPendingChoices(mark, depth);
      }
    }
  } pending_choice_scope = { this, pending_choices.size(), depth, std::uncaught_exceptions() };
  if(statement) {
    CheckStack(statement);
   switch(statement->GetStatementType()) {
    case EMPTY_STMT:
    case SYSTEM_STMT:
      break;

    case DECLARATION_STMT: {
      Declaration* declaration = static_cast<Declaration*>(statement);
      if(declaration->GetChild()) {
        // build stack declarations
        std::stack<Declaration*> declarations;
        while(declaration) {
          declarations.push(declaration);
          declaration = declaration->GetChild();
        }
        // process declarations
        while(!declarations.empty()) {
          AnalyzeDeclaration(declarations.top(), current_class, depth);
          declarations.pop();
        }
      }
      else {
        AnalyzeDeclaration(static_cast<Declaration*>(statement), current_class, depth);
      }
    }
      break;

    case METHOD_CALL_STMT: {
      MethodCall* mthd_call = static_cast<MethodCall*>(statement);
      AnalyzeMethodCall(mthd_call, depth);
      AnalyzeCast(mthd_call, depth + 1);
#ifdef _DIAG_LIB
      diagnostic_expressions.push_back(mthd_call);
#endif
    }
      break;


    case ADD_ASSIGN_STMT:
      AnalyzeAssignment(static_cast<Assignment*>(statement), statement->GetStatementType(), depth);
      break;

    case SUB_ASSIGN_STMT:
    case MUL_ASSIGN_STMT:
    case DIV_ASSIGN_STMT:
      AnalyzeAssignment(static_cast<Assignment*>(statement), statement->GetStatementType(), depth);
      break;

    case ASSIGN_STMT: {
      Assignment* assignment = static_cast<Assignment*>(statement);
      if(assignment->GetChild()) {
        // build stack assignments
        std::stack<Assignment*> assignments;
        while(assignment) {
          assignments.push(assignment);
          assignment = assignment->GetChild();
        }
        // process assignments
        while(!assignments.empty()) {
          AnalyzeAssignment(assignments.top(), statement->GetStatementType(), depth);
          assignments.pop();
        }
      }
      else {
        AnalyzeAssignment(assignment, statement->GetStatementType(), depth);
      }
    }
                    break;

    case SIMPLE_STMT:
      AnalyzeSimpleStatement(static_cast<SimpleStatement*>(statement), depth);
      break;

    case RETURN_STMT:
      if(!finally_loops.empty()) {
        ProcessError(statement, L"A 'finally' block cannot be left with 'return'");
      }
      AnalyzeReturn(static_cast<Return*>(statement), depth);
      break;

    case LEAVING_STMT:
      AnalyzeLeaving(static_cast<Leaving*>(statement), depth);
      break;

    case IF_STMT:
      AnalyzeIf(static_cast<If*>(statement), depth);
      break;

    case DO_WHILE_STMT:
      AnalyzeDoWhile(static_cast<DoWhile*>(statement), depth);
      break;

    case WHILE_STMT:
      AnalyzeWhile(static_cast<While*>(statement), depth);
      break;

    case FOR_STMT:
      AnalyzeFor(static_cast<For*>(statement), depth);
      break;

    case BREAK_STMT:
    case CONTINUE_STMT:
      if(in_loop <= 0) {
        ProcessError(statement, L"Breaks are only allowed in loops.");
      }
      else if(!finally_loops.empty() && in_loop <= finally_loops.back()) {
        ProcessError(statement, L"A 'finally' block cannot be left with 'break' or 'continue'");
      }
      break;

    case SELECT_STMT:
      current_method->SetAndOr(true);
      AnalyzeSelect(static_cast<Select*>(statement), depth);
      break;

    case CRITICAL_STMT:
      AnalyzeCritical(static_cast<CriticalSection*>(statement), depth);
      break;

    case TRY_STMT:
      AnalyzeTry(static_cast<Try*>(statement), depth);
      break;

    case USING_STMT:
      AnalyzeUsing(static_cast<Using*>(statement), depth);
      break;

    default:
      ProcessError(statement, L"Undefined statement");
      break;
    }
  }
}

/****************************
 * Analyzes an expression
 ****************************/
void ContextAnalyzer::AnalyzeExpression(Expression* expression, const int depth)
{
  ResolveSiteScope site_scope(resolve_site, expression);
  if(expression) {
    CheckStack(expression);
    // Already lowered to a concatenation that carries the call chain: a second
    // visit (AnalyzeStringConcat probes an operand before AnalyzeCalculation
    // visits it again) would build a fresh concatenation WITHOUT the chain,
    // which had already been moved off this node.
    if(expression->GetPreviousExpression() && expression->GetPreviousExpression()->GetExpressionType() == STR_CONCAT_EXPR &&
       expression->GetPreviousExpression()->GetMethodCall()) {
      return;
    }

    ++expression_depth;

    StringConcat* str_concat = AnalyzeStringConcat(expression, depth + 1);
    if(str_concat) {
      expression->SetPreviousExpression(str_concat);
      // a cast or a 'TypeOf(..)' written on the '+' is of the String it makes; both were lost with the '+'
      if(expression->GetCastType()) {
        str_concat->SetCastType(expression->GetCastType(), false);
      }
      if(expression->GetTypeOf()) {
        str_concat->SetTypeOf(expression->GetTypeOf());
      }
      // `("a" + b)->ToUpper()`: the chain hangs off the '+' node, which never gets
      // a type of its own -- the concatenation is a separate node that callers
      // substitute for it. Resolve the chain against that node, a String, and
      // move it there so it is emitted after the concatenation. Left on the '+'
      // node it failed as "Invalid class type or assignment".
      MethodCall* chain = expression->GetMethodCall();
      if(chain) {
        str_concat->SetMethodCall(chain);
        expression->ClearMethodCall();
        AnalyzeExpressionMethodCall(str_concat, depth + 1);
      }
      AnalyzeCast(str_concat, depth + 1);
      // the '+' has the type of the concatenation, for a use of it that does not take that node: a branch of a
      // '?:' or an element of an array (EmitExpression emits the concatenation for it)
      expression->SetEvalType(EffectiveStackType(str_concat), false);
      --expression_depth;
      return;
    }
    else {
      switch(expression->GetExpressionType()) {
      case LAMBDA_EXPR:
        AnalyzeLambda(static_cast<Lambda*>(expression), depth);
        break;

      case STAT_ARY_EXPR:
        AnalyzeStaticArray(static_cast<StaticArray*>(expression), depth);
        break;

      case CHAR_STR_EXPR: {
        CharacterString* char_str = static_cast<CharacterString*>(expression);
        AnalyzeCharacterString(char_str, depth + 1);
        // Handle method calls attached to the string literal (e.g., "alice"->ToUpper())
        if(char_str->GetMethodCall()) {
          Expression* expr = char_str;
          while(expr->GetMethodCall()) {
            AnalyzeExpressionMethodCall(expr, depth + 1);
            expr = expr->GetMethodCall();
          }
        }
      }
        break;

      case COND_EXPR:
        AnalyzeConditional(static_cast<Cond*>(expression), depth);
        break;

      case STMT_SEQ_EXPR:
        AnalyzeSequence(static_cast<SequenceExpression*>(expression), depth);
        break;

      case METHOD_CALL_EXPR:
        AnalyzeMethodCall(static_cast<MethodCall*>(expression), depth);
#ifdef _DIAG_LIB
        diagnostic_expressions.push_back(expression);
#endif
        break;

      case NIL_LIT_EXPR:
#ifdef _DEBUG
        Debug(L"nil literal", expression->GetLineNumber(), depth);
#endif
        break;

      case BOOLEAN_LIT_EXPR:
#ifdef _DEBUG
        Debug(L"boolean literal", expression->GetLineNumber(), depth);
#endif
        break;

      case CHAR_LIT_EXPR:
#ifdef _DEBUG
        Debug(L"character literal", expression->GetLineNumber(), depth);
#endif
        break;

      case INT_LIT_EXPR:
#ifdef _DEBUG
        Debug(L"integer literal", expression->GetLineNumber(), depth);
#endif
        break;

      case FLOAT_LIT_EXPR:
#ifdef _DEBUG
        Debug(L"float literal", expression->GetLineNumber(), depth);
#endif
        break;

      case VAR_EXPR:
        AnalyzeVariable(static_cast<Variable*>(expression), depth);
        break;

      case AND_EXPR:
      case OR_EXPR:
        current_method->SetAndOr(true);
        AnalyzeCalculation(static_cast<CalculatedExpression*>(expression), depth + 1);
        break;

      case STR_CONCAT_EXPR:
#ifdef _DEBUG
        Debug(L"string concat", expression->GetLineNumber(), depth);
#endif
        break;

      case BIT_NOT_EXPR: {
        Expression* left = static_cast<CalculatedExpression*>(expression)->GetLeft();
        AnalyzeExpression(left, depth + 1);
        if(left->GetEvalType()) {
          // the operand's value: what the last call of its chain returns, and
          // what a cast makes of that. `not f->As(Int)` with a Float 'f' and
          // `not (f)->As(Int)->Abs()` were refused, judged by the type of 'f'.
          Expression* value = left;
          while(value->GetMethodCall()) {
            value = value->GetMethodCall();
          }
          Type* eval_type = value->GetCastType() ? value->GetCastType() : value->GetEvalType();
          if(!eval_type) {
            eval_type = left->GetEvalType();
          }
          switch(eval_type->GetType()) {
          case BYTE_TYPE:
          case CHAR_TYPE:
          case INT_TYPE:
            expression->SetEvalType(eval_type, true);
            break;

          default:
            ProcessError(expression, L"Expected Byte, Char, Int or Enum class type");
            break;
          }
        }
      }
        break;

      case EQL_EXPR:
      case NEQL_EXPR:
      case LES_EXPR:
      case GTR_EXPR:
      case LES_EQL_EXPR:
      case GTR_EQL_EXPR:
      case ADD_EXPR:
      case SUB_EXPR:
      case MUL_EXPR:
      case DIV_EXPR:
      case MOD_EXPR:
      case SHL_EXPR:
      case SHR_EXPR:
      case BIT_AND_EXPR:
      case BIT_OR_EXPR:
      case BIT_XOR_EXPR:
        AnalyzeCalculation(static_cast<CalculatedExpression*>(expression), depth + 1);
        break;

      default:
        ProcessError(expression, L"Undefined expression");
        break;
      }
    }

    // check expression method call
    AnalyzeExpressionMethodCall(expression, depth + 1);

    // check cast
    AnalyzeCast(expression, depth + 1);

    --expression_depth;
  }
}

/****************************
 * Analyzes a 'Try()' intrinsic
 * method call
 ****************************/
void ContextAnalyzer::AnalyzeTryIntrinsic(MethodCall* method_call, Expression* expression, const int depth)
{
#ifdef _DEBUG
  Debug(L"Try() intrinsic", static_cast<Expression*>(method_call)->GetLineNumber(), depth);
#endif

  method_call->SetTryIntrinsic(true);

  Type* recv_type = expression->GetEvalType();
  if(!recv_type || recv_type->GetType() != CLASS_TYPE) {
    ProcessError(static_cast<Expression*>(method_call), L"'Try()' can only be called on object types");
    return;
  }

  // an enum value is a number: it is never Nil, and an item with the value 0 was taken for Nil
  if(HasProgramOrLibraryEnum(recv_type->GetName()) && (recv_type->GetDimension() == 0 || IsScalar(expression, false))) {
    ProcessError(static_cast<Expression*>(method_call), L"'Try()' can only be called on object types: '" + FormatTypeString(recv_type->GetName()) +
                 L"' is an enum, whose values are never Nil\n\tCall the method with '->' in place of '?->'");
    return;
  }

  // Try() must be followed by a method call in the chain
  MethodCall* next_call = method_call->GetMethodCall();
  if(!next_call) {
    ProcessError(static_cast<Expression*>(method_call), L"'Try()' must be followed by a method call");
    return;
  }

  // Set return type to receiver's type so the chain continues with the correct class
  method_call->SetEvalType(recv_type, false);
  current_method->SetAndOr(true);

  // ... and with the receiver's type arguments: the next call has no variable
  // of its own to read them from, so 'cell?->Set(cat)' on a Cell<Cat> was a
  // call of 'Set(T)' with nothing for T, and 'v?->Get(0)' returned an 'H'.
  if(recv_type->HasGenerics() && recv_type->GetDimension() == 0) {
    next_call->SetReceiverGenerics(recv_type->GetGenerics());
  }

  // Continue resolving the chain from Try() - AnalyzeExpressionMethodCall will
  // look at method_call->GetMethodCall() (Size(), etc.) and resolve it using
  // method_call's eval type (the receiver's class, not Base)
  AnalyzeExpressionMethodCall(static_cast<Expression*>(method_call), depth + 1);

  // the chain's value or Nil waits in one word, and a function value is two
  MethodCall* last_call = next_call;
  while(last_call->GetMethodCall()) {
    last_call = last_call->GetMethodCall();
  }
  Type* last_type = last_call->IsOtherwiseIntrinsic() ? nullptr : last_call->GetEvalType();
  if(last_type && last_type->GetType() == FUNC_TYPE && last_type->GetDimension() == 0) {
    ProcessError(static_cast<Expression*>(last_call), L"A '?->' or 'Try()' chain cannot end in a function value, which is never Nil: '" + last_call->GetMethodName() +
                 L"(..)' returns a function\n\tTest the receiver with 'if(value <> Nil)' and call it with '->'");
  }
}

/****************************
 * A class cast of a link of a chain: 'a->Me()->Me()->As(C)->M()', '(a ?? b)->As(C)->M()',
 * 'Take(a->Me()->Me()->As(C))'. M() ran on whatever the link returned, and
 * crashed where the object's class has no such method. The cast is of this link
 * alone, as in AnalyzeCast: refused here if no object can satisfy it, and
 * otherwise checked at run time, before the value is used.
 ****************************/
void ContextAnalyzer::AnalyzeLinkCast(MethodCall* method_call, const int depth)
{
  Type* link_cast = method_call->GetCastType();
  Type* link_type = method_call->GetEvalType();
  MethodCall* chain = method_call->GetMethodCall();
  if(link_cast && link_cast->GetType() == CLASS_TYPE && link_cast->GetDimension() == 0 &&
     link_type && link_type->GetType() == CLASS_TYPE && IsScalar(method_call, false) &&
     (SearchProgramClasses(link_type->GetName()) ||
      SearchLibraryClasses(link_type->GetName(), program->GetLibUses(current_class->GetFileName())))) {
    ResolveClassEnumType(link_cast);
    method_call->ClearMethodCall();
    AnalyzeClassCast(link_cast, link_type, method_call, false, depth + 1);
    method_call->SetMethodCall(chain);
  }
  // A link that returns a type parameter of this class, 'o->Pick(1)->Get()->
  // As(Cat)->Lives()' in a Pp<T>: no class to compare with, so the cast was
  // not checked at all, and Lives() read a Dog as a Cat.
  else if(link_cast && link_type) {
    CheckParameterCast(link_cast, link_type, method_call);
  }
  // A link cast to a type parameter of this class, 'holder->Self()->Get()->As(T)': the
  // parameter reads as its bound, and a link that returns the bound got no check. The
  // object is held to the instance's type argument, as a variable's cast is.
  if(link_cast) {
    CheckCastToParameter(link_cast, method_call);
  }
}

/****************************
 * A value of a type parameter of this class cast to a class, '@v->As(Cat)' in
 * a Cell<T>: the parameter is no class the cast can be compared with, so it
 * was typed by the cast and the cast compared with itself, and no check was
 * written. Whatever the value was, its use as a Cat read it as one: another
 * object's fields, or memory past its end. The object is checked at run time,
 * as a cast of a Base is.
 ****************************/
void ContextAnalyzer::CheckParameterCast(Type* cast_type, Type* from_type, Expression* expression)
{
  if(!cast_type || !from_type || cast_type->GetType() != CLASS_TYPE || from_type->GetType() != CLASS_TYPE ||
     cast_type->GetDimension() != 0 || !expression->GetCastType() || expression->GetToClass() || expression->GetToLibraryClass() ||
     TypeParameterName(from_type).empty() || !TypeParameterName(cast_type).empty() || !IsScalar(expression, false)) {
    return;
  }

  Type* to_type = TypeFactory::Instance()->MakeType(cast_type);
  if(!ResolveClassEnumType(to_type) || HasProgramOrLibraryEnum(to_type->GetName())) {
    return;
  }
  AnalyzeVariableCast(to_type, expression);
}

/****************************
 * A value cast to a type parameter of this class, '@v->As(T)' in a
 * Box<T : Animal>: the parameter reads as its bound, so the cast was one to
 * Animal and, of an Animal, no instruction at all. A Box<Dog> made with a Cat
 * handed the Cat out as a Dog, and a field of Dog was then read past the
 * Cat's end. The cast to the bound is written whatever the value's type, and
 * the emitter names the parameter beside it: the object is then held to the
 * type argument of the instance the method runs on
 * (IntermediateEmitter::CastTypeTerm, MemoryManager::ValidObjectCast). A
 * conversion that follows ('n : Named := v->As(T)') may name its own class in
 * place of the bound, and the value is then used as that. A function and a
 * lambda run on no instance of the class and a method's own type parameter is
 * not known while the program runs: neither is checked
 * (docs/DESIGN_GENERIC_CAST_CHECK.md).
 ****************************/
void ContextAnalyzer::CheckCastToParameter(Type* cast_type, Expression* expression)
{
  if(!cast_type || cast_type->GetType() != CLASS_TYPE || cast_type->GetDimension() != 0 || !current_class || !current_method ||
     current_method->IsStatic() || current_method->IsLambda() || !expression->GetCastType() ||
     !cast_type->GetMethodGeneric().empty() || !IsScalar(expression, false)) {
    return;
  }

  const std::wstring parameter = TypeParameterName(cast_type);
  if(parameter.empty() || current_method->HasGenericName(parameter) || current_class->GenericIndex(parameter) < 0) {
    return;
  }

  // the cast to the bound, where the value's type needed none
  if(!expression->GetToClass() && !expression->GetToLibraryClass()) {
    Type* bound = cast_type;
    Class* declared = current_class->GetGenericClass(parameter);
    if(declared && declared->HasGenericInterface()) {
      bound = declared->GetGenericInterface();
    }
    if(Class* bound_class = SearchProgramClasses(bound->GetName())) {
      bound_class->SetCalled(true);
      expression->SetToClass(bound_class);
    }
    else if(LibraryClass* bound_lib_class = SearchLibraryClasses(bound->GetName(), program->GetLibUses(current_class->GetFileName()))) {
      expression->SetToLibraryClass(bound_lib_class);
    }
  }
}

/****************************
 * Analyzes an 'Otherwise()'
 * intrinsic method call
 ****************************/
void ContextAnalyzer::AnalyzeOtherwiseIntrinsic(MethodCall* method_call, Expression* expression, const int depth)
{
#ifdef _DEBUG
  Debug(L"Otherwise() intrinsic", static_cast<Expression*>(method_call)->GetLineNumber(), depth);
#endif

  method_call->SetOtherwiseIntrinsic(true);
  choices.erase(method_call);

  // Analyze the default argument
  const std::vector<Expression*>& args = method_call->GetCallingParameters()->GetExpressions();
  Expression* default_expr = args[0];
  AnalyzeExpression(default_expr, depth + 1);

  Type* recv_type = expression->GetEvalType();
  // 'p?->Items()[0] ?? -1', 'names[i] ?? "none"': the receiver is the element
  // the subscript selects. A subscripted call or variable keeps the array's
  // dimension in its type, and taking that as the result's type made the
  // expression an array again ('e : Int := p?->Items()[0] ?? -1' was refused
  // with a dimension mismatch).
  if(recv_type && recv_type->GetDimension() > 0 && IsScalar(expression, false)) {
    recv_type = TypeFactory::Instance()->MakeType(recv_type);
    recv_type->SetDimension(0);
  }
  Type* default_type = GetExpressionType(default_expr, depth + 1);

  if(recv_type && default_type) {
    // a function value is two words and is never Nil
    if(recv_type->GetType() == FUNC_TYPE || default_type->GetType() == FUNC_TYPE) {
      ProcessError(static_cast<Expression*>(method_call), L"'?\?' and 'Otherwise()' do not take a function value, which is never Nil");
    }
    // an array beside one value
    else if(recv_type->GetType() != NIL_TYPE && default_type->GetType() != NIL_TYPE && (recv_type->GetDimension() > 0) != IsWholeArray(default_expr)) {
      ProcessError(static_cast<Expression*>(method_call), L"'Otherwise()' type mismatch between receiver and default: one is an array");
    }
    else if(recv_type->GetType() == CLASS_TYPE && default_type->GetType() == CLASS_TYPE) {
      // (one object or the other: a choice, see ChoiceOf)
      if(recv_type->GetDimension() == 0 && IsScalar(default_expr)) {
        NoteChoice(method_call, nullptr, recv_type, default_expr, default_type, depth + 1);
      }
      else {
        AnalyzeClassCast(recv_type, default_expr, depth + 1);
      }
    }
    else if(recv_type->GetType() == NIL_TYPE) {
      // Nil->Otherwise(default): use default type
    }
    else if(default_type->GetType() == NIL_TYPE) {
      // expr->Otherwise(Nil): use expr type
      if(recv_type->GetType() == CLASS_TYPE && recv_type->GetDimension() == 0) {
        NoteChoice(method_call, nullptr, recv_type, default_expr, default_type, depth + 1);
      }
    }
    else if(recv_type->GetType() != default_type->GetType() &&
            !((recv_type->GetType() == CLASS_TYPE && default_type->GetType() == NIL_TYPE) ||
            (recv_type->GetType() == NIL_TYPE && default_type->GetType() == CLASS_TYPE))) {
      ProcessError(static_cast<Expression*>(method_call), L"'Otherwise()' type mismatch between receiver and default");
    }

    // set eval type from receiver (or default if receiver is Nil)
    if(recv_type->GetType() == NIL_TYPE && default_type->GetType() != NIL_TYPE) {
      method_call->SetEvalType(default_type, false);
    }
    else {
      method_call->SetEvalType(recv_type, false);
    }
    CheckConversion(method_call);
    AnalyzeLinkCast(method_call, depth + 1);
    current_method->SetAndOr(true);

    // resolve any chain after Otherwise()
    if(method_call->GetMethodCall()) {
      AnalyzeExpressionMethodCall(static_cast<Expression*>(method_call), depth + 1);
    }
  }
  else {
    ProcessError(static_cast<Expression*>(method_call), L"Invalid 'Otherwise()' expression");
  }
}

/****************************
 * Whether a '?:' of two objects is of its second branch's class: that class is a
 * parent of the first's, or an interface it implements. Classes only, by their
 * full names: a type parameter, an enum and a class with type arguments are
 * left to the first branch, as before.
 ****************************/
bool ContextAnalyzer::ConditionalTakesSecondType(Type* if_type, Type* else_type)
{
  if(!if_type || !else_type || if_type->GetType() != CLASS_TYPE || else_type->GetType() != CLASS_TYPE ||
     if_type->HasGenerics() || else_type->HasGenerics() || !TypeParameterName(if_type).empty() || !TypeParameterName(else_type).empty()) {
    return false;
  }

  Type* first = TypeFactory::Instance()->MakeType(if_type);
  Type* second = TypeFactory::Instance()->MakeType(else_type);
  if(!ResolveClassEnumType(first) || !ResolveClassEnumType(second) || first->GetName() == second->GetName() ||
     HasProgramOrLibraryEnum(first->GetName()) || HasProgramOrLibraryEnum(second->GetName())) {
    return false;
  }

  Class* first_class = SearchProgramClasses(first->GetName());
  LibraryClass* first_lib_class = first_class ? nullptr : SearchLibraryClasses(first->GetName(), program->GetLibUses(current_class->GetFileName()));
  Class* second_class = SearchProgramClasses(second->GetName());
  LibraryClass* second_lib_class = second_class ? nullptr : SearchLibraryClasses(second->GetName(), program->GetLibUses(current_class->GetFileName()));
  if((!first_class && !first_lib_class) || (!second_class && !second_lib_class)) {
    return false;
  }

  const std::wstring second_name = second_class ? second_class->GetName() : second_lib_class->GetName();
  return ValidDownCast(second_name, first_class, first_lib_class);
}

/****************************
 * A choice: a '?:', or a '??'. Its value is one of two, and it is of the first
 * one's class with the second converted to that:
 * 'x : Dog := no ? pup : dog' with a Puppy from Dog ended the program when the
 * second was taken, "Invalid object cast: 'Dog' to 'Puppy'".
 *
 * One rule, for a choice given where a class is asked for (a declared
 * variable, a field or an element assigned to, an argument, a return): each
 * value the choice can give is given to that class as if it stood there alone,
 * and no value is converted to another's class. A value of the class (or of a
 * child of it, or Nil) is not converted at all; another is converted to the
 * class asked for and checked when the program runs
 * ('d : Dog := c ? pup : animal'). A value that is a choice is held to the
 * same rule, to any depth. Where a value cannot be converted to the class asked
 * for, and where no class is asked for, nothing changes.
 *
 * Two classes neither of which is the other's parent ('c ? cat : dog') are
 * refused, "Invalid cast between classes", unless a place asks for a class both
 * are values of ('a : Animal := c ? cat : dog'): the refusal waits for the end
 * of the statement (FlushPendingChoices).
 ****************************/

// the node a choice is noted under: the '?:' itself, or the '??' call at the end of the expression
Expression* ContextAnalyzer::ChoiceOf(Expression* expression)
{
  if(!expression) {
    return nullptr;
  }
  if(expression->GetExpressionType() == COND_EXPR && !expression->GetMethodCall() && !expression->GetCastType()) {
    return choices.find(expression) != choices.end() ? expression : nullptr;
  }

  Expression* last = expression;
  while(last->GetMethodCall()) {
    last = last->GetMethodCall();
  }
  if(last->GetExpressionType() == METHOD_CALL_EXPR && static_cast<MethodCall*>(last)->IsOtherwiseIntrinsic() && !last->GetCastType() &&
     choices.find(last) != choices.end()) {
    return last;
  }

  return nullptr;
}

// The choice an expression is when a class is asked for. A '??' whose receiver is no value of that class
// ('@animal ?? @dog' for a Dog) is one value, of its receiver's class, converted as a whole.
Expression* ContextAnalyzer::ChoiceFor(Type* asked, Expression* expression)
{
  Expression* key = ChoiceOf(expression);
  if(key) {
    const Choice &choice = choices[key];
    if(!choice.first && !TypeFitsAsked(choice.first_type, asked)) {
      return nullptr;
    }
  }

  return key;
}

// The node of a value that takes its conversion: the last call of a chain, where an assignment puts it. The
// first node of a chain holds what is checked before the calls run (the variable's own cast in
// '@a->As(Puppy)->Me()'), so a conversion put there replaced that cast, and was applied to the receiver
// besides: 'x := c ? pup : @h->Self()->GetDog()' cast the Holder to a Puppy.
Expression* ContextAnalyzer::ChoiceConversionNode(Expression* value)
{
  while(value->GetMethodCall()) {
    value = value->GetMethodCall();
  }

  return value;
}

// whether a value of 'type' is a value of the class asked for as it stands
bool ContextAnalyzer::TypeFitsAsked(Type* type, Type* asked)
{
  if(!type || !asked) {
    return false;
  }
  if(type->GetType() == NIL_TYPE) {
    return true;
  }
  if(type->GetType() != CLASS_TYPE || type->HasGenerics()) {
    return false;
  }
  // (a type parameter with a bound has the bound's name)
  Type* plain = !type->GetClassGeneric().empty() || !type->GetMethodGeneric().empty() ?
    TypeFactory::Instance()->MakeType(CLASS_TYPE, type->GetName()) : TypeFactory::Instance()->MakeType(type);
  Type* wanted = TypeFactory::Instance()->MakeType(asked);
  if(!TypeParameterName(plain).empty() || !ResolveClassEnumType(plain) || !ResolveClassEnumType(wanted)) {
    return false;
  }

  return plain->GetName() == wanted->GetName() || ConditionalTakesSecondType(plain, asked);
}

bool ContextAnalyzer::ChoiceFits(Type* asked, Expression* expression, Type* type)
{
  Expression* key = ChoiceFor(asked, expression);
  if(!key) {
    // (a '?:' that is no choice of two objects is no value of a class)
    if(expression && expression->GetExpressionType() == COND_EXPR && !expression->GetMethodCall() && !expression->GetCastType()) {
      return false;
    }
    return TypeFitsAsked(type, asked) && (!expression || !type || type->GetType() == NIL_TYPE || IsScalar(expression));
  }

  const Choice &choice = choices[key];
  return (choice.first ? ChoiceFits(asked, choice.first, choice.first_type) : TypeFitsAsked(choice.first_type, asked)) &&
    ChoiceFits(asked, choice.second, choice.second_type);
}

// whether a value of 'type' that is no value of the class asked for can be converted to it: two classes
// one of which is the other's parent, or an interface on either side
bool ContextAnalyzer::TypeConvertsToAsked(Type* type, Type* asked)
{
  if(!type || !asked || type->GetType() != CLASS_TYPE || type->HasGenerics() || type->GetDimension() != 0 || !TypeParameterName(type).empty()) {
    return false;
  }

  Type* from = TypeFactory::Instance()->MakeType(type);
  Type* to = TypeFactory::Instance()->MakeType(asked);
  if(!ResolveClassEnumType(from) || !ResolveClassEnumType(to) || HasProgramOrLibraryEnum(from->GetName()) || HasProgramOrLibraryEnum(to->GetName())) {
    return false;
  }
  Class* classes[2] = { SearchProgramClasses(from->GetName()), SearchProgramClasses(to->GetName()) };
  LibraryClass* lib_classes[2] = { classes[0] ? nullptr : SearchLibraryClasses(from->GetName(), program->GetLibUses(current_class->GetFileName())),
                                   classes[1] ? nullptr : SearchLibraryClasses(to->GetName(), program->GetLibUses(current_class->GetFileName())) };
  if((!classes[0] && !lib_classes[0]) || (!classes[1] && !lib_classes[1])) {
    return false;
  }

  return !UnrelatedClasses(type, asked);
}

// whether every value of the choice can be given to the class asked for
bool ContextAnalyzer::ChoiceConverts(Type* asked, Expression* expression, Type* type)
{
  Expression* key = ChoiceFor(asked, expression);
  if(!key) {
    if(expression && expression->GetExpressionType() == COND_EXPR && !expression->GetMethodCall() && !expression->GetCastType()) {
      return false;
    }
    return ChoiceFits(asked, expression, type) || (expression && IsScalar(expression) && TypeConvertsToAsked(type, asked));
  }

  const Choice &choice = choices[key];
  return (choice.first ? ChoiceConverts(asked, choice.first, choice.first_type) : TypeFitsAsked(choice.first_type, asked)) &&
    ChoiceConverts(asked, choice.second, choice.second_type);
}

// whether taking the choice as the class asked for undoes anything: a conversion between two classes, at any depth
bool ContextAnalyzer::ChoiceChanges(Expression* expression)
{
  Expression* key = ChoiceOf(expression);
  if(!key) {
    return false;
  }

  const Choice &choice = choices[key];
  if(choice.pending || choice.first_given || choice.second_given) {
    return true;
  }
  if(choice.converted) {
    Type* first = TypeFactory::Instance()->MakeType(choice.first_type);
    Type* second = TypeFactory::Instance()->MakeType(choice.second_type);
    if(!ResolveClassEnumType(first) || !ResolveClassEnumType(second) || first->GetName() != second->GetName()) {
      return true;
    }
  }

  return (choice.first && ChoiceChanges(choice.first)) || ChoiceChanges(choice.second);
}

void ContextAnalyzer::ApplyChoice(Type* asked, Expression* expression, const int depth)
{
  Expression* key = ChoiceFor(asked, expression);
  if(!key) {
    return;
  }
  const Choice choice = choices[key];
  // (it stays noted, with nothing converted: a place further out may ask for another class)
  choices[key].converted = false;
  choices[key].pending = false;

  if(choice.first) {
    ApplyChoice(asked, choice.first, depth + 1);
  }
  ApplyChoice(asked, choice.second, depth + 1);

  // each value as it was before it was converted, to the first's class or to a class asked for before
  if(choice.converted || choice.second_given) {
    choice.second_was.Restore(ChoiceConversionNode(choice.second));
  }
  if(choice.first_given) {
    choice.first_was.Restore(ChoiceConversionNode(choice.first));
  }
  choices[key].first_given = false;
  choices[key].second_given = false;

  // a value that is not one of the class asked for is converted to it
  if(choice.first && !ChoiceFor(asked, choice.first) && !TypeFitsAsked(choice.first_type, asked)) {
    AnalyzeClassCast(asked, ChoiceConversionNode(choice.first), depth + 1);
    choices[key].first_given = true;
  }
  if(!ChoiceFor(asked, choice.second) && !TypeFitsAsked(choice.second_type, asked)) {
    AnalyzeClassCast(asked, ChoiceConversionNode(choice.second), depth + 1);
    choices[key].second_given = true;
  }

  key->SetEvalType(asked, true);
}

void ContextAnalyzer::WidenChoice(Type* asked, Expression* expression, const int depth)
{
  if(!asked || asked->GetType() != CLASS_TYPE || asked->HasGenerics() || !TypeParameterName(asked).empty() || !ChoiceFor(asked, expression)) {
    return;
  }
  if(ChoiceConverts(asked, expression, nullptr) && (ChoiceChanges(expression) || !ChoiceFits(asked, expression, nullptr))) {
    ApplyChoice(asked, expression, depth);
  }
}

// whether two types are of classes neither of which is a parent of, or implemented by, the other: their
// conversion is refused
bool ContextAnalyzer::UnrelatedClasses(Type* first_type, Type* second_type)
{
  if(!first_type || !second_type || first_type->GetType() != CLASS_TYPE || second_type->GetType() != CLASS_TYPE ||
     first_type->HasGenerics() || second_type->HasGenerics() || !TypeParameterName(first_type).empty() || !TypeParameterName(second_type).empty()) {
    return false;
  }

  Type* first = TypeFactory::Instance()->MakeType(first_type);
  Type* second = TypeFactory::Instance()->MakeType(second_type);
  if(!ResolveClassEnumType(first) || !ResolveClassEnumType(second) || first->GetName() == second->GetName() ||
     HasProgramOrLibraryEnum(first->GetName()) || HasProgramOrLibraryEnum(second->GetName())) {
    return false;
  }

  Class* classes[2] = { SearchProgramClasses(first->GetName()), SearchProgramClasses(second->GetName()) };
  LibraryClass* lib_classes[2] = { classes[0] ? nullptr : SearchLibraryClasses(first->GetName(), program->GetLibUses(current_class->GetFileName())),
                                   classes[1] ? nullptr : SearchLibraryClasses(second->GetName(), program->GetLibUses(current_class->GetFileName())) };
  for(int i = 0; i < 2; ++i) {
    // (a value of an interface is converted to any class, and checked when the program runs)
    if((!classes[i] && !lib_classes[i]) || (classes[i] && classes[i]->IsInterface()) || (lib_classes[i] && lib_classes[i]->IsInterface())) {
      return false;
    }
  }

  return !ConditionalTakesSecondType(first_type, second_type) && !ConditionalTakesSecondType(second_type, first_type);
}

/****************************
 * Notes a choice of two objects (or of an object and Nil), and converts its
 * second value to the first's class
 ****************************/
void ContextAnalyzer::NoteChoice(Expression* key, Expression* first, Type* first_type, Expression* second, Type* second_type, const int depth)
{
  Choice choice;
  choice.first = first;
  choice.first_type = first_type;
  choice.second = second;
  choice.second_type = second_type;
  choice.converted = first_type->GetType() == CLASS_TYPE && second_type->GetType() == CLASS_TYPE;
  choice.pending = false;
  choice.first_given = false;
  choice.second_given = false;
  if(first) {
    choice.first_was.Save(ChoiceConversionNode(first));
  }
  choice.second_was.Save(ChoiceConversionNode(second));

  if(choice.converted) {
    if(UnrelatedClasses(first_type, second_type)) {
      choice.converted = false;
      choice.pending = true;
      pending_choices.push_back(key);
    }
    else {
      const size_t errors_before = diagnostics.ErrorCount();
      AnalyzeClassCast(first_type, ChoiceConversionNode(second), depth);
      if(diagnostics.ErrorCount() != errors_before) {
        choices.erase(key);
        return;
      }
    }
  }
  choices[key] = choice;
}

/****************************
 * The choices of two unrelated classes noted since 'mark' that nothing has
 * taken as a class both are values of: converted now, which reports them
 ****************************/
void ContextAnalyzer::FlushPendingChoices(size_t mark, const int depth)
{
  while(pending_choices.size() > mark) {
    Expression* key = pending_choices.back();
    pending_choices.pop_back();
    auto found = choices.find(key);
    if(found == choices.end() || !found->second.pending) {
      continue;
    }
    const Choice choice = found->second;
    choices.erase(found);
    const size_t errors_before = diagnostics.ErrorCount();
    AnalyzeClassCast(choice.first_type, ChoiceConversionNode(choice.second), depth);
    if(diagnostics.ErrorCount() == errors_before) {
      // (never taken for accepted without a conversion)
      ProcessError(key, L"Invalid cast between classes: '" + FormatTypeString(choice.first_type->GetName()) + L"' and '" +
                   FormatTypeString(choice.second_type->GetName()) + L"'");
    }
  }
}

/****************************
 * Analyzes a ternary
 * conditional
 ****************************/
void ContextAnalyzer::AnalyzeConditional(Cond* conditional, const int depth)
{
#ifdef _DEBUG
  Debug(L"conditional expression", conditional->GetLineNumber(), depth);
#endif

  // check expressions
  AnalyzeExpression(conditional->GetCondExpression(), depth + 1);
  // the condition is one word on the integer stack
  Type* cond_type = GetExpressionType(conditional->GetCondExpression(), depth + 1);
  if(cond_type && IsScalar(conditional->GetCondExpression()) && (cond_type->GetType() == FLOAT_TYPE || cond_type->GetType() == FUNC_TYPE)) {
    ProcessError(conditional->GetCondExpression(), L"Expected Bool expression");
  }
  Expression* if_conditional = conditional->GetExpression();
  AnalyzeExpression(if_conditional, depth + 1);
  Expression* else_conditional = conditional->GetElseExpression();
  AnalyzeExpression(else_conditional, depth + 1);

  Type* if_type = GetExpressionType(if_conditional, depth + 1);
  Type* else_type = GetExpressionType(else_conditional, depth + 1);

  // validate types
  // The dimension of the value a branch yields. An indexed element (p[1],
  // Items()[1]) is a scalar even though its type carries the array's dimension;
  // a call chain or a cast is already resolved into the branch's type.
  //
  // IsScalar knows which subscripted values are elements. This used to test for
  // a subscripted variable alone, which got two cases wrong:
  //  - a jagged array's row ('rows[i]' of an Int[][]) is subscripted and is an
  //    array: its type is the row's, with the row's dimension
  //    (AnalyzeJaggedAccess). Taken for an element it made
  //    'c ? rows[0] : rows[1]' a scalar, and returning that from an Int[] method
  //    was refused, "Dimension size mismatch".
  //  - an element of a call's result ('c ? p->Items()[0] : 9') was taken for the
  //    array and refused, "'?' invalid type mismatch".
  auto value_dimension = [this](Expression* branch, Type* branch_type) {
    return IsScalar(branch) ? 0 : branch_type->GetDimension();
  };

  choices.erase(conditional);
  if(if_type && else_type) {
    bool choice_noted = false;
    const size_t choice_errors_before = diagnostics.ErrorCount();
    const int if_dimension = value_dimension(if_conditional, if_type);
    // an array branch paired with a scalar branch (or arrays of different rank)
    // is a mismatch like any other; checked first because the class-type branch
    // below never compares dimensions. Nil stays assignable to either kind.
    if(if_type->GetType() != NIL_TYPE && else_type->GetType() != NIL_TYPE &&
       if_dimension != value_dimension(else_conditional, else_type)) {
      ProcessError(conditional, L"'?' invalid type mismatch");
    }
    else if(if_type->GetType() == CLASS_TYPE && else_type->GetType() == CLASS_TYPE) {
      // two arrays are of one class: the result is the first's, and an
      // Animal[] was taken for a Dog[] ('t ? dogs : animals')
      if(if_dimension > 0) {
        AnalyzeArrayClassCast(TypeFactory::Instance()->MakeType(if_type), else_type, else_conditional, depth + 1);
      }
      // The value is of the first branch's class, and the second is converted to it:
      // 'x := flag ? pup : held' is a Puppy, as it always was (see ChoiceOf)
      else {
        NoteChoice(conditional, if_conditional, if_type, else_conditional, else_type, depth + 1);
        choice_noted = true;
      }
    }
    // two functions: what the calls through the value pass and take
    else if(if_type->GetType() == FUNC_TYPE && else_type->GetType() == FUNC_TYPE && !FunctionTypesFit(if_type, else_type)) {
      ProcessError(conditional, L"'?' invalid type mismatch: " + DescribeFunctionType(if_type) + L" and " + DescribeFunctionType(else_type));
    }
    // Nil is a value of every class and of every array. It was accepted beside
    // an object or an array of objects only: 't ? ints : Nil' with an Int[]
    // (or any array of a primitive) was refused, though 't ? names : Nil' with
    // a String[] is not, and 'ints := Nil' is an assignment like any other.
    else if(if_type->GetType() != else_type->GetType() &&
            !((if_type->GetType() == NIL_TYPE && (else_type->GetType() == CLASS_TYPE || value_dimension(else_conditional, else_type) > 0)) ||
              (else_type->GetType() == NIL_TYPE && (if_type->GetType() == CLASS_TYPE || if_dimension > 0)))) {
      ProcessError(conditional, L"'?' invalid type mismatch");
    }
    // an object or Nil: a choice with nothing converted
    if(!choice_noted && diagnostics.ErrorCount() == choice_errors_before && if_dimension == 0 && value_dimension(else_conditional, else_type) == 0 &&
       (if_type->GetType() == NIL_TYPE || else_type->GetType() == NIL_TYPE) &&
       (if_type->GetType() == NIL_TYPE || if_type->GetType() == CLASS_TYPE) && (else_type->GetType() == NIL_TYPE || else_type->GetType() == CLASS_TYPE)) {
      NoteChoice(conditional, if_conditional, if_type, else_conditional, else_type, depth + 1);
    }
    // set eval type with the dimension of the value the branches yield. Zeroing it
    // unconditionally typed a conditional over primitive arrays as a scalar, so a
    // call on it resolved to the scalar helper and returned garbage (#867).
    // The branch's TYPE, not its eval type: for a call chain the eval type is the
    // first call's, so 'c ? cols->Get(0)->GetType() : ColumnType->INT' was typed
    // a Col, and returning it as a ColumnType failed "Invalid cast between enum
    // and class". A Nil first branch takes the other branch's type.
    conditional->SetEvalType(if_type->GetType() == NIL_TYPE ? else_type : if_type, true);
    conditional->GetEvalType()->SetDimension(if_type->GetType() == NIL_TYPE ? value_dimension(else_conditional, else_type) : if_dimension);
    current_method->SetAndOr(true);

    // A function reference is two words, and the branches' value used to meet
    // at the join in the one-word and/or temporary: the store took the method
    // id and left each branch's closure word on the operand stack. The
    // interpreter's stack happened to line both up again, but a JIT-compiled
    // method kept the closure word of the branch it compiled LAST, so taking
    // the other branch called through the wrong closure -- an access violation
    // once that branch captured anything (jit_conditional_value_types.obs).
    // Such a conditional gets a hidden two-word local of its own instead.
    Type* value_type = conditional->GetEvalType();
    if(!conditional->GetFuncTemp() && value_type->GetType() == FUNC_TYPE && value_type->GetDimension() == 0 &&
       current_table) {
      static int cond_tmp_id = 0;
      const std::wstring tmp_name = current_method->GetName() + L":#cond_tmp#" + std::to_wstring(cond_tmp_id++);
      SymbolEntry* entry = TreeFactory::Instance()->MakeSymbolEntry(tmp_name, TypeFactory::Instance()->MakeType(value_type), false, true);
      if(current_table->AddEntry(entry, true)) {
        entry->WasLoaded();
        conditional->SetFuncTemp(entry);
      }
      else {
        ProcessError(conditional, L"Internal error: unable to allocate a function-reference conditional's local");
      }
    }
  }
  else {
    ProcessError(conditional, L"Invalid 'if' statement");
  }
}

/****************************
 * The first index i for which 'prefix' + i names nothing in the scopes in view.
 *
 * An interpolated string and a '+' concatenation each take a hidden local named
 * by the lowest index not in use, so that the name is fresh where two of them
 * are live at once (#750). The names in view are therefore always 0..n-1 -- a
 * scope sees its ancestors' and its own, and each new one extends the run -- so
 * the first free index is found by doubling and then bisecting. Probing upward
 * from 0 made the k-th one in a method cost k lookups: 4,000 interpolated
 * strings in one method took 1.6 s to reach the "Local space has been exceeded"
 * error. Should the run ever have a gap, the result is still a name nothing in
 * view has.
 ****************************/
static int FirstFreeHiddenIndex(SymbolTable* table, const std::wstring& prefix)
{
  auto taken = [&](int index) {
    return table->GetEntry(prefix + std::to_wstring(index)) != nullptr;
  };

  if(!taken(0)) {
    return 0;
  }

  // taken(low) holds, taken(high) does not
  int low = 0;
  int high = 1;
  while(taken(high)) {
    // doubling past INT_MAX / 2 would overflow; a run that long cannot exist (the local space is exhausted
    // long before), so the probe ends and the last index is reported as the one to use
    if(high > INT_MAX / 2) {
      return INT_MAX;
    }
    low = high;
    high <<= 1;
  }
  while(high - low > 1) {
    const int middle = low + (high - low) / 2;
    if(taken(middle)) {
      low = middle;
    }
    else {
      high = middle;
    }
  }

  return high;
}

/****************************
 * Analyzes statements that run where
 * an expression is evaluated, and the
 * value they leave in a hidden local
 ****************************/
void ContextAnalyzer::AnalyzeSequence(SequenceExpression* sequence, const int depth)
{
#ifdef _DEBUG
  Debug(L"sequence expression", sequence->GetLineNumber(), depth);
#endif

  // once: the statements declare and assign, which a second visit would repeat
  if(sequence->IsAnalyzed()) {
    return;
  }
  sequence->SetAnalyzed();

  // A map literal that nothing gave a type (or that an error has already been
  // reported for) has no class to construct: say so once, and give the value a
  // type so what uses it has nothing to add.
  MethodCall* map_constructor = MapLiteralConstructor(sequence);
  if(map_constructor && !map_constructor->IsMapLiteral()) {
    if(map_constructor->GetVariableName() == MAP_LITERAL_MARKER) {
      ProcessError(sequence, L"A map literal takes its type from the variable it is assigned to or the method it is returned from; "
                   L"here it has neither, so declare one first, as in 'm : Map<String, IntRef> := {\"a\": 1};'");
    }
    if(!sequence->GetEvalType()) {
      sequence->SetEvalType(TypeFactory::Instance()->MakeType(CLASS_TYPE, L"System.Base"), false);
    }
    return;
  }

  // The statements are analyzed from inside the enclosing statement (an
  // assignment, a return, a call argument). Left set, its flags would make
  // RogueReturn() treat a standalone call among them as a used value, and the
  // result would stay on the operand stack (as for a lambda body).
  const bool outer_in_assignment = in_assignment;
  const bool outer_in_return = in_return;
  const int outer_expression_depth = expression_depth;
  const int outer_nested_call_depth = nested_call_depth;
  in_assignment = in_return = false;
  expression_depth = nested_call_depth = 0;

  const std::vector<Statement*>& statements = sequence->GetStatements();
  for(size_t i = 0; i < statements.size(); ++i) {
    AnalyzeStatement(statements[i], depth + 1);
  }

  in_assignment = outer_in_assignment;
  in_return = outer_in_return;
  expression_depth = outer_expression_depth;
  nested_call_depth = outer_nested_call_depth;

  Expression* value = sequence->GetValue();
  AnalyzeExpression(value, depth + 1);
  if(value->GetEvalType()) {
    // what the value leaves on the stack, after its cast and the calls on it: '(n->As(Float))->As(Int)' is
    // a cast of a Float
    sequence->SetEvalType(EffectiveStackType(value), IsScalar(value) && !IsWholeArray(value));
  }
}

/****************************
 * Analyzes a character literal
 ****************************/
// The place in the source of str[offset], a character of the string literal's text: counted
// from where the text starts, a line for every line break before it. A tab is one column, as
// the scanner counts. (An escaped quote before it on the same line, which the expression is
// read without, puts what follows one column to the left.)
static InterpolationPlace PlaceInString(CharacterString* char_str, const std::wstring& str, size_t offset)
{
  InterpolationPlace at;
  at.line = char_str->GetTextLine();
  at.pos = char_str->GetTextPosition();
  for(size_t i = 0; i < offset && i < str.size(); ++i) {
    if(str[i] == L'\n') {
      ++at.line;
      at.pos = 1;
    }
    else {
      ++at.pos;
    }
  }

  return at;
}

void ContextAnalyzer::AnalyzeCharacterString(CharacterString* char_str, const int depth)
{
#ifdef _DEBUG
  Debug(L"character std::string literal", char_str->GetLineNumber(), depth);
#endif

  // Analysis of a literal is not idempotent: every visit appends its segments,
  // and an interpolated entry appended twice is emitted twice. The segments
  // are a pure function of the literal's text, so a second visit has nothing
  // to add; the ids and the concatenation temporary below were assigned on the
  // first. Nothing should visit twice (see AnalyzeStringConcat), but if
  // something does, the literal must still mean what it says (#752).
  if(!char_str->GetSegments().empty()) {
    return;
  }

  int var_start = -1;
  int str_start = 0;
  const std::wstring &str = char_str->GetString();

  // empty string segment
  if(str.empty()) {
    if(!char_str->AddSegment(L"")) {
      ProcessError(char_str, L"Invalid character sequence");
    }
  }
  else {
    // process segment
    for(size_t i = 0; i < str.size(); ++i) {
      // variable start
      if(str[i] == L'{' && i + 1 < str.size() && str[i + 1] == L'$') {
        var_start = (int)i;
        const std::wstring token = str.substr(str_start, i - str_start);

        if(!char_str->AddSegment(token)) {
          ProcessError(char_str, L"Invalid character sequence");
        }
      }

      // variable end
      if(var_start > -1) {
        if(str[i] == L'}') {
          const std::wstring token = str.substr(static_cast<std::basic_string<wchar_t, std::char_traits<wchar_t>, std::allocator<wchar_t>>::size_type>(var_start) + 2, i - var_start - 2);
          AnalyzeInterpolatedToken(token, char_str, PlaceInString(char_str, str, (size_t)var_start + 2), depth);
          // update
          var_start = -1;
          str_start = (int)i + 1;
        }
        else if(i + 1 == str.size()) {
          const std::wstring token = str.substr(static_cast<std::basic_string<wchar_t, std::char_traits<wchar_t>, std::allocator<wchar_t>>::size_type>(var_start) + 1, i - var_start);
          AnalyzeInterpolatedToken(token, char_str, PlaceInString(char_str, str, (size_t)var_start + 1), depth);
          // update
          var_start = -1;
          str_start = (int)i + 1;
        }
      }
      else if(i + 1 == str.size()) {
        var_start = (int)i;
        const std::wstring token = str.substr(str_start, i - str_start + 1);

        if(!char_str->AddSegment(token)) {
          ProcessError(char_str, L"Invalid character sequence");
        }
      }
    }
  }

  // tag literal strings
  std::vector<CharacterStringSegment*> segments = char_str->GetSegments();
  for(size_t i = 0; i < segments.size(); ++i) {
    if(segments[i]->GetType() == STRING) {
      int id = program->GetCharStringId(segments[i]->GetString());
      if(id > -1) {
        segments[i]->SetId(id);
      }
      else {
        segments[i]->SetId(char_str_index);
        program->AddCharString(segments[i]->GetString(), char_str_index);
        char_str_index++;
      }
    }
  }

  // create temporary variable for concat of strings and variables
  if(segments.size() > 1) {
    Type* type = TypeFactory::Instance()->MakeType(CLASS_TYPE, L"System.String");
    // A fresh accumulator per interpolated string, for the reason spelled out at
    // the '+' concatenation site below: one slot per method breaks as soon as two
    // of these are live at once, e.g. "{$a}" + Id("{$b}") (#750).
    const std::wstring scope_prefix = current_method->GetName() + L":#_var_concat_#";
    const std::wstring scope_name = scope_prefix + std::to_wstring(FirstFreeHiddenIndex(current_table, scope_prefix));

    SymbolEntry* entry = TreeFactory::Instance()->MakeSymbolEntry(scope_name, type, false, true);
    current_table->AddEntry(entry, true);
    char_str->SetConcat(entry);

    // An object interpolated as Nil reads as "Nil" rather than stopping the program: the
    // emitter tests it through the method's interpolation temporary and appends this
    // literal instead.
    // Expressions are included because their type is final only when emitted.
    bool has_object = false;
    for(size_t i = 0; i < segments.size(); ++i) {
      if(segments[i]->GetType() == EXPRESSION) {
        has_object = true;
      }
      else if(segments[i]->GetType() == ENTRY) {
        Type* entry_type = segments[i]->GetEntry()->GetType();
        if(entry_type && entry_type->GetType() == CLASS_TYPE && entry_type->GetDimension() == 0) {
          has_object = true;
        }
      }
    }

    if(has_object) {
      int nil_id = program->GetCharStringId(L"Nil");
      if(nil_id < 0) {
        nil_id = char_str_index;
        program->AddCharString(L"Nil", char_str_index);
        char_str_index++;
      }

      char_str->SetNilCheck(nil_id);
    }
  }

#ifndef _SYSTEM
  LibraryClass* lib_klass = SearchLibraryClasses(L"System.String", program->GetLibUses(current_class->GetFileName()));
  if(lib_klass) {
    lib_klass->SetCalled(true);
  }
  else {
    ProcessError(char_str, L"Invalid class name='System.String' system bundle 'lang.obl' excluded");
  }
#endif

  char_str->SetProcessed();
}

// an element type, as an error message names it
static std::wstring ElementTypeName(Type* type)
{
  switch(type->GetType()) {
  case BOOLEAN_TYPE:
    return L"Bool";
  case BYTE_TYPE:
    return L"Byte";
  case CHAR_TYPE:
    return L"Char";
  case INT_TYPE:
    return L"Int";
  case FLOAT_TYPE:
    return L"Float";
  default:
    return type->GetName();
  }
}

/****************************
 * Analyzes an array literal
 * whose elements are not all
 * literals: '[x, y + 1, F()]'
 * (#1245). It is built when it
 * is evaluated, in a hidden
 * local.
 ****************************/
void ContextAnalyzer::AnalyzeDynamicArray(StaticArray* array, const int depth)
{
  array->SetDynamic();

  if(array->GetDimension() > 1) {
    ProcessError(array, L"A multi-dimensional array literal must hold only literals; build it with ->New[..]");
    return;
  }

  if(!current_method || !current_table) {
    ProcessError(array, L"An array literal with variables must be inside a method or function");
    return;
  }

  // Every element is the same primitive type, or every element is an object --
  // of one class, or System.Base for a mix. Primitives among objects are boxed
  // ('["a", 1]' is a Base[] of a String and an IntRef); two different primitive
  // types are an error, as there is no implicit numeric promotion.
  Type* element_type = nullptr;
  Type* primitive_type = nullptr;
  Type* class_type = nullptr;
  Type* mismatched_primitive = nullptr;
  Type* row_type = nullptr;
  bool mixed_classes = false;
  bool has_nil = false;
  std::vector<Expression*> elements = array->GetElements()->GetExpressions();
  std::vector<Type*> types;
  for(size_t i = 0; i < elements.size(); ++i) {
    Expression* element = elements[i];
    AnalyzeExpression(element, depth + 1);

    Type* type = GetExpressionType(element, depth + 1);
    if(!type) {
      return;
    }
    // Nil: an empty slot of an object array, or a missing row; the type comes
    // from the other elements, and a literal of nothing else is refused below
    if(type->GetType() == NIL_TYPE) {
      has_nil = true;
      types.push_back(type);
      continue;
    }

    // a subscripted element, '[a[i]]', is a single value: its eval type keeps the
    // array's dimension, which callers take the subscripts from
    if(type->GetDimension() > 0 && IsScalar(element)) {
      type = TypeFactory::Instance()->MakeType(type);
      type->SetDimension(0);
    }

    // an array element makes the literal an array of rows: '[a, b]' with a, b
    // Int[] is an Int[][] (#1246); every row must be the same array type
    if(type->GetDimension() > 0) {
      if(type->GetDimension() > 1) {
        ProcessError(element, L"A jagged array's rows must be one-dimensional");
        return;
      }
      if(row_type && (row_type->GetType() != type->GetType() || row_type->GetName() != type->GetName())) {
        ProcessError(array, L"Jagged array rows must be of one type");
        return;
      }
      row_type = type;
      continue;
    }
    if(row_type) {
      ProcessError(element, L"An array literal cannot mix rows and single values");
      return;
    }

    switch(type->GetType()) {
    case BOOLEAN_TYPE:
    case BYTE_TYPE:
    case CHAR_TYPE:
    case INT_TYPE:
    case FLOAT_TYPE:
      if(primitive_type && primitive_type->GetType() != type->GetType() && !mismatched_primitive) {
        mismatched_primitive = type;
      }
      else if(!primitive_type) {
        primitive_type = type;
      }
      break;

    case CLASS_TYPE:
      // compared by full name: an enum value's type is written as the code
      // names it, 'ColumnType', a method's return in full, 'QLib.ColumnType'.
      // Unresolved, '[c->GetType(), ColumnType->INT]' was a mix, so a Base[],
      // and then "Invalid cast between enum and class" where a ColumnType[]
      // was wanted.
      type = TypeFactory::Instance()->MakeType(type);
      ResolveClassEnumType(type);
      if(class_type && class_type->GetName() != type->GetName()) {
        mixed_classes = true;
      }
      class_type = type;
      break;

    default:
      ProcessError(element, L"Invalid array literal element");
      return;
    }
    types.push_back(type);
  }

  // The literal of a Vector or CompareVector of a holder (WrapCollectionLiteral): every
  // number is boxed as that holder, by the rule for an argument (an Int or a Float for an
  // IntRef or a FloatRef, converted as an assignment converts it; a Bool only for a
  // BoolRef). The array is then an array of the holder, as if each 'IntRef->New(..)' had
  // been written, and the numbers need not be of one type.
  if(array->GetBoxAs() && !row_type && primitive_type) {
    Type* holder_type = TypeFactory::Instance()->MakeType(array->GetBoxAs());
    EntryType held = NIL_TYPE;
    if(HolderPrimitive(holder_type, held)) {
      const std::wstring holder = PlainTypeName(FormatTypeString(holder_type->GetName()));
      for(size_t i = 0; i < elements.size(); ++i) {
        switch(types[i]->GetType()) {
        case BOOLEAN_TYPE:
        case BYTE_TYPE:
        case CHAR_TYPE:
        case INT_TYPE:
        case FLOAT_TYPE: {
          Expression* boxed = PrimitiveConverts(held, types[i]->GetType()) ?
            BoxExpression(TypeFactory::Instance()->MakeType(holder_type), elements[i], depth + 1) : nullptr;
          if(boxed) {
            array->GetElements()->SetExpression(boxed, (int)i);
          }
          else {
            // said once, at the element; the array is still typed as the holder's so that
            // nothing follows from it
            ProcessError(elements[i], L"This element of the collection literal is " + DescribeType(types[i]) + L", which " + holder +
                         L" does not hold: the elements are boxed as " + holder +
                         (held == BOOLEAN_TYPE ? L", which is made from a Bool only" : L", which is made from a number, not from a Bool"));
          }
        }
          break;

        default:
          break;
        }
      }

      if(class_type && class_type->GetName() != holder_type->GetName()) {
        mixed_classes = true;
      }
      class_type = holder_type;
      primitive_type = nullptr;
      mismatched_primitive = nullptr;
    }
  }

  // an enum value is an Int at run time: it neither boxes into a Base[] nor
  // has a Nil
  const bool is_enum = class_type && HasProgramOrLibraryEnum(class_type->GetName());
  if(is_enum && (primitive_type || mixed_classes)) {
    ProcessError(array, L"Array element types do not match: an enum array literal holds values of one enum");
    return;
  }

  if(has_nil) {
    if(is_enum) {
      ProcessError(array, L"An enum array literal cannot hold Nil");
      return;
    }
    if(!row_type && !class_type) {
      if(primitive_type) {
        ProcessError(array, L"An array literal of '" + ElementTypeName(primitive_type) + L"' values cannot hold Nil");
      }
      else {
        ProcessError(array, L"An array literal element cannot be Nil alone; give the array a type with ->New[..]");
      }
      return;
    }
  }

  if(row_type) {
    if(primitive_type || class_type) {
      ProcessError(array, L"An array literal cannot mix rows and single values");
      return;
    }
    // the array of rows: '$Int[]' for Int[] rows, '$Int[][]' for rows that are Int[][]
    ResolveClassEnumType(row_type);
    int levels = 1;
    std::wstring base = RowBaseName(row_type);
    if(row_type->GetType() == CLASS_TYPE && IsRowTypeName(row_type->GetName())) {
      base = RowTypeBase(row_type->GetName(), levels);
      levels++;
    }
    element_type = TypeFactory::Instance()->MakeType(CLASS_TYPE, RowTypeName(base, levels));
  }
  else if(class_type && primitive_type) {
    // box the primitives
    for(size_t i = 0; i < elements.size(); ++i) {
      std::wstring holder;
      switch(types[i]->GetType()) {
      case BOOLEAN_TYPE:
        holder = L"System.BoolRef";
        break;
      case BYTE_TYPE:
        holder = L"System.ByteRef";
        break;
      case CHAR_TYPE:
        holder = L"System.CharRef";
        break;
      case INT_TYPE:
        holder = L"System.IntRef";
        break;
      case FLOAT_TYPE:
        holder = L"System.FloatRef";
        break;
      default:
        break;
      }

      if(!holder.empty()) {
        Expression* boxed = BoxExpression(TypeFactory::Instance()->MakeType(CLASS_TYPE, holder), elements[i], depth + 1);
        if(!boxed) {
          ProcessError(elements[i], L"Cannot box this array literal element");
          return;
        }
        array->GetElements()->SetExpression(boxed, i);
      }
    }
    element_type = TypeFactory::Instance()->MakeType(CLASS_TYPE, L"System.Base");
    mixed_classes = false;
  }
  else if(mismatched_primitive) {
    ProcessError(array, L"Array element types do not match: '" + ElementTypeName(primitive_type) +
                 L"' and '" + ElementTypeName(mismatched_primitive) + L"'");
    return;
  }
  else {
    element_type = class_type ? class_type : primitive_type;
  }

  if(!element_type) {
    ProcessError(array, L"Empty array literal");
    return;
  }

  Type* array_type = TypeFactory::Instance()->MakeType(element_type);
  if(array_type->GetType() == CLASS_TYPE && mixed_classes) {
    array_type->SetName(L"System.Base");
  }
  array_type->SetDimension(1);

  // the array is built in a hidden local, then loaded
  static int dynamic_array_id = 0;
  const std::wstring tmp_name = current_method->GetName() + L":#array_tmp#" + std::to_wstring(dynamic_array_id++);
  SymbolEntry* entry = TreeFactory::Instance()->MakeSymbolEntry(tmp_name, array_type, false, true);
  current_table->AddEntry(entry, true);
  entry->WasLoaded();
  array->SetDynamicEntry(entry);

  // '[x, y][1]': the subscripted literal is one element
  ExpressionList* indices = array->GetIndices();
  if(indices) {
    if(indices->GetExpressions().size() != 1) {
      ProcessError(array, L"Dimension size mismatch: the literal has 1 dimension");
    }
    AnalyzeIndices(indices, depth + 1);

    Type* element = TypeFactory::Instance()->MakeType(array_type);
    element->SetDimension(0);
    array->SetEvalType(element, false);
    array->SetElementType(TypeFactory::Instance()->MakeType(element));
  }
  else {
    array->SetEvalType(array_type, false);
  }
}

/****************************
 * Analyzes a static array
 ****************************/
void ContextAnalyzer::AnalyzeStaticArray(StaticArray* array, const int depth)
{
  // a ragged literal, '[[1], [1, 1]]', is an array of rows (#1246)
  if(array->GetDimension() == 2 && !array->IsMatchingLenghts()) {
    array->SetJaggedRows();
  }

  // an element that is not a literal, or literals of an object and a primitive
  // ('["a", 1]'): built at run time (#1245)
  if(array->IsDynamic() || array->GetBoxAs() || (!array->IsMatchingTypes() && array->GetDimension() == 1)) {
    AnalyzeDynamicArray(array, depth);
    return;
  }

  if(!array->IsMatchingTypes()) {
    ProcessError(array, L"Array element types do not match.");
    return;
  }

  if(!array->IsMatchingLenghts()) {
    ProcessError(array, L"Array dimension lengths do not match.");
    return;
  }

  Type* left_type;
  if(array->GetCastType()) {
    left_type = TypeFactory::Instance()->MakeType(array->GetCastType());
    EntryType right_type = array->GetType();

    if((left_type->GetType() == FLOAT_TYPE && right_type != FLOAT_TYPE) || (left_type->GetType() == INT_TYPE && right_type != INT_TYPE)) {
      ProcessError(array, L"Invalid array cast");
    }

    array->SetEvalType(left_type, false);
  }
  else {
    left_type = TypeFactory::Instance()->MakeType(array->GetType());
  }

  left_type->SetDimension(array->GetDimension());
  if(left_type->GetType() == CLASS_TYPE) {
    left_type->SetName(L"System.String");
  }

  // '["a", "b"][1]': the subscripted literal is one element (#1184)
  ExpressionList* indices = array->GetIndices();
  if(indices) {
    std::vector<Expression*> index_exprs = indices->GetExpressions();
    if((int)index_exprs.size() != array->GetDimension()) {
      ProcessError(array, L"Dimension size mismatch: the literal has " + ToString(array->GetDimension()) +
                   L" dimension(s), the subscript " + ToString((int)index_exprs.size()));
    }
    AnalyzeIndices(indices, depth + 1);

    left_type = TypeFactory::Instance()->MakeType(left_type);
    left_type->SetDimension(0);
    array->SetElementType(TypeFactory::Instance()->MakeType(left_type));
  }
  array->SetEvalType(left_type, false);

  // ensure that element sizes match dimensions
  std::vector<Expression*> all_elements = array->GetAllElements()->GetExpressions();
  switch(array->GetType()) {
  case INT_TYPE: {
    int id = program->GetIntStringId(all_elements);
    if(id > -1) {
      array->SetId(id);
    }
    else {
      array->SetId(int_str_index);
      program->AddIntString(all_elements, int_str_index);
      int_str_index++;
    }
  }
    break;

  case FLOAT_TYPE: {
    int id = program->GetFloatStringId(all_elements);
    if(id > -1) {
      array->SetId(id);
    }
    else {
      array->SetId(float_str_index);
      program->AddFloatString(all_elements, float_str_index);
      float_str_index++;
    }
  }
    break;

  case BOOLEAN_TYPE: {
    int id = program->GetBoolStringId(all_elements);
    if(id > -1) {
      array->SetId(id);
    }
    else {
      array->SetId(bool_str_index);
      program->AddBoolString(all_elements, bool_str_index);
      bool_str_index++;
    }
  }
    break;

  case BYTE_TYPE: {
    int id = program->GetByteStringId(all_elements);
    if(id > -1) {
      array->SetId(id);
    }
    else {
      array->SetId(byte_str_index);
      program->AddByteString(all_elements, byte_str_index);
      byte_str_index++;
    }
  }
    break;

  case CHAR_TYPE: {
    // copy string elements
    std::wstring char_str;
    for(size_t i = 0; i < all_elements.size(); ++i) {
      char_str += static_cast<CharacterLiteral*>(all_elements[i])->GetValue();
    }
    // associate char string
    int id = program->GetCharStringId(char_str);
    if(id > -1) {
      array->SetId(id);
    }
    else {
      array->SetId(char_str_index);
      program->AddCharString(char_str, char_str_index);
      char_str_index++;
    }
  }
    break;

  case CLASS_TYPE:
    for(size_t i = 0; i < all_elements.size(); ++i) {
      AnalyzeCharacterString(static_cast<CharacterString*>(all_elements[i]), depth + 1);
    }
    // A String literal is copied from the operand stack: every element is pushed,
    // then the array, and one trap fills it (CPY_CHAR_STR_ARYS). A method has room
    // for about 1,000 words there, and the loader refuses one that holds more
    // (RefMap, MAX_OPERAND_GROWTH), so a literal of 999 strings compiled and then
    // would not load, and so did one of 512 under 496 waiting arguments. All but
    // the shortest (STRING_LITERAL_STACK_MAX says why 6) are built in a hidden
    // local instead, an element at a time, as a literal with a variable in it is
    // (AnalyzeDynamicArray): the stack holds one string however long the literal
    // is and whatever waits under it.
    //
    // The shortest are too, in a method the stack form took past the limit: up to
    // 8 words on top of 996 waiting arguments was a program that fits the stack's
    // 1,024 words and that the loader refused. The compiler counts the finished
    // method's depth (stack_depth.h) and, where it is over, compiles again with
    // that method's literals in the element form, which adds 3 words.
    if(current_method && current_table && (all_elements.size() > STRING_LITERAL_STACK_MAX ||
       program->ElementwiseStringLiterals(current_method->GetEncodedName()))) {
      Type* tmp_type = TypeFactory::Instance()->MakeType(CLASS_TYPE, L"System.String");
      tmp_type->SetDimension(array->GetDimension());
      static int static_array_id = 0;
      const std::wstring tmp_name = current_method->GetName() + L":#string_array_tmp#" + std::to_wstring(static_array_id++);
      SymbolEntry* entry = TreeFactory::Instance()->MakeSymbolEntry(tmp_name, tmp_type, false, true);
      current_table->AddEntry(entry, true);
      entry->WasLoaded();
      array->SetDynamicEntry(entry);
    }
    break;

  default:
    ProcessError(array, L"Invalid type for static array.");
    break;
  }
}

/****************************
 * Analyzes a variable
 ****************************/
void ContextAnalyzer::AnalyzeVariable(Variable* variable, const int depth)
{
  AnalyzeVariable(variable, GetEntry(variable->GetName()), depth);
}

void ContextAnalyzer::AnalyzeVariable(Variable* variable, SymbolEntry* entry, const int depth)
{
  // taken once, so a name read in the target's own subscript is not a target
  const bool is_target = in_assignment_target;
  in_assignment_target = false;

  // explicitly defined variable
  if(entry) {
    entry->WasLoaded();

    // 'd := c<Cat>': type arguments are written after a class or a call. On
    // a variable they were read and dropped.
    if(variable->HasConcreteTypes()) {
      ProcessError(variable, L"Type arguments follow a class or a call: '" + variable->GetName() + L"' is a variable");
    }

    // a 'ref' parameter (#1243): the name is element 0 of the caller's cell
    if(entry->IsReference() && !variable->GetIndices()) {
      ExpressionList* zero = TreeFactory::Instance()->MakeExpressionList();
      zero->AddExpression(TreeFactory::Instance()->MakeIntegerLiteral(variable->GetFileName(), variable->GetLineNumber(),
                                                                      variable->GetLinePosition(), 0));
      variable->SetIndices(zero);
    }
#ifdef _DEBUG
    std::wstring msg = L"variable reference: name='" + variable->GetName() + L"' local=" + (entry->IsLocal() ? L"true" : L"false") + L"' loaded=" + (entry->IsLoaded() ? L"true" : L"false");;
    Debug(msg, variable->GetLineNumber(), depth);
#endif

    const std::wstring &name = variable->GetName();
    if(!variable->IsCompilerWritten() && (HasProgramOrLibraryEnum(name) || HasProgramOrLibraryClass(name))) {
      ProcessError(variable, L"Variable '" + name + L"' already used to define a class, enum or function\n\tIf passing a function reference ensure the full signature is provided");
    }

    // A jagged array's row, 'rows[i]', is an array value (#1246). Its type is
    // settled first: the calls attached to it below are made on the row.
    bool jagged_done = false;
    if(!variable->GetEvalType() && variable->GetIndices() && entry->GetType() &&
       entry->GetType()->GetType() == CLASS_TYPE && IsRowTypeName(entry->GetType()->GetName()) &&
       entry->GetType()->GetDimension() == (int)variable->GetIndices()->GetExpressions().size()) {
      variable->SetTypes(entry->GetType());
      variable->SetEntry(entry);
      entry->AddVariable(variable);
      AnalyzeIndices(variable->GetIndices(), depth + 1);
      AnalyzeJaggedAccess(variable, entry->GetType(), depth);
      jagged_done = true;

      Expression* expression = variable;
      while(expression->GetMethodCall()) {
        AnalyzeExpressionMethodCall(expression, depth + 1);
        expression = expression->GetMethodCall();
      }
    }

    // associate variable and entry
    if(!variable->GetEvalType()) {
      Type* entry_type = entry->GetType();
      Expression* expression = variable;

      while(expression->GetMethodCall()) {
        AnalyzeExpressionMethodCall(expression, depth + 1);
        expression = expression->GetMethodCall();
      }

      Type* cast_type = expression->GetCastType();
      if(cast_type && cast_type->GetType() == CLASS_TYPE && entry_type && entry_type->GetType() == CLASS_TYPE && !HasProgramOrLibraryEnum(entry_type->GetName())) {
        AnalyzeClassCast(expression->GetCastType(), entry_type, expression, false, depth + 1);
      }

      variable->SetTypes(entry_type);
      variable->SetEntry(entry);
      entry->AddVariable(variable);
    }

    // array parameters
    ExpressionList* indices = variable->GetIndices();
    if(indices && jagged_done) {
      // analyzed above
    }
    else if(indices) {
      // check dimensions
      if(entry->GetType() && entry->GetType()->GetDimension() == (int)indices->GetExpressions().size()) {
        AnalyzeIndices(indices, depth + 1);
        AnalyzeJaggedAccess(variable, entry->GetType(), depth);
      }
      // note: internal edge case
      else if(!variable->IsInternalVariable()) {
        ProcessError(variable, L"Dimension size mismatch or uninitialized type");
      }
    }
    else if(!variable->GetChainedIndices().empty()) {
      ProcessError(variable, L"Only a jagged array's element takes a second subscript");
    }

    // static check
    if(InvalidStatic(entry) && !CaptureLambdaSelf(variable, entry)) {
      ProcessError(variable, L"Cannot reference an instance variable from this context");
    }
  }
  // lambda expressions
  else if(current_method && current_method->IsLambda()) {
    // resolved through every enclosing lambda: a variable captured by the
    // enclosing lambda lives in that lambda's closure, not its method table
    SymbolEntry* capture_entry = capture_frames.empty() ? nullptr : ResolveCaptureEntry(variable->GetName(), capture_frames.size() - 1);
    if(capture_entry) {
      // capturing a variable in a closure is a use of it; mark the enclosing
      // entry loaded so it isn't reported as unreferenced (see CheckUnreferencedVariables)
      capture_entry->WasLoaded();
      // the cast of a captured variable is checked as any other's is, above
      Type* cast_type = variable->GetEvalType() ? nullptr : variable->GetCastType();
      Type* capture_type = capture_entry->GetType();
      if(cast_type && cast_type->GetType() == CLASS_TYPE && capture_type && capture_type->GetType() == CLASS_TYPE && !HasProgramOrLibraryEnum(capture_type->GetName())) {
        AnalyzeClassCast(cast_type, capture_type, variable, false, depth + 1);
      }
      // a captured 'ref' parameter (#1243): the closure holds the cell, the name is its element
      if(capture_entry->IsReference() && !variable->GetIndices()) {
        ExpressionList* zero = TreeFactory::Instance()->MakeExpressionList();
        zero->AddExpression(TreeFactory::Instance()->MakeIntegerLiteral(variable->GetFileName(), variable->GetLineNumber(),
                                                                        variable->GetLinePosition(), 0));
        variable->SetIndices(zero);
      }
      if(capture_lambda->HasClosure(capture_entry)) {
        SymbolEntry* copy_entry = capture_lambda->GetClosure(capture_entry);
        variable->SetTypes(copy_entry->GetType());
        variable->SetEntry(copy_entry);
        copy_entry->AddVariable(variable);
      }
      else {
        const std::wstring var_scope_name = current_method->GetName() + L':' + variable->GetName();
        SymbolEntry* copy_entry = TreeFactory::Instance()->MakeSymbolEntry(var_scope_name, capture_entry->GetType(), false, false);
        copy_entry->SetClosureEntry();
        // a lambda capturing a 'ref' parameter captures its cell (#1243)
        copy_entry->SetReference(capture_entry->IsReference());
        symbol_table->GetSymbolTable(current_class->GetName())->AddEntry(copy_entry, true);

        variable->SetTypes(copy_entry->GetType());
        variable->SetEntry(copy_entry);
        copy_entry->AddVariable(variable);
        capture_lambda->AddClosure(copy_entry, capture_entry);
      }

      // array indices of a captured array: analyzed here exactly as for an
      // explicitly defined variable above. Skipping them left an index that is
      // a variable (or any non-literal expression) without a symbol entry or
      // type, and the emitter dereferenced it (obc crashed with 0xC0000005).
      ExpressionList* indices = variable->GetIndices();
      if(indices) {
        if(capture_type && capture_type->GetDimension() == (int)indices->GetExpressions().size()) {
          AnalyzeIndices(indices, depth + 1);
        }
        else if(!variable->IsInternalVariable()) {
          ProcessError(variable, L"Dimension size mismatch or uninitialized type");
        }
      }
    }
    else {
      // not a capture -- a new type-inferred local declared inside the lambda
      // body (e.g. `a := ...` in a `{ }` block body). Create it in the lambda's
      // own scope, mirroring the normal type-inferred-variable path below.
      CheckImplicitDeclaration(variable, is_target);
      const std::wstring scope_name = current_method->GetName() + L':' + variable->GetName();
      SymbolEntry* var_entry = TreeFactory::Instance()->MakeSymbolEntry(scope_name, TypeFactory::Instance()->MakeType(VAR_TYPE), false, true);
      current_table->AddEntry(var_entry, true);
      if(variable->IsAlt()) {
        var_entry->WasLoaded();
      }
      variable->SetTypes(var_entry->GetType());
      variable->SetEntry(var_entry);
      var_entry->AddVariable(variable);
    }
  }
  // type inferred variable
  else if(current_method) {
    CheckImplicitDeclaration(variable, is_target);
    const std::wstring scope_name = current_method->GetName() + L':' + variable->GetName();
    SymbolEntry* var_entry = TreeFactory::Instance()->MakeSymbolEntry(scope_name, TypeFactory::Instance()->MakeType(VAR_TYPE), false, true);
    current_table->AddEntry(var_entry, true);
    if(variable->IsAlt()) {
      var_entry->WasLoaded();
    }

    // link entry and variable
    variable->SetTypes(var_entry->GetType());
    variable->SetEntry(var_entry);
    var_entry->AddVariable(variable);
  }
  // undefined variable (at class level)
  else {
    ProcessError(variable, L"Undefined variable: '" + variable->GetName() + L"'"
                 L"\n\tCheck spelling, ensure the variable is declared in the current scope, or add a 'use' statement for external bundles.");
  }

  if(variable->GetPreStatement() && variable->GetPostStatement()) {
    ProcessError(variable, L"Variable cannot have pre and post operations");
  }
  else if(variable->GetPreStatement() && !variable->IsPreStatementChecked()) {
    OperationAssignment* pre_stmt = variable->GetPreStatement();
    variable->PreStatementChecked();
    AnalyzeAssignment(pre_stmt, pre_stmt->GetStatementType(), depth + 1);
  }
  else if(variable->GetPostStatement() && !variable->IsPostStatementChecked()) {
    OperationAssignment* post_stmt = variable->GetPostStatement();
    variable->PostStatementChecked();
    AnalyzeAssignment(post_stmt, post_stmt->GetStatementType(), depth + 1);
  }
}

/****************************
 * Analyzes an enum call
 ****************************/
void ContextAnalyzer::AnalyzeEnumCall(MethodCall* method_call, bool regress, const int depth) {
  ResolveSiteScope site_scope(resolve_site, static_cast<Expression*>(method_call));
  const std::wstring variable_name = method_call->GetVariableName();
  const std::wstring method_name = method_call->GetMethodName();

  //
  // the class's own enum, or its nearest parent's, before a used one: 'Type->R'
  //
  const std::wstring scoped_name = SearchScopedEnumName(variable_name, current_class);
  Enum* scoped_eenum = scoped_name.empty() ? nullptr : program->GetEnum(scoped_name);

  // then a program enum before a library one, as for a class: a program's
  // 'ColumnType' with 'use Query.Structured' is its own
  if(!scoped_eenum && scoped_name.empty() && variable_name != current_class->GetName()) {
    scoped_eenum = SearchProgramEnums(variable_name);
  }

  //
  // check library enum reference; fully qualified name
  //
  LibraryEnum* lib_eenum = nullptr;
  // The item is the next link's name where this one names the class and its enum, as the statement
  // 'Runtime->ErrorKind->NONE->Pow(2)->PrintLine();' is read. Where this link names the whole enum,
  // the item is its own second name and the link after it is the call on the item: a bundle's enum,
  // 'Color->RED->Pow(2)', and in an expression a class's, whose names are joined ('Runtime#ErrorKind'
  // and 'NONE' for 'x := Runtime->ErrorKind->NONE->Pow(2)'). The item was looked for under the
  // call's name ("Undefined enum item: ..").
  bool item_is_next = true;
  if(!scoped_eenum) {
    if(!scoped_name.empty()) {
      lib_eenum = SearchLibraryEnums(scoped_name, program->GetLibUses(current_class->GetFileName()));
    }
    if(!lib_eenum) {
      lib_eenum = SearchLibraryEnums(variable_name + L"#" + method_name,
                                              program->GetLibUses(current_class->GetFileName()));
    }
    if(!lib_eenum) {
      lib_eenum = SearchLibraryEnums(variable_name, program->GetLibUses(current_class->GetFileName()));
      item_is_next = !(lib_eenum && method_call->GetMethodCall() &&
                       method_call->GetMethodCall()->GetCallType() != ENUM_CALL && lib_eenum->GetItem(method_name));
    }
  }

  if(lib_eenum && method_call->GetMethodCall() && item_is_next) {
    const std::wstring item_name = method_call->GetMethodCall()->GetVariableName();
    ResolveEnumCall(lib_eenum, item_name, method_call);
  }
  else if(lib_eenum) {
    ResolveEnumCall(lib_eenum, method_name, method_call);
  }
  else {
    //
    // check program enum reference
    //
    std::wstring enum_name; std::wstring item_name;
    if(variable_name == current_class->GetName() && method_call->GetMethodCall()) {
      enum_name = method_name;
      item_name = method_call->GetMethodCall()->GetVariableName();
    }
    else {
      enum_name = variable_name;
      item_name = method_name;
    }

    // check fully qualified name
    Enum* eenum = scoped_eenum;
    if(!eenum) {
      eenum = SearchProgramEnums(enum_name + L"#" + item_name);
      if(eenum && method_call->GetMethodCall()) {
        item_name = method_call->GetMethodCall()->GetVariableName();
      }
    }

    // local nested reference
    if(!eenum) {
      eenum = SearchProgramEnums(enum_name);
    }

    // local nested reference
    if(!eenum) {
      // standalone reference
      const size_t result = enum_name.find(L'#');
      if(result != std::wstring::npos) {
        const std::wstring var_name = enum_name.substr(0, result);
        eenum = SearchProgramEnums(var_name);
        if(eenum) {
          item_name = enum_name.substr(result + 1);
          method_call->SetEnumName(var_name, item_name);
        }
        else {
          ParsedBundle* bundle = program->GetBundle(var_name);
          if(bundle) {
            // a bundle-level enum is named with its bundle
            const std::wstring enum_child_name = enum_name.substr(result + 1);
            eenum = bundle->GetEnum(var_name + L'.' + enum_child_name);
          }
        }
      }
      else {
        eenum = SearchProgramEnums(enum_name);
      }
    }

    // inner class enum
    if(!eenum) {
      const std::wstring inner_enum_name = current_class->GetName() + L'#' + enum_name;
      eenum = bundle->GetEnum(inner_enum_name);
    }

    if(eenum) {
      EnumItem* item = eenum->GetItem(item_name);
      if(item) {
        if(method_call->GetMethodCall()) {
          method_call->GetMethodCall()->SetEnumItem(item, eenum->GetName());
          method_call->SetEvalType(TypeFactory::Instance()->MakeType(CLASS_TYPE, eenum->GetName()), false);
          method_call->GetMethodCall()->SetEvalType(method_call->GetEvalType(), false);
        }
        else {
          method_call->SetEnumItem(item, eenum->GetName());
          method_call->SetEvalType(TypeFactory::Instance()->MakeType(CLASS_TYPE, eenum->GetName()), false);
        }
      }
      else {
        ProcessError(static_cast<Expression*>(method_call), L"Undefined enum item: '" + item_name + L"'");
      }
    }
    //
    // check '@self' reference
    //
    else if(enum_name == SELF_ID) {
      SymbolEntry* entry = GetEntry(item_name);
      if(entry && !entry->IsLocal() && !entry->IsStatic()) {
        AddMethodParameter(method_call, entry, depth + 1);
      }
      else {
        ProcessError(static_cast<Expression*>(method_call), L"Invalid '@self' reference for variable: '" + item_name + L"'");
      }
    }
    //
    // check '@parent' reference
    //
    else if(enum_name == PARENT_ID) {
      SymbolEntry* entry = GetEntry(item_name, true);
      if(entry && !entry->IsLocal() && !entry->IsStatic()) {
        AddMethodParameter(method_call, entry, depth + 1);
      }
      else {
        ProcessError(static_cast<Expression*>(method_call), L"Invalid '@parent' reference for variable: '" + item_name + L"'");
      }
    }
    //
    // check 'TypeOf(..)
    //
    else if(method_call->GetTypeOf()) {
      // (the call has a Bool already when it is analyzed again, in 'a := v->TypeOf(C)->ToString()->Size() + 1')
      if(method_call->GetTypeOf()->GetType() != CLASS_TYPE) {
        ProcessError(static_cast<Expression*>(method_call), L"Invalid 'TypeOf' check, only complex classes are supported");
      }

      AnalyzeVariable(method_call->GetVariable(), depth + 1);

      CheckTypeOfVariable(method_call->GetVariable(), static_cast<Expression*>(method_call));

      Type* type_of = method_call->GetTypeOf();
      // 'b->TypeOf(Cell<Dog<String>>)': as a cast and a declaration are held
      if(!TypeParameterWithArguments(type_of, current_class).empty()) {
        ProcessError(static_cast<Expression*>(method_call), L"Type parameter '" + TypeParameterWithArguments(type_of, current_class) + L"' takes no type arguments");
      }
      else if(!PlainClassWithArguments(type_of).empty()) {
        ProcessError(static_cast<Expression*>(method_call), L"Class '" + FormatTypeString(PlainClassWithArguments(type_of)) + L"' takes no type arguments");
      }
      if(SearchProgramClasses(type_of->GetName())) {
        Class* klass = SearchProgramClasses(type_of->GetName());
        klass->SetCalled(true);
        type_of->SetName(klass->GetName());
      }
      else if(SearchLibraryClasses(type_of->GetName(), program->GetLibUses(current_class->GetFileName()))) {
        LibraryClass* lib_klass = SearchLibraryClasses(type_of->GetName(), program->GetLibUses(current_class->GetFileName()));
        lib_klass->SetCalled(true);
        type_of->SetName(lib_klass->GetName());
      }
      else {
        ProcessError(static_cast<Expression*>(method_call), L"Invalid 'TypeOf' check, unknown class '" + type_of->GetName() + L"'");
      }
      method_call->SetEvalType(TypeFactory::Instance()->MakeType(BOOLEAN_TYPE), true);
    }
    else {
      ProcessError(static_cast<Expression*>(method_call), L"Undefined or incompatible enum type: '" + FormatTypeString(enum_name) + L"'");
    }
  }

  // next call
  if(regress) {
    AnalyzeExpressionMethodCall(method_call, depth + 1);
  }
}

/****************************
 * A subscript on a call's result, 'GetItems()[i]'. The index expressions
 * are ordinary expressions and must be analyzed, or they reach the emitter
 * with no resolved entry -- which segfaults rather than diagnosing, and marks
 * any variable used only as an index as unreferenced.
 *
 * Called for the FIRST link of a chain from AnalyzeMethodCall and for every
 * later link from AnalyzeExpressionMethodCall: the later links never passed
 * through AnalyzeMethodCall, so 'v->Get(r)->Get()[c]' analyzed its receiver
 * and callee but not 'c', and the emitter dereferenced the index variable's
 * missing entry (an access violation in EmitVariable, with no diagnostic).
 ****************************/
void ContextAnalyzer::AnalyzeCallIndices(MethodCall* method_call, const int depth)
{
  ExpressionList* call_indices = method_call->GetCallIndices();
  if(!call_indices) {
    return;
  }

  std::vector<Expression*> index_exprs = call_indices->GetExpressions();
  if(index_exprs.size() != 1) {
    ProcessError(static_cast<Expression*>(method_call),
                 L"Only a single dimension may be indexed on a method call result");
  }

  for(size_t i = 0; i < index_exprs.size(); ++i) {
    AnalyzeExpression(index_exprs[i], depth + 1);

    Type* index_type = GetExpressionType(index_exprs[i], depth + 1);
    if(index_type && index_type->GetType() != INT_TYPE && index_type->GetType() != BYTE_TYPE &&
       index_type->GetType() != CHAR_TYPE) {
      ProcessError(static_cast<Expression*>(method_call), L"Expected an integer index");
    }
    // one value, not an array of them (see AnalyzeIndices)
    else if(index_type && IsWholeArray(index_exprs[i])) {
      ProcessError(index_exprs[i], L"An array is not an index: expected a Byte, Char, Int or Enum value");
    }
  }
}

/****************************
 * True once, for the parent-class attempt at a call whose
 * arguments the class attempt analyzed (see params_analyzed)
 ****************************/
bool ContextAnalyzer::TakeParamsAnalyzed(MethodCall* method_call)
{
  const bool analyzed = params_analyzed == method_call;
  params_analyzed = nullptr;
  if(analyzed) {
    const std::vector<Expression*> expressions = method_call->GetCallingParameters()->GetExpressions();
    for(size_t i = 0; i < expressions.size(); ++i) {
      if(expressions[i]->GetExpressionType() == LAMBDA_EXPR) {
        return false;
      }
    }
  }

  return analyzed;
}

/****************************
 * Analyzes a method call
 ****************************/
void ContextAnalyzer::AnalyzeMethodCall(MethodCall* method_call, const int depth)
{
  ResolveSiteScope site_scope(resolve_site, static_cast<Expression*>(method_call));
#ifdef _DEBUG
  std::wstring msg = L"method/function call: class=" + method_call->GetVariableName() +
    L"; method=" + method_call->GetMethodName() + L"; call_type=" +
    ToString(method_call->GetCallType());
  Debug(msg, (static_cast<Expression*>(method_call))->GetLineNumber(), depth);
#endif

  // 'Cell->New(d)<Dog<String>>': type arguments for a class that takes none
  if(method_call->HasConcreteTypes()) {
    const std::vector<Type*> written = method_call->GetConcreteTypes();
    for(size_t i = 0; i < written.size(); ++i) {
      const std::wstring parameter = TypeParameterWithArguments(written[i], current_class);
      if(!parameter.empty()) {
        ProcessError(static_cast<Expression*>(method_call), L"Type parameter '" + parameter + L"' takes no type arguments");
        break;
      }
      const std::wstring plain = PlainClassWithArguments(written[i]);
      if(!plain.empty()) {
        ProcessError(static_cast<Expression*>(method_call), L"Class '" + FormatTypeString(plain) + L"' takes no type arguments");
        break;
      }
      if(FunctionUsesClassParameter(written[i], static_cast<Expression*>(method_call))) {
        break;
      }
    }
  }

  // Named arguments are consumed where a call binds to a program method
  // (BindNamedArguments) or rejected for a library one. Any other kind of call
  // -- a function value, a lambda, a curried link -- has no parameter names, and
  // must not quietly take them by position (#1244).
  struct NamedArgumentGuard {
    ContextAnalyzer* analyzer;
    MethodCall* call;
    ~NamedArgumentGuard() {
      ExpressionList* params = call->GetCallingParameters();
      if(params && params->HasNames()) {
        params->ClearNames();
        analyzer->ProcessError(static_cast<Expression*>(call), L"Named arguments need a method or function of a class; this call has no parameter names");
      }
    }
  } named_argument_guard = { this, method_call };

  AnalyzeCallIndices(method_call, depth);

  //
  // new array call
  //
  if(method_call->GetCallType() == NEW_ARRAY_CALL) {
    AnalyzeNewArrayCall(method_call, depth);
  }
  //
  // enum call
  //
  else if(method_call->GetCallType() == ENUM_CALL) {
    AnalyzeEnumCall(method_call, true, depth);
  }
  //
  // parent call
  //
  else if(method_call->GetCallType() == PARENT_CALL) {
    AnalyzeParentCall(method_call, depth);
  }
  //
  // method/function
  //
  else {
    // track rouge return
    ++nested_call_depth;

    // static check
    const std::wstring variable_name = method_call->GetVariableName();

    // 'X->New(..)' and the reference 'X->F(Int) ~ Int' can only be of a class, whatever variable has its
    // name. For any other call a variable comes before a class (docs/FEATURES.md, "A variable with the name of a class").
    if(!method_call->GetVariable() && !method_call->HasNoVariableReceiver() &&
       (method_call->GetCallType() == NEW_INST_CALL || method_call->IsFunctionDefinition()) &&
       !(current_method && current_method->HasGenericName(variable_name)) && HasProgramOrLibraryClass(variable_name)) {
      method_call->SetClassReceiver();
    }

    SymbolEntry* entry = GetEntry(method_call, variable_name, depth);
    if(entry) {
      entry->WasLoaded();
    }

    if(entry && InvalidStatic(entry) && !capture_lambda) {
      ProcessError(static_cast<Expression*>(method_call), L"Cannot reference an instance variable from this context");
    }
    else if(method_call->GetVariable()) {
      Variable* receiver = method_call->GetVariable();
      AnalyzeVariable(receiver, depth + 1);
      // '(v->As(T))->M()' and the statement 'v->As(T)->M();': the receiver's cast has to be one that can be
      // made, as in 'x := v->As(T)->M()'. It was taken as given, and the value was read as what it is not.
      if(receiver->GetCastType() && receiver->GetEvalType() && !receiver->GetMethodCall()) {
        AnalyzeCast(receiver, depth + 1);
      }
    }
    else if(capture_lambda && !method_call->HasNoVariableReceiver()) {
      std::wstring full_class_name = GetProgramOrLibraryClassName(variable_name);
      const bool is_type = HasProgramOrLibraryEnum(full_class_name) || HasProgramOrLibraryClass(full_class_name);
      // a captured variable, or a field, before a class of its name, as outside a lambda
      const bool is_variable = is_type && ((entry && !entry->IsLocal()) ||
                                           (!entry && !capture_frames.empty() && ResolveCaptureEntry(variable_name, capture_frames.size() - 1)));
      if(is_variable) {
        full_class_name = variable_name;
      }
      if(!is_type || is_variable) {
        Variable* variable = TreeFactory::Instance()->MakeVariable(static_cast<Expression*>(method_call)->GetFileName(),
                                                                   static_cast<Expression*>(method_call)->GetLineNumber(),
                                                                   static_cast<Expression*>(method_call)->GetLinePosition(),
                                                                   full_class_name);
        if(is_variable) {
          variable->SetCompilerWritten();   // the receiver of a call, not the name by itself
        }
        AnalyzeVariable(variable, depth + 1);
        method_call->SetVariable(variable);
        entry = GetEntry(method_call, full_class_name, depth);
      }
    }

    // An object is made from a class: 'x->New()' of a variable left the variable's value on the stack as
    // well as the new object, which the VM refuses.
    if(entry && entry->GetType() && method_call->GetCallType() == NEW_INST_CALL) {
      const std::wstring type_name = DescribeType(entry->GetType());
      ProcessError(static_cast<Expression*>(method_call), L"'" + variable_name + L"' is a variable (" + type_name + L"), and 'New(..)' is called on a class" +
                   (entry->GetType()->GetType() == CLASS_TYPE && !entry->GetType()->GetDimension() ? L": write '" + type_name + L"->New(..)'" : L""));
      method_call->SetEvalType(entry->GetType(), false);
      --nested_call_depth;
      return;
    }

    // a 'ref' parameter (#1243) holds the caller's cell, an array of one: the call is on the value in it,
    // which AnalyzeVariable reads as element 0, not on the array
    if(entry && entry->IsReference() && !method_call->GetVariable()) {
      Variable* variable = TreeFactory::Instance()->MakeVariable(static_cast<Expression*>(method_call)->GetFileName(),
                                                                 static_cast<Expression*>(method_call)->GetLineNumber(),
                                                                 static_cast<Expression*>(method_call)->GetLinePosition(), variable_name);
      variable->SetCompilerWritten();
      AnalyzeVariable(variable, depth + 1);
      method_call->SetVariable(variable);
      entry = variable->GetEntry();
    }

    // A method's own type parameter is not a class (#1242): 'T->New()' or
    // 'T->F()' in 'Id<T>(..)' took whatever class named 'T' the uses reached.
    if(!entry && !method_call->GetVariable() && !method_call->IsClassReceiver() && current_method && current_method->HasGenericName(variable_name)) {
      ProcessError(static_cast<Expression*>(method_call), L"Type parameter '" + variable_name +
                   L"' is not a class; it has no constructor or functions of its own");
      --nested_call_depth;
      return;
    }

    // Try()/Otherwise() are resolved here, before any class lookup. Neither
    // intrinsic needs one -- both work off the receiver's type -- and the
    // lookup does not resolve for an indexed receiver, so the checks that used
    // to live inside the program/library branches below were never reached for
    // 'arr[i]->Try()->m()'. It fell through to the variable path and reported
    // "Invalid class type or assignment", even though 'arr[i]->m()' resolves.
    if(method_call->GetCallType() == METHOD_CALL) {
      const std::wstring intrinsic_name = method_call->GetMethodName();
      const bool has_params = method_call->GetCallingParameters() != nullptr;
      const size_t param_count = has_params ? method_call->GetCallingParameters()->GetExpressions().size() : 0;
      const bool is_try = intrinsic_name == L"Try" && has_params && param_count == 0;
      const bool is_otherwise = intrinsic_name == L"Otherwise" && has_params && param_count == 1;

      if(is_try || is_otherwise) {
        if(entry && entry->GetType()) {
          Variable* recv_variable = method_call->GetVariable();
          if(recv_variable && recv_variable->GetIndices()) {
            // an indexed receiver is one element, so the chain has to resolve
            // against the element type rather than the array type
            Type* element_type = TypeFactory::Instance()->MakeType(entry->GetType());
            element_type->SetDimension(0);
            method_call->SetEvalType(element_type, false);
          }
          else {
            method_call->SetEvalType(entry->GetType(), false);
          }
        }

        if(is_try) {
          AnalyzeTryIntrinsic(method_call, static_cast<Expression*>(method_call), depth);
        }
        else {
          AnalyzeOtherwiseIntrinsic(method_call, static_cast<Expression*>(method_call), depth);
        }

        --nested_call_depth;
        RogueReturn(method_call);
        return;
      }
    }

    // local call
    std::wstring encoding;
    Class* klass = AnalyzeProgramMethodCall(method_call, encoding, depth);
    if(klass) {
      // check for Try()/Otherwise() intrinsics
      if(method_call->GetCallType() == METHOD_CALL) {
        const std::wstring mthd_name = method_call->GetMethodName();
        const bool has_params = method_call->GetCallingParameters() != nullptr;
        const size_t param_count = has_params ? method_call->GetCallingParameters()->GetExpressions().size() : 0;

        if(mthd_name == L"Try" && has_params && param_count == 0) {
          // Set receiver type from entry
          if(entry && entry->GetType()) {
            method_call->SetEvalType(entry->GetType(), false);
          }
          AnalyzeTryIntrinsic(method_call, static_cast<Expression*>(method_call), depth);
          --nested_call_depth;
          RogueReturn(method_call);
          return;
        }
        if(mthd_name == L"Otherwise" && has_params && param_count == 1) {
          if(entry && entry->GetType()) {
            method_call->SetEvalType(entry->GetType(), false);
          }
          AnalyzeOtherwiseIntrinsic(method_call, static_cast<Expression*>(method_call), depth);
          --nested_call_depth;
          RogueReturn(method_call);
          return;
        }
      }

      if(method_call->IsFunctionDefinition()) {
        AnalyzeFunctionReference(klass, method_call, encoding, depth);
      }
      else if(!method_call->GetMethod() && !method_call->GetLibraryMethod()) {
        AnalyzeMethodCall(klass, method_call, false, encoding, depth);
      }

      // check for rouge return
      --nested_call_depth;
      RogueReturn(method_call);
      return;
    }
    // library call
    LibraryClass* lib_klass = AnalyzeLibraryMethodCall(method_call, encoding, depth);
    if(lib_klass) {
      // check for Try()/Otherwise() intrinsics
      if(method_call->GetCallType() == METHOD_CALL) {
        const std::wstring mthd_name = method_call->GetMethodName();
        const bool has_params = method_call->GetCallingParameters() != nullptr;
        const size_t param_count = has_params ? method_call->GetCallingParameters()->GetExpressions().size() : 0;

        if(mthd_name == L"Try" && has_params && param_count == 0) {
          if(entry && entry->GetType()) {
            method_call->SetEvalType(entry->GetType(), false);
          }
          AnalyzeTryIntrinsic(method_call, static_cast<Expression*>(method_call), depth);
          --nested_call_depth;
          RogueReturn(method_call);
          return;
        }
        if(mthd_name == L"Otherwise" && has_params && param_count == 1) {
          if(entry && entry->GetType()) {
            method_call->SetEvalType(entry->GetType(), false);
          }
          AnalyzeOtherwiseIntrinsic(method_call, static_cast<Expression*>(method_call), depth);
          --nested_call_depth;
          RogueReturn(method_call);
          return;
        }
      }

      if(method_call->IsFunctionDefinition()) {
        AnalyzeFunctionReference(lib_klass, method_call, encoding, depth);
      }
      else {
        AnalyzeMethodCall(lib_klass, method_call, false, encoding, false, depth);
      }

      // check for rouge return
      --nested_call_depth;
      RogueReturn(method_call);
      return;
    }

    if(entry) {
      if(method_call->GetVariable()) {
        bool is_enum_call = false;
        if(!AnalyzeExpressionMethodCall(method_call->GetVariable(), encoding,
           klass, lib_klass, is_enum_call) && !IsCascade(entry)) {
          ProcessError(static_cast<Expression*>(method_call), L"Invalid class type or assignment");
        }
        // an enum captured by a lambda, or an element of an enum array: its value is the receiver
        method_call->SetEnumCall(is_enum_call);
      }
      else {
        if(!AnalyzeExpressionMethodCall(entry, encoding, klass, lib_klass) && !IsCascade(entry)) {
          ProcessError(static_cast<Expression*>(method_call), L"Invalid class type or assignment");
        }
      }
      SelectBoundClass(entry->GetType(), method_call, klass, lib_klass);

      // check method call
      if(klass) {
        AnalyzeMethodCall(klass, method_call, false, encoding, depth);
      }
      else if(lib_klass) {
        AnalyzeMethodCall(lib_klass, method_call, false, encoding, false, depth);
      }
      else {
        if(!variable_name.empty()) {
          if(!IsCascade(entry)) {
            ProcessError(static_cast<Expression*>(method_call), L"'" + variable_name + L"' does not resolve to a class; check its declared type");
          }
        }
        else {
          ProcessError(static_cast<Expression*>(method_call), L"Undefined class or method call: '" + method_call->GetMethodName() + L"'");
        }
      }
    }
    else {
      if(!variable_name.empty()) {
        // classes are written with a capital; a lower-case name before '->' is far
        // more likely a variable that was misspelled or never declared
        if(!method_call->IsClassReceiver() && (variable_name[0] == L'@' || !iswupper(variable_name[0]))) {
          ProcessError(static_cast<Expression*>(method_call), L"Undefined variable: '" + variable_name + L"'"
                       L"\n\t'" + variable_name + L"' comes before '->', so it must be a variable or a class; no variable by that name is declared here and no class is defined with it" +
                       VariableSuggestion(variable_name));
        }
        else {
          ProcessError(static_cast<Expression*>(method_call), L"Undefined class: '" + variable_name + L"'" +
                       (variable_name == L"API.LlmUtil.Prompt" ? std::wstring(L"\n\tA prompt literal is made with the llm_util library: compile with -lib llm_util,regex,json,gen_collect")
                                                               : BundleSuggestion(variable_name)));
        }
        undefined_classes.insert(variable_name);
      }
      else {
        ProcessError(static_cast<Expression*>(method_call), L"Undefined class or method call: '" + method_call->GetMethodName() + L"'");
      }
    }

    // check for rouge return
    --nested_call_depth;
    RogueReturn(method_call);
  }
}

void ContextAnalyzer::ValidateConcretes(Type* from_concrete_type, Type* to_concrete_type, MethodCall* method_call)
{
  if(from_concrete_type->GetName() != to_concrete_type->GetName()) {
    ProcessError(static_cast<Expression*>(method_call), L"Invalid generic to concrete type mismatch '" +
                 FormatTypeString(from_concrete_type->GetName()) +
                 L"' to '" + FormatTypeString(to_concrete_type->GetName()) + L"'");
  }
}

void ContextAnalyzer::ValidateGenericConcreteMapping(const std::vector<Type*> concrete_types, LibraryClass* lib_klass, ParseNode* node, Class* scope)
{
  const std::vector<LibraryClass*> class_generics = lib_klass->GetGenericClasses();
  if(class_generics.size() != concrete_types.size()) {
    ProcessError(node, L"Generic type mismatch for class '" + lib_klass->GetName() +
                 L"': expected " + ToString(class_generics.size()) +
                 L" type parameter(s), got " + ToString(concrete_types.size()));
  }
  // check individual types
  if(class_generics.size() == concrete_types.size()) {
    for(size_t i = 0; i < concrete_types.size(); ++i) {
      Type* concrete_type = concrete_types[i];
      LibraryClass* class_generic = class_generics[i];
      if(class_generic->HasGenericInterface()) {
        const std::wstring concrete_name = concrete_type->GetName();
        Class* inf_klass = nullptr; LibraryClass* inf_lib_klass = nullptr;
        bool resolved = GetProgramOrLibraryClass(concrete_type, inf_klass, inf_lib_klass);
        if(!resolved) {
          inf_klass = (scope ? scope : current_class)->GetGenericClass(concrete_name);
          resolved = (inf_klass != nullptr);
        }
        if(resolved) {
          // the concrete class must satisfy EVERY bound (T : A & B & ...)
          const std::vector<Type*> bounds = class_generic->GetAllGenericInterfaces();
          for(size_t b = 0; b < bounds.size(); ++b) {
            const std::wstring backing_inf_name = bounds[b]->GetName();
            if(!ValidDownCast(backing_inf_name, inf_klass, inf_lib_klass) && !OtherBoundMeets(concrete_type, backing_inf_name, scope)) {
              ProcessError(node, L"Concrete class: '" + concrete_name +
                           L"' is incompatible with backing class/interface '" + backing_inf_name + L"'");
            }
          }
        }
        else {
          ProcessError(node, L"Undefined class or interface: '" + FormatTypeString(concrete_name) + L"'");
        }
      }
      else {
        const std::wstring concrete_type_name = concrete_type->GetName();
        Class* generic_klass = nullptr; LibraryClass* generic_lib_klass = nullptr;
        if(!GetProgramOrLibraryClass(concrete_type, generic_klass, generic_lib_klass) &&
           !(scope ? scope : current_class)->GetGenericClass(concrete_type_name)) {
          ProcessError(node, L"Undefined class or interface: '" + FormatTypeString(concrete_type_name) + L"'");
        }
      }
      // and the argument's own arguments: 'Vector<Tagged<Dog>>'
      ValidateNestedConcrete(concrete_type, node, scope);
    }
  }
}

void ContextAnalyzer::ValidateGenericConcreteMapping(const std::vector<Type*> concrete_types, Class* klass, ParseNode* node, Class* scope)
{
  const std::vector<Class*> class_generics = klass->GetGenericClasses();
  if(class_generics.size() != concrete_types.size()) {
    ProcessError(node, L"Generic type mismatch for class '" + klass->GetName() +
                 L"': expected " + ToString(class_generics.size()) +
                 L" type parameter(s), got " + ToString(concrete_types.size()));
  }
  // check individual types
  if(class_generics.size() == concrete_types.size()) {
    for(size_t i = 0; i < concrete_types.size(); ++i) {
      Type* concrete_type = concrete_types[i];
      ResolveClassEnumType(concrete_type);

      Class* class_generic = class_generics[i];
      if(class_generic->HasGenericInterface()) {
        const std::wstring concrete_name = concrete_type->GetName();
        Class* inf_klass = nullptr; LibraryClass* inf_lib_klass = nullptr;
        bool resolved = GetProgramOrLibraryClass(concrete_type, inf_klass, inf_lib_klass);
        if(!resolved) {
          inf_klass = (scope ? scope : current_class)->GetGenericClass(concrete_name);
          resolved = (inf_klass != nullptr);
        }
        if(resolved) {
          // the concrete class must satisfy EVERY bound (T : A & B & ...)
          const std::vector<Type*> bounds = class_generic->GetAllGenericInterfaces();
          for(size_t b = 0; b < bounds.size(); ++b) {
            const std::wstring backing_inf_name = GetProgramOrLibraryClassName(bounds[b]->GetName());
            if(!ValidDownCast(backing_inf_name, inf_klass, inf_lib_klass) && !OtherBoundMeets(concrete_type, backing_inf_name, scope)) {
              ProcessError(node, L"Concrete class: '" + concrete_name +
                           L"' is incompatible with backing class/interface '" + backing_inf_name + L"'");
            }
          }
        }
        else {
          ProcessError(node, L"Undefined class or interface: '" + FormatTypeString(concrete_name) + L"'");
        }
      }
      else {
        const std::wstring concrete_type_name = concrete_type->GetName();
        Class* generic_klass = nullptr; LibraryClass* generic_lib_klass = nullptr;
        if(!GetProgramOrLibraryClass(concrete_type, generic_klass, generic_lib_klass) &&
           !(scope ? scope : current_class)->GetGenericClass(concrete_type_name)) {
          ProcessError(node, L"Undefined class or interface: '" + FormatTypeString(concrete_type_name) + L"'");
        }
      }
      // and the argument's own arguments: 'Vector<Tagged<Dog>>'
      ValidateNestedConcrete(concrete_type, node, scope);
    }
  }
}

/****************************
 * The generic classes a function type names, in its parameters, its return
 * and the function types among those, at any depth: each is held to its
 * class's parameters.
 ****************************/
void ContextAnalyzer::ValidateFunctionConcretes(Type* func_type, ParseNode* node, const int depth, Class* scope)
{
  if(!func_type || func_type->GetType() != FUNC_TYPE) {
    return;
  }

  std::vector<Type*> named_types = func_type->GetFunctionParameters();
  named_types.push_back(func_type->GetFunctionReturn());
  for(Type* named_type : named_types) {
    if(!named_type) {
      continue;
    }

    if(named_type->GetType() == FUNC_TYPE) {
      ValidateFunctionConcretes(named_type, node, depth, scope);
    }
    else if(named_type->GetType() == CLASS_TYPE && named_type->HasGenerics()) {
      ValidateConcrete(named_type, named_type, node, depth, scope);
    }
  }
}

/****************************
 * A type argument that is itself of a generic class is held to that class's
 * parameters too, their number and their bounds. Only the outermost class was:
 * a Vector<Tagged<Dog>> was declared for a Tagged<T : Named> and a Dog that
 * is not Named.
 ****************************/
void ContextAnalyzer::ValidateNestedConcrete(Type* type, ParseNode* node, Class* scope)
{
  if(!type || type->GetType() != CLASS_TYPE || !type->HasGenerics()) {
    return;
  }

  Class* klass = nullptr; LibraryClass* lib_klass = nullptr;
  if(!GetProgramOrLibraryClass(type, klass, lib_klass)) {
    return;
  }

  if(klass && klass->HasGenerics()) {
    ValidateGenericConcreteMapping(type->GetGenerics(), klass, node, scope);
  }
  else if(lib_klass && lib_klass->HasGenerics()) {
    ValidateGenericConcreteMapping(type->GetGenerics(), lib_klass, node, scope);
  }
}

void ContextAnalyzer::ValidateGenericBacking(Type* type, const std::wstring backing_name, Expression * expression)
{
  const std::wstring concrete_name = type->GetName();
  Class* inf_klass = nullptr; LibraryClass* inf_lib_klass = nullptr;
  if(GetProgramOrLibraryClass(type, inf_klass, inf_lib_klass)) {
    if(!ValidDownCast(backing_name, inf_klass, inf_lib_klass) && !ClassEquals(backing_name, inf_klass, inf_lib_klass) &&
       !OtherBoundMeets(type, backing_name)) {
      ProcessError(expression, L"Concrete class: '" + concrete_name +
                   L"' is incompatible with backing class/interface '" + backing_name + L"'");
    }
  }
  else if((inf_klass = current_class->GetGenericClass(concrete_name))) {
    if(!ValidDownCast(backing_name, inf_klass, inf_lib_klass) && !ClassEquals(backing_name, inf_klass, inf_lib_klass) &&
       !OtherBoundMeets(type, backing_name)) {
      ProcessError(expression, L"Concrete class: '" + concrete_name +
                   L"' is incompatible with backing class/interface '" + backing_name + L"'");
    }
  }
  else if(expression->GetExpressionType() == METHOD_CALL_EXPR) {
    MethodCall* mthd_call = static_cast<MethodCall*>(expression);
    if(mthd_call->GetConcreteTypes().empty() && mthd_call->GetEntry()) {
      std::vector<Type*> concrete_types = mthd_call->GetEntry()->GetType()->GetGenerics();
      std::vector<Type*> concrete_copies;
      for(size_t i = 0; i < concrete_types.size(); ++i) {
        concrete_copies.push_back(TypeFactory::Instance()->MakeType(concrete_types[i]));
      }
      mthd_call->SetConcreteTypes(concrete_copies);
    }
    else {
      ProcessError(expression, L"Undefined class or interface: '" + FormatTypeString(concrete_name) + L"'");
    }
  }
  else {
    ProcessError(expression, L"Undefined class or interface: '" + FormatTypeString(concrete_name) + L"'");
  }
}
/****************************
 * True when a call's cast is the cast of its receiver variable, which the parser
 * copies to the call for 'x->As(T)->M()' (the call then dispatches on the cast
 * type). It converts the receiver, not M's return value, so it must not be
 * validated against the return, nor taken as the call's type: 'e->As(Int)->
 * PrintLine()' failed "Cannot cast a Nil return value", 'e->As(Int)->ToString()'
 * an Int/String cast error, and for a class cast 'u->As(IntRef)->Get()->
 * ToString()' an IntRef/Int one.
 ****************************/
static bool IsReceiverCast(Expression* expression)
{
  if(expression->GetExpressionType() != METHOD_CALL_EXPR) {
    return false;
  }

  Type* cast_type = expression->GetCastType();
  Variable* variable = static_cast<MethodCall*>(expression)->GetVariable();
  if(!cast_type || !variable || !variable->GetCastType()) {
    return false;
  }

  Type* var_cast_type = variable->GetCastType();
  if(var_cast_type->GetType() != cast_type->GetType() || var_cast_type->GetDimension() != cast_type->GetDimension()) {
    return false;
  }

  // the parser copies the variable's Type, so a class cast is the same class name; the analysis of the
  // variable's own cast gives that one its bundle, 'TCPSocket' and 'System.IO.Net.TCPSocket'
  if(cast_type->GetType() != CLASS_TYPE || var_cast_type->GetName() == cast_type->GetName()) {
    return true;
  }
  const std::wstring full_name = L'.' + var_cast_type->GetName();
  const std::wstring written_name = L'.' + cast_type->GetName();
  return full_name.size() > written_name.size() && full_name.compare(full_name.size() - written_name.size(), written_name.size(), written_name) == 0;
}

/****************************
 * Validates an expression
 * method call
 ****************************/
bool ContextAnalyzer::AnalyzeExpressionMethodCall(Expression* expression, std::wstring &encoding,
                                                  Class* &klass, LibraryClass* &lib_klass,
                                                  bool &is_enum_call)
{
  Type* type;
  // process cast
  if(expression->GetCastType()) {
    // 'x->As(T)->M()' is a call that carries its variable, and the calls after
    // it are resolved here. An Otherwise() written on a variable carries one
    // too, but `(x ?? y)->As(T)->M()` is not that form: its cast is of the
    // value '??' yields, and M() is looked up in T like any call after a cast.
    // Nor is a call on a variable whose own result is cast, '(v->Count()->As(Float))->ToString()': in a
    // lambda every call on a captured variable carries it, and ToString() was looked up in what Count() returns.
    if(IsReceiverCast(expression) && !static_cast<MethodCall*>(expression)->IsOtherwiseIntrinsic()) {
      // (what this call returns, as for any other link. The links after it
      // were analyzed from here, each before the one it is called on, and
      // the last one's type taken: with more than one call after the cast,
      // 'b->As(Holder)->Get()->Bark()->PrintLine()', PrintLine() was looked
      // up in what Get() returns)
      type = expression->GetEvalType();
    }
    else if(expression->GetExpressionType() == VAR_EXPR) {
      if(static_cast<Variable*>(expression)->GetIndices() && !expression->GetCastType()) {
        ProcessError(expression, L"Unable to make a method call from an indexed array element");
        return false;
      }
      type = expression->GetCastType();
    }
    else {
      type = expression->GetCastType();
    }
    // A cast to a type parameter of this class, 'b->As(T)->Pick(1)': the call
    // is looked up in what 'T' reads as, its bound, as a call on a variable of
    // type 'T' is. The cast's type still had the parameter's name, which is no
    // class, and the call was refused ("Undefined class reference").
    if(type == expression->GetCastType() && type->GetType() == CLASS_TYPE && !type->IsResolved() && current_class &&
       current_class->GetGenericClass(type->GetName()) && current_class->GetGenericClass(type->GetName())->HasGenericInterface()) {
      ResolveClassEnumType(type);
    }
  }
  // process non-cast
  // the answer of 'p->Me()->TypeOf(C)'
  else if(expression->GetTypeOf()) {
    return AnalyzeExpressionMethodCall(TypeFactory::Instance()->MakeType(BOOLEAN_TYPE), 0, encoding, klass, lib_klass, is_enum_call);
  }
  else {
    type = expression->GetEvalType();
  }

  if(type) {
    const int dimension = IsScalar(expression, false) ? 0 : type->GetDimension();
    return AnalyzeExpressionMethodCall(type, dimension, encoding, klass, lib_klass, is_enum_call);
  }

  return false;
}

/****************************
 * Validates an expression
 * method call
 ****************************/
bool ContextAnalyzer::AnalyzeExpressionMethodCall(SymbolEntry* entry, std::wstring &encoding,
                                                  Class* &klass, LibraryClass* &lib_klass)
{
  Type* type = entry->GetType();
  if(type) {
    bool is_enum_call = false;
    return AnalyzeExpressionMethodCall(type, type->GetDimension(),
                                       encoding, klass, lib_klass, is_enum_call);
  }

  return false;
}

/****************************
 * Validates an expression
 * method call
 ****************************/
bool ContextAnalyzer::AnalyzeExpressionMethodCall(Type* type, const int dimension,
                                                  std::wstring &encoding, Class* &klass,
                                                  LibraryClass* &lib_klass, bool& is_enum_call)
{
  switch(type->GetType()) {
  case BOOLEAN_TYPE:
    klass = program->GetClass(BOOL_CLASS_ID);
    lib_klass = SearchLibraryClasses(BOOL_CLASS_ID, program->GetLibUses(current_class->GetFileName()));
    encoding = L"l";
    break;

  case VAR_TYPE:
  case NIL_TYPE:
    return false;

  case BYTE_TYPE:
    klass = program->GetClass(BYTE_CLASS_ID);
    lib_klass = SearchLibraryClasses(BYTE_CLASS_ID, program->GetLibUses(current_class->GetFileName()));
    encoding = L"b";
    break;

  case CHAR_TYPE:
    klass = program->GetClass(CHAR_CLASS_ID);
    lib_klass = SearchLibraryClasses(CHAR_CLASS_ID, program->GetLibUses(current_class->GetFileName()));
    encoding = L"c";
    break;

  case INT_TYPE:
    klass = program->GetClass(INT_CLASS_ID);
    lib_klass = SearchLibraryClasses(INT_CLASS_ID, program->GetLibUses(current_class->GetFileName()));
    encoding = L"i";
    break;

  case FLOAT_TYPE:
    klass = program->GetClass(FLOAT_CLASS_ID);
    lib_klass = SearchLibraryClasses(FLOAT_CLASS_ID, program->GetLibUses(current_class->GetFileName()));
    encoding = L"f";
    break;

  case CLASS_TYPE: {
    if(dimension > 0 && type->GetDimension() > 0) {
      enum_array_receiver = HasProgramOrLibraryEnum(type->GetName()) ? type->GetName() : L"";
      klass = program->GetClass(BASE_ARRAY_CLASS_ID);
      lib_klass = SearchLibraryClasses(BASE_ARRAY_CLASS_ID, program->GetLibUses(current_class->GetFileName()));
      encoding = L"o.System.Base";
    }
    else {
      const std::wstring &cls_name = type->GetName();
      klass = SearchProgramClasses(cls_name);
      lib_klass = SearchLibraryClasses(cls_name, program->GetLibUses(current_class->GetFileName()));

      if(!klass && !lib_klass) {
        if(HasProgramOrLibraryEnum(cls_name)) {
          klass = program->GetClass(INT_CLASS_ID);
          lib_klass = SearchLibraryClasses(INT_CLASS_ID, program->GetLibUses(current_class->GetFileName()));
          encoding = L"i,";
          is_enum_call = true;
        }
      }
    }
  }
    break;

  default:
    return false;
  }

  // dimension
  for(int i = 0; i < dimension; ++i) {
    encoding += L'*';
  }

  // (an array of objects too: 'line->Split(",")->ToString()' found no function of $BaseArray without it, and
  // bound Base's instance ToString() to the array)
  if(type->GetType() != CLASS_TYPE || dimension > 0) {
    encoding += L",";
  }

  return true;
}

/****************************
 * Gives each place a method type parameter stands in a type the bounds after
 * its first, as the method has resolved them
 ****************************/
void ContextAnalyzer::ResolveMethodGenericBounds(Type* type, Method* method)
{
  if(!type) {
    return;
  }

  if(!type->GetMethodGeneric().empty()) {
    std::map<std::wstring, std::vector<std::wstring> >::const_iterator found = method->GetGenericBounds().find(type->GetMethodGeneric());
    if(found != method->GetGenericBounds().end() && !found->second.empty()) {
      type->SetMethodGenericBounds(std::vector<std::wstring>(found->second.begin() + 1, found->second.end()));
    }
  }

  const std::vector<Type*> type_args = type->GetGenerics();
  for(size_t i = 0; i < type_args.size(); ++i) {
    ResolveMethodGenericBounds(type_args[i], method);
  }
  if(type->GetType() == FUNC_TYPE) {
    const std::vector<Type*> func_params = type->GetFunctionParameters();
    for(size_t i = 0; i < func_params.size(); ++i) {
      ResolveMethodGenericBounds(func_params[i], method);
    }
    ResolveMethodGenericBounds(type->GetFunctionReturn(), method);
  }
}

/****************************
 * The bounds, after the one it is named by, of the type parameter a type
 * stands for in the method being analyzed: 'Aged' for a value of 'T : Named &
 * Aged', its class's or its method's. A type parameter reads as its first
 * bound, and where only that one was asked a 'T' was no 'Aged': not as an
 * argument for an Aged parameter, not as the 'U : Aged' of another class.
 ****************************/
std::vector<Type*> ContextAnalyzer::OtherBounds(Type* type, Class* scope)
{
  std::vector<Type*> others;
  if(!type || type->GetType() != CLASS_TYPE || !current_class) {
    return others;
  }

  // a method's: where 'T' was written the type has them (a parameter is
  // looked at before its method is the one being analyzed), and where it
  // came through a call the method has
  std::vector<std::wstring> names;
  bool is_methods = false;
  if(!type->GetMethodGeneric().empty()) {
    is_methods = true;
    names = type->GetMethodGenericBounds();
  }
  else if(current_method && (!scope || scope == current_class) && !type->GetScopeGeneric().empty() &&
          current_method->HasGenericName(type->GetScopeGeneric())) {
    is_methods = true;
    std::map<std::wstring, std::vector<std::wstring> >::const_iterator found = current_method->GetGenericBounds().find(type->GetScopeGeneric());
    if(found != current_method->GetGenericBounds().end() && !found->second.empty()) {
      names.assign(found->second.begin() + 1, found->second.end());
    }
  }

  if(!is_methods) {
    const std::wstring name = !type->GetScopeGeneric().empty() ? type->GetScopeGeneric() :
      (type->GetClassGeneric().empty() ? type->GetName() : type->GetClassGeneric());
    Class* generic_class = (scope ? scope : current_class)->GetGenericClass(name);
    if(generic_class) {
      const std::vector<Type*> bounds = generic_class->GetAllGenericInterfaces();
      for(size_t i = 1; i < bounds.size(); ++i) {
        names.push_back(bounds[i]->GetName());
      }
    }
  }

  for(size_t i = 0; i < names.size(); ++i) {
    Type* bound = TypeFactory::Instance()->MakeType(CLASS_TYPE, names[i]);
    if(scope ? ResolveClassEnumType(bound, scope) : ResolveClassEnumType(bound)) {
      others.push_back(bound);
    }
  }

  return others;
}

/****************************
 * Whether a variable of a class may hold a value of a type parameter of the
 * method or class being analyzed without a cast: the class is a bound of one,
 * or a parent of a bound. A call on such a variable stays a call (see
 * ItermediateOptimizer::ReceiverIsTypeParameter).
 ****************************/
bool ContextAnalyzer::MayHoldTypeParameter(Class* klass, LibraryClass* lib_klass)
{
  if(!current_class || (!klass && !lib_klass)) {
    return false;
  }

  const std::wstring name = klass ? klass->GetName() : lib_klass->GetName();
  if(name == L"System.Base") {
    return false;
  }

  std::vector<std::wstring> bound_names;
  const std::vector<Class*> generic_classes = current_class->GetGenericClasses();
  for(size_t i = 0; i < generic_classes.size(); ++i) {
    const std::vector<Type*> bounds = generic_classes[i]->GetAllGenericInterfaces();
    for(size_t j = 0; j < bounds.size(); ++j) {
      bound_names.push_back(bounds[j]->GetName());
    }
  }
  if(current_method) {
    const std::map<std::wstring, std::vector<std::wstring> > &method_bounds = current_method->GetGenericBounds();
    for(std::map<std::wstring, std::vector<std::wstring> >::const_iterator iter = method_bounds.begin(); iter != method_bounds.end(); ++iter) {
      bound_names.insert(bound_names.end(), iter->second.begin(), iter->second.end());
    }
  }

  for(size_t i = 0; i < bound_names.size(); ++i) {
    if(bound_names[i].empty() || bound_names[i] == L"System.Base") {
      continue;
    }
    Type* bound = TypeFactory::Instance()->MakeType(CLASS_TYPE, bound_names[i]);
    Class* bound_klass = nullptr; LibraryClass* bound_lib_klass = nullptr;
    if(ResolveClassEnumType(bound) && GetProgramOrLibraryClass(bound, bound_klass, bound_lib_klass) &&
       ValidDownCast(name, bound_klass, bound_lib_klass)) {
      return true;
    }
  }

  return false;
}

/****************************
 * Whether a value of a type parameter is a 'to_name' by one of the bounds
 * after its first (OtherBounds)
 ****************************/
bool ContextAnalyzer::OtherBoundMeets(Type* from, const std::wstring &to_name, Class* scope)
{
  // (an array of a type parameter is not an array of anything else)
  if(!from || from->GetDimension() > 0) {
    return false;
  }

  const std::vector<Type*> others = OtherBounds(from, scope);
  for(size_t i = 0; i < others.size(); ++i) {
    Class* klass = nullptr; LibraryClass* lib_klass = nullptr;
    if(GetProgramOrLibraryClass(others[i], klass, lib_klass) && ValidDownCast(to_name, klass, lib_klass)) {
      return true;
    }
  }

  return false;
}

/****************************
 * Whether a class has a method a call may be for: its name, as many
 * parameters as the call has arguments, and for each argument whose type is
 * known a parameter it may be passed as (ArgumentMayFit).
 * 'named' is set when it has one of the name at all.
 ****************************/
std::vector<LibraryMethod*> ContextAnalyzer::BoundLibraryMethods(Class* klass, LibraryClass* lib_klass, const std::wstring &method_name)
{
  if(klass) {
    Class* top = klass;
    for(int levels = 0; top->GetParent() && levels < 256; ++levels) {
      top = top->GetParent();
    }
    lib_klass = top->GetLibraryParent();
  }

  return lib_klass ? InheritedLibraryMethods(lib_klass, method_name) : std::vector<LibraryMethod*>();
}

bool ContextAnalyzer::BoundTakesCall(Class* klass, LibraryClass* lib_klass, MethodCall* method_call, bool &named)
{
  std::vector<std::vector<Type*> > candidates;
  std::vector<Method*> owners;
  // (with the methods a library class inherits, and those of the library
  // class a program's derives from: a 'Child' whose 'Pick(Int)' is its
  // parent's had none of the name, and the call went to another bound)
  {
    const std::vector<LibraryMethod*> methods = BoundLibraryMethods(klass, klass ? nullptr : lib_klass, method_call->GetMethodName());
    for(size_t i = 0; i < methods.size(); ++i) {
      candidates.push_back(methods[i]->GetDeclarationTypes());
      owners.push_back(nullptr);
    }
  }
  if(klass) {
    const std::vector<Method*> methods = klass->GetAllUnqualifiedMethods(method_call->GetMethodName());
    for(size_t i = 0; i < methods.size(); ++i) {
      std::vector<Type*> params;
      const std::vector<Declaration*> declarations = methods[i]->GetDeclarations()->GetDeclarations();
      for(size_t j = 0; j < declarations.size(); ++j) {
        params.push_back(declarations[j]->GetEntry() ? declarations[j]->GetEntry()->GetType() : nullptr);
      }
      candidates.push_back(params);
      owners.push_back(methods[i]);
    }
  }
  named = !candidates.empty();

  const std::vector<Expression*> arguments = method_call->GetCallingParameters()->GetExpressions();
  for(size_t i = 0; i < candidates.size(); ++i) {
    const std::vector<Type*> &params = candidates[i];
    if(params.size() != arguments.size()) {
      continue;
    }

    bool fits = true;
    for(size_t j = 0; fits && j < params.size(); ++j) {
      Expression* last = arguments[j];
      while(last->GetMethodCall()) {
        last = last->GetMethodCall();
      }
      Type* argument = last->GetCastType() ? last->GetCastType() : last->GetEvalType();
      Type* param = params[j];
      // (not known yet: it may)
      if(!argument || !param) {
        continue;
      }
      // The method's own type parameter: it may, but for a value that is not
      // of its first bound. A 'Pick<U : Aged>(x : U)' of the first bound
      // counted as taking a String, and the 'Pick(String)' of the second was
      // not looked at for 'f()[0]->Pick("x")'.
      if(param->HasMethodGeneric()) {
        // (nor a primitive, which no type parameter takes unboxed: an
        // unbounded 'Pick<U>(x : U)' of the first bound counted as taking a
        // 7, and the second bound's 'Pick(Int)' was not looked at)
        const bool bare = !param->GetMethodGeneric().empty() && param->GetType() == CLASS_TYPE && param->GetDimension() == 0;
        // (an element, 'numbers[0]', whose type keeps the array's dimension, is one)
        if(bare && IsScalar(arguments[j])) {
          switch(argument->GetType()) {
          case BOOLEAN_TYPE:
          case BYTE_TYPE:
          case CHAR_TYPE:
          case INT_TYPE:
          case FLOAT_TYPE:
            fits = false;
            break;

          default:
            break;
          }
          if(!fits) {
            continue;
          }
        }
        std::wstring bound_name;
        if(!param->GetMethodGeneric().empty() && param->GetType() == CLASS_TYPE && param->GetDimension() == 0) {
          if(owners[i]) {
            std::map<std::wstring, std::vector<std::wstring> >::const_iterator found = owners[i]->GetGenericBounds().find(param->GetMethodGeneric());
            if(found != owners[i]->GetGenericBounds().end() && !found->second.empty()) {
              bound_name = found->second[0];
            }
          }
          else if(param->GetName() != param->GetMethodGeneric()) {
            bound_name = param->GetName();
          }
        }
        if(bound_name.empty() || bound_name == L"System.Base" || bound_name == L"Base") {
          continue;
        }
        Type* bound = TypeFactory::Instance()->MakeType(CLASS_TYPE, bound_name);
        fits = ArgumentMayFit(bound, argument, IsScalar(arguments[j]) ? 0 : argument->GetDimension(), arguments[j], klass);
        continue;
      }
      fits = ArgumentMayFit(param, argument, IsScalar(arguments[j]) ? 0 : argument->GetDimension(), arguments[j], klass);
    }
    if(fits) {
      return true;
    }
  }

  return false;
}

/****************************
 * A value of a type parameter with several bounds, 'T : Named & Aged', reads
 * as its first bound, so a call on it was looked up there alone and a method
 * of 'Aged' was "Undefined". The class is the first of the bounds that has a
 * method the call may be for (BoundTakesCall): with 'F()' in one bound and
 * 'F(Int)' in the other, 'v->F(1)' is the other's. Where none has, it is the
 * first that has a method of the call's name, which is then what is reported.
 ****************************/
/****************************
 * The value itself is of the first bound as far as the program's image says
 * (the method's name spells that one), so a call found in another bound was a
 * method called on an object of a class that does not have it: the image was
 * refused when it was loaded wherever the first bound's name is a qualified
 * one ('T : Lib.Shape & Named', 'v->Name()'). The call says which bound it
 * is of, and the value is cast to it before the call
 * (IntermediateEmitter::EmitMethodCall).
 ****************************/
void ContextAnalyzer::SelectBoundClass(Type* type, MethodCall* method_call, Class* &klass, LibraryClass* &lib_klass, bool element)
{
  Class* first_klass = klass;
  LibraryClass* first_lib_klass = klass ? nullptr : lib_klass;
  ChooseBoundClass(type, method_call, klass, lib_klass, element);
  if(klass != first_klass || (klass ? nullptr : lib_klass) != first_lib_klass) {
    method_call->SetBoundReceiver(klass, lib_klass);
  }
  else if(method_call->GetBoundReceiverClass() || method_call->GetBoundReceiverLibraryClass()) {
    method_call->SetBoundReceiver(nullptr, nullptr);
  }
}

void ContextAnalyzer::ChooseBoundClass(Type* type, MethodCall* method_call, Class* &klass, LibraryClass* &lib_klass, bool element)
{
  if(!type || type->GetType() != CLASS_TYPE || !current_class || (!klass && !lib_klass) || !method_call->GetCallingParameters()) {
    return;
  }

  // (an array's own methods are not its elements'. An element is an indexed
  // variable, or what a call returns, indexed: 'box->Items()[0]->Age()' was
  // looked up in the first bound alone, as the array's own would be)
  if(type->GetDimension() > 0 && !element && !(method_call->GetVariable() && method_call->GetVariable()->GetIndices())) {
    return;
  }

  if(bound_choice_call == method_call) {
    bound_choice_call = nullptr;
    bound_choice_names.clear();
  }

  const std::vector<Type*> others = OtherBounds(type);
  if(others.empty()) {
    return;
  }

  // With a method of the name in more than one bound, the arguments say
  // which: their types are needed now, before the call is analyzed. (A
  // lambda's may wait for the method it is passed to.)
  const std::wstring method_name = method_call->GetMethodName();
  int bounds_named = ((klass && !klass->GetAllUnqualifiedMethods(method_name).empty()) ||
                      !BoundLibraryMethods(klass, klass ? nullptr : lib_klass, method_name).empty()) ? 1 : 0;
  for(size_t i = 0; i < others.size(); ++i) {
    Class* bound_klass = nullptr; LibraryClass* bound_lib_klass = nullptr;
    if(GetProgramOrLibraryClass(others[i], bound_klass, bound_lib_klass) &&
       ((bound_klass && !bound_klass->GetAllUnqualifiedMethods(method_name).empty()) ||
        !BoundLibraryMethods(bound_klass, bound_klass ? nullptr : bound_lib_klass, method_name).empty())) {
      ++bounds_named;
    }
  }
  bool args_typed = false;
  // (a lambda written without its type waits for the method it is passed to)
  bool untyped_lambda = false;
  {
    const std::vector<Expression*> arguments = method_call->GetCallingParameters()->GetExpressions();
    for(size_t i = 0; i < arguments.size(); ++i) {
      if(arguments[i]->GetExpressionType() == LAMBDA_EXPR && !static_cast<Lambda*>(arguments[i])->GetLambdaType()) {
        untyped_lambda = true;
      }
    }
  }
  if(bounds_named > 1 && params_analyzed != method_call) {
    bool has_lambda = false;
    const std::vector<Expression*> arguments = method_call->GetCallingParameters()->GetExpressions();
    for(size_t i = 0; i < arguments.size(); ++i) {
      if(arguments[i]->GetExpressionType() == LAMBDA_EXPR) {
        has_lambda = true;
      }
    }
    if(!has_lambda) {
      AnalyzeExpressions(method_call->GetCallingParameters(), 1);
      params_analyzed = method_call;
    }
    // The other arguments beside a lambda still say which bound: with none
    // of them typed, 't->F(\(Int) ~ Int : .., n)' went to the first bound
    // with an 'F' of two parameters, whatever 'n' was. (They are analyzed
    // again with the lambda, as for a call tried in a class and its parent.)
    // (A lambda written with its type waits for nothing.)
    else {
      for(size_t i = 0; i < arguments.size(); ++i) {
        if(arguments[i]->GetExpressionType() != LAMBDA_EXPR || static_cast<Lambda*>(arguments[i])->GetLambdaType()) {
          AnalyzeExpression(arguments[i], 1);
        }
      }
      args_typed = true;
    }
  }

  // With methods that take the call in more than one bound, the one called
  // is chosen among them all as it is among one class's: with 'Pick(Float)'
  // in the first bound and 'Pick(Int)' in the second, 'v->Pick(1)' stopped at
  // the first, and was the second's with the bounds written the other way.
  // (Where none is the one to choose, or an argument is a lambda that waits
  // for its method, it is the first bound that takes the call, as before.)
  // (An element of what a call returns was the first bound's alone, so a
  // call the first bound takes stays its own: 'Items(x)[0]->Pick(y)' with
  // 'Pick(Base)' in the first bound and 'Pick(Right)' in the second was the
  // first's, and compiled. Another bound is asked where the first refuses.)
  const bool first_bound_first = element && type->GetDimension() > 0;
  if(bounds_named > 1 && !first_bound_first && (params_analyzed == method_call || args_typed)) {
    std::vector<std::pair<Class*, LibraryClass*> > taking;
    bool first_named = false;
    if(BoundTakesCall(klass, klass ? nullptr : lib_klass, method_call, first_named)) {
      taking.push_back(std::make_pair(klass, klass ? nullptr : lib_klass));
    }
    for(size_t i = 0; i < others.size(); ++i) {
      Class* bound_klass = nullptr; LibraryClass* bound_lib_klass = nullptr;
      bool bound_named = false;
      if(GetProgramOrLibraryClass(others[i], bound_klass, bound_lib_klass) &&
         BoundTakesCall(bound_klass, bound_klass ? nullptr : bound_lib_klass, method_call, bound_named)) {
        taking.push_back(std::make_pair(bound_klass, bound_klass ? nullptr : bound_lib_klass));
      }
    }
    if(taking.size() > 1) {
      ExpressionList* calling_params = method_call->GetCallingParameters();
      std::vector<Expression*> expr_params = calling_params->GetExpressions();
      const std::vector<ArgumentTypes> written_types = SaveArgumentTypes(expr_params);
      const std::map<const void*, std::wstring> kept_errors = unbound_generic_errors;
      std::vector<MethodCallSelection*> matches;
      std::vector<size_t> match_bounds;
      std::vector<std::wstring> match_names;
      TiedMethods match_methods;
      std::set<std::wstring> listed_signatures;
      // (the call is on a value, whatever it is written in: a link of a
      // chain, 'v->Get()->Pick(1)', names none)
      const bool prev_is_expr = resolve_is_expr;
      for(size_t i = 0; i < taking.size(); ++i) {
        probe_candidates.clear();
        resolve_probe = true;
        resolve_is_expr = true;
        if(taking[i].first) {
          ResolveMethodCall(taking[i].first, method_call, 0);
        }
        else {
          ResolveMethodCall(taking[i].second, method_call, 0);
        }
        resolve_probe = false;
        resolve_is_expr = prev_is_expr;
        RestoreArgumentTypes(written_types);
        calling_params->SetExpressions(expr_params);
        for(size_t j = 0; j < probe_candidates.size(); ++j) {
          // (a method that two bounds declare alike is one method of the
          // value's class, whichever bound it is called through: listed
          // twice, neither was the better of the two, so none was chosen
          // among them all and the first bound decided -- 'Hold(FloatRef)'
          // for a 1 where the two other bounds each declare 'Hold(IntRef)')
          if(!listed_signatures.insert(MethodSignature(probe_candidates[j].name)).second) {
            continue;
          }
          matches.push_back(new MethodCallSelection(expr_params, probe_candidates[j].ranks, probe_candidates[j].details,
                                                    probe_candidates[j].closeness));
          match_bounds.push_back(i);
          match_names.push_back(probe_candidates[j].name);
          match_methods.push_back(std::make_pair(probe_candidates[j].method, probe_candidates[j].lib_method));
        }
        probe_candidates.clear();
      }
      unbound_generic_errors = kept_errors;
      defer_to_library_parent = false;

      // The method chosen among them all is the one called, and not only its
      // bound: the bound chose again among its own, and with 'Pick(Int,
      // Creature, Mammal)' and 'Pick(Int, Mammal, Creature)' in one bound and
      // 'Pick(Int, Animal, Mammal)' in the other, which beats the first, the
      // first was called for two Dogs. Where none is chosen among them all,
      // the call is the first bound's that has one no other beats, and that
      // bound chooses among those.
      const std::vector<MethodCallSelection*> listed = matches;
      MethodCallSelector selector(method_call, matches);
      selector.GetSelection();
      calling_params->SetExpressions(expr_params);
      MethodCallSelection* chosen = selector.GetChosen();
      // None is chosen among them all: the bound written first decided,
      // 'Pick(Mammal, Creature)' for 'T : Ba & Bb' and 'Pick(Creature,
      // Mammal)' for 'T : Bb & Ba', where one class with both methods
      // refuses the call. It is refused. (Where a lambda written without its
      // type still waits for its method it is the first bound, as before.)
      if(!chosen && !untyped_lambda && (selector.IsTied() || selector.IsAmbiguous())) {
        TiedMethods tied;
        for(size_t i = 0; i < listed.size(); ++i) {
          if(listed[i]->IsValid() && (match_methods[i].first || match_methods[i].second)) {
            tied.push_back(match_methods[i]);
          }
        }
        if(tied.size() > 1 && selector.IsAmbiguous()) {
          std::vector<std::wstring> names;
          for(size_t i = 0; i < tied.size(); ++i) {
            names.push_back(tied[i].first ? tied[i].first->GetUserName() : tied[i].second->GetUserName());
          }
          ProcessAmbiguousCall(method_call, names);
        }
        else if(tied.size() > 1) {
          ProcessTiedCall(method_call, tied);
        }
      }
      size_t chosen_bound = taking.size();
      for(size_t i = 0; i < listed.size(); ++i) {
        if(chosen ? listed[i] == chosen : listed[i]->IsValid()) {
          chosen_bound = match_bounds[i];
          break;
        }
      }
      if(chosen_bound < taking.size()) {
        bound_choice_call = method_call;
        bound_choice_names.clear();
        for(size_t i = 0; i < listed.size(); ++i) {
          if(match_bounds[i] == chosen_bound && (chosen ? listed[i] == chosen : listed[i]->IsValid())) {
            bound_choice_names.insert(match_names[i]);
          }
        }
        klass = taking[chosen_bound].first;
        lib_klass = taking[chosen_bound].second;
        return;
      }
    }
  }

  bool named = false;
  if(BoundTakesCall(klass, klass ? nullptr : lib_klass, method_call, named)) {
    return;
  }
  // (arguments written by name are compared here in the order written, not
  // the parameters': 'f()[0]->Pick(s: "x", n: 7)' for a 'Pick(n : Int, s :
  // String)' of the first bound, which took it, went on to the second)
  if(first_bound_first && named && method_call->GetCallingParameters()->HasNames()) {
    return;
  }

  Class* named_klass = nullptr; LibraryClass* named_lib_klass = nullptr;
  bool any_named = named;
  for(size_t i = 0; i < others.size(); ++i) {
    Class* bound_klass = nullptr; LibraryClass* bound_lib_klass = nullptr;
    if(!GetProgramOrLibraryClass(others[i], bound_klass, bound_lib_klass)) {
      continue;
    }
    bool bound_named = false;
    if(BoundTakesCall(bound_klass, bound_lib_klass, method_call, bound_named)) {
      klass = bound_klass;
      lib_klass = bound_lib_klass;
      return;
    }
    if(bound_named && !any_named) {
      any_named = true;
      named_klass = bound_klass;
      named_lib_klass = bound_lib_klass;
    }
  }

  if(named_klass || named_lib_klass) {
    klass = named_klass;
    lib_klass = named_lib_klass;
  }
}

/****************************
 * A private method may take an 'out' type parameter, or give an 'in' one: a
 * 'Set(v : T)' the constructor calls is no way in for anyone else. It would
 * be one from the class's own code on another instance, 'other->Set(a)' with
 * 'other' a Src<Animal> that is a Src<Dog>, so such a method is called on
 * this instance only. Returns false, with the error given, for a call that
 * is not.
 ****************************/
bool ContextAnalyzer::SelfOnlyCall(MethodCall* method_call, Method* method)
{
  if(!SelfOnlyRefuses(method_call, method)) {
    return true;
  }

  ProcessError(static_cast<Expression*>(method_call), L"Private method '" + method->GetUserName() +
               L"' takes or returns an 'out' or 'in' type parameter against its side, so it is called on this instance only: '" +
               method_call->GetMethodName() + L"(..)'");
  return false;
}

/****************************
 * Whether a call is one SelfOnlyCall refuses, with nothing reported: such a
 * method is no candidate where another takes the call (ResolveMethodCall)
 ****************************/
bool ContextAnalyzer::SelfOnlyRefuses(MethodCall* method_call, Method* method)
{
  if(!method || method->GetMethodType() != PRIVATE_METHOD || method->IsStatic() || !method->GetClass() || !method->GetClass()->HasGenerics()) {
    return false;
  }

  variance_probe = true;
  variance_probe_hit = false;
  const std::vector<Declaration*> declarations = method->GetDeclarations()->GetDeclarations();
  for(size_t i = 0; i < declarations.size(); ++i) {
    if(declarations[i]->GetEntry()) {
      CheckVariancePlace(declarations[i]->GetEntry()->GetType(), -1, method, method->GetClass());
    }
  }
  CheckVariancePlace(method->GetReturn(), 1, method, method->GetClass());
  variance_probe = false;
  if(!variance_probe_hit) {
    return false;
  }

  const bool on_self = (method_call->IsUnqualified() || method_call->GetVariableName() == L"@self") && current_method &&
    !current_method->IsStatic() && !method_call->GetVariable();
  return !on_self;
}

/****************************
 * Where a class's 'out' and 'in' type parameters stand in a method. An 'out'
 * parameter is only given out (a return type), an 'in' parameter only taken
 * (a parameter type); as a type argument it keeps its place under 'out',
 * changes it under 'in', and has none under a parameter that is neither. A
 * function type's parameters change place. Without this a Src<Dog> passed as
 * a Src<Animal> was handed a Cat through a 'Put(v : T)', and the Dog read
 * back was that Cat.
 *
 * 'place' is 1 where a value is given out, -1 where one is taken, 0 where it
 * is both.
 ****************************/
void ContextAnalyzer::CheckVariancePlace(Type* type, int place, Method* method, Class* klass)
{
  if(!type) {
    return;
  }

  if(type->GetType() == FUNC_TYPE) {
    const std::vector<Type*> func_params = type->GetFunctionParameters();
    for(size_t i = 0; i < func_params.size(); ++i) {
      CheckVariancePlace(func_params[i], -place, method, klass);
    }
    CheckVariancePlace(type->GetFunctionReturn(), place, method, klass);
    return;
  }

  if(type->GetType() != CLASS_TYPE) {
    return;
  }

  // An array is read and written by whoever holds it: 'Get() ~ T[]' of a
  // Leaky<Dog> seen as a Leaky<Animal> hands out the Dog[] as an Animal[],
  // and a Cat is stored in it. So nothing in an array's type has a side.
  if(type->GetDimension() > 0) {
    place = 0;
  }

  const std::wstring name = type->GetClassGeneric().empty() ? type->GetName() : type->GetClassGeneric();
  Class* generic_class = klass->GetGenericClass(name);
  if(generic_class) {
    const GenericVariance variance = generic_class->GetVariance();
    if(variance_probe) {
      variance_probe_hit = variance_probe_hit || (variance == GENERIC_COVARIANT && place != 1) || (variance == GENERIC_CONTRAVARIANT && place != -1);
      return;
    }
    if(variance == GENERIC_COVARIANT && place != 1) {
      ProcessError(method, place == 0 ?
                   L"Type parameter '" + name + L"' is declared 'out': in '" + method->GetUserName() + L"' it is in an array, or the type argument of a class, that both takes and returns it" :
                   L"Type parameter '" + name + L"' is declared 'out' and can only be returned: '" + method->GetUserName() + L"' takes it");
    }
    else if(variance == GENERIC_CONTRAVARIANT && place != -1) {
      ProcessError(method, place == 0 ?
                   L"Type parameter '" + name + L"' is declared 'in': in '" + method->GetUserName() + L"' it is in an array, or the type argument of a class, that both takes and returns it" :
                   L"Type parameter '" + name + L"' is declared 'in' and can only be a parameter: '" + method->GetUserName() + L"' returns it");
    }
    return;
  }

  if(!type->HasGenerics()) {
    return;
  }

  Type* named_type = TypeFactory::Instance()->MakeType(CLASS_TYPE, type->GetName());
  Class* named_klass = nullptr; LibraryClass* named_lib_klass = nullptr;
  if(!ResolveClassEnumType(named_type, klass) || !GetProgramOrLibraryClass(named_type, named_klass, named_lib_klass)) {
    return;
  }

  const std::vector<Type*> type_args = type->GetGenerics();
  for(size_t i = 0; i < type_args.size(); ++i) {
    GenericVariance variance = GENERIC_INVARIANT;
    if(named_klass && i < named_klass->GetGenericClasses().size()) {
      variance = named_klass->GetGenericClasses()[i]->GetVariance();
    }
    else if(named_lib_klass && i < named_lib_klass->GetGenericClasses().size()) {
      variance = named_lib_klass->GetGenericClasses()[i]->GetVariance();
    }
    CheckVariancePlace(type_args[i], variance == GENERIC_COVARIANT ? place : variance == GENERIC_CONTRAVARIANT ? -place : 0, method, klass);
  }
}

/****************************
 * Analyzes a new array method
 * call
 ****************************/
void ContextAnalyzer::AnalyzeNewArrayCall(MethodCall* method_call, const int depth)
{
  Class* generic_class = current_class->GetGenericClass(method_call->GetEvalType()->GetName());
  if(generic_class && generic_class->HasGenericInterface() && method_call->GetEvalType()) {
    const int dimension = method_call->GetEvalType()->GetDimension();
    // (a copy that keeps which parameter it is: 'T->New[n]' is an array of T)
    Type* bound_type = TypeFactory::Instance()->MakeType(generic_class->GetGenericInterface());
    bound_type->SetScopeGeneric(generic_class->GetName());
    method_call->SetEvalType(bound_type, false);
    method_call->GetEvalType()->SetDimension(dimension);
  }
  else if(!method_call->GetArrayTypeParameter().empty() && method_call->GetEvalType()) {
    method_call->GetEvalType()->SetScopeGeneric(method_call->GetArrayTypeParameter());
  }

  // get parameters
  ExpressionList* call_params = method_call->GetCallingParameters();
  AnalyzeExpressions(call_params, depth + 1);
  // check indexes
  std::vector<Expression*> expressions = call_params->GetExpressions();
  if(expressions.size() == 0) {
    ProcessError(static_cast<Expression*>(method_call), L"Empty array index");
  }
  else if(expressions.size() > 8) {
    ProcessError(static_cast<Expression*>(method_call), L"Array dimensions cannot exceed 8");
  }

  // TODO: check for dimension size of 1, looking at type
  // a copy of an array: an indexed variable is a size, not a source (IsArrayCopySource)
  else if(method_call->GetEvalType() && expressions.size() == 1 && IsArrayCopySource(expressions[0]) && expressions[0]->GetEvalType()->GetDimension() == 1) {
    Type* left_type = expressions[0]->GetEvalType();
    Type* right_type = method_call->GetEvalType();

    if(left_type->GetType() != right_type->GetType()) {
      ProcessError(static_cast<Expression*>(method_call), L"Invalid array parameter type");
    }
  }
  else {
    // validate array parameters
    for(size_t i = 0; i < expressions.size(); ++i) {
      Expression* expression = expressions[i];
      Type* type = GetExpressionType(expression, depth + 1);
      if(type && IsWholeArray(expression)) {
        ProcessError(expression, L"An array is not a size: expected a Byte, Char, Int or Enum value\n\tTo copy an array, put it in a variable and give that variable alone");
      }
      else if(type) {
        switch(type->GetType()) {
        case BYTE_TYPE:
        case CHAR_TYPE:
        case INT_TYPE:
          break;

        case CLASS_TYPE:
          if(!IsEnumExpression(expression)) {
            ProcessError(expression, L"Array index type must be an Integer, Char, Byte or Enum");
          }
          break;

        default:
          ProcessError(expression, L"Array index type must be an Integer, Char, Byte or Enum");
          break;
        }
      }
    }
  }

  // generic array type
  if(method_call->HasConcreteTypes() && method_call->GetEvalType()) {
    Class* generic_klass = nullptr; LibraryClass* generic_lib_klass = nullptr;
    if(GetProgramOrLibraryClass(method_call->GetEvalType(), generic_klass, generic_lib_klass)) {
      const std::vector<Type*> concrete_types = GetConcreteTypes(method_call);
      if(generic_klass) {
        const std::vector<Class*> generic_classes = generic_klass->GetGenericClasses();
        if(concrete_types.size() == generic_classes.size()) {
          method_call->GetEvalType()->SetGenerics(concrete_types);
          // held to the class's parameters, as a declaration of the array is:
          // 'Tagged->New[2]<Dog>' was made for a 'Tagged<T : Named>' and a Dog
          // that is not Named
          ValidateGenericConcreteMapping(concrete_types, generic_klass, static_cast<Expression*>(method_call));
        }
        else {
          if(concrete_types.empty()) {
            for(const auto& generic_class : generic_classes) {
              const std::wstring generic_name = generic_class->GetName();
              if(!HasProgramOrLibraryClass(generic_name)) {
                ProcessError(static_cast<Expression*>(method_call), L"Invalid concrete type");
              }
            }
          }
          else {
            ProcessError(static_cast<Expression*>(method_call), L"Generic to concrete size mismatch");
          }
        }
      }
      else {
        const std::vector<LibraryClass*> generic_classes = generic_lib_klass->GetGenericClasses();
        if(concrete_types.size() == generic_classes.size()) {
          method_call->GetEvalType()->SetGenerics(concrete_types);
          for(size_t i = 0; i < concrete_types.size(); ++i) {
            ResolveClassEnumType(concrete_types[i]);
          }
          ValidateGenericConcreteMapping(concrete_types, generic_lib_klass, static_cast<Expression*>(method_call));
        }
        else {
          if(concrete_types.empty()) {
            for(const auto& generic_class : generic_classes) {
              const std::wstring generic_name = generic_class->GetName();
              if(!HasProgramOrLibraryClass(generic_name)) {
                ProcessError(static_cast<Expression*>(method_call), L"Invalid concrete type");
              }
            }
          }
          else {
            ProcessError(static_cast<Expression*>(method_call), L"Generic to concrete size mismatch");
          }
        }
      }
    }
  }
}

/*********************************
 * Analyzes a parent method call
 *********************************/
void ContextAnalyzer::AnalyzeParentCall(MethodCall* method_call, const int depth)
{
  // get parameters
  ExpressionList* call_params = method_call->GetCallingParameters();
  AnalyzeExpressions(call_params, depth + 1);

  // 'Parent(...)' runs a parent constructor on the current instance, which a function does not have
  if(current_method && current_method->IsStatic()) {
    ProcessError(static_cast<Expression*>(method_call), L"'Parent(...)' needs the current instance and cannot be called from a function");
    return;
  }

  Class* parent = current_class->GetParent();
  if(parent) {
    std::wstring encoding;
    AnalyzeMethodCall(parent, method_call, false, encoding, depth);
  }
  else {
    LibraryClass* lib_parent = current_class->GetLibraryParent();
    if(lib_parent) {
      std::wstring encoding;
      AnalyzeMethodCall(lib_parent, method_call, false, encoding, true, depth);
    }
    else {
      ProcessError(static_cast<Expression*>(method_call), L"Class has no parent");
    }
  }
}

/****************************
 * Analyzes a method call
 ****************************/
void ContextAnalyzer::AnalyzeExpressionMethodCall(Expression* expression, const int depth)
{
  MethodCall* method_call = expression->GetMethodCall();
  if(!method_call) {
    return;
  }

  // The call that takes a chain as its argument, and the operator, assignment or test that reads its
  // type, come here for each link that has been analyzed before. Analyzing a link analyzes its arguments,
  // so 'a->B()->C(a->B()->C(..))' cost a multiple of the level inside it at every level: a builder's
  // calls nested six deep did not finish.
  if(IsLinkSettled(expression, method_call)) {
    // a 'Get()' put after the link to read a holder's value
    if(settled_links[method_call].next != method_call->GetMethodCall()) {
      settled_links[method_call].next = method_call->GetMethodCall();
      ++nested_call_depth;
      AnalyzeExpressionMethodCall(static_cast<Expression*>(method_call), depth + 1);
      --nested_call_depth;
    }
    RogueReturn(method_call);
    return;
  }

  CheckStack(static_cast<Expression*>(method_call));
  AnalyzeChainLink(expression, method_call, depth);
  if(method_call->GetCallType() != ENUM_CALL) {
    SettleLink(expression, method_call);
  }
}

/****************************
 * What a type is, for IsLinkSettled: a Type
 * is changed in place when its name is resolved
 ****************************/
static void AppendTypeKey(Type* type, std::wstring& key)
{
  if(!type) {
    key += L'-';
    return;
  }

  key += std::to_wstring((int)type->GetType()) + L':' + std::to_wstring(type->GetDimension()) + L':' + type->GetName() + L':' + type->GetMethodGeneric() + L':' + type->GetClassGeneric();
  for(Type* generic : type->GetGenerics()) {
    key += L'<';
    AppendTypeKey(generic, key);
  }
  if(type->GetType() == FUNC_TYPE) {
    for(Type* parameter : type->GetFunctionParameters()) {
      key += L'(';
      AppendTypeKey(parameter, key);
    }
    key += L')';
    AppendTypeKey(type->GetFunctionReturn(), key);
  }
}

/****************************
 * What the analysis of a link of a call
 * chain starts from and what it leaves: if
 * none of it has changed, another analysis
 * would find what the last one did.
 ****************************/
PARSER_NO_INLINE std::wstring ContextAnalyzer::LinkKey(Expression* expression, MethodCall* method_call)
{
  std::wstring key;
  AppendTypeKey(expression->GetEvalType(), key);
  key += L'|';
  AppendTypeKey(expression->GetCastType(), key);
  key += L'|';
  AppendTypeKey(expression->GetTypeOf(), key);
  key += L'|';
  AppendTypeKey(method_call->GetEvalType(), key);
  key += L'|';
  AppendTypeKey(method_call->GetCastType(), key);
  key += L'|';
  AppendTypeKey(method_call->GetTypeOf(), key);

  return key;
}

PARSER_NO_INLINE bool ContextAnalyzer::IsLinkSettled(Expression* expression, MethodCall* method_call)
{
  std::unordered_map<MethodCall*, SettledLink>::iterator found = settled_links.find(method_call);
  if(found == settled_links.end()) {
    return false;
  }

  const SettledLink& link = found->second;
  ExpressionList* arguments = method_call->GetCallingParameters();
  return link.receiver == expression && link.method == current_method && link.lambda == capture_lambda &&
    (arguments ? link.arguments == arguments->GetExpressions() : link.arguments.empty()) && link.key == LinkKey(expression, method_call);
}

PARSER_NO_INLINE void ContextAnalyzer::SettleLink(Expression* expression, MethodCall* method_call)
{
  SettledLink& link = settled_links[method_call];
  link.receiver = expression;
  link.next = method_call->GetMethodCall();
  link.method = current_method;
  link.lambda = capture_lambda;
  link.arguments = method_call->GetCallingParameters() ? method_call->GetCallingParameters()->GetExpressions() : std::vector<Expression*>();
  link.key = LinkKey(expression, method_call);
}

/****************************
 * Analyzes a link of a call chain,
 * and the links after it
 ****************************/
void ContextAnalyzer::AnalyzeChainLink(Expression* expression, MethodCall* method_call, const int depth)
{
  if(method_call) {
    if(method_call->GetCallType() == ENUM_CALL) {
      if(expression->GetExpressionType() == METHOD_CALL_EXPR) {
        AnalyzeEnumCall(static_cast<MethodCall*>(expression), false, depth + 1);
      }
      else {
        ProcessError(static_cast<Expression*>(method_call), L"Invalid enum reference");
      }
    }
    // 'F(a)(b)': call the function value the previous link returned
    else if(method_call->IsCurriedCall()) {
      AnalyzeCurriedCall(expression, method_call, depth);
    }
    else {
      // a hole of a prompt literal is checked before the call that fills it
      if(method_call->GetPromptHole()) {
        AnalyzePromptHole(method_call, depth);
      }

      // track rouge return
      ++nested_call_depth;

      // a subscript on THIS link's result; the first link's is handled by
      // AnalyzeMethodCall, which later links do not pass through
      AnalyzeCallIndices(method_call, depth);

      std::wstring encoding;
      Class* klass = nullptr;
      LibraryClass* lib_klass = nullptr;

      // check expression class
      bool is_enum_call = false;
      if(!AnalyzeExpressionMethodCall(expression, encoding, klass, lib_klass, is_enum_call) && !AnalyzeExpressionMethodCall(method_call, encoding, klass, lib_klass, is_enum_call)) {
          ProcessError(static_cast<Expression*>(method_call), L"Invalid class type or assignment");
      }
      method_call->SetEnumCall(is_enum_call);
      SelectBoundClass(expression->GetCastType() ? expression->GetCastType() : expression->GetEvalType(), method_call, klass, lib_klass,
                       expression->GetExpressionType() == METHOD_CALL_EXPR && static_cast<MethodCall*>(expression)->GetCallIndices() &&
                       !expression->GetCastType());
      // a call on a cast value, '(b)->As(Cell<Dog>)->Get()' or 'v->Get(0)->As(Cell<Dog>)->Get()', is on
      // what the cast says: its type arguments are the receiver's
      if(expression->GetCastType() && expression->GetCastType()->GetType() == CLASS_TYPE && expression->GetCastType()->HasGenerics() &&
         expression->GetCastType()->GetDimension() == 0 && !IsReceiverCast(expression)) {
        method_call->SetReceiverGenerics(expression->GetCastType()->GetGenerics());
      }

      // check for Try()/Otherwise() intrinsics before normal method resolution
      if(method_call->GetCallType() == METHOD_CALL) {
        const std::wstring mthd_name = method_call->GetMethodName();
        const bool has_params = method_call->GetCallingParameters() != nullptr;
        const size_t param_count = has_params ? method_call->GetCallingParameters()->GetExpressions().size() : 0;

        if(mthd_name == L"Try" && has_params && param_count == 0) {
          AnalyzeTryIntrinsic(method_call, expression, depth);
          --nested_call_depth;
          RogueReturn(method_call);
          return;
        }

        if(mthd_name == L"Otherwise" && has_params && param_count == 1) {
          AnalyzeOtherwiseIntrinsic(method_call, expression, depth);
          --nested_call_depth;
          RogueReturn(method_call);
          return;
        }
      }

      // check methods
      if(klass) {
        AnalyzeMethodCall(klass, method_call, true, encoding, depth);
      }
      else if(lib_klass) {
        AnalyzeMethodCall(lib_klass, method_call, true, encoding, false, depth);
      }
      else {
        if(expression->GetEvalType()) {
          std::wstring error_msg;

          if(!expression->GetEvalType()->GetName().empty()) {
            error_msg = L"Undefined class reference: '" + expression->GetEvalType()->GetName();
          }
          else if(expression->GetExpressionType() == METHOD_CALL_EXPR) {
            MethodCall* cls_method = static_cast<MethodCall*>(expression);

            std::wstring cls_name;
            if(cls_method->GetMethod()) {
              cls_name = cls_method->GetMethod()->GetClass()->GetName() + L"->";
            }
            else if(cls_method->GetLibraryMethod()) {
              cls_name = cls_method->GetLibraryMethod()->GetLibraryClass()->GetName() + L"->";
            }

            error_msg = L"Undefined function/method call: '" + cls_name + cls_method->GetMethodName() + L"(..)'";
          }
          ProcessError(static_cast<Expression*>(method_call), error_msg + L"\n\tIf external reference to generic ensure it has been typed");
        }
        else {
          ProcessError(static_cast<Expression*>(method_call), L"Undefined class reference.\n\tIf external reference to generic ensure it has been typed");
        }
      }

      // `h->Find("a")->TypeOf(IntRef)`: the call's value is the Bool the check
      // pushes, not the call's return type. Left as the return type, `b := ...`
      // declared b a String/IntRef and `b->PrintLine()` crashed on the Bool.
      if(method_call->GetTypeOf()) {
        AnalyzeCast(method_call, depth + 1);
      }
      else {
        CheckConversion(method_call);
      }

      AnalyzeLinkCast(method_call, depth + 1);

      // check for rouge return
      --nested_call_depth;
      RogueReturn(method_call);
    }
  }
}

/****************************
 * A hole of a prompt literal, '{name}' or '{name : Type}', lowered by the parser
 * to 'Slot("name", name)' (docs/design/AGENT_SYNTAX.md). The variable must exist
 * and hold a String, Int, Float, Bool, Char or Byte, and a declared type must be
 * the variable's type exactly. An error is reported at the hole; the value is
 * then replaced by an empty string, so the call resolves and the holes after it
 * are still checked.
 ****************************/
void ContextAnalyzer::AnalyzePromptHole(MethodCall* method_call, const int depth)
{
  ExpressionList* arguments = method_call->GetCallingParameters();
  if(!arguments || arguments->GetExpressions().size() != 2 || arguments->GetExpressions()[1]->GetExpressionType() != VAR_EXPR) {
    return;
  }
  Variable* variable = static_cast<Variable*>(arguments->GetExpressions()[1]);
  const std::wstring name = variable->GetName();

  AnalyzeExpression(variable, depth + 1);
  Type* type = variable->GetEvalType();

  // a name that is not declared has been reported as that, and has no type to check
  bool valid = false;
  if(type && type->GetType() != VAR_TYPE) {
    // what the hole's value is: 2 String, 3 Int, 4 Float, 5 Bool, 6 Char, 7 Byte, as MethodCall::GetPromptHole
    int found = 0;
    if(type->GetDimension() == 0) {
      switch(type->GetType()) {
      case CLASS_TYPE:
        found = (type->GetName() == L"System.String" || type->GetName() == L"String") ? 2 : 0;
        break;
      case INT_TYPE: found = 3; break;
      case FLOAT_TYPE: found = 4; break;
      case BOOLEAN_TYPE: found = 5; break;
      case CHAR_TYPE: found = 6; break;
      case BYTE_TYPE: found = 7; break;
      default: break;
      }
    }

    static const wchar_t* const names[] = { L"", L"", L"String", L"Int", L"Float", L"Bool", L"Char", L"Byte" };
    const int declared = method_call->GetPromptHole();
    if(!found) {
      ProcessError(static_cast<Expression*>(method_call), L"The prompt hole '{" + name + L"}' cannot take '" + name + L"', which is " + DescribeType(type) +
                   L": a hole takes a String, Int, Float, Bool, Char or Byte\n\tPut the text to send in a String variable first, then name that variable in the hole");
    }
    else if(declared > 1 && declared != found) {
      ProcessError(static_cast<Expression*>(method_call), L"The prompt hole '{" + name + L" : " + names[declared] + L"}' declares " + names[declared] +
                   L", but '" + name + L"' is " + DescribeType(type));
    }
    else {
      valid = true;
    }
  }

  if(!valid) {
    arguments->SetExpression(TreeFactory::Instance()->MakeCharacterString(variable->GetFileName(), variable->GetLineNumber(), variable->GetLinePosition(), L"", true), 1);
  }
}

void ContextAnalyzer::RogueReturn(MethodCall* method_call)
{
  // test if call is mapped to method
  if(!nested_call_depth && !in_assignment && !in_return && !expression_depth && method_call) {
    // get the last method call
    while(method_call->GetMethodCall()) {
      method_call = method_call->GetMethodCall();
    }

    if(method_call->GetCallType() == ENUM_CALL) {
      method_call->SetRougeReturn(instructions::INT_TYPE);
      return;
    }

    Type* rtrn = nullptr;
    if(method_call->GetMethod()) {
      rtrn = method_call->GetMethod()->GetReturn();
    }
    else if(method_call->GetLibraryMethod()) {
      rtrn = method_call->GetLibraryMethod()->GetReturn();
    }
    else if(method_call->IsFunctionalCall()) {
      rtrn = method_call->GetFunctionalEntry()->GetType()->GetFunctionReturn();
    }

    if(rtrn && rtrn->GetType() != frontend::NIL_TYPE) {
      if(rtrn->GetDimension() > 0) {
        method_call->SetRougeReturn(instructions::INT_TYPE);
        return;
      }
      else {
        // A discarded constructor call ('Foo->New();' as a statement) leaves
        // the new instance on the operand stack like any other object-returning
        // call and must be popped. Excluding NEW_INST_CALL here fell through to
        // NIL_TYPE, dropping the POP_INT, so the interpreter's operand stack
        // grew one slot per execution (a loop overflowed it and crashed).
        switch(rtrn->GetType()) {
        case frontend::BOOLEAN_TYPE:
        case frontend::BYTE_TYPE:
        case frontend::CHAR_TYPE:
        case frontend::INT_TYPE:
        case frontend::CLASS_TYPE:
          method_call->SetRougeReturn(instructions::INT_TYPE);
          return;

        case frontend::FLOAT_TYPE:
          method_call->SetRougeReturn(instructions::FLOAT_TYPE);
          return;

        case frontend::FUNC_TYPE:
          method_call->SetRougeReturn(instructions::FUNC_TYPE);
          return;

        default:
          break;
        }
      }

      method_call->SetRougeReturn(instructions::NIL_TYPE);
    }
  }
}

/*********************************
 * Analyzes a method call.  This
 * is method call within the source
 * program.
 *********************************/
Class* ContextAnalyzer::AnalyzeProgramMethodCall(MethodCall* method_call, std::wstring &encoding, const int depth)
{
  Class* klass = nullptr;

  // method within the same class
  const std::wstring variable_name = method_call->GetVariableName();
  if(method_call->GetMethodName().size() == 0) {
    klass = SearchProgramClasses(current_class->GetName());
  }
  else {
    // external method
    SymbolEntry* entry = GetEntry(method_call, variable_name, depth);
    if(entry && entry->GetType() && entry->GetType()->GetType() == CLASS_TYPE) {
      if(entry->GetType()->GetDimension() > 0 &&
        (!method_call->GetVariable() ||
         !method_call->GetVariable()->GetIndices())) {
        klass = program->GetClass(BASE_ARRAY_CLASS_ID);
        encoding = L"o.System.Base";
        for(int i = 0; i < entry->GetType()->GetDimension(); ++i) {
          encoding += L"*";
        }
        encoding += L",";

      }
      else if(method_call->GetVariable() && method_call->GetVariable()->GetCastType() &&
              method_call->GetVariable()->GetCastType()->GetType() == CLASS_TYPE) {
        klass = SearchProgramClasses(method_call->GetVariable()->GetCastType()->GetName());
      }
      else {
        klass = SearchProgramClasses(entry->GetType()->GetName());
        // a method of another bound of the variable's type parameter; a
        // library's leaves this null, for AnalyzeLibraryMethodCall
        LibraryClass* bound_lib_klass = klass ? nullptr : SearchLibraryClasses(entry->GetType()->GetName(), program->GetLibUses(current_class->GetFileName()));
        SelectBoundClass(entry->GetType(), method_call, klass, bound_lib_klass);
      }
    }
    // static method call; a variable, of whatever type, is not the class that has its name
    if(!klass && !entry) {
      klass = SearchProgramClasses(variable_name);
    }
  }

  if(method_call->GetCastType() && method_call->GetCastType()->GetType() == CLASS_TYPE) {
    AnalyzeVariableCast(method_call->GetCastType(), method_call);
  }

  return klass;
}

/*********************************
 * Analyzes a method call.  This
 * is method call within a linked
 * library
 *********************************/
LibraryClass* ContextAnalyzer::AnalyzeLibraryMethodCall(MethodCall* method_call, std::wstring &encoding, const int depth)
{
  LibraryClass* klass = nullptr;
  const std::wstring variable_name = method_call->GetVariableName();

  // external method
  SymbolEntry* entry = GetEntry(method_call, variable_name, depth);
  if(entry && entry->GetType() && entry->GetType()->GetType() == CLASS_TYPE) {
    // array type
    if(entry->GetType()->GetDimension() > 0 &&
      (!method_call->GetVariable() ||
       !method_call->GetVariable()->GetIndices())) {

      enum_array_receiver = HasProgramOrLibraryEnum(entry->GetType()->GetName()) ? entry->GetType()->GetName() : L"";
      klass = SearchLibraryClasses(BASE_ARRAY_CLASS_ID, program->GetLibUses(current_class->GetFileName()));
      encoding = L"o.System.Base";
      for(int i = 0; i < entry->GetType()->GetDimension(); ++i) {
        encoding += L"*";
      }
      encoding += L",";
    }
    // cast type
    else if(method_call->GetVariable() && method_call->GetVariable()->GetCastType() &&
            method_call->GetVariable()->GetCastType()->GetType() == CLASS_TYPE) {
      klass = SearchLibraryClasses(method_call->GetVariable()->GetCastType()->GetName(),
                                           program->GetLibUses(current_class->GetFileName()));
      method_call->SetTypes(entry->GetType());
    }
    else {
      klass = SearchLibraryClasses(entry->GetType()->GetName(), program->GetLibUses(current_class->GetFileName()));
      if(klass) {
        // a method of another bound of the variable's type parameter
        Class* bound_klass = nullptr;
        SelectBoundClass(entry->GetType(), method_call, bound_klass, klass);
      }
      if(!klass && current_class->HasGenerics()) {
        Class* generic_class = current_class->GetGenericClass(entry->GetType()->GetName());
        if(generic_class) {
          return SearchLibraryClasses(L"System.Base", program->GetLibUses(current_class->GetFileName()));
        }
      }
    }
  }
  // static method call; a variable, of whatever type, is not the class that has its name
  if(!klass && !entry) {
    klass = SearchLibraryClasses(variable_name, program->GetLibUses(current_class->GetFileName()));
  }

  if(method_call->GetCastType() && method_call->GetCastType()->GetType() == CLASS_TYPE) {
    AnalyzeVariableCast(method_call->GetCastType(), method_call);
  }

  return klass;
}

/*********************************
 * The types analysis has given
 * each argument (at the end of its
 * call chain), and their return
 *********************************/
std::vector<ContextAnalyzer::ArgumentTypes> ContextAnalyzer::SaveArgumentTypes(const std::vector<Expression*> &arguments)
{
  std::vector<ArgumentTypes> saved;
  for(size_t i = 0; i < arguments.size(); ++i) {
    Expression* last = arguments[i];
    while(last && last->GetMethodCall()) {
      last = last->GetMethodCall();
    }
    if(last) {
      ArgumentTypes types;
      types.expression = last;
      last->GetTypeState(types.base_type, types.eval_type, types.cast_type);
      types.to_class = last->GetToClass();
      types.to_lib_class = last->GetToLibraryClass();
      types.to_type = last->GetToType();
      saved.push_back(types);
    }
  }

  return saved;
}

void ContextAnalyzer::RestoreArgumentTypes(const std::vector<ArgumentTypes> &saved)
{
  for(size_t i = 0; i < saved.size(); ++i) {
    saved[i].expression->SetTypeState(saved[i].base_type, saved[i].eval_type, saved[i].cast_type);
    saved[i].expression->SetToClass(saved[i].to_class);
    saved[i].expression->SetToLibraryClass(saved[i].to_lib_class);
    saved[i].expression->SetToType(saved[i].to_type);
  }
}

/*********************************
 * A holder variable passed for a
 * primitive parameter: the argument
 * becomes the call that reads its
 * value. (A call's result is
 * unboxed in place.)
 *********************************/
void ContextAnalyzer::UnboxedArgument(MethodCall* method_call, const size_t index, Expression* argument, Type* parameter, Expression* unboxed)
{
  if(!unboxed || !argument || !parameter || parameter->GetDimension() > 0 || argument->GetExpressionType() != VAR_EXPR ||
     unboxed == argument) {
    return;
  }

  switch(parameter->GetType()) {
  case BOOLEAN_TYPE:
  case BYTE_TYPE:
  case CHAR_TYPE:
  case INT_TYPE:
  case FLOAT_TYPE:
    break;

  default:
    return;
  }

  std::vector<Expression*> arguments = method_call->GetCallingParameters()->GetExpressions();
  if(index < arguments.size() && arguments[index] == argument) {
    arguments[index] = unboxed;
    method_call->GetCallingParameters()->SetExpressions(arguments);
  }
}

/*********************************
 * Resolve method call parameter
 *********************************/
int ContextAnalyzer::MatchCallingParameter(Expression* calling_param, Type* method_type, Class* klass,
                                           LibraryClass* lib_klass, const int depth)
{
  // get calling type
  Type* calling_type = GetExpressionType(calling_param, depth + 1);

  // determine if there's a mapping from calling type to method type
  if(calling_type && method_type) {
    // processing an array
    if(!IsScalar(calling_param)) {
      if(calling_type->GetType() == method_type->GetType()) {
        // An array of a type parameter is the array of no class: the 'H[]'
        // of a 'Vector<H>' was an exact match for a 'Compare[]' or a 'Base[]'
        // parameter, taken before a method with a 'T[]' of its own, and by
        // name it is the method meant only where no other takes the call.
        if(calling_type->GetType() == CLASS_TYPE && calling_type->GetDimension() == method_type->GetDimension() &&
           !TypeParameterName(calling_type).empty() && !method_type->HasMethodGeneric() && method_type->GetClassGeneric().empty() &&
           method_type->GetScopeGeneric().empty()) {
          Type* to_type = TypeFactory::Instance()->MakeType(CLASS_TYPE, method_type->GetName());
          Class* to_klass = nullptr; LibraryClass* to_lib_klass = nullptr;
          if(!IsRowTypeName(method_type->GetName()) && ResolveClassEnumType(to_type) && GetProgramOrLibraryClass(to_type, to_klass, to_lib_klass) &&
             !(to_klass && to_klass->IsGeneric() && current_class->GetGenericClass(method_type->GetName()))) {
            return klass || lib_klass ? MATCH_ARGUMENTS_DIFFER : -1;
          }
        }
        // class/enum arrays
        if(calling_type->GetType() == CLASS_TYPE &&
           IsClassEnumParameterMatch(calling_type, method_type) &&
           calling_type->GetDimension() == method_type->GetDimension()) {
          // An array of a generic is matched by its type arguments too, as one
          // value of it is below. Without this a Vector[]<String> matched a
          // Vector[]<IntRef> parameter: two methods that differ only there
          // could not be told apart, and the one picked was then refused for
          // the mismatch ("Incompatible generic type arguments").
          if((calling_type->HasGenerics() || method_type->HasGenerics()) &&
             !CheckGenericEqualTypes(calling_type, method_type, calling_param, true, false)) {
            return -1;
          }
          return 0;
        }
        // basic arrays
        else if(calling_type->GetDimension() == method_type->GetDimension()) {
          // An array of a class passed to a function value (no class: a call
          // by name has its own check afterwards). It was taken whatever its
          // class: a Cat[] for a Dog[] parameter, and a Src[]<Dog> of a
          // program's own Src for a Src[]<Animal>.
          //
          // In a call by name, an array of a program's own generic class with
          // other type arguments is no exact match either: 'L(Cell[]<Dog>)'
          // and 'L(Cell[]<Cat>)' both took a Cell[]<Cat>, the first declared
          // was chosen, and the call refused for it.
          if(calling_type->GetType() == CLASS_TYPE) {
            const bool by_name = klass || lib_klass;
            Type* from_type = TypeFactory::Instance()->MakeType(CLASS_TYPE, calling_type->GetName());
            Type* to_type = TypeFactory::Instance()->MakeType(CLASS_TYPE, method_type->GetName());
            Class* from_klass = nullptr; LibraryClass* from_lib_klass = nullptr;
            Class* to_klass = nullptr; LibraryClass* to_lib_klass = nullptr;
            if(!IsRowTypeName(calling_type->GetName()) && !IsRowTypeName(method_type->GetName()) &&
               ResolveClassEnumType(from_type) && ResolveClassEnumType(to_type) &&
               GetProgramOrLibraryClass(from_type, from_klass, from_lib_klass) && GetProgramOrLibraryClass(to_type, to_klass, to_lib_klass)) {
              if(from_type->GetName() != to_type->GetName()) {
                // (by name, an array of a class that is not the parameter's
                // or derived from it -- a Cat[] for a Dog[] -- is the method
                // meant only where no other takes the call: it was an exact
                // match, and of 'Pick(Dog[])' and 'Pick(Cat[])' the first
                // declared took the Cat[] and the call was refused)
                //
                // An array of a class derived from the parameter's is not
                // taken either: through the parameter another class could be
                // stored into it. An array literal is taken where each of its
                // elements is the parameter's class: nothing else holds it.
                if(ArrayLiteralFits(calling_param, to_type->GetName(), depth + 1)) {
                  return 1;
                }
                // (a function value has no later check by name, so a new
                // array of Base is taken here: see AnalyzeArrayClassCast)
                if(!by_name && IsNewBaseArray(calling_param, depth + 1)) {
                  return 1;
                }
                return by_name ? MATCH_ARGUMENTS_DIFFER : -1;
              }
              else if(calling_type->HasGenerics() && method_type->HasGenerics() &&
                      !CheckGenericEqualTypes(calling_type, method_type, calling_param, true, false)) {
                return by_name ? MATCH_ARGUMENTS_DIFFER : -1;
              }
            }
          }
          return 0;
        }
      }

      return -1;
    }
    else {
      // look for an exact match
      if(calling_type->GetType() != CLASS_TYPE && method_type->GetType() != CLASS_TYPE &&
         calling_type->GetType() != FUNC_TYPE && method_type->GetType() != FUNC_TYPE &&
         method_type->GetDimension() == 0 && calling_type->GetType() == method_type->GetType()) {
        return 0;
      }

      // Nil is a value of every array type, as it is of every class: a relative
      // match, so 'F(Nil)' with F(String[]) and F(Compare) is ambiguous, as it
      // is between two class parameters. Only a typed Nil variable bound before.
      if(calling_type->GetType() == NIL_TYPE && method_type->GetDimension() > 0) {
        return 1;
      }

      // looks for a relative match
      if(method_type->GetDimension() == 0) {
        switch(calling_type->GetType()) {
        case NIL_TYPE:
          if(method_type->GetType() == CLASS_TYPE) {
            return 1;
          }
          return -1;

        case BOOLEAN_TYPE:
          return method_type->GetType() == BOOLEAN_TYPE ? 0 : -1;

        case BYTE_TYPE:
        case CHAR_TYPE:
        case INT_TYPE:
        case FLOAT_TYPE:
          switch(method_type->GetType()) {
          case BYTE_TYPE:
          case CHAR_TYPE:
          case INT_TYPE:
          case FLOAT_TYPE:
            return 1;

          default:
            return -1;
          }

        case CLASS_TYPE: {
          if(method_type->GetType() == CLASS_TYPE) {
            // calculate exact match
            if(IsClassEnumParameterMatch(calling_type, method_type)) {
              if(calling_type->HasGenerics() || method_type->HasGenerics()) {
                // here the call argument (calling_type) is the source and the
                // method parameter (method_type) is the target, so left_is_target=false
                if(CheckGenericEqualTypes(calling_type, method_type, calling_param, true, false)) {
                  return 0;
                }
                return -1;
              }
              return 0;
            }
            // calculate relative match
            const std::wstring &from_klass_name = calling_type->GetName();
            Class* from_klass = SearchProgramClasses(from_klass_name);
            LibraryClass* from_lib_klass = SearchLibraryClasses(from_klass_name, program->GetLibUses(current_class->GetFileName()));

            const std::wstring &to_klass_name = method_type->GetName();
            Class* to_klass = SearchProgramClasses(to_klass_name);
            if(to_klass) {
              // The exact match above does not see a program class (it is left
              // to this one), so a program's own generic class is matched by
              // its name alone. A call by name says so afterwards, with the
              // two types ("Incompatible generic type arguments"); a function
              // value's call has no such check, and took a Cell<Cat> for its
              // Cell<Dog> parameter. (No class: it is a function value's.)
              //
              // With the same type arguments it is the exact match a library
              // class is; with other ones it stays a match that fits less
              // well. Both were 1 before, so of 'Take(Cell<Dog>)' and
              // 'Take(Cell<Cat>)' neither was picked and the call was refused.
              if(to_klass == from_klass && calling_type->HasGenerics() && method_type->HasGenerics()) {
                if(!CheckGenericEqualTypes(calling_type, method_type, calling_param, true, false)) {
                  return !klass && !lib_klass ? -1 : MATCH_ARGUMENTS_DIFFER;
                }
                return 0;
              }
              // (the class itself is the exact match a library's class is. It
              // was 1, as its parent is: of 'Mix(Src<Animal>, Dog)' and
              // 'Mix(Src<Dog>, Animal)' a program chose the second for a
              // Src<Dog> and a Dog, and from a library the first.)
              if(to_klass == from_klass && !calling_type->HasGenerics() && !method_type->HasGenerics()) {
                return 0;
              }
              return ValidDownCast(to_klass->GetName(), from_klass, from_lib_klass) || OtherBoundMeets(calling_type, to_klass->GetName()) ? 1 : -1;
            }

            LibraryClass* to_lib_klass = SearchLibraryClasses(to_klass_name, program->GetLibUses(current_class->GetFileName()));
            if(to_lib_klass) {
              return ValidDownCast(to_lib_klass->GetName(), from_klass, from_lib_klass) || OtherBoundMeets(calling_type, to_lib_klass->GetName()) ? 1 : -1;
            }
          }
          else if(method_type->GetType() == INT_TYPE) {
            // program
            if(program->GetEnum(calling_type->GetName()) ||
               SearchLibraryEnums(calling_type->GetName(), program->GetLibUses())) {
              return 1;
            }
          }

          // a holder for a primitive parameter is its value: an IntRef for an
          // Int (2), or for a Float once converted (3). It fits less well than
          // an argument that needs no unboxing.
          EntryType held;
          if(method_type->GetType() != CLASS_TYPE && method_type->GetType() != FUNC_TYPE && method_type->GetDimension() == 0 &&
             HolderPrimitive(calling_type, held) &&
             PrimitiveConverts(method_type->GetType(), held)) {
            return held == method_type->GetType() ? 2 : 3;
          }

          return -1;
        }

        case FUNC_TYPE: {
          const std::wstring calling_type_name = calling_type->GetName();
          std::wstring method_type_name = method_type->GetName();
          if(method_type_name.size() == 0) {
            AnalyzeVariableFunctionParameters(method_type, calling_param);
            method_type_name = L"m." + EncodeFunctionType(method_type->GetFunctionParameters(),
                                                          method_type->GetFunctionReturn());
            method_type->SetName(method_type_name);
          }

          return calling_type_name == method_type_name ? 0 : -1;
        }

        case ALIAS_TYPE:
        case VAR_TYPE:
          return -1;
        }
      }
    }
  }

  return -1;
}

/****************************
 * How closely a parameter that fits a call's argument is the argument's own
 * type, for choosing among methods that fit equally (SelectSpecificMatch): 2
 * where the parameter is written with a type parameter of the method, 1
 * where it is a generic class whose type arguments are not the argument's
 * (they fit by the class's variance), else 0.
 ****************************/
int ContextAnalyzer::ParameterDetail(Type* declared, Type* resolved, Expression* argument, int rank, const int depth)
{
  if(declared && declared->HasMethodGeneric()) {
    return 2;
  }

  if(rank != 0 || !resolved || resolved->GetType() != CLASS_TYPE || !resolved->HasGenerics()) {
    return 0;
  }

  Type* argument_type = GetExpressionType(argument, depth + 1);
  if(!argument_type || argument_type->GetType() != CLASS_TYPE || !argument_type->HasGenerics()) {
    return 0;
  }

  // copies: a name is resolved in place
  Type* to = TypeFactory::Instance()->MakeType(resolved);
  Type* from = TypeFactory::Instance()->MakeType(argument_type);
  if(!ResolveGenericArguments(to) || !ResolveGenericArguments(from)) {
    return 0;
  }

  return FormatGenericType(to) == FormatGenericType(from) ? 0 : 1;
}

/****************************
 * How near a parameter is to the argument it takes (RemoveBeatenMatches): 0
 * its own type, the number of classes up from the argument's class for a
 * parent or an interface, PARAMETER_CONVERTED for anything converted, boxed
 * or unboxed. An array is as near as its elements' classes are.
 ****************************/
int ContextAnalyzer::ParameterCloseness(Type* resolved, Expression* argument, Expression* passed, int rank, const int depth)
{
  if(rank < 0 || rank > 1 || passed != argument) {
    return PARAMETER_CONVERTED;
  }

  Type* argument_type = GetExpressionType(argument, depth + 1);
  if(resolved && argument_type && resolved->GetType() == CLASS_TYPE && argument_type->GetType() == CLASS_TYPE &&
     resolved->GetDimension() == argument_type->GetDimension() && !resolved->HasMethodGeneric() &&
     TypeParameterName(resolved, true).empty() && TypeParameterName(argument_type, true).empty()) {
    Type* to = TypeFactory::Instance()->MakeType(CLASS_TYPE, resolved->GetName());
    Type* from = TypeFactory::Instance()->MakeType(CLASS_TYPE, argument_type->GetName());
    Class* klass = nullptr; LibraryClass* lib_klass = nullptr;
    if(ResolveClassEnumType(to) && ResolveClassEnumType(from) && GetProgramOrLibraryClass(from, klass, lib_klass)) {
      const std::wstring to_name = to->GetName();
      for(int steps = 0; steps < 256 && (klass || lib_klass); ++steps) {
        if((klass ? klass->GetName() : lib_klass->GetName()) == to_name) {
          // the argument's class with other type arguments, which its variance
          // allows ('Src<Animal>' for a Src<Dog>), is a step from it
          if(steps == 0 && (resolved->HasGenerics() || argument_type->HasGenerics())) {
            Type* to_whole = TypeFactory::Instance()->MakeType(resolved);
            Type* from_whole = TypeFactory::Instance()->MakeType(argument_type);
            if(ResolveGenericArguments(to_whole) && ResolveGenericArguments(from_whole) &&
               FormatGenericType(to_whole) != FormatGenericType(from_whole)) {
              return 1;
            }
          }
          return steps;
        }

        // an interface of this class is one step from it
        const std::vector<std::wstring> interface_names = klass ? klass->GetInterfaceNames() : lib_klass->GetInterfaceNames();
        for(size_t i = 0; i < interface_names.size(); ++i) {
          Class* inf_klass = SearchProgramClasses(interface_names[i]);
          LibraryClass* inf_lib_klass = inf_klass ? nullptr : SearchLibraryClasses(interface_names[i], program->GetLibUses());
          if((inf_klass && inf_klass->GetName() == to_name) || (inf_lib_klass && inf_lib_klass->GetName() == to_name)) {
            return steps + 1;
          }
        }

        if(klass) {
          if(klass->GetParent()) {
            klass = klass->GetParent();
          }
          else {
            lib_klass = klass->GetLibraryParent();
            klass = nullptr;
          }
        }
        else {
          lib_klass = SearchLibraryClasses(lib_klass->GetParentName(), program->GetLibUses());
        }
      }

      // the root of every class, past them all
      if(to_name == L"System.Base") {
        return 1000;
      }
    }
  }

  return rank == 0 ? 0 : PARAMETER_CONVERTED;
}

/****************************
 * The ToString an object operand
 * of a concatenation calls: its
 * class's own, else the nearest
 * ancestor's, ending at System.Base
 * (which defers to Stringify).
 * False when the class is unknown;
 * true with neither set when the
 * nearest one is private.
 ****************************/
bool ContextAnalyzer::ResolveConcatToString(const std::wstring &cls_name, Method* &method, LibraryMethod* &lib_method)
{
  method = nullptr;
  lib_method = nullptr;

  std::wstring name = cls_name;
  bool found_class = false;
  // a class cannot be its own ancestor, but bound the walk all the same
  for(int depth = 0; depth < 64 && !name.empty(); ++depth) {
    Class* klass = SearchProgramClasses(name);
    if(klass) {
      found_class = true;
      Method* candidate = klass->GetMethod(klass->GetName() + L":ToString:");
      if(candidate) {
        if(candidate->GetMethodType() != PRIVATE_METHOD) {
          method = candidate;
        }
        return true;
      }
      name = klass->GetParentName();
      continue;
    }

    LibraryClass* lib_klass = SearchLibraryClasses(name, program->GetLibUses());
    if(lib_klass) {
      found_class = true;
      LibraryMethod* candidate = lib_klass->GetMethod(lib_klass->GetName() + L":ToString:");
      if(candidate) {
        if(candidate->GetMethodType() != PRIVATE_METHOD) {
          lib_method = candidate;
        }
        return true;
      }
      name = lib_klass->GetParentName();
      continue;
    }

    break;
  }

  if(!found_class) {
    return false;
  }

  // every class ends at System.Base, whatever its declared chain says
  LibraryClass* base_klass = SearchLibraryClasses(L"System.Base", program->GetLibUses());
  if(base_klass) {
    LibraryMethod* candidate = base_klass->GetMethod(L"System.Base:ToString:");
    if(candidate && candidate->GetMethodType() != PRIVATE_METHOD) {
      lib_method = candidate;
    }
  }
  else {
    Class* klass = SearchProgramClasses(L"System.Base");
    if(klass) {
      Method* candidate = klass->GetMethod(L"System.Base:ToString:");
      if(candidate && candidate->GetMethodType() != PRIVATE_METHOD) {
        method = candidate;
      }
    }
  }
  return true;
}

/****************************
 * The receiver of a call that
 * passes it as parameter 0 of a
 * '$' class function -- a
 * primitive ('v->Pow(2)') or a
 * whole array ('a->Fill(0)'):
 * the type its encoding names,
 * or nullptr for any other call
 ****************************/
Type* ContextAnalyzer::ReceiverParameterType(const std::wstring &encoding)
{
  // AnalyzeExpressionMethodCall: "i," for an Int, "b**," for a Byte[,], and
  // "o.System.Base*," for an object array
  if(encoding.size() < 2 || encoding.back() != L',') {
    return nullptr;
  }

  // An object array's functions are on '$BaseArray' and take it as Base[]. Like a
  // primitive, it must match only functions that take it: matched on the written
  // arguments alone, 'names->ToString()' found nothing on $BaseArray, walked up to
  // its implicit parent and bound Base's instance ToString() to a static call.
  const std::wstring object_array = L"o.System.Base";
  if(encoding.compare(0, object_array.size(), object_array) == 0) {
    int dimension = 0;
    for(size_t i = object_array.size(); i + 1 < encoding.size(); ++i) {
      if(encoding[i] != L'*') {
        return nullptr;
      }
      ++dimension;
    }
    if(dimension == 0) {
      return nullptr;
    }

    Type* receiver = TypeFactory::Instance()->MakeType(CLASS_TYPE, L"System.Base");
    receiver->SetDimension(dimension);
    return receiver;
  }

  EntryType type;
  switch(encoding[0]) {
  case L'l':
    type = BOOLEAN_TYPE;
    break;

  case L'b':
    type = BYTE_TYPE;
    break;

  case L'c':
    type = CHAR_TYPE;
    break;

  case L'i':
    type = INT_TYPE;
    break;

  case L'f':
    type = FLOAT_TYPE;
    break;

  default:
    return nullptr;
  }

  int dimension = 0;
  for(size_t i = 1; i + 1 < encoding.size(); ++i) {
    if(encoding[i] != L'*') {
      return nullptr;
    }
    ++dimension;
  }

  Type* receiver = TypeFactory::Instance()->MakeType(type);
  receiver->SetDimension(dimension);
  return receiver;
}

/****************************
 * Whether a function's first
 * parameter takes the receiver
 ****************************/
bool ContextAnalyzer::IsReceiverParameter(Type* parameter, Type* receiver)
{
  return parameter && receiver && parameter->GetType() == receiver->GetType() &&
    parameter->GetDimension() == receiver->GetDimension();
}

/****************************
 * Whether a method declares its
 * own type parameters (#1242):
 * a parameter or its return
 * type is marked with one
 ****************************/
bool ContextAnalyzer::IsGenericMethod(Method* method)
{
  if(method->GetReturn() && method->GetReturn()->HasMethodGeneric()) {
    return true;
  }
  std::vector<Declaration*> declarations = method->GetDeclarations()->GetDeclarations();
  for(size_t i = 0; i < declarations.size(); ++i) {
    SymbolEntry* entry = declarations[i]->GetEntry();
    if(entry && entry->GetType() && entry->GetType()->HasMethodGeneric()) {
      return true;
    }
  }
  return false;
}

/****************************
 * Binds a method type parameter
 * by matching a parameter type
 * against an argument's: 'T',
 * 'T[]' and 'C<.., T, ..>'
 ****************************/
bool ContextAnalyzer::UnifyMethodGeneric(Type* param, Type* arg, int arg_dimension, std::map<std::wstring, Type*> &bindings,
                                         std::map<std::wstring, std::vector<std::wstring> > &bounds, std::wstring &error)
{
  const std::wstring &name = param->GetMethodGeneric();
  if(!name.empty()) {
    // every bound: the one the parameter was erased to, and those after it
    std::vector<std::wstring> all_bounds = param->GetMethodGenericBounds();
    all_bounds.insert(all_bounds.begin(), param->GetName());
    bounds[name] = all_bounds;
    if(arg->GetType() == NIL_TYPE) {
      return true;
    }
    if(arg->GetType() != CLASS_TYPE) {
      error = L"Type parameter '" + name + L"' takes an object; box a primitive argument (IntRef, FloatRef, ...)";
      return false;
    }
    if(arg_dimension < param->GetDimension()) {
      error = L"Type parameter '" + name + L"': the argument has fewer array dimensions than the parameter";
      return false;
    }
    // (an array is no object of a class: it met no bound, 'Score<T : Named>(x
    // : T)' took a 'Dog->New[1]', and the call was made on the array)
    if(arg_dimension > param->GetDimension()) {
      error = L"Type parameter '" + name + L"' takes an object, not an array";
      return false;
    }

    Type* binding = InCallerScope(arg);
    binding->SetDimension(arg_dimension - param->GetDimension());
    binding->SetScopeGeneric(TypeParameterName(arg));
    binding->SetMethodGeneric(L"");
    ResolveClassEnumType(binding);

    std::map<std::wstring, Type*>::iterator found = bindings.find(name);
    if(found == bindings.end()) {
      bindings[name] = binding;
    }
    else if(found->second->GetName() != binding->GetName() || found->second->GetDimension() != binding->GetDimension()) {
      error = L"Type parameter '" + name + L"' is bound to both '" + FormatTypeString(found->second->GetName()) +
        L"' and '" + FormatTypeString(binding->GetName()) + L"'";
      return false;
    }
    // Bound to a type parameter of the caller, 'A : Dog', it is that one alone:
    // another parameter with the same bound, or the bound's class itself, is no
    // 'A'. Both read as the bound, so 'Pick<T>(a : T, b : T)' took an 'A' and a
    // 'B', was chosen before a 'Pick(Animal, Animal)' that takes them, and the
    // call was refused for the second argument ("Invalid cast between
    // generics"). (One of the two a class and not a type parameter is left to
    // the check of the arguments, as before.)
    else if(!found->second->GetScopeGeneric().empty() && !binding->GetScopeGeneric().empty() &&
            found->second->GetScopeGeneric() != binding->GetScopeGeneric()) {
      error = L"Type parameter '" + name + L"' is bound to both '" + found->second->GetScopeGeneric() + L"' and '" +
        binding->GetScopeGeneric() + L"'";
      return false;
    }
    return true;
  }

  // (A, ..) ~ R: match a function argument's parameters and return (#1242)
  if(param->GetType() == FUNC_TYPE) {
    if(arg->GetType() != FUNC_TYPE) {
      return true;
    }
    const std::vector<Type*> param_funcs = param->GetFunctionParameters();
    const std::vector<Type*> arg_funcs = arg->GetFunctionParameters();
    if(param_funcs.size() == arg_funcs.size()) {
      for(size_t i = 0; i < param_funcs.size(); ++i) {
        if(param_funcs[i] && arg_funcs[i] && param_funcs[i]->HasMethodGeneric() &&
           !UnifyMethodGeneric(param_funcs[i], arg_funcs[i], arg_funcs[i]->GetDimension(), bindings, bounds, error)) {
          return false;
        }
      }
    }
    Type* param_rtrn = param->GetFunctionReturn();
    Type* arg_rtrn = arg->GetFunctionReturn();
    if(param_rtrn && arg_rtrn && param_rtrn->HasMethodGeneric()) {
      return UnifyMethodGeneric(param_rtrn, arg_rtrn, arg_rtrn->GetDimension(), bindings, bounds, error);
    }
    return true;
  }

  // C<.., T, ..>: match the type arguments pairwise
  const std::vector<Type*> param_generics = param->GetGenerics();
  const std::vector<Type*> arg_generics = arg->GetGenerics();
  if(param_generics.size() == arg_generics.size()) {
    for(size_t i = 0; i < param_generics.size(); ++i) {
      if(param_generics[i]->HasMethodGeneric() &&
         !UnifyMethodGeneric(param_generics[i], arg_generics[i], arg_generics[i]->GetDimension(), bindings, bounds, error)) {
        return false;
      }
    }
  }
  return true;
}

/****************************
 * A function is called on the class, 'Sf->Id(d)', with no type arguments
 * to stand for the class's type parameters: one that names them had its
 * 'T' left unbound at every call. Returns true, with the error given, when
 * the function being analyzed uses one in 'type'.
 ****************************/
bool ContextAnalyzer::FunctionUsesClassParameter(Type* type, ParseNode* node)
{
  if(!type || !current_method || !current_class || !current_method->IsStatic() || current_method->IsLambda() ||
     !current_class->HasGenerics()) {
    return false;
  }

  const std::wstring parameter = ClassTypeParameterIn(type, current_class);
  if(parameter.empty()) {
    return false;
  }

  // (said once for the function)
  if(class_parameter_functions.find(current_method) != class_parameter_functions.end()) {
    return true;
  }
  class_parameter_functions.insert(current_method);

  ProcessError(node, L"Function '" + current_method->GetUserName() + L"' cannot use the type parameter '" + parameter + L"' of class '" +
               FormatTypeString(current_class->GetName()) + L"': a function is not called on an instance, so nothing gives '" +
               parameter + L"' a type. Give the function its own, '" + current_method->GetName().substr(current_method->GetName().find_last_of(L':') + 1) +
               L"<" + parameter + L">(..)', or make it a method");
  return true;
}

/****************************
 * The class a call's receiver was cast to, 'b->As(Cell<Dog>)->Get()',
 * where it has type arguments
 ****************************/
Type* ContextAnalyzer::CastReceiverType(MethodCall* method_call)
{
  Variable* variable = method_call ? method_call->GetVariable() : nullptr;
  if(!variable || !variable->GetCastType() || variable->GetCastType()->GetType() != CLASS_TYPE ||
     !variable->GetCastType()->HasGenerics()) {
    return nullptr;
  }

  return variable->GetCastType();
}

/****************************
 * The first of a method's own type parameters still standing in a type
 ****************************/
std::wstring ContextAnalyzer::OpenMethodGeneric(Type* type)
{
  if(!type) {
    return L"";
  }

  if(!type->GetMethodGeneric().empty()) {
    return type->GetMethodGeneric();
  }

  std::vector<Type*> inner = type->GetGenerics();
  if(type->GetType() == FUNC_TYPE) {
    inner = type->GetFunctionParameters();
    inner.push_back(type->GetFunctionReturn());
  }
  for(size_t i = 0; i < inner.size(); ++i) {
    const std::wstring found = OpenMethodGeneric(inner[i]);
    if(!found.empty()) {
      return found;
    }
  }

  return L"";
}

/****************************
 * A generic method's type parameter that no argument fixes, 'Make<T>() ~
 * Vector<T>' or 'Wrap(Nil)', was left as its bound: a Vector<System.Base>,
 * or with 'Make<T>(a : Animal) ~ T' whatever the caller declared, found out
 * at run time. It is fixed by what is written after the call, which says
 * what the call returns as it does for any other ('Make()<Dog>' a
 * Vector<Dog>, 'Make(a)<Dog>' a Dog), and a call that leaves one open is an
 * error.
 ****************************/
void ContextAnalyzer::BindWrittenMethodGenerics(MethodCall* method_call, Type* declared_rtrn)
{
  if(!declared_rtrn || !declared_rtrn->HasMethodGeneric()) {
    return;
  }

  std::map<std::wstring, Type*> bindings = method_call->GetMethodGenericBindings();
  if(OpenMethodGeneric(SubstituteMethodGenerics(declared_rtrn, bindings)).empty()) {
    // 'Id(IntRef->New(1))<String>' for an 'Id<T>(x : T) ~ T': the argument
    // has fixed T, and what is written is held to it. It was dropped without
    // a word where nothing was assigned.
    if(method_call->HasConcreteTypes() && !declared_rtrn->GetMethodGeneric().empty()) {
      const std::vector<Type*> written = method_call->GetConcreteTypes();
      Type* bound_to = TypeFactory::Instance()->MakeType(SubstituteMethodGenerics(declared_rtrn, bindings));
      Type* written_type = written.size() == 1 ? TypeFactory::Instance()->MakeType(written[0]) : nullptr;
      const bool resolved = written_type && ResolveGenericArguments(written_type) && ResolveGenericArguments(bound_to);
      // (two type parameters of the caller both read as their bound, so
      // 'Id(x)<U>' for an x of type T compared equal: by name as well)
      // (what is written stands for the parameter: for a '~ T[]' it is the
      // element, 'Wrap(dog)<Dog>', and was compared with the Dog[] returned)
      Type* bound_as_written = bound_to;
      if(resolved && declared_rtrn->GetDimension() > 0 && bound_to->GetDimension() >= declared_rtrn->GetDimension()) {
        bound_as_written = TypeFactory::Instance()->MakeType(bound_to);
        bound_as_written->SetDimension(bound_to->GetDimension() - declared_rtrn->GetDimension());
      }
      if(written.size() != 1 || (resolved && (FormatGenericType(written_type) != FormatGenericType(bound_as_written) ||
                                             written_type->GetDimension() != bound_as_written->GetDimension() ||
                                             !TypeParametersAgree(written_type, bound_as_written, 1, true) ||
                                             !TypeParametersAgree(bound_as_written, written_type, 1, true)))) {
        std::wstring written_text;
        for(size_t i = 0; i < written.size(); ++i) {
          written_text += (i > 0 ? L", " : L"") + DescribeFunctionType(written[i]);
        }
        // (a type parameter by its name: both read 'Base')
        std::wstring bound_text = DescribeFunctionType(bound_to);
        if(written.size() == 1 && resolved && (!TypeParameterName(written_type, true).empty() || !TypeParameterName(bound_to, true).empty())) {
          written_text = DescribeScopeType(written_type, true);
          bound_text = DescribeScopeType(bound_to, true);
        }
        ProcessPrimaryError(static_cast<Expression*>(method_call), L"Invalid generic to concrete type mismatch '" + written_text + L"' to '" +
                            bound_text + L"': '" + method_call->GetMethodName() + L"' returns '" +
                            bound_text + L"', as its arguments say");
      }
      method_call->SetWrittenResult(true);
    }
    else if(method_call->HasConcreteTypes() && declared_rtrn->GetType() == CLASS_TYPE &&
            declared_rtrn->GetGenerics().size() == method_call->GetConcreteTypes().size()) {
      // 'Wrap(x)<U>' for a 'Wrap<T>(x : T) ~ Cell<T>' and an x of type T:
      // each argument written is the one the arguments fixed
      const std::vector<Type*> written = method_call->GetConcreteTypes();
      const std::vector<Type*> declared_args = declared_rtrn->GetGenerics();
      for(size_t i = 0; i < written.size(); ++i) {
        // (at any depth: only an argument that was itself the parameter was
        // looked at, so for a '~ Box<Box<A>>' and an x of type T,
        // 'Wrap(x)<Box<U>>' passed)
        if(!declared_args[i]->HasMethodGeneric()) {
          continue;
        }
        Type* bound_to = TypeFactory::Instance()->MakeType(SubstituteMethodGenerics(declared_args[i], bindings));
        Type* written_type = TypeFactory::Instance()->MakeType(written[i]);
        if(ResolveGenericArguments(written_type) && ResolveGenericArguments(bound_to) &&
           (!TypeParametersAgree(written_type, bound_to, 1, true) || !TypeParametersAgree(bound_to, written_type, 1, true))) {
          ProcessPrimaryError(static_cast<Expression*>(method_call), L"Invalid generic to concrete type mismatch '" + DescribeScopeType(written[i], true) +
                              L"' to '" + DescribeScopeType(bound_to, true) + L"': '" + method_call->GetMethodName() + L"' returns '" +
                              DescribeScopeType(bound_to, true) + L"' there, as its arguments say");
          break;
        }
      }
    }
    return;
  }

  {
    if(method_call->HasConcreteTypes()) {
      const std::vector<Type*> written = method_call->GetConcreteTypes();
      std::map<std::wstring, std::vector<std::wstring> > bounds;
      std::wstring error;
      bool unified = true;
      if(!declared_rtrn->GetMethodGeneric().empty()) {
        // 'Make(a)<Dog>' for a '~ T': the whole of it
        if(written.size() == 1) {
          unified = UnifyMethodGeneric(declared_rtrn, written[0], written[0]->GetDimension() + declared_rtrn->GetDimension(), bindings, bounds, error);
          method_call->SetWrittenResult(true);
        }
      }
      else if(declared_rtrn->GetType() == CLASS_TYPE && declared_rtrn->GetGenerics().size() == written.size()) {
        const std::vector<Type*> declared_args = declared_rtrn->GetGenerics();
        for(size_t i = 0; unified && i < written.size(); ++i) {
          if(declared_args[i]->HasMethodGeneric()) {
            unified = UnifyMethodGeneric(declared_args[i], written[i], written[i]->GetDimension(), bindings, bounds, error);
          }
        }
      }
      if(unified) {
        unified = BindingsMeetBounds(bindings, bounds, error);
      }
      if(!unified) {
        ProcessPrimaryError(static_cast<Expression*>(method_call), error);
        return;
      }
      method_call->SetMethodGenericBindings(bindings);
    }

    const std::wstring open = OpenMethodGeneric(SubstituteMethodGenerics(declared_rtrn, bindings));
    if(!open.empty()) {
      ProcessPrimaryError(static_cast<Expression*>(method_call), L"Type parameter '" + open + L"' of '" + method_call->GetMethodName() +
                   L"' is not fixed by the arguments: write what the call returns after it, '" + method_call->GetMethodName() + L"(..)<...>'");
    }
  }
}

/****************************
 * Every binding of a generic method's type parameters meets every bound of
 * its parameter, 'T : Named & Aged'. What is bound may itself be a type
 * parameter of the caller, which meets a bound by any of its own.
 ****************************/
bool ContextAnalyzer::BindingsMeetBounds(std::map<std::wstring, Type*> &bindings, std::map<std::wstring, std::vector<std::wstring> > &bounds,
                                         std::wstring &error)
{
  for(std::map<std::wstring, Type*>::iterator iter = bindings.begin(); iter != bindings.end(); ++iter) {
    if(iter->second->GetDimension() > 0) {
      continue;
    }

    const std::vector<std::wstring> &all_bounds = bounds[iter->first];
    for(size_t i = 0; i < all_bounds.size(); ++i) {
      if(all_bounds[i].empty() || all_bounds[i] == L"System.Base") {
        continue;
      }

      Type* bound = TypeFactory::Instance()->MakeType(CLASS_TYPE, all_bounds[i]);
      ResolveClassEnumType(bound);
      Class* klass = nullptr;
      LibraryClass* lib_klass = nullptr;
      // (what is no class at all meets no bound: an enum was looked up as a
      // class, not found, and so held to nothing, and 'Make()<Shade>' bound a
      // 'T : Named')
      if((!GetProgramOrLibraryClass(iter->second, klass, lib_klass) || !ValidDownCast(bound->GetName(), klass, lib_klass)) &&
         !OtherBoundMeets(iter->second, bound->GetName())) {
        error = L"Type parameter '" + iter->first + L"': '" + FormatTypeString(iter->second->GetName()) +
          L"' does not meet its bound '" + FormatTypeString(bound->GetName()) + L"'";
        return false;
      }
    }
  }

  return true;
}

/****************************
 * The method type parameters named in a type
 ****************************/
void ContextAnalyzer::CollectMethodGenerics(Type* type, std::set<std::wstring> &names)
{
  if(!type) {
    return;
  }

  if(!type->GetMethodGeneric().empty()) {
    names.insert(type->GetMethodGeneric());
    return;
  }

  std::vector<Type*> inner = type->GetGenerics();
  if(type->GetType() == FUNC_TYPE) {
    inner = type->GetFunctionParameters();
    inner.push_back(type->GetFunctionReturn());
  }
  for(size_t i = 0; i < inner.size(); ++i) {
    CollectMethodGenerics(inner[i], names);
  }
}

/****************************
 * A Nil argument is a value of any class, so it says nothing of the type
 * parameter it is passed as: 'Count<T>(x : T) ~ Int' took 'Count(Nil)' with
 * T left as its bound, as a call with no argument for T was until that was
 * made an error. Where another argument fixes T the Nil is one of those;
 * where the return names T, what is written after the call may (and is asked
 * for there); otherwise the call is refused and the cast says it,
 * 'Count(Nil->As(Dog))'. A Nil for a parameter of a class type is untouched.
 ****************************/
bool ContextAnalyzer::NilFixesNothing(const std::vector<Type*> &nil_params, Type* rtrn, const std::map<std::wstring, Type*> &bindings,
                                      std::wstring &error)
{
  if(nil_params.empty()) {
    return true;
  }

  std::set<std::wstring> in_return;
  CollectMethodGenerics(rtrn, in_return);
  for(size_t i = 0; i < nil_params.size(); ++i) {
    std::set<std::wstring> names;
    CollectMethodGenerics(nil_params[i], names);
    for(std::set<std::wstring>::iterator iter = names.begin(); iter != names.end(); ++iter) {
      if(bindings.find(*iter) == bindings.end() && in_return.find(*iter) == in_return.end()) {
        error = L"Type parameter '" + *iter + L"' is not fixed by a Nil argument: cast it to say which, 'Nil->As(...)'";
        return false;
      }
    }
  }

  return true;
}

/****************************
 * Infers a generic method's type
 * arguments from a call's
 * arguments, and checks each
 * against its bound (#1242)
 ****************************/
bool ContextAnalyzer::InferMethodGenerics(Method* method, const std::vector<Expression*> &arguments,
                                          std::map<std::wstring, Type*> &bindings, std::wstring &error, const int depth)
{
  std::map<std::wstring, std::vector<std::wstring> > bounds;
  std::vector<Type*> nil_params;
  // new arrays of Base given for a 'T[]', matched after the other arguments
  std::vector<std::pair<Type*, Type*> > new_base_arrays;
  std::vector<Declaration*> declarations = method->GetDeclarations()->GetDeclarations();
  for(size_t i = 0; i < declarations.size() && i < arguments.size(); ++i) {
    Type* param = declarations[i]->GetEntry() ? declarations[i]->GetEntry()->GetType() : nullptr;
    if(!param || !param->HasMethodGeneric()) {
      continue;
    }

    Type* arg = arguments[i]->GetExpressionType() == LAMBDA_EXPR ? static_cast<Lambda*>(arguments[i])->GetLambdaType() :
      GetExpressionType(arguments[i], depth + 1);
    if(!arg) {
      if(arguments[i]->GetExpressionType() == LAMBDA_EXPR) {
        continue;
      }
      return false;
    }
    const int arg_dimension = IsScalar(arguments[i]) ? 0 : arg->GetDimension();
    if(arg->GetType() == NIL_TYPE) {
      nil_params.push_back(param);
    }
    if(!param->GetMethodGeneric().empty() && param->GetDimension() > 0 && IsNewBaseArray(arguments[i], depth + 1)) {
      new_base_arrays.push_back(std::make_pair(param, arg));
      continue;
    }
    if(!UnifyMethodGeneric(param, arg, arg_dimension, bindings, bounds, error)) {
      return false;
    }
  }

  if(!BindNewBaseArrays(new_base_arrays, bindings, bounds, error)) {
    return false;
  }

  // every binding meets its bound
  if(!BindingsMeetBounds(bindings, bounds, error)) {
    return false;
  }

  return NilFixesNothing(nil_params, method->GetReturn(), bindings, error);
}

/****************************
 * A type with a call's inferred
 * type arguments in place of
 * the method's type parameters
 ****************************/
Type* ContextAnalyzer::SubstituteMethodGenerics(Type* type, const std::map<std::wstring, Type*> &bindings)
{
  if(!type || bindings.empty() || !type->HasMethodGeneric()) {
    return type;
  }

  const std::wstring &name = type->GetMethodGeneric();
  if(!name.empty()) {
    std::map<std::wstring, Type*>::const_iterator found = bindings.find(name);
    if(found == bindings.end()) {
      return type;
    }
    Type* result = TypeFactory::Instance()->MakeType(found->second);
    result->SetDimension(found->second->GetDimension() + type->GetDimension());
    return result;
  }

  Type* result = TypeFactory::Instance()->MakeType(type);
  std::vector<Type*> generics = type->GetGenerics();
  for(size_t i = 0; i < generics.size(); ++i) {
    generics[i] = SubstituteMethodGenerics(generics[i], bindings);
  }
  result->SetGenerics(generics);

  // a function type's parameters and return (#1242)
  if(type->GetType() == FUNC_TYPE) {
    std::vector<Type*> func_params = type->GetFunctionParameters();
    for(size_t i = 0; i < func_params.size(); ++i) {
      func_params[i] = SubstituteMethodGenerics(func_params[i], bindings);
    }
    result->SetFunctionParameters(func_params);
    result->SetFunctionReturn(SubstituteMethodGenerics(type->GetFunctionReturn(), bindings));
    // matched by its parts: the encoded name still spells the bound, so the
    // '(T) ~ T' of a program's own 'Ap<T>(x : T, f : (T) ~ T)' matched no
    // lambda but one over System.Base (a library's is resolved afresh)
    result->SetName(L"");
  }
  return result;
}

/****************************
 * Applies a call's type arguments
 * to a parameter type the class's
 * own were already resolved in,
 * walking the original for the
 * marks: resolving rebuilds a
 * function type from its encoded
 * name, which carries the bound and
 * not the mark (#1242)
 ****************************/
Type* ContextAnalyzer::SubstituteAlong(Type* original, Type* resolved, const std::map<std::wstring, Type*> &bindings)
{
  if(!original || !resolved || bindings.empty() || !original->HasMethodGeneric()) {
    return resolved;
  }

  const std::wstring &name = original->GetMethodGeneric();
  if(!name.empty()) {
    std::map<std::wstring, Type*>::const_iterator found = bindings.find(name);
    if(found == bindings.end()) {
      return resolved;
    }
    Type* result = TypeFactory::Instance()->MakeType(found->second);
    result->SetDimension(found->second->GetDimension() + original->GetDimension());
    return result;
  }

  Type* result = TypeFactory::Instance()->MakeType(resolved);
  const std::vector<Type*> original_generics = original->GetGenerics();
  std::vector<Type*> generics = resolved->GetGenerics();
  for(size_t i = 0; i < generics.size() && i < original_generics.size(); ++i) {
    generics[i] = SubstituteAlong(original_generics[i], generics[i], bindings);
  }
  result->SetGenerics(generics);

  if(original->GetType() == FUNC_TYPE && resolved->GetType() == FUNC_TYPE) {
    const std::vector<Type*> original_params = original->GetFunctionParameters();
    std::vector<Type*> params = resolved->GetFunctionParameters();
    for(size_t i = 0; i < params.size() && i < original_params.size(); ++i) {
      params[i] = SubstituteAlong(original_params[i], params[i], bindings);
    }
    result->SetFunctionParameters(params);
    result->SetFunctionReturn(SubstituteAlong(original->GetFunctionReturn(), resolved->GetFunctionReturn(), bindings));
    // matched by its encoded name, which still spells the bound
    result->SetName(L"");
  }
  return result;
}

/****************************
 * Infers a generic library
 * method's type arguments from a
 * call's arguments, and checks each
 * against its bound (#1242, phase 2)
 ****************************/
bool ContextAnalyzer::InferLibraryMethodGenerics(LibraryMethod* method, const std::vector<Expression*> &arguments, const size_t offset,
                                                 std::map<std::wstring, Type*> &bindings, std::wstring &error, const int depth)
{
  std::map<std::wstring, std::vector<std::wstring> > bounds;
  std::vector<Type*> nil_params;
  std::vector<std::pair<Type*, Type*> > new_base_arrays;
  std::vector<Type*> params = method->GetDeclarationTypes();
  for(size_t i = 0; i < arguments.size() && i + offset < params.size(); ++i) {
    Type* param = params[i + offset];
    if(!param || !param->HasMethodGeneric()) {
      continue;
    }

    // a lambda's declared type; an inferred one has none yet, and its result
    // binds after it is built (DerivedLambdaFunction)
    Type* arg = nullptr;
    if(arguments[i]->GetExpressionType() == LAMBDA_EXPR) {
      arg = static_cast<Lambda*>(arguments[i])->GetLambdaType();
    }
    else {
      arg = GetExpressionType(arguments[i], depth + 1);
    }
    if(!arg) {
      continue;
    }
    const int arg_dimension = IsScalar(arguments[i]) ? 0 : arg->GetDimension();
    if(arg->GetType() == NIL_TYPE) {
      nil_params.push_back(param);
    }
    if(!param->GetMethodGeneric().empty() && param->GetDimension() > 0 && IsNewBaseArray(arguments[i], depth + 1)) {
      new_base_arrays.push_back(std::make_pair(param, arg));
      continue;
    }
    if(!UnifyMethodGeneric(param, arg, arg_dimension, bindings, bounds, error)) {
      return false;
    }
  }

  if(!BindNewBaseArrays(new_base_arrays, bindings, bounds, error)) {
    return false;
  }

  if(!BindingsMeetBounds(bindings, bounds, error)) {
    return false;
  }

  return NilFixesNothing(nil_params, method->GetReturn(), bindings, error);
}

/****************************
 * The class a value of a type is
 * an object of, for a type
 * parameter's binding: primitives
 * box as they do when passed as a
 * Base (#1242)
 ****************************/
Type* ContextAnalyzer::BoxedBindingType(Type* type)
{
  if(!type || type->GetDimension() > 0) {
    return type;
  }

  switch(type->GetType()) {
  case BOOLEAN_TYPE:
    return TypeFactory::Instance()->MakeType(CLASS_TYPE, L"System.BoolRef");
  case BYTE_TYPE:
    return TypeFactory::Instance()->MakeType(CLASS_TYPE, L"System.ByteRef");
  case CHAR_TYPE:
    return TypeFactory::Instance()->MakeType(CLASS_TYPE, L"System.CharRef");
  case INT_TYPE:
    return TypeFactory::Instance()->MakeType(CLASS_TYPE, L"System.IntRef");
  case FLOAT_TYPE:
    return TypeFactory::Instance()->MakeType(CLASS_TYPE, L"System.FloatRef");
  default:
    return type;
  }
}

/****************************
 * Notes the declared type a
 * constructor call is about to
 * be stored into or returned as,
 * when the call names a class
 * and leaves out '<..>'
 ****************************/
void ContextAnalyzer::ExpectNewType(Expression* expression, Type* type, bool is_element)
{
  expected_new_call = nullptr;
  expected_new_type = nullptr;

  if(!expression || !type || expression->GetExpressionType() != METHOD_CALL_EXPR) {
    return;
  }

  MethodCall* method_call = static_cast<MethodCall*>(expression);
  // only the constructed object itself: not 'X->New()->Call()' and not a cast of it
  if(method_call->GetCallType() != NEW_INST_CALL || !method_call->GetConcreteTypes().empty() ||
     method_call->GetMethodCall() || method_call->GetCastType()) {
    return;
  }

  if(type->GetType() != CLASS_TYPE || !type->HasGenerics()) {
    return;
  }

  // a plain variable, or one element of an array
  if((type->GetDimension() > 0) != is_element) {
    return;
  }

  expected_new_call = method_call;
  expected_new_type = type;
}

/****************************
 * A type argument as it would
 * have been written: a class's
 * own bounded parameter reads as
 * its bound once it is resolved,
 * and is put back to its name
 ****************************/
Type* ContextAnalyzer::WrittenTypeArgument(Type* type)
{
  const std::wstring name = type->GetClassGeneric().empty() ? type->GetName() : type->GetClassGeneric();
  Type* written = TypeFactory::Instance()->MakeType(CLASS_TYPE, name, type->GetFileName(), type->GetLineNumber(), type->GetLinePosition());
  if(type->GetType() != CLASS_TYPE) {
    return TypeFactory::Instance()->MakeType(type);
  }

  // Which type parameter it was, for the type the 'new' instruction names. A
  // method's own 'U' and a parameter that came through a call ('o->Get()' of an
  // 'o : Box<T>') are named by their bound, and the copy made here would say the
  // instance is a Cell<Animal>: a cast of it to Cell<Dog> would then fail on an
  // instance that holds a Dog and was made for one.
  std::wstring parameter = type->GetTermParameter();
  if(parameter.empty()) {
    parameter = TypeParameterName(type);
  }
  if(parameter.empty() && !type->GetMethodGeneric().empty()) {
    parameter = L'%' + type->GetMethodGeneric();
  }
  written->SetTermParameter(parameter);

  std::vector<Type*> generics = type->GetGenerics();
  for(size_t i = 0; i < generics.size(); ++i) {
    generics[i] = WrittenTypeArgument(generics[i]);
  }
  written->SetGenerics(generics);

  return written;
}

/****************************
 * Binds a class's type parameter
 * by matching a constructor
 * parameter's type against the
 * argument's: 'T' and
 * 'C<.., T, ..>'
 ****************************/
bool ContextAnalyzer::UnifyClassGeneric(Type* param, Type* arg, int arg_dimension, Class* klass, LibraryClass* lib_klass,
                                        std::vector<Type*> &bindings, std::wstring &error)
{
  if(!param || !arg || param->GetType() != CLASS_TYPE) {
    return true;
  }

  const std::wstring param_name = param->GetClassGeneric().empty() ? param->GetName() : param->GetClassGeneric();
  const int index = klass ? klass->GenericIndex(param_name) : lib_klass->GenericIndex(param_name);
  if(index > -1 && index < (int)bindings.size()) {
    // 'Nil' and an array say nothing about 'T'
    if(arg->GetType() == NIL_TYPE || param->GetDimension() != arg_dimension) {
      return true;
    }

    Type* scalar = TypeFactory::Instance()->MakeType(arg);
    scalar->SetDimension(0);
    // a primitive is held by its class, as it is when the type argument is written
    Type* boxed = BoxedBindingType(scalar);
    if(boxed->GetType() != CLASS_TYPE) {
      return true;
    }

    // resolving renames a type in place (a bounded parameter reads as its
    // bound), so the type that is kept is one that was not resolved
    if(!ResolveClassEnumType(WrittenTypeArgument(boxed))) {
      return true;
    }
    Type* binding = WrittenTypeArgument(boxed);

    if(!bindings[index]) {
      bindings[index] = binding;
    }
    else if(FormatGenericType(bindings[index]) != FormatGenericType(binding)) {
      error = L"type parameter '" + param_name + L"' is both '" + FormatGenericType(bindings[index]) +
        L"' and '" + FormatGenericType(binding) + L"'";
      return false;
    }
    return true;
  }

  // C<.., T, ..>: match the type arguments pairwise, when it is the same class
  if(arg->GetType() != CLASS_TYPE || param->GetDimension() != arg_dimension) {
    return true;
  }

  const std::vector<Type*> param_generics = param->GetGenerics();
  const std::vector<Type*> arg_generics = arg->GetGenerics();
  if(param_generics.empty() || param_generics.size() != arg_generics.size()) {
    return true;
  }

  Type* param_class = TypeFactory::Instance()->MakeType(CLASS_TYPE, param->GetName());
  Type* arg_class = TypeFactory::Instance()->MakeType(CLASS_TYPE, arg->GetName());
  const bool param_found = klass ? ResolveClassEnumType(param_class, klass) : ResolveClassEnumType(param_class);
  if(!param_found || !ResolveClassEnumType(arg_class) || param_class->GetName() != arg_class->GetName()) {
    return true;
  }

  for(size_t i = 0; i < param_generics.size(); ++i) {
    if(!UnifyClassGeneric(param_generics[i], arg_generics[i], arg_generics[i]->GetDimension(), klass, lib_klass, bindings, error)) {
      return false;
    }
  }

  return true;
}

/****************************
 * A constructor parameter's type with the class's type parameters replaced by
 * the classes a candidate binds them to: 'T' is the binding, 'Vector<T>' is a
 * Vector of it. Always a copy; the declaration's type is not touched.
 ****************************/
Type* ContextAnalyzer::SubstituteClassGenerics(Type* param, Class* klass, LibraryClass* lib_klass, const std::vector<Type*> &bindings)
{
  if(!param || param->GetType() != CLASS_TYPE) {
    return param;
  }

  const std::wstring param_name = param->GetClassGeneric().empty() ? param->GetName() : param->GetClassGeneric();
  const int index = klass ? klass->GenericIndex(param_name) : lib_klass->GenericIndex(param_name);
  if(index > -1 && index < (int)bindings.size() && bindings[index]) {
    Type* bound = TypeFactory::Instance()->MakeType(bindings[index]);
    bound->SetDimension(param->GetDimension());
    return bound;
  }

  Type* copy = TypeFactory::Instance()->MakeType(param);
  if(param->HasGenerics()) {
    std::vector<Type*> generics = param->GetGenerics();
    for(size_t i = 0; i < generics.size(); ++i) {
      generics[i] = SubstituteClassGenerics(generics[i], klass, lib_klass, bindings);
    }
    copy->SetGenerics(generics);
  }

  return copy;
}

/****************************
 * Whether a library method's declared type names one of its class's type
 * parameters, at any depth. A function type is read from its encoded name,
 * which is all a library's has until it is resolved.
 ****************************/
bool ContextAnalyzer::NamesLibraryClassParameter(Type* type, LibraryClass* lib_klass)
{
  if(!type || !lib_klass) {
    return false;
  }

  if(type->GetType() == FUNC_TYPE) {
    const std::wstring encoded = type->GetName();
    for(LibraryClass* parameter : lib_klass->GetGenericClasses()) {
      const std::wstring spelled = L"o." + parameter->GetName();
      size_t at = encoded.find(spelled);
      while(at != std::wstring::npos) {
        const size_t end = at + spelled.size();
        const bool starts = at == 0 || (!iswalnum(encoded[at - 1]) && encoded[at - 1] != L'.' && encoded[at - 1] != L'_');
        const bool ends = end == encoded.size() || (!iswalnum(encoded[end]) && encoded[end] != L'.' && encoded[end] != L'_' && encoded[end] != L'#');
        if(starts && ends) {
          return true;
        }
        at = encoded.find(spelled, end);
      }
    }
    return false;
  }

  if(type->GetType() != CLASS_TYPE) {
    return false;
  }

  if(lib_klass->GenericIndex(type->GetName()) > -1) {
    return true;
  }

  for(Type* type_arg : type->GetGenerics()) {
    if(NamesLibraryClassParameter(type_arg, lib_klass)) {
      return true;
    }
  }

  return false;
}

/****************************
 * The first of a class's type parameters that a type names, at any depth
 * (a type argument, a function type's parameter or return); empty if none
 ****************************/
std::wstring ContextAnalyzer::ClassTypeParameterIn(Type* type, Class* klass)
{
  if(!type || !klass) {
    return L"";
  }

  if(type->GetType() == FUNC_TYPE) {
    std::vector<Type*> named_types = type->GetFunctionParameters();
    named_types.push_back(type->GetFunctionReturn());
    for(Type* named_type : named_types) {
      const std::wstring found = ClassTypeParameterIn(named_type, klass);
      if(!found.empty()) {
        return found;
      }
    }
    return L"";
  }

  if(type->GetType() != CLASS_TYPE) {
    return L"";
  }

  const std::wstring name = type->GetClassGeneric().empty() ? type->GetName() : type->GetClassGeneric();
  if(type->GetMethodGeneric().empty() && klass->GetGenericClass(name)) {
    return name;
  }

  for(Type* type_arg : type->GetGenerics()) {
    const std::wstring found = ClassTypeParameterIn(type_arg, klass);
    if(!found.empty()) {
      return found;
    }
  }

  return L"";
}

/****************************
 * A class that has no type parameters written with type arguments,
 * 'Dog<String>', at any depth of a type ('Cell<Dog<String>>' was a Cell<Dog>
 * to every check and the arguments were dropped); empty if there is none
 ****************************/
std::wstring ContextAnalyzer::PlainClassWithArguments(Type* type)
{
  if(!type) {
    return L"";
  }

  std::vector<Type*> inner = type->GetGenerics();
  if(type->GetType() == FUNC_TYPE) {
    inner = type->GetFunctionParameters();
    inner.push_back(type->GetFunctionReturn());
  }
  else if(type->GetType() != CLASS_TYPE) {
    return L"";
  }
  else if(type->HasGenerics() && type->GetMethodGeneric().empty() && type->GetClassGeneric().empty() &&
          !IsRowTypeName(type->GetName()) && !(current_class && current_class->GetGenericClass(type->GetName()))) {
    Type* named = TypeFactory::Instance()->MakeType(CLASS_TYPE, type->GetName());
    Class* klass = nullptr; LibraryClass* lib_klass = nullptr;
    if(GetProgramOrLibraryClass(named, klass, lib_klass) && !(klass ? klass->HasGenerics() : lib_klass->HasGenerics())) {
      return klass ? klass->GetName() : lib_klass->GetName();
    }
  }

  for(Type* inner_type : inner) {
    const std::wstring found = PlainClassWithArguments(inner_type);
    if(!found.empty()) {
      return found;
    }
  }

  return L"";
}

/****************************
 * A type parameter written with type arguments of its own, 'T<Dog>', at any
 * depth of a type; empty if there is none
 ****************************/
std::wstring ContextAnalyzer::TypeParameterWithArguments(Type* type, Class* klass)
{
  if(!type) {
    return L"";
  }

  std::vector<Type*> inner = type->GetGenerics();
  if(type->GetType() == FUNC_TYPE) {
    inner = type->GetFunctionParameters();
    inner.push_back(type->GetFunctionReturn());
  }
  else if(type->GetType() != CLASS_TYPE) {
    return L"";
  }
  else if(type->HasGenerics()) {
    if(!type->GetMethodGeneric().empty()) {
      return type->GetMethodGeneric();
    }
    const std::wstring name = type->GetClassGeneric().empty() ? type->GetName() : type->GetClassGeneric();
    if(klass && klass->GetGenericClass(name)) {
      return name;
    }
  }

  for(Type* inner_type : inner) {
    const std::wstring found = TypeParameterWithArguments(inner_type, klass);
    if(!found.empty()) {
      return found;
    }
  }

  return L"";
}

/****************************
 * Whether a callee's declared type names classes only: none of its class's
 * type parameters (left when the receiver's arguments are not known) and no
 * type parameter of the method that the call did not bind
 ****************************/
bool ContextAnalyzer::IsDeclaredTypeKnown(Type* type, Class* klass, LibraryClass* lib_klass)
{
  if(!type || type->GetType() != CLASS_TYPE || !type->GetMethodGeneric().empty()) {
    return false;
  }

  const std::wstring name = type->GetClassGeneric().empty() ? type->GetName() : type->GetClassGeneric();
  if((klass ? klass->GenericIndex(name) : lib_klass->GenericIndex(name)) > -1) {
    return false;
  }

  const std::vector<Type*> type_args = type->GetGenerics();
  for(size_t i = 0; i < type_args.size(); ++i) {
    if(!IsDeclaredTypeKnown(type_args[i], klass, lib_klass)) {
      return false;
    }
  }

  return true;
}

/****************************
 * Resolves a class type and its type arguments to full names; false when one
 * of them is no class (a type parameter, for one)
 ****************************/
bool ContextAnalyzer::ResolveGenericArguments(Type* type)
{
  if(!type || type->GetType() != CLASS_TYPE || !ResolveClassEnumType(type)) {
    return false;
  }

  std::vector<Type*> type_args = type->GetGenerics();
  for(size_t i = 0; i < type_args.size(); ++i) {
    type_args[i] = TypeFactory::Instance()->MakeType(type_args[i]);
    if(!ResolveGenericArguments(type_args[i])) {
      return false;
    }
  }
  type->SetGenerics(type_args);

  return true;
}

/****************************
 * The first name in a type written in the method being analyzed that is no
 * class, enum or type parameter in scope; empty when all are
 ****************************/
std::wstring ContextAnalyzer::UnknownWrittenType(Type* type)
{
  if(!type) {
    return L"";
  }

  if(type->GetType() == FUNC_TYPE) {
    std::vector<Type*> parts = type->GetFunctionParameters();
    parts.push_back(type->GetFunctionReturn());
    for(size_t i = 0; i < parts.size(); ++i) {
      const std::wstring unknown = UnknownWrittenType(parts[i]);
      if(!unknown.empty()) {
        return unknown;
      }
    }
    return L"";
  }

  if(type->GetType() != CLASS_TYPE) {
    return L"";
  }

  if(type->GetMethodGeneric().empty() && TypeParameterName(type).empty() && !type->IsResolved()) {
    Type* named = TypeFactory::Instance()->MakeType(CLASS_TYPE, type->GetName());
    if(!IsRowTypeName(named->GetName()) && !ResolveClassEnumType(named)) {
      return type->GetName();
    }
  }

  const std::vector<Type*> type_args = type->GetGenerics();
  for(size_t i = 0; i < type_args.size(); ++i) {
    const std::wstring unknown = UnknownWrittenType(type_args[i]);
    if(!unknown.empty()) {
      return unknown;
    }
  }

  return L"";
}

/****************************
 * Whether the type arguments written after a call cannot be those of what a
 * method returns: it returns no class with type arguments, another number
 * of them, or other classes than the ones written. Nothing is reported. A
 * return that names a type parameter, the method's or its class's, is left
 * to the call (MarkAssertedArguments).
 ****************************/
bool ContextAnalyzer::WrittenResultRefuses(MethodCall* method_call, Type* rtrn, Class* klass, LibraryClass* lib_klass,
                                           const std::map<std::wstring, Type*> &bindings)
{
  if(!method_call->HasConcreteTypes() || method_call->GetCallType() != METHOD_CALL || !rtrn) {
    return false;
  }

  const std::vector<Type*> all_written = method_call->GetConcreteTypes();

  // A method that returns its own type parameter, 'Pick<T>(n : Int, x : T) ~
  // T': what is written after the call is that whole type, 'Pick(1, dog)<Dog>',
  // and not its type arguments (BindWrittenMethodGenerics). Read as the
  // arguments of a Dog, which takes none, the method was refused here and
  // the 'Pick(Float, Dog) ~ Cell<Dog>' beside it ran for an Int. Refused only
  // for what that check refuses: more than one type, or another type than
  // the arguments make of the parameter.
  if(!rtrn->GetMethodGeneric().empty()) {
    Type* bound = bindings.empty() ? nullptr : SubstituteMethodGenerics(rtrn, bindings);
    if(!bound || !OpenMethodGeneric(bound).empty()) {
      return false;
    }
    if(all_written.size() != 1) {
      return true;
    }
    Type* bound_to = TypeFactory::Instance()->MakeType(bound);
    Type* written_type = TypeFactory::Instance()->MakeType(all_written[0]);
    if(!ResolveGenericArguments(written_type) || !ResolveGenericArguments(bound_to)) {
      return false;
    }
    if(rtrn->GetDimension() > 0 && bound_to->GetDimension() >= rtrn->GetDimension()) {
      bound_to->SetDimension(bound_to->GetDimension() - rtrn->GetDimension());
    }
    return FormatGenericType(written_type) != FormatGenericType(bound_to) || written_type->GetDimension() != bound_to->GetDimension();
  }

  // (with what the arguments make of the method's own type parameters: a
  // 'Gen<T>(x : T) ~ Cell<T>' called with a Dog returns a Cell<Dog>)
  if(rtrn->HasMethodGeneric() && !bindings.empty()) {
    rtrn = SubstituteMethodGenerics(rtrn, bindings);
    if(!rtrn) {
      return false;
    }
  }

  // With what the receiver makes of its class's type parameters, as the check
  // after the call has it (MarkAssertedArguments): on a Picker<Dog>, 'Pick(Int)
  // ~ Cell<T>' returns a Cell<Dog>, so 'p->Pick(1)<Cat>' is the 'Pick(Float) ~
  // Cell<Cat>' beside it. The parameter was passed over, the first was chosen
  // and the call refused for the Dog. (Not where the receiver is the class's
  // own 'Picker<T>': the parameter stands.)
  const std::vector<Type*> receiver = CastReceiverType(method_call) ? CastReceiverType(method_call)->GetGenerics() :
    (method_call->GetEntry() && method_call->GetEntry()->GetType() ?
     method_call->GetEntry()->GetType()->GetGenerics() : method_call->GetReceiverGenerics());
  const size_t class_parameters = klass ? klass->GetGenericClasses().size() : (lib_klass ? lib_klass->GetGenericClasses().size() : 0);
  const bool receiver_says = class_parameters > 0 && receiver.size() == class_parameters;
  if(rtrn->GetType() == CLASS_TYPE && receiver_says) {
    const std::wstring parameter = rtrn->GetClassGeneric().empty() ? rtrn->GetName() : rtrn->GetClassGeneric();
    if((klass ? klass->GenericIndex(parameter) : lib_klass->GenericIndex(parameter)) > -1) {
      // the method returns the parameter itself, 'Get() ~ T': what is written
      // is the type arguments of what the receiver says it is, or that whole
      // type where it takes none ('c->Get()<Dog>' on a Cell<Dog>)
      Type* expected = SubstituteClassGenerics(rtrn, klass, lib_klass, receiver);
      if(!expected || expected->GetType() != CLASS_TYPE || expected->GetDimension() < rtrn->GetDimension() ||
         !IsDeclaredTypeKnown(expected, klass, lib_klass)) {
        return false;
      }
      Type* expected_whole = TypeFactory::Instance()->MakeType(expected);
      expected_whole->SetDimension(expected->GetDimension() - rtrn->GetDimension());
      if(!ResolveGenericArguments(expected_whole)) {
        return false;
      }
      std::vector<Type*> written_resolved;
      for(size_t i = 0; i < all_written.size(); ++i) {
        written_resolved.push_back(TypeFactory::Instance()->MakeType(all_written[i]));
        if(!ResolveGenericArguments(written_resolved.back())) {
          return false;
        }
      }
      const std::vector<Type*> expected_args = expected_whole->GetGenerics();
      if(expected_args.empty()) {
        return !(written_resolved.size() == 1 && FormatGenericType(expected_whole) == FormatGenericType(written_resolved[0]));
      }
      bool agrees = written_resolved.size() == expected_args.size();
      for(size_t i = 0; agrees && i < expected_args.size(); ++i) {
        agrees = FormatGenericType(expected_args[i]) == FormatGenericType(written_resolved[i]);
      }
      return !agrees;
    }
    if(rtrn->HasGenerics()) {
      rtrn = SubstituteClassGenerics(rtrn, klass, lib_klass, receiver);
    }
  }

  if(rtrn->GetType() != CLASS_TYPE) {
    return rtrn->GetType() != VAR_TYPE && rtrn->GetType() != ALIAS_TYPE;
  }

  if(rtrn->HasMethodGeneric() || !rtrn->GetClassGeneric().empty() || rtrn->GetDimension() > 0 || IsRowTypeName(rtrn->GetName()) ||
     (klass && (klass->GetGenericClass(rtrn->GetName()) || NamesTypeParameter(rtrn, klass))) ||
     (lib_klass && lib_klass->GenericIndex(rtrn->GetName()) > -1)) {
    return false;
  }

  const std::vector<Type*> written = method_call->GetConcreteTypes();
  const std::vector<Type*> declared = rtrn->GetGenerics();
  if(declared.empty()) {
    // (an enum, or a class that takes none)
    Type* plain = TypeFactory::Instance()->MakeType(CLASS_TYPE, rtrn->GetName());
    Class* plain_klass = nullptr; LibraryClass* plain_lib_klass = nullptr;
    if(!(klass ? ResolveClassEnumType(plain, klass) : ResolveClassEnumType(plain))) {
      return false;
    }
    return !GetProgramOrLibraryClass(plain, plain_klass, plain_lib_klass) || !(plain_klass ? plain_klass->HasGenerics() : plain_lib_klass->HasGenerics());
  }

  if(declared.size() != written.size()) {
    return true;
  }

  for(size_t i = 0; i < declared.size(); ++i) {
    if(!IsDeclaredTypeKnown(declared[i], klass, lib_klass)) {
      continue;
    }
    Type* declared_arg = TypeFactory::Instance()->MakeType(declared[i]);
    Type* written_arg = TypeFactory::Instance()->MakeType(written[i]);
    bool both = false;
    {
      OtherClassScope other_scope(skip_use_check, bundle, klass ? OtherClassBundle(klass) : nullptr);
      both = ResolveGenericArguments(declared_arg);
    }
    if(both && ResolveGenericArguments(written_arg) && FormatGenericType(declared_arg) != FormatGenericType(written_arg)) {
      return true;
    }
  }

  return false;
}

/****************************
 * Type arguments written after a call, 'map->GetValues()<Foo>', are taken as the
 * result's whether or not they are what the method returns. Where they are not
 * what its declaration and the receiver give, the result's type says so.
 ****************************/
void ContextAnalyzer::MarkAssertedArguments(MethodCall* method_call, Type* rtrn, Class* klass, LibraryClass* lib_klass)
{
  // a type written there is one: 'Id(dog)<NoSuchType>' compiled, as a Dog
  if(method_call->HasConcreteTypes() && method_call->GetCallType() == METHOD_CALL) {
    const std::vector<Type*> all_written = method_call->GetConcreteTypes();
    for(size_t i = 0; i < all_written.size(); ++i) {
      const std::wstring unknown = UnknownWrittenType(all_written[i]);
      if(!unknown.empty()) {
        ProcessPrimaryError(static_cast<Expression*>(method_call), L"Undefined class or enum: '" + FormatTypeString(unknown) +
                            L"', in the type arguments after '" + method_call->GetMethodName() + L"(..)'");
        return;
      }
    }
  }

  Type* eval_type = method_call->GetEvalType();
  // 'One()<String>' on a method that returns an Int, or nothing: there is no
  // class for the arguments to be of, and they were dropped without a word
  if(method_call->HasConcreteTypes() && method_call->GetCallType() == METHOD_CALL && rtrn && rtrn->GetType() != CLASS_TYPE &&
     rtrn->GetType() != VAR_TYPE && rtrn->GetType() != ALIAS_TYPE) {
    ProcessPrimaryError(static_cast<Expression*>(method_call), L"Type arguments follow a call that returns a generic class: '" +
                 method_call->GetMethodName() + L"' returns '" + DescribeFunctionType(rtrn) + L"'");
    return;
  }
  if(!method_call->HasConcreteTypes() || method_call->GetCallType() == NEW_INST_CALL || !eval_type || eval_type->GetType() != CLASS_TYPE) {
    return;
  }

  // 'Mk->Name()<String>->PrintLine()' on a method that returns a String: a
  // class that takes no type arguments. Assigned, the two types did not match
  // and that was said; with a call after it nothing looked.
  if(method_call->GetCallType() == METHOD_CALL && rtrn && rtrn->GetType() == CLASS_TYPE && rtrn->GetMethodGeneric().empty() &&
     rtrn->GetClassGeneric().empty() && !rtrn->HasGenerics() && !method_call->IsWrittenResult()) {
    Type* plain = TypeFactory::Instance()->MakeType(CLASS_TYPE, rtrn->GetName());
    Class* plain_klass = nullptr; LibraryClass* plain_lib_klass = nullptr;
    const bool is_parameter = (klass && klass->GetGenericClass(rtrn->GetName())) || (lib_klass && lib_klass->GenericIndex(rtrn->GetName()) > -1);
    // (or no class at all: an enum, 'Palette->Pick()<Dog>')
    // (a library's return names its class in full, and there is no class
    // of the program to read it in: with none the compiler stopped)
    if(!is_parameter && (klass ? ResolveClassEnumType(plain, klass) : ResolveClassEnumType(plain)) && (!GetProgramOrLibraryClass(plain, plain_klass, plain_lib_klass) ||
       !(plain_klass ? plain_klass->HasGenerics() : plain_lib_klass->HasGenerics()))) {
      ProcessPrimaryError(static_cast<Expression*>(method_call), L"Type arguments follow a call that returns a generic class: '" +
                          method_call->GetMethodName() + L"' returns '" + FormatTypeString(plain->GetName()) + L"'");
      method_call->SetEvalType(plain, false);
      return;
    }
  }

  // 'Make()<Dog, Cat>' for a 'Make() ~ Cell<Dog>': as many as the class
  // returned takes. More, or fewer, were passed over for a program's method.
  if(method_call->GetCallType() == METHOD_CALL && rtrn && rtrn->GetType() == CLASS_TYPE && rtrn->GetMethodGeneric().empty() &&
     rtrn->GetClassGeneric().empty() && rtrn->HasGenerics() && rtrn->GetGenerics().size() != method_call->GetConcreteTypes().size() &&
     !method_call->IsWrittenResult()) {
    ProcessPrimaryError(static_cast<Expression*>(method_call), L"Generic to concrete size mismatch");
    return;
  }

  const std::vector<Type*> receiver = CastReceiverType(method_call) ? CastReceiverType(method_call)->GetGenerics() :
    (method_call->GetEntry() && method_call->GetEntry()->GetType() ?
     method_call->GetEntry()->GetType()->GetGenerics() : method_call->GetReceiverGenerics());

  // What is written may say what the declaration leaves open, not something
  // else: 'v->Map(\(Cat) ~ Dog : ..)<Cat>' was a Vector<Cat> of the Dogs the
  // lambda made (and '<Dog>' refused), and 'Fn->MakeDogs()<Cat>' a Cell<Cat>.
  Type* expected = SubstituteMethodGenerics(SubstituteClassGenerics(rtrn, klass, lib_klass, receiver), method_call->GetMethodGenericBindings());
  const std::vector<Type*> written = method_call->GetConcreteTypes();
  // (where the method returns its class's type parameter, 'values->Get(i)<Vector<V>>',
  // what is written is that whole type and not its arguments)
  if(expected && expected->GetType() == CLASS_TYPE && rtrn->GetGenerics().size() == written.size() &&
     expected->GetGenerics().size() == written.size()) {
    const std::vector<Type*> expected_args = expected->GetGenerics();
    for(size_t i = 0; i < written.size(); ++i) {
      if(!IsDeclaredTypeKnown(expected_args[i], klass, lib_klass)) {
        continue;
      }
      Type* expected_arg = TypeFactory::Instance()->MakeType(expected_args[i]);
      Type* written_arg = TypeFactory::Instance()->MakeType(written[i]);
      if(ResolveGenericArguments(expected_arg) && ResolveGenericArguments(written_arg) &&
         FormatGenericType(expected_arg) != FormatGenericType(written_arg)) {
        ProcessError(static_cast<Expression*>(method_call), L"Invalid generic to concrete type mismatch '" +
                     DescribeFunctionType(written_arg) + L"' to '" + DescribeFunctionType(expected_arg) + L"'");
        // (the declared one from here on)
        std::vector<Type*> kept = eval_type->GetGenerics();
        if(i < kept.size()) {
          kept[i] = expected_arg;
          eval_type->SetGenerics(kept);
        }
      }
    }
  }

  // Where the method returns its class's type parameter, 'groups->Find(k)<
  // FloatArrayRef>' on a Map<IntRef, Vector<FloatArrayRef>>, what is written
  // is still the type arguments of what the call returns, and the receiver
  // says what those are. The first one written was taken as the whole
  // result instead, whatever it was: 'Find(k)<Dog>' gave a Dog.
  const std::wstring rtrn_parameter = rtrn && rtrn->GetType() == CLASS_TYPE && rtrn->GetMethodGeneric().empty() && (klass || lib_klass) ?
    (rtrn->GetClassGeneric().empty() ? rtrn->GetName() : rtrn->GetClassGeneric()) : L"";
  if(!rtrn_parameter.empty() && (klass ? klass->GenericIndex(rtrn_parameter) : lib_klass->GenericIndex(rtrn_parameter)) > -1 &&
     expected && expected->GetType() == CLASS_TYPE && expected->GetDimension() >= rtrn->GetDimension() &&
     IsDeclaredTypeKnown(expected, klass, lib_klass)) {
    // (what is written stands for the parameter: of an 'Items() ~ T[]' it is
    // the element. Only a return with no dimension was looked at, and
    // 'box->Items()<Cat>' on a Box<Dog> was a Dog[] without a word.)
    Type* expected_whole = TypeFactory::Instance()->MakeType(expected);
    expected_whole->SetDimension(expected->GetDimension() - rtrn->GetDimension());
    if(ResolveGenericArguments(expected_whole)) {
      std::vector<Type*> written_resolved;
      bool resolved = true;
      std::wstring written_text;
      for(size_t i = 0; i < written.size(); ++i) {
        written_resolved.push_back(TypeFactory::Instance()->MakeType(written[i]));
        resolved = resolved && ResolveGenericArguments(written_resolved.back());
        written_text += (i > 0 ? L", " : L"") + DescribeFunctionType(written_resolved.back());
      }
      const std::vector<Type*> expected_args = expected_whole->GetGenerics();
      std::wstring expected_text;
      bool agrees = written.size() == expected_args.size();
      for(size_t i = 0; i < expected_args.size(); ++i) {
        expected_text += (i > 0 ? L", " : L"") + DescribeFunctionType(expected_args[i]);
        agrees = agrees && i < written_resolved.size() && FormatGenericType(expected_args[i]) == FormatGenericType(written_resolved[i]);
      }
      // (a class with no type arguments, named whole: 'c->Get()<Dog>' on a Cell<Dog>)
      if(expected_args.empty()) {
        agrees = written.size() == 1 && FormatGenericType(expected_whole) == FormatGenericType(written_resolved[0]);
        expected_text = DescribeFunctionType(expected_whole);
      }
      if(resolved && !agrees) {
        Type* expected_result = TypeFactory::Instance()->MakeType(expected_whole);
        expected_result->SetDimension(expected->GetDimension());
        ProcessPrimaryError(static_cast<Expression*>(method_call), L"Invalid generic to concrete type mismatch '" + written_text + L"' to '" +
                            expected_text + L"': '" + method_call->GetMethodName() + L"' returns '" + DescribeFunctionType(expected_result) + L"'" +
                            (expected_args.empty() ? L"" : L"\n\tWrite its type arguments after the call, '" + method_call->GetMethodName() +
                             L"(..)<" + expected_text + L">', or leave them out"));
        // (and that is what it is from here on)
        method_call->SetEvalType(expected_result, false);
        return;
      }
      // (an array of a class with no type arguments, named by its element:
      // the result has none to compare with a variable's)
      if(resolved && agrees && expected_args.empty() && rtrn->GetDimension() > 0) {
        method_call->SetWrittenResult(true);
      }
    }
  }

  eval_type->SetAsserted(FormatGenericType(SubstituteClassGenerics(rtrn, klass, lib_klass, receiver)) != FormatGenericType(eval_type));
}

/****************************
 * False when two type arguments of one generic class cannot stand for each
 * other: the parameter's ('IntRef' in 'Vector<IntRef>', after a candidate's
 * bindings were put in) and the argument's ('String' in 'Vector<String>').
 *
 * The rule is the one a call is resolved by (CheckGenericEqualTypes): the same
 * class, or, for a type parameter declared 'out' or 'in', a class that derives
 * from the other in that direction. It is applied to their own type arguments
 * in turn ('Map<String, Vector<IntRef>>'). Anything that is not two classes
 * this finds -- a type parameter of the class the call stands in, a class with
 * a generic interface, which the resolver compares by that interface -- counts
 * as fitting.
 ****************************/
bool ContextAnalyzer::GenericArgumentMayFit(Type* param_argument, Type* argument_argument, GenericVariance variance, Class* context, bool exact)
{
  // inside an argument that must be the same type, nothing varies
  if(exact) {
    variance = GENERIC_INVARIANT;
  }

  if(!param_argument || !argument_argument || param_argument->GetType() != CLASS_TYPE ||
     argument_argument->GetType() != CLASS_TYPE) {
    return true;
  }

  // resolved on copies (resolving renames a type in place)
  Type* param_type = TypeFactory::Instance()->MakeType(param_argument);
  Type* argument_type = TypeFactory::Instance()->MakeType(argument_argument);
  Class* param_klass = nullptr; LibraryClass* param_lib_klass = nullptr;
  Class* argument_klass = nullptr; LibraryClass* argument_lib_klass = nullptr;
  // 'context' is the program class whose constructor declares the parameter
  if(!(context ? ResolveClassEnumType(param_type, context) : ResolveClassEnumType(param_type)) ||
     !GetProgramOrLibraryClass(param_type, param_klass, param_lib_klass) ||
     !ResolveClassEnumType(argument_type) || !GetProgramOrLibraryClass(argument_type, argument_klass, argument_lib_klass)) {
    return true;
  }

  if((param_klass && param_klass->HasGenericInterface()) || (param_lib_klass && param_lib_klass->HasGenericInterface()) ||
     (argument_klass && argument_klass->HasGenericInterface()) || (argument_lib_klass && argument_lib_klass->HasGenericInterface())) {
    return true;
  }

  const std::wstring param_class_name = param_klass ? param_klass->GetName() : param_lib_klass->GetName();
  const std::wstring argument_class_name = argument_klass ? argument_klass->GetName() : argument_lib_klass->GetName();
  if(param_class_name != argument_class_name) {
    switch(variance) {
    case GENERIC_COVARIANT:
      // 'out': the argument's may derive from the parameter's
      return ValidDownCast(param_class_name, argument_klass, argument_lib_klass) || OtherBoundMeets(argument_argument, param_class_name);

    case GENERIC_CONTRAVARIANT:
      // 'in': the parameter's may derive from the argument's
      return ValidDownCast(argument_class_name, param_klass, param_lib_klass) || OtherBoundMeets(param_argument, argument_class_name);

    default:
      return false;
    }
  }

  // The same class: its own type arguments decide. Under an invariant
  // parameter they must be the same ones -- a Vector<Src<Dog>> is no
  // Vector<Src<Animal>>, whatever Src<out T> allows by itself, since a
  // Src<Cat> can be added to the second. Under 'in' the two change places.
  if(variance == GENERIC_CONTRAVARIANT) {
    return GenericArgumentsMayFit(argument_type, param_type, argument_klass, argument_lib_klass, nullptr, false);
  }
  return GenericArgumentsMayFit(param_type, argument_type, param_klass, param_lib_klass, context, variance == GENERIC_INVARIANT);
}

/****************************
 * True when an assignment's value may name 'value_arg' where the variable's
 * class names 'declared_arg' as its type argument 'index': the parameter is
 * declared 'out' and the value's is a subclass, or 'in' and it is a parent.
 * A call's argument was always matched so; an assignment compared the names.
 ****************************/
bool ContextAnalyzer::VariantArgumentFits(Type* declared, size_t index, Type* declared_arg, Type* value_arg)
{
  Class* klass = nullptr; LibraryClass* lib_klass = nullptr;
  if(!declared || !GetProgramOrLibraryClass(declared, klass, lib_klass)) {
    return false;
  }

  // (an array is written to: a Src[]<Dog> is no Src[]<Animal>)
  GenericVariance variance = GENERIC_INVARIANT;
  if(declared->GetDimension() > 0) {
    return false;
  }
  if(klass && index < klass->GetGenericClasses().size()) {
    variance = klass->GetGenericClasses()[index]->GetVariance();
  }
  else if(lib_klass && index < lib_klass->GetGenericClasses().size()) {
    variance = lib_klass->GetGenericClasses()[index]->GetVariance();
  }
  if(variance == GENERIC_INVARIANT) {
    return false;
  }

  Type* sub_arg = variance == GENERIC_COVARIANT ? value_arg : declared_arg;
  Type* super_arg = variance == GENERIC_COVARIANT ? declared_arg : value_arg;
  Class* sub_klass = nullptr; LibraryClass* sub_lib_klass = nullptr;
  Class* super_klass = nullptr; LibraryClass* super_lib_klass = nullptr;
  if(!GetProgramOrLibraryClass(sub_arg, sub_klass, sub_lib_klass) || !GetProgramOrLibraryClass(super_arg, super_klass, super_lib_klass)) {
    return false;
  }
  const std::wstring super_name = super_klass ? super_klass->GetName() : super_lib_klass->GetName();
  return ValidDownCast(super_name, sub_klass, sub_lib_klass) || OtherBoundMeets(sub_arg, super_name);
}

/****************************
 * False when a parameter and an argument of the same generic class name type
 * arguments that cannot stand for each other (GenericArgumentMayFit). One
 * that names none, or a different number of them, is left to the resolver.
 ****************************/
bool ContextAnalyzer::GenericArgumentsMayFit(Type* param, Type* arg, Class* klass, LibraryClass* lib_klass, Class* context, bool exact)
{
  if(!param->HasGenerics() || !arg->HasGenerics()) {
    return true;
  }

  const std::vector<Type*> param_arguments = param->GetGenerics();
  const std::vector<Type*> argument_arguments = arg->GetGenerics();
  if(param_arguments.size() != argument_arguments.size()) {
    return true;
  }

  // (an array's elements keep their type arguments)
  if(param->GetDimension() > 0 || arg->GetDimension() > 0) {
    exact = true;
  }

  for(size_t i = 0; i < param_arguments.size(); ++i) {
    GenericVariance variance = GENERIC_INVARIANT;
    if(klass && i < klass->GetGenericClasses().size()) {
      variance = klass->GetGenericClasses()[i]->GetVariance();
    }
    else if(lib_klass && i < lib_klass->GetGenericClasses().size()) {
      variance = lib_klass->GetGenericClasses()[i]->GetVariance();
    }

    if(!GenericArgumentMayFit(param_arguments[i], argument_arguments[i], variance, context, exact)) {
      return false;
    }
  }

  return true;
}

/****************************
 * False when an argument of this type cannot be passed for a parameter of
 * this type, whatever conversion, boxing, unboxing or widening the call is
 * allowed: a String for an IntRef, an Int[] for an Int, a Widget for a Float,
 * a Vector<String> for a Vector<IntRef>.
 * Anything this cannot tell -- a function type, a class it does not find (a
 * type parameter of the class the call stands in), the classes of two arrays
 * that are not one generic class -- counts as passable, so the answer errs
 * towards the candidate.
 *
 * The type arguments of a generic used to count as passable too. With
 * 'New(a : T, b : Vector<String>, c : Vector<IntRef>)' and
 * 'New(a : String, b : Vector<IntRef>, c : Vector<T>)', a call with a String, a
 * Vector<String> and a Vector<IntRef> kept the second constructor -- only the
 * outer Vector was compared -- and its T, IntRef, was reported as a conflict
 * with the first one's String.
 *
 * Used only to set aside constructors while a generic class's type arguments
 * are inferred (InferNewTypeArguments); the call itself is resolved by
 * ResolveMethodCall as it always was.
 ****************************/
bool ContextAnalyzer::ArgumentMayFit(Type* param, Type* arg, int arg_dimension, Expression* argument, Class* klass)
{
  if(!param || !arg || param->GetType() == FUNC_TYPE || arg->GetType() == FUNC_TYPE ||
     param->GetType() == VAR_TYPE || arg->GetType() == VAR_TYPE || param->GetType() == ALIAS_TYPE || arg->GetType() == ALIAS_TYPE) {
    return true;
  }

  // Nil is a value of every class and of every array
  if(arg->GetType() == NIL_TYPE) {
    return param->GetType() == CLASS_TYPE || param->GetDimension() > 0;
  }

  if(param->GetType() == NIL_TYPE) {
    return true;
  }

  // an array for one value, or one value for an array
  if(param->GetDimension() != arg_dimension) {
    return false;
  }

  const bool param_class = param->GetType() == CLASS_TYPE;
  const bool arg_class = arg->GetType() == CLASS_TYPE;

  // arrays: of the same primitive, or of classes. Of two class arrays only
  // the type arguments of one generic class are compared (below), as the
  // resolver compares them (MatchCallingParameter).
  const bool is_array = arg_dimension > 0;
  if(is_array && !(param_class && arg_class)) {
    return !param_class && !arg_class && param->GetType() == arg->GetType();
  }

  // the classes, resolved on copies (resolving renames a type in place)
  Type* param_type = param;
  Class* param_klass = nullptr; LibraryClass* param_lib_klass = nullptr;
  bool param_enum = false;
  if(param_class) {
    param_type = TypeFactory::Instance()->MakeType(param);
    param_type->SetDimension(0);
    bool param_known = false;
    if(klass ? ResolveClassEnumType(param_type, klass) : ResolveClassEnumType(param_type)) {
      param_enum = HasProgramOrLibraryEnum(param_type->GetName());
      param_known = param_enum || GetProgramOrLibraryClass(param_type, param_klass, param_lib_klass);
    }
    if(!param_known) {
      return true;
    }
  }

  Type* arg_type = arg;
  Class* arg_klass = nullptr; LibraryClass* arg_lib_klass = nullptr;
  bool arg_enum = false;
  if(arg_class) {
    arg_type = TypeFactory::Instance()->MakeType(arg);
    arg_type->SetDimension(0);
    bool arg_known = false;
    if(ResolveClassEnumType(arg_type)) {
      arg_enum = HasProgramOrLibraryEnum(arg_type->GetName()) ||
        (argument && argument->GetExpressionType() == METHOD_CALL_EXPR && static_cast<MethodCall*>(argument)->GetEnumItem());
      arg_known = arg_enum || GetProgramOrLibraryClass(arg_type, arg_klass, arg_lib_klass);
    }
    if(!arg_known) {
      return true;
    }
  }

  if(is_array) {
    const bool same_class = (param_klass || param_lib_klass) && param_klass == arg_klass && param_lib_klass == arg_lib_klass;
    return !same_class || GenericArgumentsMayFit(param_type, arg_type, param_klass, param_lib_klass, klass);
  }

  EntryType held;
  if(!param_class) {
    // a primitive parameter: a primitive that converts, an enum item, or a
    // holder whose value converts
    if(!arg_class) {
      return PrimitiveConverts(param->GetType(), arg->GetType());
    }
    if(arg_enum) {
      return param->GetType() != BOOLEAN_TYPE && param->GetType() != FLOAT_TYPE;
    }
    return HolderPrimitive(arg_type, held) && PrimitiveConverts(param->GetType(), held);
  }

  if(!arg_class) {
    // a primitive argument: for its holder (boxed), or for an enum
    if(param_enum) {
      return arg->GetType() != BOOLEAN_TYPE && arg->GetType() != FLOAT_TYPE;
    }
    return HolderPrimitive(param_type, held) && PrimitiveConverts(held, arg->GetType());
  }

  // two classes: the same one, an enum item for a holder, or the argument's
  // class is the parameter's, derives from it or implements it
  if(param_enum || arg_enum) {
    return (param_enum && arg_enum) ? param_type->GetName() == arg_type->GetName() :
      (arg_enum && HolderPrimitive(param_type, held));
  }

  const std::wstring param_class_name = param_klass ? param_klass->GetName() : param_lib_klass->GetName();
  const std::wstring arg_class_name = arg_klass ? arg_klass->GetName() : arg_lib_klass->GetName();
  if(param_class_name == arg_class_name) {
    // one generic class: its type arguments, as the resolver compares them
    return GenericArgumentsMayFit(param_type, arg_type, param_klass, param_lib_klass, klass);
  }

  return ValidDownCast(param_class_name, arg_klass, arg_lib_klass) || OtherBoundMeets(arg_type, param_class_name);
}

/****************************
 * Gives a constructor call of a
 * generic class the type
 * arguments that were not
 * written. In order:
 *
 *  1. the declared type the object
 *     is stored into or returned
 *     as, when it is the same
 *     class: 'v : Vector<Foo> :=
 *     Vector->New();'
 *  2. the arguments, when one
 *     constructor takes that many:
 *     'Pair->New(a, b)'
 *
 * The result is set as if '<..>'
 * had been written, so every check
 * that follows is the one an
 * explicit call gets. Returns false
 * after reporting that the
 * arguments do not settle them.
 ****************************/
bool ContextAnalyzer::InferNewTypeArguments(Class* klass, LibraryClass* lib_klass, MethodCall* method_call, const int depth)
{
  if(method_call->GetCallType() != NEW_INST_CALL || !method_call->GetConcreteTypes().empty()) {
    return true;
  }

  const size_t generic_count = klass ? klass->GetGenericClasses().size() : lib_klass->GetGenericClasses().size();
  if(!generic_count || (klass && klass->GetAnonymousCall()) || !GetConcreteTypes(method_call).empty()) {
    return true;
  }

  const std::wstring class_name = klass ? klass->GetName() : lib_klass->GetName();

  // 1. the declared type: of the variable, field, element or return the call is stored as,
  // or of the map whose literal has the call as an entry's value
  Type* declared = nullptr;
  if(expected_new_call == method_call && expected_new_type) {
    declared = expected_new_type;
    expected_new_call = nullptr;
    expected_new_type = nullptr;
  }
  else {
    std::map<MethodCall*, Type*>::iterator noted = expected_entry_types.find(method_call);
    if(noted != expected_entry_types.end()) {
      declared = noted->second;
      expected_entry_types.erase(noted);
    }
  }

  if(declared) {
    Type* expected = declared;

    Class* expected_klass = nullptr; LibraryClass* expected_lib_klass = nullptr;
    if(ResolveClassEnumType(expected) && GetProgramOrLibraryClass(expected, expected_klass, expected_lib_klass) &&
       expected_klass == klass && expected_lib_klass == lib_klass && expected->GetGenerics().size() == generic_count) {
      std::vector<Type*> concrete_types;
      const std::vector<Type*> expected_generics = expected->GetGenerics();
      for(size_t i = 0; i < expected_generics.size(); ++i) {
        concrete_types.push_back(WrittenTypeArgument(expected_generics[i]));
      }
      method_call->SetConcreteTypes(concrete_types);
      return true;
    }
  }

  // 2. the arguments
  ExpressionList* call_params = method_call->GetCallingParameters();
  if(!call_params || call_params->HasNames()) {
    return true;
  }

  const std::vector<Expression*> arguments = call_params->GetExpressions();
  if(arguments.empty()) {
    return true;
  }

  // the parameter types of the constructors that take this many arguments
  std::vector<std::vector<Type*> > candidates;
  if(klass) {
    std::vector<Method*> constructors = klass->GetUnqualifiedMethods(L"New");
    for(size_t i = 0; i < constructors.size(); ++i) {
      std::vector<Declaration*> declarations = constructors[i]->GetDeclarations()->GetDeclarations();
      if(declarations.size() == arguments.size()) {
        std::vector<Type*> params;
        for(size_t j = 0; j < declarations.size(); ++j) {
          params.push_back(declarations[j]->GetEntry() ? declarations[j]->GetEntry()->GetType() : nullptr);
        }
        candidates.push_back(std::move(params));
      }
    }
  }
  else {
    std::vector<LibraryMethod*> constructors = lib_klass->GetUnqualifiedMethods(L"New");
    for(size_t i = 0; i < constructors.size(); ++i) {
      std::vector<Type*> params = constructors[i]->GetDeclarationTypes();
      if(params.size() == arguments.size()) {
        candidates.push_back(std::move(params));
      }
    }
  }

  // none: the call is reported as it always was
  if(candidates.empty()) {
    return true;
  }

  // Each constructor that takes this many arguments is matched against them.
  // One that leaves a type parameter without a class, or gives one two
  // classes, says nothing. The type arguments are settled when every
  // constructor that says something says the same.
  //
  // A constructor that could not be called with these arguments says nothing
  // either, when another could. Matching looks only at the parameters that
  // name a type parameter, so with 'New(left : T, right : Widget)' and
  // 'New(left : IntRef, right : T)', 'Pair->New("left", widget)' had the second
  // constructor say T is Widget -- though a String is no IntRef -- and the call
  // was refused as a conflict before overload resolution could discard it. Each
  // settled constructor's parameters are therefore checked against the
  // arguments with its own bindings in place (ArgumentMayFit). When none could
  // be called, all of them count as before, and the call is reported as it
  // always was.
  const std::wstring written = FormatTypeString(class_name) + L"->New(..)<..>";
  std::wstring first_error;
  std::vector<std::vector<Type*> > settled_bindings;
  std::vector<bool> settled_viable;
  bool any_viable = false;
  for(size_t c = 0; c < candidates.size(); ++c) {
    std::wstring error;
    std::vector<Type*> candidate_bindings(generic_count, nullptr);
    const std::vector<Type*> params = candidates[c];
    std::vector<Type*> argument_types(params.size(), nullptr);
    std::vector<int> argument_dimensions(params.size(), 0);
    bool settled = true;
    for(size_t i = 0; settled && i < params.size(); ++i) {
      Type* arg = arguments[i]->GetExpressionType() == LAMBDA_EXPR ? nullptr : GetExpressionType(arguments[i], depth + 1);
      if(!arg) {
        continue;
      }
      const int arg_dimension = IsScalar(arguments[i]) ? 0 : arg->GetDimension();
      argument_types[i] = arg;
      argument_dimensions[i] = arg_dimension;
      settled = UnifyClassGeneric(params[i], arg, arg_dimension, klass, lib_klass, candidate_bindings, error);
    }

    for(size_t i = 0; settled && i < candidate_bindings.size(); ++i) {
      if(!candidate_bindings[i]) {
        const std::wstring generic_name = klass ? klass->GetGenericClasses()[i]->GetName() : lib_klass->GetGenericClasses()[i]->GetName();
        error = L"no argument gives type parameter '" + FormatTypeString(generic_name) + L"' a class";
        settled = false;
      }
    }

    if(!settled) {
      if(first_error.empty()) {
        first_error = std::move(error);
      }
      continue;
    }

    bool viable = true;
    for(size_t i = 0; viable && i < params.size(); ++i) {
      if(argument_types[i]) {
        viable = ArgumentMayFit(SubstituteClassGenerics(params[i], klass, lib_klass, candidate_bindings), argument_types[i],
                                argument_dimensions[i], arguments[i], klass);
      }
    }
    any_viable = any_viable || viable;
    settled_viable.push_back(viable);
    settled_bindings.push_back(std::move(candidate_bindings));
  }

  std::vector<Type*> bindings;
  for(size_t c = 0; c < settled_bindings.size(); ++c) {
    if(any_viable && !settled_viable[c]) {
      continue;
    }

    std::vector<Type*> &candidate_bindings = settled_bindings[c];
    if(bindings.empty()) {
      bindings = std::move(candidate_bindings);
      continue;
    }

    for(size_t i = 0; i < bindings.size(); ++i) {
      if(FormatGenericType(bindings[i]) != FormatGenericType(candidate_bindings[i])) {
        const std::wstring generic_name = klass ? klass->GetGenericClasses()[i]->GetName() : lib_klass->GetGenericClasses()[i]->GetName();
        ProcessError(static_cast<Expression*>(method_call), L"Cannot infer the type arguments of '" + FormatTypeString(class_name) +
                     L"': its constructors make type parameter '" + FormatTypeString(generic_name) + L"' both '" +
                     FormatGenericType(bindings[i]) + L"' and '" + FormatGenericType(candidate_bindings[i]) +
                     L"'\n\tWrite them: " + written);
        return false;
      }
    }
  }

  if(bindings.empty()) {
    ProcessError(static_cast<Expression*>(method_call), L"Cannot infer the type arguments of '" + FormatTypeString(class_name) +
                 L"': " + first_error + L"\n\tWrite them: " + written);
    return false;
  }

  method_call->SetConcreteTypes(bindings);
  return true;
}

/****************************
 * Whether the method being analyzed may call a program class's method: any
 * that is not private, its own class's, and those of the classes its class
 * derives from (the check a chosen method is held to in AnalyzeMethodCall)
 ****************************/
bool ContextAnalyzer::CanReachMethod(Method* method)
{
  if(!current_method || method->GetClass() == current_method->GetClass()) {
    return true;
  }

  const bool is_private = method->IsStatic() ? method->GetMethodType() == PRIVATE_METHOD :
    (method->GetMethodType() == PRIVATE_METHOD || method->GetMethodType() == NEW_PRIVATE_METHOD);
  if(!is_private) {
    return true;
  }

  Class* parent = current_method->GetClass()->GetParent();
  for(int levels = 0; parent && levels < 256; ++levels) {
    if(parent == method->GetClass()) {
      return true;
    }
    parent = parent->GetParent();
  }

  return false;
}

bool ContextAnalyzer::IsPrivateLibraryMethod(LibraryMethod* lib_method)
{
  return lib_method->GetMethodType() == PRIVATE_METHOD || lib_method->GetMethodType() == NEW_PRIVATE_METHOD;
}

/****************************
 * True where 'left' is at least as near as 'right' to every argument and
 * nearer to one (RemoveBeatenMatches)
 ****************************/
bool ContextAnalyzer::CloserInEvery(const std::vector<int> &left, const std::vector<int> &right)
{
  if(left.size() != right.size() || left.empty()) {
    return false;
  }

  bool nearer = false;
  for(size_t i = 0; i < left.size(); ++i) {
    if(left[i] > right[i]) {
      return false;
    }
    else if(left[i] < right[i]) {
      nearer = true;
    }
  }

  return nearer;
}

/****************************
 * Why a method with type parameters of its own cannot take a call: one of
 * them is in what it returns alone, and nothing is written after the call
 * to say what it is. Empty where they are all fixed.
 ****************************/
std::wstring ContextAnalyzer::OpenGenericError(Type* rtrn, const std::map<std::wstring, Type*> &bindings, MethodCall* method_call)
{
  if(!rtrn || !rtrn->HasMethodGeneric() || method_call->HasConcreteTypes()) {
    return L"";
  }

  const std::wstring open = OpenMethodGeneric(SubstituteMethodGenerics(rtrn, bindings));
  if(open.empty()) {
    return L"";
  }

  return L"Type parameter '" + open + L"' of '" + method_call->GetMethodName() +
    L"' is not fixed by the arguments: write what the call returns after it, '" + method_call->GetMethodName() + L"(..)<...>'";
}

/****************************
 * A library class's methods of a name with those it inherits, nearest
 * class first, as a program's class lists them (GetAllUnqualifiedMethods).
 * One a child declares again is listed once, as the child's. The parents
 * were only asked when the class itself took the call in no way, so with
 * 'Pick(Dog)' in the parent and 'Pick(Animal)' in the child a Dog went to
 * the child's from a library and to the parent's from source.
 ****************************/
std::vector<LibraryMethod*> ContextAnalyzer::InheritedLibraryMethods(LibraryClass* klass, const std::wstring &method_name)
{
  std::vector<LibraryMethod*> results = klass->GetUnqualifiedMethods(method_name);
  if(method_name == L"New") {
    return results;
  }

  std::set<std::wstring> seen;
  for(size_t i = 0; i < results.size(); ++i) {
    const std::wstring &name = results[i]->GetName();
    const size_t start = name.find(L':');
    seen.insert(start == std::wstring::npos ? name : name.substr(start));
  }

  const std::vector<std::wstring> uses = program->GetLibUses(current_class ? current_class->GetFileName() : L"");
  LibraryClass* parent = SearchLibraryClasses(klass->GetParentName(), uses);
  for(int levels = 0; parent && levels < 256; ++levels) {
    std::vector<LibraryMethod*> inherited = parent->GetUnqualifiedMethods(method_name);
    for(size_t i = 0; i < inherited.size(); ++i) {
      const std::wstring &name = inherited[i]->GetName();
      const size_t start = name.find(L':');
      if(seen.insert(start == std::wstring::npos ? name : name.substr(start)).second) {
        results.push_back(inherited[i]);
      }
    }
    parent = SearchLibraryClasses(parent->GetParentName(), uses);
  }

  return results;
}

/****************************
 * Resolves method calls
 ****************************/
Method* ContextAnalyzer::ResolveMethodCall(Class* klass, MethodCall* method_call, const int depth, Type* receiver)
{
  // (the question is asked of this call alone: one made while it is tried,
  // the 'IntRef->New(1)' that boxes an argument, is resolved as any other)
  const bool probing = resolve_probe;
  resolve_probe = false;
  defer_to_library_parent = false;
  if(!probing && tied_call == method_call) {
    tied_call = nullptr;
  }
  // a primitive receiver is parameter 0 of a static function (see AnalyzeMethodCall)
  const size_t offset = receiver ? 1 : 0;
  const std::wstring method_name = method_call->GetMethodName();
  ExpressionList* calling_params = method_call->GetCallingParameters();
  std::vector<Expression*> expr_params = calling_params->GetExpressions();
  std::vector<Method*> candidates = klass->GetAllUnqualifiedMethods(method_name);

  // save all valid candidates; a generic method's type arguments, per candidate (#1242)
  std::vector<MethodCallSelection*> matches;
  // Boxing an argument for one method analyzes 'IntRef->New(arg)', which casts
  // 'arg' for that constructor. Each method is tried against the arguments
  // as they were written, and so is the one that is chosen.
  const std::vector<ArgumentTypes> written_types = SaveArgumentTypes(expr_params);
  bool any_boxed = false;
  std::map<Method*, std::map<std::wstring, Type*> > candidate_bindings;
  std::wstring generic_error;
  std::map<const void*, std::wstring> generic_errors;
  for(size_t i = 0; i < candidates.size(); ++i) {
    // match parameter sizes
    Method* candidate = candidates[i];
    std::vector<Declaration*> method_parms = candidate->GetDeclarations()->GetDeclarations();

    if(expr_params.size() + offset == method_parms.size() &&
       (!receiver || (candidate->IsStatic() && IsReceiverParameter(method_parms[0]->GetEntry()->GetType(), receiver)))) {
      // a generic method: infer its type arguments from the arguments (#1242)
      std::map<std::wstring, Type*> bindings;
      std::wstring open_error;
      if(IsGenericMethod(candidate)) {
        std::wstring error;
        if(!InferMethodGenerics(candidate, expr_params, bindings, error, depth)) {
          if(generic_error.empty()) {
            generic_error = error;
          }
          generic_errors[candidate] = error;
          continue;
        }
        candidate_bindings[candidate] = bindings;
        open_error = OpenGenericError(candidate->GetReturn(), bindings, method_call);
      }

      // box and unbox parameters
      if(any_boxed) {
        RestoreArgumentTypes(written_types);
      }
      std::vector<Expression*> boxed_resolved_params;
      std::vector<int> box_ranks;
      for(size_t j = 0; j < expr_params.size(); ++j) {
        // cannot be set to method, need to preserve test against other selections
        Expression* expr_param = expr_params[j];
        Type* expr_type = expr_param->GetEvalType();
        Type* method_type = SubstituteAlong(method_parms[j + offset]->GetEntry()->GetType(), ResolveGenericParam(method_parms[j + offset]->GetEntry()->GetType(), method_call, klass, nullptr, false), bindings);

        // a primitive its holder cannot take (an Int for a BoolRef) is not
        // boxed: this method does not fit, and another may.
        //
        // Boxing is tried only where the rank says the holder takes the value.
        // It builds and analyzes 'IntRef->New(arg)', and that analysis reports
        // an error of its own when the constructor does not fit, which stays
        // reported whichever method is chosen. It was tried for rank 0 too:
        // with Pick(Int[], Float) and Pick(IntRef, Float), 'Pick(values, 1)'
        // on an Int[] was refused for the candidate that was not chosen
        // ("IntRef->New(Int[])"), and 'Take(5)' for Take(IntRef[]) compiled,
        // passing one holder as the array.
        const int box_rank = BoxingRank(method_type, expr_param, depth);
        Expression* boxed_param = box_rank > 0 ? BoxExpression(method_type, expr_param, depth) : nullptr;
        box_ranks.push_back(boxed_param ? box_rank : 0);
        if(boxed_param) {
          any_boxed = true;
          boxed_resolved_params.push_back(boxed_param);
        }
        else if((boxed_param = UnboxingExpression(expr_type, expr_param, false, depth))) {
          boxed_resolved_params.push_back(boxed_param);
        }
        // add default
        if(!boxed_param) {
          boxed_resolved_params.push_back(expr_param);
        }
      }

#ifdef _DEBUG
      assert(boxed_resolved_params.size() == expr_params.size());
#endif

      MethodCallSelection* match = new MethodCallSelection(candidate, boxed_resolved_params);
      for(size_t j = 0; j < boxed_resolved_params.size(); ++j) {
        Type* method_type = SubstituteAlong(method_parms[j + offset]->GetEntry()->GetType(), ResolveGenericParam(method_parms[j + offset]->GetEntry()->GetType(), method_call, klass, nullptr, false), bindings);
        // add parameter match: a boxed argument fits, but less well than one
        // that is the parameter's type or converts to it
        const int compare = box_ranks[j] ? box_ranks[j] : MatchCallingParameter(boxed_resolved_params[j], method_type, klass, nullptr, depth);
        match->AddParameterMatch(compare);
        match->AddParameterDetail(ParameterDetail(method_parms[j + offset]->GetEntry()->GetType(), method_type, boxed_resolved_params[j], compare, depth));
        match->AddParameterCloseness(ParameterCloseness(method_type, expr_params[j], boxed_resolved_params[j], compare, depth));
      }
      if(!open_error.empty()) {
        match->SetUnbound();
        generic_errors[candidate] = open_error;
      }
      matches.push_back(match);
    }
  }

  if(any_boxed) {
    RestoreArgumentTypes(written_types);
  }
  SettleDifferingArguments(matches);

  // (a call on a value of a type parameter with several bounds: the method
  // chosen among all the bounds', SelectBoundClass)
  const bool bound_chosen = !probing && bound_choice_call == method_call;
  for(size_t i = 0; bound_chosen && i < matches.size(); ++i) {
    if(bound_choice_names.find(matches[i]->GetMethod()->GetEncodedName()) == bound_choice_names.end()) {
      matches[i]->SetBeaten();
    }
  }

  // A private method the call cannot reach is no candidate where one it can
  // reach takes the call: a parent's private 'Pick(Int)' was listed with the
  // child's public 'Pick(Float)', was the nearer to a 1, and the call was
  // refused for it. Nor is a method that needs an instance where the call
  // has none: 'Pick(1, dog)' in a function, or 'K->Pick(1, dog)', took the
  // method 'Pick(Int, Mammal)' before the function 'Pick(Int, Animal)' and
  // was refused for want of an instance. Where no other takes the call it is
  // chosen as before, and the call is refused for it.
  // Nor one that is called on this instance only (SelfOnlyCall) where the
  // call is on another: in a Source<out T>, 'other->Set(dog)' took the private
  // 'Set(T)' before the public 'Set(Base)' and was refused for it.
  std::vector<bool> reaches;
  {
    bool reachable = false;
    for(size_t i = 0; i < matches.size(); ++i) {
      // (nor one that does not return what is written after the call, where
      // another does: 'Pick(dog)<Dog>' took the 'Pick(Dog) ~ Cell<Cat>' before
      // the 'Pick(Animal) ~ Cell<Dog>' and was refused for the Cat)
      reaches.push_back(CanReachMethod(matches[i]->GetMethod()) && (resolve_is_expr || !InvalidStatic(method_call, matches[i]->GetMethod())) &&
                        !SelfOnlyRefuses(method_call, matches[i]->GetMethod()) &&
                        !WrittenResultRefuses(method_call, matches[i]->GetMethod()->GetReturn(), matches[i]->GetMethod()->GetClass(), nullptr,
                                              candidate_bindings[matches[i]->GetMethod()]));
      reachable = reachable || (reaches[i] && matches[i]->IsValid());
    }
    for(size_t i = 0; reachable && i < matches.size(); ++i) {
      if(!reaches[i]) {
        matches[i]->SetInaccessible();
      }
    }
  }
  // (asked which methods of a type parameter's bound take the call:
  // SelectBoundClass)
  if(probing) {
    for(size_t i = 0; i < matches.size(); ++i) {
      if(matches[i]->IsValid() && reaches[i]) {
        ProbeCandidate candidate;
        candidate.name = matches[i]->GetMethod()->GetEncodedName();
        candidate.method = matches[i]->GetMethod();
        candidate.ranks = matches[i]->GetParameterMatches();
        candidate.details = matches[i]->GetParameterDetails();
        candidate.closeness = matches[i]->GetParameterCloseness();
        probe_candidates.push_back(candidate);
      }
    }
    for(size_t i = 0; i < matches.size(); ++i) {
      delete matches[i];
    }
    calling_params->SetExpressions(expr_params);
    // (and those of the library class it derives from, but for the ones a
    // program class declares again)
    Class* probe_top = klass;
    for(int levels = 0; probe_top->GetParent() && levels < 256; ++levels) {
      probe_top = probe_top->GetParent();
    }
    if(!receiver && probe_top->GetLibraryParent() && !InheritedLibraryMethods(probe_top->GetLibraryParent(), method_name).empty()) {
      std::set<std::wstring> own_names;
      for(size_t i = 0; i < candidates.size(); ++i) {
        const std::wstring name = candidates[i]->GetEncodedName();
        const size_t start = name.find(L':');
        own_names.insert(start == std::wstring::npos ? name : name.substr(start));
      }
      const std::vector<ProbeCandidate> own_candidates = probe_candidates;
      probe_candidates.clear();
      resolve_probe = true;
      ResolveMethodCall(probe_top->GetLibraryParent(), method_call, depth, receiver);
      resolve_probe = false;
      RestoreArgumentTypes(written_types);
      calling_params->SetExpressions(expr_params);
      std::vector<ProbeCandidate> all_candidates = own_candidates;
      for(size_t i = 0; i < probe_candidates.size(); ++i) {
        const size_t start = probe_candidates[i].name.find(L':');
        if(own_names.find(start == std::wstring::npos ? probe_candidates[i].name : probe_candidates[i].name.substr(start)) == own_names.end()) {
          all_candidates.push_back(probe_candidates[i]);
        }
      }
      probe_candidates = all_candidates;
    }
    return nullptr;
  }

  // The methods of the library class this one derives from stand beside the
  // program classes' own, and the one chosen is chosen among them all, as it
  // would be were they all in a library or all in the program. The library's
  // are otherwise only looked at when no program class takes the call, so a
  // child's 'Pick(Animal)' took the Dog its library parent's 'Pick(Dog)' has.
  // Every method of the parent that takes the call stands here, not the one
  // the parent would choose alone: its 'Pick(Animal, Dog)' beats a child's
  // 'Pick(Animal, Animal)' though the parent itself would call its 'Pick(Dog,
  // Creature)'. Where one of the parent's is chosen the call is handed on to
  // the library class.
  // (the library parent's that stand beside this class's own)
  std::vector<ProbeCandidate> parent_candidates;
  if(!receiver && !bound_chosen && method_call->GetCallType() != NEW_INST_CALL) {
    bool any = false;
    bool exact = false;
    const size_t own_count = matches.size();
    for(size_t i = 0; i < matches.size(); ++i) {
      if(matches[i]->IsValid()) {
        any = true;
        // (one whose every parameter is the argument's own type, written as
        // that type: nothing of the parent's is nearer, and the same of the
        // parent's is this one, declared again. Written with a type parameter
        // it is no nearer than the parent's own 'Pick(Dog)', which a class
        // chooses before its 'Pick<T>(x : T)'.)
        const std::vector<int> closeness = matches[i]->GetParameterCloseness();
        const std::vector<int> details = matches[i]->GetParameterDetails();
        bool all_exact = details.size() == closeness.size();
        for(size_t j = 0; j < closeness.size(); ++j) {
          all_exact = all_exact && closeness[j] == 0 && details[j] == 0;
        }
        // (nor does one the call cannot reach stop the search: a child's
        // private 'Pick(Dog)' was exact, the parent's public 'Pick(Animal)'
        // not looked at, and the call from outside refused for the private one)
        exact = exact || (all_exact && reaches[i]);
      }
    }
    Class* top = klass;
    for(int levels = 0; top->GetParent() && levels < 256; ++levels) {
      top = top->GetParent();
    }
    LibraryClass* lib_parent = top->GetLibraryParent();
    if(any && !exact && lib_parent && !InheritedLibraryMethods(lib_parent, method_name).empty()) {
      const std::map<const void*, std::wstring> chosen_errors = unbound_generic_errors;
      probe_candidates.clear();
      resolve_probe = true;
      ResolveMethodCall(lib_parent, method_call, depth, receiver);
      resolve_probe = false;
      RestoreArgumentTypes(written_types);
      calling_params->SetExpressions(expr_params);
      unbound_generic_errors = chosen_errors;
      // (one that a program class declares again is that class's: see
      // Class::GetAllUnqualifiedMethods)
      std::set<std::wstring> own_names;
      for(size_t i = 0; i < candidates.size(); ++i) {
        const std::wstring name = candidates[i]->GetEncodedName();
        const size_t start = name.find(L':');
        own_names.insert(start == std::wstring::npos ? name : name.substr(start));
      }
      for(size_t i = 0; i < probe_candidates.size(); ++i) {
        const size_t start = probe_candidates[i].name.find(L':');
        if(own_names.find(start == std::wstring::npos ? probe_candidates[i].name : probe_candidates[i].name.substr(start)) != own_names.end()) {
          continue;
        }
        matches.push_back(new MethodCallSelection(expr_params, probe_candidates[i].ranks, probe_candidates[i].details,
                                                  probe_candidates[i].closeness));
        parent_candidates.push_back(probe_candidates[i]);
      }
      probe_candidates.clear();
      // (one of the parent's takes the call, and it can be reached)
      for(size_t i = 0; matches.size() > own_count && i < own_count; ++i) {
        if(!reaches[i]) {
          matches[i]->SetInaccessible();
        }
      }
    }
  }

  // evaluate matches
  std::vector<std::vector<int> > own_closeness;
  for(size_t i = 0; i < matches.size(); ++i) {
    if(matches[i]->IsValid() && !matches[i]->IsLibraryParents()) {
      own_closeness.push_back(matches[i]->GetParameterCloseness());
    }
  }
  MethodCallSelector selector(method_call, matches);
  Method* method = selector.GetSelection();
  if(selector.ChoseLibraryParents()) {
    outside_call = method_call;
    outside_closeness = own_closeness;
    calling_params->SetExpressions(expr_params);
    defer_to_library_parent = true;
    return nullptr;
  }
  resolved_closeness.clear();
  for(size_t i = 0; method && i < matches.size(); ++i) {
    if(matches[i]->GetMethod() == method) {
      resolved_closeness = matches[i]->GetParameterCloseness();
      break;
    }
  }

  if(selector.IsAmbiguous()) {
    ProcessAmbiguousCall(method_call, selector.GetValidMethodNames());
  }
  if(!method && !selector.IsAmbiguous()) {
    // the method the call names, were its type parameters all fixed
    for(size_t i = 0; i < matches.size(); ++i) {
      if(matches[i]->IsUnbound() && matches[i]->FitsArguments()) {
        ProcessPrimaryError(static_cast<Expression*>(method_call), generic_errors[matches[i]->GetMethod()]);
        unbound_reported_node = static_cast<Expression*>(method_call);
        break;
      }
    }
  }
  if(method) {
    std::map<Method*, std::map<std::wstring, Type*> >::iterator bound = candidate_bindings.find(method);
    if(bound != candidate_bindings.end()) {
      method_call->SetMethodGenericBindings(bound->second);
    }

#ifdef _DIAG_LIB
    // associate method call with method for diagnostics
    method->AddMethodCall(method_call);
#endif

    // check casts on final candidate
    std::vector<Declaration*> method_parms = method->GetDeclarations()->GetDeclarations();
    for(size_t j = 0; j < expr_params.size(); ++j) {
      Expression* expression = expr_params[j];
      while(expression->GetMethodCall()) {
        AnalyzeExpressionMethodCall(expression, depth + 1);
        expression = expression->GetMethodCall();
      }
      // erase/resolve type
      // (the method's own type parameters are replaced along the declaration,
      // at the same time as the class's: applied to the result, a caller's 'U'
      // that a class parameter had just become was read as the callee's 'U')
      Type* left = SubstituteAlong(method_parms[j + offset]->GetEntry()->GetType(),
                                   ResolveGenericParam(method_parms[j + offset]->GetEntry()->GetType(), method_call, klass, nullptr, false),
                                   method_call->GetMethodGenericBindings());
      CheckTypeParameters(left, expr_params[j], depth + 1, false);
      UnboxedArgument(method_call, j, expr_params[j], left, AnalyzeRightCast(left, expression, IsScalar(expression), depth + 1));
    }
  }
  else if(!generic_error.empty() && matches.empty()) {
    ProcessError(static_cast<Expression*>(method_call), generic_error);
  }
  else {
    std::vector<Method*> alt_mthds = selector.GetAlternativeMethods();
    // (not for a tie among methods the first declared was called of: the
    // call is refused, and no other method is found for it here)
    Method* derived_method = selector.IsLeadingTied() ? nullptr : DerivedLambdaFunction(alt_mthds);
    if(derived_method) {
      return derived_method;
    }
    else if(alt_mthds.size()) {
      alt_error_method_names = selector.GetAlternativeMethodNames();
    }
    // (more than one takes the call and none is chosen: AnalyzeMethodCall)
    if(selector.IsTied()) {
      tied_call = method_call;
      tied_methods.clear();
      tied_signatures.clear();
      // (the library parent's stand after the class's own, in their order)
      for(size_t i = 0, k = 0; i < matches.size(); ++i) {
        Method* own = matches[i]->GetMethod();
        const ProbeCandidate* parents = !own && k < parent_candidates.size() ? &parent_candidates[k++] : nullptr;
        if(!matches[i]->IsValid()) {
          continue;
        }
        if(own) {
          tied_methods.push_back(std::make_pair(own, static_cast<LibraryMethod*>(nullptr)));
          tied_signatures.insert(MethodSignature(own->GetEncodedName()));
        }
        else if(parents && (parents->method || parents->lib_method)) {
          tied_methods.push_back(std::make_pair(parents->method, parents->lib_method));
          tied_signatures.insert(MethodSignature(parents->name));
        }
      }
      // (among methods the first declared was called of: AnalyzeMethodCall)
      if(selector.IsLeadingTied() && !resolve_probe) {
        leading_tied_call = method_call;
        leading_tied_methods = tied_methods;
      }
    }
  }

  unbound_generic_errors = generic_errors;
  return method;
}

/****************************
 * Analyzes a method call.  This
 * is method call within the source
 * program.
 ****************************/
void ContextAnalyzer::AnalyzeMethodCall(Class* klass, MethodCall* method_call, bool is_expr, std::wstring &encoding, const int depth)
 {
  if(MayHoldTypeParameter(klass, nullptr)) {
    method_call->SetOnParameterBound(true);
  }

  // The class a failed call is reported against is the one the call was made on. The search
  // below walks up to the parents, and reported the last one it reached: 'Other->Nope()' was
  // said to be called on the class the call stands in.
  if(diag_parent_walk && diag_call == method_call) {
    diag_parent_walk = false;
  }
  else {
    diag_parent_walk = false;
    diag_call = method_call;
    diag_class = klass;
    diag_lib_class = nullptr;
  }

#ifdef _DEBUG
  GetLogger() << L"Checking program class call: |" << klass->GetName() << L':'
    << (method_call->GetMethodName().size() > 0 ? method_call->GetMethodName() : method_call->GetVariableName())
    << L"|" << std::endl;
#endif

  // calling parameters
  ExpressionList* call_params = method_call->GetCallingParameters();

  // lambda inferred type
  CheckLambdaInferredTypes(method_call, depth + 1);

  if(!TakeParamsAnalyzed(method_call)) {
    AnalyzeExpressions(call_params, depth + 1);
  }

  // 'Pair->New(a, b)' and 'v : Vector<Foo> := Vector->New()': the type
  // arguments that were not written
  if(!InferNewTypeArguments(klass, nullptr, method_call, depth)) {
    return;
  }

  // named arguments bind to the forwarder generated for the call's shape (#1244)
  if(call_params->HasNames() && !BindNamedArguments(klass, method_call)) {
    return;
  }

  // note: find system based methods and call with function parameters (i.e. $Int, $Float).
  // A primitive receiver is parameter 0 of the function, so only a function that
  // takes it can match: resolving the written arguments alone bound
  // 255->ToHexString(4) to ToHexString(4), and an instance method of an ancestor
  // (Base) to an Int 'self'.
  Type* receiver = ReceiverParameterType(encoding);
  // (asked before the call is resolved: the method chosen casts the value)
  std::wstring json_error;
  Expression* json_value = JsonLiteralNumberValue(method_call, json_error);
  const bool prev_is_expr = resolve_is_expr;
  resolve_is_expr = is_expr;
  Method* method = ResolveMethodCall(klass, method_call, depth, receiver);
  resolve_is_expr = prev_is_expr;
  // (more than one method of the class takes the call, none of them chosen)
  const bool tied = tied_call == method_call;
  const TiedMethods tied_with = tied ? tied_methods : TiedMethods();
  const std::set<std::wstring> tied_among = tied ? tied_signatures : std::set<std::wstring>();
  tied_call = nullptr;
  // (a tie among methods the first declared was called of is refused here,
  // whatever a parent has; a value of a JSON literal that is no JSON value
  // is refused as that, and not for the 'Insert' it would be given to)
  if(leading_tied_call == method_call) {
    leading_tied_call = nullptr;
    if(json_value) {
      ProcessError(json_value, json_error);
      return;
    }
    ProcessTiedCall(method_call, leading_tied_methods);
  }
  const std::map<const void*, std::wstring> generic_errors = unbound_generic_errors;
  if(!method && defer_to_library_parent) {
    // its library parent's method is nearer to the arguments
    defer_to_library_parent = false;
    Class* top = klass;
    for(int levels = 0; top->GetParent() && levels < 256; ++levels) {
      top = top->GetParent();
    }
    method_call->SetOriginalClass(klass);
    std::wstring parent_encoding;
    params_analyzed = method_call;
    if(diag_call != method_call) {
      diag_call = method_call;
      diag_class = klass;
      diag_lib_class = nullptr;
    }
    diag_parent_walk = true;
    AnalyzeMethodCall(top->GetLibraryParent(), method_call, is_expr, parent_encoding, true, depth + 1);
    return;
  }
  if(method && json_value) {
    ProcessError(json_value, json_error);
  }
  if(!method) {
    const std::wstring encoded_name = klass->GetName() + L':' + method_call->GetMethodName() + L':' + encoding +
      EncodeMethodCall(method_call->GetCallingParameters(), depth);
    method = klass->GetMethod(encoded_name);
    // A method with type parameters of its own is spelled by their bounds,
    // 'Score<T : Named & Aged>(x : T)' as Score(Named). Found by that spelling
    // it took a Named that is not Aged: its type arguments had been refused
    // above, and the refusal dropped because another 'Score' was looked at.
    if(method && generic_errors.find(method) != generic_errors.end()) {
      ProcessError(static_cast<Expression*>(method_call), generic_errors.find(method)->second);
      return;
    }
  }

  if(!method) {
    // check static classes
    const std::vector<Type*> static_uses = program->GetStaticUses(current_class->GetFileName());
    if(!static_uses.empty()) {
      for(auto& static_use : static_uses) {
        std::wstring class_name;

        switch(static_use->GetType()) {
        case BYTE_TYPE:
          class_name = L"System.$Byte";
          break;

        case CHAR_TYPE:
          class_name = L"System.$Char";
          break;

        case INT_TYPE:
          class_name = L"System.$Int";
          break;

        case FLOAT_TYPE:
          class_name = L"System.$Float";
          break;

        case BOOLEAN_TYPE:
          class_name = L"System.$Bool";
          break;

        case CLASS_TYPE:
          class_name = static_use->GetName();
          break;

        default:
          break;
        }

        Class* static_klass = nullptr; LibraryClass* static_lib_klass = nullptr;
        if(GetProgramOrLibraryClass(class_name, static_klass, static_lib_klass)) {
          method_call->SetOriginalClass(klass);
          std::wstring encoding;

          // program class
          if(static_klass) {
            if(!use_static_check) {
              use_static_check = true;
              method_call->SetVariableName(static_klass->GetName());
              AnalyzeMethodCall(static_klass, method_call, is_expr, encoding, depth + 1);
              use_static_check = false;
            }

            // found, exit
            if(method_call->GetMethod()) {
              return;
            }
          }
          // library class
          else {
            if(!use_static_check) {
              use_static_check = true;

              method_call->SetVariableName(static_lib_klass->GetName());
              const std::wstring encoded_name = static_lib_klass->GetName() + L':' + method_call->GetMethodName() + L':' +
                encoding + EncodeMethodCall(method_call->GetCallingParameters(), depth);
              LibraryMethod* method = static_lib_klass->GetMethod(encoded_name);
              if(method) {
                AnalyzeMethodCall(static_lib_klass, method_call, is_expr, encoding, true, depth + 1);
              }

              use_static_check = false;
            }

            // found, exit
            if(method_call->GetLibraryMethod()) {
              return;
            }
          }
        }
        else {
          ProcessError(program->GetFileName(), L"Undefined static class: '" + class_name + L"'");
        }
      }
    }

    // A constructor is not inherited (Class::GetAllUnqualifiedMethods leaves
    // 'New' out). Walking on to the parent's made 'Kid->New()' build a Root,
    // typed as one, and 'Bare->New()' on a class with no constructor at all a
    // System.Base, which then failed at run time as an invalid cast.
    if(method_call->GetCallType() == NEW_INST_CALL) {
      if(klass->GetUnqualifiedMethods(L"New").empty()) {
        ProcessError(static_cast<Expression*>(method_call), L"Class '" + klass->GetName() +
                     L"' declares no constructor; constructors are not inherited\n\tDeclare 'New(..)' in the class.");
      }
      else {
        std::wstring message = L"Undefined function/method call: 'New(..)'\n\tEnsure calling parameters are properly casted\n\tConsider first class and static use function calls";
        ProcessErrorAlternativeMethods(message);
        ProcessError(static_cast<Expression*>(method_call), message);
      }
      return;
    }

    // proceed with class resolution
    if(klass->GetParent()) {
      Class* parent = klass->GetParent();
      method_call->SetOriginalClass(klass);
      std::wstring encoding;
      params_analyzed = method_call;
      // (an argument that is itself a call, 'c->Set(Cat->New())', was the
      // last one noted: the failed call was then reported against the parent
      // reached here, and a System.Base as the class the call stands in)
      if(diag_call != method_call) {
        diag_call = method_call;
        diag_class = klass;
        diag_lib_class = nullptr;
      }
      diag_parent_walk = true;
      AnalyzeMethodCall(parent, method_call, is_expr, encoding, depth + 1);
      if(tied) {
        RefuseBeatenByTied(method_call, tied_with, tied_among);
      }
      return;
    }
    else if(klass->GetLibraryParent()) {
      LibraryClass* lib_parent = klass->GetLibraryParent();
      method_call->SetOriginalClass(klass);
      std::wstring encoding;
      params_analyzed = method_call;
      // (an argument that is itself a call, 'c->Set(Cat->New())', was the
      // last one noted: the failed call was then reported against the parent
      // reached here, and a System.Base as the class the call stands in)
      if(diag_call != method_call) {
        diag_call = method_call;
        diag_class = klass;
        diag_lib_class = nullptr;
      }
      diag_parent_walk = true;
      AnalyzeMethodCall(lib_parent, method_call, is_expr, encoding, true, depth + 1);
      if(tied) {
        RefuseBeatenByTied(method_call, tied_with, tied_among);
      }
      return;
    }
    else {
      AnalyzeVariableFunctionCall(method_call, depth + 1);
      return;
    }
  }

  // found program method
  if(method) {
    // look for implicit casts
    std::vector<Declaration*> mthd_params = method->GetDeclarations()->GetDeclarations();
    std::vector<Expression*> expressions = call_params->GetExpressions();

#ifndef _SYSTEM
    if(mthd_params.size() != expressions.size()) {
      ProcessError(static_cast<Expression*>(method_call), L"Invalid method call context");
      return;
    }
#endif

    for(size_t i = 0; i < mthd_params.size(); ++i) {
      // (a default value is the callee's, analyzed with its method. Analyzed
      // from here as well, in another class, 'v : T := Nil' in a method of a
      // 'Kg<T>' was refused at every call: "Unknown class cast type: 'T'")
      AnalyzeDeclaration(mthd_params[i], klass, depth + 1, klass == current_class);
    }

    Expression* expression;
    for(size_t i = 0; i < expressions.size(); ++i) {
      expression = expressions[i];
      // find eval type
      while(expression->GetMethodCall()) {
        AnalyzeExpressionMethodCall(expression, depth + 1);
        expression = expression->GetMethodCall();
      }
      // check cast
      if(mthd_params[i]->GetEntry()) {
        if(expression->GetExpressionType() == METHOD_CALL_EXPR && expression->GetEvalType() &&
           expression->GetEvalType()->GetType() == NIL_TYPE) {
          ProcessError(static_cast<Expression*>(method_call), L"Invalid operation with 'Nil' value");
        }
        // check generic parameters for call; a generic method's with its inferred type arguments (#1242)
        Type* left = SubstituteAlong(mthd_params[i]->GetEntry()->GetType(),
                                     ResolveGenericParam(mthd_params[i]->GetEntry()->GetType(), method_call, klass, nullptr, false),
                                     method_call->GetMethodGenericBindings());
        AnalyzeRightCast(left, expression->GetEvalType(), expression, IsScalar(expression), depth + 1);
      }
    }

    // public/private check (a statement is analyzed inside a method: AnalyzeDeclaration refuses a value at
    // class scope without analyzing it, so current_method is set here; the test keeps the checks below
    // consistent with the lambda test further down, which already allowed for none)
    SelfOnlyCall(method_call, method);
    if(current_method && method->GetClass() != current_method->GetClass()) {
      const bool check_call_access = method->IsStatic() && method->GetMethodType() == PRIVATE_METHOD;
      if(check_call_access || (!method->IsStatic() && (method->GetMethodType() == PRIVATE_METHOD || method->GetMethodType() == NEW_PRIVATE_METHOD))) {
        bool found = false;
        Class* method_class = method->GetClass();
        Class* parent = current_method->GetClass()->GetParent();
        while(parent && !found) {
          if(method_class == parent) {
            found = true;
          }
          // update
          parent = parent->GetParent();
        }

        if(!found) {
          ProcessError(static_cast<Expression*>(method_call), L"Cannot reference private method/function '" + method->GetUserName() + L"' from this context");
        }
      }
    }

    // check private class scope
    const std::wstring bundle_name = klass->GetBundleName();
    if(!klass->IsPublic() && current_class->GetBundleName() != bundle_name) {
      ProcessError(static_cast<Expression*>(method_call), L"Cannot access private class '" + klass->GetName() + L"' from this bundle scope");
    }

    // static check
    if(!is_expr && InvalidStatic(method_call, method)) {
      ProcessError(static_cast<Expression*>(method_call), L"Cannot reference an instance method from this context" +
                   std::wstring(current_method && current_method->IsLambda() ? L"\n\tIn a lambda, call it through the instance: @self->" + method_call->GetMethodName() + L"(..)" : L""));
    }

    // cannot create an instance of a virtual class
    if((method->GetMethodType() == NEW_PUBLIC_METHOD || method->GetMethodType() == NEW_PRIVATE_METHOD) &&
       klass->IsVirtual() && current_class->GetParent() != klass) {
      ProcessError(static_cast<Expression*>(method_call), L"Cannot create an instance of a virtual class or interface, check the constructor");
    }

    // associate method
    klass->SetCalled(true);
    method_call->SetOriginalClass(klass);
    method_call->SetMethod(method);

    // map Generic to concrete types
    const bool is_new = method->GetMethodType() == NEW_PUBLIC_METHOD || method->GetMethodType() == NEW_PRIVATE_METHOD;
    // the return type is written in the callee's class, so it is resolved in
    // that class's bundle (see ResolveClassEnumType)
    bool same_cls_return = false;
    {
      OtherClassScope other_scope(skip_use_check, bundle, OtherClassBundle(klass));
      same_cls_return = ClassEquals(method->GetReturn()->GetName(), klass, nullptr);
    }
    if((is_new || same_cls_return) && klass->HasGenerics()) {
      const std::vector<Class*> class_generics = klass->GetGenericClasses();
      std::vector<Type*> concrete_types = GetConcreteTypes(method_call);
      if(class_generics.size() != concrete_types.size()) {
        ProcessError(static_cast<Expression*>(method_call), L"Generic type mismatch for class '" + klass->GetName() +
                     L"': expected " + ToString(class_generics.size()) +
                     L" type parameter(s), got " + ToString(concrete_types.size()));
      }
      // check individual types
      if(class_generics.size() == concrete_types.size()) {
        for(size_t i = 0; i < concrete_types.size(); ++i) {
          Type* concrete_type = concrete_types[i];
          Class* class_generic = class_generics[i];
          if(class_generic->HasGenericInterface()) {
            // concrete type
            ResolveClassEnumType(concrete_type);
            // validate against EVERY bound (T : A & B & ...)
            const std::vector<Type*> bounds = class_generic->GetAllGenericInterfaces();
            for(size_t b = 0; b < bounds.size(); ++b) {
              Type* backing_type = bounds[b];
              ResolveClassEnumType(backing_type);
              ValidateGenericBacking(concrete_type, backing_type->GetName(), static_cast<Expression*>(method_call));
            }
          }
        }
      }
      method_call->GetEvalType()->SetGenerics(concrete_types);
    }

    // resolve generic to concrete, if needed
    Type* eval_type = method_call->GetEvalType();
    if(klass->HasGenerics()) {
      // see the library-class path: `Wrap(a : T) ~ Cell<T>` (#1182)
      if(eval_type->HasGenerics() && method_call->GetConcreteTypes().empty() && !is_new) {
        eval_type = MapReturnGenerics(eval_type, method_call, klass, nullptr);
        method_call->SetEvalType(eval_type, false);
      }
      eval_type = ResolveGenericType(eval_type, method_call, klass, nullptr, true);
      method_call->SetEvalType(eval_type, false);
    }

    BindWrittenMethodGenerics(method_call, method->GetReturn());

    // a generic method's return type, with the call's inferred type arguments (#1242)
    // (into the type as the class's own parameters were mapped above: of
    // 'SelfC<R>(r : R) ~ Cell<T>' on a G<Dog> the declaration alone is a Cell<T>)
    if(!method_call->GetMethodGenericBindings().empty()) {
      eval_type = klass->HasGenerics() ? SubstituteAlong(method->GetReturn(), eval_type, method_call->GetMethodGenericBindings()) :
        SubstituteMethodGenerics(method->GetReturn(), method_call->GetMethodGenericBindings());
      method_call->SetEvalType(eval_type, false);
    }

    if(eval_type->GetType() == CLASS_TYPE && !ResolveClassEnumType(eval_type, klass)) {
      ProcessError(static_cast<Expression*>(method_call), L"Undefined class or enum: '" +
                   FormatTypeString(eval_type->GetName()) + L"'");
    }

    MarkAssertedArguments(method_call, method->GetReturn(), klass, nullptr);

    // set subsequent call type
    if(method_call->GetMethodCall()) {
      // `c->Wrap(x)->Get()`: Wrap's Cell<T> is a Cell<String> to the next call
      // (the class's parameters first and the method's own along the
      // declaration, as for the eval type above: with the method's replaced
      // first, what one was bound to was mapped again where it is named as
      // one of the class's are, and 'a->Zip(b)->Second()' of a 'Zip<U>(o :
      // Bz<U>) ~ Duo<T, U>', called where the caller's own 'T' was bound to
      // that 'U', was a Duo of the receiver's argument twice)
      Type* rtrn_type = method->GetReturn();
      if(rtrn_type->HasGenerics() && klass->HasGenerics() && method_call->GetConcreteTypes().empty() && !is_new) {
        rtrn_type = MapReturnGenerics(rtrn_type, method_call, klass, nullptr);
      }
      Type* expr_type = ResolveGenericType(rtrn_type, method_call, klass, nullptr, true);
      if(!method_call->GetMethodGenericBindings().empty()) {
        expr_type = klass->HasGenerics() ? SubstituteAlong(method->GetReturn(), expr_type, method_call->GetMethodGenericBindings()) :
          SubstituteMethodGenerics(method->GetReturn(), method_call->GetMethodGenericBindings());
      }
      // 'p->Pick(1)<Dog>->Get()' on a Picker<Dog> with 'Pick(Int) ~ Cell<T>': with
      // its type arguments written the return was not mapped, and the next call
      // was on a Cell<T>, "Undefined class reference: 'T'". What is written was
      // checked against the declaration (MarkAssertedArguments) and is on this
      // call's type, as it is for a library's method.
      if(!is_new && method_call->GetCallType() == METHOD_CALL && !method_call->GetConcreteTypes().empty() && klass->HasGenerics() &&
         rtrn_type->GetType() == CLASS_TYPE && rtrn_type->HasGenerics() && !rtrn_type->HasMethodGeneric() &&
         method_call->GetEvalType() && method_call->GetEvalType()->GetType() == CLASS_TYPE && method_call->GetEvalType()->HasGenerics() &&
         method_call->GetEvalType()->GetDimension() == rtrn_type->GetDimension()) {
        expr_type = method_call->GetEvalType();
      }
      method_call->GetMethodCall()->SetEvalType(expr_type, false);
      // kept apart from the eval type, which SetMethod replaces (#1182). A
      // constructor's, or a same-class return's, type arguments are on this
      // call's eval type -- `Ops->New()<String>->Id(..)` -- not on the return.
      if(expr_type->HasGenerics()) {
        method_call->GetMethodCall()->SetReceiverGenerics(expr_type->GetGenerics());
      }
      else if(eval_type->GetName() == expr_type->GetName()) {
        method_call->GetMethodCall()->SetReceiverGenerics(eval_type->GetGenerics());
      }
    }

    // enum check
    if(method_call->GetMethodCall() && method_call->GetMethodCall()->GetCallType() == ENUM_CALL) {
      ProcessError(static_cast<Expression*>(method_call), L"Invalid enum reference");
    }

    // next call
    use_static_check = false;
    AnalyzeExpressionMethodCall(method_call, depth + 1);
  }
  else {
    const std::wstring &mthd_name = method_call->GetMethodName();
    const std::wstring &var_name = method_call->GetVariableName();

    if(ReportJsonLiteralValue(method_call) || ReportMapLiteralEntry(method_call)) {
      // said in terms of the literal
    }
    else if(mthd_name.size() > 0) {
      std::wstring message = L"Undefined function/method call: '" +
        mthd_name + L"(..)'\n\tEnsure calling parameters are properly casted\n\tConsider first class and static use function calls";
      ProcessErrorAlternativeMethods(message);
      ProcessError(static_cast<Expression*>(method_call), message);
    }
    else {
      std::wstring message = L"Undefined function/method call: '" +
        var_name + L"(..)'\n\tEnsure calling parameters are properly casted\n\tConsider first class and static use function calls";
      ProcessErrorAlternativeMethods(message);
      ProcessError(static_cast<Expression*>(method_call), message);
    }
  }
}

/****************************
 * Resolves library method calls
 ****************************/
LibraryMethod* ContextAnalyzer::ResolveMethodCall(LibraryClass* klass, MethodCall* method_call, const int depth, Type* receiver)
{
  // (the question is asked of this call alone: boxing an argument for a
  // method of the parent analyzes 'IntRef->New(1)', which was answered as the
  // question was and reported as undefined)
  const bool probing = resolve_probe;
  resolve_probe = false;
  if(!probing && tied_call == method_call) {
    tied_call = nullptr;
  }
  // a primitive receiver is parameter 0 of a static function (see AnalyzeMethodCall)
  const size_t offset = receiver ? 1 : 0;
  const std::wstring &method_name = method_call->GetMethodName();
  ExpressionList* calling_params = method_call->GetCallingParameters();
  std::vector<Expression*> expr_params = calling_params->GetExpressions();
  std::vector<LibraryMethod*> candidates = InheritedLibraryMethods(klass, method_name);

  // save all valid candidates; a generic method's type arguments, per candidate (#1242)
  std::vector<LibraryMethodCallSelection*> matches;
  // Boxing an argument for one method analyzes 'IntRef->New(arg)', which casts
  // 'arg' for that constructor. Each method is tried against the arguments
  // as they were written, and so is the one that is chosen.
  const std::vector<ArgumentTypes> written_types = SaveArgumentTypes(expr_params);
  bool any_boxed = false;
  std::map<LibraryMethod*, std::map<std::wstring, Type*> > candidate_bindings;
  std::wstring generic_error;
  std::map<const void*, std::wstring> generic_errors;
  for(size_t i = 0; i < candidates.size(); ++i) {
    // match parameter sizes
    LibraryMethod* candidate = candidates[i];
    std::vector<Type*> method_parms = candidate->GetDeclarationTypes();
    if(expr_params.size() + offset == method_parms.size() &&
       (!receiver || (candidate->IsStatic() && IsReceiverParameter(method_parms[0], receiver)))) {
      std::map<std::wstring, Type*> bindings;
      std::wstring open_error;
      if(candidate->IsGeneric()) {
        std::wstring error;
        if(!InferLibraryMethodGenerics(candidate, expr_params, offset, bindings, error, depth)) {
          if(generic_error.empty()) {
            generic_error = error;
          }
          generic_errors[candidate] = error;
          continue;
        }
        candidate_bindings[candidate] = bindings;
        open_error = OpenGenericError(candidate->GetReturn(), bindings, method_call);
      }

      // box and unbox parameters
      if(any_boxed) {
        RestoreArgumentTypes(written_types);
      }
      std::vector<Expression*> boxed_resolved_params;
      std::vector<int> box_ranks;
      for(size_t j = 0; j < expr_params.size(); ++j) {
        Expression* expr_param = expr_params[j];
        Type* expr_type = expr_param->GetEvalType();
        Type* method_type = SubstituteAlong(method_parms[j + offset], ResolveGenericParam(method_parms[j + offset], method_call, nullptr, klass, false), bindings);

        // see the program-class path
        const int box_rank = BoxingRank(method_type, expr_param, depth);
        Expression* boxed_param = box_rank > 0 ? BoxExpression(method_type, expr_param, depth) : nullptr;
        box_ranks.push_back(boxed_param ? box_rank : 0);
        if(boxed_param) {
          any_boxed = true;
          boxed_resolved_params.push_back(boxed_param);
        }
        else if((boxed_param = UnboxingExpression(expr_type, expr_param, false, depth))) {
          boxed_resolved_params.push_back(boxed_param);
        }
        // add default
        if(!boxed_param) {
          boxed_resolved_params.push_back(expr_param);
        }
      }

#ifdef _DEBUG
      assert(boxed_resolved_params.size() == expr_params.size());
#endif

      LibraryMethodCallSelection* match = new LibraryMethodCallSelection(candidate, boxed_resolved_params);
      for(size_t j = 0; j < boxed_resolved_params.size(); ++j) {
        Type* method_type = SubstituteAlong(method_parms[j + offset], ResolveGenericParam(method_parms[j + offset], method_call, nullptr, klass, false), bindings);
        const int compare = box_ranks[j] ? box_ranks[j] : MatchCallingParameter(boxed_resolved_params[j], method_type, nullptr, klass, depth);
        match->AddParameterMatch(compare);
        match->AddParameterDetail(ParameterDetail(method_parms[j + offset], method_type, boxed_resolved_params[j], compare, depth));
        match->AddParameterCloseness(ParameterCloseness(method_type, expr_params[j], boxed_resolved_params[j], compare, depth));
      }
      if(!open_error.empty()) {
        match->SetUnbound();
        generic_errors[candidate] = open_error;
      }
      matches.push_back(match);
    }
  }

  if(any_boxed) {
    RestoreArgumentTypes(written_types);
  }
  SettleDifferingArguments(matches);

  // (the method chosen among all the bounds of a type parameter: see the
  // program-class path)
  for(size_t i = 0; !probing && bound_choice_call == method_call && i < matches.size(); ++i) {
    if(bound_choice_names.find(matches[i]->GetLibraryMethod()->GetName()) == bound_choice_names.end()) {
      matches[i]->SetBeaten();
    }
  }

  // (a private method is no candidate where another takes the call: see the
  // program-class path; a library's are reached by no program)
  std::vector<bool> reaches;
  {
    bool reachable = false;
    for(size_t i = 0; i < matches.size(); ++i) {
      reaches.push_back(!IsPrivateLibraryMethod(matches[i]->GetLibraryMethod()) && !InvalidStatic(method_call, matches[i]->GetLibraryMethod()) &&
                        !WrittenResultRefuses(method_call, matches[i]->GetLibraryMethod()->GetReturn(), nullptr, matches[i]->GetLibraryMethod()->GetLibraryClass(),
                                              candidate_bindings[matches[i]->GetLibraryMethod()]));
      reachable = reachable || (reaches[i] && matches[i]->IsValid());
    }
    for(size_t i = 0; reachable && i < matches.size(); ++i) {
      if(!reaches[i]) {
        matches[i]->SetInaccessible();
      }
    }
  }
  // (asked which methods of a program class's library parent take the call:
  // one of the program's does, so a private one here is no candidate)
  if(probing) {
    for(size_t i = 0; i < matches.size(); ++i) {
      if(matches[i]->IsValid() && reaches[i]) {
        ProbeCandidate candidate;
        candidate.name = matches[i]->GetLibraryMethod()->GetName();
        candidate.lib_method = matches[i]->GetLibraryMethod();
        candidate.ranks = matches[i]->GetParameterMatches();
        candidate.details = matches[i]->GetParameterDetails();
        candidate.closeness = matches[i]->GetParameterCloseness();
        probe_candidates.push_back(candidate);
      }
    }
    return nullptr;
  }
  // (handed on by a program class: what one of its methods beats is not chosen)
  if(outside_call == method_call) {
    for(size_t i = 0; i < matches.size(); ++i) {
      const std::vector<int> closeness = matches[i]->GetParameterCloseness();
      for(size_t j = 0; j < outside_closeness.size(); ++j) {
        if(CloserInEvery(outside_closeness[j], closeness)) {
          matches[i]->SetBeaten();
        }
      }
    }
  }
  outside_call = nullptr;
  outside_closeness.clear();

  // evaluate matches
  LibraryMethodCallSelector selector(method_call, matches);
  LibraryMethod* lib_method = selector.GetSelection();
  resolved_closeness.clear();
  for(size_t i = 0; lib_method && i < matches.size(); ++i) {
    if(matches[i]->GetLibraryMethod() == lib_method) {
      resolved_closeness = matches[i]->GetParameterCloseness();
      break;
    }
  }
  if(selector.IsAmbiguous()) {
    ProcessAmbiguousCall(method_call, selector.GetValidMethodNames());
  }
  if(!lib_method && !selector.IsAmbiguous()) {
    // the method the call names, were its type parameters all fixed
    for(size_t i = 0; i < matches.size(); ++i) {
      if(matches[i]->IsUnbound() && matches[i]->FitsArguments()) {
        ProcessPrimaryError(static_cast<Expression*>(method_call), generic_errors[matches[i]->GetLibraryMethod()]);
        unbound_reported_node = static_cast<Expression*>(method_call);
        break;
      }
    }
  }
  if(lib_method) {
    std::map<LibraryMethod*, std::map<std::wstring, Type*> >::iterator bound = candidate_bindings.find(lib_method);
    if(bound != candidate_bindings.end()) {
      method_call->SetMethodGenericBindings(bound->second);
    }

    // check casts on final candidate
    std::vector<Type*> method_parms = lib_method->GetDeclarationTypes();
    for(size_t j = 0; j < expr_params.size(); ++j) {
      Expression* expression = expr_params[j];
      while(expression->GetMethodCall()) {
        AnalyzeExpressionMethodCall(expression, depth + 1);
        if(expression->GetExpressionType() == METHOD_CALL_EXPR && expression->GetEvalType() &&
           expression->GetEvalType()->GetType() == NIL_TYPE) {
          ProcessError(static_cast<Expression*>(method_call), L"Invalid operation with 'Nil' value");
        }
        expression = expression->GetMethodCall();
      }
      // map generic to concrete type, if needed
      Type* left = SubstituteAlong(method_parms[j + offset], ResolveGenericParam(method_parms[j + offset], method_call, nullptr, klass, false),
                                   method_call->GetMethodGenericBindings());
      CheckTypeParameters(left, expr_params[j], depth + 1, false);
      UnboxedArgument(method_call, j, expr_params[j], left, AnalyzeRightCast(left, expression, IsScalar(expression), depth + 1));
    }

    // public/private check
    if(!lib_method->IsStatic() && (lib_method->GetMethodType() == PRIVATE_METHOD || lib_method->GetMethodType() == NEW_PRIVATE_METHOD)) {
      ProcessError(static_cast<Expression*>(method_call), L"Cannot reference a private method from this context");
    }
  }
  else {
    std::vector<LibraryMethod*> alt_mthds = selector.GetAlternativeMethods();
    // (not for a tie among methods the first declared was called of: the
    // call is refused, and no other method is found for it here)
    LibraryMethod* derived_method = selector.IsLeadingTied() ? nullptr : DerivedLambdaFunction(alt_mthds);
    if(derived_method) {
      return derived_method;
    }
    else if(alt_mthds.size()) {
      alt_error_method_names = selector.GetAlternativeMethodNames();
    }
    else if(!generic_error.empty()) {
      ProcessError(static_cast<Expression*>(method_call), generic_error);
    }
    // (more than one takes the call and none is chosen: AnalyzeMethodCall)
    if(selector.IsTied()) {
      tied_call = method_call;
      tied_methods.clear();
      tied_signatures.clear();
      for(size_t i = 0; i < matches.size(); ++i) {
        if(matches[i]->IsValid()) {
          tied_methods.push_back(std::make_pair(static_cast<Method*>(nullptr), matches[i]->GetLibraryMethod()));
          tied_signatures.insert(MethodSignature(matches[i]->GetLibraryMethod()->GetName()));
        }
      }
      // (among methods the first declared was called of: AnalyzeMethodCall)
      if(selector.IsLeadingTied() && !resolve_probe) {
        leading_tied_call = method_call;
        leading_tied_methods = tied_methods;
      }
    }
  }

  unbound_generic_errors = generic_errors;
  return lib_method;
}

/****************************
 * A placeholder for a library
 * parameter a named call skips
 * (#1244): the mask forwarder
 * overwrites it with the default
 ****************************/
Expression* ContextAnalyzer::NamedPlaceholder(Type* type, Expression* at)
{
  const std::wstring &file_name = at->GetFileName();
  const int line_num = at->GetLineNumber();
  const int line_pos = at->GetLinePosition();

  if(type->GetDimension() > 0) {
    return TreeFactory::Instance()->MakeNilLiteral(file_name, line_num, line_pos);
  }

  switch(type->GetType()) {
  case BOOLEAN_TYPE:
    return TreeFactory::Instance()->MakeBooleanLiteral(file_name, line_num, line_pos, false);

  case CHAR_TYPE:
    return TreeFactory::Instance()->MakeCharacterLiteral(file_name, line_num, line_pos, L'\0');

  case BYTE_TYPE:
  case INT_TYPE:
    return TreeFactory::Instance()->MakeIntegerLiteral(file_name, line_num, line_pos, 0);

  case FLOAT_TYPE:
    return TreeFactory::Instance()->MakeFloatLiteral(file_name, line_num, line_pos, 0.0);

  case CLASS_TYPE:
    return TreeFactory::Instance()->MakeNilLiteral(file_name, line_num, line_pos);

  default:
    return nullptr;
  }
}

/****************************
 * Binds a named call to a library
 * method through the parameter
 * names its .obl records (#1244,
 * phase 2). A call that skips
 * nothing becomes a positional
 * call; one that skips a default
 * calls the method's mask
 * forwarder with a placeholder for
 * each skipped parameter and the
 * mask of those given. Either way
 * the arguments are evaluated as
 * written, through hidden locals
 * when the order changes.
 ****************************/
bool ContextAnalyzer::BindNamedLibraryArguments(LibraryClass* klass, MethodCall* method_call, const int depth)
{
  ExpressionList* call_params = method_call->GetCallingParameters();
  const std::vector<std::wstring> shape = call_params->GetNames();
  const std::wstring name = method_call->GetMethodName();
  const std::vector<Expression*> written = call_params->GetExpressions();
  call_params->ClearNames();

  struct Plan {
    LibraryMethod* method;
    std::vector<size_t> order;
    std::vector<size_t> missing;
  };
  std::vector<Plan> plans;
  std::wstring first_error;

  // this class's overloads, then its parents'
  std::vector<LibraryMethod*> candidates;
  for(LibraryClass* search = klass; search; ) {
    const std::vector<LibraryMethod*> methods = search->GetUnqualifiedMethods(name);
    candidates.insert(candidates.end(), methods.begin(), methods.end());
    search = search->GetParentName().empty() ? nullptr :
      SearchLibraryClasses(search->GetParentName(), program->GetLibUses(current_class->GetFileName()));
  }

  for(size_t c = 0; c < candidates.size(); ++c) {
    LibraryMethod* candidate = candidates[c];
    const std::vector<std::wstring> &names = candidate->GetParameterNames();
    const std::vector<bool> &defaults = candidate->GetParameterDefaults();
    if(names.size() != candidate->GetDeclarationTypes().size()) {
      continue;
    }

    Plan plan;
    plan.method = candidate;
    std::vector<bool> given(names.size(), false);
    std::wstring error;
    for(size_t i = 0; error.empty() && i < shape.size(); ++i) {
      size_t index = names.size();
      if(shape[i].empty()) {
        if(i < names.size()) {
          index = i;
        }
        else {
          error = L"Too many arguments for '" + name + L"'";
        }
      }
      else {
        for(size_t j = 0; j < names.size(); ++j) {
          if(names[j] == shape[i]) {
            index = j;
            break;
          }
        }
        if(index == names.size()) {
          std::wstring list;
          for(size_t j = 0; j < names.size(); ++j) {
            list += (j > 0 ? L", " : L"") + names[j];
          }
          error = L"No parameter named '" + shape[i] + L"'; the parameters are: " + (list.empty() ? L"none" : list);
        }
      }
      if(error.empty()) {
        if(given[index]) {
          error = L"Parameter '" + names[index] + L"' is given both by position and by name";
        }
        else {
          given[index] = true;
          plan.order.push_back(index);
        }
      }
    }
    for(size_t j = 0; error.empty() && j < names.size(); ++j) {
      if(!given[j]) {
        if(j < defaults.size() && defaults[j]) {
          plan.missing.push_back(j);
        }
        else {
          error = L"Parameter '" + names[j] + L"' has no default value and is not given";
        }
      }
    }

    if(error.empty()) {
      plans.push_back(plan);
    }
    else if(first_error.empty()) {
      first_error = error;
    }
  }

  if(plans.empty()) {
    ProcessError(static_cast<Expression*>(method_call), first_error.empty() ? L"Undefined function/method call: '" + name + L"(..)'" : first_error);
    return false;
  }

  // Only those whose parameters may take the arguments, where some do and
  // some do not (see the program-class path): the names alone matched
  // 'Pick(first : Int, second : String)' and 'Pick(second : Float, first :
  // Float)' for 'Pick(first : 1, second : "x")'.
  if(plans.size() > 1) {
    std::vector<Plan> fitting;
    for(size_t p = 0; p < plans.size(); ++p) {
      if(NamedArgumentsMayFit(plans[p].method->GetDeclarationTypes(), plans[p].order, written, nullptr)) {
        fitting.push_back(plans[p]);
      }
    }
    if(!fitting.empty() && fitting.size() < plans.size()) {
      plans = fitting;
    }
  }

  // a plan that skips nothing calls the method itself (or a default alternate);
  // one that skips a default needs the method's mask forwarder
  const Plan* chosen = nullptr;
  bool ambiguous = false;
  for(size_t p = 0; p < plans.size(); ++p) {
    if(plans[p].missing.empty()) {
      if(chosen && chosen->order != plans[p].order) {
        ambiguous = true;
      }
      chosen = chosen ? chosen : &plans[p];
    }
  }
  // A library records a method with trailing defaults as the method and one
  // alternate per default it can drop: F(a, b, c, d) also as F(a, b, c) and
  // F(a, b). An alternate is a strict prefix of its method, by names and
  // types, whose remaining parameters all have defaults. Skipping by name goes
  // through the METHOD's mask forwarder; planned on an alternate as well, a
  // call that skips a middle default saw two masks and reported
  // "match more than one overload" ('Make(a: 1, c: 5)'). The program path
  // skips alternates through Method::IsAlt; a LibraryMethod has no such flag,
  // and this needs none (no .obl format change).
  auto is_alternate = [&candidates](LibraryMethod* method) {
    const std::vector<std::wstring> &names = method->GetParameterNames();
    const std::vector<frontend::Type*> types = method->GetDeclarationTypes();
    for(size_t c = 0; c < candidates.size(); ++c) {
      LibraryMethod* other = candidates[c];
      const std::vector<std::wstring> &other_names = other->GetParameterNames();
      const std::vector<bool> &other_defaults = other->GetParameterDefaults();
      const std::vector<frontend::Type*> other_types = other->GetDeclarationTypes();
      if(other == method || other->GetLibraryClass() != method->GetLibraryClass() ||
         other_names.size() <= names.size() || other_types.size() != other_names.size() ||
         other_defaults.size() != other_names.size()) {
        continue;
      }

      bool prefix = true;
      for(size_t j = 0; prefix && j < names.size(); ++j) {
        prefix = names[j] == other_names[j] && types[j]->GetType() == other_types[j]->GetType() &&
          types[j]->GetDimension() == other_types[j]->GetDimension() && types[j]->GetName() == other_types[j]->GetName();
      }
      for(size_t j = names.size(); prefix && j < other_names.size(); ++j) {
        prefix = other_defaults[j];
      }
      if(prefix) {
        return true;
      }
    }
    return false;
  };

  bool use_mask = false;
  if(!chosen) {
    for(size_t p = 0; p < plans.size(); ++p) {
      LibraryClass* owner = plans[p].method->GetLibraryClass();
      if(owner->GetUnqualifiedMethods(name + L"$m").empty() || is_alternate(plans[p].method)) {
        continue;
      }
      if(chosen && (chosen->order != plans[p].order || chosen->missing != plans[p].missing)) {
        ambiguous = true;
      }
      chosen = chosen ? chosen : &plans[p];
      use_mask = true;
    }
    if(!chosen) {
      ProcessError(static_cast<Expression*>(method_call), L"'" + name + L"' cannot skip a parameter by name: rebuild its library with this toolchain");
      return false;
    }
  }
  if(ambiguous) {
    ProcessError(static_cast<Expression*>(method_call), L"Named arguments match more than one overload of '" + name +
                 L"'; pass the ambiguous ones by position");
    return false;
  }

  // the arguments in parameter order, a placeholder for each skipped parameter
  const std::vector<frontend::Type*> types = chosen->method->GetDeclarationTypes();
  std::vector<Expression*> arguments(types.size(), nullptr);
  for(size_t k = 0; k < chosen->order.size(); ++k) {
    arguments[chosen->order[k]] = written[k];
  }
  INT64_VALUE mask = 0;
  for(size_t k = 0; k < chosen->order.size(); ++k) {
    mask |= ((INT64_VALUE)1) << chosen->order[k];
  }
  for(size_t m = 0; m < chosen->missing.size(); ++m) {
    const size_t p = chosen->missing[m];
    Expression* placeholder = NamedPlaceholder(types[p], static_cast<Expression*>(method_call));
    if(!placeholder) {
      ProcessError(static_cast<Expression*>(method_call), L"A function-typed parameter of a library method cannot be skipped by name");
      return false;
    }
    arguments[p] = placeholder;
  }
  if(use_mask) {
    arguments.push_back(TreeFactory::Instance()->MakeIntegerLiteral(static_cast<Expression*>(method_call)->GetFileName(),
                                                                    static_cast<Expression*>(method_call)->GetLineNumber(),
                                                                    static_cast<Expression*>(method_call)->GetLinePosition(), mask));
    method_call->SetMethodName(name + L"$m");
  }
  call_params->SetExpressions(arguments);

  // evaluated as written: through hidden locals when the order changes
  bool in_order = true;
  for(size_t k = 1; k < chosen->order.size(); ++k) {
    if(chosen->order[k] < chosen->order[k - 1]) {
      in_order = false;
    }
  }
  if(!in_order && current_method && current_table) {
    static int named_tmp_id = 0;
    std::vector<size_t> eval_order;
    std::vector<SymbolEntry*> temps(arguments.size(), nullptr);
    for(size_t k = 0; k < chosen->order.size(); ++k) {
      const size_t p = chosen->order[k];
      Type* temp_type = TypeFactory::Instance()->MakeType(types[p]);
      if(temp_type->GetType() == FUNC_TYPE) {
        ProcessError(static_cast<Expression*>(method_call), L"A function-typed argument to a library method must be passed in parameter order");
        return false;
      }
      const std::wstring tmp_name = current_method->GetName() + L":#named_tmp#" + std::to_wstring(named_tmp_id++);
      SymbolEntry* entry = TreeFactory::Instance()->MakeSymbolEntry(tmp_name, temp_type, false, true);
      current_table->AddEntry(entry, true);
      entry->WasLoaded();
      temps[p] = entry;
      eval_order.push_back(p);
    }
    method_call->SetNamedEvaluation(eval_order, temps);
  }

  return true;
}

/****************************
 * Analyzes a method call.  This
 * is method call within a linked
 * library
 ****************************/
void ContextAnalyzer::AnalyzeMethodCall(LibraryClass* klass, MethodCall* method_call, bool is_expr,
                                        std::wstring &encoding, bool is_parent, const int depth)
{
  if(MayHoldTypeParameter(nullptr, klass)) {
    method_call->SetOnParameterBound(true);
  }

  if(diag_parent_walk && diag_call == method_call) {
    diag_parent_walk = false;
  }
  else {
    diag_parent_walk = false;
    diag_call = method_call;
    diag_class = nullptr;
    diag_lib_class = klass;
  }
#ifdef _DEBUG
  GetLogger() << L"Checking library encoded name: |" << klass->GetName() << L':' << method_call->GetMethodName() << L"|" << std::endl;
#endif

  // an array of an enum holds numbers, and the functions of an array of objects read its elements as objects
  if(klass->GetName() == BASE_ARRAY_CLASS_ID && !enum_array_receiver.empty() && method_call->GetMethodName() != L"Size") {
    ProcessError(static_cast<Expression*>(method_call), L"'" + method_call->GetMethodName() + L"(..)' cannot be called on an array of the enum '" +
                 FormatTypeString(enum_array_receiver) + L"', only 'Size()' can\n\tCall it on the elements, or keep the values in an Int[]");
    return;
  }

  // ... so its Size() is an Int[]'s, and the numbers are not handed over as a Base[]
  const std::wstring object_array = L"o.System.Base";
  if(klass->GetName() == BASE_ARRAY_CLASS_ID && !enum_array_receiver.empty() && encoding.compare(0, object_array.size(), object_array) == 0) {
    LibraryClass* int_klass = SearchLibraryClasses(INT_CLASS_ID, program->GetLibUses(current_class->GetFileName()));
    if(int_klass) {
      klass = int_klass;
      encoding = L"i" + encoding.substr(object_array.size());
    }
  }

  ExpressionList* call_params = method_call->GetCallingParameters();

  // lambda inferred type
  CheckLambdaInferredTypes(method_call, depth + 1);

  if(!TakeParamsAnalyzed(method_call)) {
    AnalyzeExpressions(call_params, depth + 1);
  }

  // the type arguments that were not written (see the program-class path)
  if(!InferNewTypeArguments(nullptr, klass, method_call, depth)) {
    return;
  }

  // named arguments, through the parameter names the .obl records (#1244). The
  // method may be one this class inherits from a library parent.
  if(call_params->HasNames()) {
    bool found = false;
    for(LibraryClass* search = klass; search && !found; ) {
      found = !search->GetUnqualifiedMethods(method_call->GetMethodName()).empty();
      search = search->GetParentName().empty() ? nullptr :
        SearchLibraryClasses(search->GetParentName(), program->GetLibUses(current_class->GetFileName()));
    }

    // a call to none of them is left to its own path
    if(!found) {
    }
    else if(ReceiverParameterType(encoding)) {
      ProcessError(static_cast<Expression*>(method_call), L"Named arguments are not supported for calls on a primitive value or an array");
      call_params->ClearNames();
    }
    else if(!BindNamedLibraryArguments(klass, method_call, depth)) {
      return;
    }
  }
  // A primitive receiver is parameter 0 of a static function on its $ class, so
  // only a function that takes it can match. Resolving the written arguments
  // alone bound 255->ToHexString(4) to ToHexString(4) (the receiver was pushed
  // as well, and the stack went wrong) and an ancestor's instance method, such
  // as one on Base, to an Int 'self'.
  Type* receiver = ReceiverParameterType(encoding);
  // (asked before the call is resolved: the method chosen casts the value)
  std::wstring json_error;
  Expression* json_value = JsonLiteralNumberValue(method_call, json_error);
  LibraryMethod* lib_method = ResolveMethodCall(klass, method_call, depth, receiver);
  const std::map<const void*, std::wstring> generic_errors = unbound_generic_errors;
  // (more than one method of the class, its parents' among them, takes the
  // call and none is chosen: what the parent's alone give is one of them or
  // is refused, see the program-class path)
  const bool tied = tied_call == method_call;
  const TiedMethods tied_with = tied ? tied_methods : TiedMethods();
  const std::set<std::wstring> tied_among = tied ? tied_signatures : std::set<std::wstring>();
  tied_call = nullptr;
  // (a tie among methods the first declared was called of is refused here,
  // whatever a parent has; a value of a JSON literal that is no JSON value
  // is refused as that, and not for the 'Insert' it would be given to)
  if(leading_tied_call == method_call) {
    leading_tied_call = nullptr;
    if(json_value) {
      ProcessError(json_value, json_error);
      return;
    }
    ProcessTiedCall(method_call, leading_tied_methods);
  }
  if(lib_method && json_value) {
    ProcessError(json_value, json_error);
  }
  // a constructor is not inherited (see the program-class path)
  if(!lib_method && method_call->GetCallType() == NEW_INST_CALL) {
    if(klass->GetUnqualifiedMethods(L"New").empty()) {
      ProcessError(static_cast<Expression*>(method_call), L"Class '" + klass->GetName() +
                   L"' declares no constructor; constructors are not inherited");
    }
    else if(IsHolderType(klass->GetName()) && method_call->GetCallingParameters() &&
            method_call->GetCallingParameters()->GetExpressions().size() == 1 &&
            method_call->GetCallingParameters()->GetExpressions()[0]->GetExpressionType() == STAT_ARY_EXPR) {
      // A whole array literal where holders are wanted ('v : Vector<IntRef> := [n->Size()];',
      // 'Vector->New([1, 2])<IntRef>'): the holder's constructor was tried on the array,
      // and "IntRef->New(Int[])" says nothing of the elements that were written.
      Expression* literal = method_call->GetCallingParameters()->GetExpressions()[0];
      Type* literal_type = literal->GetEvalType() ? TypeFactory::Instance()->MakeType(literal->GetEvalType()) : nullptr;
      if(literal_type) {
        literal_type->SetDimension(0);
      }
      const std::wstring holder = PlainTypeName(FormatTypeString(klass->GetName()));
      ProcessError(literal, L"The elements of an array literal are not boxed: these are " + DescribeType(literal_type) +
                   L", where " + holder + L" is wanted for each\n\tWrite the holder for each element ('" + holder +
                   L"->New(..)'), or add the values with AddBack(..), which boxes each one");
    }
    else {
      std::wstring message = L"Undefined function/method call: 'New(..)'\n\tEnsure calling parameters are properly casted\n\tConsider first class and static use function calls";
      ProcessErrorAlternativeMethods(message);
      ProcessError(static_cast<Expression*>(method_call), message);
    }
    return;
  }

  if(!lib_method) {
    LibraryClass* parent = SearchLibraryClasses(klass->GetParentName(), program->GetLibUses(current_class->GetFileName()));
    while(!lib_method && parent) {
      lib_method = ResolveMethodCall(parent, method_call, depth, receiver);
      parent = SearchLibraryClasses(parent->GetParentName(), program->GetLibUses(current_class->GetFileName()));
    }
    tied_call = nullptr;
    // (a parent's own, see above)
    if(leading_tied_call == method_call) {
      leading_tied_call = nullptr;
      if(!json_value) {
        ProcessTiedCall(method_call, leading_tied_methods);
      }
    }
    // (one of those that tie as well: see RefuseBeatenByTied)
    if(lib_method && tied) {
      ProcessTiedCall(method_call, tied_with);
      return;
    }
  }

  // note: last resort to find system based methods i.e. $Int, $Float, etc.
  if(!lib_method) {
    std::wstring encoded_name = klass->GetName() + L':' + method_call->GetMethodName() + L':' +
      encoding + EncodeMethodCall(method_call->GetCallingParameters(), depth);
    if(*encoded_name.rbegin() == L'*') {
      encoded_name.push_back(L',');
    }
    lib_method = klass->GetMethod(encoded_name);
    // (a method with type parameters of its own is not found by the spelling
    // of their bounds: see the program-class path)
    if(lib_method && generic_errors.find(lib_method) != generic_errors.end()) {
      ProcessError(static_cast<Expression*>(method_call), generic_errors.find(lib_method)->second);
      return;
    }
    // A method found by the spelling of its signature takes what the call
    // passes only if no parameter is one of the class's type parameters:
    // Vector's 'AddBack(H)' is spelled as a call passing a program's own class
    // 'H' is, and took one for a Vector<Dog> (as 'Each((H) ~ Nil)' took a
    // lambda over that class). The matching above has refused those.
    if(lib_method && klass->HasGenerics()) {
      for(Type* declared : lib_method->GetDeclarationTypes()) {
        if(NamesLibraryClassParameter(declared, klass)) {
          lib_method = nullptr;
          break;
        }
      }
    }
  }

  // check private class scope
  const std::wstring bundle_name = klass->GetBundleName();
  if(!klass->IsPublic() && current_class && current_class->GetBundleName() != bundle_name) {
    ProcessError(static_cast<Expression*>(method_call), L"Cannot access private class '" + klass->GetName() + L"' from this bundle scope");
  }

  // names no path consumed must not bind to a library method by position; a
  // chained call has no guard. Without a method, the call is some other path's.
  if(lib_method && call_params->HasNames()) {
    call_params->ClearNames();
    ProcessError(static_cast<Expression*>(method_call), L"Named arguments need a method or function of a class; this call has no parameter names");
  }

  method_call->SetOriginalLibraryClass(klass);
  AnalyzeMethodCall(lib_method, method_call, klass->IsVirtual() && !is_parent, is_expr, depth);
}

/****************************
 * Analyzes a method call.  This
 * is method call within a linked
 * library
 ****************************/
void ContextAnalyzer::AnalyzeMethodCall(LibraryMethod* lib_method, MethodCall* method_call, bool is_virtual, bool is_expr, const int depth)
{
  if(lib_method) {
    ExpressionList* call_params = method_call->GetCallingParameters();
    std::vector<Expression*> expressions = call_params->GetExpressions();

    for(size_t i = 0; i < expressions.size(); ++i) {
      Expression* expression = expressions[i];
      if(expression->GetExpressionType() == METHOD_CALL_EXPR && expression->GetEvalType() &&
         expression->GetEvalType()->GetType() == NIL_TYPE) {
        ProcessError(static_cast<Expression*>(method_call), L"Invalid operation with 'Nil' value");
      }
    }

    // public/private check
    if(lib_method->IsStatic() && lib_method->GetMethodType() == PRIVATE_METHOD) {
      ProcessError(static_cast<Expression*>(method_call), L"Cannot reference a private function from this context");
    }
    else if(!lib_method->IsStatic() && (lib_method->GetMethodType() == PRIVATE_METHOD || lib_method->GetMethodType() == NEW_PRIVATE_METHOD) &&
            !lib_method->GetLibraryClass()->GetParentName().empty()) {
      if(method_call->GetPreviousExpression()) {
        Expression* pre_expr = method_call->GetPreviousExpression();
        while(pre_expr->GetPreviousExpression()) {
          pre_expr = pre_expr->GetPreviousExpression();
        }
        switch(pre_expr->GetExpressionType()) {
        case METHOD_CALL_EXPR: {
          MethodCall* prev_method_call = static_cast<MethodCall*>(pre_expr);
          if(prev_method_call->GetCallType() != NEW_INST_CALL && prev_method_call->GetLibraryMethod() &&
             !prev_method_call->GetLibraryMethod()->IsStatic() && !prev_method_call->GetEntry() &&
             !prev_method_call->GetVariable()) {
            ProcessError(static_cast<Expression*>(method_call), L"Cannot reference a method from this context");
          }
        }
          break;

        case CHAR_LIT_EXPR:
        case INT_LIT_EXPR:
        case FLOAT_LIT_EXPR:
        case BOOLEAN_LIT_EXPR:
        case CHAR_STR_EXPR:
        case STAT_ARY_EXPR:
        case VAR_EXPR:
          break;

        default:
          ProcessError(static_cast<Expression*>(method_call), L"Cannot reference a method from this context");
          break;
        }
      }
      else if(!method_call->GetEntry() && !method_call->GetVariable()) {
        ProcessError(static_cast<Expression*>(method_call), L"Cannot reference a method from this context");
      }
    }

    // static check
    if(InvalidStatic(method_call, lib_method)) {
      ProcessError(static_cast<Expression*>(method_call), L"Cannot reference an instance method from this context" +
                   std::wstring(current_method && current_method->IsLambda() ? L"\n\tIn a lambda, call it through the instance: @self->" + method_call->GetMethodName() + L"(..)" : L""));
    }

    // cannot create an instance of a virtual class
    if((lib_method->GetMethodType() == NEW_PUBLIC_METHOD || lib_method->GetMethodType() == NEW_PRIVATE_METHOD) && is_virtual) {
      ProcessError(static_cast<Expression*>(method_call), L"Cannot create an instance of a virtual class or interface, check the constructor");
    }

    // cannot call an unimplemented function
    if(lib_method->IsVirtual() && lib_method->IsStatic()) {
       ProcessError(static_cast<Expression*>(method_call), L"Cannot call an unimplemented virtual function");
    }

    // associate method
    lib_method->GetLibraryClass()->SetCalled(true);
    method_call->SetLibraryMethod(lib_method);

    // a generic method's return type, with the call's inferred type arguments (#1242)
    // (they are put in below, once the class's own parameters are mapped)
    BindWrittenMethodGenerics(method_call, lib_method->GetReturn());

    if(method_call->GetMethodCall()) {
      method_call->GetMethodCall()->SetEvalType(lib_method->GetReturn(), false);
    }

    // enum check
    if(method_call->GetMethodCall() && method_call->GetMethodCall()->GetCallType() == ENUM_CALL) {
      ProcessError(static_cast<Expression*>(method_call), L"Invalid enum reference");
    }

    if(lib_method->GetReturn()->GetType() == NIL_TYPE && method_call->GetCastType() && !IsReceiverCast(method_call)) {
      ProcessError(static_cast<Expression*>(method_call), L"Cannot cast a Nil return value");
    }

    // map Generic to concrete types
    LibraryClass* lib_klass = lib_method->GetLibraryClass();
    const bool is_new = lib_method->GetMethodType() == NEW_PUBLIC_METHOD || lib_method->GetMethodType() == NEW_PRIVATE_METHOD;
    const bool same_cls_return = ClassEquals(lib_method->GetReturn()->GetName(), nullptr, lib_klass);
    if((is_new || same_cls_return) && lib_klass->HasGenerics()) {
      const std::vector<LibraryClass*> class_generics = lib_klass->GetGenericClasses();
      // A call on the previous call's result -- 'source->AddString(..)->AddInt(..)'
      // -- has no entry or variable of its own. Its eval type is the raw return
      // that SetLibraryMethod put there, 'ObjectSource<T>', so its arguments were
      // the class's own parameter, and 'T' was checked as a concrete class:
      // "Undefined class or interface: 'T'". The previous call handed over the
      // receiver's arguments, as ResolveGenericType already reads them.
      //
      // They are the receiver's arguments and not the result's: put on the
      // result as well, 'Swap() ~ Sw<B, A>' gave back the Sw<A, B> it was
      // called on after another call, and Vector's 'Map<S>(..) ~ Vector<S>' a
      // Vector of the receiver's elements. The result's are mapped below, as
      // those of any other return are.
      const bool from_receiver = !is_new && method_call->GetConcreteTypes().empty() && !method_call->GetEntry() &&
        !method_call->GetVariable() && !method_call->GetReceiverGenerics().empty();
      const std::vector<Type*> concrete_types = from_receiver ? method_call->GetReceiverGenerics() : GetConcreteTypes(method_call);
      if(class_generics.size() != concrete_types.size()) {
        ProcessError(static_cast<Expression*>(method_call), L"Generic type mismatch for class '" + lib_klass->GetName() +
                     L"': expected " + ToString(class_generics.size()) +
                     L" type parameter(s), got " + ToString(concrete_types.size()));
      }
      // check individual types
      if(class_generics.size() == concrete_types.size()) {
        for(size_t i = 0; i < concrete_types.size(); ++i) {
          Type* concrete_type = concrete_types[i];
          LibraryClass* class_generic = class_generics[i];
          if(class_generic->HasGenericInterface()) {
            // concrete type
            ResolveClassEnumType(concrete_type);
            // validate against EVERY bound (T : A & B & ...)
            const std::vector<Type*> bounds = class_generic->GetAllGenericInterfaces();
            for(size_t b = 0; b < bounds.size(); ++b) {
              Type* backing_type = bounds[b];
              ResolveClassEnumType(backing_type);
              ValidateGenericBacking(concrete_type, backing_type->GetName(), static_cast<Expression*>(method_call));
            }
          }
          else if(concrete_types.size() == 1) {
            // concrete type
            ResolveClassEnumType(concrete_type);
            const std::wstring concrete_name = concrete_type->GetName();
            // validate backing
            ValidateGenericBacking(concrete_type, concrete_name, static_cast<Expression*>(method_call));
          }
        }
      }
      if(!from_receiver) {
        method_call->GetEvalType()->SetGenerics(concrete_types);
      }
    }

    // resolve generic to concrete, if needed
    Type* eval_type = method_call->GetEvalType();
    if(lib_method->GetLibraryClass()->HasGenerics()) {
      // A return built from the class's own parameters -- Map->GetKeys() is
      // Vector<K> -- has its arguments mapped through the receiver's, so
      // `a->GetKeys()` on a Map<String, IntRef> is a Vector<String>. Without
      // this the caller had to write `<K>`, and even a declared
      // `k : Vector<String> := a->GetKeys()` was rejected (#1182).
      if(eval_type->HasGenerics() && method_call->GetConcreteTypes().empty()) {
        eval_type = MapReturnGenerics(eval_type, method_call, nullptr, lib_klass);
        method_call->SetEvalType(eval_type, false);
      }
      eval_type = ResolveGenericType(eval_type, method_call, nullptr, lib_klass, true);
      // a generic method's return type, with the call's inferred type
      // arguments (#1242): along the declaration, so that what a type
      // parameter of the method was bound to is not mapped again as one of
      // the class's (see the program-class path)
      eval_type = SubstituteAlong(lib_method->GetReturn(), eval_type, method_call->GetMethodGenericBindings());
      method_call->SetEvalType(eval_type, false);
    }
    else if(!method_call->GetMethodGenericBindings().empty()) {
      method_call->SetEvalType(SubstituteMethodGenerics(lib_method->GetReturn(), method_call->GetMethodGenericBindings()), false);
    }

    if(!lib_method->GetLibraryClass()->HasGenerics() && lib_method->GetReturn()->HasGenerics()) {
      const std::vector<Type*> concrete_types = method_call->GetConcreteTypes();
      const std::vector<Type*> generic_types = lib_method->GetReturn()->GetGenerics();
      if(concrete_types.size() == generic_types.size()) {
        for(size_t i = 0; i < concrete_types.size(); ++i) {
          Type* concrete_type = concrete_types[i];
          ResolveClassEnumType(concrete_type);

          Type* generic_type = generic_types[i];
          ResolveClassEnumType(generic_type);

          // (the method's own type parameter is what the written argument
          // fixes, 'Fn->Wrap(Nil)<Dog>', and is not the bound it reads as)
          if(generic_type->HasMethodGeneric()) {
            continue;
          }
          ValidateConcretes(concrete_type, generic_type, method_call);
        }
      }
      else {
        if(concrete_types.empty()) {
          for(const auto& generic_type : generic_types) {
            if(!ResolveClassEnumType(generic_type)) {
              ProcessError(static_cast<Expression*>(method_call), L"Invalid concrete type");
            }
          }
        }
        else {
          ProcessError(static_cast<Expression*>(method_call), L"Generic to concrete size mismatch");
        }
      }
    }

    // (The first type argument written was once taken for the whole result
    // where it had one type argument of its own, so for an 'm : Map<String,
    // Vector<IntRef>>' the correct 'm->GetValues()<Vector<IntRef>>' was a
    // Vector<IntRef> and not the Vector of them it returns.)
    MarkAssertedArguments(method_call, lib_method->GetReturn(), nullptr, lib_method->GetLibraryClass());

    // The next call in a chain takes its type arguments from its own eval type,
    // which was set above to the RAW return -- 'V' for Map->Find -- so
    // `m->Find(k)->Insert(x)` looked for Insert(H) on a Set with no H and
    // failed, while the same call through a local worked. Hand it the resolved
    // return, type arguments and all, as the program-class path does (#1182).
    if(method_call->GetMethodCall() && method_call->GetEvalType()) {
      method_call->GetMethodCall()->SetEvalType(method_call->GetEvalType(), false);
      method_call->GetMethodCall()->SetReceiverGenerics(method_call->GetEvalType()->GetGenerics());
    }

    // next call
    use_static_check = false;
    AnalyzeExpressionMethodCall(method_call, depth + 1);
  }
  else {
    AnalyzeVariableFunctionCall(method_call, depth + 1);
  }
}

/********************************
 * Analyzes a call through a function
 * value held by 'entry': a function
 * variable 'f(x)', or the hidden local
 * of a curried call 'F(a)(b)'
 ********************************/
void ContextAnalyzer::AnalyzeFunctionValueCall(MethodCall* method_call, SymbolEntry* entry, const std::wstring& call_name, const int depth)
{
  entry->WasLoaded();

  // a function type has no parameter names (#1244)
  if(method_call->GetCallingParameters()->HasNames()) {
    ProcessError(static_cast<Expression*>(method_call), L"A function value has no parameter names; pass its arguments by position");
    method_call->GetCallingParameters()->ClearNames();
  }

  // track rouge return
  ++nested_call_depth;

  // generate parameter strings
  Type* type = entry->GetType();
  AnalyzeVariableFunctionParameters(type, static_cast<Expression*>(method_call));

  // The arguments of a call by name were analyzed when it was looked for in the classes. Those of
  // 'F(a)(b)' were not. (Analyzed a second time below, they made 'f(f(f(..)))' twice the work at each level.)
  if(method_call->IsCurriedCall()) {
    AnalyzeExpressions(method_call->GetCallingParameters(), depth + 1);
  }

  // get calling and function parameters
  const std::vector<Type*> func_params = type->GetFunctionParameters();
  std::vector<Expression*> calling_params = method_call->GetCallingParameters()->GetExpressions();
  if(func_params.size() != calling_params.size()) {
    ProcessError(static_cast<Expression*>(method_call), L"Function call parameter size mismatch");
    return;
  }

  // check parameters
  std::wstring dyn_func_params_str;
  ExpressionList* boxed_resolved_params = TreeFactory::Instance()->MakeExpressionList();
  for(size_t i = 0; i < func_params.size(); ++i) {
    Type* func_param = func_params[i];
    Expression* calling_param = calling_params[i];

    // check for boxing/unboxing
    Expression* boxed_param = BoxExpression(func_param, calling_param, depth + 1);
    if(boxed_param) {
      boxed_resolved_params->AddExpression(boxed_param);
    }
    else {
      // a holder for a primitive parameter is its value, as in a call by name
      Expression* last = calling_param;
      while(last->GetMethodCall()) {
        last = last->GetMethodCall();
      }
      bool unboxed = false;
      Expression* replaced = UnboxAs(func_param, last, false, unboxed, depth + 1);
      if(unboxed) {
        boxed_param = replaced ? replaced : calling_param;
        boxed_resolved_params->AddExpression(boxed_param);
      }
    }
    // add default
    if(!boxed_param) {
      boxed_resolved_params->AddExpression(calling_param);
    }

    // encode parameter: the PARAMETER's dimension -- this read the function
    // type's own, which is 0, so an Int[] parameter never matched (#1183)
    dyn_func_params_str += EncodeType(func_param);
    for(int j = 0; j < func_param->GetDimension(); ++j) {
      dyn_func_params_str += L'*';
    }
    dyn_func_params_str += L',';
  }

  // method call parameters. This count becomes the DYN_MTHD_CALL operand,
  // which the JIT reads as the number of operand-stack WORDS holding the
  // arguments (it marshals operand + 2 entries with the func-ref's own two
  // words). A function-typed argument is two words, so counting parameters
  // left a call like apply(Test->Inc(Int) ~ Int, 4) one word short under the
  // JIT and crashed it; the interpreter ignores the operand.
  int param_words = 0;
  for(size_t i = 0; i < func_params.size(); ++i) {
    param_words += (func_params[i]->GetType() == FUNC_TYPE && func_params[i]->GetDimension() == 0) ? 2 : 1;
  }
  type->SetFunctionParameterCount(param_words);
  // a lambda is inferred from the parameter it is passed to
  for(Expression* parameter : boxed_resolved_params->GetExpressions()) {
    if(parameter->GetExpressionType() == LAMBDA_EXPR) {
      AnalyzeExpression(parameter, depth + 1);
    }
  }

  // check parameters against the dynamic definition. An exact encoding is a
  // match; otherwise each argument is matched by the rules a named call uses,
  // so with g : (Base) ~ Base, g("hi") and g(Nil) are accepted -- they were
  // rejected for not being exactly Base (#1183)
  // The encoding has no type arguments, so for a parameter with them it says
  // only that the class is the same: with g : (Vector<Thing>) ~ Int,
  // g(Vector->New()<Odd>) was an exact match and compiled. Such a parameter
  // is matched by the named call's rules below, which compare them.
  bool has_type_args = false;
  for(size_t i = 0; i < func_params.size(); ++i) {
    if(func_params[i]->GetType() == CLASS_TYPE && func_params[i]->HasGenerics()) {
      has_type_args = true;
    }
  }
  const std::wstring call_params_str = EncodeMethodCall(boxed_resolved_params, depth);
  bool params_match = !has_type_args && dyn_func_params_str == call_params_str;
  std::wstring array_message;
  Expression* array_argument = nullptr;
  if(!params_match) {
    params_match = true;
    const std::vector<Expression*> resolved_params = boxed_resolved_params->GetExpressions();
    for(size_t i = 0; i < resolved_params.size() && i < func_params.size(); ++i) {
      // 0 or 1: a function value's arguments are not unboxed
      const int compare = MatchCallingParameter(resolved_params[i], func_params[i], nullptr, nullptr, depth);
      if(compare < 0 || compare > 1) {
        params_match = false;
        // an array of another class: said as it is of a call by name
        Type* given = GetExpressionType(resolved_params[i], depth + 1);
        if(array_message.empty() && given && given->GetType() == CLASS_TYPE && func_params[i]->GetType() == CLASS_TYPE &&
           func_params[i]->GetDimension() > 0 && given->GetDimension() == func_params[i]->GetDimension()) {
          array_message = ArrayElementMessage(given->GetName(), func_params[i]->GetName());
          array_argument = resolved_params[i];
        }
      }
    }
  }
  if(!params_match && array_argument) {
    ProcessError(array_argument, array_message);
  }
  else if(!params_match) {
    ProcessError(static_cast<Expression*>(method_call), L"Undefined function/method call: '" + call_name +
                 L"(..)'\n\tEnsure calling parameters are properly casted\n\tConsider first class and static use function calls");
  }
  else {
    // a number is converted to the parameter's type, as in a call by name: a Float passed for an Int
    // reached the function as its bits
    const std::vector<Expression*> passed_params = boxed_resolved_params->GetExpressions();
    for(size_t i = 0; i < passed_params.size() && i < func_params.size(); ++i) {
      // (the function's type is written in this method: its type parameters are this method's)
      CheckTypeParameters(func_params[i], passed_params[i], depth + 1);
      Expression* last = passed_params[i];
      while(last->GetMethodCall()) {
        last = last->GetMethodCall();
      }
      Type* passed = last->GetCastType() ? last->GetCastType() : last->GetEvalType();
      if(passed && func_params[i]->GetDimension() == 0 && IsScalar(last) &&
         (passed->GetType() == FLOAT_TYPE) != (func_params[i]->GetType() == FLOAT_TYPE)) {
        AnalyzeRightCast(func_params[i], last->GetEvalType(), last, true, depth + 1);
      }
    }
  }
  // reset calling parameters
  method_call->SetCallingParameters(boxed_resolved_params);

  // '@func(x)' in a function, which has no instance to load '@func' from: its frame's
  // instance word is its caller's, and was read as an object of this class
  if(InvalidStatic(entry) && !capture_lambda) {
    ProcessError(static_cast<Expression*>(method_call), L"Cannot reference an instance variable from this context");
    return;
  }

  // set entry reference and return type
  method_call->SetFunctionalCall(entry);
  // (with its dimension: a call on the array 'f : () ~ Int[]' returns was made on its address as an Int)
  method_call->SetEvalType(type->GetFunctionReturn(), false);
  // Type arguments after a call of a function value, 'f()<String>', are held
  // to what the function returns as after a call by name; they were read and
  // dropped, whatever they said.
  if(method_call->HasConcreteTypes()) {
    Type* declared = type->GetFunctionReturn();
    const std::vector<Type*> written = method_call->GetConcreteTypes();
    if(!declared || declared->GetType() != CLASS_TYPE || !declared->HasGenerics()) {
      ProcessPrimaryError(static_cast<Expression*>(method_call), L"Type arguments follow a call that returns a generic class: '" +
                   call_name + L"' returns '" + (declared ? DescribeFunctionType(declared) : std::wstring(L"Nil")) + L"'");
    }
    else if(declared->GetGenerics().size() != written.size()) {
      ProcessError(static_cast<Expression*>(method_call), L"Generic size mismatch, ensure calling parameters and generic types match");
    }
    else {
      const std::vector<Type*> declared_args = declared->GetGenerics();
      for(size_t i = 0; i < written.size(); ++i) {
        Type* declared_arg = TypeFactory::Instance()->MakeType(declared_args[i]);
        Type* written_arg = TypeFactory::Instance()->MakeType(written[i]);
        const bool written_known = ResolveGenericArguments(written_arg);
        if(!written_known) {
          // (one that names no type was passed over with the rest)
          ProcessError(static_cast<Expression*>(method_call), L"Undefined class or enum: '" + DescribeFunctionType(written[i]) + L"'");
          break;
        }
        if(ResolveGenericArguments(declared_arg) && (FormatGenericType(declared_arg) != FormatGenericType(written_arg) ||
           !TypeParametersAgree(declared_arg, written_arg, 1, true) || !TypeParametersAgree(written_arg, declared_arg, 1, true))) {
          ProcessError(static_cast<Expression*>(method_call), L"Invalid generic to concrete type mismatch '" +
                       DescribeFunctionType(written_arg) + L"' to '" + DescribeFunctionType(declared_arg) + L"'");
          break;
        }
      }
    }
  }
  if(method_call->GetMethodCall()) {
    method_call->GetMethodCall()->SetEvalType(type->GetFunctionReturn(), false);
    // 'f(1)->Get()' for an f that returns a Cell<Dog>: the next call's class
    // parameters are the return's type arguments, as after a call by name.
    // Without them its 'T' had nothing to stand for ("Undefined class
    // reference: 'T'"), though 'c := f(1); c->Get()' compiled.
    Type* func_rtrn = type->GetFunctionReturn();
    if(func_rtrn && func_rtrn->GetType() == CLASS_TYPE && func_rtrn->HasGenerics()) {
      ResolveClassEnumType(func_rtrn);
      method_call->GetMethodCall()->SetReceiverGenerics(func_rtrn->GetGenerics());
    }
  }
  // 'f()[1]'
  AnalyzeCallIndices(method_call, depth);

  // next call
  AnalyzeExpressionMethodCall(method_call, depth + 1);

  // check for rouge return
  --nested_call_depth;
  RogueReturn(method_call);
}

/********************************
 * Analyzes a curried call 'F(a)(b)':
 * 'method_call' applies the function
 * value 'expression' returned. The value
 * goes into a hidden local, and the call
 * is then a function-value call (#1184).
 ********************************/
void ContextAnalyzer::AnalyzeCurriedCall(Expression* expression, MethodCall* method_call, const int depth)
{
  // the callee's name, for messages
  std::wstring callee_name;
  if(expression->GetExpressionType() == METHOD_CALL_EXPR) {
    MethodCall* callee = static_cast<MethodCall*>(expression);
    callee_name = callee->IsCurriedCall() ? L"(..)" : callee->GetMethodName();
    if(callee_name.empty()) {
      callee_name = callee->GetVariableName();
    }
  }
  const std::wstring call_name = callee_name + L"(..)";

  // binary-op operands are analyzed more than once: reuse the first pass's local
  SymbolEntry* entry = method_call->GetFunctionalEntry();
  if(!entry) {
    // the previous link's own result (GetExpressionType would walk on into this link)
    Type* func_type = expression->GetEvalType();
    bool is_scalar = true;
    if(expression->GetExpressionType() == METHOD_CALL_EXPR && static_cast<MethodCall*>(expression)->GetCallIndices()) {
      is_scalar = false;
    }

    if(!func_type || func_type->GetType() != FUNC_TYPE || func_type->GetDimension() > 0 || !is_scalar) {
      const std::wstring type_name = func_type ? FormatGenericType(func_type) : L"Nil";
      ProcessError(static_cast<Expression*>(method_call), L"Cannot call the result of '" + call_name + L"': it is '" +
                   type_name + L"', not a function\n\t'F(a)(b)' calls the function value F(a) returns; end the statement with ';' if a new statement was meant");
      return;
    }

    if(!current_method || !current_table) {
      ProcessError(static_cast<Expression*>(method_call), L"A curried call must be inside a method or function");
      return;
    }

    static int curried_tmp_id = 0;
    const std::wstring tmp_name = current_method->GetName() + L":#curried_tmp#" + std::to_wstring(curried_tmp_id++);
    entry = TreeFactory::Instance()->MakeSymbolEntry(tmp_name, TypeFactory::Instance()->MakeType(func_type), false, true);
    current_table->AddEntry(entry, true);
    entry->WasLoaded();
  }

  AnalyzeFunctionValueCall(method_call, entry, call_name, depth);
}

/********************************
 * Analyzes a dynamic function
 * call
 ********************************/
void ContextAnalyzer::AnalyzeVariableFunctionCall(MethodCall* method_call, const int depth)
{
  // dynamic function call that is not bound to a class/function until runtime
  // (a class by its place in the syntax has no such function: a variable with the function's name is not it)
  // (nor is it meant by a call on something: 'x->f(3)' calls a method of 'x', and ran the variable 'f' with 'x' ignored)
  const bool class_receiver = method_call->IsClassReceiver() || !method_call->IsUnqualified();
  SymbolEntry* entry = class_receiver ? nullptr : GetEntry(method_call->GetMethodName());

  // a function or FuncRef variable captured from the enclosing scope of a
  // lambda: resolve it as a variable so the closure copy is created and the
  // call loads it from closure memory
  if(!entry && !class_receiver && capture_lambda && !capture_frames.empty() &&
     ResolveCaptureEntry(method_call->GetMethodName(), capture_frames.size() - 1)) {
    Statement* mc_stmt = static_cast<Statement*>(method_call);
    Variable* variable = TreeFactory::Instance()->MakeVariable(mc_stmt->GetFileName(), mc_stmt->GetLineNumber(),
                                                               mc_stmt->GetLinePosition(), method_call->GetMethodName());
    AnalyzeVariable(variable, depth + 1);
    if(variable->GetEntry() && variable->GetEntry()->IsClosureEntry()) {
      entry = variable->GetEntry();
    }
  }

  // Direct call of a FuncRef<R> instance: `v()` desugars to `(v->Get())()`.
  // FuncRef only wraps a nullary `() ~ R`, so the call is always zero-arg.
  // Synthesize and resolve the `v->Get()` unwrap, materialize its `() ~ R`
  // result into a hidden local temp, then fall through to the ordinary
  // functional-call path on that temp -- reusing the existing
  // STOR/LOAD_FUNC_VAR + DYN_MTHD_CALL lowering (no VM/JIT change).
  if(entry && entry->GetType() && entry->GetType()->GetType() == CLASS_TYPE &&
     entry->GetType()->GetName() == L"System.FuncRef") {
    if(method_call->GetFuncRefUnwrap()) {
      // Already desugared on an earlier pass (binary-op operands are analyzed
      // more than once). Reuse the functional temp established the first time
      // instead of re-synthesizing, otherwise `entry` stays the raw FuncRef and
      // the call is wrongly rejected as undefined.
      entry = method_call->GetFunctionalEntry();
    }
    else {
      Statement* mc_stmt = static_cast<Statement*>(method_call);
      const std::wstring mc_file = mc_stmt->GetFileName();
      const int mc_ln = mc_stmt->GetLineNumber();
      const int mc_lp = mc_stmt->GetLinePosition();
      ExpressionList* no_args = TreeFactory::Instance()->MakeExpressionList();
      MethodCall* unwrap = TreeFactory::Instance()->MakeMethodCall(
        mc_file, mc_ln, mc_lp,
        method_call->GetMidLineNumber(), method_call->GetMidLinePosition(),
        mc_stmt->GetEndLineNumber(), mc_stmt->GetEndLinePosition(),
        method_call->GetMethodName(), L"Get", no_args);
      AnalyzeMethodCall(unwrap, depth + 1);

      Type* unwrap_type = unwrap->GetEvalType();
      if(unwrap_type && unwrap_type->GetType() == FUNC_TYPE) {
        // unique per desugar site -- two `v()` on one line share a line/position,
        // so a counter (not line:pos) is required to avoid temp-name collisions
        static int func_ref_tmp_id = 0;
        const std::wstring tmp_name = current_method->GetName() + L":#funcref_tmp#" +
          std::to_wstring(func_ref_tmp_id++);
        SymbolEntry* tmp = TreeFactory::Instance()->MakeSymbolEntry(tmp_name, unwrap_type, false, true);
        current_table->AddEntry(tmp, true);
        tmp->WasLoaded();
        method_call->SetFuncRefUnwrap(unwrap);
        entry = tmp;  // continue as a functional call on the unwrapped temp
      }
    }
  }

  if(entry && entry->GetType() && entry->GetType()->GetType() == FUNC_TYPE) {
    AnalyzeFunctionValueCall(method_call, entry, method_call->GetMethodName(), depth);
  }
  else if(!use_static_check) {
    const std::wstring &mthd_name = method_call->GetMethodName();
    const std::wstring &var_name = method_call->GetVariableName();

    if(ReportJsonLiteralValue(method_call) || ReportMapLiteralEntry(method_call)) {
      // said in terms of the literal
    }
    else if(mthd_name.size() > 0) {
      std::wstring message = L"Undefined function/method call: '" + mthd_name +
        L"(..)'\n\tEnsure calling parameters are properly casted\n\tConsider first class and static use function calls";
      ProcessErrorAlternativeMethods(message);
      ProcessError(static_cast<Expression*>(method_call), message);
    }
    else {
      std::wstring message = L"Undefined function/method call: '" + var_name +
        L"(..)'\n\tEnsure calling parameters are properly casted\n\tConsider first class and static use function calls";
      ProcessErrorAlternativeMethods(message);
      ProcessError(static_cast<Expression*>(method_call), message);
    }
  }
}

/********************************
 * Analyzes a function reference
 ********************************/
void ContextAnalyzer::AnalyzeFunctionReference(Class* klass, MethodCall* method_call,
                                               std::wstring &encoding, const int depth)
{
  const std::wstring func_encoding = EncodeFunctionReference(method_call->GetCallingParameters(), depth);
  const std::wstring encoded_name = klass->GetName() + L':' + method_call->GetMethodName() +
    L':' + encoding + func_encoding;

  Method* method = klass->GetMethod(encoded_name);
  // A function with type parameters of its own is encoded with their bounds,
  // 'Score<T : Named & Aged>(x : T)' as 'Score:o.Named,', and so was found by
  // 'Score(Named) ~ Int': the reference took any Named, and the function
  // called 'Age()' on it. It is refused, as it is where the name written is
  // not the encoded one.
  // (a lambda carries the names of the method it is written in)
  if(method && !method->IsLambda() && !method->GetGenericBounds().empty()) {
    ProcessError(static_cast<Expression*>(method_call), L"A reference cannot be to a function with type parameters of its own: '" +
                 method_call->GetMethodName() + L"'\n\tCall it from a lambda of the type that is meant, '\\(..) ~ .. : (..) => " +
                 PlainTypeName(klass->GetName()) + L"->" + method_call->GetMethodName() + L"(..)'");
    return;
  }
  if(method) {
    const std::wstring func_type_id = L"m.(" + func_encoding + L")~" + method->GetEncodedReturn();

    Type* type = TypeParser::ParseType(func_type_id);
    type->SetFunctionParameterCount((int)method_call->GetCallingParameters()->GetExpressions().size());
    type->SetFunctionReturn(method->GetReturn());
    method_call->SetEvalType(type, true);

    if(!method->IsStatic()) {
      ProcessError(static_cast<Expression*>(method_call), L"References to methods are not allowed, only functions");
    }

    if(method->IsVirtual()) {
      ProcessError(static_cast<Expression*>(method_call), L"References to methods cannot be virtual");
    }

    // check return type
    Type* rtrn_type = method_call->GetFunctionalReturn();
    // (a lambda's own function is referred to with the type it was built
    // with, so there is nothing to compare; and its signature was written
    // before its body was analyzed, which gives a bounded type parameter of
    // the class its bound's name: a '\() ~ T' in a 'G<T : Dog>' was compared
    // as 'Dog' with the 'T' of its own signature and refused)
    const bool own_lambda = method->IsLambda() && rtrn_type == method->GetReturn();
    if(rtrn_type->GetType() != method->GetReturn()->GetType() || rtrn_type->GetDimension() != method->GetReturn()->GetDimension()) {
      ProcessError(static_cast<Expression*>(method_call), L"Mismatch function return types");
    }
    else if(rtrn_type->GetType() == CLASS_TYPE) {
      if(ResolveClassEnumType(rtrn_type)) {
        // with its type arguments, as the method's signature has them: without,
        // a reference to a function returning 'Vector<Thing>' never matched
        const std::wstring rtrn_encoded_name = L"o." + rtrn_type->GetName() + EncodeResolvedGenerics(rtrn_type) +
          std::wstring(rtrn_type->GetDimension(), L'*');
        if(!own_lambda && rtrn_encoded_name != method->GetEncodedReturn()) {
          ProcessError(static_cast<Expression*>(method_call), L"Mismatch function return types");
        }
      }
      else {
        ProcessError(static_cast<Expression*>(method_call),
                     L"Undefined class or enum: '" + FormatTypeString(rtrn_type->GetName()) + L"'");
      }
    }
    else if(rtrn_type->GetType() == FUNC_TYPE) {
      // A function that returns a function: the type written for it is that
      // function's whole type, every parameter and the return with their type
      // arguments. Only that both were function types was looked at, and
      // 'Make() ~ () ~ Cell<Cat>' named a function returning '() ~ Cell<Dog>'.
      const std::wstring rtrn_encoded_name = L"m." + EncodeFunctionType(rtrn_type->GetFunctionParameters(), rtrn_type->GetFunctionReturn());
      if(!own_lambda && rtrn_encoded_name != method->GetEncodedReturn()) {
        ProcessError(static_cast<Expression*>(method_call), L"Mismatch function return types");
      }
    }
    method->GetClass()->SetCalled(true);
    method_call->SetOriginalClass(klass);
    method_call->SetMethod(method, false);
  }
  else {
    const std::wstring &mthd_name = method_call->GetMethodName();
    const std::wstring &var_name = method_call->GetVariableName();

    // A reference is to one function of one type, and a generic function is
    // one for every type: it was reported as undefined, with advice on casts
    bool is_generic = false;
    const std::vector<Method*> named = klass->GetAllUnqualifiedMethods(mthd_name);
    for(size_t i = 0; i < named.size(); ++i) {
      if(!named[i]->GetGenericBounds().empty()) {
        is_generic = true;
      }
    }
    if(is_generic) {
      ProcessError(static_cast<Expression*>(method_call), L"A reference cannot be to a function with type parameters of its own: '" +
                   mthd_name + L"'\n\tCall it from a lambda of the type that is meant, '\\(..) ~ .. : (..) => " +
                   PlainTypeName(klass->GetName()) + L"->" + mthd_name + L"(..)'");
    }
    else if(mthd_name.size() > 0) {
      ProcessError(static_cast<Expression*>(method_call), L"Undefined function/method call: '" +
                   mthd_name + L"(..)'\n\tEnsure calling parameters are properly casted\n\tConsider first class and static use function calls");
    }
    else {
      ProcessError(static_cast<Expression*>(method_call), L"Undefined function/method call: '" +
                   var_name + L"(..)'\n\tEnsure calling parameters are properly casted\n\tConsider first class and static use function calls");
    }
  }
}

/****************************
 * Checks a function reference
 ****************************/
void ContextAnalyzer::AnalyzeFunctionReference(LibraryClass* klass, MethodCall* method_call,
                                               std::wstring &encoding, const int depth)
{
  const std::wstring func_encoding = EncodeFunctionReference(method_call->GetCallingParameters(), depth);
  const std::wstring encoded_name = klass->GetName() + L':' + method_call->GetMethodName() + L':' + encoding + func_encoding;

  LibraryMethod* method = klass->GetMethod(encoded_name);
  // (a function with type parameters of its own, found by its bounds: see
  // the program-class path)
  if(method && (method->IsGeneric() || method->HasUnplacedGeneric())) {
    ProcessError(static_cast<Expression*>(method_call), L"A reference cannot be to a function with type parameters of its own: '" +
                 method_call->GetMethodName() + L"'\n\tCall it from a lambda of the type that is meant, '\\(..) ~ .. : (..) => " +
                 PlainTypeName(klass->GetName()) + L"->" + method_call->GetMethodName() + L"(..)'");
    return;
  }
  if(method) {
    const std::wstring func_type_id = L"m.(" + func_encoding + L")~" + method->GetEncodedReturn();
    Type* type = TypeParser::ParseType(func_type_id);
    type->SetFunctionParameterCount((int)method_call->GetCallingParameters()->GetExpressions().size());
    type->SetFunctionReturn(method->GetReturn());
    method_call->SetEvalType(type, true);

    if(!method->IsStatic()) {
      ProcessError(static_cast<Expression*>(method_call), L"References to methods are not allowed, only functions");
    }

    if(method->IsVirtual()) {
      ProcessError(static_cast<Expression*>(method_call), L"References to methods cannot be virtual");
    }

    // check return type
    Type* rtrn_type = method_call->GetFunctionalReturn();
    if(rtrn_type->GetType() != method->GetReturn()->GetType() || rtrn_type->GetDimension() != method->GetReturn()->GetDimension()) {
      ProcessError(static_cast<Expression*>(method_call), L"Mismatch function return types");
    }
    else if(rtrn_type->GetType() == CLASS_TYPE) {
      if(ResolveClassEnumType(rtrn_type)) {
        // with its type arguments, as the method's signature has them: without,
        // a reference to a function returning 'Vector<Thing>' never matched
        const std::wstring rtrn_encoded_name = L"o." + rtrn_type->GetName() + EncodeResolvedGenerics(rtrn_type) +
          std::wstring(rtrn_type->GetDimension(), L'*');
        if(rtrn_encoded_name != method->GetEncodedReturn()) {
          ProcessError(static_cast<Expression*>(method_call), L"Mismatch function return types");
        }
      }
      else {
        ProcessError(static_cast<Expression*>(method_call),
                     L"Undefined class or enum: '" + FormatTypeString(rtrn_type->GetName()) + L"'");
      }
    }
    else if(rtrn_type->GetType() == FUNC_TYPE) {
      // A function that returns a function: the type written for it is that
      // function's whole type, every parameter and the return with their type
      // arguments. Only that both were function types was looked at, and
      // 'Make() ~ () ~ Cell<Cat>' named a function returning '() ~ Cell<Dog>'.
      const std::wstring rtrn_encoded_name = L"m." + EncodeFunctionType(rtrn_type->GetFunctionParameters(), rtrn_type->GetFunctionReturn());
      if(rtrn_encoded_name != method->GetEncodedReturn()) {
        ProcessError(static_cast<Expression*>(method_call), L"Mismatch function return types");
      }
    }
    method->GetLibraryClass()->SetCalled(true);
    method_call->SetOriginalLibraryClass(klass);
    method_call->SetLibraryMethod(method, false);
  }
  else {
    const std::wstring &mthd_name = method_call->GetMethodName();
    const std::wstring &var_name = method_call->GetVariableName();

    // A reference is to one function of one type, and a generic function is
    // one for every type: it was reported as undefined, with advice on casts
    bool is_generic = false;
    const std::vector<LibraryMethod*> named = klass->GetUnqualifiedMethods(mthd_name);
    for(size_t i = 0; i < named.size(); ++i) {
      if(named[i]->IsGeneric()) {
        is_generic = true;
      }
    }
    if(is_generic) {
      ProcessError(static_cast<Expression*>(method_call), L"A reference cannot be to a function with type parameters of its own: '" +
                   mthd_name + L"'\n\tCall it from a lambda of the type that is meant, '\\(..) ~ .. : (..) => " +
                   PlainTypeName(klass->GetName()) + L"->" + mthd_name + L"(..)'");
    }
    else if(mthd_name.size() > 0) {
      ProcessError(static_cast<Expression*>(method_call), L"Undefined function/method call: '" +
                   mthd_name + L"(..)'\n\tEnsure calling parameters are properly casted\n\tConsider first class and static use function calls");
    }
    else {
      ProcessError(static_cast<Expression*>(method_call), L"Undefined function/method call: '" +
                   var_name + L"(..)'\n\tEnsure calling parameters are properly casted\n\tConsider first class and static use function calls");
    }
  }
}

/****************************
 * 'x->TypeOf(C)' of a number, a function or an enum:
 * the value has no class to ask about, and was read
 * as a reference
 ****************************/
void ContextAnalyzer::CheckTypeOfVariable(Variable* variable, Expression* expression)
{
  Type* type = variable->GetEntry() ? variable->GetEntry()->GetType() : nullptr;
  if(type && type->GetType() != VAR_TYPE && type->GetType() != NIL_TYPE && !variable->GetCastType() &&
     (type->GetDimension() == 0 || variable->GetIndices()) &&
     (type->GetType() != CLASS_TYPE || HasProgramOrLibraryEnum(type->GetName()))) {
    ProcessError(expression, L"Invalid 'TypeOf' check, only complex classes are supported: '" + variable->GetName() + L"' is " + DescribeType(type));
  }
}

/****************************
 * The type of an expression's own
 * value, before its cast and without
 * the calls after it. A subscript
 * leaves an element, whose type still
 * has the array's dimension: 'is_array'
 * says whether the value is an array.
 ****************************/
Type* ContextAnalyzer::OwnValueType(Expression* expression, bool &is_array)
{
  Type* type = expression->GetEvalType();
  is_array = type && type->GetDimension() > 0;

  switch(expression->GetExpressionType()) {
  case VAR_EXPR: {
    Variable* variable = static_cast<Variable*>(expression);
    if(!variable->IsRowValue() && variable->GetChainedTypes().empty() && variable->GetEntry() && variable->GetEntry()->GetType()) {
      type = variable->GetEntry()->GetType();
      is_array = type->GetDimension() > 0 && !variable->GetIndices();
    }
    else if(!variable->IsRowValue()) {
      is_array = false;
    }
  }
    break;

  case METHOD_CALL_EXPR: {
    MethodCall* call = static_cast<MethodCall*>(expression);
    if(!call->IsFunctionDefinition() && call->GetCallType() == METHOD_CALL) {
      if(call->GetMethod()) {
        type = call->GetMethod()->GetReturn();
      }
      else if(call->GetLibraryMethod()) {
        type = call->GetLibraryMethod()->GetReturn();
      }
      else if(call->IsFunctionalCall() && call->GetFunctionalEntry() && call->GetFunctionalEntry()->GetType()->GetFunctionReturn()) {
        type = call->GetFunctionalEntry()->GetType()->GetFunctionReturn();
      }
      is_array = type && type->GetDimension() > 0 && !call->GetCallIndices();
    }
  }
    break;

  case STAT_ARY_EXPR:
    if(static_cast<StaticArray*>(expression)->GetIndices()) {
      is_array = false;
    }
    break;

  default:
    break;
  }

  return type;
}

/****************************
 * A cast or a 'TypeOf(..)' that no
 * value of the expression's type can
 * have. The check is of the value
 * itself, so it is the same for a
 * variable, a call, a link of a chain
 * and a calculation; it was made for
 * some of them, and the others read a
 * number as a reference.
 ****************************/
void ContextAnalyzer::CheckConversion(Expression* expression)
{
  Type* cast_type = expression->GetCastType();
  if((!cast_type && !expression->GetTypeOf()) || IsReceiverCast(expression) || !expression->TakeConversionCheck()) {
    return;
  }

  // the node of 'v->TypeOf(C)->M()' is checked where it is resolved (AnalyzeEnumCall)
  if(expression->GetExpressionType() == METHOD_CALL_EXPR && !cast_type &&
     static_cast<MethodCall*>(expression)->GetCallType() == ENUM_CALL && static_cast<MethodCall*>(expression)->GetVariable()) {
    return;
  }

  bool is_array = false;
  Type* type = OwnValueType(expression, is_array);
  if(!type || type->GetType() == VAR_TYPE || type->GetType() == ALIAS_TYPE || expression->GetExpressionType() == NIL_LIT_EXPR) {
    return;
  }
  const bool is_enum = type->GetType() == CLASS_TYPE && !is_array && HasProgramOrLibraryEnum(type->GetName());

  if(!cast_type) {
    if(!is_array && (type->GetType() != CLASS_TYPE || is_enum) && expression->GetExpressionType() != VAR_EXPR) {
      Type* value_type = TypeFactory::Instance()->MakeType(type);
      value_type->SetDimension(0);
      ProcessError(expression, L"Invalid 'TypeOf' check, only complex classes are supported: the value is " + DescribeType(value_type));
    }
    return;
  }

  // a class cast of a literal, a '+', a '?:' or a parenthesised value: against its own class, as for a
  // variable. It was compared with itself, so any class was accepted
  if(cast_type->GetType() == CLASS_TYPE && cast_type->GetDimension() == 0 && type->GetType() == CLASS_TYPE && !is_array && !is_enum &&
     (expression->GetExpressionType() == CHAR_STR_EXPR || expression->GetExpressionType() == STR_CONCAT_EXPR ||
      expression->GetExpressionType() == COND_EXPR || expression->GetExpressionType() == STMT_SEQ_EXPR ||
      expression->GetExpressionType() == STAT_ARY_EXPR)) {
    AnalyzeClassCast(cast_type, type, expression, false, 0);
    return;
  }

  // an array is cast to an array of the same kind of elements: numbers of one size, or objects
  if(is_array && cast_type->GetDimension() > 0) {
    const bool is_enum_elem = type->GetType() == CLASS_TYPE && HasProgramOrLibraryEnum(type->GetName());
    const bool is_enum_cast = cast_type->GetType() == CLASS_TYPE && HasProgramOrLibraryEnum(cast_type->GetName());
    if(type->GetType() != cast_type->GetType() || is_enum_elem != is_enum_cast) {
      ProcessError(expression, L"Invalid array cast");
      return;
    }
  }

  // a Bool is no Float, and a number no Bool; the last link of a chain and '(a ?? b)' were not checked
  // (a call's Bool as an Int, a->Equals(b)->As(Int), is 0 or 1)
  const bool is_bool = !is_array && type->GetType() == BOOLEAN_TYPE;
  const bool is_bool_cast = cast_type->GetType() == BOOLEAN_TYPE && cast_type->GetDimension() == 0;
  if(expression->GetExpressionType() == METHOD_CALL_EXPR && !is_array && is_bool != is_bool_cast &&
     (is_bool_cast || cast_type->GetType() == FLOAT_TYPE || cast_type->GetType() == CLASS_TYPE) && type->GetType() != NIL_TYPE &&
     type->GetType() != FUNC_TYPE && cast_type->GetDimension() == 0) {
    Type* value_type = TypeFactory::Instance()->MakeType(type);
    value_type->SetDimension(0);
    ProcessError(expression, L"Invalid cast with classes: " + std::wstring(is_bool_cast ? L"System." : L"") + DescribeType(cast_type) +
                 L" and " + std::wstring(is_bool ? L"System." : L"") + DescribeType(value_type));
    return;
  }

  // a variable's dimension is checked with its cast
  if(type->GetType() != NIL_TYPE && expression->GetExpressionType() != VAR_EXPR && (cast_type->GetDimension() > 0) != is_array) {
    ProcessError(expression, L"Dimension size mismatch");
  }
  else if(is_enum && cast_type->GetType() == CLASS_TYPE && !HasProgramOrLibraryEnum(cast_type->GetName())) {
    ProcessError(expression, L"Invalid cast between class or enum: '" + FormatTypeString(cast_type->GetName()) + L"' and '" + FormatTypeString(type->GetName()) + L"'");
  }
  else if(!is_array && type->GetType() == FLOAT_TYPE && cast_type->GetType() == CLASS_TYPE && HasProgramOrLibraryEnum(cast_type->GetName())) {
    ProcessError(expression, L"Invalid cast with classes: " + FormatTypeString(cast_type->GetName()) + L" and System.Float");
  }
}

/****************************
 * Analyzes a cast
 ****************************/
void ContextAnalyzer::AnalyzeCast(Expression* expression, const int depth)
{
  ResolveSiteScope site_scope(resolve_site, expression);
  const size_t errors_before = diagnostics.ErrorCount();
  CheckConversion(expression);
  if(expression->GetCastType() && diagnostics.ErrorCount() > errors_before) {
    return;
  }

  // type cast
  if(expression->GetCastType()) {
    // the receiver's cast, already checked on the variable
    if(IsReceiverCast(expression)) {
      return;
    }

    // get cast and root types
    Type* cast_type = expression->GetCastType();
    FunctionUsesClassParameter(cast_type, expression);
    if(!TypeParameterWithArguments(cast_type, current_class).empty()) {
      ProcessError(expression, L"Type parameter '" + TypeParameterWithArguments(cast_type, current_class) + L"' takes no type arguments");
    }
    else if(!PlainClassWithArguments(cast_type).empty()) {
      ProcessError(expression, L"Class '" + FormatTypeString(PlainClassWithArguments(cast_type)) + L"' takes no type arguments");
    }
    ResolveClassEnumType(cast_type);
    // the class it names is held to its parameters, as a declaration is:
    // 'b->As(Tagged<Dog>)' for a 'Tagged<T : Named>' and a Dog that is not
    ValidateNestedConcrete(cast_type, expression, nullptr);
    // (see ItermediateOptimizer::CanInlineMethod)
    if(current_method && !TypeParameterName(cast_type).empty()) {
      current_method->SetParameterCast(true);
    }

    Type* root_type = expression->GetBaseType();
    if(!root_type) {
      root_type = expression->GetEvalType();
    }

    if(root_type && root_type->GetType() == VAR_TYPE) {
      ProcessError(expression, L"Cannot cast an uninitialized type");
    }

    // cannot cast across different dimensions
    if(root_type && expression->GetExpressionType() == VAR_EXPR &&
       !static_cast<Variable*>(expression)->GetIndices() &&
       cast_type->GetDimension() != root_type->GetDimension()) {
      ProcessError(expression, L"Dimension size mismatch");
    }

    // The cast converts THIS expression, so check it as if nothing followed it.
    // With the call chain attached, the class check typed the expression by the
    // chain's end: `u->As(IntRef)->Get()->ToString()` checked IntRef against
    // String. (A rule in GetExpressionType that typed every link by its
    // receiver's cast used to hide this, and crashed `u->As(IntRef)->Get() + 1`.)
    // Against the expression's own class, so a downcast still gets its run-time
    // check; a generic parameter (`@a->As(Stringify)` in a class of <A>) is no
    // class to compare with and takes the general path.
    MethodCall* chain = expression->GetMethodCall();
    if(chain && cast_type->GetType() == CLASS_TYPE) {
      expression->ClearMethodCall();
      // (an element, 'names[0]->As(C)->M()', is one object, though its type has the array's dimension)
      if(root_type && root_type->GetType() == CLASS_TYPE &&
         (cast_type->GetDimension() == root_type->GetDimension() || (cast_type->GetDimension() == 0 && IsScalar(expression))) &&
         (SearchProgramClasses(root_type->GetName()) ||
          SearchLibraryClasses(root_type->GetName(), program->GetLibUses(current_class->GetFileName())))) {
        AnalyzeClassCast(cast_type, root_type, expression, false, depth + 1);
      }
      else {
        AnalyzeRightCast(cast_type, root_type, expression, IsScalar(expression), depth + 1);
      }
      expression->SetMethodCall(chain);
    }
    // What a call returns, cast: 'c->Get()->As(Cat)' on a Cell<Dog>. The call
    // was typed by its cast and the cast compared with itself, so any class
    // was accepted, and found out at run time. Against what the call returns
    // for this receiver (a type parameter of the caller's takes the general path).
    else if(cast_type->GetType() == CLASS_TYPE && cast_type->GetDimension() == 0 && expression->GetExpressionType() == METHOD_CALL_EXPR &&
            static_cast<MethodCall*>(expression)->GetCallType() == METHOD_CALL && !expression->GetMethodCall() &&
            expression->GetEvalType() && expression->GetEvalType()->GetType() == CLASS_TYPE && IsScalar(expression) &&
            expression->GetEvalType()->GetDimension() == 0 && TypeParameterName(expression->GetEvalType()).empty() &&
            TypeParameterName(cast_type).empty() && !HasProgramOrLibraryEnum(expression->GetEvalType()->GetName()) &&
            (SearchProgramClasses(expression->GetEvalType()->GetName()) ||
             SearchLibraryClasses(expression->GetEvalType()->GetName(), program->GetLibUses(current_class->GetFileName()))) &&
            (static_cast<MethodCall*>(expression)->GetMethod() || static_cast<MethodCall*>(expression)->GetLibraryMethod())) {
      AnalyzeClassCast(cast_type, expression->GetEvalType(), expression, false, depth + 1);
    }
    else {
      AnalyzeRightCast(cast_type, root_type, expression, IsScalar(expression), depth + 1);
    }
    // What a call returns, cast to a type parameter of the class that has no bound, '@h->Get()->As(T)'
    // in a Box<T>: there is no class to check the object against, and it was given out as a T
    // whatever it was. Refused, as it is for a variable and after two calls; a value that is a T
    // already is not converted.
    if(diagnostics.ErrorCount() == errors_before && cast_type->GetType() == CLASS_TYPE && cast_type->GetDimension() == 0 &&
       expression->GetExpressionType() == METHOD_CALL_EXPR && !expression->GetMethodCall() && current_class && IsScalar(expression, false)) {
      const std::wstring parameter = TypeParameterName(cast_type);
      Class* declared = parameter.empty() || (current_method && current_method->HasGenericName(parameter)) ? nullptr : current_class->GetGenericClass(parameter);
      Type* returned = expression->GetEvalType();
      if(declared && !declared->HasGenericInterface() && returned && returned->GetType() == CLASS_TYPE && TypeParameterName(returned) != parameter) {
        ProcessError(expression, L"Invalid cast between generic: '" + parameter + L"' and class/enum '" + FormatTypeString(returned->GetName()) + L"'");
      }
    }
    // (a value of one of this class's type parameters: checked at run time)
    CheckParameterCast(cast_type, root_type, expression);
    // (and a value cast to one: checked against the instance's type argument)
    CheckCastToParameter(cast_type, expression);
  }
  // 'TypeOf(..)' check
  else if(expression->GetTypeOf()) {
    if(expression->GetTypeOf()->GetType() != CLASS_TYPE) {
      ProcessError(expression, L"Invalid 'TypeOf' check, only allowed for complex classes");
    }

    if(expression->GetExpressionType() == METHOD_CALL_EXPR &&
       (static_cast<MethodCall*>(expression)->GetCallType() == NEW_INST_CALL || static_cast<MethodCall*>(expression)->GetCallType() == NEW_ARRAY_CALL)) {
      ProcessError(expression, L"Invalid 'TypeOf' check during object instantiation");
    }

    if(expression->GetExpressionType() == VAR_EXPR) {
      CheckTypeOfVariable(static_cast<Variable*>(expression), expression);
    }

    Type* type_of = expression->GetTypeOf();
    if(!TypeParameterWithArguments(type_of, current_class).empty()) {
      ProcessError(expression, L"Type parameter '" + TypeParameterWithArguments(type_of, current_class) + L"' takes no type arguments");
    }
    else if(!PlainClassWithArguments(type_of).empty()) {
      ProcessError(expression, L"Class '" + FormatTypeString(PlainClassWithArguments(type_of)) + L"' takes no type arguments");
    }
    if(SearchProgramClasses(type_of->GetName())) {
      Class* klass = SearchProgramClasses(type_of->GetName());
      klass->SetCalled(true);
      type_of->SetName(klass->GetName());
    }
    else if(SearchLibraryClasses(type_of->GetName(), program->GetLibUses(current_class->GetFileName()))) {
      LibraryClass* lib_klass = SearchLibraryClasses(type_of->GetName(), program->GetLibUses(current_class->GetFileName()));
      lib_klass->SetCalled(true);
      type_of->SetName(lib_klass->GetName());
    }
    else {
      ProcessError(expression, L"Invalid 'TypeOf' check, unknown class '" + type_of->GetName() + L"'");
    }
    // (and what it is asked of, 'b->TypeOf(Tagged<Dog>)')
    ValidateNestedConcrete(type_of, expression, nullptr);
    expression->SetEvalType(TypeFactory::Instance()->MakeType(BOOLEAN_TYPE), true);
  }
}

// True for a variable the program wrote. The compiler's own start with '#' (the hidden local
// a guarded element assignment keeps its index in): an error about one is about the index
// that was written, and a note that names '#guard_0' and talks of 'each' loops explains nothing.
static bool IsWrittenVariable(Expression* expression)
{
  if(expression->GetExpressionType() != VAR_EXPR) {
    return false;
  }

  const std::wstring name = static_cast<Variable*>(expression)->GetName();
  return name.empty() || name[0] != L'#';
}

/****************************
 * Analyzes array indices
 ****************************/
void ContextAnalyzer::AnalyzeIndices(ExpressionList* indices, const int depth)
{
  AnalyzeExpressions(indices, depth + 1);

  std::vector<Expression*> unboxed_expressions;
  std::vector<Expression*> expressions = indices->GetExpressions();

  // AnalyzeExpressions above has analyzed every index. Each was analyzed a second time
  // here, so an index that is itself a subscript was analyzed four times, the one inside
  // it eight: 'a[a[a[...]]]' took twice as long for every level (20 levels 1.7 s, 30
  // about half an hour), and anything analysis does once per visit was done twice.
  for(size_t i = 0; i < expressions.size(); ++i) {
    Expression* expression = expressions[i];
    // What the index pushes is the value the expression ends in: for a call chain, what
    // its last call returns, not its head. Reading the first call's type refused
    // 'a[order->Line()->Count()]' (an object is not an index), '"ab"->Size()' and
    // '(s + t)->Size()' (Ints though they start with a String), and accepted
    // 'a[refs->Get(i)->Get()]' only by replacing the written 'Get()'.
    Expression* index_value = expression;
    while(index_value->GetMethodCall()) {
      index_value = index_value->GetMethodCall();
    }
    Type* eval_type = expression->GetEvalType() ? EffectiveStackType(expression) : nullptr;
    if(eval_type) {
      switch(eval_type->GetType()) {
      case BYTE_TYPE:
      case CHAR_TYPE:
      case INT_TYPE:
        // one value, not an array of them: an array's type is its element's
        // with a dimension, so 'values[Indices()]' with 'Indices() ~ Int[]'
        // passed as an Int index and the array's address was used as one
        // (the index is kept, so the subscript is not reported a second time
        // for having too few)
        if(IsWholeArray(expression)) {
          ProcessError(expression, L"An array is not an index: expected a Byte, Char, Int or Enum value");
        }
        unboxed_expressions.push_back(expression);
        break;

      case CLASS_TYPE:
        if(IsEnumExpression(expression)) {
          if(IsWholeArray(expression)) {
            ProcessError(expression, L"An array is not an index: expected a Byte, Char, Int or Enum value");
          }
          unboxed_expressions.push_back(expression);
        }
        else {
          // an IntRef, CharRef or ByteRef index is its value; a FloatRef or a
          // BoolRef is not an index, as a Float or a Bool is not
          bool unboxed = false;
          // The index of a guarded element assignment, 'cells[idx] := E ?? return;', is a
          // sequence: the index is kept in a hidden local where the target evaluates it,
          // and the guard reads the element through that local (Parser::MakeNilGuardElement).
          // A holder is read where the sequence leaves its value, the hidden local; taken
          // as a whole the sequence is neither a variable nor a call, so it was not
          // unboxed, and the guarded form refused the 'IntRef' index that the plain
          // 'cells[idx] := E;' accepts.
          SequenceExpression* kept = index_value->GetExpressionType() == STMT_SEQ_EXPR ? static_cast<SequenceExpression*>(index_value) : nullptr;
          Expression* unboxed_expresion = UnboxAs(TypeFactory::Instance()->MakeType(INT_TYPE), kept ? kept->GetValue() : index_value, true, unboxed, depth);
          if(unboxed && kept) {
            if(unboxed_expresion) {
              kept->SetValue(unboxed_expresion);
            }
            kept->SetEvalType(kept->GetValue()->GetEvalType(), true);
            unboxed_expressions.push_back(expression);
          }
          else if(unboxed) {
            unboxed_expressions.push_back(unboxed_expresion ? unboxed_expresion : expression);
          }
          else {
            // Check if this is a bound variable from each loop
            if(IsWrittenVariable(expression)) {
              Variable* var = static_cast<Variable*>(expression);
              ProcessError(expression, L"Expected Byte, Char, Int or Enum class type\n\tNote: Variable '" + var->GetName() +
                          L"' is bound to array elements using ':='\n\tUse ':' instead of ':=' to iterate over indices in 'each' loops");
            }
            else {
              ProcessError(expression, L"Expected Byte, Char, Int or Enum class type");
            }
          }
        }
        break;

      default:
        // Check if this is a bound variable from each loop
        if(IsWrittenVariable(expression)) {
          Variable* var = static_cast<Variable*>(expression);
          ProcessError(expression, L"Expected Byte, Char, Int or Enum class type\n\tNote: Variable '" + var->GetName() +
                      L"' is bound to array elements using ':='\n\tUse ':' instead of ':=' to iterate over indices in 'each' loops");
        }
        else {
          ProcessError(expression, L"Expected Byte, Char, Int or Enum class type");
        }
        break;
      }
    }
  }

  // reset expressions
  indices->SetExpressions(unboxed_expressions);
}

/****************************
 * Analyzes a simple statement
 ****************************/
void ContextAnalyzer::AnalyzeSimpleStatement(SimpleStatement* simple, const int depth)
{
  Expression* expression = simple->GetExpression();
  if(expression) {
    AnalyzeExpression(expression, depth + 1);
    // `("[" + t + "]")->PrintLine();` -- the chain now hangs off the concatenation
    // node, which AnalyzeExpression already resolved; emit that node instead
    if(expression->GetPreviousExpression() && expression->GetPreviousExpression()->GetExpressionType() == STR_CONCAT_EXPR &&
       expression->GetPreviousExpression()->GetMethodCall()) {
      expression = expression->GetPreviousExpression();
      simple->SetExpression(expression);
    }
    else {
      AnalyzeExpressionMethodCall(expression, depth);
    }

    // ensure it's a valid statement
    if(!expression->GetMethodCall()) {
      ProcessError(expression, L"Invalid statement");
    }
    else {
      // The statement's value is discarded, so the last call of its chain must
      // pop what it returns. The call's own analysis marks it only at the top of
      // an expression, and a parenthesised receiver is analysed a level down:
      // `("a" + t)->Size();`, `(F(k))->Abs();` and `(t ?? "x")->Size();` each left
      // their result on the operand stack, one word for every time the statement
      // ran. Found by checking the operand stack's height at each return.
      RogueReturn(expression->GetMethodCall());
    }
  }
}

/****************************
 * Analyzes a 'if' statement
 ****************************/
void ContextAnalyzer::AnalyzeIf(If* if_stmt, const int depth)
{
#ifdef _DEBUG
  Debug(L"if/else-if/else", if_stmt->GetLineNumber(), depth);
#endif

  // expression
  Expression* expression = if_stmt->GetExpression();
  if(expression) {
    AnalyzeExpression(expression, depth + 1);
    expression = UnboxCondition(expression, depth);
    if_stmt->SetExpression(expression);
    if(!IsBooleanExpression(expression)) {
      ProcessError(expression, L"Expected Bool expression");
    }
  }
  // 'if' statements
  AnalyzeStatements(if_stmt->GetIfStatements(), depth + 1);

  If* next = if_stmt->GetNext();
  if(next) {
    AnalyzeIf(next, depth);
  }

  // 'else'
  StatementList* else_list = if_stmt->GetElseStatements();
  if(else_list) {
    AnalyzeStatements(else_list, depth + 1);
  }
}

/****************************
 * Analyzes a 'select' statement
 ****************************/
void ContextAnalyzer::AnalyzeSelect(Select* select_stmt, const int depth)
{
  // What the select is on, for the labels below: a label is a constant of the
  // same kind. Both stay false when the expression is neither (reported here).
  bool is_int_select = false;
  bool is_str_select = false;
  // 'match', or a 'select' used as a value, on an enum: its labels are checked against the enum
  Enum* subject_enum = nullptr;
  LibraryEnum* subject_lib_enum = nullptr;

  // expression
  Expression* expression = select_stmt->GetAssignment()->GetExpression();
  if(expression) {
    AnalyzeExpression(expression, depth + 1);
    // 'select(first + last)', 'match (first + last)->Size() { .. }': a concatenation is
    // analyzed into a node of its own, which has its value and the calls written after
    // it; the '+' it was written as has neither. That node is the subject, as it is the
    // value of a 'return' and of an argument. Left as the '+', such a subject was refused
    // with "Expected integer or string expression".
    if(expression->GetPreviousExpression() && expression->GetPreviousExpression()->GetExpressionType() == STR_CONCAT_EXPR) {
      expression = expression->GetPreviousExpression();
      select_stmt->GetAssignment()->SetExpression(expression);
    }
    // 'select(counts->Get(i))': an IntRef, CharRef or ByteRef is its value
    if(!IsIntegerExpression(expression)) {
      Expression* last = expression;
      while(last->GetMethodCall()) {
        last = last->GetMethodCall();
      }
      bool unboxed = false;
      Expression* replaced = UnboxAs(TypeFactory::Instance()->MakeType(INT_TYPE), last, true, unboxed, depth);
      if(unboxed && replaced) {
        expression = replaced;
        select_stmt->GetAssignment()->SetExpression(expression);
      }
    }
    const bool is_int_expr = IsIntegerExpression(expression);
    is_int_select = is_int_expr;
    if(select_stmt->IsChecked() && is_int_expr) {
      AnalyzeSelectSubjectEnum(expression, subject_enum, subject_lib_enum);
    }

#ifndef _SYSTEM
    // A string subject is one whose VALUE is a String: what the whole expression pushes,
    // the end of its call chain. It was typed by the head of the chain, so in
    // 'select("ab"->Size())', 'match Name()->Size() { .. }' and '"ab"->Get(0)' the subject
    // was taken for a String as well as for the integer it is, and the HashID() meant for
    // a string was added after 'Size()': "Undefined function/method call: 'HashID(..)'".
    // (Before the hash was taken at run time such a subject was replaced, call and all, by
    // the hash of the literal it starts with, and the select silently took 'other'.)
    Type* subject_type = expression->GetEvalType() ? EffectiveStackType(expression) : nullptr;
    const bool is_str_expr = !is_int_expr && subject_type && subject_type->GetType() == CLASS_TYPE &&
                             (subject_type->GetName() == L"System.String" || subject_type->GetName() == L"String");
    if(!is_int_expr && !is_str_expr) {
      ProcessError(expression, L"Expected integer or string expression");
    }

    is_str_select = is_str_expr;
    if(is_str_expr) {
      if(expression->GetExpressionType() == VAR_EXPR && !expression->GetMethodCall()) {
        Variable* var_expr = static_cast<Variable*>(expression);
        expression = TreeFactory::Instance()->MakeMethodCall(select_stmt->GetFileName(), select_stmt->GetLineNumber(),
                                                             select_stmt->GetLinePosition(), select_stmt->GetEndLineNumber(),
                                                             select_stmt->GetEndLinePosition(), -1, -1, var_expr, L"HashID",
                                                             TreeFactory::Instance()->MakeExpressionList());
        AnalyzeExpression(expression, depth + 1);
        select_stmt->GetAssignment()->SetExpression(expression);
      }
      else if(IsStringConstant(expression)) {
        const std::wstring subject_text = ConstantStringText(static_cast<CharacterString*>(expression));
        expression = TreeFactory::Instance()->MakeIntegerLiteral(select_stmt->GetFileName(), select_stmt->GetLineNumber(),
                                                                 select_stmt->GetLinePosition(), HashString(subject_text.c_str(), subject_text.size()));
        select_stmt->GetAssignment()->SetExpression(expression);
      }
      else {
        // Any other string: a call's result ('select(GetName())'), a variable
        // with calls after it ('select(name->Trim())'), an interpolated literal.
        // Its value exists only when the program runs, so the hash is taken
        // there, by a HashID() at the end of the expression's call chain. This
        // branch used to treat every string that was not a variable as a
        // literal: the node was read as a CharacterString whatever it was, and
        // the text hashed came from memory that was not a string. The select
        // then compared against that number and took 'other', or the compiler
        // stopped with "out of memory" or a crash while copying the "text".
        Expression* tail = expression;
        while(tail->GetMethodCall()) {
          tail = tail->GetMethodCall();
        }
        tail->SetMethodCall(TreeFactory::Instance()->MakeMethodCall(select_stmt->GetFileName(), select_stmt->GetLineNumber(),
                                                                    select_stmt->GetLinePosition(), -1, -1,
                                                                    select_stmt->GetEndLineNumber(), select_stmt->GetEndLinePosition(),
                                                                    L"", L"HashID", TreeFactory::Instance()->MakeExpressionList()));
        // resolved as AnalyzeExpression resolves a link: inside an expression,
        // so the call's value is not taken for one that nothing uses
        ++expression_depth;
        AnalyzeExpressionMethodCall(tail, depth + 1);
        --expression_depth;
      }
    }
#else
    if(!is_int_expr) {
      ProcessError(expression, L"Expected integer expression");
    }
#endif
  }

  // labels and expressions
  std::map<ExpressionList*, StatementList*> statements = select_stmt->GetStatements();
  if(statements.size() < 1) {
    ProcessError(select_stmt, L"Select statement must have at least one label");
  }

  // duplicate value vector
  INT64_VALUE value = 0;
  std::map<INT64_VALUE, StatementList*> label_statements;
  // Iterate the cases in a deterministic (source-position) order. `statements` is
  // keyed by ExpressionList* (a heap pointer), so iterating it directly visits the
  // cases in pointer-address order, which varies on every compile (ASLR). The
  // case-label strings are interned into the char-string pool right here (via
  // AnalyzeExpressions, before they are hashed for the jump table), so that
  // pointer order leaked into the pool and made the emitted .obl non-reproducible.
  // Sorting by the first case expression's source position restores a stable,
  // parse-like order without changing semantics — label_statements is value-keyed,
  // so its final contents are independent of insertion order.
  std::vector<std::pair<ExpressionList*, StatementList*> > ordered_cases(statements.begin(), statements.end());
  std::sort(ordered_cases.begin(), ordered_cases.end(),
            [](const std::pair<ExpressionList*, StatementList*>& a, const std::pair<ExpressionList*, StatementList*>& b) {
              const std::vector<Expression*> a_exprs = a.first->GetExpressions();
              const std::vector<Expression*> b_exprs = b.first->GetExpressions();
              Expression* a_first = a_exprs.empty() ? nullptr : a_exprs.front();
              Expression* b_first = b_exprs.empty() ? nullptr : b_exprs.front();
              if(!a_first || !b_first) {
                return a_first < b_first;
              }
              if(a_first->GetLineNumber() != b_first->GetLineNumber()) {
                return a_first->GetLineNumber() < b_first->GetLineNumber();
              }
              return a_first->GetLinePosition() < b_first->GetLinePosition();
            });
  for(size_t c = 0; c < ordered_cases.size(); ++c) {
    // expressions
    ExpressionList* expressions = ordered_cases[c].first;
    AnalyzeExpressions(expressions, depth + 1);
    // check expression type
    std::vector<Expression*> expression_list = expressions->GetExpressions();
    for(size_t i = 0; i < expression_list.size(); ++i) {
      Expression* expression = expression_list[i];
      if(expression && (subject_enum || subject_lib_enum)) {
        // an item of another enum, or a number, would be compared by value
        MethodCall* item_call = expression->GetExpressionType() == METHOD_CALL_EXPR ? static_cast<MethodCall*>(expression) : nullptr;
        if(item_call && item_call->GetMethodCall()) {
          item_call = item_call->GetMethodCall();
        }
        const bool is_item = item_call && ((subject_enum && item_call->GetEnumItem() && item_call->GetEnumItem()->GetEnum() == subject_enum) ||
                                           (subject_lib_enum && item_call->GetLibraryEnumItem() && item_call->GetLibraryEnumItem()->GetEnum() == subject_lib_enum));
        if(!is_item) {
          const std::wstring enum_name = FormatTypeString(subject_enum ? subject_enum->GetName() : subject_lib_enum->GetName());
          ProcessError(expression, L"Expected an item of '" + enum_name + L"', the enum this '" + select_stmt->GetKeyword() + L"' is on");
          continue;
        }
      }
      if(expression) {
        switch(expression->GetExpressionType()) {
        case CHAR_STR_EXPR: {
          const CharacterString* char_str_expr = static_cast<CharacterString*>(expression);
          // A label is matched by the hash of its text, taken here. A label with
          // something interpolated ("{$v}") or called on it ("B"->ToLower()) has
          // no text until the program runs: its source text was hashed instead,
          // and the label then matched nothing, or the wrong value, in silence.
          if(!IsStringConstant(expression)) {
            ProcessError(expression, L"A select label must be a constant: a string literal with nothing interpolated and nothing called on it");
          }
          else if(is_int_select) {
            ProcessError(expression, L"String label in a select on an integer");
          }
          // (the text the program has, not the text written: the escapes of
          // "a\tb" were hashed as a backslash and a 't', and the label matched
          // no string a program could hold)
          const std::wstring label_text = ConstantStringText(static_cast<CharacterString*>(expression));
          value = HashString(label_text.c_str(), label_text.size());
          if(DuplicateCaseItem(label_statements, value)) {
            ProcessError(expression, L"Duplicate select hash value for '" + char_str_expr->GetString() + L'\'');
          }
          // The subject is hashed where the program runs, over that machine's
          // characters: a character past U+FFFF is two of them where wchar_t has
          // 16 bits and one where it has 32, so the label's text has a second hash
          // there. The arm takes both; a program compiled on one kind of machine
          // went to 'other' on the other kind.
          INT64_VALUE other_value = 0;
          if(OtherWidthHash(label_text, other_value) && other_value != value) {
            if(DuplicateCaseItem(label_statements, other_value)) {
              ProcessError(expression, L"Duplicate select hash value for '" + char_str_expr->GetString() + L'\'');
            }
            label_statements.insert(std::pair<INT64_VALUE, StatementList*>(other_value, ordered_cases[c].second));
          }
        }
          break;

        case CHAR_LIT_EXPR:
          CheckSelectIntegerLabel(expression, is_str_select);
          value = static_cast<CharacterLiteral*>(expression)->GetValue();
          if(DuplicateCaseItem(label_statements, value)) {
            ProcessError(expression, L"Duplicate select value '" + ToString(value) + L'\'');
          }
          break;

        case INT_LIT_EXPR:
          CheckSelectIntegerLabel(expression, is_str_select);
          value = static_cast<IntegerLiteral*>(expression)->GetValue();
          if(DuplicateCaseItem(label_statements, value)) {
            ProcessError(expression, L"Duplicate select value '" + ToString(value) + L'\'');
          }
          break;

        case METHOD_CALL_EXPR: {
          // get method call
          MethodCall* mthd_call = static_cast<MethodCall*>(expression);
          if(mthd_call->GetMethodCall()) {
            mthd_call = mthd_call->GetMethodCall();
          }
          // check type
          if((mthd_call->GetEnumItem() || mthd_call->GetLibraryEnumItem()) && is_str_select) {
            ProcessError(expression, L"Integer label in a select on a string");
          }
          if(mthd_call->GetEnumItem()) {
            value = mthd_call->GetEnumItem()->GetId();
            if(DuplicateCaseItem(label_statements, value)) {
              ProcessError(expression, L"Duplicate select value '" + ToString(value) + L'\'');
            }
          }
          else if(mthd_call->GetLibraryEnumItem()) {
            value = mthd_call->GetLibraryEnumItem()->GetId();
            if(DuplicateCaseItem(label_statements, value)) {
              ProcessError(expression, L"Duplicate select value '" + ToString(value) + L'\'');
            }
          }
          else {
            ProcessError(expression, L"Expected integer literal or enum item");
          }
        }
          break;

        default:
          ProcessError(expression, L"Expected integer literal or enum item");
          break;
        }
      }

      // statements get associated here and validated below
      label_statements.insert(std::pair<INT64_VALUE, StatementList*>(value, ordered_cases[c].second));
    }
  }
  select_stmt->SetLabelStatements(label_statements);

  if(select_stmt->IsChecked()) {
    AnalyzeSelectCoverage(select_stmt, subject_enum, subject_lib_enum);
  }

  // process statements (in parse order)
  if(select_stmt->IsValue()) {
    AnalyzeSelectValues(select_stmt, depth);
  }
  else {
    std::vector<StatementList*> statement_lists = select_stmt->GetStatementLists();
    for(size_t i = 0; i < statement_lists.size(); ++i) {
      AnalyzeStatements(statement_lists[i], depth + 1);
    }
  }
}

/****************************
 * The text of a string literal with nothing interpolated, as the program
 * holds it: its escapes read. (GetString is the text as written.)
 ****************************/
std::wstring ContextAnalyzer::ConstantStringText(CharacterString* char_str)
{
  const std::vector<CharacterStringSegment*> segments = char_str->GetSegments();
  if(segments.empty()) {
    return char_str->GetString();
  }

  std::wstring text;
  for(size_t i = 0; i < segments.size(); ++i) {
    if(segments[i]->GetType() == STRING) {
      text += segments[i]->GetString();
    }
  }
  return text;
}

/****************************
 * The hash a string has where characters are of the other width (HashString,
 * sys.h, over the same text): a character past U+FFFF is a surrogate pair of
 * 16-bit characters and one of 32 bits. False for a text that reads the same
 * on both.
 ****************************/
bool ContextAnalyzer::OtherWidthHash(const std::wstring &text, INT64_VALUE &hash)
{
  std::vector<size_t> units;
  bool differs = false;
  for(size_t i = 0; i < text.size(); ++i) {
    const size_t unit = (size_t)(unsigned long)text[i];
    if(sizeof(wchar_t) == 2) {
      const size_t next = i + 1 < text.size() ? (size_t)(unsigned long)text[i + 1] : 0;
      if(unit >= 0xD800 && unit <= 0xDBFF && next >= 0xDC00 && next <= 0xDFFF) {
        units.push_back(0x10000 + ((unit - 0xD800) << 10) + (next - 0xDC00));
        differs = true;
        ++i;
        continue;
      }
    }
    else if(unit > 0xFFFF && unit <= 0x10FFFF) {
      units.push_back(0xD800 + ((unit - 0x10000) >> 10));
      units.push_back(0xDC00 + ((unit - 0x10000) & 0x3FF));
      differs = true;
      continue;
    }
    units.push_back(unit);
  }
  if(!differs) {
    return false;
  }

  // as HashString does
  size_t value = 14695981039346656037ull;
  for(size_t i = 0; i < units.size(); ++i) {
    value ^= units[i];
    value *= 1099511628211ull;
  }
  hash = (INT64_VALUE)value;
  return true;
}

/****************************
 * The enum a 'match' subject is, if it is one. A 'consts' group is a set of
 * named integers, not a closed set of items, so it does not count.
 ****************************/
void ContextAnalyzer::AnalyzeSelectSubjectEnum(Expression* expression, Enum*& eenum, LibraryEnum*& lib_eenum)
{
  while(expression->GetMethodCall()) {
    expression = expression->GetMethodCall();
  }

  Type* type = expression->GetCastType() ? expression->GetCastType() : expression->GetEvalType();
  if(type && type->GetType() == CLASS_TYPE && type->GetDimension() == 0) {
    eenum = SearchProgramEnums(type->GetName());
    if(eenum && eenum->IsConsts()) {
      eenum = nullptr;
    }
    else if(!eenum) {
      lib_eenum = SearchLibraryEnums(type->GetName(), program->GetLibUses());
      // Not 'GetOffset() < 0': that set aside every enum numbered from a
      // negative value along with the consts groups (Number->Format := -20,
      // Runtime->Signal := -40), so a 'match' that named all of its items was
      // still told to add an 'other' arm. The library's record says which of
      // the two it is.
      if(lib_eenum && lib_eenum->IsConsts()) {
        lib_eenum = nullptr;
      }
    }
  }
}

/****************************
 * A 'match' (or a 'select' used as a value) takes some arm for every value it
 * can meet: with no 'other' arm, the labels of an enum subject name every item
 * of the enum, and the error names the items that are missing. A value needs
 * an arm for every subject, so one on anything but an enum needs 'other'.
 ****************************/
void ContextAnalyzer::AnalyzeSelectCoverage(Select* select_stmt, Enum* eenum, LibraryEnum* lib_eenum)
{
  if(select_stmt->GetOther()) {
    return;
  }

  const std::wstring keyword = select_stmt->GetKeyword();
  if(!eenum && !lib_eenum) {
    if(select_stmt->IsValue()) {
      ProcessError(select_stmt, L"A '" + keyword + L"' used as a value needs an 'other' arm, unless it is on an enum and names every item");
    }
    return;
  }

  // by value, in the order the items are numbered
  std::map<INT64_VALUE, std::wstring> items;
  if(eenum) {
    std::map<const std::wstring, EnumItem*> enum_items = eenum->GetItems();
    for(std::map<const std::wstring, EnumItem*>::iterator iter = enum_items.begin(); iter != enum_items.end(); ++iter) {
      items.insert(std::pair<INT64_VALUE, std::wstring>(iter->second->GetId(), iter->first));
    }
  }
  else {
    std::map<const std::wstring, LibraryEnumItem*> enum_items = lib_eenum->GetItems();
    for(std::map<const std::wstring, LibraryEnumItem*>::iterator iter = enum_items.begin(); iter != enum_items.end(); ++iter) {
      items.insert(std::pair<INT64_VALUE, std::wstring>(iter->second->GetId(), iter->first));
    }
  }

  const std::wstring enum_name = FormatTypeString(eenum ? eenum->GetName() : lib_eenum->GetName());
  const std::map<INT64_VALUE, StatementList*> label_statements = select_stmt->GetLabelStatements();
  std::wstring missing;
  for(std::map<INT64_VALUE, std::wstring>::iterator iter = items.begin(); iter != items.end(); ++iter) {
    if(label_statements.find(iter->first) == label_statements.end()) {
      if(!missing.empty()) {
        missing += L", ";
      }
      missing += iter->second;
    }
  }

  if(!missing.empty()) {
    ProcessError(select_stmt, L"This '" + keyword + L"' does not cover every item of '" + enum_name + L"', missing: " + missing +
                 L"\n\tAdd an arm for each missing item, or an 'other' arm.");
  }
  else {
    // some arm is always taken: the return-path check needs no 'other'
    select_stmt->SetExhaustive();
  }
}

/****************************
 * The arms of a 'match' or 'select' used as a value. Each is one assignment to
 * the hidden local the value is read from; the first gives the local its type
 * and the rest must agree with it, as the two branches of '?' must. A Nil arm
 * has no type of its own, so the typed arms go first. The arms hold no block,
 * so none opens a scope.
 ****************************/
void ContextAnalyzer::AnalyzeSelectValues(Select* select_stmt, const int depth)
{
  const std::wstring keyword = select_stmt->GetKeyword();

  std::vector<Assignment*> typed_arms;
  std::vector<Assignment*> nil_arms;
  std::vector<StatementList*> statement_lists = select_stmt->GetStatementLists();
  for(size_t i = 0; i < statement_lists.size(); ++i) {
    std::vector<Statement*> statements = statement_lists[i]->GetStatements();
    if(!statements.empty()) {
      Assignment* arm = static_cast<Assignment*>(statements.front());
      Expression* value = arm->GetExpression();
      if(value->GetExpressionType() == NIL_LIT_EXPR && !value->GetCastType() && !value->GetMethodCall()) {
        nil_arms.push_back(arm);
      }
      else {
        typed_arms.push_back(arm);
      }
    }
  }

  if(typed_arms.empty()) {
    if(!nil_arms.empty()) {
      ProcessError(select_stmt, L"Every arm of this '" + keyword + L"' is Nil, so its value has no type");
      // one error: the value is given a type, so what uses it has nothing to add
      Variable* value = nil_arms.front()->GetVariable();
      AnalyzeVariable(value, depth + 1);
      if(value->GetEntry()) {
        Type* base_type = TypeFactory::Instance()->MakeType(CLASS_TYPE, L"System.Base");
        value->GetEntry()->SetType(base_type);
        value->SetTypes(base_type);
      }
    }
    return;
  }

  Type* value_type = nullptr;
  for(size_t i = 0; i < typed_arms.size(); ++i) {
    Assignment* arm = typed_arms[i];
    // the casts the arm was written with: one more after the assignment is a
    // conversion the assignment made to fit the arm to the value's type
    Expression* head = arm->GetExpression();
    Expression* tail = head;
    while(tail->GetMethodCall()) {
      tail = tail->GetMethodCall();
    }
    Type* head_cast = head->GetCastType();
    Type* tail_cast = tail->GetCastType();

    const size_t errors = diagnostics.ErrorCount();
    AnalyzeStatement(arm, depth + 1);
    if(diagnostics.ErrorCount() != errors) {
      // the assignment has said what is wrong with this arm
      continue;
    }

    Type* arm_type = GetExpressionType(arm->GetExpression(), depth + 1);
    if(!arm_type || arm_type->GetType() == NIL_TYPE) {
      continue;
    }

    if(!value_type) {
      if(arm_type->GetType() == VAR_TYPE) {
        ProcessError(arm->GetExpression(), L"An arm of a '" + keyword + L"' used as a value has no value");
        return;
      }
      value_type = arm_type;
      continue;
    }

    // An Int arm after a Float one (or a Char after an Int) would be converted
    // without a word, and the value would depend on the order of the arms. Two
    // classes are checked as a cast by the assignment.
    Type* converted = head->GetCastType() != head_cast ? head->GetCastType() : (tail->GetCastType() != tail_cast ? tail->GetCastType() : nullptr);
    // a literal takes the value's type without a cast ('a' then 66): its own type tells
    Type* written = tail == head && !head_cast ? head->GetBaseType() : nullptr;
    const bool retyped = written && written->GetType() != CLASS_TYPE && written->GetType() != NIL_TYPE &&
      value_type->GetType() != CLASS_TYPE && written->GetType() != value_type->GetType();
    if((converted && converted->GetType() != CLASS_TYPE) || retyped || arm_type->GetType() != value_type->GetType()) {
      ProcessError(arm->GetExpression(), L"The arms of a '" + keyword + L"' used as a value differ in type: this one is not " + DescribeType(value_type) +
                   L", as an earlier one is\n\tConvert it explicitly, as in value->As(" + DescribeType(value_type) + L")");
    }
  }

  for(size_t i = 0; i < nil_arms.size(); ++i) {
    AnalyzeStatement(nil_arms[i], depth + 1);
  }
}

/****************************
 * Analyzes a critical section
 ****************************/
/****************************
 * Analyzes 'try { } on(e : T) { }
 * finally { }' (#1247): each handler's
 * type is System.Error or a subclass,
 * and none is unreachable behind an
 * earlier one
 ****************************/
void ContextAnalyzer::AnalyzeTry(Try* try_stmt, const int depth)
{
#ifdef _DEBUG
  Debug(L"try", try_stmt->GetLineNumber(), depth);
#endif

  if(try_stmt->GetHandlers().empty() && !try_stmt->GetFinally()) {
    ProcessError(try_stmt, L"A 'try' block needs an 'on' clause or a 'finally' block");
  }

  // the hidden locals hold System.Error
  ResolveClassEnumType(try_stmt->GetErrorEntry()->GetType());
  ResolveClassEnumType(try_stmt->GetRaiseEntry()->GetType());

  AnalyzeStatements(try_stmt->GetBody(), depth + 1);

  const std::vector<TryHandler*> &handlers = try_stmt->GetHandlers();
  std::vector<std::wstring> taken;
  for(size_t i = 0; i < handlers.size(); ++i) {
    TryHandler* handler = handlers[i];

    Type* type = handler->type;
    bool valid = type->GetType() == CLASS_TYPE && type->GetDimension() == 0 && ResolveClassEnumType(type);
    Class* klass = valid ? SearchProgramClasses(type->GetName()) : nullptr;
    LibraryClass* lib_klass = valid && !klass ? SearchLibraryClasses(type->GetName(), program->GetLibUses(current_class->GetFileName())) : nullptr;
    if(!valid || (!klass && !lib_klass) || !ValidDownCast(L"System.Error", klass, lib_klass)) {
      ProcessError(try_stmt, L"An 'on' clause takes System.Error or a subclass of it");
    }
    else {
      // an earlier clause for this class or one of its parents takes every error this one would
      for(size_t j = 0; j < taken.size(); ++j) {
        if(ValidDownCast(taken[j], klass, lib_klass)) {
          ProcessError(try_stmt, L"This 'on' clause is unreachable: an earlier one takes '" + taken[j] + L"'");
          break;
        }
      }
      taken.push_back(type->GetName());
    }

    AnalyzeStatements(handler->statements, depth + 1);
  }

  if(try_stmt->GetFinally()) {
    finally_loops.push_back(in_loop);
    AnalyzeStatements(try_stmt->GetFinally(), depth + 1);
    finally_loops.pop_back();
  }
}

/****************************
 * Analyzes 'using(w := E) { ... }': a scope holding 'w', the body (its own
 * scope) and the 'w->Close()' that runs when the body is left. The parser
 * made the same three scopes.
 ****************************/
void ContextAnalyzer::AnalyzeUsing(Using* using_stmt, const int depth)
{
#ifdef _DEBUG
  Debug(L"using", using_stmt->GetLineNumber(), depth);
#endif

  current_table->NewScope();
  ResolveClassEnumType(using_stmt->GetRaiseEntry()->GetType());
  AnalyzeStatement(using_stmt->GetResource(), depth + 1);
  AnalyzeStatements(using_stmt->GetBody(), depth + 1);
  const size_t errors_before_close = diagnostics.ErrorCount();
  AnalyzeStatements(using_stmt->GetClose(), depth + 1);
  if(diagnostics.ErrorCount() > errors_before_close) {
    ProcessError(using_stmt, L"'using' closes its resource with 'Close()': the type of the resource needs a method named 'Close' that takes no arguments");
  }
  current_table->PreviousScope();
}

void ContextAnalyzer::AnalyzeCritical(CriticalSection* mutex, const int depth)
{
  Variable* variable = mutex->GetVariable();
  if(variable) {
    AnalyzeVariable(variable, depth + 1);
    if(variable->GetEvalType() && variable->GetEvalType()->GetType() == CLASS_TYPE) {
      if(variable->GetEvalType()->GetName() != L"System.Concurrency.ThreadMutex") {
        ProcessError(mutex, L"Expected ThreadMutex type");
      }
    }
    else {
      ProcessError(mutex, L"Expected ThreadMutex type");
    }
    AnalyzeStatements(mutex->GetStatements(), depth + 1);
  }
}

/****************************
 * Analyzes a 'for' statement
 ****************************/
void ContextAnalyzer::AnalyzeFor(For* for_stmt, const int depth)
{
  current_table->NewScope();

  bool is_range = false;

  // A range or 'each' loop always has a '<' condition (the parser builds
  // 'index < range' or 'index < collection->Size()'). Any other condition --
  // a Bool literal, a variable or a call -- is not a CalculatedExpression, and
  // reading its operands read unrelated memory: 'for(...; true; ...)' crashed
  // the compiler.
  CalculatedExpression* cond_expr = nullptr;
  Expression* for_expr = for_stmt->GetExpression();
  if(for_expr && for_expr->GetExpressionType() == LES_EXPR) {
    cond_expr = static_cast<CalculatedExpression*>(for_expr);
  }

  if(cond_expr && cond_expr->GetRight() && cond_expr->GetRight()->GetExpressionType() == METHOD_CALL_EXPR) {
    MethodCall* mthd_call_expr = static_cast<MethodCall*>(cond_expr->GetRight());
    const std::wstring cond_expr_name = mthd_call_expr->GetVariableName();
    if(IsRangeName(cond_expr_name) && (mthd_call_expr->GetCallType() == NEW_INST_CALL || !GetEntry(cond_expr_name))) {
      AnalyzeMethodCall(mthd_call_expr, depth + 1);
      is_range = true;
    }
    else {
      SymbolEntry* cond_expr_entry = current_table->GetEntry(current_method->GetName() + L':' + cond_expr_name);
      if(!cond_expr_entry) {
        // a range captured by an enclosing lambda (#866): without this the range
        // went undetected and the loop was lowered as a collection, so the user
        // was told their Range has no Size()
        cond_expr_entry = ResolveCapturedVariable(cond_expr_name, for_stmt, depth);
      }
      if(cond_expr_entry && cond_expr_entry->GetType() && cond_expr_entry->GetType()->GetType() == CLASS_TYPE && IsRangeName(cond_expr_entry->GetType()->GetName())) {
        Variable* variable = TreeFactory::Instance()->MakeVariable(for_stmt->GetFileName(), for_stmt->GetLineNumber(), for_stmt->GetLinePosition(), cond_expr_name);
        cond_expr_entry->WasLoaded();
        variable->SetEntry(cond_expr_entry);
        variable->SetEvalType(cond_expr_entry->GetType(), true);
        cond_expr->SetRight(variable);
        is_range = true;

        // A captured range lives in closure memory, and its id indexes that memory,
        // not the frame. The loop re-reads the range from a frame slot on every
        // iteration, so give it one of its own -- the same '#<index>_range' local the
        // parser declares for a range expression -- rather than letting the emitter
        // store the closure id as a local slot and clobber whatever local owns it.
        if(cond_expr_entry->IsClosureEntry()) {
          const std::wstring holder_name = current_method->GetName() + L":#" +
            static_cast<Variable*>(cond_expr->GetLeft())->GetName() + L"_range";
          if(!current_table->GetEntry(holder_name)) {
            SymbolEntry* holder_entry = TreeFactory::Instance()->MakeSymbolEntry(holder_name, cond_expr_entry->GetType(), false, true);
            holder_entry->WasLoaded();
            current_table->AddEntry(holder_entry, true);
          }
        }

        Variable* range_var = static_cast<Variable*>(cond_expr->GetLeft());
        SymbolEntry* range_entry = current_table->GetEntry(current_method->GetName() + L':' + range_var->GetName());
        if(range_entry && cond_expr_entry && cond_expr_entry->GetType()) {
          const std::wstring range_name = cond_expr_entry->GetType()->GetName();
          if(range_name == L"System.CharRange") {
            range_entry->SetType(TypeFactory::Instance()->MakeType(CHAR_TYPE));
          }
          else if(range_name == L"System.IntRange") {
            range_entry->SetType(TypeFactory::Instance()->MakeType(INT_TYPE));
          }
          else if(range_name == L"System.FloatRange") {
            range_entry->SetType(TypeFactory::Instance()->MakeType(FLOAT_TYPE));
          }
        }
      }
    }
  }

  // range expression
  if(is_range) {
    Variable* var_expr = static_cast<Variable*>(cond_expr->GetLeft());
    const std::wstring index_name = current_method->GetName() + L":#" + var_expr->GetName() + L"_range";
    SymbolEntry* index_entry = current_table->GetEntry(index_name);
    for_stmt->SetRangeEntry(index_entry);
    for_stmt->SetRange(true);
  }
  // pre-expressions
  else {
    std::vector<Statement*> pre_statements = for_stmt->GetPreStatements()->GetStatements();
    for(size_t i = 0; i < pre_statements.size(); ++i) {
      AnalyzeStatement(pre_statements[i], depth + 1);
    }

    // conditional expression
    Expression* expression = for_stmt->GetExpression();
    if(expression) {
      AnalyzeExpression(expression, depth + 1);
      expression = UnboxCondition(expression, depth);
      for_stmt->SetExpression(expression);

      if(!IsBooleanExpression(expression)) {
        ProcessError(expression, L"Expected Bool expression");
      }

      switch(expression->GetExpressionType()) {
      case AND_EXPR:
      case OR_EXPR:
      case EQL_EXPR:
      case NEQL_EXPR:
      case LES_EXPR:
      case GTR_EXPR:
      case LES_EQL_EXPR:
      case GTR_EQL_EXPR:
      {
        CalculatedExpression* calc_expr = static_cast<CalculatedExpression*>(expression);
        Expression* right_expr = calc_expr->GetRight();
        if(right_expr && right_expr->GetExpressionType() == VAR_EXPR && right_expr->GetEvalType()) {
          Variable* var_expr = static_cast<Variable*>(right_expr);
          if(var_expr->GetIndices() && right_expr->GetEvalType() &&
             (int)(var_expr->GetIndices()->GetExpressions().size()) != right_expr->GetEvalType()->GetDimension()) {
            ProcessError(expression, L"Dimension size mismatch");
          }
        }
      }
      break;

      default:
        break;
      }
    }

    // update expression
    const std::vector<Statement*> update_stmts = for_stmt->GetUpdateStatements()->GetStatements();
    for(const auto& update_stmt : update_stmts) {
      AnalyzeStatement(update_stmt, depth + 1);
    }
  }

  // statements
  in_loop++;
  StatementList* statements = for_stmt->GetStatements();

  // create bound variable and add assignment statement
  if(for_stmt->IsBoundAssignment()) {
    MethodCall* mthd_call_expr = nullptr;
    if(for_stmt->GetExpression()->GetExpressionType() == LES_EXPR) {
      mthd_call_expr = static_cast<MethodCall*>(cond_expr->GetRight());
    }
    else {
      std::vector<Statement*> pre_statements = for_stmt->GetPreStatements()->GetStatements();
      if(!pre_statements.empty()) {
        Assignment* assign = static_cast<Declaration*>(pre_statements.back())->GetAssignment();
        CalculatedExpression* cond_expr = static_cast<CalculatedExpression*>(assign->GetExpression());
        mthd_call_expr = static_cast<MethodCall*>(cond_expr->GetLeft());
      }
    }

    if(mthd_call_expr) {
      SymbolEntry* mthd_call_entry = mthd_call_expr->GetEntry();
      if(!mthd_call_entry && mthd_call_expr->GetVariable()) {
        mthd_call_entry = mthd_call_expr->GetVariable()->GetEntry();
      }

      Expression* right_expr = nullptr;
      if(mthd_call_entry && mthd_call_entry->GetType()) {
        // array variable
        if(mthd_call_entry->GetType()->GetDimension() > 0) {
          const std::wstring& entry_name = mthd_call_entry->GetName();
          const size_t start = entry_name.rfind(':');
          if(start != std::wstring::npos) {
            const std::wstring& var_name = entry_name.substr(start + 1);
            Variable* variable = TreeFactory::Instance()->MakeVariable(for_stmt->GetFileName(), for_stmt->GetLineNumber(), for_stmt->GetLinePosition(), var_name);

            ExpressionList* indices = TreeFactory::Instance()->MakeExpressionList();
            indices->AddExpression(static_cast<CalculatedExpression*>(for_stmt->GetExpression())->GetLeft());
            variable->SetIndices(indices);

            // bind new variable
            AnalyzeVariable(variable, mthd_call_entry, depth + 1);
            right_expr = variable;
          }
        }
        // object instance
        else if(mthd_call_entry->GetType()->GetType() == CLASS_TYPE) {
          const std::wstring& entry_name = mthd_call_entry->GetName();
          const size_t start = entry_name.rfind(':');
          if(start != std::wstring::npos) {
            const std::wstring& var_name = entry_name.substr(start + 1);
            const std::wstring ident = L"Get";

            ExpressionList* params = TreeFactory::Instance()->MakeExpressionList();
            params->AddExpression(static_cast<CalculatedExpression*>(for_stmt->GetExpression())->GetLeft());
            MethodCall* right_mthd_call = TreeFactory::Instance()->MakeMethodCall(for_stmt->GetFileName(), for_stmt->GetLineNumber(),
                                                                                  for_stmt->GetLinePosition(), for_stmt->GetEndLineNumber(),
                                                                                  for_stmt->GetEndLinePosition(), -1, -1, var_name, ident, params);

            // bind new method call
            AnalyzeMethodCall(right_mthd_call, depth);
            right_expr = right_mthd_call;
          }
        }
      }

      // update bound assignment
      if(right_expr && right_expr->GetExpressionType() == VAR_EXPR) {
        // note: special case for 'each' loop
        Variable* right_var = static_cast<Variable*>(right_expr);
        const std::wstring right_var_name = right_var->GetName();
        if(!right_var_name.empty() && right_var_name.front() == L'#' && EndsWith(right_var_name, L"_size")) {
          right_var->SetInternalVariable(true);
        }
      }

      if(right_expr) {
        Assignment* assignment = for_stmt->GetBoundAssignment();
        assignment->SetExpression(right_expr);
        statements->PrependStatement(assignment);
      }
      else {
        ProcessError(for_stmt, L"Invalid class type or assignment");
      }
    }
    else {
      ProcessError(for_stmt, L"Expected class or array type");
    }
  }
  AnalyzeStatements(statements, depth + 1);
  in_loop--;

  current_table->PreviousScope();
}

/****************************
 * Analyzes a 'do/while' statement
 ****************************/
void ContextAnalyzer::AnalyzeDoWhile(DoWhile* do_while_stmt, const int depth)
{
#ifdef _DEBUG
  Debug(L"do/while", do_while_stmt->GetLineNumber(), depth);
#endif

  // 'do/while' statements
  current_table->NewScope();
  in_loop++;
  std::vector<Statement*> statements = do_while_stmt->GetStatements()->GetStatements();
  for(size_t i = 0; i < statements.size(); ++i) {
    AnalyzeStatement(statements[i], depth + 2);
  }
  in_loop--;

  // expression
  Expression* expression = do_while_stmt->GetExpression();
  if(expression) {
    AnalyzeExpression(expression, depth + 1);
    expression = UnboxCondition(expression, depth);
    do_while_stmt->SetExpression(expression);
    if(!IsBooleanExpression(expression)) {
      ProcessError(expression, L"Expected Bool expression");
    }
  }
  current_table->PreviousScope();
}

/****************************
 * Analyzes a 'while' statement
 ****************************/
void ContextAnalyzer::AnalyzeWhile(While* while_stmt, const int depth)
{
#ifdef _DEBUG
  Debug(L"while", while_stmt->GetLineNumber(), depth);
#endif

  // expression
  Expression* expression = while_stmt->GetExpression();
  if(expression) {
    AnalyzeExpression(expression, depth + 1);
    expression = UnboxCondition(expression, depth);
    while_stmt->SetExpression(expression);
    if(!IsBooleanExpression(expression)) {
      ProcessError(expression, L"Expected Bool expression");
    }
  }

  // 'while' statements
  in_loop++;
  AnalyzeStatements(while_stmt->GetStatements(), depth + 1);
  in_loop--;
}

/****************************
 * Analyzes a return statement
 ****************************/
void ContextAnalyzer::AnalyzeReturn(Return* rtrn, const int depth)
{
#ifdef _DEBUG
  Debug(L"return", rtrn->GetLineNumber(), depth);
#endif

  in_return = true;

  Type* mthd_type = current_method->GetReturn();
  Expression* expression = rtrn->GetExpression();
  // the block of a 'spawn' is a thread's body: there is nobody to return a value to
  if(expression && current_method->IsSpawnBody()) {
    AnalyzeExpression(expression, depth + 1);
    ProcessError(rtrn, L"A 'spawn' block does not return a value\n\tUse 'return;' to end the thread, and hand a result back through an object the block shares");
    in_return = false;
    return;
  }
  if(expression) {
    // auto-wrap a bare lambda when the return type is FuncRef<R>
    TypeMapLiteral(expression, mthd_type);
    Expression* wrapped = WrapBareLambdaInFuncRef(expression, mthd_type, depth);
    if(wrapped == expression) {
      wrapped = WrapMethodReferenceInFuncRef(expression, mthd_type, depth);
    }
    if(wrapped == expression) {
      wrapped = WrapCollectionLiteral(expression, mthd_type, depth);
    }
    if(wrapped != expression) {
      rtrn->SetExpression(wrapped);
      expression = wrapped;
    }
    // 'return Vector->New();' takes its type arguments from the method's return type
    ExpectNewType(expression, mthd_type, false);
    AnalyzeExpression(expression, depth + 1);
    expected_new_call = nullptr;
    expected_new_type = nullptr;
    // Handle string concatenation: replace ADD_EXPR with STR_CONCAT_EXPR
    if(expression->GetPreviousExpression() && expression->GetPreviousExpression()->GetExpressionType() == STR_CONCAT_EXPR) {
      expression = expression->GetPreviousExpression();
      rtrn->SetExpression(expression);
    }
    while(expression->GetMethodCall()) {
      AnalyzeExpressionMethodCall(expression, depth + 1);
      expression = expression->GetMethodCall();
    }

    bool is_nil_lambda_expr = false;
    if(expression->GetExpressionType() == METHOD_CALL_EXPR && expression->GetEvalType() &&
       expression->GetEvalType()->GetType() == NIL_TYPE) {
      if(capture_lambda) {
        is_nil_lambda_expr = true;
      }
      else {
        ProcessError(expression, L"Invalid operation with 'Nil' value");
      }
    }

    MethodCall* boxed_call = BoxUnboxingReturn(mthd_type, expression, depth);
    if(boxed_call) {
      AnalyzeExpression(boxed_call, depth + 1);
      rtrn->SetExpression(boxed_call);
      expression = boxed_call;
    }

    if(is_nil_lambda_expr && expression->GetExpressionType() == METHOD_CALL_EXPR) {
      MethodCall* mthd_call = static_cast<MethodCall*>(expression);
      if(mthd_call->GetMethod()) {
        if(mthd_call->GetMethod()->GetReturn()->GetType() == NIL_TYPE && mthd_type->GetType() != NIL_TYPE) {
          ProcessError(rtrn, L"Method call returns no value, value expected");
        }
      }
      else if(mthd_call->GetLibraryMethod()) {
        if(mthd_call->GetLibraryMethod()->GetReturn()->GetType() == NIL_TYPE && mthd_type->GetType() != NIL_TYPE) {
          ProcessError(rtrn, L"Method call returns no value, value expected");
        }
      }
    }
    else {
      cast_kind = 2;
      cast_subject = L"Method '" + current_method->GetUserName() + L"'";
      CheckTypeParameters(mthd_type, expression, depth + 1);
      Expression* box_expression = AnalyzeRightCast(mthd_type, expression, (IsScalar(expression) && mthd_type->GetDimension() == 0), depth + 1);
      cast_kind = 0;
      if(box_expression) {
        AnalyzeExpression(box_expression, depth + 1);
        rtrn->SetExpression(box_expression);
        expression = box_expression;
      }
    }

    ValidateConcrete(expression->GetEvalType(), mthd_type, expression, depth);

    if(mthd_type->GetType() == CLASS_TYPE && !ResolveClassEnumType(mthd_type)) {
       ProcessError(rtrn, L"Undefined class or enum: '" + FormatTypeString(mthd_type->GetName()) + L"'\n\tIf generic ensure concrete types are properly defined.");
    }
  }
  else if(mthd_type->GetType() != NIL_TYPE && current_method->GetMethodType() != NEW_PUBLIC_METHOD && current_method->GetMethodType() != NEW_PRIVATE_METHOD) {
    ProcessError(rtrn, L"Invalid return statement");
  }

  in_return = false;
}

void ContextAnalyzer::ValidateConcrete(Type* cls_type, Type* concrete_type, ParseNode* node, const int depth, Class* scope)
{
  if(!cls_type || !concrete_type) {
    return;
  }

  const std::wstring concrete_type_name = concrete_type->GetName();
  Class* concrete_klass = nullptr; LibraryClass* concrete_lib_klass = nullptr;
  if(!GetProgramOrLibraryClass(concrete_type, concrete_klass, concrete_lib_klass)) {
    concrete_klass = (scope ? scope : current_class)->GetGenericClass(concrete_type_name);
  }

  if(concrete_klass || concrete_lib_klass) {
    const bool is_concrete_inf = ((concrete_klass && concrete_klass->IsInterface()) ||
      (concrete_lib_klass && concrete_lib_klass->IsInterface())) ? true : false;

    if(!is_concrete_inf) {
      const std::wstring cls_type_name = cls_type->GetName();
      Class* dclr_klass = nullptr; LibraryClass* dclr_lib_klass = nullptr;
      if(!GetProgramOrLibraryClass(cls_type, dclr_klass, dclr_lib_klass)) {
        dclr_klass = (scope ? scope : current_class)->GetGenericClass(cls_type_name);
      }

      if(dclr_klass && dclr_klass->HasGenerics()) {
        const std::vector<Type*> concrete_types = concrete_type->GetGenerics();
        if(concrete_types.empty()) {
          ProcessError(node, L"Generic to concrete size mismatch");
        }
        else {
          ValidateGenericConcreteMapping(concrete_types, dclr_klass, node, scope);
        }
      }
      else if(dclr_lib_klass && dclr_lib_klass->HasGenerics()) {
        const std::vector<Type*> concrete_types = concrete_type->GetGenerics();
        if(concrete_types.empty()) {
          ProcessError(node, L"Generic to concrete size mismatch");
        }
        else {
          ValidateGenericConcreteMapping(concrete_types, dclr_lib_klass, node, scope);
        }
      }
    }
  }
}

/****************************
 * Analyzes a return statement
 ****************************/
void ContextAnalyzer::AnalyzeLeaving(Leaving* leaving_stmt, const int depth)
{
#ifdef _DEBUG
  Debug(L"leaving", leaving_stmt->GetLineNumber(), depth);
#endif

  const int level = current_table->GetDepth();
  if(level == 1) {
    AnalyzeStatements(leaving_stmt->GetStatements(), depth + 1);
    if(current_method->GetLeaving()) {
      ProcessError(leaving_stmt, L"Method or function may have only one 'leaving' block defined");
    }
    else {
      current_method->SetLeaving(leaving_stmt);
    }
  }
  else {
    ProcessError(leaving_stmt, L"Method or function 'leaving' block must be a top level statement");
  }
}

/****************************
 * Analyzes an assignment statement
 ****************************/
/****************************
 * Only `name := value` declares a variable. A field (`@name`) is declared
 * in its class, and the target of +=, -= and the like must already exist:
 * `@cuont += 1` used to declare a new local and compile (#1184). The entry
 * is still created afterwards so analysis carries on.
 ****************************/
void ContextAnalyzer::CheckImplicitDeclaration(Variable* variable, bool is_target)
{
  const std::wstring &name = variable->GetName();
  if(!name.empty() && name[0] == L'@') {
    ProcessError(variable, L"Undefined variable: '" + name + L"'"
                 L"\n\tFields are declared in the class; check the spelling.");
  }
  else if(in_operation_assignment) {
    ProcessError(variable, L"Undefined variable: '" + name + L"'"
                 L"\n\tA compound assignment needs an existing variable; declare it with ':=' first.");
  }
  // a name that is only read: 'y := zzz' reported "Invalid operation using
  // classes: Var and Var", and 'Foo(zzz)' an undefined Foo (#1184)
  else if(!is_target && !variable->IsInternalVariable() && !variable->IsAlt() && !name.empty() && name[0] != L'#') {
    ProcessError(variable, L"Undefined variable: '" + name + L"'"
                 L"\n\tCheck spelling, ensure the variable is declared in the current scope, or add a 'use' statement for external bundles.");
  }
}

void ContextAnalyzer::AnalyzeAssignment(Assignment* assignment, StatementType type, const int depth)
{
  const size_t errors_before = diagnostics.ErrorCount();
  AnalyzeAssignmentBody(assignment, type, depth);

  // A variable whose assignment failed has no type to speak of, and what the program
  // later does with it is not a new mistake.
  if(diagnostics.ErrorCount() > errors_before) {
    Variable* variable = assignment->GetVariable();
    if(variable && variable->GetEntry()) {
      poisoned_variables.insert(variable->GetEntry()->GetName());
    }
  }
}

/****************************
 * 'x += y' is 'x := x + y', and
 * takes the types the operator
 * takes: two numbers (an enum's
 * value and what an IntRef or
 * the like holds are numbers),
 * or, for '+=', a String and a
 * value that has a text. On any
 * other two it was made of the
 * words that hold them, and
 * 't += t' with an object 't'
 * compiled.
 ****************************/
bool ContextAnalyzer::CheckOperationAssignment(Assignment* assignment, Expression* expression, StatementType type, const int depth)
{
  Variable* variable = assignment->GetVariable();
  Type* left = variable->GetEvalType();
  Type* right = GetExpressionType(expression, depth + 1);
  if(!left || !right || left->GetType() == VAR_TYPE || right->GetType() == VAR_TYPE || left->GetType() == ALIAS_TYPE || right->GetType() == ALIAS_TYPE) {
    return true;
  }

  std::wstring op;
  switch(type) {
  case ADD_ASSIGN_STMT:
    op = L"+=";
    break;

  case SUB_ASSIGN_STMT:
    op = L"-=";
    break;

  case MUL_ASSIGN_STMT:
    op = L"*=";
    break;

  case DIV_ASSIGN_STMT:
    op = L"/=";
    break;

  default:
    return true;
  }

  bool valid = false;
  if(IsWholeArray(variable) || IsWholeArray(expression)) {
    ProcessError(assignment, L"Invalid array operation '" + op + L"'");
    return false;
  }
  else if(left->GetType() == CLASS_TYPE && (left->GetName() == L"System.String" || left->GetName() == L"String")) {
    // the other classes and operators are refused below, with the types
    valid = right->GetType() != NIL_TYPE && right->GetType() != FUNC_TYPE;
  }
  else {
    // what the value of a type is as a number: 0 none, 1 a whole number, 2 a Float
    auto number_kind = [this](Type* operand) {
      EntryType held = operand->GetType();
      if(held == CLASS_TYPE) {
        if(HasProgramOrLibraryEnum(operand->GetName())) {
          return 1;
        }
        if(!HolderPrimitive(operand, held)) {
          return 0;
        }
      }
      return held == FLOAT_TYPE ? 2 : (held == BYTE_TYPE || held == CHAR_TYPE || held == INT_TYPE ? 1 : 0);
    };
    const int left_kind = number_kind(left);
    const int right_kind = number_kind(right);
    // an enum's value is an Int, and a Float is not one
    const bool is_enum = left->GetType() == CLASS_TYPE && HasProgramOrLibraryEnum(left->GetName());
    valid = left_kind && right_kind && !(is_enum && right_kind == 2);
  }

  if(!valid) {
    Type* left_value = TypeFactory::Instance()->MakeType(left);
    left_value->SetDimension(0);
    Type* right_value = TypeFactory::Instance()->MakeType(right);
    right_value->SetDimension(0);
    ProcessError(assignment, L"Invalid operation '" + op + L"' between types: " + DescribeType(left_value) + L" and " + DescribeType(right_value));
  }

  return valid;
}

void ContextAnalyzer::AnalyzeAssignmentBody(Assignment* assignment, StatementType type, const int depth)
{
#ifdef _DEBUG
  Debug(L"assignment", assignment->GetLineNumber(), depth);
#endif

  in_assignment = true;

  Variable* variable = assignment->GetVariable();
  if(variable) {
    in_operation_assignment = type != ASSIGN_STMT;
    in_assignment_target = type == ASSIGN_STMT;
    AnalyzeVariable(variable, depth + 1);
    in_assignment_target = false;
    in_operation_assignment = false;
    if(current_class && current_class->IsReadonlyRecord() && current_method &&
       current_method->GetMethodType() != NEW_PUBLIC_METHOD && current_method->GetMethodType() != NEW_PRIVATE_METHOD &&
       variable->GetName().size() > 0 && variable->GetName()[0] == L'@') {
      ProcessError(variable, L"Cannot assign to readonly record field outside constructor");
    }
  }

  // get last expression for assignment
  Expression* expression = assignment->GetExpression();
  if(expression) {
    // auto-wrap a bare lambda when the assignment target is FuncRef<R>
    if(variable && variable->GetEvalType()) {
      TypeMapLiteral(expression, variable->GetEvalType());
      Expression* wrapped = WrapBareLambdaInFuncRef(expression, variable->GetEvalType(), depth);
      if(wrapped == expression) {
        wrapped = WrapMethodReferenceInFuncRef(expression, variable->GetEvalType(), depth);
      }
      if(wrapped == expression) {
        wrapped = WrapCollectionLiteral(expression, variable->GetEvalType(), depth);
      }
      if(wrapped != expression) {
        assignment->SetExpression(wrapped);
        expression = wrapped;
      }
    }
    // 'v : Vector<Foo> := Vector->New();' takes its type arguments from 'v'
    if(type == ASSIGN_STMT && variable && variable->GetEntry()) {
      ExpectNewType(expression, variable->GetEntry()->GetType(), variable->GetIndices() != nullptr);
    }
    AnalyzeExpression(expression, depth + 1);
    expected_new_call = nullptr;
    expected_new_type = nullptr;
    if(expression->GetPreviousExpression() && expression->GetPreviousExpression()->GetExpressionType() == STR_CONCAT_EXPR) {
      expression = expression->GetPreviousExpression();
      assignment->SetExpression(expression);
    }

    if(expression->GetExpressionType() == LAMBDA_EXPR) {
      expression = static_cast<Lambda*>(expression)->GetMethodCall();
      if(!expression) {
        in_assignment = false;
        return;
      }
    }

    while(expression->GetMethodCall()) {
      AnalyzeExpressionMethodCall(expression, depth + 1);
      expression = expression->GetMethodCall();
    }

    // if uninitialized variable, bind and update entry
    if(variable->GetEvalType() && variable->GetEvalType()->GetType() == VAR_TYPE) {
      if(variable->GetIndices()) {
        ProcessError(expression, L"Invalid operation using Var type");
      }

      SymbolEntry* entry = variable->GetEntry();
      if(entry) {
        if(expression->GetCastType()) {
          Type* to_type = expression->GetCastType();
          AnalyzeVariableCast(to_type, expression);
          variable->SetTypes(to_type);
          entry->SetType(to_type);
        }
        else {
          Type* to_type = expression->GetEvalType();
          AnalyzeVariableCast(to_type, expression);
          variable->SetTypes(to_type);
          entry->SetType(to_type);
        }
        // set variable to scalar type if we're dereferencing an array variable
        if(expression->GetExpressionType() == VAR_EXPR) {
          Variable* expr_variable = static_cast<Variable*>(expression);
          // a jagged array's row is an array (#1246)
          if(entry->GetType() && expr_variable->GetIndices() && !expr_variable->IsRowValue()) {
            variable->GetBaseType()->SetDimension(0);
            variable->GetEvalType()->SetDimension(0);
            entry->GetType()->SetDimension(0);
          }
        }
        // ... or a call's result: 'x := f->GetCells()[1]' declared x an Int[]
        // holding the element, and the first use of x dereferenced it (#1184)
        else if(expression->GetExpressionType() == METHOD_CALL_EXPR &&
                static_cast<MethodCall*>(expression)->GetCallIndices() && entry->GetType()) {
          Type* scalar_type = TypeFactory::Instance()->MakeType(entry->GetType());
          scalar_type->SetDimension(0);
          variable->SetTypes(scalar_type);
          entry->SetType(scalar_type);
        }
      }
    }
    // handle enum reference, update entry
    else if(variable->GetEvalType() && variable->GetEvalType()->GetType() == CLASS_TYPE &&
            expression->GetExpressionType() == METHOD_CALL_EXPR && static_cast<MethodCall*>(expression)->GetEnumItem()) {
      SymbolEntry* to_entry = variable->GetEntry();
      if(to_entry) {
        Type* to_type = to_entry->GetType();
        Expression* box_expression = BoxExpression(to_type, expression, depth);
        if(box_expression) {
          expression = box_expression;
          assignment->SetExpression(box_expression);
        }
        else {
          Type* from_type = expression->GetEvalType();
          AnalyzeClassCast(to_type, from_type, expression, false, depth);
          // storing an item into an element ('a[i] := Color->Blue') must not retype
          // the array entry as the scalar enum: the GC declarations would then mark
          // the array slot INT_PARM (never traced) and free the live array
          if(!variable->GetIndices()) {
            variable->SetTypes(from_type);
            to_entry->SetType(from_type);
          }
        }
      }
    }

    // Diagnostic for the rare generic-mismatch miss (intermittent CI failure in
    // bad_generic_arg_mismatch). Enabled only when OBJECK_DIAG_GENERICS is set, so
    // it adds no overhead and changes no behavior by default. When a generic-typed
    // variable is assigned, it records whether the expression's eval type carries
    // generics (-> name-compared, mismatch caught at :5235) or not (-> only the
    // arg COUNT is checked at the else-if below, where a name mismatch slips through).
    {
      static const bool diag_generics = []{
#ifdef _WIN32
        size_t len = 0; char buf[8];
        return getenv_s(&len, buf, sizeof(buf), "OBJECK_DIAG_GENERICS") == 0 && len > 0;
#else
        return std::getenv("OBJECK_DIAG_GENERICS") != nullptr;
#endif
      }();
      if(diag_generics && variable->GetEvalType() && variable->GetEvalType()->GetType() == CLASS_TYPE &&
         variable->GetEntry() && variable->GetEntry()->GetType() && variable->GetEntry()->GetType()->HasGenerics()) {
        Type* et = expression->GetEvalType();
        const bool is_mc = (expression->GetExpressionType() == METHOD_CALL_EXPR);
        std::wcerr << L"[generic-diag] " << variable->GetLineNumber() << L':' << variable->GetLinePosition()
                   << L" var=" << variable->GetEvalType()->GetName()
                   << L" varGenN=" << variable->GetEntry()->GetType()->GetGenerics().size()
                   << L" exprEval=" << (et ? et->GetName() : L"<null>")
                   << L" exprHasGen=" << ((et && et->HasGenerics()) ? L"Y" : L"N")
                   << L" exprGenN=" << (et ? et->GetGenerics().size() : (size_t)0)
                   << L" isMethodCall=" << (is_mc ? L"Y" : L"N")
                   << L" hasConcrete=" << ((is_mc && static_cast<MethodCall*>(expression)->HasConcreteTypes()) ? L"Y" : L"N")
                   << L" -> branch=" << ((et && et->HasGenerics()) ? L"name-check" : L"count-only")
                   << std::endl;
      }
    }

    // A variable of another class that takes no type arguments -- the plain
    // parent or an interface of a generic class, 's : Status := result' for a
    // 'Result<T> from Status' -- has nothing to compare the value's arguments
    // with; whether the classes fit is the cast check's, below. It was held to
    // the value's argument count: "Generic size mismatch".
    bool plain_other_class = false;
    if(expression->GetEvalType() && expression->GetEvalType()->GetType() == CLASS_TYPE && variable->GetEntry() &&
       variable->GetEntry()->GetType() && variable->GetEntry()->GetType()->GetType() == CLASS_TYPE &&
       !variable->GetEntry()->GetType()->HasGenerics()) {
      Type* declared_type = variable->GetEntry()->GetType();
      Type* value_type = expression->GetEvalType();
      plain_other_class = ResolveClassEnumType(declared_type) && ResolveClassEnumType(value_type) &&
        declared_type->GetName() != value_type->GetName();
    }

    // handle generics, update entry
    if(!plain_other_class && expression->GetEvalType() && expression->GetEvalType()->HasGenerics() && variable->GetEntry() && variable->GetEntry()->GetType()) {
      const std::vector<Type*> var_types = variable->GetEntry()->GetType()->GetGenerics();
      const std::vector <Type*> expr_types = expression->GetEvalType()->GetGenerics();

      if(var_types.size() == expr_types.size()) {
        for(size_t i = 0; i < var_types.size(); ++i) {
          // resolve variable type
          Type* var_type = var_types[i];
          ResolveClassEnumType(var_type);

          // resolve expression type
          Type* expr_type = expr_types[i];
          ResolveClassEnumType(expr_type);

          // match expression types
          // (one type parameter of the class being analyzed, read as its
          // bound on one side and by its name on the other, is one type:
          // '@s : Cell<T>' and 'Cell->New(v)<T>' in a 'W<T : Named>')
          const bool same_parameter = !TypeParameterName(var_type).empty() && TypeParameterName(var_type) == TypeParameterName(expr_type);
          if(var_type->GetName() != expr_type->GetName() && !same_parameter &&
             !VariantArgumentFits(variable->GetEntry()->GetType(), i, var_type, expr_type)) {
            ProcessError(variable, L"Generic type mismatch for class '" + variable->GetEvalType()->GetName() +
                         L"' between generic types: '" + FormatTypeString(var_type->GetName()) +
                         L"' and '" + FormatTypeString(expr_type->GetName()) + L"'");
          }
        }
      }
      else {
        ProcessError(variable, L"Generic size mismatch, ensure calling parameters and generic types match");
      }
    }
    else if(!plain_other_class && expression->GetExpressionType() == METHOD_CALL_EXPR && static_cast<MethodCall*>(expression)->HasConcreteTypes() &&
            !static_cast<MethodCall*>(expression)->IsWrittenResult()) {
      MethodCall* mthd_call = static_cast<MethodCall*>(expression);
      if(variable->GetEntry()->GetType()) {
        const std::vector<Type*> var_types = variable->GetEntry()->GetType()->GetGenerics();
        const std::vector<Type*> concrete_types = mthd_call->GetConcreteTypes();
        if(var_types.size() != concrete_types.size()) {
          ProcessError(variable, L"Generic size mismatch, ensure calling parameters and generic types match");
        }
        else {
          // Same invariant name check as the generics branch above. It is applied
          // here too so a mismatch is caught deterministically even when the
          // expression's eval type did not carry resolved generics: that path took
          // this count-only branch and skipped the comparison, intermittently
          // letting a bad assignment (e.g. Vector<IntRef> -> Vector<String>) slip
          // through. The concrete types come from the explicit '<...>' arguments,
          // so they are already resolved.
          for(size_t i = 0; i < var_types.size(); ++i) {
            Type* var_type = var_types[i];
            ResolveClassEnumType(var_type);

            Type* concrete_type = concrete_types[i];
            ResolveClassEnumType(concrete_type);

            const bool same_parameter = !TypeParameterName(var_type).empty() && TypeParameterName(var_type) == TypeParameterName(concrete_type);
            if(var_type->GetName() != concrete_type->GetName() && !same_parameter &&
               !VariantArgumentFits(variable->GetEntry()->GetType(), i, var_type, concrete_type)) {
              ProcessError(variable, L"Generic type mismatch for class '" + variable->GetEntry()->GetType()->GetName() +
                           L"' between generic types: '" + FormatTypeString(var_type->GetName()) +
                           L"' and '" + FormatTypeString(concrete_type->GetName()) + L"'");
            }
          }
        }
      }
    }

    if(type != ASSIGN_STMT && !CheckOperationAssignment(assignment, expression, type, depth)) {
      in_assignment = false;
      return;
    }

    Type* left_type = variable->GetEvalType();
    bool check_right_cast = true;
    if(left_type && left_type->GetType() == CLASS_TYPE) {
#ifndef _SYSTEM
      LibraryClass* left_class = SearchLibraryClasses(left_type->GetName(), program->GetLibUses(current_class->GetFileName()));
#else
      Class* left_class = SearchProgramClasses(left_type->GetName());
#endif
      if(left_class) {
        const std::wstring left_name = left_class->GetName();
        //
        // 'System.String' append operations
        //
        if(left_name == L"System.String") {
          Type* right_type = GetExpressionType(expression, depth + 1);
          if(right_type && right_type->GetType() == CLASS_TYPE) {
#ifndef _SYSTEM
            LibraryClass* right_class = SearchLibraryClasses(right_type->GetName(), program->GetLibUses(current_class->GetFileName()));
#else
            Class* right_class = SearchProgramClasses(right_type->GetName());
#endif
            if(right_class) {
              const std::wstring right = right_class->GetName();
              // rhs string append
              if(right == L"System.String") {
                switch(type) {
                case ADD_ASSIGN_STMT:
                  static_cast<OperationAssignment*>(assignment)->SetStringConcat(true);
                  check_right_cast = false;
                  if(left_type->GetDimension() != 0 || right_type->GetDimension() != 0) {
                    if(expression->GetExpressionType() == VAR_EXPR) {
                      Variable* rhs_var = static_cast<Variable*>(expression);
                      if(!rhs_var->GetIndices()) {
                        ProcessError(expression, L"Dimension size mismatch");
                      }
                      else if(!rhs_var->GetIndices()->GetExpressions().size()) {
                        ProcessError(expression, L"Dimension size mismatch");
                      }
                    }
                    else {
                      ProcessError(expression, L"Dimension size mismatch");
                    }
                  }
                  else {
                    static_cast<OperationAssignment*>(assignment)->SetStringConcat(true);
                    check_right_cast = false;
                  }
                  break;

                case SUB_ASSIGN_STMT:
                case MUL_ASSIGN_STMT:
                case DIV_ASSIGN_STMT:
                  ProcessError(assignment, L"Invalid operation using classes: 'System.String' and 'System.String'");
                  break;

                case ASSIGN_STMT:
                  break;

                default:
                  ProcessFatalError(assignment, L"Internal compiler error.");
                }
              }
              else {
                ProcessError(assignment, L"Invalid operation using classes: 'System.String' and '" + right + L"'");
              }
            }
            else {
              ProcessError(assignment, L"Invalid operation using classes: 'System.String' and '" + right_type->GetName() + L"'");
            }
          }
          // rhs 'Char', 'Byte', 'Int', 'Float' or 'Bool'
          else if(right_type && (right_type->GetType() == CHAR_TYPE || right_type->GetType() == BYTE_TYPE ||
                                 right_type->GetType() == INT_TYPE || right_type->GetType() == FLOAT_TYPE ||
                                 right_type->GetType() == BOOLEAN_TYPE)) {
            switch(type) {
            case ADD_ASSIGN_STMT:
              static_cast<OperationAssignment*>(assignment)->SetStringConcat(true);
              check_right_cast = false;
              break;

            case SUB_ASSIGN_STMT:
            case MUL_ASSIGN_STMT:
            case DIV_ASSIGN_STMT:
              if(right_type->GetType() == CHAR_TYPE) {
                ProcessError(assignment, L"Invalid operation using classes: 'System.String' and 'System.Char'");
              }
              else if(right_type->GetType() == BYTE_TYPE) {
                ProcessError(assignment, L"Invalid operation using classes: 'System.String' and 'System.Byte'");
              }
              else if(right_type->GetType() == INT_TYPE) {
                ProcessError(assignment, L"Invalid operation using classes: 'System.String' and 'System.Int'");
              }
              else if(right_type->GetType() == FLOAT_TYPE) {
                ProcessError(assignment, L"Invalid operation using classes: 'System.String' and 'System.Float'");
              }
              else {
                ProcessError(assignment, L"Invalid operation using classes: 'System.String' and 'System.Bool'");
              }
              break;

            case ASSIGN_STMT:
              break;

            default:
              ProcessFatalError(assignment, L"Internal compiler error.");
            }
          }
        }
        //
        // Unboxing for assignment operations
        //
        else if(IsHolderType(left_name)) {
          CalculatedExpression* calc_expression = nullptr;
          switch(type) {
          case ADD_ASSIGN_STMT:
            calc_expression = TreeFactory::Instance()->MakeCalculatedExpression(variable->GetFileName(),
                                                                                variable->GetLineNumber(),
                                                                                variable->GetLinePosition(),
                                                                                ADD_EXPR, variable, expression);
            break;

          case SUB_ASSIGN_STMT:
            calc_expression = TreeFactory::Instance()->MakeCalculatedExpression(variable->GetFileName(),
                                                                                variable->GetLineNumber(),
                                                                                variable->GetLinePosition(),
                                                                                SUB_EXPR, variable, expression);
            break;

          case MUL_ASSIGN_STMT:
            calc_expression = TreeFactory::Instance()->MakeCalculatedExpression(variable->GetFileName(),
                                                                                variable->GetLineNumber(),
                                                                                variable->GetLinePosition(),
                                                                                MUL_EXPR, variable, expression);
            break;

          case DIV_ASSIGN_STMT:
            calc_expression = TreeFactory::Instance()->MakeCalculatedExpression(variable->GetFileName(),
                                                                                variable->GetLineNumber(),
                                                                                variable->GetLinePosition(),
                                                                                DIV_EXPR, variable, expression);
            break;

          case ASSIGN_STMT:
            break;

          default:
            ProcessFatalError(assignment, L"Internal compiler error.");
          }

          if(calc_expression) {
            assignment->SetExpression(calc_expression);
            expression = calc_expression;
            static_cast<OperationAssignment*>(assignment)->SetStatementType(ASSIGN_STMT);
            AnalyzeCalculation(calc_expression, depth + 1);
          }
        }
      }
    }

    if(check_right_cast) {
      cast_kind = 1;
      cast_subject = variable->GetName();
      CheckTypeParameters(variable->GetEvalType(), expression, depth + 1);
      Expression* box_expression = AnalyzeRightCast(variable, expression, (IsScalar(variable) && IsScalar(expression)), depth + 1);
      cast_kind = 0;
      if(box_expression) {
        AnalyzeExpression(box_expression, depth + 1);
        assignment->SetExpression(box_expression);
      }
    }

    if(expression->GetExpressionType() == METHOD_CALL_EXPR) {
      MethodCall* method_call = static_cast<MethodCall*>(expression);
      // 'Nil' return check
      if(method_call->GetMethod() && method_call->GetMethod()->GetReturn()->GetType() == NIL_TYPE &&
         !method_call->IsFunctionDefinition()) {
        ProcessError(expression, L"Invalid assignment method '" + method_call->GetMethod()->GetName() + L"(..)' does not return a value");
      }
      else if(method_call->GetEvalType() && method_call->GetEvalType()->GetType() == NIL_TYPE) {
        ProcessError(expression, L"Invalid assignment, call does not return a value");
      }
    }
  }

  in_assignment = false;
}

/****************************
 * Analyzes a logical or mathematical
 * operation.
 ****************************/
void ContextAnalyzer::AnalyzeCalculation(CalculatedExpression* expression, const int depth)
{
  Expression* left = expression->GetLeft();
  Expression* right = expression->GetRight();

#ifdef _DIAG_LIB
  // an editor hint only (the compiler's output is unchanged): '&' and '|' share one precedence and
  // group from the right, so `a & b | c` means `a & (b | c)`, the opposite of C and Java
  if(expression->HasMixedLogic()) {
    diagnostics.Warning(expression->GetFileName(), expression->GetMixedLogicLine(), expression->GetMixedLogicPosition(),
                        L"'&' and '|' have the same precedence and group from the right; add parentheses to show the grouping");
  }
#endif

  if(left && right) {
    // Each operand is analyzed once, here: AnalyzeExpression dispatches a
    // calculated operand back into AnalyzeCalculation. This used to recurse
    // into a calculated operand directly first and then analyze it again
    // through AnalyzeExpression, so every level of a nested expression was
    // analyzed twice and a left-nested chain took time exponential in its
    // length: twenty terms compiled in three seconds, twenty-four in over a
    // minute, and a thirty-term sum never finished (nine gigabytes and
    // counting).
    //
    // The first operand of a run of '+' was analyzed to learn that the run is no concatenation (see
    // AnalyzeStringConcat). Analyzed again here, it made 'a + b - c + d ...' take time that doubled at
    // every '+' after a '-': sixty terms did not finish.
    if(probed_operand == left) {
      probed_operand = nullptr;
    }
    else {
      AnalyzeExpression(left, depth + 1);
    }
    AnalyzeExpression(right, depth + 1);

    AnalyzeCalculationOperands(expression, depth);
  }
}

/****************************
 * The checks and conversions of an
 * operation whose operands have been
 * analyzed. It is a function of its own,
 * and must stay one: a chain of additions
 * is a call of AnalyzeCalculation in
 * another for each '+', so the names and
 * messages that only this part has would
 * be on the stack once for each. With them
 * there 1,500 additions ended obc on Windows
 * (a stack of 1 MB), where MAX_CHAIN_OPERATORS
 * allows 2,000.
 ****************************/
PARSER_NO_INLINE void ContextAnalyzer::AnalyzeCalculationOperands(CalculatedExpression* expression, const int depth)
{
  Type* cls_type = nullptr;
  Expression* left = expression->GetLeft();
  Expression* right = expression->GetRight();

  // An operand that is a concatenation with a call chain, `("a" + t)->Size() * 2`:
  // the chain was resolved on the concatenation node, so that node is the operand
  // (as for a return value, an assignment and a call argument).
  // One without a chain is too: 'name = (a + b)' has no other node with a type,
  // and obc crashed on it.
  if(left->GetPreviousExpression() && left->GetPreviousExpression()->GetExpressionType() == STR_CONCAT_EXPR) {
    left = left->GetPreviousExpression();
    expression->SetLeft(left);
  }
  if(right->GetPreviousExpression() && right->GetPreviousExpression()->GetExpressionType() == STR_CONCAT_EXPR) {
    right = right->GetPreviousExpression();
    expression->SetRight(right);
  }

  // check operations
  const size_t errors_before = diagnostics.ErrorCount();
  AnalyzeCalculationCast(expression, depth);

  // a holder variable that was unboxed is now the call that reads its value
  left = expression->GetLeft();
  right = expression->GetRight();

  // check for valid operation cast; an operand whose cast is followed by a call
  // chain, `x->As(Kid)->Only() <> "only"`, casts the receiver, which AnalyzeCast
  // already checked: its eval type is the chain's end, not the cast's source
  if(left->GetCastType() && left->GetEvalType() && !left->GetMethodCall()) {
    AnalyzeRightCast(left->GetCastType(), left->GetEvalType(), left, IsScalar(left), depth);
  }

  // check for valid operation cast
  if(right->GetCastType() && right->GetEvalType() && !right->GetMethodCall()) {
    AnalyzeRightCast(right->GetCastType(), right->GetEvalType(), right, IsScalar(right), depth);
  }

  switch(expression->GetExpressionType()) {
  case AND_EXPR:
  case OR_EXPR:
    if(!IsBooleanExpression(left) || !IsBooleanExpression(right)) {
      ProcessError(expression, L"Invalid mathematical operation");
    }
    break;

  case EQL_EXPR:
  case NEQL_EXPR:
    if(IsBooleanExpression(left) && !IsBooleanExpression(right)) {
      ProcessError(expression, L"Invalid mathematical operation");
    }
    else if(!IsBooleanExpression(left) && IsBooleanExpression(right)) {
      ProcessError(expression, L"Invalid mathematical operation");
    }
    expression->SetEvalType(TypeFactory::Instance()->MakeType(BOOLEAN_TYPE), true);
    break;

  case LES_EXPR:
  case GTR_EXPR:
  case LES_EQL_EXPR:
  case GTR_EQL_EXPR:
    if(IsBooleanExpression(left) || IsBooleanExpression(right)) {
      ProcessError(expression, L"Invalid mathematical operation");
    }
    // (two enum values converted to numbers are numbers: 'm1->As(Int) < m2->As(Int)')
    else if(IsEnumExpression(left) && IsEnumExpression(right) && !(IsNumberConversion(left) && IsNumberConversion(right))) {
      ProcessError(expression, L"Invalid mathematical operation");
    }
    else if((left->GetEvalType() && left->GetEvalType()->GetType() == NIL_TYPE) || (right->GetEvalType() && right->GetEvalType()->GetType() == NIL_TYPE)) {
      ProcessError(expression, L"Invalid mathematical operation");
    }
    expression->SetEvalType(TypeFactory::Instance()->MakeType(BOOLEAN_TYPE), true);
    break;

  case MOD_EXPR: {
    if(IsBooleanExpression(left) || IsBooleanExpression(right)) {
      ProcessError(expression, L"Invalid mathematical operation");
    }
    else if(((cls_type = GetExpressionType(left, depth + 1)) && cls_type->GetType() == CLASS_TYPE) || ((cls_type = GetExpressionType(right, depth + 1)) && cls_type->GetType() == CLASS_TYPE)) {
      const std::wstring cls_name = cls_type->GetName();
      if(cls_name != L"System.ByteRef" && cls_name != L"System.CharRef" && cls_name != L"System.IntRef") {
        ProcessError(expression, L"Invalid mathematical operation");
      }
    }

    Type* expr_type = GetExpressionType(left, depth + 1);
    if(expr_type && expr_type->GetType() == FLOAT_TYPE && left->GetEvalType()) {
      if(left->GetCastType()) {
        switch(left->GetCastType()->GetType()) {
        case BYTE_TYPE:
        case INT_TYPE:
        case CHAR_TYPE:
          break;
        default:
          ProcessError(expression, L"Expected Byte, Char, Int or Enum class type\n\tConsider 'Float->Mod(..)' for floating point values");
          break;
        }
      }
      else {
        ProcessError(expression, L"Expected Byte, Char, Int Enum class type\n\tConsider 'Float->Mod(..)' for floating point values");
      }
    }

    expr_type = GetExpressionType(right, depth + 1);
    if(expr_type && expr_type->GetType() == FLOAT_TYPE && right->GetEvalType()) {
      if(right->GetCastType()) {
        switch(right->GetCastType()->GetType()) {
        case BYTE_TYPE:
        case INT_TYPE:
        case CHAR_TYPE:
          break;
        default:
          ProcessError(expression, L"Expected Byte, Char, Int Enum class type");
          break;
        }
      }
      else {
        ProcessError(expression, L"Expected Byte, Char, Int Enum class type");
      }
    }
  }
    break;

  case ADD_EXPR:
  case SUB_EXPR:
  case MUL_EXPR:
  case DIV_EXPR:
    if(IsBooleanExpression(left) || IsBooleanExpression(right)) {
      ProcessError(expression, L"Invalid mathematical operation");
    }
    break;

  // The bitwise operators and the shifts take whole numbers, as '%' does. A
  // Float operand was accepted here and the program refused when it was
  // loaded ("Invalid bytecode: .. a float used as an integer or a
  // reference"): `(m or 0) = 5.0` with a Float 'm' compiled.
  case SHL_EXPR:
  case SHR_EXPR:
  case BIT_AND_EXPR:
  case BIT_OR_EXPR:
  case BIT_XOR_EXPR: {
    if(IsBooleanExpression(left) || IsBooleanExpression(right)) {
      ProcessError(expression, L"Invalid mathematical operation");
      break;
    }

    Expression* operands[2] = { left, right };
    for(int i = 0; i < 2; ++i) {
      Expression* operand = operands[i];
      Type* expr_type = GetExpressionType(operand, depth + 1);
      if(!expr_type || expr_type->GetType() != FLOAT_TYPE || !operand->GetEvalType()) {
        continue;
      }

      bool is_whole = false;
      if(operand->GetCastType()) {
        switch(operand->GetCastType()->GetType()) {
        case BYTE_TYPE:
        case INT_TYPE:
        case CHAR_TYPE:
          is_whole = true;
          break;

        default:
          break;
        }
      }
      if(!is_whole) {
        ProcessError(expression, L"Expected Byte, Char, Int or Enum class type\n\tA bitwise operator ('and', 'or', 'xor', '<<', '>>') takes whole numbers: convert a Float with '->As(Int)'");
        break;
      }
    }
  }
    break;

  default:
    break;
  }

  // An operation that was given no type is of types no operator is defined for, such as 'name - Nil'.
  // Nothing said so, and the emitter read the missing type.
  if(!expression->GetEvalType() && diagnostics.ErrorCount() == errors_before &&
     expression->GetExpressionType() != AND_EXPR && expression->GetExpressionType() != OR_EXPR) {
    Type* left_type = GetExpressionType(left, depth + 1);
    Type* right_type = GetExpressionType(right, depth + 1);
    // an operand of no type had its own error
    if((left_type && right_type) || !diagnostics.ErrorCount()) {
      ProcessError(expression, L"Invalid operation '" + ExpressionTypeToOperator(expression->GetExpressionType()) + L"' between types: " +
                   (left_type ? DescribeType(left_type) : L"Var") + L" and " + (right_type ? DescribeType(right_type) : L"Var"));
    }
  }
}

/****************************
 * Preforms type conversions
 * operational expressions.  This
 * method uses execution simulation.
 ****************************/
void ContextAnalyzer::AnalyzeCalculationCast(CalculatedExpression* expression, const int depth)
{
  Expression* left_expr = expression->GetLeft();
  Expression* right_expr = expression->GetRight();

  // A conversion (an Int made a Float for 'n * 2.5') belongs to the value, and
  // the value of an operand that is a call chain is what its LAST call returns.
  // The emitter converts after the call that carries the cast, by that call's
  // return type; on the first call of 'a->B()->Count() * 2.5' it was set on a
  // call that returns an object, nothing was converted and the Int's bits were
  // multiplied as a Float.
  Expression* left_value = left_expr;
  while(left_value && left_value->GetMethodCall()) {
    left_value = left_value->GetMethodCall();
  }
  Expression* right_value = right_expr;
  while(right_value && right_value->GetMethodCall()) {
    right_value = right_value->GetMethodCall();
  }

  Type* left = GetExpressionType(left_expr, depth + 1);
  Type* right = GetExpressionType(right_expr, depth + 1);

  if(!left || !right) {
    return;
  }

  const std::wstring op = ExpressionTypeToOperator(expression->GetExpressionType());

  if(!IsScalar(left_expr) || !IsScalar(right_expr)) {
    // arrays are compared, by reference; no other operator takes one
    if(expression->GetExpressionType() != EQL_EXPR && expression->GetExpressionType() != NEQL_EXPR &&
       expression->GetExpressionType() != AND_EXPR && expression->GetExpressionType() != OR_EXPR) {
      ProcessError(left_expr, L"Invalid array operation '" + op + L"'");
    }
    // check for valid equal and not-equal checks, consider Nil and array based equal and not-equal checks
    else if(!(right->GetType() == NIL_TYPE && (expression->GetExpressionType() == EQL_EXPR || expression->GetExpressionType() == NEQL_EXPR)) && left->GetDimension() != right->GetDimension()) {
      ProcessError(left_expr, L"Invalid array operation '" + op + L"'");
    }
  }
  else {
    const std::wstring left_name = ShortTypeName(left);

    switch(left->GetType()) {
    case VAR_TYPE: {
      // An operand still typed Var here never got a concrete type. Inside a
      // method an unknown identifier is silently turned into a new
      // type-inferred entry -- that is how `x := 1` declares one -- so using a
      // name that was never declared arrives here rather than being reported
      // where it was read. Name it, with the guidance the class-level check
      // already gives, instead of printing the internal placeholder type.
      const std::wstring var_name = NamedVariable(left_expr);
      if(!var_name.empty()) {
        ProcessError(left_expr, L"Undefined variable: '" + var_name + L"'"
                     L"\n\tCheck spelling, ensure the variable is declared in the current scope, or add a 'use' statement for external bundles.");
        break;
      }

      // VAR
      switch(right->GetType()) {
      case FUNC_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Var and Function");
        break;

      case VAR_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Var and Var");
        break;

      case ALIAS_TYPE:
        break;

      case NIL_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Var and Nil");
        break;

      case BYTE_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Var and Byte");
        break;

      case CHAR_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Var and Char");
        break;

      case INT_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Var and Int");
        break;

      case FLOAT_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Var and Float");
        break;

      case CLASS_TYPE:
        if(HasProgramOrLibraryEnum(right->GetName())) {
          ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Var and Enum");
        }
        break;

      case BOOLEAN_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Var and Bool");
        break;
      }
    }
      break;

    case ALIAS_TYPE:
      break;

    case NIL_TYPE:
      // NIL
      switch(right->GetType()) {
      case FUNC_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Nil and Function");
        break;

      case VAR_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Nil and Var");
        break;

      case ALIAS_TYPE:
        break;

      case NIL_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Nil and Nil");
        break;

      case BYTE_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Nil and Byte");
        break;

      case CHAR_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Nil and Char");
        break;

      case INT_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Nil and Int");
        break;

      case FLOAT_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Nil and Float");
        break;

      case CLASS_TYPE:
        break;

      case BOOLEAN_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Nil and Bool");
        break;
      }
      break;

    case BYTE_TYPE:
      // BYTE
      switch(right->GetType()) {
      case FUNC_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Byte and Function");
        break;

      case VAR_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Byte and Var");
        break;

      case ALIAS_TYPE:
        break;

      case NIL_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Byte and Nil");
        break;

      case CHAR_TYPE:
      case INT_TYPE:
      case BYTE_TYPE:
        expression->SetEvalType(left, true);
        break;

      case FLOAT_TYPE:
        left_value->SetCastType(right, true);
        expression->SetEvalType(right, true);
        break;

      case CLASS_TYPE:
        if(HasProgramOrLibraryEnum(right->GetName())) {
          right_value->SetCastType(left, true);
          expression->SetEvalType(left, true);
        }
        else if(!UnboxingCalculation(right, right_expr, expression, false, depth)) {
          ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Byte and " +
                       FormatTypeString(right->GetName()));
        }
        break;

      case BOOLEAN_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Byte and Bool");
        break;
      }
      break;

    case CHAR_TYPE:
      // CHAR
      switch(right->GetType()) {
      case FUNC_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Char and Function");
        break;

      case VAR_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Char and Var");
        break;

      case ALIAS_TYPE:
        break;

      case NIL_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Char and Nil");
        break;

      case INT_TYPE:
      case CHAR_TYPE:
      case BYTE_TYPE:
        expression->SetEvalType(left, true);
        break;

      case FLOAT_TYPE:
        left_value->SetCastType(right, true);
        expression->SetEvalType(right, true);
        break;

      case CLASS_TYPE:
        if(HasProgramOrLibraryEnum(right->GetName())) {
          right_value->SetCastType(left, true);
          expression->SetEvalType(left, true);
        }
        else if(!UnboxingCalculation(right, right_expr, expression, false, depth)) {
          ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Char and " +
                       FormatTypeString(right->GetName()));
        }
        break;

      case BOOLEAN_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Char and Bool");
        break;
      }
      break;

    case INT_TYPE:
      // INT
      switch(right->GetType()) {
      case FUNC_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Int and Function");
        break;

      case VAR_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Int and Var");
        break;

      case ALIAS_TYPE:
        break;

      case NIL_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Int and Nil");
        break;

      case BYTE_TYPE:
      case CHAR_TYPE:
      case INT_TYPE:
        expression->SetEvalType(left, true);
        break;

      case FLOAT_TYPE:
        left_value->SetCastType(right, true);
        expression->SetEvalType(right, true);
        break;

      case CLASS_TYPE:
        if(HasProgramOrLibraryEnum(right->GetName())) {
          right_value->SetCastType(left, true);
          expression->SetEvalType(left, true);
        }
        else if(!UnboxingCalculation(right, right_expr, expression, false, depth)) {
          ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Int and " +
                       FormatTypeString(right->GetName()));
        }
        break;

      case BOOLEAN_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Int and Bool");
        break;
      }
      break;

    case FLOAT_TYPE:
      // FLOAT
      switch(right->GetType()) {
      case FUNC_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Float and Function");
        break;

      case VAR_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Float and Var");
        break;

      case ALIAS_TYPE:
        break;

      case NIL_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Float and Nil");
        break;

      case FLOAT_TYPE:
        expression->SetEvalType(left, true);
        break;

      case BYTE_TYPE:
      case CHAR_TYPE:
      case INT_TYPE:
        right_value->SetCastType(left, true);
        expression->SetEvalType(left, true);
        break;

      case CLASS_TYPE:
        if(HasProgramOrLibraryEnum(right->GetName())) {
          right_value->SetCastType(left, true);
          expression->SetEvalType(left, true);
        }
        else if(UnboxingCalculation(right, right_expr, expression, false, depth)) {
          expression->SetEvalType(left, true);
        }
        else {
          ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Float and " +
                       FormatTypeString(right->GetName()));
        }
        break;

      case BOOLEAN_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Float and Bool");
        break;
      }
      break;

    case CLASS_TYPE:
      // CLASS
      switch(right->GetType()) {
      case FUNC_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: " +
                     FormatTypeString(left->GetName()) +
                     L" and Function");
        break;

      case VAR_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: " +
                     FormatTypeString(left->GetName()) +
                     L" and Var");
        break;

      case ALIAS_TYPE:
      case NIL_TYPE:
        break;

      case BYTE_TYPE:
        if(HasProgramOrLibraryEnum(left->GetName())) {
          left_value->SetCastType(right, true);
          expression->SetEvalType(right, true);
        }
        else if(!UnboxingCalculation(left, left_expr, expression, true, depth)) {
          ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: " +
                       FormatTypeString(left->GetName()) + L" and Byte");
        }
        break;

      case CHAR_TYPE:
        if(HasProgramOrLibraryEnum(left->GetName())) {
          left_value->SetCastType(right, true);
          expression->SetEvalType(right, true);
        }
        else if(!UnboxingCalculation(left, left_expr, expression, true, depth)) {
          ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: " +
                       FormatTypeString(left->GetName()) + L" and Char");
        }
        break;

      case INT_TYPE:
        if(HasProgramOrLibraryEnum(left->GetName())) {
          left_value->SetCastType(right, true);
          expression->SetEvalType(right, true);
        }
        else if(!UnboxingCalculation(left, left_expr, expression, true, depth)) {
          ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: " + FormatTypeString(left->GetName()) + L" and Int");
        }
        break;

      case FLOAT_TYPE:
        if(HasProgramOrLibraryEnum(left->GetName())) {
          left_value->SetCastType(right, true);
          expression->SetEvalType(right, true);
        }
        else if(!UnboxingCalculation(left, left_expr, expression, true, depth)) {
          ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: " + FormatTypeString(left->GetName()) + L" and Float");
        }
        break;

      case CLASS_TYPE: {
        ResolveClassEnumType(left);
        const bool can_unbox_left = UnboxingCalculation(left, left_expr, expression, true, depth);
        const bool is_left_enum = HasProgramOrLibraryEnum(left->GetName());

        ResolveClassEnumType(right);
        const bool can_unbox_right = UnboxingCalculation(right, right_expr, expression, false, depth);
        const bool is_right_enum = HasProgramOrLibraryEnum(right->GetName());

        // Two holders: both are now their values, and the calculation was worked
        // out for those (an Int and a Float, two Bools, ...). What follows reads
        // the holders' types, which made every result an Int or a Float -- a
        // 'BoolRef & BoolRef' an Int -- and cast one holder class to the other.
        if(can_unbox_left && can_unbox_right) {
          break;
        }

        if(!can_unbox_left && !is_left_enum && !can_unbox_right && !is_right_enum &&
           expression->GetExpressionType() != EQL_EXPR && expression->GetExpressionType() != NEQL_EXPR) {
          ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: " + FormatTypeString(left->GetName()) + L" and " + FormatTypeString(right->GetName()));
        }

        if((is_left_enum && !is_right_enum) || (!is_left_enum && is_right_enum)) {
          ProcessError(left_expr, L"Invalid operation '" + op + L"' between class and enum: '" + FormatTypeString(left->GetName()) +
                       L"' and '" + FormatTypeString(right->GetName()) + L"'");
        }
        else if((is_left_enum && is_right_enum) || (can_unbox_left && can_unbox_right)) {
          AnalyzeClassCast(left, right, left_expr, false, depth + 1);
        }
        else if(can_unbox_left && !is_right_enum) {
          ProcessError(left_expr, L"Invalid operation '" + op + L"' between class and enum: '" + left->GetName() + L"' and '" + right->GetName() + L"'");
        }
        else if(can_unbox_right && !is_left_enum) {
          ProcessError(left_expr, L"Invalid operation '" + op + L"' between class and enum: '" + left->GetName() + L"' and '" + right->GetName() + L"'");
        }

        if(left->GetName() == L"System.FloatRef" || right->GetName() == L"System.FloatRef") {
          expression->SetEvalType(TypeFactory::Instance()->MakeType(FLOAT_TYPE), true);
        }
        else {
          expression->SetEvalType(TypeFactory::Instance()->MakeType(INT_TYPE), true);
        }
      }
        break;

      case BOOLEAN_TYPE:
        // 'flags->Get(i) & done' and '<>flags->Get(i)': a BoolRef is its value
        if(!UnboxingCalculation(left, left_expr, expression, true, depth)) {
          ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: " + FormatTypeString(left->GetName()) + L" and Bool");
        }
        break;
      }
      break;

    case BOOLEAN_TYPE:
      // BOOLEAN
      switch(right->GetType()) {
      case FUNC_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Bool and Function");
        break;

      case VAR_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Bool and Var");
        break;

      case ALIAS_TYPE:
        break;

      case NIL_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Bool and Nil");
        break;

      case BYTE_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Bool and Byte");
        break;

      case CHAR_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Bool and Char");
        break;

      case INT_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Bool and Int");
        break;

      case FLOAT_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Bool and Float");
        break;

      case CLASS_TYPE:
        if(HasProgramOrLibraryEnum(right->GetName())) {
          right_value->SetCastType(left, true);
          expression->SetEvalType(left, true);
        }
        else if(!UnboxingCalculation(right, right_expr, expression, false, depth)) {
          ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Bool and " +
                       FormatTypeString(right->GetName()));
        }
        break;

      case BOOLEAN_TYPE:
        expression->SetEvalType(left, true);
        break;
      }
      break;

    case FUNC_TYPE:
      // FUNCTION
      switch(right->GetType()) {
      case FUNC_TYPE: {
        AnalyzeVariableFunctionParameters(left, expression);
        if(left->GetName().size() == 0) {
          left->SetName(L"m." + EncodeFunctionType(left->GetFunctionParameters(),
                             left->GetFunctionReturn()));
        }

        if(right->GetName().size() == 0) {
          right->SetName(L"m." + EncodeFunctionType(right->GetFunctionParameters(),
                              right->GetFunctionReturn()));
        }

        if(left->GetName() != right->GetName()) {
          ProcessError(expression, L"Invalid operation '" + op + L"' between functions: " +
                       FormatTypeString(left->GetName()) + L" and " +
                       FormatTypeString(right->GetName()));
        }
        // a function value is two words, and no operator takes it
        else {
          ProcessError(expression, L"Invalid operation '" + op + L"' between functions: a function value can be called, assigned, passed and returned, but no operator takes one");
        }
      }
                      break;

      case VAR_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Function and Var");
        break;

      case ALIAS_TYPE:
        break;

      case NIL_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Function and Nil");
        break;

      case BYTE_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Function and Byte");
        break;

      case CHAR_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Function and Char");
        break;

      case INT_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Function and Int");
        break;

      case FLOAT_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Function and Float");
        break;

      case CLASS_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Function and " +
                     FormatTypeString(right->GetName()));
        break;

      case BOOLEAN_TYPE:
        ProcessError(left_expr, L"Invalid operation '" + op + L"' between types: Function and Bool");
        break;
      }
      break;
    }
  }
}

bool ContextAnalyzer::UnboxingCalculation(Type* type, Expression* expression, CalculatedExpression* calc_expression, bool set_left, const int depth)
{
  if(!type || !expression) {
    return false;
  }

  ResolveClassEnumType(type);
  if(expression->GetExpressionType() == VAR_EXPR && IsHolderType(type->GetName())) {
    ExpressionList* box_expressions = TreeFactory::Instance()->MakeExpressionList();
    MethodCall* box_method_call = TreeFactory::Instance()->MakeMethodCall(expression->GetFileName(), expression->GetLineNumber(), expression->GetLinePosition(),
                                                                          -1, -1, expression->GetLineNumber(), expression->GetLinePosition(),
                                                                          static_cast<Variable*>(expression), L"Get", box_expressions);
    AnalyzeMethodCall(box_method_call, depth + 1);

    if(set_left) {
      calc_expression->SetLeft(box_method_call);
    }
    else {
      calc_expression->SetRight(box_method_call);
    }

    AnalyzeCalculationCast(calc_expression, depth + 1);
    return true;
  }
  else if(expression->GetExpressionType() == METHOD_CALL_EXPR && IsHolderType(type->GetName())) {
    // the holder is what the LAST call of the chain returned: 'a->B()->C() + 1'
    // reads C's. Adding 'Get()' after the first call dropped the rest of the
    // chain and called Get() on what B returned.
    Expression* last = expression;
    while(last->GetMethodCall()) {
      last = last->GetMethodCall();
    }
    // Unboxing one operand works out the calculation again, which unboxes the
    // other; the pass that started it then reaches that operand with the type
    // it read before. The chain already ends in the value.
    EntryType held;
    if(!last->GetEvalType() || !HolderPrimitive(last->GetEvalType(), held)) {
      return true;
    }
    ExpressionList* box_expressions = TreeFactory::Instance()->MakeExpressionList();
    MethodCall* box_method_call = TreeFactory::Instance()->MakeMethodCall(expression->GetFileName(), expression->GetLineNumber(), expression->GetLinePosition(),
                                                                          -1, -1, expression->GetLineNumber(), expression->GetLinePosition(),
                                                                          type->GetName(), L"Get", box_expressions);
    last->SetMethodCall(box_method_call);
    // Only the added call is analyzed, and the calculation's types are worked
    // out from its operands as they now are. Analyzing the whole calculation
    // again analyzed both operands again, which unboxed again: two holders of
    // different kinds ('ints->Get(0) + floats->Get(0)') never ended, and the
    // compiler ran out of stack.
    AnalyzeExpressionMethodCall(last, depth + 1);
    AnalyzeCalculationCast(calc_expression, depth + 1);
    return true;
  }

  return false;
}

MethodCall* ContextAnalyzer::BoxUnboxingReturn(Type* to_type, Expression* from_expr, const int depth)
{
  if(to_type && from_expr) {
    ResolveClassEnumType(to_type);

    Type* from_type = from_expr->GetEvalType();
    if(!from_type) {
      from_type = from_expr->GetBaseType();
    }

    if(!from_type) {
      return nullptr;
    }

    ResolveClassEnumType(from_type);

    switch(to_type->GetType()) {
    case BOOLEAN_TYPE:
    case BYTE_TYPE:
    case CHAR_TYPE:
    case INT_TYPE:
    case FLOAT_TYPE:
      // a holder returned as a primitive is unboxed by the rule an assignment
      // follows (AnalyzeRightCast, which the caller runs next). Unboxing it
      // here returned the LAST call of a chain as the whole expression, so
      // 'return a->B()->Get(0);' lost 'a->B()', and held a Float as an Int
      // without converting it.
      break;

    case CLASS_TYPE: {
      switch(from_type->GetType()) {
      case BOOLEAN_TYPE:
      case BYTE_TYPE:
      case CHAR_TYPE:
      case INT_TYPE:
      case FLOAT_TYPE:
        if(IsHolderType(to_type->GetName())) {
          ExpressionList* box_expressions = TreeFactory::Instance()->MakeExpressionList();
          box_expressions->AddExpression(from_expr);
          MethodCall* box_method_call = TreeFactory::Instance()->MakeMethodCall(from_expr->GetFileName(), from_expr->GetLineNumber(), from_expr->GetLinePosition(),
                                                                                -1, -1, NEW_INST_CALL, to_type->GetName(), box_expressions);
          AnalyzeMethodCall(box_method_call, depth);
          return box_method_call;
      }
        break;

      default:
        break;
      }
    }
      break;

    default:
      break;
    }
  }

  return nullptr;
}

/****************************
 * Preforms type conversions for
 * assignment statements.  This
 * method uses execution simulation.
 ****************************/
Expression* ContextAnalyzer::AnalyzeRightCast(Variable* variable, Expression* expression, bool is_scalar, const int depth)
{
  Expression* box_expression = AnalyzeRightCast(variable->GetEvalType(), GetExpressionType(expression, depth + 1), expression, is_scalar, depth);
  // a jagged array's row takes an array (#1246)
  if(variable->GetIndices() && !is_scalar && !variable->IsRowValue()) {
    ProcessError(expression, L"Dimension size mismatch");
  }

  return box_expression;
}

Expression* ContextAnalyzer::AnalyzeRightCast(Type* left, Expression* expression, bool is_scalar, const int depth)
{
  return AnalyzeRightCast(left, GetExpressionType(expression, depth + 1), expression, is_scalar, depth);
}

// True when 'expression' carries an explicit scalar Byte, Char or Int cast
// ('f->As(Byte)'), which a Float value converts through on its own
bool ContextAnalyzer::HasIntegralCast(Expression* expression)
{
  Type* cast_type = expression->GetCastType();
  if(!cast_type || cast_type->GetDimension() > 0) {
    return false;
  }

  switch(cast_type->GetType()) {
  case BYTE_TYPE:
  case CHAR_TYPE:
  case INT_TYPE:
    return true;

  default:
    return false;
  }
}

Expression* ContextAnalyzer::AnalyzeRightCast(Type* left, Type* right, Expression* expression, bool is_scalar, const int depth)
{
  // assert(left && right);
  if(!expression || !left || !right) {
    return nullptr;
  }

  // scalar
  if(is_scalar) {
    switch(left->GetType()) {
    case VAR_TYPE:
      // VAR
      switch(right->GetType()) {
      case ALIAS_TYPE:
        break;

      case VAR_TYPE:
        ProcessError(expression, L"Invalid operation using classes: Var and Var");
        break;

      case NIL_TYPE:
      case BYTE_TYPE:
      case CHAR_TYPE:
      case INT_TYPE:
      case FLOAT_TYPE:
      case CLASS_TYPE:
      case BOOLEAN_TYPE:
        break;

      default:
        break;
      }
      break;

    case NIL_TYPE:
      // NIL
      switch(right->GetType()) {
      case FUNC_TYPE:
        ProcessError(expression, L"Invalid operation using classes: Nil and function reference");
        break;

      case VAR_TYPE:
        ProcessError(expression, L"Invalid operation using classes: Nil and Var");
        break;

      case ALIAS_TYPE:
        break;

      case NIL_TYPE:
        ProcessError(expression, L"Invalid operation with Nil");
        break;

      case BYTE_TYPE:
        ProcessError(expression, L"Invalid cast with classes: Nil and System.Byte");
        break;

      case CHAR_TYPE:
        ProcessError(expression, L"Invalid cast with classes: Nil and System.Char");
        break;

      case INT_TYPE:
        ProcessError(expression, L"Invalid cast with classes: Nil and Int");
        break;

      case FLOAT_TYPE:
        ProcessError(expression, L"Invalid cast with classes: Nil and System.Float");
        break;

      case CLASS_TYPE:
        ProcessError(expression, L"Invalid cast with classes: Nil and " +
                     FormatTypeString(right->GetName()));
        break;

      case BOOLEAN_TYPE:
        ProcessError(expression, L"Invalid cast with classes: Nil and System.Bool");
        break;
      }
      break;

    case BYTE_TYPE:
      // BYTE
      switch(right->GetType()) {
      case FUNC_TYPE:
        ProcessError(expression, L"Invalid operation using classes: System.Byte and function reference");
        break;

      case VAR_TYPE:
        ProcessError(expression, L"Invalid operation using classes: System.Byte and Var");
        break;

      case ALIAS_TYPE:
        break;

      case NIL_TYPE:
        if(left->GetDimension() < 1) {
          ProcessError(expression, L"Invalid cast with classes: System.Byte and Nil");
        }
        break;

      case BYTE_TYPE:
      case CHAR_TYPE:
      case INT_TYPE:
        if(expression->GetEvalType() && expression->GetEvalType()->GetType() != FLOAT_TYPE) {
          expression->SetEvalType(left, false);
        }
        break;

      case FLOAT_TYPE:
        // keep an explicit integral cast: the parameter type replaced
        // 'f->As(Byte)' and the Byte wrap was lost (#1176)
        if(!HasIntegralCast(expression)) {
          expression->SetCastType(left, false);
        }
        expression->SetEvalType(right, false);
        break;

      case CLASS_TYPE:
        if(!HasProgramOrLibraryEnum(right->GetName())) {
          bool unboxed = false;
          Expression* unboxed_expresion = UnboxAs(left, expression, false, unboxed, depth);
          if(unboxed) {
            return unboxed_expresion;
          }
          else {
            ProcessError(expression, L"Invalid cast with classes: System.Byte and " +
                         FormatTypeString(right->GetName()));
          }
        }
        break;

      case BOOLEAN_TYPE:
        ProcessError(expression, L"Invalid cast with classes: System.Byte and System.Bool");
        break;
      }
      break;

    case CHAR_TYPE:
      // CHAR
      switch(right->GetType()) {
      case FUNC_TYPE:
        ProcessError(expression, L"Invalid operation using classes: System.Char and function reference");
        break;

      case VAR_TYPE:
        ProcessError(expression, L"Invalid operation using classes: System.Char and Var");
        break;

      case ALIAS_TYPE:
        break;

      case NIL_TYPE:
        if(left->GetDimension() < 1) {
          ProcessError(expression, L"Invalid cast with classes: System.Char and Nil");
        }
        break;

      case CHAR_TYPE:
      case BYTE_TYPE:
      case INT_TYPE:
        if(expression->GetEvalType() && expression->GetEvalType()->GetType() != FLOAT_TYPE) {
          expression->SetEvalType(left, false);
        }
        break;

      case FLOAT_TYPE:
        // keep an explicit integral cast: the parameter type replaced
        // 'f->As(Byte)' and the Byte wrap was lost (#1176)
        if(!HasIntegralCast(expression)) {
          expression->SetCastType(left, false);
        }
        expression->SetEvalType(right, false);
        break;

      case CLASS_TYPE:
        if(!HasProgramOrLibraryEnum(right->GetName())) {
          bool unboxed = false;
          Expression* unboxed_expresion = UnboxAs(left, expression, false, unboxed, depth);
          if(unboxed) {
            return unboxed_expresion;
          }
          else {
            ProcessError(expression, L"Invalid cast with classes: System.Char and " +
                         FormatTypeString(right->GetName()));
         }
        }
        break;

      case BOOLEAN_TYPE:
        ProcessError(expression, L"Invalid cast with classes: System.Char and System.Bool");
        break;
      }
      break;

    case INT_TYPE:
      // INT
      switch(right->GetType()) {
      case FUNC_TYPE:
        ProcessError(expression, L"Invalid operation using classes: System.Int and function reference");
        break;

      case VAR_TYPE:
        ProcessError(expression, L"Invalid operation using classes: Var and Int");
        break;

      case ALIAS_TYPE:
        break;

      case NIL_TYPE:
        if(left->GetDimension() < 1) {
          ProcessError(expression, L"Invalid cast with classes: System.Int and Nil");
        }
        break;

      case INT_TYPE:
      case BYTE_TYPE:
      case CHAR_TYPE:
        if(expression->GetEvalType() && expression->GetEvalType()->GetType() != FLOAT_TYPE) {
          expression->SetEvalType(left, false);
        }
        break;

      case FLOAT_TYPE:
        // keep an explicit integral cast: the parameter type replaced
        // 'f->As(Byte)' and the Byte wrap was lost (#1176)
        if(!HasIntegralCast(expression)) {
          expression->SetCastType(left, false);
        }
        expression->SetEvalType(right, false);
        break;

      case CLASS_TYPE:
        if(!HasProgramOrLibraryEnum(right->GetName())) {
          bool unboxed = false;
          Expression* unboxed_expresion = UnboxAs(left, expression, false, unboxed, depth);
          if(unboxed) {
            return unboxed_expresion;
          }
          else {
            ProcessError(expression, L"Invalid cast with classes: System.Int and " +
                         FormatTypeString(right->GetName()));
          }
        }
        break;

      case BOOLEAN_TYPE:
        ProcessError(expression, L"Invalid cast with classes: System.Int and System.Bool");
        break;
      }
      break;

    case FLOAT_TYPE:
      // FLOAT
      switch(right->GetType()) {
      case FUNC_TYPE:
        ProcessError(expression, L"Invalid operation using classes: System.Float and function reference");
        break;

      case VAR_TYPE:
        ProcessError(expression, L"Invalid operation using classes: Nil and Var");
        break;

      case ALIAS_TYPE:
        break;

      case NIL_TYPE:
        if(left->GetDimension() < 1) {
          ProcessError(expression, L"Invalid cast with classes: System.Float and Nil");
        }
        break;

      case FLOAT_TYPE:
        if(expression->GetEvalType() && expression->GetEvalType()->GetType() != INT_TYPE) {
          expression->SetEvalType(left, false);
        }
        break;

      case BYTE_TYPE:
      case CHAR_TYPE:
      case INT_TYPE:
        expression->SetCastType(left, false);
        expression->SetEvalType(right, false);
        break;

      case CLASS_TYPE:
        if(HasProgramOrLibraryEnum(right->GetName())) {
          expression->SetCastType(left, false);
        }
        else {
          // 'f : Float := floats->Get(0);'
          bool unboxed = false;
          Expression* unboxed_expresion = UnboxAs(left, expression, false, unboxed, depth);
          if(unboxed) {
            return unboxed_expresion;
          }
          ProcessError(expression, L"Invalid cast with classes: System.Float and " +
                       FormatTypeString(FormatTypeString(right->GetName())));
        }
        break;

      case BOOLEAN_TYPE:
        ProcessError(expression, L"Invalid cast with classes: System.Float and System.Bool");
        break;
      }
      break;

    case CLASS_TYPE:
      // CLASS
      switch(right->GetType()) {
      case FUNC_TYPE:
        ProcessError(expression, L"Invalid operation using classes: " +
                     FormatTypeString(left->GetName()) + L" and function reference");
        break;

      case VAR_TYPE:
        ProcessError(expression, L"Invalid cast with classes: " +
                     FormatTypeString(left->GetName()) + L" and Var");
        break;

      case ALIAS_TYPE:
        break;

      case NIL_TYPE:
        expression->SetCastType(left, false);
        expression->SetEvalType(right, false);
        break;

      case BYTE_TYPE:
        if(!HasProgramOrLibraryEnum(left->GetName())) {
          Expression* boxed_expression = BoxExpression(left, expression, depth);
          if(boxed_expression) {
            return boxed_expression;
          }
          ProcessError(expression, L"Invalid cast with classes: " + FormatTypeString(left->GetName()) + L" and System.Byte");
        }
        break;

      case CHAR_TYPE:
        if(!HasProgramOrLibraryEnum(left->GetName())) {
          Expression* boxed_expression = BoxExpression(left, expression, depth);
          if(boxed_expression) {
            return boxed_expression;
          }
          ProcessError(expression, L"Invalid cast with classes: " + FormatTypeString(left->GetName()) + L" and System.Char");
        }
        break;

      case INT_TYPE:
        if(!HasProgramOrLibraryEnum(left->GetName())) {
          Expression* boxed_expression = BoxExpression(left, expression, depth);
          if(boxed_expression) {
            return boxed_expression;
          }
          ProcessError(expression, L"Invalid cast with classes: " + FormatTypeString(left->GetName()) + L" and Int");
        }
        break;

      case FLOAT_TYPE: {
        // nor is a Float an enum's value, which is an Int: it was stored as it was, unconverted
        Expression* boxed_expression = HasProgramOrLibraryEnum(left->GetName()) ? nullptr : BoxExpression(left, expression, depth);
        if(boxed_expression) {
          return boxed_expression;
        }
        ProcessError(expression, L"Invalid cast with classes: " + FormatTypeString(left->GetName()) + L" and System.Float");
      }
        break;

      case CLASS_TYPE:
        AnalyzeClassCast(left, expression, depth + 1);
        break;

      case BOOLEAN_TYPE:
        if(!HasProgramOrLibraryEnum(left->GetName())) {
          Expression* boxed_expression = BoxExpression(left, expression, depth);
          if(boxed_expression) {
            return boxed_expression;
          }
          ProcessError(expression, L"Invalid cast with classes: " + left->GetName() + L" and System.Bool");
        }
        else {
          ProcessError(expression, L"Invalid cast with classes: " + FormatTypeString(left->GetName()) + L" and System.Bool");
        }
        break;
      }
      break;

    case BOOLEAN_TYPE:
      // BOOLEAN
      switch(right->GetType()) {
      case FUNC_TYPE:
        ProcessError(expression, L"Invalid operation using classes: System.Bool and function reference");
        break;

      case VAR_TYPE:
        ProcessError(expression, L"Invalid operation using classes: System.Bool and Var");
        break;

      case ALIAS_TYPE:
        break;

      case NIL_TYPE:
        if(left->GetDimension() < 1) {
          ProcessError(expression, L"Invalid cast with classes: System.Bool and Nil");
        }
        break;

      case BYTE_TYPE:
        ProcessError(expression, L"Invalid cast with classes: System.Bool and System.Byte");
        break;

      case CHAR_TYPE:
        ProcessError(expression, L"Invalid cast with classes: System.Bool and System.Char");
        break;

      case INT_TYPE:
        ProcessError(expression, L"Invalid cast with classes: System.Bool and Int");
        break;

      case FLOAT_TYPE:
        ProcessError(expression, L"Invalid cast with classes: System.Bool and System.Float");
        break;

      case CLASS_TYPE:
        if(!HasProgramOrLibraryEnum(right->GetName())) {
          bool unboxed = false;
          Expression* unboxed_expresion = UnboxAs(left, expression, false, unboxed, depth);
          if(unboxed) {
            return unboxed_expresion;
          }
          else {
            ProcessError(expression, L"Invalid cast with classes: System.Bool and " +
                         FormatTypeString(FormatTypeString(right->GetName())));
          }
        }
        break;

      case BOOLEAN_TYPE:
        break;
      }
      break;

    case FUNC_TYPE:
      // FUNCTION
      switch(right->GetType()) {
      case FUNC_TYPE: {
        AnalyzeVariableFunctionParameters(left, expression);
        if(left->GetName().size() == 0) {
          left->SetName(L"m." + EncodeFunctionType(left->GetFunctionParameters(), left->GetFunctionReturn()));
        }

        if(right->GetName().size() == 0) {
          right->SetName(L"m." + EncodeFunctionType(right->GetFunctionParameters(), right->GetFunctionReturn()));
        }

        // a call through the variable passes and takes what the variable's type says
        if(!FunctionTypesFit(left, right)) {
          ProcessError(expression, L"Invalid function type: expected " + DescribeFunctionType(left) + L", found " + DescribeFunctionType(right));
        }
      }
        break;

      case VAR_TYPE:
        ProcessError(expression, L"Invalid operation using classes: function reference and Var");
        break;

      case ALIAS_TYPE:
        break;

      case NIL_TYPE:
        ProcessError(expression, L"Invalid cast with classes: function reference and Nil");
        break;

      case BYTE_TYPE:
        ProcessError(expression, L"Invalid cast with classes: function reference and System.Byte");
        break;

      case CHAR_TYPE:
        ProcessError(expression, L"Invalid cast with classes: function reference and System.Char");
        break;

      case INT_TYPE:
        ProcessError(expression, L"Invalid cast with classes: function reference and Int");
        break;

      case FLOAT_TYPE:
        ProcessError(expression, L"Invalid cast with classes: function reference and System.Float");
        break;

      case CLASS_TYPE:
        ProcessError(expression, L"Invalid cast with classes: function reference and " +
                     FormatTypeString(FormatTypeString(right->GetName())));
        break;

      case BOOLEAN_TYPE:
        ProcessError(expression, L"Invalid cast with classes: function reference and System.Bool");
        break;
      }
      break;

    default:
      break;
    }
  }
  // multi-dimensional
  else {
    if(left->GetDimension() != right->GetDimension() &&
       right->GetType() != NIL_TYPE) {
      ProcessError(expression, L"Dimension size mismatch");
    }

    if(left->GetType() != right->GetType() && right->GetType() != NIL_TYPE) {
      ProcessError(expression, L"Invalid array cast");
    }

    if(left->GetType() == CLASS_TYPE && right->GetType() == CLASS_TYPE) {
      AnalyzeArrayClassCast(left, right, expression, depth + 1);
    }

    expression->SetEvalType(left, false);
  }

  return nullptr;
}

/****************************
 * The primitive a holder class
 * holds: IntRef an Int, FloatRef
 * a Float, BoolRef a Bool, CharRef
 * a Char and ByteRef a Byte
 ****************************/
bool ContextAnalyzer::HolderPrimitive(Type* type, EntryType &primitive)
{
  // an element of an array of holders is a holder, and its type still carries
  // the array's dimension: whether the value is a scalar is for the caller
  if(!type || type->GetType() != CLASS_TYPE) {
    return false;
  }

  ResolveClassEnumType(type);
  const std::wstring &name = type->GetName();
  if(name == L"System.IntRef") {
    primitive = INT_TYPE;
  }
  else if(name == L"System.FloatRef") {
    primitive = FLOAT_TYPE;
  }
  else if(name == L"System.BoolRef") {
    primitive = BOOLEAN_TYPE;
  }
  else if(name == L"System.CharRef") {
    primitive = CHAR_TYPE;
  }
  else if(name == L"System.ByteRef") {
    primitive = BYTE_TYPE;
  }
  else {
    return false;
  }

  return true;
}

/****************************
 * Whether a primitive is stored
 * as another, by the rule an
 * assignment between two
 * primitives follows: Byte, Char,
 * Int and Float convert among
 * themselves, a Bool is only a
 * Bool
 ****************************/
bool ContextAnalyzer::PrimitiveConverts(EntryType to, EntryType from)
{
  const bool to_number = to == BYTE_TYPE || to == CHAR_TYPE || to == INT_TYPE || to == FLOAT_TYPE;
  const bool from_number = from == BYTE_TYPE || from == CHAR_TYPE || from == INT_TYPE || from == FLOAT_TYPE;
  if(to == BOOLEAN_TYPE || from == BOOLEAN_TYPE) {
    return to == from;
  }

  return to_number && from_number;
}

/****************************
 * How a primitive argument fits a
 * holder parameter: 2 when the
 * holder is the argument's own
 * (an Int for an IntRef), 3 when
 * the argument is converted first
 * (an Int for a FloatRef), -1 when
 * it cannot be (an Int for a
 * BoolRef) and 0 when this is not
 * a primitive for a holder
 ****************************/
int ContextAnalyzer::BoxingRank(Type* method_type, Expression* expr_param, const int depth)
{
  EntryType held;
  if(!method_type || !expr_param || method_type->GetDimension() > 0 || !HolderPrimitive(method_type, held)) {
    return 0;
  }

  // an enum item is boxed as it always was
  if(expr_param->GetExpressionType() == METHOD_CALL_EXPR && static_cast<MethodCall*>(expr_param)->GetEnumItem()) {
    return 2;
  }

  Type* from_type = GetExpressionType(expr_param, depth);
  if(!from_type || !IsScalar(expr_param)) {
    return 0;
  }

  switch(from_type->GetType()) {
  case BOOLEAN_TYPE:
  case BYTE_TYPE:
  case CHAR_TYPE:
  case INT_TYPE:
  case FLOAT_TYPE:
    if(!PrimitiveConverts(held, from_type->GetType())) {
      return -1;
    }
    return held == from_type->GetType() ? 2 : 3;

  default:
    return 0;
  }
}

/****************************
 * A holder where a primitive is
 * wanted: reads its value with
 * 'Get()' and converts it as the
 * primitive it holds, so an
 * IntRef for a Float is the Int
 * made a Float, and a BoolRef for
 * an Int is refused as a Bool is.
 *
 * 'last' is the end of the
 * expression's call chain. A
 * variable is replaced by the
 * call that is returned; a call
 * has the 'Get()' added after it
 * and nothing is returned.
 * 'unboxed' tells the two apart
 * from "not a holder".
 ****************************/
Expression* ContextAnalyzer::UnboxAs(Type* to_type, Expression* last, bool integral_only, bool &unboxed, const int depth)
{
  // 'to_type' may carry an array's dimension: an element's type does
  // ('a[i] := refs->Get(i)'), and the caller has found the value a scalar
  unboxed = false;
  if(!to_type || !last || last->GetMethodCall()) {
    return nullptr;
  }

  switch(to_type->GetType()) {
  case BOOLEAN_TYPE:
  case BYTE_TYPE:
  case CHAR_TYPE:
  case INT_TYPE:
  case FLOAT_TYPE:
    break;

  default:
    return nullptr;
  }

  Type* from_type = GetExpressionType(last, depth + 1);
  EntryType held;
  if(!from_type || !IsScalar(last) || !HolderPrimitive(from_type, held) || !PrimitiveConverts(to_type->GetType(), held)) {
    return nullptr;
  }

  // the conversion is of one value: the cast it leaves on the call must not
  // carry an array's dimension
  Type* value_type = TypeFactory::Instance()->MakeType(to_type);
  value_type->SetDimension(0);
  to_type = value_type;

  if(integral_only && held != BYTE_TYPE && held != CHAR_TYPE && held != INT_TYPE) {
    return nullptr;
  }

  if(last->GetExpressionType() == VAR_EXPR) {
    MethodCall* get_call = TreeFactory::Instance()->MakeMethodCall(last->GetFileName(), last->GetLineNumber(), last->GetLinePosition(),
                                                                   -1, -1, -1, -1, static_cast<Variable*>(last), L"Get",
                                                                   TreeFactory::Instance()->MakeExpressionList());
    AnalyzeMethodCall(get_call, depth);
    if(!get_call->GetEvalType()) {
      return nullptr;
    }
    AnalyzeRightCast(to_type, get_call->GetEvalType(), get_call, true, depth);
    unboxed = true;
    return get_call;
  }

  if(last->GetExpressionType() == METHOD_CALL_EXPR) {
    MethodCall* get_call = TreeFactory::Instance()->MakeMethodCall(last->GetFileName(), last->GetLineNumber(), last->GetLinePosition(),
                                                                   -1, -1, -1, -1, from_type->GetName(), L"Get",
                                                                   TreeFactory::Instance()->MakeExpressionList());
    last->SetMethodCall(get_call);
    AnalyzeExpressionMethodCall(last, depth + 1);
    if(!get_call->GetEvalType()) {
      return nullptr;
    }
    AnalyzeRightCast(to_type, get_call->GetEvalType(), get_call, true, depth);
    unboxed = true;
    return nullptr;
  }

  return nullptr;
}

/****************************
 * A BoolRef where a condition is
 * wanted is its value. Returns
 * the expression to test.
 ****************************/
Expression* ContextAnalyzer::UnboxCondition(Expression* expression, const int depth)
{
  if(!expression || IsBooleanExpression(expression)) {
    return expression;
  }

  Expression* last = expression;
  while(last->GetMethodCall()) {
    last = last->GetMethodCall();
  }

  bool unboxed = false;
  Expression* replaced = UnboxAs(TypeFactory::Instance()->MakeType(BOOLEAN_TYPE), last, false, unboxed, depth);
  return unboxed && replaced ? replaced : expression;
}

//
// Unboxing expression
//
Expression* ContextAnalyzer::UnboxingExpression(Type* to_type, Expression* from_expr, bool is_cast, int depth)
{
  if(!to_type || !from_expr) {
    return nullptr;
  }

  // The calls after a holder have read its value: 'F(IntRef->New(-5)->Get()->Abs())'. They were taken
  // for a holder still to be read and replaced by one 'Get()', so F was given -5; and the argument was
  // analyzed again at each level of 'IntRef->New(IntRef->New(..)->Get())'.
  if(from_expr->GetMethodCall()) {
    return nullptr;
  }

  Type* from_type = GetExpressionType(from_expr, depth);
  if(!from_type) {
    return nullptr;
  }

  ResolveClassEnumType(to_type);
  ResolveClassEnumType(from_type);

  if(to_type->GetType() == CLASS_TYPE && (from_type->GetType() != CLASS_TYPE || is_cast)) {
    if(from_expr->GetExpressionType() == VAR_EXPR && IsHolderType(to_type->GetName())) {
      MethodCall* box_method_call = TreeFactory::Instance()->MakeMethodCall(from_expr->GetFileName(), from_expr->GetLineNumber(), from_expr->GetLinePosition(),
                                                                            -1, -1, -1, -1, static_cast<Variable*>(from_expr), L"Get", TreeFactory::Instance()->MakeExpressionList());
      AnalyzeMethodCall(box_method_call, depth);
      return box_method_call;
    }
    else if(from_expr->GetExpressionType() == METHOD_CALL_EXPR && IsHolderType(to_type->GetName())) {
      MethodCall* box_method_call = TreeFactory::Instance()->MakeMethodCall(from_expr->GetFileName(), from_expr->GetLineNumber(), from_expr->GetLinePosition(),
                                                                            -1, -1, -1, -1, from_expr->GetEvalType()->GetName(), L"Get", TreeFactory::Instance()->MakeExpressionList());
      from_expr->SetMethodCall(box_method_call);
      AnalyzeMethodCall(static_cast<MethodCall*>(from_expr), depth);
      return from_expr;
    }
  }

  return nullptr;
}

//
// Boxing expression
//
Expression* ContextAnalyzer::BoxExpression(Type* to_type, Expression* from_expr, int depth)
{
  if(!to_type || !from_expr) {
    return nullptr;
  }

  ResolveClassEnumType(to_type);

  Type* from_type = GetExpressionType(from_expr, depth);
  if(!from_type) {
    return nullptr;
  }

  const bool is_enum = from_expr->GetExpressionType() == METHOD_CALL_EXPR && static_cast<MethodCall*>(from_expr)->GetEnumItem();
  // a holder is made from one value. An array's type is its element's with a
  // dimension, so an Int[] passed the test below as an Int and the constructor
  // call built for it, 'IntRef->New(values)', was reported as undefined.
  if(!is_enum && !IsScalar(from_expr)) {
    return nullptr;
  }

  if(to_type->GetType() == CLASS_TYPE && (is_enum ||
     from_type->GetType() == BOOLEAN_TYPE ||
     from_type->GetType() == BYTE_TYPE ||
     from_type->GetType() == CHAR_TYPE ||
     from_type->GetType() == INT_TYPE ||
     from_type->GetType() == FLOAT_TYPE)) {
    if(IsHolderType(to_type->GetName())) {
      // only into a holder the value converts to: an Int is not boxed as a
      // BoolRef. The caller reports the two types; building the call reported
      // a constructor that does not exist, 'BoolRef->New(Int)'.
      EntryType held;
      if(!is_enum && HolderPrimitive(to_type, held) && !PrimitiveConverts(held, from_type->GetType())) {
        return nullptr;
      }
      ExpressionList* box_expressions = TreeFactory::Instance()->MakeExpressionList();
      box_expressions->AddExpression(from_expr);
      MethodCall* box_method_call = TreeFactory::Instance()->MakeMethodCall(from_expr->GetFileName(), from_expr->GetLineNumber(), from_expr->GetLinePosition(),
                                                                            -1, -1, NEW_INST_CALL, to_type->GetName(), box_expressions);
      // the value has been analyzed, or it would have no type
      params_analyzed = box_method_call;
      AnalyzeMethodCall(box_method_call, depth);
      return box_method_call;
    }
  }

  return nullptr;
}

/****************************
 * Analyzes a class cast. Up
 * casting is resolved a runtime.
 ****************************/
/****************************
 * An array of one class where an
 * array of another is wanted.
 * An object array holds bare
 * references, and a read dispatches
 * on each element's own class, so
 * an array of a class serves as an
 * array of a parent or of an
 * interface the class implements
 * ('String[]' for 'Compare[]').
 * There is no element type to check
 * at run time, so the elements cannot
 * be checked for a narrowing ('Base[]'
 * for 'Kid[]'): that takes an
 * explicit As. The element cast
 * AnalyzeClassCast sets is never
 * emitted for an array: on the array
 * itself it failed, "Invalid object
 * cast: '?' to 'System.Compare'",
 * for an array literal argument,
 * while a variable's was skipped.
 ****************************/
void ContextAnalyzer::AnalyzeArrayClassCast(Type* left, Type* right, Expression* expression, const int depth)
{
  Class* to_class = expression->GetToClass();
  LibraryClass* to_lib_class = expression->GetToLibraryClass();
  Type* to_type = expression->GetToType();
  const size_t errors_before = diagnostics.ErrorCount();
  AnalyzeClassCast(left, expression, depth);
  expression->SetToClass(to_class);
  expression->SetToLibraryClass(to_lib_class);
  expression->SetToType(to_type);
  // (two classes that are nothing to each other: said already)
  if(diagnostics.ErrorCount() != errors_before) {
    return;
  }

  // what is given: what an explicit 'a->As(Kid[])' says it is, where one is written
  Type* from_type = GetExpressionType(expression, depth + 1);
  if(!from_type) {
    from_type = right;
  }
  // A new array of Base, 'Base->New[n]', given as it is made: nothing else
  // holds it and it holds nothing, and an array has no element class when
  // the program runs, so it is the array of whatever class it is given as.
  // It is the one way to make the array of a type parameter that cannot be
  // constructed ('array : R[] := Base->New[n]'); a new array of the
  // parameter's bound is the other.
  if(expression->GetExpressionType() == METHOD_CALL_EXPR && !expression->GetMethodCall() && !expression->GetCastType() &&
     static_cast<MethodCall*>(expression)->GetCallType() == NEW_ARRAY_CALL) {
    Type* made = TypeFactory::Instance()->MakeType(CLASS_TYPE, from_type->GetName());
    if(ResolveClassEnumType(made)) {
      if(made->GetName() == L"System.Base") {
        return;
      }
      Type* bound = TypeFactory::Instance()->MakeType(CLASS_TYPE, left->GetName());
      if(!TypeParameterName(left).empty() && !current_class->GetGenericClass(left->GetName()) && ResolveClassEnumType(bound) &&
         made->GetName() == bound->GetName()) {
        return;
      }
    }
  }

  // An array of a type parameter is an array of that parameter alone: a
  // 'T[]' of a 'T : Animal' is a Dog[] in a 'Box<Dog>', and was taken for an
  // Animal[].
  // (said already, of a type parameter and a class)
  if(primary_error_lines.find(expression->GetFileName() + L':' + std::to_wstring(expression->GetLineNumber())) != primary_error_lines.end()) {
    return;
  }

  const std::wstring from_parameter = TypeParameterName(from_type);
  const std::wstring to_parameter = TypeParameterName(left);
  if(!from_parameter.empty() || !to_parameter.empty()) {
    if(from_parameter != to_parameter) {
      ProcessError(expression, ArrayElementMessage(from_parameter.empty() ? from_type->GetName() : from_parameter,
                                                   to_parameter.empty() ? left->GetName() : to_parameter));
    }
    return;
  }

  ResolveClassEnumType(left);
  ResolveClassEnumType(from_type);
  Class* from_class = SearchProgramClasses(from_type->GetName());
  LibraryClass* from_lib_class = from_class ? nullptr :
    SearchLibraryClasses(from_type->GetName(), program->GetLibUses(current_class->GetFileName()));
  if(!from_class && !from_lib_class) {
    return;
  }

  Class* to_klass = SearchProgramClasses(left->GetName());
  LibraryClass* to_lib_klass = to_klass ? nullptr : SearchLibraryClasses(left->GetName(), program->GetLibUses(current_class->GetFileName()));
  if(!to_klass && !to_lib_klass) {
    return;
  }

  if(from_class == to_klass && from_lib_class == to_lib_klass) {
    return;
  }

  const std::wstring to_name = to_klass ? to_klass->GetName() : to_lib_klass->GetName();
  if(ArrayLiteralFits(expression, to_name, depth + 1)) {
    return;
  }

  ProcessError(expression, ArrayElementMessage(from_type->GetName(), left->GetName()));
}

/****************************
 * A new array of Base is the array of whatever class it is given as, so it
 * does not say what 'T' is where another argument does: it took 'T' as Base,
 * and 'Runtime->Copy(Base->New[n], 0, dogs, 0, n)' bound it twice. Bound
 * after the others.
 ****************************/
bool ContextAnalyzer::BindNewBaseArrays(const std::vector<std::pair<Type*, Type*> > &arrays, std::map<std::wstring, Type*> &bindings,
                                        std::map<std::wstring, std::vector<std::wstring> > &bounds, std::wstring &error)
{
  for(size_t i = 0; i < arrays.size(); ++i) {
    Type* param = arrays[i].first;
    Type* arg = arrays[i].second;
    std::map<std::wstring, Type*>::const_iterator found = bindings.find(param->GetMethodGeneric());
    if(found != bindings.end() && arg->GetDimension() - param->GetDimension() == found->second->GetDimension()) {
      continue;
    }
    if(!UnifyMethodGeneric(param, arg, arg->GetDimension(), bindings, bounds, error)) {
      return false;
    }
  }

  return true;
}

/****************************
 * Whether an expression is 'Base->New[n]', given as it is made
 ****************************/
bool ContextAnalyzer::IsNewBaseArray(Expression* expression, const int depth)
{
  if(expression->GetExpressionType() != METHOD_CALL_EXPR || expression->GetMethodCall() || expression->GetCastType() ||
     static_cast<MethodCall*>(expression)->GetCallType() != NEW_ARRAY_CALL) {
    return false;
  }

  Type* type = GetExpressionType(expression, depth + 1);
  if(!type || type->GetType() != CLASS_TYPE) {
    return false;
  }

  Type* made = TypeFactory::Instance()->MakeType(CLASS_TYPE, type->GetName());
  return ResolveClassEnumType(made) && made->GetName() == L"System.Base";
}

/****************************
 * What is said of an array of one class given where an array of another is
 * wanted
 ****************************/
std::wstring ContextAnalyzer::ArrayElementMessage(const std::wstring& from_name, const std::wstring& to_name)
{
  return L"Cannot use an array of '" + FormatTypeString(from_name) + L"' as an array of '" + FormatTypeString(to_name) +
    L"': an array holds the elements of one class, and through an array of '" + FormatTypeString(to_name) +
    L"' another could be stored; copy the elements into an array of '" + FormatTypeString(to_name) + L"'";
}

/****************************
 * Whether an expression is an array literal, '[Dog->New(), Cat->New()]',
 * each element of which is a value of the class named (or Nil). The literal
 * is an array of its own that nothing else holds, so it may be the array of
 * any class its elements are.
 ****************************/
bool ContextAnalyzer::ArrayLiteralFits(Expression* expression, const std::wstring& to_name, const int depth)
{
  if(!expression || expression->GetExpressionType() != STAT_ARY_EXPR || expression->GetCastType() || expression->GetMethodCall()) {
    return false;
  }

  StaticArray* array = static_cast<StaticArray*>(expression);
  if(array->GetIndices()) {
    return false;
  }

  Type* array_type = array->GetEvalType();
  ExpressionList* all = array->GetAllElements();
  if(!all) {
    return false;
  }

  const std::vector<Expression*> elements = all->GetExpressions();
  for(size_t i = 0; i < elements.size(); ++i) {
    Type* element_type = elements[i]->GetExpressionType() == STAT_ARY_EXPR ? nullptr : GetExpressionType(elements[i], depth + 1);
    if(element_type && element_type->GetType() == NIL_TYPE) {
      continue;
    }
    // (the literals of a constant array are typed by the array)
    if(!element_type || element_type->GetType() != CLASS_TYPE) {
      element_type = array_type;
    }
    if(!element_type || element_type->GetType() != CLASS_TYPE) {
      return false;
    }
    if(elements[i]->GetExpressionType() != STAT_ARY_EXPR && !IsScalar(elements[i])) {
      return false;
    }

    Type* resolved = TypeFactory::Instance()->MakeType(CLASS_TYPE, element_type->GetName());
    Class* klass = nullptr; LibraryClass* lib_klass = nullptr;
    if(!ResolveClassEnumType(resolved) || !GetProgramOrLibraryClass(resolved, klass, lib_klass)) {
      return false;
    }
    const std::wstring name = klass ? klass->GetName() : lib_klass->GetName();
    if(name != to_name && !ValidDownCast(to_name, klass, lib_klass)) {
      return false;
    }
  }

  return !elements.empty();
}

/****************************
 * The type parameter a type stands for in the method being analyzed, its own
 * ('Pick<A, B>') or its class's; empty for any other type. A bounded
 * parameter reads as its bound and keeps its name beside it; one that came
 * through a call (a receiver's type argument, a binding) has it noted.
 * 'declared_here' is false for a callee's parameter type: what is left in it
 * of a method type parameter is the callee's own, whatever its name.
 ****************************/
std::wstring ContextAnalyzer::TypeParameterName(Type* type, bool declared_here)
{
  if(!type || type->GetType() != CLASS_TYPE || !current_class) {
    return L"";
  }

  if(!type->GetScopeGeneric().empty()) {
    return type->GetScopeGeneric();
  }

  if(!type->GetMethodGeneric().empty()) {
    return declared_here && current_method && current_method->HasGenericName(type->GetMethodGeneric()) ? type->GetMethodGeneric() : L"";
  }

  const std::wstring name = type->GetClassGeneric().empty() ? type->GetName() : type->GetClassGeneric();
  return current_class->GetGenericClass(name) ? name : L"";
}

/****************************
 * A copy of a type written in the method being analyzed, with each type
 * parameter in it noted as that (TypeParameterName), at every depth. It is
 * what a callee's parameter is given for its 'H' or its 'T', and in the
 * callee's declaration a method type parameter's mark would be read as the
 * callee's own.
 ****************************/
Type* ContextAnalyzer::InCallerScope(Type* type)
{
  if(!type) {
    return type;
  }

  Type* copy = TypeFactory::Instance()->MakeType(type);
  if(type->GetType() == CLASS_TYPE) {
    copy->SetScopeGeneric(TypeParameterName(type));
  }

  std::vector<Type*> type_args = type->GetGenerics();
  for(size_t i = 0; i < type_args.size(); ++i) {
    type_args[i] = InCallerScope(type_args[i]);
  }
  copy->SetGenerics(type_args);

  if(type->GetType() == FUNC_TYPE) {
    std::vector<Type*> func_params = type->GetFunctionParameters();
    for(size_t i = 0; i < func_params.size(); ++i) {
      func_params[i] = InCallerScope(func_params[i]);
    }
    copy->SetFunctionParameters(func_params);
    copy->SetFunctionReturn(InCallerScope(type->GetFunctionReturn()));
  }

  return copy;
}

/****************************
 * A type as a message names it, with the type parameters it stands for
 ****************************/
std::wstring ContextAnalyzer::DescribeScopeType(Type* type, bool declared_here)
{
  if(!type) {
    return L"?";
  }

  std::wstring text = TypeParameterName(type, declared_here);
  if(text.empty()) {
    if(type->GetType() == FUNC_TYPE) {
      text = L"(";
      const std::vector<Type*> func_params = type->GetFunctionParameters();
      for(size_t i = 0; i < func_params.size(); ++i) {
        text += (i ? L", " : L"") + DescribeScopeType(func_params[i], declared_here);
      }
      text += L") ~ " + DescribeScopeType(type->GetFunctionReturn(), declared_here);
      for(int i = 0; i < type->GetDimension(); ++i) {
        text += L"[]";
      }
      return text;
    }
    if(type->GetType() != CLASS_TYPE) {
      return DescribeFunctionType(type);
    }
    text = FormatTypeString(type->GetName());
    const std::vector<Type*> type_args = type->GetGenerics();
    for(size_t i = 0; i < type_args.size(); ++i) {
      text += (i ? L", " : L"<") + DescribeScopeType(type_args[i], declared_here);
    }
    if(!type_args.empty()) {
      text += L">";
    }
  }
  for(int i = 0; i < type->GetDimension(); ++i) {
    text += L"[]";
  }

  return text;
}

/****************************
 * Whether a value of type 'source' may stand where 'target' is declared, as
 * far as the type parameters of the method and class being analyzed go. A
 * type parameter is a type of its own: not another parameter, and not a
 * class, though it reads as its bound (System.Base without one) and every
 * other check compares it as that. So in 'Fill<A, B>(v : Vector<A>, b : B)'
 * 'v->AddBack(b)' compiled, as did a Person stored in a 'T : Named', and
 * the Dog a caller read back was a Cat.
 *
 * 'inner' is 0 for the value itself, 1 for a type argument that must be the
 * same type, 2 for one that may vary with the source the narrower of the two
 * ('out') and 3 with the target the narrower ('in').
 ****************************/
bool ContextAnalyzer::TypeParametersAgree(Type* target, Type* source, int inner, bool declared_here)
{
  if(!target || !source) {
    return true;
  }

  if(target->GetType() == FUNC_TYPE && source->GetType() == FUNC_TYPE) {
    const std::vector<Type*> target_params = target->GetFunctionParameters();
    const std::vector<Type*> source_params = source->GetFunctionParameters();
    if(target_params.size() != source_params.size()) {
      return true;
    }
    // A function gives what it returns and takes what it is passed, so its
    // result may be the narrower in the source and a parameter the narrower
    // in the target: the '() ~ T' of a 'T : Animal' is a '() ~ Animal', and
    // an '(Animal) ~ Nil' a '(T) ~ Nil'. The other way a '() ~ Animal' was
    // returned as the '() ~ T', and gave the caller's Dog a Cat. All of it was
    // held to the same type, and the first refused too. (Under a type
    // argument that must be the same, 1, it stays that; under 'in' the two
    // change places.)
    const int result_inner = inner == 1 ? 1 : (inner == 3 ? 3 : 2);
    const int parameter_inner = inner == 1 ? 1 : (inner == 3 ? 2 : 3);
    for(size_t i = 0; i < target_params.size(); ++i) {
      if(!TypeParametersAgree(target_params[i], source_params[i], parameter_inner, declared_here)) {
        return false;
      }
    }
    return TypeParametersAgree(target->GetFunctionReturn(), source->GetFunctionReturn(), result_inner, declared_here);
  }

  if(target->GetType() != CLASS_TYPE || source->GetType() != CLASS_TYPE) {
    return true;
  }

  const std::wstring target_name = TypeParameterName(target, declared_here);
  const std::wstring source_name = TypeParameterName(source);
  if(!target_name.empty() && !source_name.empty()) {
    return target_name == source_name;
  }

  if(target_name.empty() && source_name.empty()) {
    const std::vector<Type*> target_args = target->GetGenerics();
    const std::vector<Type*> source_args = source->GetGenerics();
    if(target_args.empty() || target_args.size() != source_args.size()) {
      return true;
    }

    // one class: by its parameters
    Type* target_class = TypeFactory::Instance()->MakeType(CLASS_TYPE, target->GetName());
    Type* source_class = TypeFactory::Instance()->MakeType(CLASS_TYPE, source->GetName());
    Class* klass = nullptr; LibraryClass* lib_klass = nullptr;
    if(!ResolveClassEnumType(target_class) || !ResolveClassEnumType(source_class) || target_class->GetName() != source_class->GetName() ||
       !GetProgramOrLibraryClass(target_class, klass, lib_klass)) {
      return true;
    }

    for(size_t i = 0; i < target_args.size(); ++i) {
      GenericVariance variance = GENERIC_INVARIANT;
      if(target->GetDimension() == 0 && source->GetDimension() == 0 && inner != 1) {
        if(klass && i < klass->GetGenericClasses().size()) {
          variance = klass->GetGenericClasses()[i]->GetVariance();
        }
        else if(lib_klass && i < lib_klass->GetGenericClasses().size()) {
          variance = lib_klass->GetGenericClasses()[i]->GetVariance();
        }
      }
      // (under 'in' the two change places, and again under an 'in' inside it)
      const bool up = inner == 3;
      const int inside = variance == GENERIC_INVARIANT ? 1 : ((variance == GENERIC_COVARIANT) != up ? 2 : 3);
      if(!TypeParametersAgree(target_args[i], source_args[i], inside, declared_here)) {
        return false;
      }
    }
    return true;
  }

  // A type parameter and a class, in a type argument that may vary: the
  // parameter stands for the class where it is the one converted, and its
  // bounds make it one ('Src<T>' as a 'Src<Animal>' for a 'T : Animal'). The
  // other way it was let by as well, compared as its bound: a 'Src<Animal>'
  // returned as a 'Src<T>' gave the caller's Dog a Cat.
  if(inner == 2 || inner == 3) {
    Type* parameter = inner == 2 ? source : target;
    Type* to = TypeFactory::Instance()->MakeType(CLASS_TYPE, inner == 2 ? target->GetName() : source->GetName());
    if((inner == 2 ? source_name : target_name).empty()) {
      // (a name that is no class is someone else's to report)
      Class* to_klass = nullptr; LibraryClass* to_lib_klass = nullptr;
      Type* named = TypeFactory::Instance()->MakeType(CLASS_TYPE, parameter->GetName());
      return IsRowTypeName(named->GetName()) || !ResolveClassEnumType(named) || !GetProgramOrLibraryClass(named, to_klass, to_lib_klass);
    }
    if(parameter->GetDimension() > 0 || (inner == 2 ? target : source)->GetDimension() > 0) {
      return false;
    }
    if(!ResolveClassEnumType(to) || to->GetName() == L"System.Base") {
      return true;
    }
    if(current_class->GetGenericClass(parameter->GetName())) {
      return false;
    }
    Type* bound = TypeFactory::Instance()->MakeType(CLASS_TYPE, parameter->GetName());
    Class* bound_klass = nullptr; LibraryClass* bound_lib_klass = nullptr;
    if(!ResolveClassEnumType(bound) || !GetProgramOrLibraryClass(bound, bound_klass, bound_lib_klass)) {
      return true;
    }
    return ValidDownCast(to->GetName(), bound_klass, bound_lib_klass) || OtherBoundMeets(parameter, to->GetName());
  }

  // a value of a type parameter is used as its bound's class anywhere
  if(inner == 0 && target_name.empty()) {
    return true;
  }

  // (a name that is no class is someone else's to report)
  Type* other = TypeFactory::Instance()->MakeType(CLASS_TYPE, target_name.empty() ? target->GetName() : source->GetName());
  Class* other_klass = nullptr; LibraryClass* other_lib_klass = nullptr;
  if(IsRowTypeName(other->GetName()) || !ResolveClassEnumType(other) || !GetProgramOrLibraryClass(other, other_klass, other_lib_klass)) {
    return true;
  }

  return false;
}

/****************************
 * Holds a value assigned, returned or passed to the type parameters of the
 * place it goes to (TypeParametersAgree)
 ****************************/
void ContextAnalyzer::CheckTypeParameters(Type* left, Expression* expression, const int depth, bool declared_here)
{
  if(!left || !expression) {
    return;
  }

  Expression* last = expression;
  while(last->GetMethodCall()) {
    last = last->GetMethodCall();
  }
  // A cast says what the value is from there on, and it is held to that as
  // any other value is: 'return value->As(Animal)' for a 'T : Animal' was
  // not looked at, and gave the caller a Cat as its Dog. 'As(T)' is the cast
  // to a type parameter.
  Type* right = last->GetCastType() ? last->GetCastType() : last->GetEvalType();
  if(!right || (right->GetType() != CLASS_TYPE && right->GetType() != FUNC_TYPE)) {
    return;
  }

  // A value of a type parameter is what its bounds say and no more: for a
  // 'T : Named', 'p : Person := t' and 'return t' as a Person were taken as
  // the conversion of a Named, which is checked when it runs, and a caller's
  // OnlyNamed failed there. 'As(Person)' says it where it is meant.
  if(!last->GetCastType() && left->GetType() == CLASS_TYPE && right->GetType() == CLASS_TYPE && left->GetDimension() == 0 &&
     right->GetDimension() == 0 && TypeParameterName(left, declared_here).empty() && !TypeParameterName(right).empty() &&
     last->GetExpressionType() != NIL_LIT_EXPR) {
    Type* to = TypeFactory::Instance()->MakeType(left);
    Type* bound = TypeFactory::Instance()->MakeType(CLASS_TYPE, right->GetName());
    Class* to_klass = nullptr; LibraryClass* to_lib_klass = nullptr;
    Class* bound_klass = nullptr; LibraryClass* bound_lib_klass = nullptr;
    if(ResolveClassEnumType(to) && GetProgramOrLibraryClass(to, to_klass, to_lib_klass) && !HasProgramOrLibraryEnum(to->GetName()) &&
       to->GetName() != L"System.Base" && !current_class->GetGenericClass(right->GetName()) &&
       ResolveClassEnumType(bound) && GetProgramOrLibraryClass(bound, bound_klass, bound_lib_klass) &&
       !ValidDownCast(to->GetName(), bound_klass, bound_lib_klass) && !OtherBoundMeets(right, to->GetName())) {
      ProcessError(expression, L"Type parameter '" + TypeParameterName(right) + L"' is not a '" + FormatTypeString(to->GetName()) +
                   L"': its bound is '" + FormatTypeString(bound->GetName()) + L"'. Cast it where that is meant, 'As(" +
                   FormatTypeString(to->GetName()) + L")'");
      return;
    }
  }

  if(TypeParametersAgree(left, right, 0, declared_here)) {
    return;
  }

  // ('T->New()' of a method's type parameter has been reported as that)
  if(last->GetExpressionType() == METHOD_CALL_EXPR && current_method &&
     current_method->HasGenericName(static_cast<MethodCall*>(last)->GetVariableName())) {
    return;
  }

  const std::wstring left_name = TypeParameterName(left, declared_here);
  const std::wstring right_name = TypeParameterName(right);

  // The one way to make an array of a type parameter that cannot be
  // constructed: a new array of its bound, 'array : R[] := Base->New[n]'
  if(!left_name.empty() && right_name.empty() && left->GetDimension() > 0 && last->GetExpressionType() == METHOD_CALL_EXPR &&
     static_cast<MethodCall*>(last)->GetCallType() == NEW_ARRAY_CALL) {
    Type* made = TypeFactory::Instance()->MakeType(CLASS_TYPE, right->GetName());
    Type* bound = TypeFactory::Instance()->MakeType(CLASS_TYPE, left->GetName());
    const bool has_bound = ResolveClassEnumType(made) && !current_class->GetGenericClass(left->GetName()) && ResolveClassEnumType(bound);
    if(made->GetName() == L"System.Base" || (has_bound && made->GetName() == bound->GetName())) {
      return;
    }
  }

  if(!left_name.empty() && !right_name.empty()) {
    ProcessError(expression, L"Invalid cast between generics: '" + left_name + L"' and '" + right_name + L"'");
  }
  else if(!left_name.empty()) {
    ProcessError(expression, L"Invalid cast between generic: '" + DescribeScopeType(left, declared_here) + L"' and class/enum '" +
                 DescribeScopeType(right, true) + L"'");
  }
  else {
    ProcessError(expression, L"Incompatible generic type arguments: '" + DescribeScopeType(left, declared_here) + L"' and '" +
                 DescribeScopeType(right, true) + L"'");
  }
}

void ContextAnalyzer::AnalyzeClassCast(Type* left, Expression* expression, const int depth)
{
  // a '?:' or a '??' given where a class is asked for
  WidenChoice(left, expression, depth);

  if(expression->GetCastType() && expression->GetEvalType() && (expression->GetCastType()->GetType() != CLASS_TYPE || expression->GetEvalType()->GetType() != CLASS_TYPE)) {
    AnalyzeRightCast(expression->GetCastType(), expression->GetEvalType(), expression, IsScalar(expression), depth + 1);
  }

  Type* right = GetExpressionType(expression, depth + 1);

  // A value that has the type already needs no check: 'value : H := f(item)' in a class of <H : Compare>
  // is a conversion of an H to an H, one for each element of a Map() or a Reduce().
  Expression* last = expression;
  while(last->GetMethodCall()) {
    last = last->GetMethodCall();
  }
  MethodCall* last_call = last->GetExpressionType() == METHOD_CALL_EXPR ? static_cast<MethodCall*>(last) : nullptr;
  const bool has_type = left && right && !last->GetCastType() && left->GetType() == CLASS_TYPE && right->GetType() == CLASS_TYPE &&
    left->GetName() == right->GetName() &&
    (last->GetExpressionType() == COND_EXPR || last->GetExpressionType() == STAT_ARY_EXPR ||
     (last_call && (last_call->IsFunctionalCall() || last_call->IsOtherwiseIntrinsic())));
  last->SetToOwnType(has_type);
  AnalyzeClassCast(left, right, expression, false, depth);
}

/****************************
 * Whether 'expression' is a value of one of this class's type parameters
 * (one with no bound: a bound stands for its parameter before this is asked)
 * with a cast to the class 'left' written on it
 ****************************/
bool ContextAnalyzer::IsWrittenParameterCast(Type* left, Type* right, Expression* expression)
{
  if(!left || !right || !expression || !current_class || left->GetDimension() != 0 || right->GetDimension() != 0 ||
     SearchProgramClasses(right->GetName()) || !current_class->GetGenericClass(right->GetName())) {
    return false;
  }

  Expression* last = expression;
  while(last->GetMethodCall()) {
    last = last->GetMethodCall();
  }
  Type* cast_type = last->GetCastType();
  if(!cast_type || cast_type->GetType() != CLASS_TYPE || cast_type->GetDimension() != 0) {
    return false;
  }

  Type* named = TypeFactory::Instance()->MakeType(cast_type);
  Type* wanted = TypeFactory::Instance()->MakeType(left);
  return ResolveClassEnumType(named) && ResolveClassEnumType(wanted) && named->GetName() == wanted->GetName();
}

/****************************
 * Whether an expression has a class to be cast to already. An expression has
 * one, and a conversion to an interface its class implements, which cannot
 * fail, took the place of the cast written on it: 'n : Named := raw->As(Dog)'
 * was left with a cast to Named, and 'n : Named := @value->As(T)' without the
 * check against the instance's type argument. Such a conversion leaves the
 * target that is there (AnalyzeClassCast).
 ****************************/
bool ContextAnalyzer::HasCastTarget(Expression* expression)
{
  return expression->GetToClass() || expression->GetToLibraryClass();
}

/****************************
 * Called where a conversion that is checked when it runs is about to take an
 * expression's cast target. If the target there is that of a cast written at
 * the end of the expression, and passing the conversion's check does not show
 * the written one would pass, the written target is kept beside it and both are
 * checked, the written one first (IntermediateEmitter::EmitClassCast):
 * 'o : Other := b->As(Named)' let a value that is no Named through, and
 * 'd : Dog := @value->As(T)' in a Kennel<T : Animal> lost the check against the
 * instance's type argument. A cast to a class the conversion's class is a child
 * of ('p : Puppy := a->As(Dog)') is shown by the conversion's check, and is
 * replaced as before; so is a cast on the receiver of a call, which is checked
 * before the call.
 ****************************/
void ContextAnalyzer::KeepWrittenTarget(Expression* expression, const std::wstring &to_name)
{
  if(!HasCastTarget(expression) || expression->GetWrittenToClass() || expression->GetWrittenToLibraryClass()) {
    return;
  }

  Expression* last = expression;
  while(last->GetMethodCall()) {
    last = last->GetMethodCall();
  }
  Type* written = last->GetCastType();
  if(!written || written->GetType() != CLASS_TYPE || written->GetDimension() != 0) {
    return;
  }

  const std::wstring target_name = expression->GetToClass() ? expression->GetToClass()->GetName() : expression->GetToLibraryClass()->GetName();
  if(target_name == to_name) {
    return;
  }

  if(!written->HasGenerics() && TypeParameterName(written).empty()) {
    Class* to_class = SearchProgramClasses(to_name);
    LibraryClass* to_lib_class = to_class ? nullptr : SearchLibraryClasses(to_name, program->GetLibUses(current_class->GetFileName()));
    if((to_class || to_lib_class) && ValidDownCast(target_name, to_class, to_lib_class)) {
      return;
    }
  }

  expression->SetWrittenTarget(expression->GetToClass(), expression->GetToLibraryClass(), expression->GetToType());
  // (the conversion's target is then the only one of the two kinds)
  expression->SetToClass(nullptr);
  expression->SetToLibraryClass(nullptr);
}

void ContextAnalyzer::AnalyzeClassCast(Type* left, Type* right, Expression* expression, bool generic_check, const int depth)
{
  // this will be cause upstream
  if((left && left->GetType() != CLASS_TYPE) || (right && right->GetType() != CLASS_TYPE)) {
    return;
  }

  // a jagged array's row type (#1246) is no class: two row types are the same
  // type exactly when they name the same rows
  if((left && IsRowTypeName(left->GetName())) || (right && IsRowTypeName(right->GetName()))) {
    if(left && right) {
      ResolveClassEnumType(left);
      ResolveClassEnumType(right);
      if(left->GetName() != right->GetName()) {
        ProcessError(expression, L"Invalid cast between jagged array types: '" + FormatTypeString(left->GetName().substr(1)) +
                     L"[]' and '" + FormatTypeString(right->GetName().substr(1)) + L"[]'");
      }
    }
    return;
  }

  Class* left_class = nullptr;
  LibraryEnum* left_lib_enum = nullptr;
  LibraryClass* left_lib_class = nullptr;
  // the type the cast names, before a type parameter is taken as its bound: the
  // emitter records the type arguments it gives a generic class beside the cast
  // (IntermediateEmitter::CastTypeTerm)
  Type* const whole_left = left;

  if(left && right) {
    if(current_class->HasGenerics() || left->HasGenerics() || right->HasGenerics()) {
      CheckGenericEqualTypes(left, right, expression);
    }

    if(current_class->HasGenerics()) {
      Class* left_tmp = current_class->GetGenericClass(left->GetName());
      if(left_tmp && left_tmp->HasGenericInterface()) {
        left = left_tmp->GetGenericInterface();
      }

      Class* right_tmp = current_class->GetGenericClass(right->GetName());
      if(right_tmp && right_tmp->HasGenericInterface()) {
        right = right_tmp->GetGenericInterface();
      }
    }
  }

  //
  // program enum
  //
  Enum* left_enum = GetExpressionEnum(left, expression, depth + 1);
  if(right && left_enum) {
    // program
    Enum* right_enum = SearchProgramEnums(right->GetName());
    if(right_enum) {
      if(left_enum->GetName() != right_enum->GetName()) {
        const std::wstring left_str = FormatTypeString(left->GetName());
        const std::wstring right_str = FormatTypeString(right->GetName());
        ProcessError(expression, L"Invalid cast between enums: '" + left_str + L"' and '" + right_str + L"'");
      }
    }
    // library
    else if(right && SearchLibraryEnums(right->GetName(), program->GetLibUses(current_class->GetFileName()))) {
      LibraryEnum* right_lib_enum = SearchLibraryEnums(right->GetName(), program->GetLibUses(current_class->GetFileName()));
      if(right_lib_enum && (left_enum->GetName() != right_lib_enum->GetName())) {
        const std::wstring left_str = FormatTypeString(left->GetName());
        const std::wstring right_str = FormatTypeString(right->GetName());
        ProcessError(expression, L"Invalid cast between enums: '" + left_str + L"' and '" + right_str + L"'");
      }
    }
    else {
      ProcessError(expression, L"Invalid cast between enum and class");
    }
  }
  //
  // program class
  //
  else if(left && right && (left_class = SearchProgramClasses(left->GetName()))) {
    // program and generic
    Class* right_class = SearchProgramClasses(right->GetName());
    if(!right_class) {
      right_class = current_class->GetGenericClass(right->GetName());
    }
    if(right_class) {
      // downcast
      if(ValidDownCast(left_class->GetName(), right_class, nullptr)) {
        left_class->SetCalled(true);
        right_class->SetCalled(true);
        if(left_class->IsInterface() && !generic_check && !HasCastTarget(expression)) {
          expression->SetToClass(left_class);
          expression->SetToType(whole_left);
        }
        return;
      }
      // upcast
      else if(right_class->IsInterface() || ValidUpCast(left_class->GetName(), right_class)) {
        KeepWrittenTarget(expression, left_class->GetName());
        expression->SetToClass(left_class);
        expression->SetToType(whole_left);
        left_class->SetCalled(true);
        right_class->SetCalled(true);
        return;
      }
      // A value of one of this class's type parameters, written as a cast:
      // 'x := @v->As(Cat)' in a Cell<T>. The parameter is no class, so the
      // cast was "between classes 'Cat' and 'T'", though '@v->As(Cat)->Lives()'
      // was taken. Checked at run time, as a cast of a Base is.
      else if(IsWrittenParameterCast(left, right, expression)) {
        expression->SetToClass(left_class);
        expression->SetToType(whole_left);
        left_class->SetCalled(true);
        return;
      }
      // invalid cast
      else {
        expression->SetToClass(left_class);
        expression->SetToType(whole_left);
        ProcessError(expression, L"Invalid cast between classes: '" +
                     FormatTypeString(left->GetName()) + L"' and '" +
                     FormatTypeString(right->GetName()) + L"'");
      }
    }
    // library
    else if(SearchLibraryClasses(right->GetName(), program->GetLibUses(current_class->GetFileName()))) {
      LibraryClass* right_lib_class = SearchLibraryClasses(right->GetName(), program->GetLibUses(current_class->GetFileName()));
      // downcast
      if(ValidDownCast(left_class->GetName(), nullptr, right_lib_class)) {
        if(left_class->IsInterface() && !generic_check && !HasCastTarget(expression)) {
          expression->SetToClass(left_class);
          expression->SetToType(whole_left);
        }
        return;
      }
      // upcast
      else if(right_lib_class && (right_lib_class->IsInterface() || ValidUpCast(left_class->GetName(), right_lib_class))) {
        KeepWrittenTarget(expression, left_class->GetName());
        expression->SetToClass(left_class);
        expression->SetToType(whole_left);
        return;
      }
      // invalid cast
      else {
        expression->SetToClass(left_class);
        expression->SetToType(whole_left);
        ProcessError(expression, L"Invalid cast between classes: '" +
                     FormatTypeString(left->GetName()) + L"' and '" +
                     FormatTypeString(right->GetName()) + L"'");
      }
    }
    else {
      ProcessError(expression, L"Invalid cast between class, enum or return type");
    }
  }
  //
  // generic class
  //
  else if(left && right && (left_class = current_class->GetGenericClass(left->GetName()))) {
    // program
    Class* right_class = current_class->GetGenericClass(right->GetName());
    if(right_class) {
      if(left->GetName() == right->GetName()) {
        return;
      }
      else {
        ProcessError(expression, L"Invalid cast between generics: '" +
                     FormatTypeString(left->GetName()) + L"' and '" +
                     FormatTypeString(right->GetName()) + L"'");
      }
    }
    else {
      ProcessError(expression, L"Invalid cast between generic: '" +
                   FormatTypeString(left->GetName()) + L"' and class/enum '" +
                   FormatTypeString(right->GetName()) + L"'");
    }
  }
  //
  // enum library
  //
  else if(left && right && (left_lib_enum = SearchLibraryEnums(left->GetName(), program->GetLibUses(current_class->GetFileName())))) {
    // program
    Enum* right_enum = SearchProgramEnums(right->GetName());
    if(right_enum) {
      if(left_lib_enum->GetName() != right_enum->GetName()) {
        const std::wstring left_str = FormatTypeString(left_lib_enum->GetName());
        const std::wstring right_str = FormatTypeString(right_enum->GetName());
        ProcessError(expression, L"Invalid cast between enums: '" + left_str + L"' and '" + right_str + L"'");
      }
    }
    // library
    else if(SearchLibraryEnums(right->GetName(), program->GetLibUses(current_class->GetFileName()))) {
      LibraryEnum* right_lib_enum = SearchLibraryEnums(right->GetName(), program->GetLibUses(current_class->GetFileName()));
      if(left_lib_enum->GetName() != right_lib_enum->GetName()) {
        const std::wstring left_str = FormatTypeString(left_lib_enum->GetName());
        const std::wstring right_str = FormatTypeString(right_lib_enum->GetName());
        ProcessError(expression, L"Invalid cast between enums: '" + left_str + L"' and '" + right_str + L"'");
      }
    }
    else {
      ProcessError(expression, L"Invalid cast between enum and class");
    }
  }
  //
  // class library
  //
  else if(left && right && (left_lib_class = SearchLibraryClasses(left->GetName(), program->GetLibUses(current_class->GetFileName())))) {
    // program and generic
    Class* right_class = SearchProgramClasses(right->GetName());
    if(!right_class) {
      right_class = current_class->GetGenericClass(right->GetName());
    }
    if(right_class) {
      // downcast
      if(ValidDownCast(left_lib_class->GetName(), right_class, nullptr)) {
        left_lib_class->SetCalled(true);
        right_class->SetCalled(true);
        if(left_lib_class->IsInterface() && !generic_check && !HasCastTarget(expression)) {
          expression->SetToLibraryClass(left_lib_class);
          expression->SetToType(whole_left);
        }
        return;
      }
      // upcast
      else if(right_class->IsInterface() || ValidUpCast(left_lib_class->GetName(), right_class)) {
        KeepWrittenTarget(expression, left_lib_class->GetName());
        expression->SetToLibraryClass(left_lib_class);
        expression->SetToType(whole_left);
        left_lib_class->SetCalled(true);
        right_class->SetCalled(true);
        return;
      }
      // (a value of one of this class's type parameters, written as a cast: see above)
      else if(IsWrittenParameterCast(left, right, expression)) {
        expression->SetToLibraryClass(left_lib_class);
        expression->SetToType(whole_left);
        left_lib_class->SetCalled(true);
        return;
      }
      // invalid cast
      else {
        ProcessError(expression, L"Invalid cast between classes: '" + FormatTypeString(left->GetName()) +
                     L"' and '" + FormatTypeString(right->GetName()) + L"'");
      }
    }
    // library
    else if(SearchLibraryClasses(right->GetName(), program->GetLibUses(current_class->GetFileName()))) {
      LibraryClass* right_lib_class = SearchLibraryClasses(right->GetName(), program->GetLibUses(current_class->GetFileName()));
      // downcast
      if(ValidDownCast(left_lib_class->GetName(), nullptr, right_lib_class)) {
        left_lib_class->SetCalled(true);
        right_lib_class->SetCalled(true);
        if(left_lib_class->IsInterface() && !generic_check && !HasCastTarget(expression)) {
          expression->SetToLibraryClass(left_lib_class);
          expression->SetToType(whole_left);
        }
        return;
      }
      // upcast
      else if(right_lib_class && (right_lib_class->IsInterface() || ValidUpCast(left_lib_class->GetName(), right_lib_class))) {
        KeepWrittenTarget(expression, left_lib_class->GetName());
        expression->SetToLibraryClass(left_lib_class);
        expression->SetToType(whole_left);
        left_lib_class->SetCalled(true);
        right_lib_class->SetCalled(true);
        return;
      }
      // downcast
      else if(right_lib_class) {
        ProcessError(expression, L"Invalid cast between classes: '" + left_lib_class->GetName() + L"' and '" + right_lib_class->GetName() + L"'");
      }
      else {
        ProcessError(expression, L"Invalid cast");
      }
    }
    else {
      ProcessError(expression, L"Invalid cast between class or enum: '" + FormatTypeString(left->GetName()) + L"' and '" + FormatTypeString(right->GetName()) + L"'");
    }
  }
  else {
    if(left) {
      // A name already reported as an undefined class does not need a second,
      // differently worded complaint about the same name (#cascade): the reader
      // has one mistake to fix, not two.
      if(undefined_classes.find(left->GetName()) == undefined_classes.end()) {
        ProcessError(expression, L"Unknown class cast type: '" + left->GetName() + L"'");
      }
    }
    else {
      ProcessError(expression, L"Invalid class, enum or method call context\n\tEnsure all required libraries have been included");
    }
  }
}

bool ContextAnalyzer::CheckGenericEqualTypes(Type* left, Type* right, Expression* expression, bool check_only, bool left_is_target)
{
  // is `sub` a subtype of (assignable to) `super`? equal types qualify.
  auto IsArgSubtype = [&](Type* sub, Type* super) -> bool {
    if(StructuralGenericEquals(sub, super)) {
      return true;
    }
    Class* sub_klass = nullptr; LibraryClass* sub_lib_klass = nullptr;
    if(GetProgramOrLibraryClass(sub, sub_klass, sub_lib_klass)) {
      // The same generic class is a subtype by its own type arguments, not by
      // its name: a Src<Cell<Dog>> was taken for a Src<Cell<Animal>>, and the
      // Cell read out of it then held a Cat.
      Class* super_klass = nullptr; LibraryClass* super_lib_klass = nullptr;
      if(GetProgramOrLibraryClass(super, super_klass, super_lib_klass) && super_klass == sub_klass &&
         super_lib_klass == sub_lib_klass && (sub->HasGenerics() || super->HasGenerics())) {
        return GenericArgumentsMayFit(super, sub, super_klass, super_lib_klass, nullptr, false);
      }
      // (a type parameter is its bounds' subtype, every one of them)
      return ValidDownCast(super->GetName(), sub_klass, sub_lib_klass) || OtherBoundMeets(sub, super->GetName());
    }
    return false;
  };

  // note, enums and consts checked elsewhere
  Class* left_klass = nullptr; LibraryClass* lib_left_klass = nullptr;
  if(!GetProgramOrLibraryClass(left, left_klass, lib_left_klass) && !current_class->GetGenericClass(left->GetName())) {
    return false;
  }

  // note, enums and consts checked elsewhere
  Class* right_klass = nullptr; LibraryClass* lib_right_klass = nullptr;
  if(!GetProgramOrLibraryClass(right, right_klass, lib_right_klass) && !current_class->GetGenericClass(right->GetName())) {
    return false;
  }

  if(left_klass == right_klass && lib_left_klass == lib_right_klass) {
    const std::vector<Type*> left_generic_types = left->GetGenerics();
    const std::vector<Type*> right_generic_types = right->GetGenerics();
    if(left_generic_types.size() != right_generic_types.size()) {
      if(check_only) {
        return false;
      }
      ProcessError(expression, L"Generic type argument count mismatch: '" + FormatGenericType(left) + L"' and '" + FormatGenericType(right) + L"'");
    }
    else {
      std::vector<Type*> right_concrete_types;

      for(size_t i = 0; i < right_generic_types.size(); ++i) {
        // process lhs
        Type* left_generic_type = left_generic_types[i];
        ResolveClassEnumType(left_generic_type);

        Class* left_generic_klass = nullptr; LibraryClass* lib_generic_left_klass = nullptr;
        if(GetProgramOrLibraryClass(left_generic_type, left_generic_klass, lib_generic_left_klass)) {
          if(left_generic_klass && left_generic_klass->HasGenericInterface()) {
            left_generic_type = left_generic_klass->GetGenericInterface();
          }
          else if(lib_generic_left_klass && lib_generic_left_klass->HasGenericInterface()) {
            left_generic_type = lib_generic_left_klass->GetGenericInterface();
          }
        }
        else {
          left_generic_klass = current_class->GetGenericClass(left_generic_type->GetName());
          if(left_generic_klass && left_generic_klass->HasGenericInterface()) {
            left_generic_type = left_generic_klass->GetGenericInterface();
          }
          else {
            left_generic_type = ResolveGenericType(left_generic_type, expression, left_klass, lib_left_klass);
          }
        }

        // process rhs
        Type* right_generic_type = right_generic_types[i];
        ResolveClassEnumType(right_generic_type);

        Class* right_generic_klass = nullptr; LibraryClass* lib_generic_right_klass = nullptr;
        if(GetProgramOrLibraryClass(right_generic_type, right_generic_klass, lib_generic_right_klass)) {
          if(right_generic_klass && right_generic_klass->HasGenericInterface()) {
            right_generic_type = right_generic_klass->GetGenericInterface();
          }
          else if(lib_generic_right_klass && lib_generic_right_klass->HasGenericInterface()) {
            right_generic_type = lib_generic_right_klass->GetGenericInterface();
          }
        }
        else {
          right_generic_klass = current_class->GetGenericClass(right_generic_type->GetName());
          if(right_generic_klass && right_generic_klass->HasGenericInterface()) {
            right_generic_type = right_generic_klass->GetGenericInterface();
          }
          else {
            right_generic_type = ResolveGenericType(right_generic_type, expression, left_klass, lib_left_klass);
          }
        }

        // Declaration-site variance: if the i-th type parameter of the (shared)
        // generic class is covariant ('out') or contravariant ('in'), accept a
        // subtype/supertype argument instead of requiring exact equality. The
        // target/source roles depend on which side is the assignment target.
        GenericVariance variance = GENERIC_INVARIANT;
        if(left_klass && i < left_klass->GetGenericClasses().size()) {
          variance = left_klass->GetGenericClasses()[i]->GetVariance();
        }
        else if(lib_left_klass && i < lib_left_klass->GetGenericClasses().size()) {
          variance = lib_left_klass->GetGenericClasses()[i]->GetVariance();
        }
        // an array is written to, so its elements' type arguments are the
        // same: a Src[]<Dog> passed as a Src[]<Animal> is given a Src<Cat>
        if(left->GetDimension() > 0 || right->GetDimension() > 0) {
          variance = GENERIC_INVARIANT;
        }
        if(variance != GENERIC_INVARIANT && left_generic_type->IsResolved()) {
          Type* target_arg = left_is_target ? left_generic_type : right_generic_type;
          Type* source_arg = left_is_target ? right_generic_type : left_generic_type;
          const bool variance_ok = (variance == GENERIC_COVARIANT)
              ? IsArgSubtype(source_arg, target_arg)   // out: source <: target
              : IsArgSubtype(target_arg, source_arg);  // in:  target <: source
          if(variance_ok) {
            continue;
          }
        }

        // Compare the resolved argument types by their (recursively-built) names.
        // This is the original, behavior-preserving comparison — the structural
        // rewrite regressed a real stdlib overload (openai), so the proven logic
        // is kept; only the user-facing diagnostic is modernized.
        std::wstring left_type_name = L'<' + left_generic_type->GetName();
        if(left_generic_type->HasGenerics()) {
          std::vector<Type*> left_generics = left_generic_type->GetGenerics();
          AppendGenericNames(left_type_name, left_generics);
        }
        left_type_name += L'>';

        std::wstring right_type_name = L'<' + right_generic_type->GetName();
        if(right_generic_type->HasGenerics()) {
          std::vector<Type*> right_generics = right_generic_type->GetGenerics();
          AppendGenericNames(right_type_name, right_generics);
        }
        right_type_name += L'>';

        // alternative mapping signature
        if(left_generic_type->IsResolved() && left_type_name != right_type_name) {
          right_type_name = L'<' + right_generic_type->GetName();
          if(right_generic_type->HasGenerics()) {
            Type* right_concrete_type = ResolveGenericType(left_generic_type, expression, right_klass, lib_right_klass);
            right_concrete_types.push_back(right_concrete_type);
            std::vector<Type*> right_generic_concrete_types = right_concrete_type->GetGenerics();
            AppendGenericNames(right_type_name, right_generic_concrete_types);
          }
          right_type_name += L'>';

          if(left_type_name != right_type_name) {
            if(check_only) {
              return false;
            }
            ProcessError(expression, L"Incompatible generic type arguments: '" + FormatGenericType(left) + L"' and '" + FormatGenericType(right) + L"'");
          }
          else {
            // The mapping gives the right side the left side's own type
            // arguments, for a right side that still names type parameters
            // ('Vector<T>'). It made any two sets of them equal, written out
            // or not: a Map<String, Vector<String>> was passed for, assigned
            // to and returned as a Map<String, Vector<IntRef>>, and the
            // IntRef read out of it was a String. Two type arguments that are
            // both classes are therefore compared, at every depth
            // (GenericArgumentMayFit); a type parameter still fits anything.
            Type* target_arg = left_is_target ? left_generic_type : right_generic_type;
            Type* source_arg = left_is_target ? right_generic_type : left_generic_type;
            if(!GenericArgumentMayFit(target_arg, source_arg, variance, nullptr)) {
              if(check_only) {
                return false;
              }
              ProcessError(expression, L"Incompatible generic type arguments: '" + FormatGenericType(left) + L"' and '" + FormatGenericType(right) + L"'");
            }
          }
        }
      }
    }
  }

  return true;
}

/****************************
 * Analyzes a declaration
 ****************************/
void ContextAnalyzer::AnalyzeDeclaration(Declaration * declaration, Class* klass, const int depth, bool with_value)
{
  ResolveSiteScope site_scope(resolve_site, declaration);
  SymbolEntry* entry = declaration->GetEntry();
  if(entry) {
    if(entry->GetType()) {
      // '@v : T<Dog>': a type parameter is not a generic class
      const std::wstring with_arguments = TypeParameterWithArguments(entry->GetType(), klass);
      if(!with_arguments.empty()) {
        ProcessError(entry, L"Type parameter '" + with_arguments + L"' takes no type arguments");
      }
      else if(!PlainClassWithArguments(entry->GetType()).empty()) {
        ProcessError(entry, L"Class '" + FormatTypeString(PlainClassWithArguments(entry->GetType())) + L"' takes no type arguments");
      }
      // One static is shared by every use of the class, whatever its type
      // arguments: a '@@last : static : T' set through a Cell<Cat> was read
      // through a Cell<Dog> as a Dog.
      else if(!entry->IsStatic() && klass == current_class && current_method &&
              entry->GetName().compare(0, current_method->GetName().size() + 1, current_method->GetName() + L':') == 0 &&
              FunctionUsesClassParameter(entry->GetType(), entry)) {
        // reported
      }
      else if(entry->IsStatic() && klass) {
        const std::wstring parameter = ClassTypeParameterIn(entry->GetType(), klass);
        if(!parameter.empty()) {
          ProcessError(entry, L"A static variable is shared by every '" + FormatTypeString(klass->GetName()) +
                       L"', whatever its type arguments: its type cannot use the type parameter '" + parameter + L"'");
        }
      }
    }

    // load entry
    if(!entry->IsLoaded()) {
      const size_t offset = entry->GetName().find(L':');
      if(offset != std::wstring::npos) {
        const std::wstring short_name = entry->GetName().substr(0, offset);
        if(HasProgramOrLibraryClass(short_name)) {
          entry->WasLoaded();
        }
      }
    }

    if(entry->GetType() && entry->GetType()->GetType() == CLASS_TYPE) {
      // resolve declaration type
      Type* type = entry->GetType();
      if(!ResolveClassEnumType(type, klass)) {
        ProcessError(entry, L"Undefined class or enum: '" + FormatTypeString(type->GetName()) + L"'\n\tIf generic ensure concrete types are properly defined.");
      }

      ValidateConcrete(type, type, declaration, depth, klass);
    }
    else if(entry->GetType() && entry->GetType()->GetType() == FUNC_TYPE) {
      // resolve function name
      Type* type = entry->GetType();
      AnalyzeVariableFunctionParameters(type, entry, klass);
      const std::wstring encoded_name = L"m." + EncodeFunctionType(type->GetFunctionParameters(), type->GetFunctionReturn());
#ifdef _DEBUG
      GetLogger() << L"Encoded function declaration: |" << encoded_name << L"|" << std::endl;
#endif
      type->SetName(encoded_name);
      // the generic classes it names are held to their parameters, as a
      // declaration of one is: 'f : (Tagged<Dog>) ~ Int'
      ValidateFunctionConcretes(type, declaration, depth, klass);
    }

    Statement* statement = declaration->GetAssignment();
    if(entry->IsStatic()) {
      if(current_method) {
        ProcessError(entry, L"Static variables can only be declared at class scope");
      }

      if(statement) {
        ProcessError(entry, L"Variables cannot be initialized at class scope");
      }
    }

    if(!entry->IsLocal() && statement) {
      ProcessError(entry, L"Variables cannot be initialized at class scope");
    }

    // A value given at class scope has been refused above. It is not analyzed: there is no
    // method to analyze it in, and the analysis of an assignment reads the current method
    // (obc ended with a segmentation fault on 'keys : Vector<String> := Vector->New();'
    // written between two methods).
    if(statement && with_value && (current_method || entry->IsLocal())) {
      entry->WasLoaded();
      AnalyzeStatement(statement, depth);
    }
  }
  else {
    ProcessError(declaration, L"Undefined variable entry");
  }
}

/****************************
 * Analyzes a declaration
 ****************************/
void ContextAnalyzer::AnalyzeExpressions(ExpressionList* parameters, const int depth)
{
  std::vector<Expression*> expressions = parameters->GetExpressions();

  for(size_t i = 0; i < expressions.size(); ++i) {
    Expression* expression = expressions[i];
    if(expression->GetExpressionType() == METHOD_CALL_EXPR) {
      Expression* wrapped = WrapMethodReferenceInFuncRef(expression, nullptr, depth);
      if(wrapped != expression) {
        parameters->SetExpression(wrapped, i);
        expression = wrapped;
      }
    }
    AnalyzeExpression(expression, depth);
    if(expression->GetPreviousExpression() && expression->GetPreviousExpression()->GetExpressionType() == STR_CONCAT_EXPR) {
      parameters->SetExpression(expression->GetPreviousExpression(), i);
    }
  }
}

/********************************
 * Encodes a function definition
 ********************************/
std::wstring ContextAnalyzer::EncodeFunctionReference(ExpressionList* calling_params, [[maybe_unused]] const int depth)
{
  std::wstring encoded_name;
  std::vector<Expression*> expressions = calling_params->GetExpressions();
  for(size_t i = 0; i < expressions.size(); ++i) {
    if(expressions[i]->GetExpressionType() == VAR_EXPR) {
      Variable* variable = static_cast<Variable*>(expressions[i]);
      if(variable->GetName() == BOOL_CLASS_ID) {
        encoded_name += L'l';
        variable->SetEvalType(TypeFactory::Instance()->MakeType(BOOLEAN_TYPE), true);
      }
      else if(variable->GetName() == BYTE_CLASS_ID) {
        encoded_name += L'b';
        variable->SetEvalType(TypeFactory::Instance()->MakeType(BYTE_TYPE), true);
      }
      else if(variable->GetName() == INT_CLASS_ID) {
        encoded_name += L'i';
        variable->SetEvalType(TypeFactory::Instance()->MakeType(INT_TYPE), true);
      }
      else if(variable->GetName() == FLOAT_CLASS_ID) {
        encoded_name += L'f';
        variable->SetEvalType(TypeFactory::Instance()->MakeType(FLOAT_TYPE), true);
      }
      else if(variable->GetName() == CHAR_CLASS_ID) {
        encoded_name += L'c';
        variable->SetEvalType(TypeFactory::Instance()->MakeType(CHAR_TYPE), true);
      }
      else if(variable->GetName() == NIL_CLASS_ID) {
        encoded_name += L'n';
        variable->SetEvalType(TypeFactory::Instance()->MakeType(NIL_TYPE), true);
      }
      else if(variable->GetName() == VAR_CLASS_ID) {
        encoded_name += L'v';
        variable->SetEvalType(TypeFactory::Instance()->MakeType(VAR_TYPE), true);
      }
      // a function type written in the reference itself, `Ap((Int) ~ Int)`:
      // the parser left the type on a marker variable (#1183)
      else if(variable->GetName() == FUNC_TYPE_MARKER && variable->GetEvalType() &&
              variable->GetEvalType()->GetType() == FUNC_TYPE) {
        Type* func_type = variable->GetEvalType();
        encoded_name += L"m." + EncodeFunctionType(func_type->GetFunctionParameters(), func_type->GetFunctionReturn());
      }
      // function type encoded by MapLambdaDeclarations ("m.(i,)~i"); an
      // identifier can never start with "m." so this cannot shadow a class
      else if(variable->GetName().compare(0, 2, L"m.") == 0) {
        encoded_name += variable->GetName();
        Type* func_type = TypeParser::ParseType(variable->GetName());
        if(func_type) {
          variable->SetEvalType(func_type, true);
        }
      }
      else {
        encoded_name += L"o.";
        // search program
        const std::wstring klass_name = variable->GetName();
        Class* klass = program->GetClass(klass_name);
        if(!klass) {
          std::vector<std::wstring> uses = program->GetLibUses(current_class->GetFileName());
          for(size_t i = 0; !klass && i < uses.size(); ++i) {
            klass = program->GetClass(uses[i] + L"." + klass_name);
          }
        }
        // check class
        if(klass) {
          encoded_name += klass->GetName();
          variable->SetEvalType(TypeFactory::Instance()->MakeType(CLASS_TYPE, klass->GetName()), true);
        }
        // search libraries
        else {
          LibraryClass* lib_klass = SearchLibraryClasses(klass_name, program->GetLibUses(current_class->GetFileName()));
          if(lib_klass) {
            encoded_name += lib_klass->GetName();
            variable->SetEvalType(TypeFactory::Instance()->MakeType(CLASS_TYPE, lib_klass->GetName()), true);
          }
          else {
            encoded_name += variable->GetName();
            variable->SetEvalType(TypeFactory::Instance()->MakeType(CLASS_TYPE, variable->GetName()), true);
          }
        }
        // The parameter's type arguments, '<A|B<C>>' by full name, as the
        // method's signature has them. They were written '|A', as the source
        // spelled them, which no signature holds: 'First(Vector<Thing>) ~ Thing'
        // looked up 'First:o.Collection.Vector|Thing,' and was undefined.
        if(variable->HasConcreteTypes()) {
          variable->GetEvalType()->SetGenerics(variable->GetConcreteTypes());
          encoded_name += EncodeFunctionGenerics(variable->GetEvalType());
        }
      }

      // dimension
      if(variable->GetIndices()) {
        std::vector<Expression*> indices = variable->GetIndices()->GetExpressions();
        variable->GetEvalType()->SetDimension((int)indices.size());
        for(size_t j = 0; j < indices.size(); ++j) {
          encoded_name += L'*';
        }
      }

      encoded_name += L',';
    }
    else if(expressions[i]->GetExpressionType() == METHOD_CALL_EXPR && static_cast<MethodCall*>(expressions[i])->GetCallType() == ENUM_CALL) {
      MethodCall* mthd_call = static_cast<MethodCall*>(expressions[i]);

      std::wstring klass_name = mthd_call->GetVariableName();
      Class* klass = nullptr; LibraryClass* lib_klass = nullptr;
      if(GetProgramOrLibraryClass(klass_name, klass, lib_klass)) {
        if(klass) {
          klass_name = klass->GetName();
        }
        else if(lib_klass) {
          klass_name = lib_klass->GetName();
        }
      }

      encoded_name += L"o.";
      encoded_name += klass_name;
      encoded_name += L'#';
      encoded_name += mthd_call->GetMethodName();
      encoded_name += L',';
    }
    else {
      // induce error condition
      encoded_name += L'#';
    }
  }

  return encoded_name;
}

/****************************
 * Encodes a function type
 ****************************/
std::wstring ContextAnalyzer::EncodeFunctionGenerics(Type* type)
{
  if(!type || type->GetType() != CLASS_TYPE || !type->HasGenerics()) {
    return L"";
  }

  std::wstring name = L"<";
  const std::vector<Type*> generic_types = type->GetGenerics();
  for(size_t i = 0; i < generic_types.size(); ++i) {
    Type* generic_type = generic_types[i];
    // a class's own type parameter is written as itself, as a signature has
    // it; any other argument by the full name of its class
    if(generic_type->GetType() == CLASS_TYPE && !(current_class && current_class->GetGenericClass(generic_type->GetName())) &&
       generic_type->GetClassGeneric().empty()) {
      ResolveClassEnumType(generic_type);
    }
    name += generic_type->GetClassGeneric().empty() ? generic_type->GetName() : generic_type->GetClassGeneric();
    name += EncodeFunctionGenerics(generic_type);
    if(i + 1 < generic_types.size()) {
      name += L'|';
    }
  }
  name += L'>';

  return name;
}

std::wstring ContextAnalyzer::EncodeFunctionType(std::vector<Type*> func_params, Type* func_rtrn) {
  std::wstring encoded_name = L"(";
  for(size_t i = 0; i < func_params.size(); ++i) {
    // encode params, with their type arguments: a method's signature has
    // them ('o.Collection.Vector<Thing>'), and a function type is matched to
    // one by this text
    encoded_name += EncodeType(func_params[i]);
    encoded_name += EncodeFunctionGenerics(func_params[i]);

    // encode dimension
    for(int j = 0; j < func_params[i]->GetDimension(); ++j) {
      encoded_name += L'*';
    }
    encoded_name += L',';
  }

  // encode return
  encoded_name += L")~";
  encoded_name += EncodeType(func_rtrn);
  encoded_name += EncodeFunctionGenerics(func_rtrn);
  // encode dimension
  for(int i = 0; func_rtrn && i < func_rtrn->GetDimension(); ++i) {
    encoded_name += L'*';
  }

  return encoded_name;
}

/****************************
 * Encodes a method call
 ****************************/
std::wstring ContextAnalyzer::EncodeMethodCall(ExpressionList* calling_params, const int depth)
{
  std::wstring encoded_name;
  std::vector<Expression*> expressions = calling_params->GetExpressions();
  for(size_t i = 0; i < expressions.size(); ++i) {
    Expression* expression = expressions[i];
    while(expression->GetMethodCall()) {
      AnalyzeExpressionMethodCall(expression, depth + 1);
      expression = expression->GetMethodCall();
    }

    Type* type;
    if(expression->GetCastType()) {
      type = expression->GetCastType();
    }
    else {
      type = expression->GetEvalType();
    }

    if(type) {
      // encode params
      encoded_name += EncodeType(type);

      // encode dimension
      for(int j = 0; !IsScalar(expression) && j < type->GetDimension(); ++j) {
        encoded_name += L'*';
      }
      encoded_name += L',';
    }
  }

  return encoded_name;
}

bool ContextAnalyzer::IsScalar(Expression* expression, bool check_last /*= true*/)
{
  while(check_last && expression->GetMethodCall()) {
    expression = expression->GetMethodCall();
  }

  Type* type;
  if(expression->GetCastType() && !(expression->GetEvalType() && expression->GetEvalType()->GetDimension() > 0) ) {
    type = expression->GetCastType();
  }
  else {
    type = expression->GetEvalType();
  }

  if(type && type->GetDimension() > 0) {
    ExpressionList* indices = nullptr;
    if(expression->GetExpressionType() == VAR_EXPR) {
      // a jagged array's row is an array value (#1246)
      if(static_cast<Variable*>(expression)->IsRowValue()) {
        return false;
      }
      indices = static_cast<Variable*>(expression)->GetIndices();
    }
    else if(expression->GetExpressionType() == METHOD_CALL_EXPR) {
      // 'GetItems()[0]' subscripts the call's result, so the expression is
      // scalar exactly when the call carries indices.
      indices = static_cast<MethodCall*>(expression)->GetCallIndices();
    }
    else if(expression->GetExpressionType() == STAT_ARY_EXPR) {
      indices = static_cast<StaticArray*>(expression)->GetIndices();
    }
    else {
      return false;
    }

    return indices != nullptr;
  }

  return true;
}

/****************************
 * True for an expression whose value is a whole array: a variable or a call's
 * result that has a dimension and no subscript, a jagged array's row, an
 * array literal, or a '?:' or a 'match'/'select' value that yields one of
 * these. An element ('a[i]', 'Items()[i]') and anything computed from one are
 * a single value, although their type still carries the dimension.
 *
 * Every kind of expression that can yield an array has to be named here: one
 * that is not is taken for a value, and `values[t ? left : right]` with two
 * Int[] compiled, the chosen array's address used as the index.
 ****************************/
bool ContextAnalyzer::IsWholeArray(Expression* expression)
{
  if(!expression) {
    return false;
  }

  while(expression->GetMethodCall()) {
    expression = expression->GetMethodCall();
  }

  switch(expression->GetExpressionType()) {
  case VAR_EXPR:
  case METHOD_CALL_EXPR:
    return !IsScalar(expression, false);

  case STAT_ARY_EXPR:
    return !static_cast<StaticArray*>(expression)->GetIndices();

  case COND_EXPR: {
    // AnalyzeConditional gives the conditional the dimension of the value its
    // branches yield: none for 't ? a[0] : b[1]', the arrays' for 't ? a : b'
    Type* eval_type = expression->GetEvalType();
    return eval_type && eval_type->GetDimension() > 0;
  }

  case STMT_SEQ_EXPR:
    // a 'match' or 'select' used as a value: what its arms left
    return IsWholeArray(static_cast<SequenceExpression*>(expression)->GetValue());

  default:
    return false;
  }
}

bool ContextAnalyzer::IsBooleanExpression(Expression* expression)
{
  while(expression->GetMethodCall()) {
    expression = expression->GetMethodCall();
  }

  Type* eval_type = expression->GetEvalType();
  if(eval_type && eval_type->GetType() == BOOLEAN_TYPE) {
    // An array of Bool is not a boolean -- unless it has been subscripted, in
    // which case the result is a scalar even though the eval type still carries
    // the array's dimension. The dimension test used to be applied to variables
    // only, so a method call returning Bool[] counted as a boolean and
    // `if(obj->Predict(x) = Nil)` was rejected as a boolean operation with a
    // non-boolean operand, while the same comparison on Float[], or on a Bool[]
    // held in a local, was accepted. A call carries its subscript separately
    // from a variable's, so both are gathered here.
    ExpressionList* indices = nullptr;
    if(expression->GetExpressionType() == VAR_EXPR) {
      indices = static_cast<Variable*>(expression)->GetIndices();
    }
    else if(expression->GetExpressionType() == METHOD_CALL_EXPR) {
      indices = static_cast<MethodCall*>(expression)->GetCallIndices();
    }

    return !eval_type->GetDimension() || indices;
  }

  return false;
}

bool ContextAnalyzer::IsEnumExpression(Expression* expression)
{
  while(expression->GetMethodCall()) {
    expression = expression->GetMethodCall();
  }
  Type* eval_type = expression->GetEvalType();
  if(eval_type) {
    if(eval_type->GetType() == CLASS_TYPE) {
      // program
      if(program->GetEnum(eval_type->GetName())) {
        return true;
      }
      // library
      if(SearchLibraryEnums(eval_type->GetName(), program->GetLibUses())) {
        return true;
      }
    }
  }

  return false;
}

// A value converted to a number, 'm->As(Int)': the conversion is of the value an expression
// ends in, not of the receiver of its last call
bool ContextAnalyzer::IsNumberConversion(Expression* expression)
{
  while(expression->GetMethodCall()) {
    expression = expression->GetMethodCall();
  }

  Type* cast_type = expression->GetCastType();
  if(!cast_type || cast_type->GetDimension() != 0 || IsReceiverCast(expression)) {
    return false;
  }

  switch(cast_type->GetType()) {
  case BYTE_TYPE:
  case CHAR_TYPE:
  case INT_TYPE:
  case FLOAT_TYPE:
    return true;

  default:
    return false;
  }
}

// An integer or character literal used as a select label: nothing may be called
// on it (the call was ignored and the literal's own value used), and it cannot
// label a select on a string, whose labels are compared by hash.
void ContextAnalyzer::CheckSelectIntegerLabel(Expression* expression, bool is_str_select)
{
  if(expression->GetMethodCall()) {
    ProcessError(expression, L"A select label must be a constant: a literal with nothing called on it");
  }
  else if(is_str_select) {
    ProcessError(expression, L"Integer label in a select on a string");
  }
}

// A string literal whose text is all there is to it: nothing interpolated and
// nothing called on it, so its hash is known while compiling.
bool ContextAnalyzer::IsStringConstant(Expression* expression)
{
  if(expression->GetExpressionType() != CHAR_STR_EXPR || expression->GetMethodCall()) {
    return false;
  }

  const std::vector<CharacterStringSegment*> segments = static_cast<CharacterString*>(expression)->GetSegments();
  for(size_t i = 0; i < segments.size(); ++i) {
    if(segments[i]->GetType() != STRING) {
      return false;
    }
  }

  return true;
}

bool ContextAnalyzer::IsIntegerExpression(Expression* expression)
{
  while(expression->GetMethodCall()) {
    expression = expression->GetMethodCall();
  }

  Type* eval_type;
  if(expression->GetCastType()) {
    eval_type = expression->GetCastType();
  }
  else {
    eval_type = expression->GetEvalType();
  }

  if(eval_type) {
    // integer types
    if(eval_type->GetType() == INT_TYPE ||
       eval_type->GetType() == CHAR_TYPE ||
       eval_type->GetType() == BYTE_TYPE) {
      return true;
    }
    // enum types
    if(eval_type->GetType() == CLASS_TYPE) {
      // program
      if(SearchProgramEnums(eval_type->GetName())) {
        return true;
      }
      // library
      if(SearchLibraryEnums(eval_type->GetName(), program->GetLibUses())) {
        return true;
      }
    }
  }

  return false;
}

bool ContextAnalyzer::DuplicateParentEntries(SymbolEntry* entry, Class* klass)
{
  if(klass->GetParent() && klass->GetParent()->GetSymbolTable() && (!entry->IsLocal() || entry->IsStatic())) {
    Class* parent = klass->GetParent();
    do {
      size_t offset = entry->GetName().find(L':');
      if(offset != std::wstring::npos) {
        ++offset;
        const std::wstring short_name = entry->GetName().substr(offset, entry->GetName().size() - offset);
        const std::wstring lookup = parent->GetName() + L':' + short_name;
        SymbolEntry * parent_entry = parent->GetSymbolTable()->GetEntry(lookup);
        if(parent_entry) {
          return true;
        }
      }
      // update
      parent = parent->GetParent();
    } while(parent);
  }

  return false;
}

bool ContextAnalyzer::DuplicateCaseItem(const std::map<INT64_VALUE, StatementList*>& label_statements, INT64_VALUE value)
{
  std::map<INT64_VALUE, StatementList*>::const_iterator result = label_statements.find(value);
  if(result != label_statements.end()) {
    return true;
  }

  return false;
}

bool ContextAnalyzer::InvalidStatic(MethodCall* method_call, Method* method)
{
  // no calling method (class-scope analysis) means no instance to call on; the
  // sibling overload returns true for an unqualified instance call here too
  if(!current_method) {
    return !method_call->GetEntry() && !method_call->GetVariable() && !method->IsStatic() &&
           method->GetMethodType() != NEW_PUBLIC_METHOD && method->GetMethodType() != NEW_PRIVATE_METHOD;
  }

  // same class, calling method static and called method not static,
  // called method not new, called method not from a variable
  if(current_method->IsStatic() && !method->IsStatic() &&
     method->GetMethodType() != NEW_PUBLIC_METHOD && method->GetMethodType() != NEW_PRIVATE_METHOD) {
    // a receiver captured by a lambda is loaded from closure memory, so an
    // instance call on it is valid even though the lambda itself is static
    SymbolEntry* entry = method_call->HasNoVariableReceiver() ? nullptr : GetEntry(method_call->GetVariableName());
    if(entry && (entry->IsLocal() || entry->IsStatic() || entry->IsClosureEntry())) {
      return false;
    }

    Variable* variable = method_call->GetVariable();
    if(variable) {
      entry = variable->GetEntry();
      if(entry && (entry->IsLocal() || entry->IsStatic() || entry->IsClosureEntry())) {
        return false;
      }
    }

    return true;
  }
  else if(!method_call->GetEntry() && !method_call->GetVariable() && !method->IsStatic() &&
          method->GetMethodType() != NEW_PUBLIC_METHOD && method->GetMethodType() != NEW_PRIVATE_METHOD) {
    Class* method_class = method->GetClass();
    Class* parent = current_method->GetClass();
    while(parent) {
      if(method_class == parent) {
        return false;
      }
      // update
      parent = parent->GetParent();
    }

    return true;
  }

  return false;
}

bool ContextAnalyzer::InvalidStatic(MethodCall* method_call, LibraryMethod* lib_method)
{
  const bool not_variable = !method_call->GetVariable() && !method_call->GetEntry();
  const bool not_static_prev = !lib_method->IsStatic() && !method_call->GetPreviousExpression();
  const bool not_new = lib_method->GetMethodType() != NEW_PUBLIC_METHOD && lib_method->GetMethodType() != NEW_PRIVATE_METHOD;
  if(!not_variable || !not_static_prev || !not_new) {
    return false;
  }

  // An unqualified call of an instance method is a call on self. From an
  // instance method of a class that inherits the method from a library class
  // -- 'GetName()' in a Thread's Run() -- that is valid, as the program-class
  // overload above has it; this overload never looked at the calling method,
  // so it rejected every such call. From a function, or a lambda (which does
  // not capture self), there is no instance to call it on.
  if(!current_method || current_method->IsStatic() || !current_class) {
    return true;
  }

  const std::wstring& lib_class_name = lib_method->GetLibraryClass()->GetName();
  LibraryClass* lib_parent = nullptr;
  // the program classes' chain ends at the first library parent
  for(Class* parent = current_class; parent && !lib_parent; parent = parent->GetParent()) {
    lib_parent = parent->GetLibraryParent();
  }

  const std::vector<std::wstring>& uses = program->GetLibUses(current_class->GetFileName());
  for(int guard = 0; lib_parent && guard < 256; ++guard) {
    if(lib_parent->GetName() == lib_class_name) {
      return false;
    }

    const std::wstring& parent_name = lib_parent->GetParentName();
    LibraryClass* next = parent_name.empty() ? nullptr : linker->SearchClassLibraries(parent_name, uses);
    lib_parent = next != lib_parent ? next : nullptr;
  }

  return true;
}

SymbolEntry* ContextAnalyzer::GetEntry(std::wstring name, bool is_parent)
{
  if(current_table) {
    // check locally
    SymbolEntry* entry = current_table->GetEntry(current_method->GetName() + L':' + name);
    if(!is_parent && entry) {
      return entry;
    }
    else {
      // check class
      SymbolTable* table = symbol_table->GetSymbolTable(current_class->GetName());
      entry = table->GetEntry(current_class->GetName() + L':' + name);
      if(!is_parent && entry) {
        return entry;
      }
      else {
        // check parents
        entry = nullptr;
        const std::wstring& bundle_name = bundle->GetName();
        Class* parent;
        if(bundle_name.size() > 0) {
          parent = bundle->GetClass(bundle_name + L"." + current_class->GetParentName());
        }
        else {
          parent = bundle->GetClass(current_class->GetParentName());
        }
        while(parent && !entry) {
          SymbolTable* table = symbol_table->GetSymbolTable(parent->GetName());
          entry = table->GetEntry(parent->GetName() + L':' + name);
          if(entry) {
            return entry;
          }
          // get next parent
          if(bundle_name.size() > 0) {
            parent = bundle->GetClass(bundle_name + L"." + parent->GetParentName());
          }
          else {
            parent = bundle->GetClass(parent->GetParentName());
          }
        }
      }
    }
  }

  return nullptr;
}

/****************************
 * Resolves a name inside a lambda body to its closure copy, creating the copy if
 * this is the first reference. Copies are made lazily by AnalyzeVariable and are
 * registered in the class table under <lambdaMethod>:<var>, where GetEntry never
 * looks, so a site that resolves a name directly must fall back to this before
 * reporting it undefined: lookup alone misses a copy that exists, and misses
 * outright when this reference is the one that should create it (#865, #866).
 * Returns nullptr when the name is not captured by the enclosing lambdas.
 ****************************/
SymbolEntry* ContextAnalyzer::ResolveCapturedVariable(const std::wstring& name, ParseNode* node, const int depth)
{
  if(!capture_lambda || capture_frames.empty() || !ResolveCaptureEntry(name, capture_frames.size() - 1)) {
    return nullptr;
  }

  Variable* variable = TreeFactory::Instance()->MakeVariable(node->GetFileName(), node->GetLineNumber(),
                                                             node->GetLinePosition(), name);
  AnalyzeVariable(variable, depth + 1);
  SymbolEntry* entry = variable->GetEntry();
  return entry && entry->IsClosureEntry() ? entry : nullptr;
}

/****************************
 * Resolves a variable captured by the lambda in capture_frames[frame_index]:
 * a local or parameter of the method the lambda is written in, or -- when that
 * method is itself a lambda body -- a variable of an enclosing scope, captured
 * into each enclosing lambda's closure on the way in. Closure copies live in the
 * class table, not the lambda method's own table, so looking only in that table
 * missed them and a nested lambda re-declared the name as an untyped Var local
 * ("Invalid operation using classes: Var and Int").
 ****************************/
SymbolEntry* ContextAnalyzer::ResolveCaptureEntry(const std::wstring& name, size_t frame_index)
{
  const CaptureFrame& frame = capture_frames[frame_index];
  if(!frame.method || !frame.table) {
    return nullptr;
  }

  SymbolEntry* entry = frame.table->GetEntry(frame.method->GetName() + L':' + name);
  if(entry || !frame.method->IsLambda() || frame_index == 0) {
    return entry;
  }

  // frame.method is the body of the enclosing lambda
  const CaptureFrame& outer = capture_frames[frame_index - 1];
  if(!outer.lambda || outer.lambda->GetMethod() != frame.method) {
    return nullptr;
  }

  SymbolEntry* outer_capture = ResolveCaptureEntry(name, frame_index - 1);
  if(!outer_capture) {
    return nullptr;
  }
  outer_capture->WasLoaded();

  SymbolEntry* copy_entry = outer.lambda->GetClosure(outer_capture);
  if(!copy_entry) {
    const std::wstring var_scope_name = frame.method->GetName() + L':' + name;
    copy_entry = TreeFactory::Instance()->MakeSymbolEntry(var_scope_name, outer_capture->GetType(), false, false);
    copy_entry->SetClosureEntry();
    // as in AnalyzeVariable: what is captured of a 'ref' parameter is its cell (#1243)
    copy_entry->SetReference(outer_capture->IsReference());
    symbol_table->GetSymbolTable(current_class->GetName())->AddEntry(copy_entry, true);
    outer.lambda->AddClosure(copy_entry, outer_capture);
  }

  return copy_entry;
}

/****************************
 * A lambda written in an instance method may read and write the instance's fields
 * (@x) and name the instance (@self). It captures the instance it was created in
 * as one more closure value, the way it captures a local; a field is then loaded
 * through that copy, so a write is a write to the field, not to a copy of it, and
 * a later read sees it. Returns false (the caller reports the usual error) when
 * the use is not inside a lambda directly in an instance method; a lambda inside
 * a lambda does not capture the instance.
 ****************************/
bool ContextAnalyzer::CaptureLambdaSelf(Variable* variable, SymbolEntry* entry)
{
  if(!current_method || !current_method->IsLambda() || !capture_lambda || capture_frames.size() != 1) {
    return false;
  }

  Method* enclosing = capture_frames[0].method;
  if(!enclosing || enclosing->IsStatic() || enclosing->IsLambda() ||
     entry->IsLocal() || entry->IsStatic() || entry->IsClosureEntry()) {
    return false;
  }

  SymbolEntry* self_entry = entry->IsSelf() ? entry : GetEntry(SELF_ID);
  if(!self_entry || !self_entry->IsSelf()) {
    return false;
  }
  self_entry->WasLoaded();

  SymbolEntry* copy_entry = capture_lambda->GetClosure(self_entry);
  if(!copy_entry) {
    copy_entry = TreeFactory::Instance()->MakeSymbolEntry(current_method->GetName() + L':' + SELF_ID, self_entry->GetType(), false, false);
    copy_entry->SetClosureEntry();
    symbol_table->GetSymbolTable(current_class->GetName())->AddEntry(copy_entry, true);
    capture_lambda->AddClosure(copy_entry, self_entry);
  }

  if(entry->IsSelf()) {
    variable->SetTypes(copy_entry->GetType());
    variable->SetEntry(copy_entry);
    copy_entry->AddVariable(variable);
  }
  else {
    variable->SetLambdaSelf(copy_entry);
  }

  return true;
}

SymbolEntry* ContextAnalyzer::GetEntry(MethodCall* method_call, const std::wstring& variable_name, int depth)
{
  SymbolEntry* entry;
  if(method_call->GetVariable()) {
    Variable* variable = method_call->GetVariable();
    AnalyzeVariable(variable, depth);
    entry = variable->GetEntry();
  }
  else if(method_call->HasNoVariableReceiver()) {
    entry = nullptr;   // a class by its place in the syntax, or no receiver: no variable of that name is meant
  }
  else {
    entry = GetEntry(variable_name);
    if(entry) {
      method_call->SetEntry(entry);
    }
  }

  return entry;
}

Type* ContextAnalyzer::GetExpressionType(Expression* expression, int depth)
{
  Type* type = nullptr;

  MethodCall* mthd_call = expression->GetMethodCall();
  // An enum or consts item with a call on it, 'Tone->LOW->Pow(3)' or 'Tone->LOW->ToString()', is what
  // its last call returns. Typed as the item, '[Tone->LOW->Pow(3), 1]' was refused as a mix of an
  // enum and a number. (The call after an item holds the item: AnalyzeEnumCall.)
  bool is_item_call = false;
  for(MethodCall* link = mthd_call; link && !is_item_call; link = link->GetMethodCall()) {
    is_item_call = link->GetCallType() != ENUM_CALL && (link->GetEnumItem() || link->GetLibraryEnumItem());
  }
  // ('v->TypeOf(C)->ToString()' is typed by the end of its chain, as any other)
  if(expression->GetExpressionType() == METHOD_CALL_EXPR && !is_item_call &&
     static_cast<MethodCall*>(expression)->GetCallType() == ENUM_CALL && !(mthd_call && expression->GetTypeOf())) {
    // favor casts
    if(expression->GetCastType()) {
      type = expression->GetCastType();
    }
    else {
      type = expression->GetEvalType();
    }
  }
  else if(mthd_call) {
    do {
      AnalyzeExpressionMethodCall(mthd_call, depth + 1);

      // favor a cast on the call itself. A cast on the RECEIVER (`u->As(IntRef)`,
      // parsed as a cast of 'u') says what the call is made on, not what it
      // returns: typing `u->As(IntRef)->Get()` as IntRef made `+ 1` unbox the Int
      // result a second time -- a field load through an integer, a crash in
      // every mode -- and rejected `u->As(IntRef)->Get()->ToString()` as an
      // invalid cast.
      // `s->ToUpper()->TypeOf(String)` is a Bool, whatever ToUpper returns: typed
      // as a String, `b->PrintLine()` called String:PrintLine on the Bool (a crash)
      if(mthd_call->GetTypeOf()) {
        type = TypeFactory::Instance()->MakeType(BOOLEAN_TYPE);
      }
      else if(mthd_call->GetCastType() && !IsReceiverCast(mthd_call)) {
        type = mthd_call->GetCastType();
      }
      else {
        type = mthd_call->GetEvalType();
      }

      mthd_call = mthd_call->GetMethodCall();
    }
    while(mthd_call);
  }
  else {
    // favor casts
    if(expression->GetCastType()) {
      type = expression->GetCastType();
    }
    else {
      type = expression->GetEvalType();
    }
  }

  // An element, 'dogs[0]', 'Dogs()[0]' or '[a, b][0]', is one value. The type
  // on the node is the array's, dimension and all, and every reader that did
  // not ask IsScalar took the element for an array: an overload was ranked or
  // refused as for an array, a type parameter bound as to one.
  if(type && type->GetDimension() > 0) {
    Expression* last = expression;
    while(last->GetMethodCall()) {
      last = last->GetMethodCall();
    }
    if(type == last->GetEvalType() && IsScalar(last, false)) {
      type = TypeFactory::Instance()->MakeType(type);
      type->SetDimension(0);
    }
  }

  return type;
}

bool ContextAnalyzer::ValidDownCast(const std::wstring& cls_name, Class* class_tmp, LibraryClass* lib_class_tmp)
{
  if(cls_name == L"System.Base") {
    return true;
  }

  while(class_tmp || lib_class_tmp) {
    // get cast name
    std::wstring cast_name;
    std::vector<std::wstring> interface_names;
    if(class_tmp) {
      cast_name = class_tmp->GetName();
      interface_names = class_tmp->GetInterfaceNames();
    }
    else if(lib_class_tmp) {
      cast_name = lib_class_tmp->GetName();
      interface_names = lib_class_tmp->GetInterfaceNames();
    }

    // parent cast
    if(cls_name == cast_name) {
      return true;
    }

    // interface cast
    for(size_t i = 0; i < interface_names.size(); ++i) {
      Class* klass = SearchProgramClasses(interface_names[i]);
      if(klass && klass->GetName() == cls_name) {
        return true;
      }
      else {
        LibraryClass* lib_klass = SearchLibraryClasses(interface_names[i], program->GetLibUses());
        if(lib_klass && lib_klass->GetName() == cls_name) {
          return true;
        }
      }
    }

    // update
    if(class_tmp) {
      if(class_tmp->GetParent()) {
        class_tmp = class_tmp->GetParent();
        lib_class_tmp = nullptr;
      }
      else {
        lib_class_tmp = class_tmp->GetLibraryParent();
        class_tmp = nullptr;
      }

    }
    // library parent
    else {
      lib_class_tmp = SearchLibraryClasses(lib_class_tmp->GetParentName(), program->GetLibUses());
      class_tmp = nullptr;
    }
  }

  return false;
}

bool ContextAnalyzer::ValidUpCast(const std::wstring& to, Class* from_klass)
{
  if(from_klass->GetName() == L"System.Base") {
    return true;
  }

  // parent cast
  if(to == from_klass->GetName()) {
    return true;
  }

  // interface cast
  std::vector<std::wstring> interface_names = from_klass->GetInterfaceNames();
  for(size_t i = 0; i < interface_names.size(); ++i) {
    Class* klass = SearchProgramClasses(interface_names[i]);
    if(klass && klass->GetName() == to) {
      return true;
    }
    else {
      LibraryClass* lib_klass = SearchLibraryClasses(interface_names[i], program->GetLibUses());
      if(lib_klass && lib_klass->GetName() == to) {
        return true;
      }
    }
  }

  // updates
  std::vector<Class*> children = from_klass->GetChildren();
  for(size_t i = 0; i < children.size(); ++i) {
    if(ValidUpCast(to, children[i])) {
      return true;
    }
  }

  return false;
}

bool ContextAnalyzer::ValidUpCast(const std::wstring& to, LibraryClass* from_klass)
{
  if(from_klass->GetName() == L"System.Base") {
    return true;
  }

  // parent cast
  if(to == from_klass->GetName()) {
    return true;
  }

  // interface cast
  std::vector<std::wstring> interface_names = from_klass->GetInterfaceNames();
  for(size_t i = 0; i < interface_names.size(); ++i) {
    Class* klass = SearchProgramClasses(interface_names[i]);
    if(klass && klass->GetName() == to) {
      return true;
    }
    else {
      LibraryClass* lib_klass = SearchLibraryClasses(interface_names[i], program->GetLibUses());
      if(lib_klass && lib_klass->GetName() == to) {
        return true;
      }
    }
  }

  // The target's own ancestors. The lists below hold this class's children in
  // its OWN library and its direct children in the program, so a class derived
  // from it in another library was not found, and 'model->As(Other.EchoModel)'
  // was "Invalid cast between classes" though EchoModel is a Model.
  {
    Class* to_klass = program->GetClass(to);
    LibraryClass* to_lib_klass = to_klass ? nullptr : linker->SearchClassLibraries(to, program->GetLibUses());
    while(to_klass || to_lib_klass) {
      if((to_klass ? to_klass->GetName() : to_lib_klass->GetName()) == from_klass->GetName()) {
        return true;
      }

      if(to_klass) {
        to_lib_klass = to_klass->GetParent() ? nullptr : to_klass->GetLibraryParent();
        to_klass = to_klass->GetParent();
      }
      else {
        const std::wstring parent_name = to_lib_klass->GetParentName();
        to_lib_klass = parent_name.empty() || parent_name == to_lib_klass->GetName() ? nullptr :
          linker->SearchClassLibraries(parent_name, program->GetLibUses());
      }
    }
  }

  // program updates
  std::vector<LibraryClass*> children = from_klass->GetLibraryChildren();
  for(size_t i = 0; i < children.size(); ++i) {
    if(ValidUpCast(to, children[i])) {
      return true;
    }
  }

  // library updates
  std::vector<ParseNode*> lib_children = from_klass->GetChildren();
  for(size_t i = 0; i < lib_children.size(); ++i) {
    if(ValidUpCast(to, static_cast<Class*>(lib_children[i]))) {
      return true;
    }
  }

  return false;
}

bool ContextAnalyzer::GetProgramOrLibraryClass(const std::wstring &cls_name, Class*& klass, LibraryClass*& lib_klass)
{
  klass = SearchProgramClasses(cls_name);
  if(klass) {
    return true;
  }

  lib_klass = SearchLibraryClasses(cls_name, program->GetLibUses(current_class->GetFileName()));
  if(lib_klass) {
    return true;
  }

  return false;
}

bool ContextAnalyzer::GetProgramOrLibraryClass(Type* type, Class*& klass, LibraryClass*& lib_klass)
{
  Class* cls_ptr = static_cast<Class*>(type->GetClassPtr());
  if(cls_ptr) {
    klass = cls_ptr;
    return true;
  }

  LibraryClass* lib_cls_ptr = static_cast<LibraryClass*>(type->GetLibraryClassPtr());
  if(lib_cls_ptr) {
    lib_klass = lib_cls_ptr;
    return true;
  }

  std::wstring type_name = type->GetName();
  if(type_name.empty()) {
    switch(type->GetType()) {
    case BOOLEAN_TYPE:
      type_name = L"System.$Bool";
      break;

    case BYTE_TYPE:
      type_name = L"System.$Byte";
      break;

    case CHAR_TYPE:
      type_name = L"System.$Char";
      break;

    case INT_TYPE:
      type_name = L"System.$Int";
      break;

    case FLOAT_TYPE:
      type_name = L"System.$Float";
      break;

    default:
      break;
    }

    type->SetName(type_name);
  }

  if(GetProgramOrLibraryClass(type_name, klass, lib_klass)) {
    if(klass) {
      type->SetName(klass->GetName());
      type->SetClassPtr(klass);
      type->SetResolved(true);
    }
    else {
      type->SetName(lib_klass->GetName());
      type->SetLibraryClassPtr(lib_klass);
      type->SetResolved(true);
    }

    return true;
  }

  return false;
}

std::wstring ContextAnalyzer::GetProgramOrLibraryClassName(const std::wstring& n)
{
  Class* klass = nullptr; LibraryClass* lib_klass = nullptr;
  if(GetProgramOrLibraryClass(n, klass, lib_klass)) {
    if(klass) {
      return klass->GetName();
    }
    else {
      return lib_klass->GetName();
    }
  }

  return n;
}

// the type arguments of a resolved type, '<A|B<C>>', as Method::EncodeGenerics
// writes them in a signature; empty when the type has none
std::wstring ContextAnalyzer::EncodeResolvedGenerics(Type* type)
{
  if(!type || !type->HasGenerics()) {
    return L"";
  }

  std::wstring name = L"<";
  const std::vector<Type*> generic_types = type->GetGenerics();
  for(size_t i = 0; i < generic_types.size(); ++i) {
    Type* generic_type = generic_types[i];
    ResolveClassEnumType(generic_type);
    name += generic_type->GetName();
    name += EncodeResolvedGenerics(generic_type);
    if(i + 1 < generic_types.size()) {
      name += L'|';
    }
  }
  name += L'>';

  return name;
}

const std::wstring ContextAnalyzer::EncodeType(Type* type)
{
  std::wstring encoded_name;

  if(type) {
    switch(type->GetType()) {
    case BOOLEAN_TYPE:
      encoded_name += 'l';
      break;

    case BYTE_TYPE:
      encoded_name += 'b';
      break;

    case INT_TYPE:
      encoded_name += 'i';
      break;

    case FLOAT_TYPE:
      encoded_name += 'f';
      break;

    case CHAR_TYPE:
      encoded_name += 'c';
      break;

    case NIL_TYPE:
      encoded_name += 'n';
      break;

    case VAR_TYPE:
      encoded_name += 'v';
      break;

    case ALIAS_TYPE:
      break;

    case CLASS_TYPE: {
      encoded_name += L"o.";

      // search program and libraries
      Class* klass = nullptr; LibraryClass* lib_klass = nullptr;
      if(GetProgramOrLibraryClass(type, klass, lib_klass)) {
        if(klass) {
          encoded_name += klass->GetName();
        }
        else {
          encoded_name += lib_klass->GetName();
        }
      }
      else {
        encoded_name += type->GetName();
      }
    }
      break;

    case FUNC_TYPE:
      if(type->GetName().size() == 0) {
        type->SetName(EncodeFunctionType(type->GetFunctionParameters(), type->GetFunctionReturn()));
      }
      // Function types are encoded "m.(...)~R" everywhere else (method
      // signatures, library signatures, declaration names), but a nameless
      // function type -- a function-typed parameter of a function type -- was
      // named here without the prefix. A call through a variable of type
      // ((Int) ~ Int, Int) ~ Int then compared "(i,)~i" against the argument's
      // "m.(i,)~i" and was reported undefined.
      if(type->GetName().compare(0, 2, L"m.") != 0) {
        encoded_name += L"m.";
      }
      encoded_name += type->GetName();
      break;
    }
  }

  return encoded_name;
}

/****************************
 * Whether a type names a type parameter of the class being analyzed, and not
 * one of the class whose scope it is being resolved in
 ****************************/
bool ContextAnalyzer::IsCallerTypeParameter(Type* type, Class* context_klass)
{
  return current_class && current_class != context_klass && type && type->GetType() == CLASS_TYPE &&
    !context_klass->GetGenericClass(type->GetName()) && current_class->GetGenericClass(type->GetName());
}

bool ContextAnalyzer::ResolveClassEnumType(Type* type, Class* context_klass)
{
   // a callee's declarations, checked from its caller, resolve in the callee's
   // bundle. In the caller's, a callee's 'Take(s : Shape)' in bundle B became
   // the 'Shape' of whichever bundle the program's uses listed first.
   OtherClassScope other_scope(skip_use_check, bundle, OtherClassBundle(context_klass));
   // a jagged array's row type, '$String[]': resolve the class it is built on,
   // so '$String[]' and '$System.String[]' are one type (#1246)
   if(IsRowTypeName(type->GetName())) {
     int levels = 0;
     const std::wstring base = RowTypeBase(type->GetName(), levels);
     if(base == L"Bool" || base == L"Byte" || base == L"Char" || base == L"Int" || base == L"Float") {
       type->SetResolved(true);
       return true;
     }
     Type* base_type = TypeFactory::Instance()->MakeType(CLASS_TYPE, base);
     if(!ResolveClassEnumType(base_type, context_klass)) {
       return false;
     }
     type->SetName(RowTypeName(base_type->GetName(), levels));
     type->SetResolved(true);
     return true;
   }

   if(type->IsResolved()) {
      auto is_resloved = true;

      auto generic_types = type->GetGenerics();
      for(size_t i = 0; is_resloved && i < generic_types.size(); ++i) {
         auto generic_type = generic_types[i];
         if(!generic_type->IsResolved()) {
            is_resloved = false;
         }
      }

      if(is_resloved) {
         return true;
      }
   }

   Class* klass = SearchProgramClasses(type->GetName());
   if(klass) {
      // concreate generic types
      auto generic_types = type->GetGenerics();
      for(auto& generic_type : generic_types) {
         Class* check_klass = nullptr; LibraryClass* check_lib_klass = nullptr;
         if(!GetProgramOrLibraryClass(generic_type, check_klass, check_lib_klass) && !context_klass->GetGenericClass(generic_type->GetName()) && !type->HasGeneric(generic_type) &&
            !IsCallerTypeParameter(generic_type, context_klass)) {
            return false;
         }

         if(!ResolveClassEnumType(generic_type, context_klass)) {
            return false;
         }
      }

      klass->SetCalled(true);
      type->SetName(klass->GetName());
      type->SetResolved(true);
      return true;
   }

   LibraryClass* lib_klass = SearchLibraryClasses(type->GetName(), program->GetLibUses());
   if(lib_klass) {
      // concreate generic types
      auto generic_types = type->GetGenerics();
      for(auto& generic_type : generic_types) {
         Class* check_klass = nullptr; LibraryClass* check_lib_klass = nullptr;
         if(!GetProgramOrLibraryClass(generic_type, check_klass, check_lib_klass) && !context_klass->GetGenericClass(generic_type->GetName()) && !type->HasGeneric(generic_type) &&
            !IsCallerTypeParameter(generic_type, context_klass)) {
            return false;
         }

         if(!ResolveClassEnumType(generic_type, context_klass)) {
            return false;
         }
      }

      lib_klass->SetCalled(true);
      type->SetName(lib_klass->GetName());
      type->SetResolved(true);
      return true;
   }

   // A type argument written where another class is called names the type
   // parameters of the class it is written in: 'Duo->New(@v, x)<T, Dog>' in a
   // 'G<T>' has its result resolved in Duo's scope, where 'T' is nothing
   // ("Undefined class or enum: 'Duo'").
   if(IsCallerTypeParameter(type, context_klass)) {
      context_klass = current_class;
   }

   // class defined generics
   if(context_klass->HasGenerics()) {
      klass = context_klass->GetGenericClass(type->GetName());
      if(klass) {
         if(klass->HasGenericInterface()) {
            Type* inf_type = klass->GetGenericInterface();
            // a bound that is a type parameter, 'S<T : T>' or 'S<T : U, U : T>', is no class (AnalyzeGenerics
            // says so), and following it went round until the stack ran out
            if(!current_class->GetGenericClass(inf_type->GetName()) && ResolveClassEnumType(inf_type)) {
               // keep the parameter's name: the rename is in place, on the
               // declaration a caller later maps to its type argument
               if(type->GetClassGeneric().empty()) {
                  type->SetClassGeneric(type->GetName());
               }
               type->SetName(inf_type->GetName());
               type->SetResolved(true);
               return true;
            }
         }
         else {
            type->SetName(type->GetName());
            type->SetResolved(true);
            return true;
         }
      }
   }

   // the class's own enum, or its nearest parent's, before a used one
   const std::wstring scoped_name = SearchScopedEnumName(type->GetName(), context_klass);
   if(!scoped_name.empty()) {
      type->SetName(scoped_name);
      type->SetResolved(true);
      return true;
   }

   Enum* eenum = SearchProgramEnums(type->GetName());
   if(eenum) {
      // the enum's own name, as the class and library branches do: 'Defs.ColumnType'
      // is 'ColumnType', and a class enum found through its class's use,
      // 'Type', is 'System.Time.DatePart#Type'
      type->SetName(eenum->GetName());
      type->SetResolved(true);
      return true;
   }
   else {
      eenum = SearchProgramEnums(context_klass->GetName() + L"#" + type->GetName());
      if(eenum) {
         type->SetName(context_klass->GetName() + L"#" + type->GetName());
         type->SetResolved(true);
         return true;
      }
   }

   LibraryEnum* lib_eenum = SearchLibraryEnums(type->GetName(), program->GetLibUses());
   if(lib_eenum) {
      type->SetName(lib_eenum->GetName());
      type->SetResolved(true);
      return true;
   }
   else {
      lib_eenum = SearchLibraryEnums(type->GetName(), program->GetLibUses());
      if(lib_eenum) {
         type->SetName(lib_eenum->GetName());
         type->SetResolved(true);
         return true;
      }
   }

   return false;
}

std::wstring ContextAnalyzer::FormatTypeString(const std::wstring name)
{
  const size_t index = name.find(L'#');
  if(index != std::wstring::npos) {
    const std::wstring left = name.substr(0, index);
    const std::wstring right = name.substr(index + 1);
    if(left == right) {
      return left;
    }
    else {
      return ReplaceSubstring(name, L"#", L"->");
    }
  }

  return name;
}

bool ContextAnalyzer::IsClassEnumParameterMatch(Type* calling_type, Type* method_type)
{
  const std::wstring& from_klass_name = calling_type->GetName();

  LibraryClass* from_lib_klass = nullptr;
  Class* from_klass = SearchProgramClasses(from_klass_name);
  if(!from_klass && current_class->HasGenerics()) {
    from_klass = current_class->GetGenericClass(from_klass_name);
  }

  if(!from_klass) {
    from_lib_klass = SearchLibraryClasses(from_klass_name, program->GetLibUses());
  }

  // resolve to class name
  std::wstring to_klass_name;
  Class* to_klass = SearchProgramClasses(method_type->GetName());
  if(!to_klass && current_class->HasGenerics()) {
    to_klass = current_class->GetGenericClass(method_type->GetName());
    if(to_klass) {
      to_klass_name = to_klass->GetName();
    }
  }

  if(!to_klass) {
    LibraryClass* to_lib_klass = SearchLibraryClasses(method_type->GetName(), program->GetLibUses());
    if(to_lib_klass) {
      to_klass_name = to_lib_klass->GetName();
    }
  }

  // check enum types
  if(!from_klass && !from_lib_klass) {
    Enum* from_enum = SearchProgramEnums(from_klass_name);
    LibraryEnum* from_lib_enum = SearchLibraryEnums(from_klass_name, program->GetLibUses());

    std::wstring to_enum_name;
    Enum* to_enum = SearchProgramEnums(method_type->GetName());
    if(to_enum) {
      to_enum_name = to_enum->GetName();
    }
    else {
      LibraryEnum* to_lib_enum = SearchLibraryEnums(method_type->GetName(), program->GetLibUses());
      if(to_lib_enum) {
        to_enum_name = to_lib_enum->GetName();
      }
    }

    // look for exact class match
    if(from_enum && from_enum->GetName() == to_enum_name) {
      return true;
    }

    // look for exact class library match
    if(from_lib_enum && from_lib_enum->GetName() == to_enum_name) {
      return true;
    }
  }
  else {
    // look for exact class match
    if(from_klass && from_klass->GetName() == to_klass_name) {
      return true;
    }

    // look for exact class library match
    if(from_lib_klass && from_lib_klass->GetName() == to_klass_name) {
      return true;
    }
  }

  return false;
}

void ContextAnalyzer::ResolveEnumCall(LibraryEnum* lib_eenum, const std::wstring& item_name, MethodCall* method_call)
{
  // item_name = method_call->GetMethodCall()->GetVariableName();
  LibraryEnumItem* lib_item = lib_eenum->GetItem(item_name);
  if(lib_item) {
    if(method_call->GetMethodCall()) {
      method_call->GetMethodCall()->SetLibraryEnumItem(lib_item, lib_eenum->GetName());
      method_call->SetEvalType(TypeFactory::Instance()->MakeType(CLASS_TYPE, lib_eenum->GetName()), false);
      method_call->GetMethodCall()->SetEvalType(method_call->GetEvalType(), false);
    }
    else {
      method_call->SetLibraryEnumItem(lib_item, lib_eenum->GetName());
      method_call->SetEvalType(TypeFactory::Instance()->MakeType(CLASS_TYPE, lib_eenum->GetName()), false);
    }
  }
  else {
    ProcessError(static_cast<Expression*>(method_call), L"Undefined enum item: '" + item_name + L"'");
  }
}

Enum* ContextAnalyzer::GetExpressionEnum(Type* type, Expression* expression, int depth)
{
  Enum* type_enum = nullptr;

  if(type) {
    type_enum = SearchProgramEnums(type->GetName());

    if(!type_enum) {
      type_enum = SearchProgramEnums(current_class->GetName() + L"#" + type->GetName());
      if(!type_enum && expression->GetCastType() && expression->GetMethodCall()) {
        while(expression->GetMethodCall()) {
          AnalyzeExpressionMethodCall(expression, depth + 1);
          expression = expression->GetMethodCall();
        }

        if(expression->GetEvalType()) {
          ResolveClassEnumType(expression->GetEvalType());
          type_enum = SearchProgramEnums(expression->GetEvalType()->GetName());
        }
      }
    }
  }

  return type_enum;
}

/****************************
 * The '+' at the left of a '+', or
 * nullptr. A parenthesised '+' with its
 * own call chain or cast, as in
 * `("<" + t)->Size() + 1`, is ONE
 * operand; flattening through it
 * dropped the chain.
 ****************************/
static CalculatedExpression* LeftAddition(Expression* expression)
{
  Expression* left = static_cast<CalculatedExpression*>(expression)->GetLeft();
  if(left && left->GetExpressionType() == ADD_EXPR && !left->GetMethodCall() && !left->GetCastType() && !left->GetTypeOf()) {
    return static_cast<CalculatedExpression*>(left);
  }

  return nullptr;
}

/****************************
 * The concatenation that a run of '+'
 * is, or nullptr for an addition. Its
 * first operand tells, and is analyzed
 * for it: once, so an addition leaves it
 * in 'probed_operand' for AnalyzeCalculation,
 * and the '+' at its left, which is no
 * concatenation either, in 'plain_addition'.
 ****************************/
StringConcat* ContextAnalyzer::AnalyzeStringConcat(Expression* expression, int depth) {
  if(expression->GetExpressionType() != ADD_EXPR) {
    return nullptr;
  }

  if(plain_addition == expression) {
    Expression* addition = LeftAddition(expression);
    plain_addition = addition != probed_operand ? addition : nullptr;
    return nullptr;
  }

  // (found before the first operand is analyzed: a concatenation there gives up its calls)
  Expression* left_addition = LeftAddition(expression);
  Expression* first = expression;
  while(Expression* addition = LeftAddition(first)) {
    first = addition;
  }
  first = static_cast<CalculatedExpression*>(first)->GetLeft();
  if(!first) {
    return nullptr;
  }
  AnalyzeExpression(first, depth + 1);

  StringConcat* str_concat = MakeStringConcat(expression, first, depth);
  if(!str_concat) {
    probed_operand = first;
    plain_addition = left_addition;
  }

  return str_concat;
}

/****************************
 * The concatenation of the operands of a
 * run of '+' whose first operand, which
 * has been analyzed, is a String. Not part
 * of AnalyzeStringConcat, which is on the
 * stack for every level of an expression
 * (see AnalyzeCalculationOperands).
 ****************************/
PARSER_NO_INLINE StringConcat* ContextAnalyzer::MakeStringConcat(Expression* expression, Expression* first, int depth) {
  Expression* calc_left_expr = first;
  Type* calc_left_type = nullptr;
  // `("<" + t)->ToUpper()->Size() + 1`: the left operand is a concatenation
  // whose chain ends in an Int, so this '+' is arithmetic, not a concatenation
  Expression* left_concat = calc_left_expr->GetPreviousExpression();
  if(left_concat && left_concat->GetExpressionType() == STR_CONCAT_EXPR) {
    calc_left_type = EffectiveStackType(left_concat);
    calc_left_expr = left_concat;
  }
  else {
    calc_left_type = GetExpressionType(calc_left_expr, depth + 1);
  }
  // (a String[] is not a String: 'names + 1' is refused with the other operations on arrays)
  if(!calc_left_type || calc_left_type->GetName() != L"System.String" || IsWholeArray(calc_left_expr)) {
    return nullptr;
  }

  std::list<Expression*> concat_exprs;
  for(Expression* addition = expression; addition != first; addition = static_cast<CalculatedExpression*>(addition)->GetLeft()) {
    concat_exprs.push_front(static_cast<CalculatedExpression*>(addition)->GetRight());
  }
  concat_exprs.push_front(calc_left_expr);

  std::unordered_map<Expression*, Method*> methods_to_string;
  std::unordered_map<Expression*, LibraryMethod*> lib_methods_to_string;

  for(std::list<Expression*>::iterator iter = concat_exprs.begin(); iter != concat_exprs.end(); ++iter) {
    Expression* concat_expr = *iter;
    // The leftmost operand was analyzed above, to learn whether this '+'
    // is a concatenation at all. Analyzing it again is not free: analysis
    // has side effects, and AnalyzeCharacterString appends interpolated
    // segments on every visit, so "{$a}" + b emitted the {$a} append twice
    // and printed AAB (#752). The right operands are visited once, here.
    if(concat_expr != calc_left_expr) {
      AnalyzeExpression(concat_expr, depth + 1);
      // a parenthesised concatenation is one operand, with its own chain or, 'a + (b + c)', without
      Expression* inner_concat = concat_expr->GetPreviousExpression();
      if(inner_concat && inner_concat->GetExpressionType() == STR_CONCAT_EXPR) {
        concat_expr = inner_concat;
        *iter = concat_expr;
      }
    }

    // what the operand pushes, i.e. the END of a call chain: `x->Abs()->ToString()`
    // is a String though its head is an Int (see EffectiveStackType)
    Type* concat_type = EffectiveStackType(concat_expr);
    if(concat_type) {
      if(IsWholeArray(concat_expr)) {
        ProcessError(concat_expr, L"An array cannot be joined to a String with '+'\n\tUse 'ToString()' for its text");
      }
      else if(concat_type->GetType() == NIL_TYPE) {
        ProcessError(concat_expr, L"Invalid operation '+' between types: System.String and Nil");
      }
      else if(concat_type->GetType() == CLASS_TYPE && concat_type->GetName() != L"System.String" && concat_type->GetName() != L"String") {
        const std::wstring cls_name = concat_type->GetName();
        // enum and consts values are Int: no ToString, appended as the integer
        if(HasProgramOrLibraryEnum(cls_name)) {
          continue;
        }
        Method* method = nullptr;
        LibraryMethod* lib_method = nullptr;
        if(!ResolveConcatToString(cls_name, method, lib_method)) {
          ProcessError(concat_expr, L"Class/enum variable does not have a 'ToString' method");
        }
        else if(method) {
          methods_to_string[concat_expr] = method;
        }
        else if(lib_method) {
          lib_methods_to_string[concat_expr] = lib_method;
        }
        else {
          ProcessError(concat_expr, L"Class/enum variable does not have a public 'ToString' method");
        }
      }
      else if(concat_type->GetType() == FUNC_TYPE) {
        ProcessError(concat_expr, L"Invalid function variable type");
      }
    }
  }

  // create temporary variable for concat of strings and variables
  StringConcat* str_concat = TreeFactory::Instance()->MakeStringConcat(std::move(concat_exprs), std::move(methods_to_string),
                                                                          std::move(lib_methods_to_string));
  Type * type = TypeFactory::Instance()->MakeType(CLASS_TYPE, L"System.String");
  // Each concatenation needs its OWN accumulator. EmitStringConcat lowers a
  // concatenation to "allocate a System.String, store it in this slot, then
  // for each part evaluate the part, load the slot and Append". A single slot
  // per method was therefore wrong the moment concatenations could nest: an
  // inner one (a call argument that is itself a concatenation, say) allocates
  // its own String, overwrites the slot the outer one is still accumulating
  // into, and the outer then appends into the inner's object. That silently
  // duplicated values and could drop an operand outright -- issue #746's
  // sibling, #750. Probe for an unused name so every node gets a fresh slot.
  const std::wstring scope_prefix = current_method->GetName() + L":#_add_concat_#";
  const std::wstring scope_name = scope_prefix + std::to_wstring(FirstFreeHiddenIndex(current_table, scope_prefix));

  SymbolEntry* entry = TreeFactory::Instance()->MakeSymbolEntry(scope_name, type, false, true);
  current_table->AddEntry(entry, true);
  str_concat->SetConcat(entry);
  // an error about it was reported at line -1
  str_concat->SetPlace(expression);

  return str_concat;
}

void ContextAnalyzer::AnalyzeCharacterStringVariable(SymbolEntry* entry, CharacterString* char_str, const InterpolationPlace& at, [[maybe_unused]] int depth)
{
#ifdef _DEBUG
  Debug(L"variable=|" + entry->GetName() + L"|", char_str->GetLineNumber(), depth + 1);
#endif
  if(InvalidStatic(entry)) {
    ProcessError(char_str, at, L"Cannot reference an instance variable from this context");
  }
  else {
    if(!entry->GetType() || entry->GetType()->GetDimension() > 0) {
      ProcessError(char_str, at, L"Invalid function variable type or dimension size");
    }
    else if(entry->GetType()->GetType() == CLASS_TYPE && entry->GetType()->GetName() != L"System.String" && entry->GetType()->GetName() != L"String") {
      const std::wstring cls_name = entry->GetType()->GetName();
      // enum and consts values are Int: no ToString, appended as the integer
      if(HasProgramOrLibraryEnum(cls_name)) {
        char_str->AddSegment(entry, static_cast<Method*>(nullptr));
        entry->WasLoaded();
        return;
      }
      Method* method = nullptr;
      LibraryMethod* lib_method = nullptr;
      if(!ResolveConcatToString(cls_name, method, lib_method)) {
        ProcessError(char_str, at, L"Class/enum variable does not have a 'ToString' method");
      }
      else if(method) {
        char_str->AddSegment(entry, method);
        entry->WasLoaded();
      }
      else if(lib_method) {
        char_str->AddSegment(entry, lib_method);
        entry->WasLoaded();
      }
      else {
        ProcessError(char_str, at, L"Class/enum variable does not have a public 'ToString' method");
      }
    }
    else if(entry->GetType()->GetType() == FUNC_TYPE) {
      ProcessError(char_str, at, L"Invalid function variable type");
    }
    else {
      char_str->AddSegment(entry);
    }
  }
}

/****************************
 * Check if token contains expression operators
 * (method call, array access, arithmetic/comparison/logical operators, etc.)
 ****************************/
bool ContextAnalyzer::IsComplexExpression(const std::wstring& token)
{
  // A method call / array access, or any operator expression (arithmetic,
  // comparison, logical). The operator set includes '-' and '>', so a method
  // accessor "->" is covered here too. Identifiers and '@fields' contain none
  // of these characters, so a bare variable like "i" or "@x" stays on the
  // simple-variable path.
  return token.find(L'(') != std::wstring::npos ||
         token.find(L'[') != std::wstring::npos ||
         token.find_first_of(L"+-*/%<>=&|^") != std::wstring::npos;
}

/****************************
 * Whether an interpolation token is a literal: a number (decimal, hex,
 * octal, binary or float), a character or string literal, or true/false
 ****************************/
bool ContextAnalyzer::IsInterpolatedLiteral(const std::wstring& token)
{
  if(token.empty()) {
    return false;
  }

  const wchar_t first = token[0];
  return (first >= L'0' && first <= L'9') || first == L'\'' || first == L'"' ||
    (first == L'\\' && token.size() > 1 && token[1] == L'"') ||
    token == L"true" || token == L"false";
}

/****************************
 * Analyzes a character string expression
 * (for interpolated method calls, array access, etc.)
 ****************************/
namespace {
  // An interpolated expression as an error quotes it. A long one (generated text, or the
  // thousands of parentheses of one refused for its nesting) used to be quoted whole,
  // and the reason after it was lost off the end of the line: the start is enough to
  // find it, and the error has the string's line and column.
  std::wstring InterpolationExcerpt(const std::wstring& text) {
    const size_t shown = 120;
    return text.size() <= shown ? text : text.substr(0, shown) + L"...";
  }
}

void ContextAnalyzer::AnalyzeCharacterStringExpression(const std::wstring& expr_text, CharacterString* char_str, const InterpolationPlace& at, int depth)
{
  const std::wstring shown = InterpolationExcerpt(expr_text);
#ifdef _DEBUG
  Debug(L"expression=|" + expr_text + L"|", char_str->GetLineNumber(), depth + 1);
#endif

  // Unescape quotes in the expression text (\" -> ")
  std::wstring unescaped_text;
  for(size_t i = 0; i < expr_text.size(); ++i) {
    if(expr_text[i] == L'\\' && i + 1 < expr_text.size() && expr_text[i + 1] == L'"') {
      unescaped_text += L'"';
      ++i;  // Skip the backslash, the " will be added
    }
    else {
      unescaped_text += expr_text[i];
    }
  }

  // Parse expression with current class context for function resolution
  std::wstring reason;
  Expression* expr = Parser::ParseExpressionText(unescaped_text, char_str->GetFileName(),
                                                  at.line, at.pos, current_class, &reason);
  if(!expr) {
    ProcessError(char_str, at, L"Invalid expression in string interpolation: '" + shown + L"'" +
                 (reason.empty() ? L"" : L"\n\t" + reason));
    return;
  }

  // Analyze the expression
  AnalyzeExpression(expr, depth + 1);

  // Check for errors during analysis. The type is what the expression PUSHES --
  // the end of a call chain: `{$o->Me()->Name()}` is a String though Me()
  // returns an object with no ToString, and was rejected for it.
  Type* eval_type = expr->GetEvalType() ? EffectiveStackType(expr) : nullptr;
  if(!eval_type) {
    ProcessError(char_str, at, L"Cannot determine type of expression: '" + shown + L"'");
    return;
  }

  // Check for Nil return type (compiler error)
  if(eval_type->GetType() == NIL_TYPE) {
    ProcessError(char_str, at, L"Expression cannot return Nil: '" + shown + L"'");
    return;
  }

  // A fully indexed array variable is its element: `{$s[1]}` and `{$m[i,j]}`
  // push a scalar, though a variable's eval type keeps the array's dimension
  // (the rest of the analyzer reads the indices, as AnalyzeRightCast does).
  // FEATURES.md documents array access here; it was rejected outright.
  if(expr->GetExpressionType() == VAR_EXPR && eval_type->GetDimension() > 0) {
    ExpressionList* indices = static_cast<Variable*>(expr)->GetIndices();
    if(indices && (int)indices->GetExpressions().size() == eval_type->GetDimension()) {
      eval_type = TypeFactory::Instance()->MakeType(eval_type);
      eval_type->SetDimension(0);
    }
  }

  // so is one of a call's result, '{$o->Items()[1]}'
  if(eval_type->GetDimension() > 0) {
    Expression* last = expr;
    while(last->GetMethodCall()) {
      last = last->GetMethodCall();
    }
    if(last->GetExpressionType() == METHOD_CALL_EXPR && !IsWholeArray(last)) {
      eval_type = TypeFactory::Instance()->MakeType(eval_type);
      eval_type->SetDimension(0);
    }
  }

  // Check for array type (not allowed)
  if(eval_type->GetDimension() > 0) {
    ProcessError(char_str, at, L"Invalid expression type or dimension size: '" + shown + L"'");
    return;
  }

  if(eval_type->GetType() == FUNC_TYPE) {
    ProcessError(char_str, at, L"A function value has no text: '" + shown + L"'");
    return;
  }

  // Find ToString if not String type
  Method* to_string_method = nullptr;
  LibraryMethod* to_string_lib_method = nullptr;

  // enum and consts values are Int: no ToString, appended as the integer
  if(eval_type->GetType() == CLASS_TYPE &&
     eval_type->GetName() != L"System.String" &&
     eval_type->GetName() != L"String" &&
     !HasProgramOrLibraryEnum(eval_type->GetName())) {
    const std::wstring cls_name = eval_type->GetName();
    Class* klass = SearchProgramClasses(cls_name);
    if(klass) {
      to_string_method = klass->GetMethod(cls_name + L":ToString:");
      if(!to_string_method || to_string_method->GetMethodType() == PRIVATE_METHOD) {
        ProcessError(char_str, at, L"Expression type does not have public 'ToString' method: '" + shown + L"'");
        return;
      }
    }
    else {
      LibraryClass* lib_klass = SearchLibraryClasses(cls_name, program->GetLibUses());
      if(lib_klass) {
        to_string_lib_method = lib_klass->GetMethod(cls_name + L":ToString:");
        if(!to_string_lib_method || to_string_lib_method->GetMethodType() == PRIVATE_METHOD) {
          ProcessError(char_str, at, L"Expression type does not have public 'ToString' method: '" + shown + L"'");
          return;
        }
      }
      else {
        ProcessError(char_str, at, L"Expression type does not have 'ToString' method: '" + shown + L"'");
        return;
      }
    }
  }

  // Add as EXPRESSION segment
  char_str->AddSegment(expr, to_string_method, to_string_lib_method);
}

namespace {
  // Parsed Python/.NET-style interpolation format spec, e.g. ".2", "05", "<10", "x".
  struct FormatSpec {
    bool valid = false;
    bool left_justify = false;   // '<' present ('>' or default is right-justify)
    bool zero_pad = false;       // leading '0' before the width
    bool has_width = false;
    int  width = 0;
    bool has_precision = false;
    int  precision = 0;
    wchar_t radix = 0;           // 'x' hex, 'b' binary, 0 = none
  };

  // Grammar: [ '<' | '>' ] [ '0' ] [ width ] [ '.' precision ]  |  'x'  |  'b'
  FormatSpec ParseFormatSpec(const std::wstring& spec_in) {
    FormatSpec fs;

    const size_t a = spec_in.find_first_not_of(L" \t");
    if(a == std::wstring::npos) {
      return fs;  // empty -> invalid
    }
    const size_t b = spec_in.find_last_not_of(L" \t");
    const std::wstring s = spec_in.substr(a, b - a + 1);

    // pure radix
    if(s == L"x" || s == L"X") { fs.radix = L'x'; fs.valid = true; return fs; }
    if(s == L"b" || s == L"B") { fs.radix = L'b'; fs.valid = true; return fs; }

    size_t i = 0;
    // alignment
    if(s[i] == L'<') { fs.left_justify = true; ++i; }
    else if(s[i] == L'>') { fs.left_justify = false; ++i; }
    // zero-pad flag (only meaningful with a width)
    if(i < s.size() && s[i] == L'0') { fs.zero_pad = true; ++i; }
    // width
    const size_t wstart = i;
    while(i < s.size() && s[i] >= L'0' && s[i] <= L'9') { ++i; }
    // A width or precision past an int is an invalid specifier, reported like
    // any other; std::stoi threw on one and ended obc.
    if(i > wstart) {
      fs.has_width = true;
      if(!objeck_parse::ToInt(s.substr(wstart, i - wstart), fs.width)) {
        return fs;
      }
    }
    // precision
    if(i < s.size() && s[i] == L'.') {
      ++i;
      const size_t pstart = i;
      while(i < s.size() && s[i] >= L'0' && s[i] <= L'9') { ++i; }
      if(i == pstart) { return fs; }   // '.' with no digits -> invalid
      fs.has_precision = true;
      if(!objeck_parse::ToInt(s.substr(pstart, i - pstart), fs.precision)) {
        return fs;
      }
    }

    // the whole spec must be consumed and carry at least a width or precision
    if(i != s.size() || (!fs.has_width && !fs.has_precision)) {
      return fs;
    }

    fs.valid = true;
    return fs;
  }
}

void ContextAnalyzer::AnalyzeInterpolatedToken(const std::wstring& token, CharacterString* char_str, const InterpolationPlace& at, int depth)
{
  std::wstring expr_part, spec_part;
  if(SplitFormatSpec(token, expr_part, spec_part)) {
    AnalyzeCharacterStringFormat(expr_part, spec_part, char_str, at, depth);
  }
  // A literal -- `{$0x1F}`, `{$42}`, `{$1.5}`, `{$'a'}`, `{$true}` -- is an
  // expression. No name starts with a digit or a quote, and true/false are
  // reserved, so this never takes a variable; it was looked up as one and
  // reported undefined, though `{$255:x}` and `{$-1}` already compiled.
  else if(IsComplexExpression(token) || IsInterpolatedLiteral(token)) {
    AnalyzeCharacterStringExpression(token, char_str, at, depth);
  }
  // A name of the compiler's ('prob$trace', 'agent$i', '#index#', '$mask') is not one a program can
  // write: the scanner refuses it in source text, and this text does not go through the scanner.
  else if(token.find_first_of(L"$#") != std::wstring::npos) {
    ProcessError(char_str, at, L"Undefined variable: '" + token + L"'");
  }
  else {
    SymbolEntry* entry = GetEntry(token);
    if(!entry) {
      // a variable captured by an enclosing lambda (#865)
      entry = ResolveCapturedVariable(token, char_str, depth);
    }
    if(entry) {
      AnalyzeCharacterStringVariable(entry, char_str, at, depth);
    }
    else {
      ProcessError(char_str, at, L"Undefined variable: '" + token + L"'");
    }
  }
}

/****************************
 * Splits an interpolation token into an expression and an optional format
 * specifier at a top-level ':'. A ':' inside parens/brackets/quotes, or one that
 * pairs with a ternary '?', is not a separator. Returns true if a spec was found.
 ****************************/
bool ContextAnalyzer::SplitFormatSpec(const std::wstring& token, std::wstring& expr_out, std::wstring& spec_out)
{
  int paren = 0, bracket = 0, ternary = 0;
  bool in_str = false, in_chr = false;

  for(size_t i = 0; i < token.size(); ++i) {
    const wchar_t c = token[i];

    if(in_str) {
      if(c == L'\\') { ++i; }
      else if(c == L'"') { in_str = false; }
      continue;
    }
    if(in_chr) {
      if(c == L'\\') { ++i; }
      else if(c == L'\'') { in_chr = false; }
      continue;
    }

    switch(c) {
    case L'"':  in_str = true;  break;
    case L'\'': in_chr = true;  break;
    case L'(':  ++paren;        break;
    case L')':  if(paren > 0)   { --paren; }   break;
    case L'[':  ++bracket;      break;
    case L']':  if(bracket > 0) { --bracket; } break;
    case L'?':
      if(paren == 0 && bracket == 0) { ++ternary; }
      break;
    case L':':
      if(paren == 0 && bracket == 0) {
        if(ternary > 0) {
          --ternary;   // ternary colon (a ? b : c), not a format separator
        }
        else {
          expr_out = token.substr(0, i);
          spec_out = token.substr(i + 1);
          return true;
        }
      }
      break;
    default:
      break;
    }
  }

  return false;
}

/****************************
 * Analyzes an interpolation token that carries a format specifier, e.g. "pi:.2".
 * The spec is desugared into a chain of existing library helpers (Float->ToString
 * with precision, Int->ToHexString/ToBinaryString, String->PadTo) producing a
 * System.String, which is emitted as an ordinary EXPRESSION segment.
 ****************************/
void ContextAnalyzer::AnalyzeCharacterStringFormat(const std::wstring& expr_text, const std::wstring& spec_text, CharacterString* char_str, const InterpolationPlace& at, int depth)
{
  const std::wstring shown = InterpolationExcerpt(expr_text);
  const FormatSpec fs = ParseFormatSpec(spec_text);
  if(!fs.valid) {
    ProcessError(char_str, at, L"Invalid format specifier in string interpolation: '" + spec_text + L"'");
    return;
  }

  // Unescape quotes in the expression text (\" -> ")
  std::wstring expr;
  for(size_t i = 0; i < expr_text.size(); ++i) {
    if(expr_text[i] == L'\\' && i + 1 < expr_text.size() && expr_text[i + 1] == L'"') {
      expr += L'"';
      ++i;
    }
    else {
      expr += expr_text[i];
    }
  }

  // Probe the expression's type to pick the natural stringifier (only needed when
  // no radix/precision is given). The probe AST is discarded.
  Type* probe_type = nullptr;
  {
    std::wstring reason;
    Expression* probe = Parser::ParseExpressionText(expr, char_str->GetFileName(),
                                                    at.line, at.pos, current_class, &reason);
    if(!probe) {
      ProcessError(char_str, at, L"Invalid expression in string interpolation: '" + shown + L"'" +
                   (reason.empty() ? L"" : L"\n\t" + reason));
      return;
    }
    const size_t errors_before = diagnostics.ErrorCount();
    AnalyzeExpression(probe, depth + 1);
    probe_type = probe->GetEvalType();
    if(probe_type && diagnostics.ErrorCount() != errors_before) {
      // What is wrong with the expression has been said, here, of the text as it was
      // written. The wrapper below holds the same expression: analyzing it there said
      // each mistake a second time, at a column counted in the wrapper's text.
      return;
    }
  }
  if(!probe_type) {
    ProcessError(char_str, at, L"Cannot determine type of expression: '" + shown + L"'");
    return;
  }

  // Compose a wrapper expression (as text) over existing library helpers.
  const std::wstring inner = L"(" + expr + L")";
  std::wstring wrapped;

  if(fs.radix == L'x') {
    wrapped = L"Int->ToHexString(" + inner + L"->As(Int))";
  }
  else if(fs.radix == L'b') {
    wrapped = L"Int->ToBinaryString(" + inner + L"->As(Int))";
  }
  else if(fs.has_precision) {
    wrapped = L"Float->ToString(" + inner + L"->As(Float), " + std::to_wstring(fs.precision) + L")";
  }
  else {
    switch(probe_type->GetType()) {
    case FLOAT_TYPE:   wrapped = L"Float->ToString(" + inner + L")"; break;
    case INT_TYPE:     wrapped = L"Int->ToString(" + inner + L")";   break;
    case CHAR_TYPE:    wrapped = L"Char->ToString(" + inner + L")";  break;
    case BYTE_TYPE:    wrapped = L"Byte->ToString(" + inner + L")";  break;
    case BOOLEAN_TYPE: wrapped = L"Bool->ToString(" + inner + L")";  break;
    case CLASS_TYPE:
      if(probe_type->GetName() == L"System.String" || probe_type->GetName() == L"String") {
        wrapped = inner;
      }
      // enum and consts values are Int
      else if(probe_type->GetDimension() < 1 && HasProgramOrLibraryEnum(probe_type->GetName())) {
        wrapped = L"Int->ToString(" + inner + L"->As(Int))";
      }
      else {
        wrapped = inner + L"->ToString()";
      }
      break;
    default:
      wrapped = inner + L"->ToString()";
      break;
    }
  }

  // Apply width / justification / zero-pad to the resulting string.
  if(fs.has_width) {
    const wchar_t pad = fs.zero_pad ? L'0' : L' ';
    // right-justify (default / '>') pads on the left; '<' pads on the right
    const std::wstring is_left = fs.left_justify ? L"false" : L"true";
    wrapped = L"(" + wrapped + L")->PadTo(" + std::to_wstring(fs.width) + L", '" + std::wstring(1, pad) + L"', " + is_left + L")";
  }

  std::wstring wrapped_reason;
  Expression* expr_node = Parser::ParseExpressionText(wrapped, char_str->GetFileName(),
                                                      at.line, at.pos, current_class, &wrapped_reason);
  if(!expr_node) {
    // the wrapper adds a few levels to the expression, so nesting the plain parse allowed can be too deep here:
    // say that, not just that the format is invalid
    ProcessError(char_str, at, L"Invalid format expression in string interpolation: '" + shown + L":" + spec_text + L"'" +
                 (wrapped_reason.empty() ? L"" : L"\n\t" + wrapped_reason));
    return;
  }

  // The wrapper is the compiler's text. The expression in it is sound (the probe said
  // nothing), so an error from here on is about the format not fitting the value, and is
  // said once, of what was written: '"{$[[1]]:8}"' used to get "Dimension size mismatch"
  // and "Invalid array cast" at columns counted in 'Int->ToString(([[1]]))', and a longer
  // one quoted the wrapper's call back. Those are taken out again.
  const DiagnosticSink before_wrapper = diagnostics;
  AnalyzeExpression(expr_node, depth + 1);

  if(diagnostics.ErrorCount() != before_wrapper.ErrorCount() || !expr_node->GetEvalType()) {
    diagnostics = before_wrapper;
    ProcessError(char_str, at, L"Cannot apply format specifier '" + spec_text + L"' to expression: '" + shown + L"'");
    return;
  }

  // The composed expression yields System.String; no extra ToString needed.
  char_str->AddSegment(expr_node, nullptr, nullptr);
}

void ContextAnalyzer::AnalyzeVariableCast(Type* to_type, Expression* expression)
{
  if(to_type && to_type->GetType() == CLASS_TYPE && expression->GetCastType() && to_type->GetDimension() < 1 &&
     to_type->GetName() != L"System.Base" && to_type->GetName() != L"Base") {
    const std::wstring to_class_name = to_type->GetName();
    if(SearchProgramEnums(to_class_name) ||
       SearchLibraryEnums(to_class_name, program->GetLibUses(current_class->GetFileName()))) {
      return;
    }

    // A type parameter is no class to look up: '@v->Get(0)->As(T)' was "Undefined class: 'T'"
    // where '@v->As(T)' compiles. The cast is checked as a variable's is (AnalyzeCast).
    if(!TypeParameterName(to_type).empty() || (current_method && current_method->HasGenericName(to_class_name))) {
      return;
    }

    Class* to_class = SearchProgramClasses(to_class_name);
    if(to_class) {
      expression->SetToClass(to_class);
      expression->SetToType(to_type);
    }
    else {
      LibraryClass* to_lib_class = SearchLibraryClasses(to_class_name, program->GetLibUses());
      if(to_lib_class) {
        expression->SetToLibraryClass(to_lib_class);
        expression->SetToType(to_type);
      }
      else {
        ProcessError(expression, L"Undefined class: '" + to_class_name + L"'" + BundleSuggestion(to_class_name));
        undefined_classes.insert(to_class_name);
      }
    }
  }
}

void ContextAnalyzer::AnalyzeVariableFunctionParameters(Type* func_type, ParseNode* node, Class* klass)
{
  const std::vector<Type*> func_params = func_type->GetFunctionParameters();
  Type* rtrn_type = func_type->GetFunctionReturn();

  // might be a resolved string from a class library. (A function type without
  // parameters was skipped with those: 'f : () ~ Nope' compiled.)
  if(rtrn_type) {
    for(size_t i = 0; i < func_params.size(); ++i) {
      Type* type = func_params[i];
      if(type->GetType() == CLASS_TYPE && !ResolveClassEnumType(type, klass)) {
        ProcessError(node, L"Undefined class or enum: '" + type->GetName() + L"'");
      }
      // a function type it takes or returns names classes too:
      // '((Cell<Nope>) ~ Int) ~ Int' compiled
      else if(type->GetType() == FUNC_TYPE) {
        AnalyzeVariableFunctionParameters(type, node, klass);
      }
    }
    if(rtrn_type->GetType() == FUNC_TYPE) {
      AnalyzeVariableFunctionParameters(rtrn_type, node, klass);
    }

    if(rtrn_type && rtrn_type->GetType() == CLASS_TYPE && !ResolveClassEnumType(rtrn_type, klass)) {
      ProcessError(node, L"Undefined class or enum: '" + rtrn_type->GetName() + L"'");
    }
  }
}

/****************************
 * Whether a value of the type 'from'
 * can be used as one of the type 'to',
 * for a function's parameter or return:
 * nothing is converted on the way, so
 * an Int is no Float and an object has
 * to be of the class or derive from it
 ****************************/
/****************************
 * Whether two uses of one class
 * in function types have the same
 * type arguments. An argument that
 * is a class's type parameter, or
 * that is not written, stands for
 * any class.
 ****************************/
bool ContextAnalyzer::FunctionArgumentsFit(Type* to, Type* from, bool exact)
{
  const std::vector<Type*> to_args = to->GetGenerics();
  const std::vector<Type*> from_args = from->GetGenerics();
  if(to_args.empty() || from_args.empty()) {
    return true;
  }

  if(to_args.size() != from_args.size()) {
    return false;
  }

  // an array can be written to, so its elements' type arguments are the same
  if(to->GetDimension() > 0 || from->GetDimension() > 0) {
    exact = true;
  }

  Class* outer_klass = nullptr; LibraryClass* outer_lib_klass = nullptr;
  GetProgramOrLibraryClass(to->GetName(), outer_klass, outer_lib_klass);

  for(size_t i = 0; i < to_args.size(); ++i) {
    if(!to_args[i] || !from_args[i] || to_args[i]->GetType() != CLASS_TYPE || from_args[i]->GetType() != CLASS_TYPE) {
      continue;
    }

    if(!to_args[i]->GetClassGeneric().empty() || !from_args[i]->GetClassGeneric().empty() ||
       (current_class && (current_class->GetGenericClass(to_args[i]->GetName()) || current_class->GetGenericClass(from_args[i]->GetName())))) {
      continue;
    }

    // copies: a name is resolved in place
    Type* to_arg = TypeFactory::Instance()->MakeType(to_args[i]);
    Type* from_arg = TypeFactory::Instance()->MakeType(from_args[i]);
    if(!ResolveClassEnumType(to_arg) || !ResolveClassEnumType(from_arg)) {
      continue;
    }

    Class* arg_klass = SearchProgramClasses(to_arg->GetName());
    if(arg_klass && arg_klass->IsGeneric()) {
      continue;
    }
    arg_klass = SearchProgramClasses(from_arg->GetName());
    if(arg_klass && arg_klass->IsGeneric()) {
      continue;
    }

    // How this parameter of the class lets its argument differ: 'out' takes a
    // subclass, 'in' a parent, as an assignment and a call do
    // (CheckGenericEqualTypes); one that is neither, and everything inside
    // it, takes the same type only.
    GenericVariance variance = GENERIC_INVARIANT;
    if(!exact) {
      if(outer_klass && i < outer_klass->GetGenericClasses().size()) {
        variance = outer_klass->GetGenericClasses()[i]->GetVariance();
      }
      else if(outer_lib_klass && i < outer_lib_klass->GetGenericClasses().size()) {
        variance = outer_lib_klass->GetGenericClasses()[i]->GetVariance();
      }
    }

    if(to_arg->GetName() != from_arg->GetName()) {
      Type* sub_arg = variance == GENERIC_COVARIANT ? from_arg : to_arg;
      Type* super_arg = variance == GENERIC_COVARIANT ? to_arg : from_arg;
      Class* sub_klass = nullptr; LibraryClass* sub_lib_klass = nullptr;
      if(variance == GENERIC_INVARIANT || !GetProgramOrLibraryClass(sub_arg->GetName(), sub_klass, sub_lib_klass) ||
         (!ValidDownCast(super_arg->GetName(), sub_klass, sub_lib_klass) && !OtherBoundMeets(sub_arg, super_arg->GetName()))) {
        return false;
      }
    }
    // The same class, by its own arguments. Under 'in' the two change places:
    // a Sink<Src<Animal>> is a Sink<Src<Dog>> (what takes any animal source
    // takes a dog source), which was refused, and the reverse let through.
    // Under a parameter that is neither they are the same: a Cell<Src<Dog>>
    // was taken for a Cell<Src<Animal>>, and a Src<Cat> could be set in it.
    else if(variance == GENERIC_CONTRAVARIANT ? !FunctionArgumentsFit(from_arg, to_arg, false) :
            !FunctionArgumentsFit(to_arg, from_arg, variance == GENERIC_INVARIANT)) {
      return false;
    }
  }

  return true;
}

bool ContextAnalyzer::FunctionPartFits(Type* to, Type* from)
{
  if(!to || !from || to->GetType() == VAR_TYPE || from->GetType() == VAR_TYPE || to->GetType() == ALIAS_TYPE || from->GetType() == ALIAS_TYPE) {
    return true;
  }

  if(to->GetType() != from->GetType() || to->GetDimension() != from->GetDimension()) {
    return false;
  }

  if(to->GetType() == FUNC_TYPE) {
    return FunctionTypesFit(to, from);
  }

  if(to->GetType() != CLASS_TYPE) {
    return true;
  }

  // copies: a name is resolved in place
  to = TypeFactory::Instance()->MakeType(to);
  from = TypeFactory::Instance()->MakeType(from);
  if(!ResolveClassEnumType(to) || !ResolveClassEnumType(from)) {
    return true;
  }

  // one class: its type arguments are the same, or a Vector<Odd> was taken
  // where the function type says Vector<Thing>
  if(to->GetName() == from->GetName()) {
    return FunctionArgumentsFit(to, from);
  }

  // a value of a type parameter is a Base, whatever its bounds
  if(to->GetDimension() == 0 && to->GetName() == L"System.Base" && !TypeParameterName(from).empty()) {
    return true;
  }

  Class* to_klass = nullptr; LibraryClass* to_lib_klass = nullptr;
  Class* from_klass = nullptr; LibraryClass* from_lib_klass = nullptr;
  if(!GetProgramOrLibraryClass(to->GetName(), to_klass, to_lib_klass) || !GetProgramOrLibraryClass(from->GetName(), from_klass, from_lib_klass)) {
    // an enum and something else
    return false;
  }

  // a class's type parameter stands for any class
  if((to_klass && to_klass->IsGeneric()) || (from_klass && from_klass->IsGeneric())) {
    return true;
  }

  // an array of a class is an array of no other (AnalyzeArrayClassCast)
  if(to->GetDimension() > 0) {
    return false;
  }

  // (a type parameter reads as its first bound: it is its other bounds too,
  // and the '() ~ T' of a 'T : Animal & Named' was no '() ~ Named')
  return ValidDownCast(to->GetName(), from_klass, from_lib_klass) || (to->GetDimension() == 0 && OtherBoundMeets(from, to->GetName()));
}

bool ContextAnalyzer::FunctionTypesFit(Type* to, Type* from)
{
  if(!to->GetFunctionReturn() || !from->GetFunctionReturn()) {
    return true;
  }

  const std::vector<Type*> to_params = to->GetFunctionParameters();
  const std::vector<Type*> from_params = from->GetFunctionParameters();
  if(to_params.size() != from_params.size()) {
    return false;
  }

  for(size_t i = 0; i < to_params.size(); ++i) {
    // the caller passes what 'to' takes
    if(!FunctionPartFits(from_params[i], to_params[i])) {
      return false;
    }
  }

  return FunctionPartFits(to->GetFunctionReturn(), from->GetFunctionReturn());
}

std::wstring ContextAnalyzer::DescribeFunctionType(Type* type)
{
  if(!type || type->GetType() != FUNC_TYPE) {
    // with its type arguments: they can be all that two function types differ by
    if(type && type->GetType() == CLASS_TYPE && type->HasGenerics()) {
      // (an array's too: 'Cell<Dog>[]' and 'Cell<Cat>[]' both read 'Cell[]')
      Type* element = TypeFactory::Instance()->MakeType(type);
      element->SetDimension(0);
      std::wstring text = DescribeType(element) + L"<";
      const std::vector<Type*> type_args = type->GetGenerics();
      for(size_t i = 0; i < type_args.size(); ++i) {
        text += (i ? L", " : L"") + DescribeFunctionType(type_args[i]);
      }
      text += L">";
      for(int i = 0; i < type->GetDimension(); ++i) {
        text += L"[]";
      }
      return text;
    }
    return DescribeType(type);
  }

  std::wstring text = L"(";
  const std::vector<Type*> params = type->GetFunctionParameters();
  for(size_t i = 0; i < params.size(); ++i) {
    text += (i ? L", " : L"") + DescribeFunctionType(params[i]);
  }

  return text + L") ~ " + DescribeFunctionType(type->GetFunctionReturn());
}

void ContextAnalyzer::AddMethodParameter(MethodCall* method_call, SymbolEntry* entry, int depth)
{
  const std::wstring& entry_name = entry->GetName();
  const size_t start = entry_name.rfind(':');
  if(start != std::wstring::npos) {
    const std::wstring& param_name = entry_name.substr(start + 1);
    Variable * variable = TreeFactory::Instance()->MakeVariable(static_cast<Expression*>(method_call)->GetFileName(),
                                                                static_cast<Expression*>(method_call)->GetLineNumber(),
                                                                static_cast<Expression*>(method_call)->GetLinePosition(),
                                                                param_name);
    method_call->SetVariable(variable);
    AnalyzeVariable(variable, entry, depth + 1);
  }
}

bool ContextAnalyzer::ClassEquals(const std::wstring &left_name, Class* right_klass, LibraryClass* right_lib_klass)
{
  Class* left_klass = nullptr; LibraryClass* left_lib_klass = nullptr;
  if(GetProgramOrLibraryClass(left_name, left_klass, left_lib_klass)) {
    if(left_klass && right_klass) {
      return left_klass->GetName() == right_klass->GetName();
    }
    else if(left_lib_klass && right_lib_klass) {
      return left_lib_klass->GetName() == right_lib_klass->GetName();
    }
  }

  if(right_klass) {
    left_klass = current_class->GetGenericClass(left_name);
    if(left_klass) {
      return left_klass->GetName() == right_klass->GetName();
    }
  }

  return false;
}

std::wstring ContextAnalyzer::ReplaceSubstring(std::wstring s, const std::wstring& f, const std::wstring& r)
{
  const size_t index = s.find(f);
  if(index != std::string::npos) {
    s.replace(index, f.size(), r);
  }

  return s;
}

void ContextAnalyzer::ReplaceAllSubstrings(std::wstring& str, const std::wstring& from, const std::wstring& to)
{
  size_t start_pos = 0;
  while((start_pos = str.find(from, start_pos)) != std::wstring::npos) {
    str.replace(start_pos, from.length(), to);
    start_pos += to.length();
  }
}

Type* ContextAnalyzer::ResolveGenericType(Type* candidate_type, MethodCall* method_call, Class* klass, LibraryClass* lib_klass, bool is_rtrn)
{
  const bool has_generics = (klass && klass->HasGenerics()) || (lib_klass && lib_klass->HasGenerics());
  if(has_generics) {
    if(candidate_type->GetType() == FUNC_TYPE) {
      // By its parts, each mapped once and with its own type arguments:
      // '(Vector<T>) ~ T' on a Box<Thing> is '(Vector<Thing>) ~ Thing', as 'v
      // : Vector<T>' is. A library's was mapped in its encoded name, by text,
      // where what a parameter stands for is spelled as the class it reads as:
      // on a 'Bx<U>' of a caller's own 'U' the '(T) ~ R' became '(System.Base)
      // ~ R', and the caller's '(U) ~ R' was refused for it.
      if(candidate_type->GetFunctionReturn()) {
        Type* concrete_rtrn = ResolveGenericParam(candidate_type->GetFunctionReturn(), method_call, klass, lib_klass, false);
        std::vector<Type*> concrete_params;
        const std::vector<Type*> type_params = candidate_type->GetFunctionParameters();
        for(size_t i = 0; i < type_params.size(); ++i) {
          concrete_params.push_back(ResolveGenericParam(type_params[i], method_call, klass, lib_klass, false));
        }

        Type* concrete_type = TypeFactory::Instance()->MakeType(concrete_params, concrete_rtrn);
        concrete_type->SetDimension(candidate_type->GetDimension());
        return concrete_type;
      }
    }
    else {
      // find concrete index
      int concrete_index = -1;
      // a callee's declared type, in the callee's scope (see below). One of
      // its class's type parameters is not looked up as a class: Vector's 'H'
      // became the program's class 'H' where there was one, and the argument
      // was matched against that class instead of the type argument.
      const std::wstring declared_name = candidate_type->GetName();
      const bool is_class_parameter = !candidate_type->IsResolved() &&
        ((klass && klass->GenericIndex(declared_name) > -1) || (lib_klass && lib_klass->GenericIndex(declared_name) > -1));
      if(!is_class_parameter) {
        ResolveClassEnumType(candidate_type, DeclaredTypeContext(candidate_type, klass));
      }
      const std::wstring generic_name = candidate_type->GetName();
      if(klass) {
        concrete_index = klass->GenericIndex(generic_name);
        // a bounded parameter's declaration may already read as its bound, if
        // the callee's class was analyzed first; map it by the parameter's name
        if(concrete_index < 0 && !candidate_type->GetClassGeneric().empty()) {
          concrete_index = klass->GenericIndex(candidate_type->GetClassGeneric());
        }
      }
      else if(lib_klass) {
        concrete_index = lib_klass->GenericIndex(generic_name);
      }

      if(is_rtrn) {
        Class* klass_generic = nullptr; LibraryClass* lib_klass_generic = nullptr;
        if(GetProgramOrLibraryClass(candidate_type, klass_generic, lib_klass_generic)) {
          const std::vector<Type*> candidate_types = GetConcreteTypes(method_call);
          if(method_call->GetEntry()) {
            std::vector<Type*> from_concrete_types = CastReceiverType(method_call) ? CastReceiverType(method_call)->GetGenerics() :
              method_call->GetEntry()->GetType()->GetGenerics();
            for(size_t i = 0; i < candidate_types.size(); ++i) {
              if(klass && method_call->GetEvalType()) {
                const std::vector<Type*> map_types = method_call->GetEvalType()->GetGenerics();
                if(i < map_types.size()) {
                  ResolveClassEnumType(map_types[i]);
                }
                else {
                  ProcessError(static_cast<Expression*>(method_call), L"Generic to concrete size mismatch");
                }
              }
              else if(lib_klass && method_call->GetEvalType()) {
                // Which of the class's parameters each argument of the return
                // is, as the return is declared. It was read from the result,
                // where the receiver's arguments already stand: the caller's
                // own 'B' in an 's : Sw<B, A>' was taken for the class's 'B',
                // and 's->Swap()' refused ("mismatch 'A' to 'B'").
                const std::vector<Type*> declared_types = method_call->GetLibraryMethod() ?
                  method_call->GetLibraryMethod()->GetReturn()->GetGenerics() : std::vector<Type*>();
                const std::vector<Type*> map_types = method_call->GetEvalType()->GetGenerics();
                if(i < map_types.size()) {
                  Type* map_type = map_types[i];
                  ResolveClassEnumType(map_type);

                  const int map_type_index = declared_types.size() == map_types.size() ?
                    (declared_types[i]->GetMethodGeneric().empty() ? lib_klass->GenericIndex(declared_types[i]->GetName()) : -1) :
                    lib_klass->GenericIndex(map_type->GetName());
                  if(map_type_index > -1 && map_type_index < (int)from_concrete_types.size()) {
                    Type* candidate_type = candidate_types[i];
                    ResolveClassEnumType(candidate_type);

                    Type* concrete_type = from_concrete_types[map_type_index];
                    ResolveClassEnumType(concrete_type);

                    ValidateConcretes(candidate_type, concrete_type, method_call);
                  }
                  else if(declared_types.size() == map_types.size()) {
                    // This argument of the return is declared and is not one
                    // of the class's parameters: a class ('Make() ~ Cell<Dog>'),
                    // or a type that holds one ('~ Cell<Cell<A>>'). It has
                    // nothing to do with the receiver's arguments, position
                    // for position, which is what was compared below: on a
                    // Factory<Cat> 'Make()<Dog>' was refused for the Cat. What
                    // is written is held to the declaration afterwards
                    // (MarkAssertedArguments), as for a program's class.
                  }
                  else {
                    std::vector<Type*> to_concrete_types = method_call->GetConcreteTypes();
                    if(from_concrete_types.size() != to_concrete_types.size() && to_concrete_types.size() == 1) {
                      std::vector<Type*> mthd_types;
                      if(method_call->GetMethod()) {
                        mthd_types = method_call->GetMethod()->GetReturn()->GetGenerics();
                      }
                      else if(method_call->GetLibraryMethod()) {
                        mthd_types = method_call->GetLibraryMethod()->GetReturn()->GetGenerics();
                      }

                      // (one written for each level; a return of more arguments
                      // read past the end of what was written)
                      for(size_t j = 0; j < mthd_types.size() && j < to_concrete_types.size(); ++j) {
                        Type* mthd_type = mthd_types[j];
                        ResolveClassEnumType(mthd_type);

                        Type* to_concrete_type = to_concrete_types[j];
                        ResolveClassEnumType(to_concrete_type);

                        ValidateConcretes(mthd_type, to_concrete_type, method_call);
                        to_concrete_types = to_concrete_type->GetGenerics();
                      }
                    }

                    // (a method with type parameters of its own returns what they
                    // were bound to, not the receiver's arguments: MarkAssertedArguments)
                    if(from_concrete_types.size() == to_concrete_types.size() && method_call->GetMethodGenericBindings().empty()) {
                      for(size_t j = 0; j < from_concrete_types.size(); ++j) {
                        Type* from_concrete_type = from_concrete_types[j];
                        ResolveClassEnumType(from_concrete_type);

                        Type* to_concrete_type = to_concrete_types[j];
                        ResolveClassEnumType(to_concrete_type);

                        ValidateConcretes(from_concrete_type, to_concrete_type, method_call);
                      }
                    }
                  }
                }
                else {
                  ProcessError(static_cast<Expression*>(method_call), L"Generic to concrete size mismatch");
                }
              }
            }
          }

          if(klass_generic && klass_generic->HasGenerics()) {
            ValidateGenericConcreteMapping(candidate_types, klass_generic, static_cast<Expression*>(method_call));
            if(method_call->GetEvalType()) {
              method_call->GetEvalType()->SetGenerics(candidate_types);
            }
          }
          else if(lib_klass_generic && lib_klass_generic->HasGenerics()) {
            ValidateGenericConcreteMapping(candidate_types, lib_klass_generic, static_cast<Expression*>(method_call));
            if(method_call->GetEvalType()) {
              method_call->GetEvalType()->SetGenerics(candidate_types);
            }
          }
        }
      }

      // find concrete type
      if(concrete_index > -1) {
        std::vector<Type*> concrete_types;
        // a cast receiver, 'b->As(Cell<Dog>)->Get()', is what the cast says
        // and not what 'b' was declared
        if(CastReceiverType(method_call)) {
          concrete_types = CastReceiverType(method_call)->GetGenerics();
        }
        // get types from declaration
        else if(method_call->GetEntry()) {
          concrete_types = method_call->GetEntry()->GetType()->GetGenerics();
        }
        else if(method_call->GetVariable() && method_call->GetVariable()->GetEntry()) {
          concrete_types = method_call->GetVariable()->GetEntry()->GetType()->GetGenerics();
        }
        else if(method_call->GetCallType() == NEW_INST_CALL) {
          concrete_types = GetConcreteTypes(method_call);
        }
        // a call on the previous call's result: that result's type arguments.
        // (Before what is written after this call, which is held to them
        // afterwards as it is for a variable: 'Make()->Get(0)<Dog>' on a
        // Vector<Cell<Dog>> was a Dog, and 'v->Get(0)<Dog>' a Cell<Dog>.)
        else if(!method_call->GetReceiverGenerics().empty() && method_call->GetCallType() == METHOD_CALL) {
          concrete_types = method_call->GetReceiverGenerics();
        }
        else if(!method_call->GetConcreteTypes().empty()) {
          concrete_types = method_call->GetConcreteTypes();
        }
        else if(!method_call->GetReceiverGenerics().empty()) {
          concrete_types = method_call->GetReceiverGenerics();
        }
        // A call with no receiver to a method of the class being analyzed is
        // a call on this instance, and the class's type parameters are still
        // themselves. Read from the result's type arguments, as below, 'K' in
        // 'All() ~ Vector<Pair<K, V>>' became 'Pair<K, V>', and 'pairs :=
        // All()' a Vector<Pair<Pair<K, V>, V>>.
        else if(klass && klass == current_class && method_call->IsUnqualified() && method_call->GetCallType() == METHOD_CALL &&
                current_method && !current_method->IsStatic()) {
          return candidate_type;
        }
        else if(method_call->GetEvalType()) {
          concrete_types = method_call->GetEvalType()->GetGenerics();
          method_call->SetConcreteTypes(concrete_types);
        }

        // get concrete type
        if(concrete_index < (int)concrete_types.size()) {
          Type* concrete_type = TypeFactory::Instance()->MakeType(concrete_types[concrete_index]);
          concrete_type->SetDimension(candidate_type->GetDimension());
          // the type argument, not a parameter of the callee's class (but still
          // the parameter of this method or class that it is here)
          concrete_type = InCallerScope(concrete_type);
          concrete_type->SetScopeGeneric(TypeParameterName(concrete_types[concrete_index]));
          concrete_type->SetClassGeneric(L"");
          ResolveClassEnumType(concrete_type);
          return concrete_type;
        }
      }
    }
  }

  // A callee's declared type resolves in the callee's scope. In the caller's,
  // a callee's 'Take(s : Shape)' in bundle B became the 'Shape' of whichever
  // bundle the program's uses listed first, and its 'Level(t : Tint)' missed
  // the callee's own enum.
  if(!candidate_type->IsResolved()) {
    ResolveClassEnumType(candidate_type, DeclaredTypeContext(candidate_type, klass));
  }

  return candidate_type;
}

/****************************
 * A return type's own type arguments mapped through the receiver's: for a
 * Map<String, IntRef>, GetKeys()'s Vector<K> is a Vector<String> (#1182).
 * Arguments that are not the class's parameters are kept, and nested ones
 * (Vector<Pair<K, V>>) are mapped too. Returns 'rtrn' itself if nothing
 * changes.
 ****************************/
Type* ContextAnalyzer::MapReturnGenerics(Type* rtrn, MethodCall* method_call, Class* klass, LibraryClass* lib_klass)
{
  const std::vector<Type*> args = rtrn->GetGenerics();
  std::vector<Type*> mapped;
  bool changed = false;
  for(Type* arg : args) {
    Type* to = arg->HasGenerics() ? MapReturnGenerics(arg, method_call, klass, lib_klass) :
      ResolveGenericType(arg, method_call, klass, lib_klass, false);
    if(to != arg) {
      changed = true;
    }
    mapped.push_back(to);
  }

  if(!changed) {
    return rtrn;
  }

  Type* out = TypeFactory::Instance()->MakeType(rtrn);
  out->SetGenerics(mapped);
  return out;
}

/****************************
 * A parameter's type for matching a call: the class parameter it names
 * resolved, and, for a parameter like `a : Cell<T>` or `v : Vector<T>`, its
 * own type arguments mapped through the receiver's (#1182)
 ****************************/
Type* ContextAnalyzer::ResolveGenericParam(Type* param_type, MethodCall* method_call, Class* klass, LibraryClass* lib_klass, bool is_rtrn)
{
  // map first: resolving Cell<T> as a class reports T as an undefined class
  Type* mapped = param_type;
  if(param_type->HasGenerics() && ((klass && klass->HasGenerics()) || (lib_klass && lib_klass->HasGenerics()))) {
    mapped = MapReturnGenerics(param_type, method_call, klass, lib_klass);
  }

  return ResolveGenericType(mapped, method_call, klass, lib_klass, is_rtrn);
}

Type* ContextAnalyzer::ResolveGenericType(Type* type, Expression* expression, Class* left_klass, LibraryClass* lib_left_klass)
{
  int concrete_index = -1;
  const std::wstring left_type_name = type->GetName();

  if(program->GetEnum(left_type_name) || SearchLibraryEnums(left_type_name, program->GetLibUses())) {
    ProcessError(expression, L"Generic must be a class type");
  }

  if(left_klass) {
    concrete_index = left_klass->GenericIndex(left_type_name);
  }
  else if(lib_left_klass) {
    concrete_index = lib_left_klass->GenericIndex(left_type_name);
  }

  if(concrete_index > -1) {
    std::vector<Type*> concrete_types;

    if(expression->GetExpressionType() == VAR_EXPR) {
      Variable* variable = static_cast<Variable*>(expression);
      if(variable->GetEntry()) {
        concrete_types = variable->GetEntry()->GetType()->GetGenerics();
      }
    }
    else if(expression->GetExpressionType() == METHOD_CALL_EXPR) {
      concrete_types = GetConcreteTypes(static_cast<MethodCall*>(expression));
    }

    if(concrete_index < (int)concrete_types.size()) {
      return concrete_types[concrete_index];
    }
  }

  return type;
}

Class* ContextAnalyzer::SearchProgramClasses(const std::wstring& klass_name)
{
  CheckAmbiguousUse(klass_name);
  Class* klass = program->GetClass(klass_name);
  if(!klass) {
    klass = program->GetClass(bundle->GetName() + L"." + klass_name);
    if(!klass) {
      const std::vector<std::wstring>& uses = program->GetLibUses();
      std::wstring qualified; // one buffer for every probe (a miss allocated a string per use)
      for(size_t i = 0; !klass && i < uses.size(); ++i) {
        qualified.assign(uses[i]);
        qualified += L'.';
        qualified += klass_name;
        klass = program->GetClass(qualified);
      }
    }
  }

  return klass;
}

Enum* ContextAnalyzer::SearchProgramEnums(const std::wstring& eenum_name)
{
  CheckAmbiguousUse(eenum_name);
  Enum* eenum = program->GetEnum(eenum_name);
  if(!eenum) {
    eenum = program->GetEnum(bundle->GetName() + L"." + eenum_name);
    if(!eenum) {
      const std::vector<std::wstring>& uses = program->GetLibUses();
      std::wstring qualified; // one buffer for every probe (a miss allocated a string per use)
      for(size_t i = 0; !eenum && i < uses.size(); ++i) {
        qualified.assign(uses[i]);
        qualified += L'.';
        qualified += eenum_name;
        eenum = program->GetEnum(qualified);
      }

      if(!eenum) {
        eenum = SearchBundleClassEnums(eenum_name);
      }
    }
  }

  return eenum;
}

/****************************
 * An enum another class of the current bundle declares, 'Klass#Name', by its
 * short name: Data.JSON's JsonBuilder writes JsonElement's 'JsonType'. The
 * parser made every such class a program-wide use ('Klass#'), so the short
 * name reached the first such enum of ANY class in the program; it is now in
 * scope in its own bundle only, and two classes' enums of the name are
 * ambiguous there.
 ****************************/
Enum* ContextAnalyzer::SearchBundleClassEnums(const std::wstring& eenum_name)
{
  if(!bundle || eenum_name.empty() || eenum_name.find_first_of(L".#") != std::wstring::npos) {
    return nullptr;
  }

  // the class's own, or a parent's, wins
  if(current_class) {
    const std::wstring scoped_name = SearchScopedEnumName(eenum_name, current_class);
    if(!scoped_name.empty() && program->GetEnum(scoped_name)) {
      return program->GetEnum(scoped_name);
    }
  }

  // the bundle's classes and enums are all parsed before analysis, so the matches for a name never change
  std::unordered_map<std::wstring, std::vector<Enum*> >& bundle_cache = bundle_enum_cache[bundle];
  std::unordered_map<std::wstring, std::vector<Enum*> >::iterator cached = bundle_cache.find(eenum_name);
  if(cached == bundle_cache.end()) {
    std::vector<Enum*> bundle_matches;
    const std::vector<Class*> classes = bundle->GetClasses();
    for(size_t i = 0; i < classes.size(); ++i) {
      Enum* eenum = program->GetEnum(classes[i]->GetName() + L'#' + eenum_name);
      if(eenum) {
        bundle_matches.push_back(eenum);
      }
    }
    cached = bundle_cache.insert(std::make_pair(eenum_name, bundle_matches)).first;
  }

  const std::vector<Enum*>& matches = cached->second;
  Enum* found = matches.empty() ? nullptr : matches[0];
  std::vector<std::wstring> candidates;
  if(matches.size() > 1) {
    for(size_t i = 0; i < matches.size(); ++i) {
      Enum* eenum = matches[i];
      candidates.push_back(L"'" + FormatTypeString(eenum->GetName()) + L"' (" + eenum->GetFileName() + L':' + ToString(eenum->GetLineNumber()) + L')');
    }
  }

  ParseNode* site = resolve_site ? resolve_site : (current_method ? static_cast<ParseNode*>(current_method) : static_cast<ParseNode*>(current_class));
  if(candidates.size() > 1 && site && !in_use_check && !skip_use_check) {
    std::wstring listed;
    for(size_t i = 0; i < candidates.size(); ++i) {
      if(i > 0) {
        listed += i + 1 == candidates.size() ? L" and " : L", ";
      }
      listed += candidates[i];
    }
    ProcessError(site, L"Ambiguous name '" + eenum_name + L"': " + listed +
                 L" are each declared by a class of this bundle\n\tQualify the name with its class, 'Klass->" + eenum_name + L"'.");
  }

  return found;
}

/****************************
 * A class's own enum, then its parents', in front of the use-prefix search:
 * the parser adds 'Aa#' as a program-wide use for every class that declares an
 * enum, so SearchProgramEnums("Type") inside Bb found the first such class's
 * enum, Aa#Type, before Bb#Type
 ****************************/
std::wstring ContextAnalyzer::SearchScopedEnumName(const std::wstring& eenum_name, Class* klass)
{
  if(eenum_name.empty() || eenum_name.find(L'#') != std::wstring::npos) {
    return L"";
  }

  // program classes
  LibraryClass* lib_klass = nullptr;
  std::wstring scoped_name; // reused for every probe: this runs for each type name resolved
  for(int guard = 0; klass && guard < 256; ++guard) {
    scoped_name.assign(klass->GetName());
    scoped_name += L'#';
    scoped_name += eenum_name;
    if(program->GetEnum(scoped_name)) {
      return scoped_name;
    }
    lib_klass = klass->GetLibraryParent();
    klass = klass->GetParent();
  }

  // library parents
  const std::vector<std::wstring>& uses = program->GetLibUses();
  for(int guard = 0; lib_klass && guard < 256; ++guard) {
    scoped_name.assign(lib_klass->GetName());
    scoped_name += L'#';
    scoped_name += eenum_name;
    // only an enum of exactly this name counts, so look it up directly: SearchEnumLibraries
    // would also probe "use.Name" for every use of the program, which can never match
    const std::unordered_map<std::wstring, LibraryEnum*>& enum_map = linker->GetAllEnumsMap();
    std::unordered_map<std::wstring, LibraryEnum*>::const_iterator lib_hit = enum_map.find(scoped_name);
    if(lib_hit != enum_map.end() && lib_hit->second && lib_hit->second->GetName() == scoped_name) {
      return scoped_name;
    }

    const std::wstring parent_name = lib_klass->GetParentName();
    LibraryClass* lib_parent = parent_name.empty() ? nullptr : linker->SearchClassLibraries(parent_name, uses);
    lib_klass = lib_parent != lib_klass ? lib_parent : nullptr;
  }

  return L"";
}

/****************************
 * The bundle a program class is declared in
 ****************************/
ParsedBundle* ContextAnalyzer::GetClassBundle(Class* klass)
{
  const std::wstring name = klass->GetName();
  const size_t dot = name.find_last_of(L'.');
  return program->GetBundle(dot == std::wstring::npos ? L"" : name.substr(0, dot));
}

/****************************
 * The distinct classes and enums an unqualified name reaches through the
 * 'use's of a file, each as "'Bundle.Name' (where)", in 'use' order. A bundle
 * listed twice is one candidate. A class's 'Klass#' use (its enums, added for
 * every class that declares one) is not a bundle and is not searched here.
 ****************************/
const std::vector<std::wstring>& ContextAnalyzer::UseCandidates(const std::wstring& name, const std::wstring& file_name)
{
  const std::wstring key = file_name + L'\n' + name;
  std::unordered_map<std::wstring, std::vector<std::wstring>>::iterator cached = use_candidates.find(key);
  if(cached != use_candidates.end()) {
    return cached->second;
  }

  std::vector<std::wstring> candidates;
  std::set<std::wstring> seen;
  const std::unordered_map<std::wstring, LibraryClass*>& lib_classes = linker->GetAllClassesMap();
  const std::unordered_map<std::wstring, LibraryEnum*>& lib_enums = linker->GetAllEnumsMap();
  const std::vector<std::wstring>& uses = program->GetLibUses(file_name);
  for(size_t i = 0; i < uses.size(); ++i) {
    const std::wstring& use = uses[i];
    if(use.empty() || use.back() == L'#') {
      continue;
    }

    const std::wstring full_name = use + L'.' + name;
    if(!seen.insert(full_name).second) {
      continue;
    }

    ParseNode* node = program->GetClass(full_name);
    if(!node) {
      node = program->GetEnum(full_name);
    }

    if(node) {
      candidates.push_back(L"'" + full_name + L"' (" + node->GetFileName() + L':' + ToString(node->GetLineNumber()) + L')');
    }
    else if(lib_classes.find(full_name) != lib_classes.end() || lib_enums.find(full_name) != lib_enums.end()) {
      candidates.push_back(L"'" + full_name + L"' (library)");
    }
  }

  return use_candidates[key] = candidates;
}

/****************************
 * An unqualified class or enum name that two 'use'd bundles both declare is
 * ambiguous. Every search took the first 'use' that declared it, so 'Foo' with
 * 'use A, B' quietly meant A.Foo. A name the current bundle or class declares
 * wins without a check; so does an exact match (a qualified name, or a class
 * in the unnamed bundle).
 ****************************/
void ContextAnalyzer::CheckAmbiguousUse(const std::wstring& name)
{
  if(in_use_check || skip_use_check > 0 || !linker || !program) {
    return;
  }

  // qualified, class-scoped, a row type or a primitive holder: not a short name
  if(name.empty() || name.find_first_of(L".#$|<[ ") != std::wstring::npos) {
    return;
  }

  ParseNode* site = resolve_site;
  if(!site) {
    site = current_method ? static_cast<ParseNode*>(current_method) : static_cast<ParseNode*>(current_class);
  }

  if(!site || site->GetFileName().empty()) {
    return;
  }

  in_use_check = true;
  bool exempt = program->GetClass(name) || program->GetEnum(name) ||
    linker->GetAllClassesMap().count(name) || linker->GetAllEnumsMap().count(name);

  // the current bundle's own
  if(!exempt && bundle && !bundle->GetName().empty()) {
    const std::wstring own_name = bundle->GetName() + L'.' + name;
    exempt = program->GetClass(own_name) || program->GetEnum(own_name);
  }

  // the current method's own type parameter (#1242), which the parser erases
  // where it reads a type; a name of one is never a used bundle's class
  if(!exempt && current_method && current_method->HasGenericName(name)) {
    exempt = true;
  }

  // the current class's own type parameter or enum, or a parent's enum
  if(!exempt && current_class) {
    exempt = (current_class->HasGenerics() && current_class->GetGenericClass(name)) ||
      !SearchScopedEnumName(name, current_class).empty();
  }

  if(!exempt) {
    const std::vector<std::wstring>& candidates = UseCandidates(name, site->GetFileName());
    if(candidates.size() > 1) {
      ProcessError(site, AmbiguousUseMessage(name, candidates));
    }
  }
  in_use_check = false;
}

std::wstring ContextAnalyzer::AmbiguousUseMessage(const std::wstring& name, const std::vector<std::wstring>& candidates)
{
  std::wstring listed;
  for(size_t i = 0; i < candidates.size(); ++i) {
    if(i > 0) {
      listed += i + 1 == candidates.size() ? L" and " : L", ";
    }
    listed += candidates[i];
  }

  return L"Ambiguous name '" + name + L"': " + listed + L" are each in scope through 'use'\n\tQualify the name with its bundle.";
}

/****************************
 * The named bundle whose declaration in 'file_name' spans 'line_num', or null
 ****************************/
ParsedBundle* ContextAnalyzer::GetBundleAt(const std::wstring& file_name, int line_num)
{
  std::vector<ParsedBundle*> bundles = program->GetBundles();
  for(size_t i = 0; i < bundles.size(); ++i) {
    ParsedBundle* candidate = bundles[i];
    if(!candidate->GetName().empty() && candidate->GetFileName() == file_name &&
       candidate->GetLineNumber() <= line_num && line_num <= candidate->GetEndLineNumber()) {
      return candidate;
    }
  }

  return nullptr;
}

/****************************
 * An alias's member types are written in the alias's bundle, so they are
 * resolved there, before the alias is copied to where it is used: in the user's
 * bundle, a 'Shape' the alias's own bundle declares became the user's uses'
 * first 'Shape'. An ambiguous name is reported at the alias.
 ****************************/
void ContextAnalyzer::ResolveAliasTypes(Alias* alias)
{
  const std::wstring name = alias->GetName();
  const size_t dot = name.find_last_of(L'.');
  ParsedBundle* alias_bundle = program->GetBundle(dot == std::wstring::npos ? L"" : name.substr(0, dot));

  PointerScope<ParsedBundle> bundle_scope(bundle, alias_bundle);
  ResolveSiteScope site_scope(resolve_site, alias);
  Class* saved_class = current_class;
  Method* saved_method = current_method;
  current_class = nullptr;
  current_method = nullptr;

  const std::map<const std::wstring, Type*>& types = alias->GetTypes();
  for(std::map<const std::wstring, Type*>::const_iterator iter = types.begin(); iter != types.end(); ++iter) {
    ResolveAliasType(iter->second, alias->GetFileName());
  }

  current_class = saved_class;
  current_method = saved_method;
}

void ContextAnalyzer::ResolveAliasType(Type* type, const std::wstring& file_name)
{
  if(!type) {
    return;
  }

  if(type->GetType() == FUNC_TYPE) {
    const std::vector<Type*> params = type->GetFunctionParameters();
    for(size_t i = 0; i < params.size(); ++i) {
      ResolveAliasType(params[i], file_name);
    }
    ResolveAliasType(type->GetFunctionReturn(), file_name);
  }
  else if(type->GetType() == CLASS_TYPE && !IsRowTypeName(type->GetName())) {
    const std::wstring type_name = type->GetName();
    const std::vector<std::wstring>& uses = program->GetLibUses(file_name);
    if(Class* klass = SearchProgramClasses(type_name)) {
      type->SetName(klass->GetName());
    }
    else if(LibraryClass* lib_klass = SearchLibraryClasses(type_name, uses)) {
      type->SetName(lib_klass->GetName());
    }
    else if(Enum* eenum = SearchProgramEnums(type_name)) {
      type->SetName(eenum->GetName());
    }
    else if(LibraryEnum* lib_eenum = SearchLibraryEnums(type_name, uses)) {
      type->SetName(lib_eenum->GetName());
    }
  }

  const std::vector<Type*> generics = type->GetGenerics();
  for(size_t i = 0; i < generics.size(); ++i) {
    ResolveAliasType(generics[i], file_name);
  }
}

/****************************
 * Support for inferred method
 * signatures
 ****************************/
LibraryMethod* LibraryMethodCallSelector::GetSelection()
{
  // no match
  if(valid_matches.size() == 0) {
    return nullptr;
  }
  // single match
  else if(valid_matches.size() == 1) {
    method_call->GetCallingParameters()->SetExpressions(valid_matches[0]->GetCallingParameters());
    return valid_matches[0]->GetLibraryMethod();
  }

  // an argument is boxed or unboxed to fit: the method every argument fits
  // at least as well as it fits any other, or none
  int boxed_index = SelectBoxedMatch(valid_matches);
  if(boxed_index == -2) {
    is_ambiguous = true;
    return nullptr;
  }
  else if(boxed_index > -1) {
    method_call->GetCallingParameters()->SetExpressions(valid_matches[boxed_index]->GetCallingParameters());
    return valid_matches[boxed_index]->GetLibraryMethod();
  }

  int match_index = -1;
  int high_score = 0;
  for(size_t i = 0; i < matches.size(); ++i) {
    // calculate match score
    int match_score = 0;
    bool exact_match = true;
    // (one that does not take the call is not counted, whatever refuses it:
    // with its first arguments exact it was the one chosen, and the call
    // refused though another method takes it)
    if(!matches[i]->IsValid()) {
      continue;
    }
    std::vector<int> parm_matches = matches[i]->GetParameterMatches();
    for(size_t j = 0; exact_match && j < parm_matches.size(); ++j) {
      if(parm_matches[j] == 0) {
        match_score++;
      }
      else {
        exact_match = false;
      }
    }
    // save the index of the best match
    if(match_score > high_score) {
      match_index = (int)i;
      high_score = match_score;
    }
  }
  // (more than one fits that many of its first arguments exactly, and the
  // first declared was called: the one every argument fits best, where that
  // is the one that was called, or none)
  bool leading_tied = false;
  if(match_index > -1) {
    const int declared = SelectSpecificMatch(matches, match_index);
    const int among = SelectAmongLeading(matches, high_score);
    match_index = among > -1 && SelectSpecificMatch(matches, among) == declared ? among : -1;
    leading_tied = is_leading_tied = match_index < 0;
  }

  if(match_index == -1 && !leading_tied) {
    // none fits its first argument exactly: the one that fits every argument
    // at least as well as each other, where there is one. (Not after a tie
    // among those that do: the one found here is the one just set aside for
    // not being the method that was called, 'Pick(Int, Animal, Pup)' where
    // 'Pick(Int, Mammal, Animal)' is declared first, for a 1 and two Pups.)
    match_index = SelectClosestMatch(matches);
  }
  if(match_index == -1) {
    // (more than one takes the call, and none is the one to choose)
    is_tied = true;
    return nullptr;
  }

  match_index = SelectSpecificMatch(matches, match_index);
  method_call->GetCallingParameters()->SetExpressions(matches[match_index]->GetCallingParameters());
  return matches[match_index]->GetLibraryMethod();
}

Method* MethodCallSelector::GetSelection()
{
  // no match
  if(valid_matches.size() == 0) {
    return nullptr;
  }
  // single match
  else if(valid_matches.size() == 1) {
    chosen = valid_matches[0];
    method_call->GetCallingParameters()->SetExpressions(valid_matches[0]->GetCallingParameters());
    return valid_matches[0]->GetMethod();
  }

  // an argument is boxed or unboxed to fit: the method every argument fits
  // at least as well as it fits any other, or none
  int boxed_index = SelectBoxedMatch(valid_matches);
  if(boxed_index == -2) {
    is_ambiguous = true;
    return nullptr;
  }
  else if(boxed_index > -1) {
    chosen = valid_matches[boxed_index];
    method_call->GetCallingParameters()->SetExpressions(valid_matches[boxed_index]->GetCallingParameters());
    return valid_matches[boxed_index]->GetMethod();
  }

  int match_index = -1;
  int high_score = 0;
  for(size_t i = 0; i < matches.size(); ++i) {
    // calculate match score
    int match_score = 0;
    bool exact_match = true;
    // (one that does not take the call is not counted, whatever refuses it:
    // with its first arguments exact it was the one chosen, and the call
    // refused though another method takes it)
    if(!matches[i]->IsValid()) {
      continue;
    }
    std::vector<int> parm_matches = matches[i]->GetParameterMatches();
    for(size_t j = 0; exact_match && j < parm_matches.size(); ++j) {
      if(parm_matches[j] == 0) {
        match_score++;
      }
      else {
        exact_match = false;
      }
    }
    // save the index of the best match
    if(match_score > high_score) {
      match_index = (int)i;
      high_score = match_score;
    }
  }
  // (more than one fits that many of its first arguments exactly, and the
  // first declared was called: the one every argument fits best, where that
  // is the one that was called, or none)
  bool leading_tied = false;
  if(match_index > -1) {
    const int declared = SelectSpecificMatch(matches, match_index);
    const int among = SelectAmongLeading(matches, high_score);
    match_index = among > -1 && SelectSpecificMatch(matches, among) == declared ? among : -1;
    leading_tied = is_leading_tied = match_index < 0;
  }

  if(match_index == -1 && !leading_tied) {
    // none fits its first argument exactly: the one that fits every argument
    // at least as well as each other, where there is one. (Not after a tie
    // among those that do: the one found here is the one just set aside for
    // not being the method that was called, 'Pick(Int, Animal, Pup)' where
    // 'Pick(Int, Mammal, Animal)' is declared first, for a 1 and two Pups.)
    match_index = SelectClosestMatch(matches);
  }
  if(match_index == -1) {
    // (more than one takes the call, and none is the one to choose)
    is_tied = true;
    return nullptr;
  }

  match_index = SelectSpecificMatch(matches, match_index);
  chosen = matches[match_index];
  method_call->GetCallingParameters()->SetExpressions(matches[match_index]->GetCallingParameters());
  return matches[match_index]->GetMethod();
}

//
// START: diagnostics operations
//
#ifdef _DIAG_LIB
// The symbol tables a method is in: those of the bundle its class was declared in. 'symbol_table' is where the
// analysis last was, which is the last bundle of the program (or where it stopped), so in a program of more than
// one bundle -- the unnamed one included -- what was asked about a method of any other found nothing.
SymbolTableManager* ContextAnalyzer::MethodTables(Method* method)
{
  Class* klass = method->GetClass();
  if(klass) {
    const std::vector<ParsedBundle*> bundles = program->GetBundles();
    for(size_t i = 0; i < bundles.size(); ++i) {
      const std::vector<Class*> classes = bundles[i]->GetClasses();
      if(std::find(classes.begin(), classes.end(), klass) != classes.end()) {
        return bundles[i]->GetSymbolTableManager();
      }
    }
  }

  return symbol_table;
}

bool ContextAnalyzer::GetCompletion(ParsedProgram* program, Method* method, const std::wstring var_str, const std::wstring mthd_str,
                                    const int line_num, const int line_pos, std::vector<std::pair<int, std::wstring> >& found_completion)
{
  // static keywords
  found_completion.push_back(std::pair<int, std::wstring>(14, L"if"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"else"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"do"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"while"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"static"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"select"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"break"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"continue"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"other"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"for"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"each"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"reverse"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"label"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"return"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"critical"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"spawn"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"use"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"leaving"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"assert"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"using"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"virtual"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"Parent"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"from"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"implements"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"Byte"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"Int"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"Float"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"Char"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"Bool"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"String"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"As"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"Nil"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"method"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"function"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"class"));
  // words that begin an expression where they are words, and are ordinary names elsewhere: 'infer Model(..) using ..' and 'prompt "..."'
  found_completion.push_back(std::pair<int, std::wstring>(14, L"infer"));
  found_completion.push_back(std::pair<int, std::wstring>(14, L"prompt"));

  // search code
  Class* context_klass = method->GetClass();
  SymbolTable* sym_tbl = method->GetSymbolTable();
  if(!sym_tbl) {
    SymbolTableManager* tables = MethodTables(method);
    sym_tbl = tables ? tables->GetSymbolTable(method->GetParsedName()) : nullptr;
  }
  if(!sym_tbl) {
    return false;
  }
  std::vector<SymbolEntry*> entries = sym_tbl->GetEntries();

  // 'sample' and 'observe' are words in the body of a model only, which is the function that is given the trace
  for(size_t i = 0; i < entries.size(); ++i) {
    const std::wstring full_name = entries[i]->GetName();
    const size_t name_pos = full_name.find_last_of(L':');
    if(full_name.substr(name_pos == std::wstring::npos ? 0 : name_pos + 1) == L"prob$trace") {
      found_completion.push_back(std::pair<int, std::wstring>(14, L"sample"));
      found_completion.push_back(std::pair<int, std::wstring>(14, L"observe"));
      break;
    }
  }

  std::set<std::wstring> unique_names;

  // an enum's items after its '->', typed prefix or not. This lived inside the
  // instance-variable loop, so it ran once per field (never in a class without
  // one), only with a prefix, and only for a program enum declared in a class.
  if(!var_str.empty()) {
    GetCompletionEnumItems(program, context_klass, var_str, mthd_str, unique_names, found_completion);
  }

  if(var_str.empty() && !mthd_str.empty()) {
    // local variables
    for(size_t i = 0; i < entries.size(); ++i) {
      SymbolEntry* entry = entries[i];
      const std::wstring full_var_name = entry->GetName();
      const size_t short_var_pos = full_var_name.find_last_of(L':');
      const std::wstring short_var_name = full_var_name.substr(short_var_pos + 1, full_var_name.size() - short_var_pos - 1);
      if(short_var_name.rfind(mthd_str, 0) == 0) {
        std::set<std::wstring>::iterator found = unique_names.find(short_var_name);
        if(found == unique_names.end()) {
          unique_names.insert(short_var_name);
          found_completion.push_back(std::pair<int, std::wstring>(6, short_var_name));
        }
      }
    }

    // instance and class variables
    SymbolTable* cls_sym_table = context_klass ? context_klass->GetSymbolTable() : nullptr;
    entries = cls_sym_table ? cls_sym_table->GetEntries() : std::vector<SymbolEntry*>();
    for(size_t i = 0; i < entries.size(); ++i) {
      SymbolEntry* entry = entries[i];
      const std::wstring full_var_name = entry->GetName();
      const size_t short_var_pos = full_var_name.find_last_of(L':');
      std::wstring short_var_name = full_var_name.substr(short_var_pos + 1, full_var_name.size() - short_var_pos - 1);
      if(short_var_name.rfind(mthd_str, 0) == 0) {
        std::set<std::wstring>::iterator found = unique_names.find(short_var_name);
        if(found == unique_names.end()) {
          if(short_var_name[0] == L'@') {
            short_var_name.erase(0, 1);
          }

          unique_names.insert(short_var_name);
          found_completion.push_back(std::pair<int, std::wstring>(6, short_var_name));
        }
      }
    }

    // methods
    std::vector<Method*> methods = context_klass->GetMethods();
    const std::wstring search_str = L':' + mthd_str;
    for(size_t i = 0; i < methods.size(); ++i) {
      const std::wstring mthd_name = methods[i]->GetName();
      if(mthd_name.find(search_str, 0) != std::wstring::npos) {
        std::set<std::wstring>::iterator found = unique_names.find(mthd_name);
        if(found == unique_names.end()) {
          const size_t short_name_index = mthd_name.find_last_of(L':');
          if(short_name_index != std::wstring::npos) {
            const std::wstring short_name = mthd_name.substr(short_name_index + 1);
            unique_names.insert(short_name);
            found_completion.push_back(std::pair<int, std::wstring>(2, short_name));
          }
        }
      }
    }

    std::vector<Expression*> expressions = method->GetExpressions();
    for(size_t i = 0; i < expressions.size(); ++ i) {
      Expression* expression = expressions[i];
      if(expression->GetLineNumber() == line_num + 1 && expression->GetExpressionType() == METHOD_CALL_EXPR) {
        GetCompletionMethods(static_cast<MethodCall*>(expression), mthd_str, unique_names, found_completion);
      }
    }
  }
  else if(!var_str.empty() && !mthd_str.empty()) {
    std::vector<Method*> found_methods; std::vector<LibraryMethod*> found_lib_methods;

    // local variables
    SymbolTable* sym_tbl_local = method->GetSymbolTable();
    if(!sym_tbl_local) {
      SymbolTableManager* tables = MethodTables(method);
      sym_tbl_local = tables ? tables->GetSymbolTable(method->GetParsedName()) : nullptr;
    }
    std::vector<SymbolEntry*> entries = sym_tbl_local ? sym_tbl_local->GetEntries() : std::vector<SymbolEntry*>();
    for(size_t i = 0; i < entries.size(); ++i) {
      SymbolEntry* entry = entries[i];
      const std::wstring full_var_name = entry->GetName();
      const size_t short_var_pos = full_var_name.find_last_of(L':');
      if(short_var_pos != std::wstring::npos) {
        const std::wstring short_var_name = full_var_name.substr(short_var_pos + 1, full_var_name.size() - short_var_pos - 1);

        if(!var_str.empty() && iswdigit(var_str.front())) {
          // float literal
          if(var_str.find(L'.') != std::wstring::npos) {
            FindSignatureClass(type_map[L"Float"], mthd_str, context_klass, found_methods, found_lib_methods, true);
          }
          // integer literal
          else {
            FindSignatureClass(type_map[L"Int"], mthd_str, context_klass, found_methods, found_lib_methods, true);
          }
        }
        // character literal
        else if(!var_str.empty() && var_str.front() == L'\'') {
          FindSignatureClass(type_map[L"Char"], mthd_str, context_klass, found_methods, found_lib_methods, true);
        }
        // string literal
        else if(!var_str.empty() && var_str.front() == L'"') {
          FindSignatureClass(type_map[L"String"], mthd_str, context_klass, found_methods, found_lib_methods, true);
        }
        // variable
        else if(short_var_name == var_str) {
          FindSignatureClass(entry->GetType(), mthd_str, context_klass, found_methods, found_lib_methods, true);
        }
      }
    }

    // instance and class variables
    SymbolTable* cls_sym_table = context_klass ? context_klass->GetSymbolTable() : nullptr;
    entries = cls_sym_table ? cls_sym_table->GetEntries() : std::vector<SymbolEntry*>();
    for(size_t i = 0; i < entries.size(); ++i) {
      SymbolEntry* entry = entries[i];
      const std::wstring full_var_name = entry->GetName();
      const size_t short_var_pos = full_var_name.find_last_of(L':');
      if(short_var_pos != std::wstring::npos) {
        const std::wstring short_var_name = full_var_name.substr(short_var_pos + 1, full_var_name.size() - short_var_pos - 1);
        if(short_var_name == var_str) {
          FindSignatureClass(entry->GetType(), mthd_str, context_klass, found_methods, found_lib_methods, true);
        }
      }

      // find unique signatures
      if(!found_methods.empty()) {
        for(size_t j = 0; j < found_methods.size(); ++j) {
          const std::wstring mthd_name = found_methods[j]->GetName();
          const size_t mthd_name_start = mthd_name.find(L':');
          const size_t mthd_name_end = mthd_name.find_last_of(L':');

          if(mthd_name_start != std::wstring::npos && mthd_name_end != std::wstring::npos) {
            std::wstring short_mthd_name = mthd_name.substr(mthd_name_start + 1, mthd_name_end - mthd_name_start - 1);
            std::set<std::wstring>::iterator found = unique_names.find(short_mthd_name);
            if(found == unique_names.end()) {
              unique_names.insert(short_mthd_name);
              found_completion.push_back(std::pair<int, std::wstring>(2, short_mthd_name));
            }
          }
        }
      }
      else if(!found_lib_methods.empty()) {
        for(size_t i = 0; i < found_lib_methods.size(); ++i) {
          const std::wstring mthd_name = found_lib_methods[i]->GetName();
          const size_t mthd_name_start = mthd_name.find(L':');
          const size_t mthd_name_end = mthd_name.find_last_of(L':');

          if(mthd_name_start != std::wstring::npos && mthd_name_end != std::wstring::npos) {
            std::wstring short_mthd_name = mthd_name.substr(mthd_name_start + 1, mthd_name_end - mthd_name_start - 1);
            std::set<std::wstring>::iterator found = unique_names.find(short_mthd_name);
            if(found == unique_names.end()) {
              unique_names.insert(short_mthd_name);
              found_completion.push_back(std::pair<int, std::wstring>(2, short_mthd_name));
            }
          }
        }
      }
    }
  }

  // the names the compiler writes into a model or an agent are not the user's to offer
  for(size_t i = found_completion.size(); i > 0; --i) {
    const std::wstring& name = found_completion[i - 1].second;
    if(IsCompilerName(name)) {
      found_completion.erase(found_completion.begin() + (i - 1));
    }
  }

  return !found_completion.empty();
}

/****************************
 * The items of the enum 'var_str' names, for completion after its '->'. The
 * receiver is resolved as AnalyzeEnumCall resolves it: the class's own enum or
 * an ancestor's, then a program enum, then a library one. An enum declared in
 * some other class ('Number->Format->', where only 'Format' reaches here) is
 * taken when exactly one candidate fits, rather than mixing several enums'
 * items. Items are CompletionItemKind.EnumMember (20).
 ****************************/
void ContextAnalyzer::GetCompletionEnumItems(ParsedProgram* program, Class* context_klass, const std::wstring& var_str, const std::wstring& mthd_str,
                                             std::set<std::wstring>& unique_names, std::vector<std::pair<int, std::wstring> >& found_completion)
{
  // a literal receiver, or a qualified one the caller already cut down
  if(var_str.empty() || !(iswalpha(var_str[0]) || var_str[0] == L'_')) {
    return;
  }

  const std::wstring file_name = context_klass ? context_klass->GetFileName() : L"";
  const std::vector<std::wstring>& uses = program->GetLibUses(file_name);
  const std::wstring nested_suffix = L'#' + var_str;

  Enum* eenum = nullptr;
  LibraryEnum* lib_eenum = nullptr;

  // the class's own enum, or an ancestor's (program or library)
  const std::wstring scoped_name = SearchScopedEnumName(var_str, context_klass);
  if(!scoped_name.empty()) {
    eenum = program->GetEnum(scoped_name);
    if(!eenum && linker) {
      lib_eenum = linker->SearchEnumLibraries(scoped_name, uses);
    }
  }

  // a program enum at bundle level: unqualified, in this class's bundle, or a used one
  if(!eenum && !lib_eenum) {
    eenum = program->GetEnum(var_str);
    if(!eenum && context_klass) {
      eenum = program->GetEnum(context_klass->GetBundleName() + L'.' + var_str);
    }
    for(size_t i = 0; !eenum && i < uses.size(); ++i) {
      eenum = program->GetEnum(uses[i] + L'.' + var_str);
    }
  }

  // a program enum declared in another class
  if(!eenum && !lib_eenum) {
    Enum* candidate = nullptr; bool ambiguous = false;
    const std::vector<ParsedBundle*> bundles = program->GetBundles();
    for(size_t i = 0; i < bundles.size(); ++i) {
      const std::vector<Enum*> eenums = bundles[i]->GetEnums();
      for(size_t j = 0; j < eenums.size(); ++j) {
        if(EndsWith(eenums[j]->GetName(), nested_suffix)) {
          ambiguous = ambiguous || (candidate && candidate != eenums[j]);
          candidate = eenums[j];
        }
      }
    }
    if(!ambiguous) {
      eenum = candidate;
    }
  }

  // a library enum at bundle level, by its full name or through a 'use'
  if(!eenum && !lib_eenum && linker) {
    lib_eenum = linker->SearchEnumLibraries(var_str, uses);
  }

  // a library enum declared in a class whose bundle is used
  if(!eenum && !lib_eenum && linker) {
    LibraryEnum* candidate = nullptr; bool ambiguous = false;
    const std::unordered_map<std::wstring, LibraryEnum*>& enum_map = linker->GetAllEnumsMap();
    for(std::unordered_map<std::wstring, LibraryEnum*>::const_iterator iter = enum_map.begin(); iter != enum_map.end(); ++iter) {
      const std::wstring& name = iter->first;
      if(!EndsWith(name, nested_suffix)) {
        continue;
      }

      // 'Bundle.Klass#Name': the bundle is what precedes the class's last '.'
      const std::wstring klass_name = name.substr(0, name.size() - nested_suffix.size());
      const size_t dot = klass_name.find_last_of(L'.');
      const std::wstring bundle_name = dot == std::wstring::npos ? L"" : klass_name.substr(0, dot);
      if(std::find(uses.begin(), uses.end(), bundle_name) != uses.end()) {
        ambiguous = ambiguous || (candidate && candidate != iter->second);
        candidate = iter->second;
      }
    }
    if(!ambiguous) {
      lib_eenum = candidate;
    }
  }

  std::vector<std::wstring> item_names;
  if(eenum) {
    std::map<const std::wstring, EnumItem*> items = eenum->GetItems();
    for(std::map<const std::wstring, EnumItem*>::iterator iter = items.begin(); iter != items.end(); ++iter) {
      item_names.push_back(iter->first);
    }
  }
  else if(lib_eenum) {
    std::map<const std::wstring, LibraryEnumItem*> items = lib_eenum->GetItems();
    for(std::map<const std::wstring, LibraryEnumItem*>::iterator iter = items.begin(); iter != items.end(); ++iter) {
      item_names.push_back(iter->first);
    }
  }

  for(size_t i = 0; i < item_names.size(); ++i) {
    const std::wstring& item_name = item_names[i];
    if(item_name.rfind(mthd_str, 0) == 0 && unique_names.find(item_name) == unique_names.end()) {
      unique_names.insert(item_name);
      found_completion.push_back(std::pair<int, std::wstring>(20, item_name));
    }
  }
}

void ContextAnalyzer::GetCompletionMethods(MethodCall* mthd_call, const std::wstring mthd_str, std::set<std::wstring> unique_names, std::vector<std::pair<int, std::wstring> >& found_completion)
{
  while(mthd_call->GetMethodCall()) {
    mthd_call = mthd_call->GetMethodCall();
  }

  // line position
  // get the return type
  Type* rtrn_type = NULL;
  if(mthd_call->GetMethod()) {
    rtrn_type = mthd_call->GetMethod()->GetReturn();
  }
  else if(mthd_call->GetLibraryMethod()) {
    rtrn_type = mthd_call->GetLibraryMethod()->GetReturn();
  }

  if(rtrn_type) {
    Class* klass = nullptr; LibraryClass* lib_klass = nullptr;
    if(GetProgramOrLibraryClass(rtrn_type, klass, lib_klass)) {
      const std::wstring check_mthd_str = rtrn_type->GetName() + L':' + mthd_str;

      if(klass) {
        std::vector<Method*> klass_mthds = klass->GetMethods();
        for(size_t i = 0; i < klass_mthds.size(); ++i) {
          Method* klass_mthd = klass_mthds[i];
          const std::wstring klass_mthd_name = klass_mthd->GetEncodedName();
          if(klass_mthd_name.rfind(check_mthd_str, 0) == 0) {
            size_t short_name_start_index = klass_mthd_name.find_first_of(L':');
            const size_t short_name_end_index = klass_mthd_name.find_last_of(L':');
            if(short_name_start_index != std::wstring::npos && short_name_end_index != std::wstring::npos) {
              ++short_name_start_index;
              const std::wstring short_name = klass_mthd_name.substr(short_name_start_index, short_name_end_index - short_name_start_index);
              unique_names.insert(short_name);
              found_completion.push_back(std::pair<int, std::wstring>(2, short_name));
            }
          }
        }
      }
      else {
        std::map<const std::wstring, LibraryMethod*> klass_lib_mthds = lib_klass->GetMethods();
        std::map<const std::wstring, LibraryMethod*>::iterator iter;
        for(iter = klass_lib_mthds.begin(); iter != klass_lib_mthds.end(); ++iter) {
          const std::wstring klass_lib_mthd_name = iter->first;
          if(klass_lib_mthd_name.rfind(check_mthd_str, 0) == 0) {
            size_t short_name_start_index = klass_lib_mthd_name.find_first_of(L':');
            const size_t short_name_end_index = klass_lib_mthd_name.find_last_of(L':');
            if(short_name_start_index != std::wstring::npos && short_name_end_index != std::wstring::npos) {
              ++short_name_start_index;
              const std::wstring short_name = klass_lib_mthd_name.substr(short_name_start_index, short_name_end_index - short_name_start_index);
              unique_names.insert(short_name);
              found_completion.push_back(std::pair<int, std::wstring>(2, short_name));
            }
          }
        }
      }
    }
  }
}

bool ContextAnalyzer::GetSignature(Method* method, const std::wstring var_str, const std::wstring mthd_str, std::vector<Method*> &found_methods, std::vector<LibraryMethod*> & found_lib_methods)
{
  Class* context_klass = method->GetClass();

  if(var_str.empty() && !mthd_str.empty()) {
    FindSignatureMethods(context_klass, nullptr, mthd_str, found_methods, found_lib_methods);
    return !found_methods.empty();
  }
  else if(method && context_klass) {
    // local variables
    SymbolTable* sym_tbl_local = method->GetSymbolTable();
    if(!sym_tbl_local) {
      SymbolTableManager* tables = MethodTables(method);
      sym_tbl_local = tables ? tables->GetSymbolTable(method->GetParsedName()) : nullptr;
    }
    std::vector<SymbolEntry*> entries = sym_tbl_local ? sym_tbl_local->GetEntries() : std::vector<SymbolEntry*>();
    for(size_t i = 0; i < entries.size(); ++i) {
      SymbolEntry* entry = entries[i];
      const std::wstring full_var_name = entry->GetName();
      const size_t short_var_pos = full_var_name.find_last_of(L':');
      if(short_var_pos != std::wstring::npos) {
        const std::wstring short_var_name = full_var_name.substr(short_var_pos + 1, full_var_name.size() - short_var_pos - 1);
        if(short_var_name == var_str) {
          FindSignatureClass(entry->GetType(), mthd_str, context_klass, found_methods, found_lib_methods, false);
          return !found_methods.empty() || !found_lib_methods.empty();
        }
      }
    }

    // instance and class variables
    SymbolTable* cls_sym_table = context_klass ? context_klass->GetSymbolTable() : nullptr;
    entries = cls_sym_table ? cls_sym_table->GetEntries() : std::vector<SymbolEntry*>();
    for(size_t i = 0; i < entries.size(); ++i) {
      SymbolEntry* entry = entries[i];
      const std::wstring full_var_name = entry->GetName();
      const size_t short_var_pos = full_var_name.find_last_of(L':');
      if(short_var_pos != std::wstring::npos) {
        const std::wstring short_var_name = full_var_name.substr(short_var_pos + 1, full_var_name.size() - short_var_pos - 1);
        if(short_var_name == var_str) {
          FindSignatureClass(entry->GetType(), mthd_str, context_klass, found_methods, found_lib_methods, false);
          return !found_methods.empty() || !found_lib_methods.empty();
        }
      }
    }
  }

  return false;
}

void ContextAnalyzer::FindSignatureClass(Type* type, const std::wstring mthd_str, Class* context_klass, std::vector<Method*> &found_methods, std::vector<LibraryMethod*>& found_lib_methods, bool is_completion)
{
  Class* klass = nullptr; LibraryClass* lib_klass = nullptr;

  switch(type->GetType()) {
  case NIL_TYPE:
    break;

  case BOOLEAN_TYPE:
    lib_klass = SearchLibraryClasses(BOOL_CLASS_ID, program->GetLibUses(context_klass->GetFileName()));
    break;

  case BYTE_TYPE:
    lib_klass = SearchLibraryClasses(BYTE_CLASS_ID, program->GetLibUses(context_klass->GetFileName()));

    break;

  case CHAR_TYPE:
    lib_klass = SearchLibraryClasses(CHAR_CLASS_ID, program->GetLibUses(context_klass->GetFileName()));
    break;

  case INT_TYPE:
    lib_klass = SearchLibraryClasses(INT_CLASS_ID, program->GetLibUses(context_klass->GetFileName()));
    break;

  case FLOAT_TYPE:
    lib_klass = SearchLibraryClasses(FLOAT_CLASS_ID, program->GetLibUses(context_klass->GetFileName()));
    break;

  case CLASS_TYPE:
    klass = SearchProgramClasses(type->GetName());
    if(!klass) {
      lib_klass = SearchLibraryClasses(type->GetName(), program->GetLibUses(context_klass->GetFileName()));
    }
    break;

  case FUNC_TYPE:
    break;

  case ALIAS_TYPE:
    break;

  case VAR_TYPE:
    break;
  }

  if(is_completion) {
    FindCompletionMethods(klass, lib_klass, mthd_str, found_methods, found_lib_methods);
  }
  else {
    FindSignatureMethods(klass, lib_klass, mthd_str, found_methods, found_lib_methods);
  }
}

void ContextAnalyzer::FindCompletionMethods(Class* klass, LibraryClass* lib_klass, const std::wstring mthd_str, std::vector<Method*>& found_methods, std::vector<LibraryMethod*>& found_lib_methods)
{
  if(klass) {
    std::vector<Method*> methods = klass->GetMethods();
    const std::wstring search_str = L':' + mthd_str;
    for(size_t i = 0; i < methods.size(); ++i) {
      const std::wstring mthd_name = methods[i]->GetName();
      if(mthd_name.find(search_str, 0) != std::wstring::npos) {
        found_methods.push_back(methods[i]);
      }
    }
  }
  else if(lib_klass) {
    std::map<const std::wstring, LibraryMethod*> lib_methods = lib_klass->GetMethods();
    const std::wstring search_str = L':' + mthd_str;
    for(std::map<const std::wstring, LibraryMethod*>::iterator iter = lib_methods.begin(); iter != lib_methods.end(); ++iter) {
      if(iter->first.find(search_str, 0) != std::wstring::npos) {
        found_lib_methods.push_back(iter->second);
      }
    }
  }
}

void ContextAnalyzer::FindSignatureMethods(Class* klass, LibraryClass* lib_klass, const std::wstring mthd_str, std::vector<Method*>& found_methods, std::vector<LibraryMethod*>& found_lib_methods)
{
  if(klass) {
    std::vector<Method*> methods = klass->GetMethods();
    const std::wstring search_str = L':' + mthd_str;
    for(size_t i = 0; i < methods.size(); ++i) {
      const std::wstring mthd_name = methods[i]->GetName();
      if(mthd_name.find(search_str, 0) != std::wstring::npos) {
        found_methods.push_back(methods[i]);
      }
    }
  }
  else if(lib_klass) {
    std::map<const std::wstring, LibraryMethod*> lib_methods = lib_klass->GetMethods();
    const std::wstring search_str = L':' + mthd_str;
    for(std::map<const std::wstring, LibraryMethod*>::iterator iter = lib_methods.begin(); iter != lib_methods.end(); ++iter) {
      if(iter->first.find(search_str, 0) != std::wstring::npos) {
        found_lib_methods.push_back(iter->second);
      }
    }
  }
}

//
// definitions
//

bool ContextAnalyzer::GetDefinition(Class* klass, const int line_num, const int line_pos, Class*& found_klass)
{
  std::vector<Statement*> decelerations = klass->GetStatements();
  for(size_t i = 0; i < decelerations.size(); ++i) {
    if(decelerations[i]->GetStatementType() == DECLARATION_STMT) {
      Declaration* deceleration = static_cast<Declaration*>(decelerations[i]);

      const int start_line = deceleration->GetLineNumber();
      const int start_pos = deceleration->GetLinePosition();
      const int end_pos = deceleration->GetEndLinePosition();

      if(start_line - 1 == line_num && start_pos <= line_pos && end_pos >= line_pos) {
        const std::wstring search_name = deceleration->GetEntry()->GetType()->GetName();
        found_klass = SearchProgramClasses(search_name);
        return found_klass != nullptr;
      }
    }
  }

  return false;
}

bool ContextAnalyzer::GetDefinition(Method* &method, const int line_num, const int line_pos, std::wstring& found_name,
                                    int& found_line, int& found_start_pos, int& found_end_pos, Class* &klass,
                                    Enum*& eenum, EnumItem*& eenum_item)
{
  // find matching expressions
  std::vector<Expression*> all_expressions;
  Expression* found_expression = nullptr;
  bool is_alt = false;

  if(LocateExpression(method, line_num, line_pos, found_expression, found_name, is_alt, all_expressions)) {
    // Look up the symbol entry — try method's own table, then the
    // analyzer's SymbolTableManager, then fall back to the expression's entry
    SymbolEntry* found_entry = nullptr;
    SymbolTable* sym_table = method->GetSymbolTable();
    if(!sym_table) {
      SymbolTableManager* tables = MethodTables(method);
      sym_table = tables ? tables->GetSymbolTable(method->GetParsedName()) : nullptr;
    }
    if(sym_table) {
      const std::wstring entry_name = method->GetName() + L':' + found_name;
      found_entry = sym_table->GetEntry(entry_name);
    }
    // Fall back to the expression's own entry
    if(!found_entry && found_expression) {
      if(found_expression->GetExpressionType() == METHOD_CALL_EXPR) {
        found_entry = static_cast<MethodCall*>(found_expression)->GetEntry();
      }
      else if(found_expression->GetExpressionType() == VAR_EXPR) {
        found_entry = static_cast<Variable*>(found_expression)->GetEntry();
      }
    }

    // found variable — look up its type's class/enum definition.
    if(found_entry && found_entry->GetType()) {
      const std::wstring search_name = found_entry->GetType()->GetName();
      // found class
      klass = SearchProgramClasses(search_name);
      if(klass && klass->GetLineNumber() > 0) {
        return true;
      }
      else {
        // found enum
        eenum = SearchProgramEnums(search_name);
        if(eenum && eenum->GetLineNumber() > 0) {
          return true;
        }
      }
    }
    // found enum
    else if(found_expression && found_expression->GetExpressionType() == METHOD_CALL_EXPR && static_cast<MethodCall*>(found_expression)->GetEnumItem()) {
      MethodCall* mthd_call = static_cast<MethodCall*>(found_expression);
      eenum = SearchProgramEnums(found_name);
      if(eenum) {
        std::map<const std::wstring, EnumItem*> eenum_items = eenum->GetItems();
        std::map<const std::wstring, EnumItem*>::iterator result = eenum_items.find(mthd_call->GetMethodName());
        if(result != eenum_items.end()) {
          eenum_item = result->second;
        }
        return true;
      }
    }
    // found method
    else {
      for(size_t i = 0; i < all_expressions.size(); ++i) {
        Expression* expr = all_expressions[i];
        if(expr->GetExpressionType() == METHOD_CALL_EXPR) {
          MethodCall* mthd_call = static_cast<MethodCall*>(expr);
          if(mthd_call->GetMethodName() == found_name && mthd_call->GetMethod()) {
            method = mthd_call->GetMethod();
            return true;
          }
          // Constructor / static call with cursor on the class token (e.g. `Counter`
          // in `Counter->New()`): match the variable token to the class via the
          // resolved Method, so go-to-definition jumps to the class declaration.
          if(mthd_call->GetVariableName() == found_name && mthd_call->GetMethod() &&
             mthd_call->GetMethod()->GetClass()) {
            klass = mthd_call->GetMethod()->GetClass();
            if(klass->GetLineNumber() > 0) {
              return true;
            }
          }
        }
      }
    }
  }

  return false;
}

//
// declarations
//
bool ContextAnalyzer::GetHover(Method* method, const int line_num, const int line_pos,
                               std::wstring& found_name, int& found_line, int& found_start_pos, int& found_end_pos,
                               Expression* &found_expression, SymbolEntry* &found_entry)
{
  // find matching expressions
  found_expression = nullptr;
  found_entry = nullptr;

  std::vector<Expression*> all_expressions; bool is_alt = false;
  if(LocateExpression(method, line_num, line_pos, found_expression, found_name, is_alt, all_expressions)) {
    // function/method lookup
    if(is_alt) {
      if(found_expression->GetExpressionType() == METHOD_CALL_EXPR || found_expression->GetExpressionType() == VAR_EXPR) {
        return true;
      }
    }
    // variable lookup
    else {
      SymbolTable* cls_table = method->GetClass() ? method->GetClass()->GetSymbolTable() : nullptr;
      if(cls_table) {
        const std::wstring class_entry_name = method->GetClass()->GetName() + L':' + found_name;
        found_entry = cls_table->GetEntry(class_entry_name);
        if(found_entry) {
          return true;
        }
      }

      SymbolTable* mthd_table = method->GetSymbolTable();
      if(!mthd_table) {
        SymbolTableManager* tables = MethodTables(method);
        mthd_table = tables ? tables->GetSymbolTable(method->GetParsedName()) : nullptr;
      }
      if(mthd_table) {
        const std::wstring method_entry_name = method->GetName() + L':' + found_name;
        found_entry = mthd_table->GetEntry(method_entry_name);
        if(found_entry) {
          return true;
        }
      }
      // Fall back to expression's entry
      if(!found_entry && found_expression) {
        if(found_expression->GetExpressionType() == METHOD_CALL_EXPR) {
          found_entry = static_cast<MethodCall*>(found_expression)->GetEntry();
        }
        else if(found_expression->GetExpressionType() == VAR_EXPR) {
          found_entry = static_cast<Variable*>(found_expression)->GetEntry();
        }
        if(found_entry) {
          return true;
        }
      }
      // Constructor / static-style call (e.g. `Counter->New()`): no entry/variable,
      // but the resolved Method points back to the class. Caller renders via the class.
      if(!found_entry && found_expression && found_expression->GetExpressionType() == METHOD_CALL_EXPR) {
        MethodCall* mc = static_cast<MethodCall*>(found_expression);
        if(!mc->GetEntry() && !mc->GetVariable() && mc->GetMethod() && mc->GetMethod()->GetClass()) {
          return true;
        }
      }
    }
  }

  // Declaration-position fallback: LocateExpression omits declaration LHS
  // (e.g. `counter` in `counter := ...`) to avoid synthetic Variable nodes.
  // Match directly against the SymbolEntry's own declaration position.
  auto match_entry_decl = [&](SymbolEntry* entry) -> bool {
    if(!entry || entry->GetLineNumber() != line_num + 1) {
      return false;
    }
    const std::wstring entry_full_name = entry->GetName();
    const size_t sep = entry_full_name.find_last_of(L':');
    const std::wstring bare_name = (sep != std::wstring::npos) ? entry_full_name.substr(sep + 1) : entry_full_name;
    const int start_pos = entry->GetLinePosition() - 1;
    const int end_pos = start_pos + (int)bare_name.size();
    if(start_pos <= line_pos && line_pos <= end_pos) {
      found_entry = entry;
      found_name = bare_name;
      found_line = entry->GetLineNumber();
      found_start_pos = start_pos;
      found_end_pos = end_pos;
      return true;
    }
    return false;
  };

  SymbolTableManager* tables = MethodTables(method);
  std::vector<SymbolEntry*> local_entries = tables ? tables->GetEntries(method->GetParsedName()) : std::vector<SymbolEntry*>();
  for(size_t i = 0; i < local_entries.size(); ++i) {
    if(match_entry_decl(local_entries[i])) {
      return true;
    }
  }
  if(method->GetClass()) {
    std::vector<SymbolEntry*> class_entries = tables ? tables->GetEntries(method->GetClass()->GetName()) : std::vector<SymbolEntry*>();
    for(size_t i = 0; i < class_entries.size(); ++i) {
      if(match_entry_decl(class_entries[i])) {
        return true;
      }
    }
  }

  return false;
}

//
// declarations
//
bool ContextAnalyzer::GetDeclaration(Method* method, const int line_num, const int line_pos, std::wstring& found_name, int& found_line, int& found_start_pos, int& found_end_pos)
{
  // find matching expressions
  std::vector<Expression*> all_expressions;
  Expression* found_expression = nullptr;
  bool is_alt = false;

  if(LocateExpression(method, line_num, line_pos, found_expression, found_name, is_alt, all_expressions)) {
    // function/method lookup
    if(is_alt) {
      Method* called_method = static_cast<MethodCall*>(found_expression)->GetMethod();
      if(called_method) {
        found_name = called_method->GetName();
        found_line = called_method->GetLineNumber();
        found_start_pos = called_method->GetLinePosition();
        found_end_pos = called_method->GetReturn()->GetLinePosition();

        return true;
      }
    }
    // variable lookup
    else {
      SymbolTable* cls_table = method->GetClass() ? method->GetClass()->GetSymbolTable() : nullptr;
      SymbolEntry* found_entry = nullptr;
      if(cls_table) {
        const std::wstring class_entry_name = method->GetClass()->GetName() + L':' + found_name;
        found_entry = cls_table->GetEntry(class_entry_name);
      }
      if(found_entry && found_entry->GetLineNumber() > 0 && found_entry->GetLinePosition() > 0) {
        found_name = found_entry->GetName();
        size_t var_name_pos = found_name.find_last_of(L':');
        if(var_name_pos != std::wstring::npos) {
          found_name = found_name.substr(var_name_pos + 1, found_name.size() - var_name_pos - 1);
        }
        // Return 1-based positions; the caller (diag_find_declaration)
        // converts to 0-based with `- 1`.
        found_line = found_entry->GetLineNumber();
        found_start_pos = found_end_pos = found_entry->GetLinePosition();
        found_end_pos += (int)found_name.size();

        return true;
      }
      else {
        SymbolTable* mthd_table = method->GetSymbolTable();
        if(!mthd_table) {
          SymbolTableManager* tables = MethodTables(method);
          mthd_table = tables ? tables->GetSymbolTable(method->GetParsedName()) : nullptr;
        }
        const std::wstring method_entry_name = method->GetName() + L':' + found_name;
        found_entry = mthd_table ? mthd_table->GetEntry(method_entry_name) : nullptr;
        if(found_entry && found_entry->GetLineNumber() > 0 && found_entry->GetLinePosition() > 0) {
          found_name = found_entry->GetName();
          size_t var_name_pos = found_name.find_last_of(L':');
          if(var_name_pos != std::wstring::npos) {
            found_name = found_name.substr(var_name_pos + 1, found_name.size() - var_name_pos - 1);
          }
          found_line = found_entry->GetLineNumber();
          found_start_pos = found_end_pos = found_entry->GetLinePosition();
          found_end_pos += (int)found_name.size();

          return true;
        }
      }

      // Fallback for inferred-type locals: find the earliest matching
      // expression as the declaration site
      {
        int best_line = INT_MAX;
        int best_start = 0, best_end = 0;
        bool found = false;

        for(size_t i = 0; i < all_expressions.size(); ++i) {
          Expression* expr = all_expressions[i];
          if(!expr || expr->GetLineNumber() <= 0 || expr->GetLinePosition() <= 0) {
            continue;
          }

          bool matches = false;
          if(expr->GetExpressionType() == METHOD_CALL_EXPR) {
            MethodCall* mc = static_cast<MethodCall*>(expr);
            matches = (mc->GetVariableName() == found_name);
          }
          else if(expr->GetExpressionType() == VAR_EXPR) {
            Variable* var = static_cast<Variable*>(expr);
            matches = (var->GetName() == found_name);
          }

          if(matches && expr->GetLineNumber() < best_line) {
            best_line = expr->GetLineNumber();
            best_start = expr->GetLinePosition();
            best_end = best_start + (int)found_name.size();
            found = true;
          }
        }

        if(found) {
          found_line = best_line;
          found_start_pos = best_start;
          found_end_pos = best_end;
          return true;
        }
      }
    }
  }

  return false;
}


Declaration* ContextAnalyzer::FindDeclaration(Class* klass, const int line_num, const int line_pos)
{
  std::vector<Expression*> expressions;

  std::vector<Statement*> decelerations = klass->GetStatements();
  for(size_t i = 0; i < decelerations.size(); ++i) {
    if(decelerations[i]->GetStatementType() == DECLARATION_STMT) {
      Declaration* deceleration = static_cast<Declaration*>(decelerations[i]);

      const int start_line = deceleration->GetLineNumber();
      const int start_pos = deceleration->GetLinePosition();
      const int end_pos = deceleration->GetEndLinePosition();

      if(start_line - 1 == line_num && start_pos <= line_pos && end_pos >= line_pos) {
        return deceleration;
      }
    }
  }

  return nullptr;
}

std::vector<Expression*> ContextAnalyzer::FindExpressions(Method* method, const int line_num, const int line_pos, bool &is_var, bool& is_cls)
{
  std::vector<Expression*> matched_expressions;
  is_var = true;
  is_cls = false;

  // find matching expressions
  std::vector<Expression*> all_expressions;
  Expression* found_expression = nullptr;
  std::wstring found_name;
  bool is_alt = false;

  if(LocateExpression(method, line_num, line_pos, found_expression, found_name, is_alt, all_expressions)) {
    for(size_t i = 0; i < all_expressions.size(); ++i) {
      Expression* expression = all_expressions[i];
      switch(expression->GetExpressionType()) {
      case VAR_EXPR: {
        Variable* variable = static_cast<Variable*>(expression);
        if(variable->GetName() == found_name) {
          if(variable->GetEntry() && !variable->GetEntry()->IsLocal()) {
            is_cls = true;
          }
          matched_expressions.push_back(expression);
        }
      }
        break;

      case METHOD_CALL_EXPR: {
        MethodCall* method_call = static_cast<MethodCall*>(expression);
        if(method_call->GetVariableName() == found_name) {
          matched_expressions.push_back(expression);
        }
        else if(method_call->GetMethodName() == found_name) {
          matched_expressions.push_back(expression);
          is_var = false;
        }
      }
        break;

      default:
        break;
      }
    }
  }

  // find method calls associated with methods
  if(matched_expressions.empty()) {
    GetMethodCallExpressions(line_num, line_pos, is_var, matched_expressions);
  }

  return matched_expressions;
}

void ContextAnalyzer::GetMethodCallExpressions(const int line_num, const int line_pos, bool &is_var, std::vector<Expression*> &matched_expressions)
{
  std::vector<ParsedBundle*> bundles = program->GetBundles();
  for(auto bundle : bundles) {
    std::vector<Class*> classes = bundle->GetClasses();
    for(auto klass : classes) {
      std::vector<Method*> methods = klass->GetMethods();
      for(auto method : methods) {
        const int mthd_line_num = method->GetLineNumber() - 1;
        if(mthd_line_num == line_num) {
          const std::wstring mthd_long_name = method->GetName();
          const size_t mthd_long_name_index = mthd_long_name.find(':');
          if(mthd_long_name_index != std::wstring::npos) {
            const std::wstring mthd_name = mthd_long_name.substr(mthd_long_name_index + 1);
            const int start_pos = method->GetMidLinePosition();
            const int end_pos = start_pos + (int)mthd_name.size();
            if(start_pos < line_pos && end_pos > line_pos) {
              is_var = false;
              const std::vector<MethodCall*> method_calls = method->GetMethodCalls();
              if(method_calls.empty()) {
                MethodCall* method_call = TreeFactory::Instance()->MakeMethodCall(method->GetFileName(), method->GetLineNumber(), method->GetLinePosition(),
                                                                                  method->GetEndLineNumber(), method->GetEndLinePosition(), L"#", method->GetName());
                method_call->SetMethod(method);
                matched_expressions.push_back(method_call);
              }
              else {
                for(auto method_call : method_calls) {
                  matched_expressions.push_back(method_call);
                }
              }
            }
          }
        }
      }
    }
  }
}

bool ContextAnalyzer::LocateExpression(Method* method, const int line_num, const int line_pos, Expression*& found_expression,
                                       std::wstring& found_name, bool &is_alt, std::vector<Expression*>& all_expressions)
{
  // get all expressions
  all_expressions = method->GetExpressions();

  // local entries — add variable references (not declarations, to avoid
  // temporary Variable allocations that accumulate across requests)
  SymbolTableManager* tables = MethodTables(method);
  std::vector<SymbolEntry*> local_entries = tables ? tables->GetEntries(method->GetParsedName()) : std::vector<SymbolEntry*>();
  for(size_t i = 0; i < local_entries.size(); ++i) {
    SymbolEntry* local_entry = local_entries[i];

    // add variable references
    const std::vector<Variable*> variables = local_entry->GetVariables();
    for(size_t j = 0; j < variables.size(); ++j) {
      all_expressions.push_back(variables[j]);
    }
  }

  // instance and class entries
  std::vector<SymbolEntry*> class_entries = tables ? tables->GetEntries(method->GetClass()->GetName()) : std::vector<SymbolEntry*>();
  for(size_t i = 0; i < class_entries.size(); ++i) {
    SymbolEntry* class_entry = class_entries[i];

    // add variable references
    const std::vector<Variable*> variables = class_entry->GetVariables();
    for(size_t j = 0; j < variables.size(); ++j) {
      all_expressions.push_back(variables[j]);
    }
  }

  // class declarations
  std::vector<Expression*> class_dclrs = method->GetClass()->GetExpressions();
  for(size_t i = 0; i < class_dclrs.size(); ++i) {
    all_expressions.push_back(class_dclrs[i]);
  }

  // find expression
  std::wstring alt_found_name;
  for(size_t i = 0; !found_expression && i < all_expressions.size(); ++i) {
    Expression* expression = all_expressions[i];
    if(expression->GetLineNumber() == line_num + 1) {
      int start_pos = expression->GetLinePosition() - 1;
      int end_pos = start_pos;

      int alt_start_pos = -1;
      int alt_end_pos = -1;

      switch(expression->GetExpressionType()) {
      case VAR_EXPR: {
        Variable* variable = static_cast<Variable*>(expression);
        found_name = variable->GetName();
        end_pos += (int)found_name.size();
        // the trace of a model is the compiler's, and is written at the 'sample' or 'observe' that passes it on
        if(found_name == L"prob$trace") {
          start_pos = end_pos = -1;
        }
      }
        break;

      case METHOD_CALL_EXPR: {
        MethodCall* method_call = static_cast<MethodCall*>(expression);
        if(method_call->GetEntry()) {
          found_name = method_call->GetVariableName();
          end_pos += (int)found_name.size();

          alt_found_name = method_call->GetMethodName();
          alt_start_pos = alt_end_pos = method_call->GetMidLinePosition() - 1;
          alt_end_pos += (int)alt_found_name.size();
        }
        else if(method_call->GetMethod()) {
          // Variable/class token is primary, method name is alt — matches branch 1.
          // For constructor / static-style calls (e.g. `Counter->New()`) the variable
          // token holds the class name; the method name lives at mid_line_pos.
          found_name = method_call->GetVariableName();
          end_pos += (int)found_name.size();

          alt_found_name = method_call->GetMethodName();
          alt_start_pos = alt_end_pos = method_call->GetMidLinePosition() - 1;
          alt_end_pos += (int)alt_found_name.size();
        }
        else if(method_call->GetCallType() == ENUM_CALL) {
          found_name = method_call->GetVariableName();
          end_pos += (int)found_name.size();

          alt_found_name = method_call->GetMethodName();
          end_pos = method_call->GetEndLinePosition() - 1;
        }
        else {
          found_name = L"@self";
          end_pos += (int)found_name.size();

          alt_found_name = method_call->GetMethodName();
          alt_start_pos = alt_end_pos = method_call->GetMidLinePosition() - 1;
          alt_end_pos += (int)alt_found_name.size();
        }
      }
        break;

      default:
        break;
      }

      // '?->' and '??' desugar to synthesized Try()/Otherwise() calls that have
      // no method-name token in the source: their mid position aliases the
      // receiver variable (or is unset). Suppress the alt range so the receiver
      // token resolves to the variable instead of a phantom method; when the
      // synthesized call has no receiver token of its own either (empty
      // variable slot / '@self'), suppress its primary range too so the real
      // receiver Variable node and chained calls get to match instead.
      if(expression->GetExpressionType() == METHOD_CALL_EXPR) {
        MethodCall* head_call = static_cast<MethodCall*>(expression);
        const int mid_pos = head_call->GetMidLinePosition();
        if(mid_pos <= 0 || mid_pos == expression->GetLinePosition()) {
          alt_start_pos = alt_end_pos = -1;
          if(head_call->GetVariableName().empty() || found_name == L"@self") {
            start_pos = end_pos = -1;
          }
        }

        // 'observe holds;' is 'prob$trace->Condition(holds)' at the 'observe': no trace and no 'Condition' is written there
        if(head_call->GetVariableName() == L"prob$trace") {
          start_pos = end_pos = alt_start_pos = alt_end_pos = -1;
        }
      }

      if((start_pos <= line_pos && end_pos >= line_pos) || (alt_start_pos <= line_pos && alt_end_pos >= line_pos)) {
        if((alt_start_pos <= line_pos && alt_end_pos >= line_pos) || found_name == L"@self") {
          found_name = alt_found_name;
          is_alt = true;
        }
        else {
          is_alt = false;
        }

        found_expression = expression;
        return true;
      }

      // not on the head token: check chained calls (a->b()->c(), and the real
      // call behind a synthesized Try()/Otherwise() from '?->'/'??'). The
      // method-name position is the mid when recorded; chains built by the
      // identifier-context parser path leave mid at -1 and carry the method
      // token's position as their own line position instead.
      if(expression->GetExpressionType() == METHOD_CALL_EXPR) {
        for(MethodCall* chained = expression->GetMethodCall(); chained; chained = chained->GetMethodCall()) {
          const int chained_mid = chained->GetMidLinePosition() > 0
            ? chained->GetMidLinePosition()
            : static_cast<Expression*>(chained)->GetLinePosition();
          if(chained_mid > 0 && !chained->GetMethodName().empty() &&
             static_cast<Expression*>(chained)->GetLineNumber() == line_num + 1) {
            const int chained_start = chained_mid - 1;
            const int chained_end = chained_start + (int)chained->GetMethodName().size();
            if(chained_start <= line_pos && chained_end >= line_pos) {
              found_name = chained->GetMethodName();
              is_alt = true;
              found_expression = chained;
              return true;
            }
          }
        }
      }
    }
  }

  return false;
}

bool ContextAnalyzer::LocateExpression(Class* klass, const int line_num, const int line_pos, Expression*& found_expression,
                                       std::wstring& found_name, bool& is_alt, std::vector<Expression*>& all_expressions)
{
  // class declarations
  std::vector<Statement*> class_dclrs = klass->GetStatements();
  for(size_t i = 0; i < class_dclrs.size(); ++i) {
    Declaration* class_dclr = static_cast<Declaration*> (class_dclrs[i]);
    std::vector<Variable*> variables = class_dclr->GetEntry()->GetVariables();
    for(size_t j = 0; j < variables.size(); ++j) {
      all_expressions.push_back(variables[j]);
    }
  }

  // find expression
  std::wstring alt_found_name;
  for(size_t i = 0; !found_expression && i < all_expressions.size(); ++i) {
    Expression* expression = all_expressions[i];
    if(expression->GetLineNumber() == line_num + 1) {
      const int start_pos = expression->GetLinePosition() - 1;
      int end_pos = start_pos;

      int alt_start_pos = -1;
      int alt_end_pos = -1;

      switch(expression->GetExpressionType()) {
      case VAR_EXPR: {
        Variable* variable = static_cast<Variable*>(expression);
        found_name = variable->GetName();
        end_pos += (int)found_name.size();
      }
        break;

      case METHOD_CALL_EXPR: {
        MethodCall* method_call = static_cast<MethodCall*>(expression);
        if(method_call->GetEntry()) {
          found_name = method_call->GetVariableName();
          end_pos += (int)found_name.size();

          alt_found_name = method_call->GetMethodName();
          alt_start_pos = alt_end_pos = method_call->GetMidLinePosition() - 1;
          alt_end_pos += (int)alt_found_name.size();
        }
        else {
          found_name = L"@self";
          end_pos += (int)found_name.size();

          alt_found_name = method_call->GetMethodName();
          alt_start_pos = alt_end_pos = method_call->GetMidLinePosition() - 1;
          alt_end_pos += (int)alt_found_name.size();
        }
      }
        break;

      default:
        break;
      }

      if((start_pos <= line_pos && end_pos >= line_pos) || (alt_start_pos <= line_pos && alt_end_pos >= line_pos)) {
        if((alt_start_pos <= line_pos && alt_end_pos >= line_pos) || found_name == L"@self") {
          found_name = alt_found_name;
          is_alt = true;
        }
        else {
          is_alt = false;
        }

        found_expression = expression;
        return true;
      }
    }
  }

  return false;
}

#endif
//
// END: diagnostics operations
//
