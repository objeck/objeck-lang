/***************************************************************************
 * Defines internal language types.
 *
 * Copyright (c) 2025, Randy Hollines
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

#include <string>
#include <vector>
#include <unordered_map>
#include <functional>
#include <algorithm>
#include <iostream>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <assert.h>
#ifndef _WIN32
#include <stdint.h>
#include <stdlib.h>
#else
#include <windows.h>
#endif
#include "../shared/instrs.h"
#include "../shared/sys.h"
#include "../shared/traps.h"
#include "../shared/num_parse.h"

#ifdef _DEBUG
#include "../shared/logger.h"
#endif

/****************************
 * A failure the compiler cannot continue past: an unreadable or stale
 * library, an unresolvable external class, an internal inconsistency.
 *
 * The back end used to print the text to stderr and call exit(1), which
 * ends the process -- fatal for any host that embeds the compiler (the
 * language server, the REPL). It throws this instead. The message is
 * exactly the text that was printed, without the trailing newline.
 *
 * Whoever drives the compiler decides what a fatal error means:
 *  - the command line (Compile in compiler.cpp) prints the message to
 *    stderr and exits with status 1, as before
 *  - an embedding host (ObjeckLang::Compile, the diagnostics library)
 *    catches it and reports the message as an error
 * ContextAnalyzer::Analyze, IntermediateEmitter::Translate,
 * ItermediateOptimizer::Optimize and the FileEmitter constructor may all
 * throw it, so a new entry point must catch it too.
 ****************************/
class CompilerFatal : public std::runtime_error {
  std::wstring message;

  static std::string Narrow(const std::wstring& text) {
    std::string out;
    out.reserve(text.size());
    for(const wchar_t ch : text) {
      out.push_back(ch > 0 && ch < 128 ? static_cast<char>(ch) : '?');
    }
    return out;
  }

 public:
  explicit CompilerFatal(const std::wstring& m) : std::runtime_error(Narrow(m)), message(m) {
  }

  // not GetMessage: <windows.h> defines that as a macro
  const std::wstring& Message() const {
    return message;
  }
};

// The compiler's passes recurse over the parse tree, so an expression as deep as the stack ends the
// process. True when this thread has less stack left than a pass needs to finish what it is at; the
// pass then reports the nesting as an error. The parser's own limits (Parser::STACK_BUDGET,
// MAX_CHAIN_OPERATORS) come first, and are chosen for an 8 MB stack: this holds for any other.
bool StackIsLow();
// what is said then, by every pass
extern const wchar_t* const STACK_IS_LOW_MESSAGE;

// A function value packs the callee as FUNC_VALUE_TAG | class id << 16 | method id; the VM
// reads each id back as an unsigned 16-bit field. Ids are plain ints in the compiler, and
// the old int16_t casts sign-extended any id >= 32768 into the class and tag bits.
// A class or method past 65535 cannot be encoded: refuse it instead of mis-calling.
inline INT64_VALUE PackFunctionValue(const int cls_id, const int method_id)
{
  if(cls_id < 0 || cls_id > 0xFFFF || method_id < 0 || method_id > 0xFFFF) {
    throw CompilerFatal(L"Error: a function reference cannot encode class id " + std::to_wstring(cls_id) +
                        L", method id " + std::to_wstring(method_id) +
                        L": at most 65536 classes and 65536 methods per class can be referenced as function values");
  }
  return FUNC_VALUE_TAG | ((INT64_VALUE)cls_id << 16) | (INT64_VALUE)method_id;
}

namespace frontend {
  /****************************
   * ParseNode base class
   ****************************/
  class ParseNode {
  protected:
    std::wstring file_name;
    int line_num;
    int line_pos;

  public:
    ParseNode(const std::wstring &f, const int l, const int p) {
      file_name = f;
      line_num = l;
      line_pos = p;
    }

    virtual ~ParseNode() {
    }

    inline std::wstring GetFileName() {
      return file_name;
    }

    inline int GetLineNumber() {
      return line_num;
    }

    inline int GetLinePosition() {
      return line_pos;
    }

    void SetLinePosition(int p) {
      line_pos = p;
    }

    // for a node made in place of another
    void SetPlace(ParseNode* node) {
      file_name = node->file_name;
      line_num = node->line_num;
      line_pos = node->line_pos;
    }
  };

  /****************************
   * Entry types
   ****************************/
  enum EntryType {
    NIL_TYPE = -4000,
    BOOLEAN_TYPE,
    BYTE_TYPE,
    CHAR_TYPE,
    INT_TYPE,
    FLOAT_TYPE,
    CLASS_TYPE,
    FUNC_TYPE,
    ALIAS_TYPE,
    VAR_TYPE
  };

  /****************************
   * Method types
   ****************************/
  enum MethodType {
    NEW_PUBLIC_METHOD = -5000,
    NEW_PRIVATE_METHOD,
    PUBLIC_METHOD,
    PRIVATE_METHOD
  };

  /****************************
   * Generic type-parameter variance
   ****************************/
  enum GenericVariance {
    GENERIC_INVARIANT = 0,   // default: exact type-argument match
    GENERIC_COVARIANT,       // 'out' T : Foo<Derived> usable as Foo<Base>
    GENERIC_CONTRAVARIANT    // 'in'  T : Foo<Base> usable as Foo<Derived>
  };

  /****************************
   * Method types
   ****************************/
  enum MethodCallType {
    ENUM_CALL = -6000,
    NEW_INST_CALL,
    NEW_ARRAY_CALL,
    NEW_COPY_ARRAY_CALL,
    METHOD_CALL,
    PARENT_CALL
  };

  /******************************
   * Type class
   ****************************/
  class Type {
    friend class TypeFactory;
    EntryType type;
    int dimension;
    std::wstring class_name;
    std::vector<Type*> func_params;
    Type* func_rtrn;
    int func_param_count;
    std::vector<Type*> generic_types;
    std::wstring file_name;
    int line_num;
    int line_pos;

    bool is_resolved;
    void* klass_cache_ptr;
    void* lib_klass_cache_ptr;
    // a method type parameter erased to its bound: the parameter's name (#1242)
    std::wstring method_generic;
    // a class type parameter resolved to its bound: the parameter's name. The
    // in-class analysis reads the bound; a caller maps the name to its type
    // argument, so `Get() ~ T` in Holder<T : Compare> is a String to a
    // Holder<String>, not a Compare.
    std::wstring class_generic;
    // The type arguments are the word of the call's writer, 'map->GetValues()<Foo>',
    // and not what the method called is declared to return: a declaration that
    // records them would say more than is known (IntermediateEmitter::DeclaredObject).
    bool is_asserted = false;
    // The type parameter of the method or class being analyzed that this type
    // stands for, when its own name no longer says so: a callee's 'H' mapped
    // to the receiver's type argument, or a method type parameter's binding.
    // Both read as the parameter's bound from there on, and a value of one
    // type parameter then passed for any other with the same bound.
    std::wstring scope_generic;
    // For the type an instruction names (IntermediateEmitter::TypeTerm) and nothing
    // else: the type parameter this type was where it was written, when the type
    // argument of a 'new' was worked out and not written. A type parameter reads as
    // its bound once resolved, and the bound is not what an instance is made with:
    // 'Cell->New(x)' with 'x : U', 'U : Animal', makes no Cell<Animal>. The name of
    // the parameter, or '%' and a name for one of another method's.
    std::wstring term_parameter;
    // the bounds after the first of the method type parameter this stands for,
    // 'T : Named & Aged' (the first is the type's name)
    std::vector<std::wstring> method_generic_bounds;

    Type(Type* t) {
#ifdef _DEBUG
      assert(t);
#endif
      if(t) {
        type = t->type;
        dimension = t->dimension;
        class_name = t->class_name;
        func_rtrn = t->func_rtrn;
        func_params = t->func_params;
        func_param_count = -1;
        line_num = t->line_num;
        line_pos = t->line_pos;
        generic_types = t->generic_types;
        is_resolved = t->is_resolved;
        klass_cache_ptr = t->klass_cache_ptr;
        lib_klass_cache_ptr = t->lib_klass_cache_ptr;
        method_generic = t->method_generic;
        class_generic = t->class_generic;
        is_asserted = t->is_asserted;
        scope_generic = t->scope_generic;
        term_parameter = t->term_parameter;
        method_generic_bounds = t->method_generic_bounds;
      }
    }

    Type(EntryType t, const std::wstring &n, const std::wstring& f, int l, int p) {
      type = t;
      class_name = n;
      file_name = f;
      line_num = l;
      line_pos = p;
      dimension = 0;
      func_rtrn = nullptr;
      func_param_count = -1;

      is_resolved = false;
      klass_cache_ptr = nullptr;
      lib_klass_cache_ptr = nullptr;
    }

    Type(EntryType t, const std::wstring f, const int l, const int p) {
      type = t;
      dimension = 0;
      func_rtrn = nullptr;
      func_param_count = -1;
      file_name = f;
      line_num = l;
      line_pos = p;
      is_resolved = false;
      klass_cache_ptr = nullptr;
      lib_klass_cache_ptr = nullptr;
    }

    Type(std::vector<Type*>& p, Type* r) {
      type = FUNC_TYPE;
      dimension = 0;
      func_params = p;
      func_rtrn = r;
      func_param_count = -1;
      line_num = line_pos = -1;

      is_resolved = false;
      klass_cache_ptr = nullptr;
      lib_klass_cache_ptr = nullptr;
    }

    ~Type() {
    }

  public:
    // a method type parameter erased to its bound (#1242): 'T' in Max<T : Compare>
    const std::wstring &GetMethodGeneric() const {
      return method_generic;
    }

    void SetMethodGeneric(const std::wstring &g) {
      method_generic = g;
    }

    // a class type parameter resolved to its bound: 'T' in Holder<T : Compare>
    const std::wstring &GetClassGeneric() const {
      return class_generic;
    }

    void SetClassGeneric(const std::wstring &g) {
      class_generic = g;
    }

    const std::wstring &GetScopeGeneric() const {
      return scope_generic;
    }

    void SetScopeGeneric(const std::wstring &g) {
      scope_generic = g;
    }

    const std::wstring &GetTermParameter() const {
      return term_parameter;
    }

    void SetTermParameter(const std::wstring &g) {
      term_parameter = g;
    }

    bool IsAsserted() const {
      return is_asserted;
    }

    void SetAsserted(bool a) {
      is_asserted = a;
    }

    // whether the type, one of its generic arguments, or a function type's
    // parameter or return came from a method type parameter
    bool HasMethodGeneric() const {
      if(!method_generic.empty()) {
        return true;
      }
      for(size_t i = 0; i < generic_types.size(); ++i) {
        if(generic_types[i] && generic_types[i]->HasMethodGeneric()) {
          return true;
        }
      }
      for(size_t i = 0; i < func_params.size(); ++i) {
        if(func_params[i] && func_params[i]->HasMethodGeneric()) {
          return true;
        }
      }
      return func_rtrn && func_rtrn->HasMethodGeneric();
    }

    // Where a method type parameter stands in this type, as paths: '' for the
    // type itself, '.g<i>' a generic argument, '.f<i>' a function parameter and
    // '.r' a function's return (#1242). A library's .obl keeps these, because
    // its signatures carry the bound a parameter was erased to, not the mark.
    const std::vector<std::wstring> &GetMethodGenericBounds() const {
      return method_generic_bounds;
    }

    void SetMethodGenericBounds(const std::vector<std::wstring> &b) {
      method_generic_bounds = b;
    }

    void GetMethodGenericMarks(const std::wstring &path, std::vector<std::pair<std::wstring, std::wstring> > &marks) const {
      if(!method_generic.empty()) {
        // 'T', or 'T&Lib.Aged' with the bounds after its first
        std::wstring mark = method_generic;
        for(size_t i = 0; i < method_generic_bounds.size(); ++i) {
          mark += L'&' + method_generic_bounds[i];
        }
        marks.push_back(std::make_pair(path, mark));
      }
      for(size_t i = 0; i < generic_types.size(); ++i) {
        if(generic_types[i]) {
          generic_types[i]->GetMethodGenericMarks(path + L".g" + std::to_wstring(i), marks);
        }
      }
      for(size_t i = 0; i < func_params.size(); ++i) {
        if(func_params[i]) {
          func_params[i]->GetMethodGenericMarks(path + L".f" + std::to_wstring(i), marks);
        }
      }
      if(func_rtrn) {
        func_rtrn->GetMethodGenericMarks(path + L".r", marks);
      }
    }

    // sets a mark at a path GetMethodGenericMarks produced; false if the type has no such part
    bool SetMethodGenericAt(const std::wstring &path, const std::wstring &mark) {
      if(path.empty()) {
        method_generic_bounds.clear();
        size_t start = mark.find(L'&');
        method_generic = mark.substr(0, start);
        while(start != std::wstring::npos) {
          const size_t end = mark.find(L'&', start + 1);
          const std::wstring bound = mark.substr(start + 1, end == std::wstring::npos ? end : end - start - 1);
          if(!bound.empty()) {
            method_generic_bounds.push_back(bound);
          }
          start = end;
        }
        return true;
      }
      if(path.size() < 2 || path[0] != L'.') {
        return false;
      }
      const wchar_t kind = path[1];
      size_t end = path.find(L'.', 1);
      if(end == std::wstring::npos) {
        end = path.size();
      }
      const std::wstring rest = path.substr(end);
      if(kind == L'r') {
        return func_rtrn && func_rtrn->SetMethodGenericAt(rest, mark);
      }
      // The path comes from a library's generic marks; a damaged one has no
      // index here, and std::stoul's throw ended obc. It is not a mark.
      size_t index = 0;
      if(!objeck_parse::ToIndex(path.substr(2, end - 2), index)) {
        return false;
      }
      if(kind == L'g') {
        return index < generic_types.size() && generic_types[index] && generic_types[index]->SetMethodGenericAt(rest, mark);
      }
      if(kind == L'f') {
        return index < func_params.size() && func_params[index] && func_params[index]->SetMethodGenericAt(rest, mark);
      }
      return false;
    }

    static Type* CharStringType();

    void SetType(EntryType t) {
      type = t;

      is_resolved = false;
      klass_cache_ptr = nullptr;
      lib_klass_cache_ptr = nullptr;
    }

    EntryType GetType() {
      return type;
    }

    void SetGenerics(const std::vector<Type*>& g) {
      generic_types = g;

      is_resolved = false;
      klass_cache_ptr = nullptr;
      lib_klass_cache_ptr = nullptr;
    }

    std::vector<Type*> GetGenerics() {
      return generic_types;
    }

    bool HasGeneric(Type* type) {
       bool found = false;

       for(auto& generic_type : generic_types) {
          found = generic_type->GetName() == type->GetName();
       }

       return found;
    }

    bool HasGenerics() {
      return generic_types.size() > 0;
    }

    void SetDimension(int d) {
      dimension = d;

      is_resolved = false;
      klass_cache_ptr = nullptr;
      lib_klass_cache_ptr = nullptr;
    }

    void SetResolved(bool r) {
      is_resolved = r;
    }

    bool IsResolved() {
      return is_resolved;
    }

    void SetClassPtr(void* k) {
      klass_cache_ptr = k;
    }

    void* GetClassPtr() {
      return klass_cache_ptr;
    }

    void SetLibraryClassPtr(void* l) {
      lib_klass_cache_ptr = l;
    }

    void* GetLibraryClassPtr() {
      return lib_klass_cache_ptr;
    }

    std::vector<Type*> GetFunctionParameters() {
      return func_params;
    }

    void SetFunctionParameters(const std::vector<Type*> &p) {
      func_params = p;
    }

    int GetFunctionParameterCount() {
      if(func_param_count < 0) {
        return (int)func_params.size();
      }

      return func_param_count;
    }

    void SetFunctionParameterCount(int c) {
      func_param_count = c;

      is_resolved = false;
      klass_cache_ptr = nullptr;
      lib_klass_cache_ptr = nullptr;
    }

    Type* GetFunctionReturn() {
      return func_rtrn;
    }

    void SetFunctionReturn(Type* r) {
      func_rtrn = r;

      is_resolved = false;
      klass_cache_ptr = nullptr;
      lib_klass_cache_ptr = nullptr;
    }

    int GetDimension() {
      return dimension;
    }

    void SetName(const std::wstring &n) {
      class_name = n;

      is_resolved = false;
      klass_cache_ptr = nullptr;
      lib_klass_cache_ptr = nullptr;
    }

    const std::wstring GetName() {
      return class_name;
    }

    inline void Set(Type* t) {
      if(t) {
        type = t->type;
        dimension = t->dimension;
        class_name = t->class_name;
        func_rtrn = t->func_rtrn;
        func_params = t->func_params;
        func_param_count = -1;
        line_num = t->line_num;
        generic_types = t->generic_types;
        is_resolved = t->is_resolved;
        klass_cache_ptr = t->klass_cache_ptr;
        lib_klass_cache_ptr = t->lib_klass_cache_ptr;
        is_asserted = t->is_asserted;
      }
    }

    const std::wstring GetFileName() {
      return file_name;
    }

    int GetLineNumber() {
      return line_num;
    }

    int GetLinePosition() {
      return line_pos;
    }
  };

  /******************************
   * TypeFactory class
   ****************************/
  class TypeFactory {
    // Per-thread binding, for the same reason as TreeFactory: a ParsedProgram owns
    // its types and binds this while being parsed or analyzed. See tree.h and
    // issue #659.
    static thread_local TypeFactory* instance;
    std::vector<Type*> types;

  public:
    TypeFactory() {
    }

    ~TypeFactory() {
      Clear();
    }

    // The factory bound to this thread, or a lazily created per-thread fallback.
    static TypeFactory* Instance();

    // Binds `factory` for this thread and returns the previous binding.
    // Prefer ScopedProgramFactories to calling this directly.
    static TypeFactory* Bind(TypeFactory* factory) {
      TypeFactory* previous = instance;
      instance = factory;
      return previous;
    }

    void Clear() {
      while(!types.empty()) {
        Type* tmp = types.back();
        types.pop_back();
        // delete
        delete tmp;
        tmp = nullptr;
      }

      // Does NOT delete `instance`; the owning ParsedProgram does that.
    }

    Type* MakeType(EntryType type, const std::wstring file_name, const int line_num, const int line_pos) {
      Type* tmp = new Type(type, file_name, line_num, line_pos);
      types.push_back(tmp);
      return tmp;
    }

    Type* MakeType(EntryType type, const std::wstring &name) {
      Type* tmp = new Type(type, name, L"", -1, -1);
      types.push_back(tmp);
      return tmp;
    }

    Type* MakeType(EntryType type) {
      Type* tmp = new Type(type, L"", -1, -1);
      types.push_back(tmp);
      return tmp;
    }

    Type* MakeType(EntryType type, const std::wstring& name, const std::wstring& file_name, const int line_num, const int line_pos) {
      Type* tmp = new Type(type, name, file_name, line_num, line_pos);
      types.push_back(tmp);
      return tmp;
    }

    Type* MakeType(std::vector<Type*>& func_params, Type* rtrn_type) {
      Type* tmp = new Type(func_params, rtrn_type);
      types.push_back(tmp);
      return tmp;
    }

    Type* MakeType(Type* type) {
      Type* tmp = new Type(type);
      types.push_back(tmp);
      return tmp;
    }

    std::vector<Type*>& GetTypes() {
      return types;
    }
  };

  /********************************
   * Routines for parsing library
   * encode strings
   ********************************/
  class TypeParser {
    static void ParseFuncStr(const std::wstring& param_str, size_t& index);
    static void SetFuncType(frontend::Type* func_type);

  public:
    static std::vector<frontend::Type*> ParseParameters(const std::wstring& param_str);
    static frontend::Type* ParseType(const std::wstring& type_name);
    static std::vector<frontend::Type*> ParseGenerics(size_t& index, const std::wstring& param_str);
  };

  // static array holders
  struct IntStringHolder {
    INT64_VALUE* value;
    int length;
  };

  struct FloatStringHolder {
    FLOAT_VALUE* value;
    int length;
  };

  struct ByteStringHolder {
    char* value;
    int length;
  };

  struct BoolStringHolder {
    bool* value;
    int length;
  };

  bool EndsWith(std::wstring const& str, std::wstring const& ending);
  void RemoveSubString(std::wstring& str_in, const std::wstring& find);

  //
  // Jagged arrays (#1246; docs/JAGGED_ARRAYS_DESIGN.md). 'Int[][]' is a one-
  // dimensional array of the row type '$Int[]', a class name only the compiler
  // uses: object arrays already work everywhere, and the row type turns back
  // into the array it names where an element is read or written.
  //

  // '$Int[]', '$System.String[][]'
  inline bool IsRowTypeName(const std::wstring &name) {
    return name.size() > 3 && name[0] == L'$' && name.compare(name.size() - 2, 2, L"[]") == 0;
  }

  // the row type for 'levels' levels of 'base' ('Int', 'System.String'): levels 1 is '$Int[]'
  inline std::wstring RowTypeName(const std::wstring &base, int levels) {
    std::wstring name = L"$" + base;
    for(int i = 0; i < levels; ++i) {
      name += L"[]";
    }
    return name;
  }

  // a row type's base ('Int', 'System.String') and its number of levels
  inline std::wstring RowTypeBase(const std::wstring &name, int &levels) {
    levels = 0;
    std::wstring base = name.substr(1);
    while(base.size() > 2 && base.compare(base.size() - 2, 2, L"[]") == 0) {
      base.erase(base.size() - 2);
      levels++;
    }
    return base;
  }

  // the base type's name as a row type spells it
  inline std::wstring RowBaseName(Type* type) {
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

  // the array a row type names: '$Int[]' is Int[], '$Int[][]' is '$Int[]' with dimension 1
  inline Type* RowElementType(Type* row) {
    int levels = 0;
    const std::wstring base = RowTypeBase(row->GetName(), levels);
    Type* element;
    if(levels > 1) {
      element = TypeFactory::Instance()->MakeType(CLASS_TYPE, RowTypeName(base, levels - 1));
    }
    else if(base == L"Bool") {
      element = TypeFactory::Instance()->MakeType(BOOLEAN_TYPE);
    }
    else if(base == L"Byte") {
      element = TypeFactory::Instance()->MakeType(BYTE_TYPE);
    }
    else if(base == L"Char") {
      element = TypeFactory::Instance()->MakeType(CHAR_TYPE);
    }
    else if(base == L"Int") {
      element = TypeFactory::Instance()->MakeType(INT_TYPE);
    }
    else if(base == L"Float") {
      element = TypeFactory::Instance()->MakeType(FLOAT_TYPE);
    }
    else {
      element = TypeFactory::Instance()->MakeType(CLASS_TYPE, base);
    }
    element->SetDimension(1);
    return element;
  }
}

namespace backend {
  /****************************
   * IntermediateDeclaration
   * class
   ****************************/
  class IntermediateDeclaration {
    instructions::ParamType type;
    std::wstring name;
    bool is_bool;
    std::wstring type_name;

  public:
    IntermediateDeclaration(const std::wstring &n, instructions::ParamType t, bool b = false, const std::wstring &tn = L"") {
      type = t;
      name = n;
      is_bool = b;
      type_name = tn;
    }

    // Which class an object, or an element of an object array, is of: its full name,
    // or nothing when the declaration does not say (a type parameter; an array taken
    // as an element; a temporary that holds objects of several classes). For a
    // function value, its type: "m.(o.System.String,i,)~o.?", where 'o.?' is an object
    // of a class not said and an enum is the Int it is held as.
    const std::wstring& GetTypeName() const {
      return type_name;
    }

    // whether the declaration of a type is followed by which class or function type
    static bool HasTypeName(instructions::ParamType t) {
      return t == instructions::OBJ_PARM || t == instructions::OBJ_ARY_PARM || t == instructions::FUNC_PARM;
    }

    // a Bool, which the program holds as an Int; the debug information keeps the difference
    bool IsBool() {
      return is_bool;
    }

    instructions::ParamType GetType() {
      return type;
    }

    const std::wstring GetName() {
      return name;
    }

    IntermediateDeclaration* Copy() {
      return new IntermediateDeclaration(name, type, is_bool, type_name);
    }

    // The type parameters of the declaring class ('$0') say nothing in a class below
    // it: a parent is named without type arguments.
    void ForgetClassParameters() {
      type_name = MapTypeParameters(type_name, [](const std::wstring &parameter) {
        return parameter[0] == L'$' ? std::wstring() : parameter;
      });
    }

    IntermediateDeclaration* CopyForChild() {
      IntermediateDeclaration* copy = Copy();
      copy->ForgetClassParameters();
      return copy;
    }

    // A method inlined into another: its type parameters, and its class's, are not
    // those of the method it is now in. Each inlined call has its own, '&3$0' and
    // '&3%T' for the fourth, for the verifier to find what they stand for there.
    // Returns the next number that is free.
    int InlineTypeParameters(int first) {
      int next = first + 1;
      type_name = MapTypeParameters(type_name, [&](const std::wstring &parameter) {
        if(parameter[0] != L'&') {
          return L'&' + std::to_wstring(first) + parameter;
        }
        const size_t end = parameter.find_first_of(L"$%");
        const int number = first + 1 + std::stoi(parameter.substr(1, end - 1));
        next = (std::max)(next, number + 1);
        return L'&' + std::to_wstring(number) + parameter.substr(end);
      });
      return next;
    }

    // a declaration's type name with each type parameter in it ('$0', '%T', '&2$0')
    // replaced, by '?' when nothing is given for it
    static std::wstring MapTypeParameters(const std::wstring &type_name, const std::function<std::wstring(const std::wstring&)> &map) {
      std::wstring mapped;
      for(size_t i = 0; i < type_name.size();) {
        // (at its start or after an 'o.', and in no name otherwise)
        if(type_name[i] == L'$' || type_name[i] == L'%' || type_name[i] == L'&') {
          const size_t end = (std::min)(type_name.find_first_of(L",>)*", i), type_name.size());
          const std::wstring parameter = map(type_name.substr(i, end - i));
          mapped += parameter.empty() && i > 0 ? std::wstring(L"?") : parameter;
          i = end;
        }
        else {
          mapped += type_name[i++];
        }
      }
      return mapped;
    }
  };

  // a method's return type name when it is an enum, which no class is called
  static const wchar_t* const RETURNS_ENUM = L"#";

  /****************************
   * The ids of the classes a program holds, by name
   ****************************/
  class ClassIds {
    std::unordered_map<std::wstring, int> ids;
    std::unordered_map<std::wstring, int> type_ids;
    std::vector<std::wstring> types;

  public:
    void Add(const std::wstring &name, int id) {
      ids[name] = id;
    }

    // the types a declaration names by more than a class, once each
    const std::vector<std::wstring>& GetTypes() const {
      return types;
    }

    int IdOf(const std::wstring &name) {
      if(name.empty()) {
        return instructions::DCLR_CLASS_UNSAID;
      }
      if(name[0] == L'$' || name[0] == L'%' || name[0] == L'&' || name.back() == L'>') {
        const std::pair<std::unordered_map<std::wstring, int>::iterator, bool> added = type_ids.insert(std::make_pair(name, (int)types.size()));
        if(added.second) {
          types.push_back(L"o." + name);
        }
        return instructions::DCLR_TYPE_FIRST - added.first->second;
      }
      std::unordered_map<std::wstring, int>::const_iterator found = ids.find(name);
      return found == ids.end() ? instructions::DCLR_CLASS_ABSENT : found->second;
    }

    // what an instruction that makes, casts or tests an object says of the type
    // arguments it names ('Cell<o.Dog,>'): the type's place in the list plus one, 0
    // when it names none
    int TermOf(const std::wstring &name) {
      if(name.empty()) {
        return 0;
      }
      const std::pair<std::unordered_map<std::wstring, int>::iterator, bool> added = type_ids.insert(std::make_pair(name, (int)types.size()));
      if(added.second) {
        types.push_back(L"o." + name);
      }
      return added.first->second + 1;
    }
  };

  /****************************
   * IntermediateDeclarations
   * class
   ****************************/
  class IntermediateDeclarations {
    std::vector<IntermediateDeclaration*> declarations;

    void WriteInt(int value, OutputStream &out_stream) {
      out_stream.WriteInt(value);
    }

    void WriteString(const std::wstring &in, OutputStream &out_stream) {
      out_stream.WriteString(in);
    }

  public:
    IntermediateDeclarations() {
    }

    ~IntermediateDeclarations() {
      while(!declarations.empty()) {
        IntermediateDeclaration* tmp = declarations.back();
        declarations.pop_back();
        // delete
        delete tmp;
        tmp = nullptr;
      }
    }

    static const wchar_t* KindName(instructions::ParamType kind) {
      switch(kind) {
      case instructions::CHAR_PARM:
        return L"CHAR_PARM";
      case instructions::INT_PARM:
        return L"INT_PARM";
      case instructions::FLOAT_PARM:
        return L"FLOAT_PARM";
      case instructions::BYTE_ARY_PARM:
        return L"BYTE_ARY_PARM";
      case instructions::CHAR_ARY_PARM:
        return L"CHAR_ARY_PARM";
      case instructions::INT_ARY_PARM:
        return L"INT_ARY_PARM";
      case instructions::FLOAT_ARY_PARM:
        return L"FLOAT_ARY_PARM";
      case instructions::OBJ_PARM:
        return L"OBJ_PARM";
      case instructions::OBJ_ARY_PARM:
        return L"OBJ_ARY_PARM";
      case instructions::FUNC_PARM:
        return L"FUNC_PARM";
      }
      return L"?";
    }

    void AddParameter(IntermediateDeclaration* parameter) {
      declarations.push_back(parameter);
    }

    std::vector<IntermediateDeclaration*> GetParameters() {
      return declarations;
    }

    // Number of local slots the declarations occupy (not counting the and/or
    // slot 0). A func-ref takes two slots, so this is not GetParameters().size().
    int GetSlotCount() {
      int slots = 0;
      for(size_t i = 0; i < declarations.size(); ++i) {
        slots += declarations[i]->GetType() == instructions::FUNC_PARM ? 2 : 1;
      }
      return slots;
    }

    void Debug(bool has_and_or) {
      if(declarations.size() > 0) {
        size_t index = has_and_or ? 1 : 0;
        GetLogger() << L"memory types:" << std::endl;
        if(has_and_or) {
          GetLogger() << L"  0: INT_PARM" << std::endl;
        }

        for(size_t i = 0; i < declarations.size(); ++i, ++index) {
          IntermediateDeclaration* entry = declarations[i];

          GetLogger() << L"  " << index << L": " << KindName(entry->GetType());
          if(!entry->GetTypeName().empty()) {
            GetLogger() << L" '" << entry->GetTypeName() << L"'";
          }
          GetLogger() << std::endl;
          if(entry->GetType() == instructions::FUNC_PARM) {
            ++index;
          }
        }
      }
      else {
        GetLogger() << L"memory types: none" << std::endl;
      }
    }

    // A library names the classes of its declarations, a program gives their ids
    // ('class_ids', which is nullptr for a library): see docs/ARCHITECTURE_MAP.md.
    void Write(bool is_debug, ClassIds* class_ids, OutputStream &out_stream) {
      WriteInt((int)declarations.size(), out_stream);
      for(size_t i = 0; i < declarations.size(); ++i) {
        IntermediateDeclaration* entry = declarations[i];
        WriteInt(is_debug && entry->IsBool() ? entry->GetType() + instructions::BOOL_PARM_MARK : entry->GetType(), out_stream);
        if(is_debug) {
          WriteString(entry->GetName(), out_stream);
        }
        if(IntermediateDeclaration::HasTypeName(entry->GetType())) {
          if(class_ids && entry->GetType() != instructions::FUNC_PARM) {
            WriteInt(class_ids->IdOf(entry->GetTypeName()), out_stream);
          }
          else {
            WriteString(entry->GetTypeName(), out_stream);
          }
        }
      }
    }
  };
}
