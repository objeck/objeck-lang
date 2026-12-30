/***************************************************************************
 * Language parse tree.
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

#include <fstream>
#include <algorithm>
#include <iostream>
#include <sstream>
#include <iomanip>
#include <set>
#include <string>
#include <list>
#include <vector>
#include <stack>
#include <queue>
#include <map>
#include <unordered_set>
#include <unordered_map>
#include <exception>
#include <stdlib.h>
#include <assert.h>
#include "linker.h"
#include "diagnostic.h"
#include "../shared/instrs.h"

#ifdef _DEBUG
#include "../shared/logger.h"
#endif

#define SELF_ID L"@self"
#define PARENT_ID L"@parent"
#define BOOL_CLASS_ID L"System.$Bool"
#define BYTE_CLASS_ID L"System.$Byte"
#define INT_CLASS_ID L"System.$Int"
#define FLOAT_CLASS_ID L"System.$Float"
#define CHAR_CLASS_ID L"System.$Char"
#define NIL_CLASS_ID L"System.$Nil"
#define VAR_CLASS_ID L"System.$Var"
#define BASE_ARRAY_CLASS_ID L"System.$BaseArray"
// a function type written as a function-reference argument, `(Int) ~ Int`;
// the parser hangs the type on a variable of this name (#1183)
#define FUNC_TYPE_MARKER L"#func_type#"
// the class a map literal constructs, until the analyzer knows what the literal
// is assigned to or returned as; and the same once an error has said why it cannot
#define MAP_LITERAL_MARKER L"#map_literal#"
#define MAP_LITERAL_REJECTED L"#map_literal_rejected#"

namespace frontend {
  class TreeFactory;
  class Variable;
  class MethodCall;
  class Class;
  class Method;
  class Enum;
  class OperationAssignment;
  class ParsedProgram;
  class Assignment;

  /****************************
   * StatementType enum
   ****************************/
  enum StatementType {
    DECLARATION_STMT,
    ASSIGN_STMT,
    ADD_ASSIGN_STMT,
    SUB_ASSIGN_STMT,
    MUL_ASSIGN_STMT,
    DIV_ASSIGN_STMT,
    STRING_CONCAT_STMT,
    METHOD_CALL_STMT,
    SIMPLE_STMT,
    IF_STMT,
    BREAK_STMT,
    CONTINUE_STMT,
    DO_WHILE_STMT,
    WHILE_STMT,
    FOR_STMT,
    SELECT_STMT,
    ENUM_STMT,
    RETURN_STMT,
    LEAVING_STMT,
    CRITICAL_STMT,
    SYSTEM_STMT,
    EMPTY_STMT,
    TRY_STMT,
    USING_STMT
  };

  /****************************
   * SymbolEntry class
   ****************************/
  class SymbolEntry : public ParseNode {
    friend class TreeFactory;
    std::vector<Variable*> variables;
    int id;
    std::wstring name;
    Type* type;
    bool is_static;
    bool is_local;
    bool is_self;
    bool is_param;
    bool is_loaded;
    bool is_closure;
    // a 'ref' parameter (#1243): its slot holds a one-element array, the
    // caller's cell, and every use of the name is that element
    bool is_reference = false;
    bool is_cast_to_class_alone = false;

  SymbolEntry(const std::wstring &file_name, const int line_num, const int line_pos, const std::wstring &n, Type* t,
        bool s, bool c, bool e = false) : ParseNode(file_name, line_num, line_pos) {
      name = n;
      id = -1;
      type = t;
      is_static = s;
      is_local = c;
      is_self = e;
      is_param = is_loaded = false;
      is_closure = false;
    }

    ~SymbolEntry() {
    }

  public:
    void SetParameter() {
      is_param = true;
    }

    void SetReference(bool r) {
      is_reference = r;
    }

    bool IsReference() {
      return is_reference;
    }

    bool IsParameter() {
      return is_param;
    }

    void WasLoaded() {
      is_loaded = true;
    }

    // assigned a value cast to a generic class alone, 'x := b->As(Cell)': its type arguments are
    // not known, in that class as outside it
    void SetCastToClassAlone() {
      is_cast_to_class_alone = true;
    }

    bool IsCastToClassAlone() const {
      return is_cast_to_class_alone;
    }

    bool IsLoaded() {
      return is_loaded;
    }

    void SetClosureEntry() {
      is_closure = true;
    }

    bool IsClosureEntry() {
      return is_closure;
    }

    void SetType(Type* t) {
      type =  t;
    }

    Type* GetType() {
      return type;
    }

    bool IsStatic() {
      return is_static;
    }

    bool IsLocal() {
      return is_local;
    }

    const std::wstring GetName() const {
      return name;
    }

    int GetId() {
      return id;
    }

    bool IsSelf() {
      return is_self;
    }

    void AddVariable(Variable* v) {
      variables.push_back(v);
    }

    const std::vector<Variable*> GetVariables() {
      return variables;
    }

    void SetId(int i);
    SymbolEntry* Copy();
  };

  /****************************
   * ScopeTable class
   ****************************/
  class ScopeTable {
    std::map<const std::wstring, SymbolEntry*> entries;
    ScopeTable* parent;
    std::vector<ScopeTable*> children;
    int child_pos;

  public:
    ScopeTable(ScopeTable* p) {
      parent = p;
      child_pos = 0;
    }

    ~ScopeTable() {
      // clean up
      while(!children.empty()) {
        ScopeTable* tmp = children.back();
        children.pop_back();
        // delete
        delete tmp;
        tmp = nullptr;
      }
    }

    std::vector<SymbolEntry*> GetEntries();

    SymbolEntry* GetEntry(const std::wstring &name);

    bool AddEntry(SymbolEntry* e) {
      if(GetEntry(e->GetName())) {
        return false;
      }
      // add
      entries.insert(std::pair<std::wstring, SymbolEntry*>(e->GetName(), e));
      return true;
    }

    ScopeTable* GetParent() {
      return parent;
    }

    ScopeTable* GetNextChild() {
      if(child_pos < (int)children.size()) {
        return children[child_pos++];
      }

      return nullptr;
    }

    void AddChild(ScopeTable* c) {
      children.push_back(c);
    }

    // Reset child_pos cursor recursively. The LSP diags layer re-runs
    // ContextAnalyzer::Analyze on every request; without this reset, the
    // second walk's NewScope()/GetNextChild() returns nullptr and lookups
    // silently fail.
    void ResetIteration() {
      child_pos = 0;
      for(size_t i = 0; i < children.size(); ++i) {
        children[i]->ResetIteration();
      }
    }
  };

  /****************************
   * SymbolTable class
   ****************************/
  class SymbolTable {
    ScopeTable *head, *parse_ptr, *iter_ptr;
    std::vector<SymbolEntry*> entries;

  public:
    SymbolTable() {
      head = parse_ptr = iter_ptr = new ScopeTable(nullptr);
    }

    ~SymbolTable() {
      delete head;
      head = nullptr;
    }

    // Reset the iter_ptr cursor (and recursively the child_pos cursors of
    // every ScopeTable in the tree) back to the head. Required between
    // repeated ContextAnalyzer::Analyze invocations on the same program.
    void ResetIterPtr() {
      iter_ptr = head;
      if(head) {
        head->ResetIteration();
      }
    }

    std::vector<SymbolEntry*> GetEntries() {
      return entries;
    }

    SymbolEntry* GetEntry(const std::wstring &name);

    bool AddEntry(SymbolEntry* e, bool is_var = false);

    void NewParseScope() {
      ScopeTable* tmp = parse_ptr;
      parse_ptr = new ScopeTable(tmp);
      tmp->AddChild(parse_ptr);
    }

    void PreviousParseScope() {
      if(parse_ptr) {
        parse_ptr = parse_ptr->GetParent();
      }
    }

    void NewScope() {
      if(iter_ptr) {
        iter_ptr = iter_ptr->GetNextChild();
      }
    }

    void PreviousScope() {
      if(iter_ptr) {
        iter_ptr = iter_ptr->GetParent();
      }
    }

    int GetDepth() {
      int count = 0;

      ScopeTable* tmp = iter_ptr;
      while(tmp) {
        count++;
        tmp = tmp->GetParent();
      }

      return count;
    }
  };

  /****************************
   * SymbolTableManager class
   ****************************/
  class SymbolTableManager {
    std::stack<SymbolTable*> scope;
    std::map<const std::wstring, SymbolTable*> tables;

  public:
    SymbolTableManager() {
    }

    ~SymbolTableManager() {
      // clean up
      std::map<const std::wstring, SymbolTable*>::iterator iter;
      for(iter = tables.begin(); iter != tables.end(); ++iter) {
        SymbolTable* tmp = iter->second;
        delete tmp;
        tmp = nullptr;
      }
      tables.clear();
    }

    // Reset iter_ptr cursors on every cached SymbolTable. Called at the
    // start of each ContextAnalyzer::Analyze to keep repeated diags
    // requests deterministic.
    void ResetAllIterations() {
      std::map<const std::wstring, SymbolTable*>::iterator iter;
      for(iter = tables.begin(); iter != tables.end(); ++iter) {
        if(iter->second) {
          iter->second->ResetIterPtr();
        }
      }
    }

    void NewParseScope() {
      scope.push(new SymbolTable);
    }

    void PreviousParseScope(const std::wstring &namescope) {
      if(GetSymbolTable(namescope)) {
        return;
      }

      tables.insert(std::pair<std::wstring, SymbolTable*>(namescope, scope.top()));
      scope.pop();
    }

    SymbolTable* CurrentParseScope() {
      return scope.top();
    }

    std::vector<SymbolEntry*> GetEntries(const std::wstring &namescope) {
      std::vector<SymbolEntry*> entries;
      std::map<const std::wstring, SymbolTable*>::iterator result = tables.find(namescope);
      if(result != tables.end()) {
        entries = result->second->GetEntries();
      }

      return entries;
    }

    SymbolTable* GetSymbolTable(const std::wstring &namescope) {
      std::map<const std::wstring, SymbolTable*>::iterator result = tables.find(namescope);
      if(result != tables.end()) {
        return result->second;
      }

      return nullptr;
    }

#ifdef _DIAG_LIB
    std::vector<std::wstring> GetNamescopes() {
      std::vector<std::wstring> namescopes;

      std::map<const std::wstring, SymbolTable*>::iterator iter;
      for(iter = tables.begin(); iter != tables.end(); ++iter) {
        namescopes.push_back(iter->first);
      }

      return namescopes;
    }
#endif
  };

  /****************************
   * Statement base class
   ****************************/
  class Statement : public ParseNode {
    int end_line_num;
    int end_line_pos;
  public:
    Statement(const std::wstring &f, const int l, const int p, const int el, const int ep) : ParseNode(f, l, p) {
      end_line_num = el;
      end_line_pos = ep;
    }

    virtual ~Statement() {
    }

    inline int GetEndLineNumber() {
      return end_line_num;
    }

    inline int GetEndLinePosition() {
      return end_line_pos;
    }

    virtual StatementType GetStatementType() = 0;
  };

  /****************************
   * StatementList class
   ****************************/
  class StatementList {
    friend class TreeFactory;
    std::vector<Statement*> statements;

    StatementList() {
    }

    ~StatementList() {
    }

  public:
    std::vector<Statement*> GetStatements() {
      return statements;
    }

    void PrependStatement(Statement* s) {
      statements.insert(statements.begin(), s);
    }

    void InsertStatement(Statement* s, size_t index) {
      statements.insert(statements.begin() + index, s);
    }

    void AddStatement(Statement* s) {
      statements.push_back(s);
    }
  };

  /****************************
   * ExpressionType enum
   ****************************/
  enum ExpressionType {
    METHOD_CALL_EXPR,
    COND_EXPR,
    VAR_EXPR,
    NIL_LIT_EXPR,
    CHAR_LIT_EXPR,
    INT_LIT_EXPR,
    FLOAT_LIT_EXPR,
    BOOLEAN_LIT_EXPR,
    AND_EXPR,
    BIT_XOR_EXPR,
    BIT_NOT_EXPR,
    BIT_AND_EXPR,
    BIT_OR_EXPR,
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
    SHL_EXPR,
    SHR_EXPR,
    CHAR_STR_EXPR,
    STAT_ARY_EXPR,
    STR_CONCAT_EXPR,
    LAMBDA_EXPR,
    STMT_SEQ_EXPR
  };

  /****************************
   * Expression base class
   ****************************/
  class Expression : public ParseNode {
    friend class TreeFactory;

  protected:
    Type* base_type;
    Type* eval_type;
    Type* cast_type;
    Type* type_of;
    bool conversion_checked = false;
    bool to_own_type = false;
    // The target of the cast written on the value, where a conversion that follows has its own:
    // 'o : Other := b->As(Named)' is checked as a Named, then as an Other. One target held both,
    // and the conversion's took the written one's place (ContextAnalyzer::KeepWrittenTarget).
    Class* written_to_class = nullptr;
    LibraryClass* written_to_lib_class = nullptr;
    Type* written_to_type = nullptr;
    // the cast written on a number, where a conversion to another numeric type follows it (SetConversionType)
    Type* written_cast_type = nullptr;
    bool conversion_made = false;
    MethodCall* method_call;
    Expression* prev_expr;
    Class* to_class;
    LibraryClass* to_lib_class;
    // the whole type a cast to 'to_class' or 'to_lib_class' names, with the type
    // arguments a generic class is given: what the run-time check compares
    Type* to_type = nullptr;

    Expression(const std::wstring& file_name, const int line_num, const int line_pos) : ParseNode(file_name, line_num, line_pos) {
      base_type = eval_type = cast_type = type_of = nullptr;
      method_call = nullptr;
      prev_expr = nullptr;
      to_class = nullptr;
      to_lib_class = nullptr;
    }

    Expression(const std::wstring& file_name, const int line_num, const int line_pos, Type* t) : ParseNode(file_name, line_num, line_pos) {
      base_type = eval_type = TypeFactory::Instance()->MakeType(t);
      cast_type = nullptr;
      method_call = nullptr;
      prev_expr = nullptr;
      to_class = nullptr;
      to_lib_class = nullptr;
      type_of = nullptr;
    }

    virtual ~Expression() {
    }

  public:
    // the class cast is unwritten and to the type the value has already
    void SetToOwnType(bool t) {
      to_own_type = t;
    }

    bool IsToOwnType() {
      return to_own_type;
    }

    void SetWrittenTarget(Class* c, LibraryClass* l, Type* t) {
      written_to_class = c;
      written_to_lib_class = l;
      written_to_type = t;
    }

    Class* GetWrittenToClass() {
      return written_to_class;
    }

    LibraryClass* GetWrittenToLibraryClass() {
      return written_to_lib_class;
    }

    Type* GetWrittenToType() {
      return written_to_type;
    }

    void SetToClass(Class* t) {
      to_class = t;
    }

    Class* GetToClass() {
      return to_class;
    }

    void SetToLibraryClass(LibraryClass* t) {
      to_lib_class = t;
    }

    LibraryClass* GetToLibraryClass() {
      return to_lib_class;
    }

    void SetToType(Type* t) {
      to_type = t;
    }

    Type* GetToType() {
      return to_type;
    }

    void SetMethodCall(MethodCall* call);

    // detaches the chain without touching it (SetMethodCall ignores Nil)
    void ClearMethodCall() {
      method_call = nullptr;
    }

    void SetPreviousExpression(Expression* e) {
      prev_expr = e;
    }

    MethodCall* GetMethodCall() {
      return method_call;
    }

    Expression* GetPreviousExpression() {
      return prev_expr;
    }

    void SetTypes(Type* t) {
      if(t) {
        base_type = eval_type = TypeFactory::Instance()->MakeType(t);
      }
    }

    // used for target emission
    Type* GetBaseType() {
      return base_type;
    }

    // used for contextual casting
    Type* GetEvalType() {
      return eval_type;
    }

    void SetEvalType(Type* e, bool zd) {
      eval_type = TypeFactory::Instance()->MakeType(e);

      if(!base_type) {
        base_type = eval_type;
      }

      if(zd) {
        eval_type->SetDimension(0);
      }
    }

    void SetCastType(Type* c, bool zd) {
      if(c) {
        cast_type = TypeFactory::Instance()->MakeType(c);
        if(zd) {
          cast_type->SetDimension(0);
        }
      }
    }

    Type* GetCastType() {
      return cast_type;
    }

    // A conversion the analysis makes of the value: a number given to a place of another numeric type
    // ('b->As(Byte) + 0.5', 'f : Float := i->As(Byte)'). The value has one type to be converted to, and the
    // conversion took the place of a cast written on it: 'i->As(Byte) + 0.5' for an i of 301 was 301.5.
    // The written cast is kept beside it, and is made first (IntermediateEmitter::EmitCast).
    void SetConversionType(Type* c, bool zd) {
      if(c && !conversion_made) {
        conversion_made = true;
        if(cast_type && IsNumberType(cast_type) && IsNumberType(c) && cast_type->GetType() != c->GetType()) {
          written_cast_type = cast_type;
        }
      }
      SetCastType(c, zd);
    }

    Type* GetWrittenCastType() {
      return written_cast_type && cast_type && written_cast_type->GetType() != cast_type->GetType() ? written_cast_type : nullptr;
    }

    static bool IsNumberType(Type* type) {
      return type->GetDimension() == 0 && (type->GetType() == BYTE_TYPE || type->GetType() == CHAR_TYPE ||
                                           type->GetType() == INT_TYPE || type->GetType() == FLOAT_TYPE);
    }

    // the types as they are, to put back after a trial analysis: a method
    // that is tried against this argument and not chosen
    void GetTypeState(Type* &base, Type* &eval, Type* &cast) {
      base = base_type;
      eval = eval_type;
      cast = cast_type;
    }

    void SetTypeState(Type* base, Type* eval, Type* cast) {
      base_type = base;
      eval_type = eval;
      cast_type = cast;
    }

    void SetTypeOf(Type* c) {
      type_of = TypeFactory::Instance()->MakeType(c);
    }

    Type* GetTypeOf() {
      return type_of;
    }

    void ClearTypeOf() {
      type_of = nullptr;
    }

    // true the first time: a cast or a 'TypeOf(..)' is held against the type the expression had when it was
    // written, which the analysis replaces
    bool TakeConversionCheck() {
      const bool is_first = !conversion_checked;
      conversion_checked = true;
      return is_first;
    }

    virtual ExpressionType GetExpressionType() = 0;
  };

  /****************************
   * ExpressionList class
   ****************************/
  class ExpressionList {
    friend class TreeFactory;
    std::vector<Expression*> expressions;
    // a call's argument names, "" for a positional one; empty when none is named (#1244)
    std::vector<std::wstring> names;

    ExpressionList() {
    }

    ~ExpressionList() {
    }

  public:
    const std::vector<Expression*> GetExpressions() {
      return expressions;
    }

    void SetExpressions(const std::vector<Expression*> &e) {
      expressions = e;
    }

    bool SetExpression(Expression* e, size_t i) {
      if(i < expressions.size()) {
        expressions[i] = e;
        return true;
      }

      return false;
    }

    void AddExpression(Expression* e) {
      expressions.push_back(e);
    }

    void AddNamedExpression(Expression* e, const std::wstring &n) {
      expressions.push_back(e);
      names.resize(expressions.size());
      names.back() = n;
    }

    bool HasNames() const {
      for(size_t i = 0; i < names.size(); ++i) {
        if(!names[i].empty()) {
          return true;
        }
      }
      return false;
    }

    // the argument shape: "" for each positional argument, then the names in written order
    const std::vector<std::wstring> GetNames() const {
      std::vector<std::wstring> shape = names;
      shape.resize(expressions.size());
      return shape;
    }

    void ClearNames() {
      names.clear();
    }
  };

  /****************************
   * StaticArray class
   ****************************/
  class StaticArray : public Expression {
    friend class TreeFactory;
    int id;
    int dim;
    int cur_width;
    int cur_height;
    ExpressionList* elements;
    ExpressionList* all_elements;
    std::vector<int> sizes;
    bool matching_types;
    ExpressionType cur_type;
    bool matching_lengths;
    // subscript on the literal itself: '["a", "b"][1]' (#1184)
    ExpressionList* indices = nullptr;
    // an element that is not a literal: the array is built when evaluated, in a
    // hidden local, rather than copied from the literal pool (#1245)
    bool is_dynamic = false;
    SymbolEntry* dynamic_entry = nullptr;
    // the holder the numbers of the literal are boxed as (see SetBoxAs)
    Type* box_as = nullptr;
    // of a subscripted literal: what its elements are
    Type* element_type = nullptr;

    // the literal's extent in each dimension, outermost first: '[[1, 2, 3], [4, 5, 6]]'
    // is {2, 3}
    std::vector<int> shape;

    void ComputeShape();
    bool IsRectangular(StaticArray* array, size_t depth);
    Expression* ElementAt(const std::vector<int>& index);

  public:
    StaticArray(const std::wstring& file_name, const int line_num, const int line_pos, ExpressionList* e) : Expression(file_name, line_num, line_pos) {
      elements = e;
      all_elements = nullptr;
      matching_types = matching_lengths = true;
      cur_type = VAR_EXPR;
      cur_width = id = -1;
      cur_height = 0;
      dim = 1;

      Validate(this);
      ComputeShape();
    }

    void Validate(StaticArray* array);

    ~StaticArray() {
    }

    ExpressionType GetExpressionType() {
      return STAT_ARY_EXPR;
    }

    ExpressionList* GetIndices() {
      return indices;
    }

    void SetIndices(ExpressionList* i) {
      indices = i;
    }

    bool IsDynamic() {
      return is_dynamic;
    }

    // literals of an object and a primitive are built at run time too
    void SetDynamic() {
      is_dynamic = true;
    }

    // the holder (IntRef, FloatRef, ...) the numbers of this literal are boxed as: set for the
    // literal of a Vector or CompareVector of that holder (ContextAnalyzer::WrapCollectionLiteral)
    void SetBoxAs(Type* t) {
      box_as = t;
    }

    Type* GetBoxAs() {
      return box_as;
    }

    // a ragged literal, '[[1], [1, 1]]', is one-dimensional: an array of rows (#1246)
    void SetJaggedRows() {
      dim = 1;
      is_dynamic = true;
    }

    void SetElementType(Type* t) {
      element_type = t;
    }

    SymbolEntry* GetDynamicEntry() {
      return dynamic_entry;
    }

    void SetDynamicEntry(SymbolEntry* e) {
      dynamic_entry = e;
    }

    void SetId(int i) {
      id = i;
    }

    int GetId() {
      return id;
    }

    int GetDimension() {
      return dim;
    }

    EntryType GetType() {
      // '[1, 2][0]' keeps the elements' type when the element is wanted as another
      if(element_type) {
        return element_type->GetType();
      }

      // a literal built at run time: its elements' type (#1245)
      if(is_dynamic && GetEvalType()) {
        return GetEvalType()->GetType();
      }

      switch(cur_type) {
      case BOOLEAN_LIT_EXPR:
        return BOOLEAN_TYPE;

      case INT_LIT_EXPR: {
        if(GetEvalType()) {
          if(GetEvalType()->GetType() == BYTE_TYPE) {
            return BYTE_TYPE;
          }
          else if(GetEvalType()->GetType() == CHAR_TYPE) {
            return CHAR_TYPE;
          }
        }

        return INT_TYPE;
      }

      case FLOAT_LIT_EXPR:
        return FLOAT_TYPE;

      case CHAR_LIT_EXPR:
        return CHAR_TYPE;

      case CHAR_STR_EXPR:
        return CLASS_TYPE;

      default:
        break;
      }

      return VAR_TYPE;
    }

    ExpressionList* GetElements() {
      return elements;
    }

    ExpressionList* GetAllElements();

    std::vector<int> GetSizes();

    bool IsMatchingTypes() {
      return matching_types;
    }

    bool IsMatchingLenghts() {
      return matching_lengths;
    }
  };

  /****************************
   * CharacterString class
   ****************************/
  enum CharacterStringSegmentType {
    STRING,
    ENTRY,
    EXPRESSION
  };

  class CharacterStringSegment {
    CharacterStringSegmentType type;
    int id;
    std::wstring str;
    SymbolEntry* entry;
    Method* method;
    LibraryMethod* lib_method;
    Expression* expr;

  public:
    CharacterStringSegment(const std::wstring &s) {
      type = STRING;
      str = s;
      entry = nullptr;
      method = nullptr;
      lib_method = nullptr;
      expr = nullptr;
      id = -1;
    }

    CharacterStringSegment(SymbolEntry* e) {
      type = ENTRY;
      entry = e;
      method = nullptr;
      lib_method = nullptr;
      expr = nullptr;
      id = -1;
    }

    CharacterStringSegment(SymbolEntry* e, Method* m) {
      type = ENTRY;
      entry = e;
      method = m;
      lib_method = nullptr;
      expr = nullptr;
      id = -1;
    }

    CharacterStringSegment(SymbolEntry* e, LibraryMethod* m) {
      type = ENTRY;
      entry = e;
      method = nullptr;
      lib_method = m;
      expr = nullptr;
      id = -1;
    }

    CharacterStringSegment(Expression* x, Method* m, LibraryMethod* lm) {
      type = EXPRESSION;
      expr = x;
      method = m;
      lib_method = lm;
      entry = nullptr;
      id = -1;
    }

    CharacterStringSegmentType GetType() {
      return type;
    }

    ~CharacterStringSegment() {
    }

    const std::wstring GetString() {
      return str;
    }

    SymbolEntry* GetEntry() {
      return entry;
    }

    void SetId(int i) {
      id = i;
    }

    int GetId() {
      return id;
    }

    Method* GetMethod() {
      return method;
    }

    LibraryMethod* GetLibraryMethod() {
      return lib_method;
    }

    Expression* GetExpression() {
      return expr;
    }
  };

  /*************************
   * CharacterString class
   *************************/
  class CharacterString : public Expression {
    friend class TreeFactory;
    bool is_processed;
    std::wstring char_string;
    std::vector<CharacterStringSegment*> segments;
    SymbolEntry* concat;
    int nil_string_id;
    bool is_lit;
    // where the first character of the text is in the source (Token::SetTextStart); the
    // node's own position until the parser says, which is right for a one-line string
    int text_line;
    int text_pos;

    CharacterString(const std::wstring &file_name, const int line_num, const int line_pos, const std::wstring &c, const bool l) :
        Expression(file_name, line_num, line_pos, Type::CharStringType()) {
      char_string = c;
      text_line = line_num;
      text_pos = line_pos;
      is_processed = false;
      concat = nullptr;
      nil_string_id = -1;
      is_lit = l;
    }

    ~CharacterString() {
      while(!segments.empty()) {
        CharacterStringSegment* tmp = segments.back();
        segments.pop_back();
        // delete
        delete tmp;
        tmp = nullptr;
      }
    }

  public:
    // the hex digits an escape takes: four after \u, two after \x
    static size_t EscapeDigits(wchar_t kind) {
      return kind == L'u' || kind == L'U' ? 4 : 2;
    }

    // true when the text of 'size' characters starts with 'count' hex digits
    static bool HasHexDigits(const wchar_t* text, size_t size, size_t count) {
      if(size < count) {
        return false;
      }

      for(size_t i = 0; i < count; ++i) {
        const wchar_t c = text[i];
        if(!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F'))) {
          return false;
        }
      }

      return true;
    }

    void SetTextStart(int line, int pos) {
      if(line > 0 && pos > 0) {
        text_line = line;
        text_pos = pos;
      }
    }

    int GetTextLine() {
      return text_line;
    }

    int GetTextPosition() {
      return text_pos;
    }

    void SetProcessed() {
      is_processed = true;
    }

    ExpressionType GetExpressionType() {
      return CHAR_STR_EXPR;
    }

    void SetConcat(SymbolEntry* c) {
      concat = c;
    }

    SymbolEntry* GetConcat() {
      return concat;
    }

    // An interpolated object that is Nil reads as "Nil": the emitter keeps the value in a
    // temporary to test it, and appends the literal with this id instead (-1 where nothing
    // interpolated can be Nil).
    void SetNilCheck(int id) {
      nil_string_id = id;
    }

    int GetNilStringId() {
      return nil_string_id;
    }

    const std::wstring GetString() const {
      return char_string;
    }

    // a '$"..."' literal, whose text is taken as written (no escapes)
    bool IsLiteral() const {
      return is_lit;
    }

    bool AddSegment(const std::wstring &orig);

    void AddSegment(SymbolEntry* e) {
      e->WasLoaded();
      segments.push_back(new CharacterStringSegment(e));
    }

    void AddSegment(SymbolEntry* e, Method* m) {
      segments.push_back(new CharacterStringSegment(e, m));
    }

    void AddSegment(SymbolEntry* e, LibraryMethod* m) {
      segments.push_back(new CharacterStringSegment(e, m));
    }

    void AddSegment(Expression* x, Method* m, LibraryMethod* lm) {
      segments.push_back(new CharacterStringSegment(x, m, lm));
    }

    std::vector<CharacterStringSegment*> GetSegments() {
      return segments;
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
    // where an '&' / '|' chain with no parentheses switches to the other operator (0 = it does not)
    int mixed_logic_line = 0;
    int mixed_logic_pos = 0;

    CalculatedExpression(const std::wstring& file_name, const int line_num, const int line_pos, ExpressionType t) : Expression(file_name, line_num, line_pos) {
      left = right = nullptr;
      type = t;
    }

    CalculatedExpression(const std::wstring& file_name, const int line_num, const int line_pos, ExpressionType t, Expression* lhs, Expression* rhs) : Expression(file_name, line_num, line_pos) {
      left = lhs;
      right = rhs;
      type = t;
    }

    ~CalculatedExpression() {
    }

  public:
    ExpressionType GetExpressionType() {
      return type;
    }

    // '&' and '|' have one precedence and group from the right (the opposite of C): `a & b | c` is
    // `a & (b | c)`. The parser records the operator where such a chain switches, for the editor's hint.
    void SetMixedLogic(const int line, const int pos) {
      mixed_logic_line = line;
      mixed_logic_pos = pos;
    }

    bool HasMixedLogic() const {
      return mixed_logic_line > 0;
    }

    int GetMixedLogicLine() const {
      return mixed_logic_line;
    }

    int GetMixedLogicPosition() const {
      return mixed_logic_pos;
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
   * Variable class
   ****************************/
  class StringConcat : public Expression {
    friend class TreeFactory;
    std::list<Expression*> concat_exprs;
    SymbolEntry* concat;
    std::unordered_map<Expression*, Method*> method_to_string;
    std::unordered_map<Expression*, LibraryMethod*> lib_method_to_string;

    StringConcat(std::list<Expression*> e, std::unordered_map<Expression*, Method*> ms, std::unordered_map<Expression*, LibraryMethod*> ls) : Expression(L"", -1, -1) {
      concat_exprs = std::move(e);
      method_to_string = std::move(ms);
      lib_method_to_string = std::move(ls);
      concat = nullptr;

      SetEvalType(TypeFactory::Instance()->MakeType(CLASS_TYPE, L"System.String"), true);
    }

    ~StringConcat() {
    }

  public:
    ExpressionType GetExpressionType() {
      return STR_CONCAT_EXPR;
    }

    std::list<Expression*> GetExpressions() {
      return concat_exprs;
    }

    void SetConcat(SymbolEntry* c) {
      c->WasLoaded();
      concat = c;
    }

    SymbolEntry* GetConcat() {
      return concat;
    }

    Method* GetMethod(Expression* e) {
      return method_to_string[e];
    }

    LibraryMethod* GetLibraryMethod(Expression* e) {
      return lib_method_to_string[e];
    }
  };

  /****************************
   * Variable class
   ****************************/
  class Variable : public Expression {
    friend class TreeFactory;
    int id;
    std::wstring name;
    ExpressionList* indices;
    // 'rows[i][j]': the index groups after the first, for a jagged array (#1246)
    std::vector<ExpressionList*> chained_indices;
    // the array each chained group indexes, outermost first (#1246)
    std::vector<Type*> chained_types;
    // 'rows[i]' of a jagged array is a row: an array value, not a scalar (#1246)
    bool is_row_value = false;
    SymbolEntry* entry;
    OperationAssignment* pre_operation;
    bool checked_pre_operation;
    OperationAssignment* post_operation;
    bool checked_post_operation;
    std::vector<Type*> concrete_types;
    bool is_alt;
    bool is_special;
    bool is_compiler_written = false;

    Variable(const std::wstring& file_name, const int line_num, const int line_pos, const std::wstring& n) : Expression(file_name, line_num, line_pos) {
      name = n;
      indices = nullptr;
      entry = nullptr;
      id = -1;
      pre_operation = post_operation = nullptr;
      checked_pre_operation = checked_post_operation = true;
      is_alt = is_special = false;
    }

    ~Variable() {
    }

    // a field read or written inside a lambda: the closure copy of the instance
    // that created the lambda (the field is loaded through it)
    SymbolEntry* lambda_self = nullptr;

  public:
    const std::wstring GetName() const {
      return name;
    }

    bool IsAlt() {
      return is_alt;
    }

    void WasAlt() {
      is_alt = true;
    }

    void SetId(int i) {
      id = i;
    }

    int GetId() {
      return id;
    }

    void SetEntry(SymbolEntry* e) {
      entry = e;
    }

    void SetLambdaSelf(SymbolEntry* e) {
      lambda_self = e;
    }

    SymbolEntry* GetLambdaSelf() {
      return lambda_self;
    }

    SymbolEntry* GetEntry() {
      return entry;
    }

    ExpressionType GetExpressionType() {
      return VAR_EXPR;
    }

    void SetIndices(ExpressionList* i) {
      indices = i;
    }

    const std::vector<Type*> GetConcreteTypes() {
      return concrete_types;
    }

    bool HasConcreteTypes() {
      return concrete_types.size() > 0;
    }

    void SetConcreteTypes(std::vector<Type*>& c) {
      concrete_types = c;
    }

    bool IsRowValue() {
      return is_row_value;
    }

    void SetRowValue(bool r) {
      is_row_value = r;
    }

    const std::vector<Type*> &GetChainedTypes() {
      return chained_types;
    }

    void SetChainedTypes(const std::vector<Type*> &t) {
      chained_types = t;
    }

    const std::vector<ExpressionList*> &GetChainedIndices() {
      return chained_indices;
    }

    void AddChainedIndices(ExpressionList* c) {
      chained_indices.push_back(c);
    }

    ExpressionList* GetIndices() {
      return indices;
    }

    void SetPreStatement(OperationAssignment* pre) {
      checked_pre_operation = false;
      pre_operation = pre;
    }

    void PreStatementChecked() {
      checked_pre_operation = true;
    }

    bool IsPreStatementChecked() {
      return checked_pre_operation;
    }

    OperationAssignment* GetPreStatement() {
      return pre_operation;
    }

    void SetPostStatement(OperationAssignment* post) {
      checked_post_operation = false;
      post_operation = post;
    }

    void PostStatementChecked() {
      checked_post_operation = true;
    }

    bool IsPostStatementChecked() {
      return checked_post_operation;
    }

    OperationAssignment* GetPostStatement() {
      return post_operation;
    }

    // a name in the class the compiler writes for a 'model' or an 'agent': it is the variable, also when the
    // program has a class of that name, which a parameter of a model may (a program's own text is refused)
    void SetCompilerWritten() {
      is_compiler_written = true;
    }

    bool IsCompilerWritten() const {
      return is_compiler_written;
    }

    void SetInternalVariable(bool s) {
      is_special = s;
    }

    bool IsInternalVariable() {
      return is_special;
    }

    Variable* Copy();
  };

  /****************************
   * BooleanLiteral class
   ****************************/
  class BooleanLiteral : public Expression {
    friend class TreeFactory;
    bool value;

    BooleanLiteral(const std::wstring &file_name, const int line_num, const int line_pos, bool v) : Expression(file_name, line_num, line_pos, TypeFactory::Instance()->MakeType(BOOLEAN_TYPE)) {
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

    NilLiteral(const std::wstring& file_name, const int line_num, const int line_pos) : Expression(file_name, line_num, line_pos, TypeFactory::Instance()->MakeType(NIL_TYPE)) {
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

    CharacterLiteral(const std::wstring& file_name, const int line_num, const int line_pos, wchar_t v) : Expression(file_name, line_num, line_pos, TypeFactory::Instance()->MakeType(CHAR_TYPE)) {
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
    INT64_VALUE value;

  IntegerLiteral(const std::wstring &file_name, const int line_num, const int line_pos, INT64_VALUE v) : Expression(file_name, line_num, line_pos, TypeFactory::Instance()->MakeType(INT_TYPE)) {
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
    FLOAT_VALUE value;

  FloatLiteral(const std::wstring &file_name, const int line_num, const int line_pos, FLOAT_VALUE v) : Expression(file_name, line_num, line_pos, TypeFactory::Instance()->MakeType(FLOAT_TYPE)) {
      value = v;
    }

    ~FloatLiteral() {
    }

  public:
    FLOAT_VALUE GetValue() {
      return value;
    }

    ExpressionType GetExpressionType() {
      return FLOAT_LIT_EXPR;
    }
  };

  /****************************
   * Cond class
   ****************************/
  class Cond : public Expression {
    friend class TreeFactory;
    Expression* expression;
    Expression* if_expression;
    Expression* else_expression;
    SymbolEntry* func_temp;

    Cond(const std::wstring &file_name, const int line_num, const int line_pos, Expression* c, Expression* s, Expression* e) : Expression(file_name, line_num, line_pos) {
      expression = c;
      if_expression = s;
      else_expression = e;
      func_temp = nullptr;
    }

    ~Cond() {
    }

  public:
    ExpressionType GetExpressionType() {
      return COND_EXPR;
    }

    Expression* GetExpression() {
      return if_expression;
    }

    Expression* GetCondExpression() {
      return expression;
    }

    Expression* GetElseExpression() {
      return else_expression;
    }

    // A function-typed conditional's two-word value (closure memory and
    // method id) meets at the join in this hidden local; the one-word and/or
    // temporary cannot hold it
    SymbolEntry* GetFuncTemp() {
      return func_temp;
    }

    void SetFuncTemp(SymbolEntry* t) {
      func_temp = t;
    }
  };

  /****************************
   * SequenceExpression class: statements that run where the expression is
   * evaluated, followed by the value they leave behind (a hidden local the
   * parser declared). It is how a construct that needs statements -- a value
   * 'match', a literal that is built with Insert calls -- stays an expression:
   * the statements are emitted in place, so they run exactly when and only if
   * the expression is evaluated (inside a short-circuit, a '?' branch, a loop
   * condition). The statements hold no blocks of their own, so they open no
   * scope, and the node is analyzed once.
   ****************************/
  class SequenceExpression : public Expression {
    friend class TreeFactory;
    std::vector<Statement*> statements;
    Expression* value;
    bool analyzed;

    SequenceExpression(const std::wstring &file_name, const int line_num, const int line_pos, Expression* v) : Expression(file_name, line_num, line_pos) {
      value = v;
      analyzed = false;
    }

    ~SequenceExpression() {
    }

  public:
    ExpressionType GetExpressionType() {
      return STMT_SEQ_EXPR;
    }

    void AddStatement(Statement* s) {
      statements.push_back(s);
    }

    const std::vector<Statement*>& GetStatements() {
      return statements;
    }

    Expression* GetValue() {
      return value;
    }

    // the analyzer's: a holder the statements left is read through its 'Get()'
    void SetValue(Expression* v) {
      value = v;
    }

    bool IsAnalyzed() {
      return analyzed;
    }

    void SetAnalyzed() {
      analyzed = true;
    }
  };

  /****************************
   * Return class
   ****************************/
  class Return : public Statement {
    friend class TreeFactory;
    Expression* expression;

    Return(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos, Expression* e) : Statement(file_name, line_num, line_pos, end_line_num, end_line_pos) {
      expression = e;
    }

    ~Return() {
    }

  public:
    StatementType GetStatementType() {
      return RETURN_STMT;
    }

    Expression* GetExpression() {
      return expression;
    }

    void SetExpression(Expression* e) {
      expression = e;
    }
  };

  /****************************
   * Leaving class
   ****************************/
  class Leaving : public Statement {
    friend class TreeFactory;
    StatementList* statements;

    Leaving(const std::wstring& file_name, const int line_num, const int line_pos,
            const int end_line_num, const int end_line_pos, StatementList* s) : Statement(file_name, line_num, line_pos, end_line_num, end_line_pos) {
      statements = s;
    }

    ~Leaving() {
    }

  public:
    StatementType GetStatementType() {
      return LEAVING_STMT;
    }

    StatementList* GetStatements() {
      return statements;
    }
  };

  /****************************
   * Break class
   ****************************/
  class Break : public Statement {
    friend class TreeFactory;
    StatementType type;

    Break(const std::wstring& file_name, const int line_num, const int line_pos,
          const int end_line_num, const int end_line_pos, StatementType t) : Statement(file_name, line_num, line_pos, end_line_num, end_line_pos) {
      type = t;
    }

    ~Break() {
    }

  public:
    StatementType GetStatementType() {
      return type;
    }
  };

  /****************************
   * If class
   ****************************/
  class If : public Statement {
    friend class TreeFactory;
    Expression* expression;
    StatementList* if_statements;
    StatementList* else_statements;
    If* next;

    If(const std::wstring& file_name, const int line_num, const int line_pos,
       const int end_line_num, const int end_line_pos, Expression* e, StatementList* s, If* n = nullptr) : Statement(file_name, line_num, line_pos, end_line_num, end_line_pos) {
      expression = e;
      if_statements = s;
      next = n;
      else_statements = nullptr;
    }

    ~If() {
    }

  public:
    StatementType GetStatementType() {
      return IF_STMT;
    }

    Expression* GetExpression() {
      return expression;
    }

    // a condition that is unboxed is replaced by the call that reads its value
    void SetExpression(Expression* e) {
      expression = e;
    }

    StatementList* GetIfStatements() {
      return if_statements;
    }

    void SetElseStatements(StatementList* e) {
      else_statements = e;
    }

    StatementList* GetElseStatements() {
      return else_statements;
    }

    If* GetNext() {
      return next;
    }
  };

  /****************************
   * EnumItem class
   ****************************/
  class EnumItem : public ParseNode {
    friend class TreeFactory;
    std::wstring name;
    INT64_VALUE id;
    Enum* eenum;

    EnumItem(const std::wstring& file_name, const int line_num, const int line_pos, const std::wstring& n, Enum* e) : ParseNode(file_name, line_num, line_pos) {
      name = n;
      id = -1;
      eenum = e;
    }

    ~EnumItem() {
    }

  public:
    const std::wstring GetName() const {
      return name;
    }

    void SetId(INT64_VALUE i) {
      id = i;
    }

    Enum* GetEnum() {
      return eenum;
    }

    INT64_VALUE GetId() {
      return id;
    }
  };

  /****************************
   * Alias class
   ****************************/
  class Alias : public ParseNode {
    friend class TreeFactory;
    std::wstring name;
    std::map<const std::wstring, Type*> aliases;
    std::wstring encoded_name;
    std::wstring EncodeType(Type* type, ParsedProgram* program, Linker* linker);
    std::wstring EncodeFunctionType(std::vector<Type*> func_params, Type* func_rtrn, ParsedProgram* program, Linker* linker);

    Alias(const std::wstring& file_name, const int line_num, const int line_pos, const std::wstring& n) : ParseNode(file_name, line_num, line_pos) {
      name = n;
    }

    ~Alias() {
    }

  public:
    const std::wstring GetName() const {
      return name;
    }

    void EncodeSignature(ParsedProgram* program, Linker* linker) {
      if(encoded_name.empty()) {
        encoded_name += name;
        encoded_name += L'|';
        std::map<const std::wstring, Type*>::iterator iter;
        for(iter = aliases.begin(); iter != aliases.end(); ++iter) {
          encoded_name += iter->first;
          encoded_name += L'|';
          encoded_name += EncodeType(iter->second, program, linker);
          encoded_name += L';';
        }
      }
    }

    const std::wstring GetEncodedName() {
      return encoded_name;
    }

    bool AddType(const std::wstring &n, Type *t) {
      if(GetType(n)) {
        return false;
      }

      aliases.insert(std::pair<const std::wstring, Type*>(n, t));
      return true;
    }

    Type* GetType(const std::wstring& n) {
      std::map<const std::wstring, Type*>::iterator result = aliases.find(n);
      if(result != aliases.end()) {
        return result->second;
      }

      return nullptr;
    }

    const std::map<const std::wstring, Type*>& GetTypes() const {
      return aliases;
    }
  };

  /****************************
   * Enum class
   ****************************/
  class Enum : public ParseNode {
    friend class TreeFactory;
    int end_line_num;
    int end_line_pos;
    std::wstring name;
    INT64_VALUE offset;
    INT64_VALUE index;
    // a 'consts' group: named integers, not the closed set of items an enum is
    bool is_consts;
    std::map<const std::wstring, EnumItem*> items;

    // an 'enum', numbered from 'o'
    Enum(const std::wstring& f, const int l, const int p, const int el, const int ep, const std::wstring& n, INT64_VALUE o) : ParseNode(f, l, p) {
      end_line_num = el;
      end_line_pos = ep;
      name = n;
      index = offset = o;
      is_consts = false;
    }

    // a 'consts' group: each item is given its value, and the offset written to
    // a library is -1
    Enum(const std::wstring& f, const int l, const int p, const int el, const int ep, const std::wstring &n) : ParseNode(f, l, p) {
      end_line_num = el;
      end_line_pos = ep;
      name = n;
      index = offset = -1;
      is_consts = true;
    }

    ~Enum() {
    }

  public:
    inline int GetEndLineNumber() {
      return end_line_num;
    }

    inline int GetEndLinePosition() {
      return end_line_pos;
    }

    void SetEndLineNumber(int el) {
      end_line_num = el;
    }

    void SetEndLinePosition(int ep) {
      end_line_pos = ep;
    }

    bool AddItem(EnumItem* e) {
      if(GetItem(e->GetName())) {
        return false;
      }

      e->SetId(index++);
      items.insert(std::pair<const std::wstring, EnumItem*>(e->GetName(), e));
      return true;
    }

    bool AddItem(EnumItem* e, INT64_VALUE value) {
      if(GetItem(e->GetName())) {
        return false;
      }

      e->SetId(value);
      items.insert(std::pair<const std::wstring, EnumItem*>(e->GetName(), e));
      return true;
    }

    EnumItem* GetItem(const std::wstring &i) {
      std::map<const std::wstring, EnumItem*>::iterator result = items.find(i);
      if(result != items.end()) {
        return result->second;
      }

      return nullptr;
    }

    const std::wstring GetName() const {
      return name;
    }

    INT64_VALUE GetOffset() {
      return offset;
    }

    std::map<const std::wstring, EnumItem*> GetItems() {
      return items;
    }

    // Not 'offset < 0': an enum may be numbered from a negative value
    // ('enum Level := -20 { .. }'), and was then taken for a consts group.
    bool IsConsts() {
      return is_consts;
    }
  };

  /****************************
   * Select class
   ****************************/
  class Select : public Statement {
    friend class TreeFactory;
    Assignment* eval_assignment;
    std::map<INT64_VALUE, StatementList*> label_statements;
    std::vector<StatementList*> statement_lists;
    std::map<ExpressionList*, StatementList*> statement_map;
    StatementList* other;
    // 'match' and a 'select' used as a value: the labels of an enum subject are
    // items of that enum, and without 'other' they name every item
    bool is_checked = false;
    // used as a value: each arm is one assignment to the hidden local the value is
    // read from, so an arm opens no scope and some arm must always be taken
    bool is_value = false;
    // "match" or "select", for messages
    std::wstring keyword = L"select";
    // checked, on an enum, with no 'other': the labels were found to name every
    // item, so some arm is always taken (AnalyzeSelectCoverage)
    bool is_exhaustive = false;

    Select(const std::wstring& file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos,
           Assignment* e, std::map<ExpressionList*, StatementList*> &s, std::vector<StatementList*> &sl, StatementList* o) : Statement(file_name, line_num, line_pos, end_line_num, end_line_pos) {
      eval_assignment = e;
      statement_map = s;
      statement_lists = sl;
      other = o;
    }

    ~Select() {
    }

  public:
    void SetLabelStatements(std::map<INT64_VALUE, StatementList*> &s) {
      label_statements = s;
    }

    std::map<INT64_VALUE, StatementList*> GetLabelStatements() {
      return label_statements;
    }

    StatementType GetStatementType() {
      return SELECT_STMT;
    }

    Assignment* GetAssignment() {
      return eval_assignment;
    }

    std::map<ExpressionList*, StatementList*> GetStatements() {
      return statement_map;
    }

    std::vector<StatementList*> GetStatementLists() {
      return statement_lists;
    }

    StatementList* GetOther() {
      return other;
    }

    void SetChecked(const std::wstring &k) {
      is_checked = true;
      keyword = k;
    }

    bool IsChecked() {
      return is_checked;
    }

    void SetValue() {
      is_value = true;
    }

    bool IsValue() {
      return is_value;
    }

    void SetExhaustive() {
      is_exhaustive = true;
    }

    bool IsExhaustive() {
      return is_exhaustive;
    }

    const std::wstring& GetKeyword() {
      return keyword;
    }
  };

  /****************************
   * CriticalSection class
   ****************************/
  class CriticalSection : public Statement {
    Variable* variable;
    StatementList* statements;
    long lock_local; // the emitter's: where the mutex that was taken is kept

  public:
  CriticalSection(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos, Variable* v, StatementList* s) : Statement(file_name, line_num, line_pos, end_line_num, end_line_pos) {
      variable = v;
      statements = s;
      lock_local = -1;
    }

    void SetLockLocal(long l) {
      lock_local = l;
    }

    long GetLockLocal() {
      return lock_local;
    }

    ~CriticalSection() {
    }

    Variable* GetVariable() {
      return variable;
    }

    StatementList* GetStatements() {
      return statements;
    }

    StatementType GetStatementType() {
      return CRITICAL_STMT;
    }
  };

  /****************************
   * An 'on(e : T) { ... }' clause of a
   * try block (#1247)
   ****************************/
  struct TryHandler {
    Type* type;
    SymbolEntry* entry;
    StatementList* statements;
    std::wstring file_name;
    int line_num;
    int line_pos;
  };

  /****************************
   * 'try { } on(e : T) { } finally { }'
   * (#1247; docs/ERROR_HANDLING_DESIGN.md).
   * The body is a TRY_START/TRY_END region
   * in its own method; the handlers are
   * tested in order against the error
   * recovered, and one nothing matches is
   * raised again after 'finally'.
   ****************************/
  class Try : public Statement {
    StatementList* body;
    std::vector<TryHandler*> handlers;
    StatementList* finally_statements;
    SymbolEntry* error_entry;
    SymbolEntry* raise_entry;
    int emit_phase;

  public:
    Try(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos,
        StatementList* b, const std::vector<TryHandler*> &h, StatementList* f, SymbolEntry* e, SymbolEntry* r)
      : Statement(file_name, line_num, line_pos, end_line_num, end_line_pos) {
      body = b;
      handlers = h;
      finally_statements = f;
      error_entry = e;
      raise_entry = r;
      emit_phase = 0;
    }

    ~Try() {
      for(size_t i = 0; i < handlers.size(); ++i) {
        delete handlers[i];
      }
      handlers.clear();
    }

    StatementList* GetBody() {
      return body;
    }

    const std::vector<TryHandler*> &GetHandlers() {
      return handlers;
    }

    StatementList* GetFinally() {
      return finally_statements;
    }

    SymbolEntry* GetErrorEntry() {
      return error_entry;
    }

    SymbolEntry* GetRaiseEntry() {
      return raise_entry;
    }

    // the emitter's position: 0 the body's region is open, 1 the handlers'
    // region is open, 2 neither (finally and after)
    int GetEmitPhase() {
      return emit_phase;
    }

    void SetEmitPhase(int p) {
      emit_phase = p;
    }

    StatementType GetStatementType() {
      return TRY_STMT;
    }
  };

  /****************************
   * 'using(w := E) { ... }': 'w := E', the body, then 'w->Close()' on
   * every way out of the body (docs/design/USING_BLOCK.md). The close
   * is emitted inline at the end of the body and before each 'return',
   * 'break' and 'continue' that leaves it, not through a try region, so
   * a method that uses it is still compiled by the JIT.
   ****************************/
  class Using : public Statement {
    Statement* resource;
    StatementList* body;
    StatementList* close;
    SymbolEntry* raise_entry;

  public:
    Using(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos,
          Statement* r, StatementList* b, StatementList* c, SymbolEntry* e) : Statement(file_name, line_num, line_pos, end_line_num, end_line_pos) {
      resource = r;
      body = b;
      close = c;
      raise_entry = e;
    }

    // the hidden System.Error local that holds an error raised by the body while the resource closes
    SymbolEntry* GetRaiseEntry() {
      return raise_entry;
    }

    ~Using() {
    }

    // the declaration 'w := E'
    Statement* GetResource() {
      return resource;
    }

    StatementList* GetBody() {
      return body;
    }

    // 'w->Close()'
    StatementList* GetClose() {
      return close;
    }

    StatementType GetStatementType() {
      return USING_STMT;
    }
  };

  /****************************
   * For class
   ****************************/
  class For : public Statement {
    friend class TreeFactory;
    StatementList* pre_stmts;
    Expression* cond_expr;
    StatementList* update_stmts;
    Assignment* bind_assign;
    StatementList* statements;
    bool is_range;
    SymbolEntry* range_entry;

    For(const std::wstring& file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos,
        StatementList* pre, Expression* cond, StatementList* updates, Assignment* bind_assignment, StatementList* stmts) : Statement(file_name, line_num, line_pos, end_line_num, end_line_pos) {
      pre_stmts = pre;
      cond_expr = cond;
      update_stmts = updates;
      bind_assign = bind_assignment;
      statements = stmts;
      is_range = false;
      range_entry = nullptr;
    }

    For(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos,
        StatementList* pre, Expression* cond, StatementList* updates, StatementList* stmts) : Statement(file_name, line_num, line_pos, end_line_num, end_line_pos) {
      pre_stmts = pre;
      cond_expr = cond;
      update_stmts = updates;
      bind_assign = nullptr;
      statements = stmts;
      is_range = false;
      range_entry = nullptr;
    }

    ~For() {
    }

  public:
    void SetRangeEntry(SymbolEntry* e) {
      range_entry = e;
    }

    SymbolEntry* GetRangeEntry() {
      return range_entry;
    }

    bool IsRange() {
      return is_range;
    }

    void SetRange(bool r) {
      is_range = r;
    }

    StatementType GetStatementType() {
      return FOR_STMT;
    }

    StatementList* GetPreStatements() {
      return pre_stmts;
    }

    Expression* GetExpression() {
      return cond_expr;
    }

    // a condition that is unboxed is replaced by the call that reads its value
    void SetExpression(Expression* e) {
      cond_expr = e;
    }

    StatementList* GetUpdateStatements() {
      return update_stmts;
    }

    bool IsBoundAssignment() {
      return bind_assign != nullptr;
    }

    Assignment* GetBoundAssignment() {
      return bind_assign;
    }

    StatementList* GetStatements() {
      return statements;
    }
  };

  /****************************
   * DoWhile class
   ****************************/
  class DoWhile : public Statement {
    friend class TreeFactory;
    Expression* expression;
    StatementList* statements;

  DoWhile(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos,
          Expression* e, StatementList* s) : Statement(file_name, line_num, line_pos, end_line_num, end_line_pos) {
      expression = e;
      statements = s;
    }

    ~DoWhile() {
    }

  public:
    StatementType GetStatementType() {
      return DO_WHILE_STMT;
    }

    Expression* GetExpression() {
      return expression;
    }

    // a condition that is unboxed is replaced by the call that reads its value
    void SetExpression(Expression* e) {
      expression = e;
    }

    StatementList* GetStatements() {
      return statements;
    }
  };

  /****************************
   * While class
   ****************************/
  class While : public Statement {
    friend class TreeFactory;
    Expression* expression;
    StatementList* statements;

    While(const std::wstring& file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos, Expression* e, StatementList* s) : Statement(file_name, line_num, line_pos, end_line_num, end_line_pos) {
      expression = e;
      statements = s;
    }

    ~While() {
    }

  public:
    StatementType GetStatementType() {
      return WHILE_STMT;
    }

    Expression* GetExpression() {
      return expression;
    }

    // a condition that is unboxed is replaced by the call that reads its value
    void SetExpression(Expression* e) {
      expression = e;
    }

    StatementList* GetStatements() {
      return statements;
    }
  };

  /****************************
   * SystemStatement class
   ****************************/
  class SystemStatement : public Statement {
    friend class TreeFactory;
    int id;

    SystemStatement(const std::wstring& file_name, const int line_num, const int line_pos,
                    const int end_line_num, const int end_line_pos, int i) : Statement(file_name, line_num, line_pos, end_line_num, end_line_pos) {
      id = i;
    }

    ~SystemStatement() {
    }

  public:
    StatementType GetStatementType() {
      return SYSTEM_STMT;
    }

    int GetId() {
      return id;
    }
  };

  /****************************
   * SimpleStatement class
   ****************************/
  class SimpleStatement : public Statement {
    friend class TreeFactory;
    Expression* expression;

    SimpleStatement(const std::wstring& file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos, Expression* e) : Statement(file_name, line_num, line_pos, end_line_num, end_line_pos) {
      expression = e;
    }

    ~SimpleStatement() {
    }

  public:
    StatementType GetStatementType() {
      return SIMPLE_STMT;
    }

    // a '+' statement whose chain moved to its StringConcat node (see AnalyzeExpression)
    void SetExpression(Expression* e) {
      expression = e;
    }

    Expression* GetExpression() {
      return expression;
    }
  };

  /****************************
   * EmptyStatement class
   ****************************/
  class EmptyStatement : public Statement {
    friend class TreeFactory;

  public:
    EmptyStatement(const std::wstring& file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos) : Statement(file_name, line_num, line_pos, end_line_num, end_line_pos) {
    }

    ~EmptyStatement() {
    }

    StatementType GetStatementType() {
      return EMPTY_STMT;
    }
  };

  /****************************
   * Assignment class
   ****************************/
  class Assignment : public Statement {
  protected:
    friend class TreeFactory;
    Assignment* child;
    Variable* variable;
    Expression* expression;

    Assignment(const std::wstring& file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos,
               Assignment* c, Variable* v, Expression* e) : Statement(file_name, line_num, line_pos, end_line_num, end_line_pos) {
      child = c;
      variable = v;
      expression = e;
    }

    Assignment(const std::wstring& file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos,
               Variable* v, Expression* e) : Statement(file_name, line_num, line_pos, end_line_num, end_line_pos) {
      child = nullptr;
      variable = v;
      expression = e;
    }

    virtual ~Assignment() {
    }

  public:
    Assignment* GetChild() {
      return child;
    }

    Variable* GetVariable() {
      return variable;
    }

    Expression* GetExpression() {
      return expression;
    }

    void SetExpression(Expression* e) {
      expression = e;
    }

    virtual StatementType GetStatementType() {
      return ASSIGN_STMT;
    }
  };

  /****************************
   * Assignment class
   ****************************/
  class OperationAssignment : public Assignment {
    friend class TreeFactory;
    StatementType stmt_type;
    bool is_string_concat;

    OperationAssignment(const std::wstring& file_name, const int line_num, const int line_pos,
                        const int end_line_num, const int end_line_pos, Variable* v, Expression* e, StatementType t) : Assignment(file_name, line_num, line_pos, end_line_num, end_line_pos, v, e) {
      stmt_type = t;
      is_string_concat = false;
    }

    ~OperationAssignment() {
    }

  public:
    StatementType GetStatementType() {
      return stmt_type;
    }

    void SetStatementType(StatementType t) {
      stmt_type = t;
    }

    bool IsStringConcat() {
      return is_string_concat;
    }

    void SetStringConcat(bool c) {
      is_string_concat = c;
    }
  };

  /****************************
   * Declaration class
   ****************************/
  class Declaration : public Statement {
    friend class TreeFactory;
    SymbolEntry* entry;
    Assignment* assignment;
    Declaration* child;
    // field accessor modifiers: `@x : get : T` and `@x : get set : T`
    bool accessor_get = false;
    bool accessor_set = false;

    Declaration(const std::wstring& file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos,
                SymbolEntry* e, Declaration* c, Assignment* a) : Statement(file_name, line_num, line_pos, end_line_num, end_line_pos) {
      entry = e;
      child = c;
      assignment = a;
    }

    Declaration(const std::wstring& file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos,
                SymbolEntry* e, Declaration* c) : Statement(file_name, line_num, line_pos, end_line_num, end_line_pos) {
      entry = e;
      child = c;
      assignment = nullptr;
    }

    ~Declaration() {
    }


  public:
    SymbolEntry* GetEntry() {
      return entry;
    }

    void SetParameter() {
      if(entry) {
        entry->SetParameter();
      }
    }

    Declaration* GetChild() {
      return child;
    }

    void SetAccessors(bool g, bool s) {
      accessor_get = g;
      accessor_set = s;
    }

    bool HasGetter() {
      return accessor_get;
    }

    bool HasSetter() {
      return accessor_set;
    }

    Assignment* GetAssignment() {
      return assignment;
    }

    void SetAssignment(Assignment* a) {
      assignment = a;
    }

    Declaration* Copy();

    StatementType GetStatementType() {
      return DECLARATION_STMT;
    }
  };

  /****************************
   * DeclarationList class
   ****************************/
  class DeclarationList {
    friend class TreeFactory;
    std::vector<Declaration*> declarations;

    DeclarationList() {
    }

    ~DeclarationList() {
    }

  public:
    std::vector<Declaration*> GetDeclarations() {
      return declarations;
    }

    void AddDeclaration(Declaration* t) {
      declarations.push_back(t);
    }
  };

  /****************************
   * Method class
   ****************************/
  class Method : public ParseNode {
    friend class TreeFactory;
    int end_line_num;
    int end_line_pos;
    int mid_line_num;
    int mid_line_pos;
    int id;
    std::wstring name;
    std::wstring parsed_name;
    std::wstring user_name;
    std::wstring encoded_name;
    std::wstring encoded_return;
    std::wstring parsed_return;
    StatementList* statements;
    DeclarationList* declarations;
    Type* return_type;
    Leaving* leaving;
    MethodType method_type;
    bool is_lambda;
    bool is_spawn_body;
    bool is_compiler_written = false;
    bool is_static;
    bool is_native;
    bool has_and_or;
    // the entry of 'obr --mcp' the compiler wrote for a class with tagged functions
    // (Parser::GenerateMcpTools): recorded in the method's record, which is how the VM
    // tells it from a function the program wrote, whatever that one is named
    bool is_mcp_entry;
    Method* original;
    std::vector<Declaration*> forwarded_declarations;
    std::vector<Assignment*> forwarded_defaults;
    SymbolTable* symbol_table;
    Class* klass;
    // its own type parameters' names, 'Max<T : Compare>' (#1242); the parser
    // erases each to its bound, and a name of one is not a class
    std::set<std::wstring> generic_names;
    std::vector<std::pair<std::wstring, std::vector<Type*> > > bound_arguments;
    // and each one's bounds, 'T : Named & Aged': the one it was erased to first
    std::map<std::wstring, std::vector<std::wstring> > generic_bounds;
    std::map<std::wstring, size_t> encoded_bounds;
    // it casts a value to a type parameter, 'value->As(T)'
    bool parameter_cast = false;
#ifdef _DIAG_LIB
    std::vector<Expression*> diagnostic_expressions;
    std::vector<MethodCall*> diagnostic_method_calls;
#endif

  public:
    void AddGenericName(const std::wstring& n) {
      generic_names.insert(n);
    }

    // the type arguments written in the bounds of the method's own type parameters
    void AddBoundArguments(const std::vector<std::pair<std::wstring, std::vector<Type*> > > &a) {
      bound_arguments.insert(bound_arguments.end(), a.begin(), a.end());
    }

    const std::vector<std::pair<std::wstring, std::vector<Type*> > > &GetBoundArguments() const {
      return bound_arguments;
    }

    bool HasGenericName(const std::wstring& n) const {
      return generic_names.find(n) != generic_names.end();
    }

    bool HasParameterCast() const {
      return parameter_cast;
    }

    void SetParameterCast(bool c) {
      parameter_cast = c;
    }

    void SetGenericBounds(const std::wstring& n, const std::vector<std::wstring> &b) {
      generic_bounds[n] = b;
    }

    const std::map<std::wstring, std::vector<std::wstring> > &GetGenericBounds() const {
      return generic_bounds;
    }

    // The bound of a type parameter that stands for it in the encoded name,
    // where it is not the first one written: 'Score<U : Aged & Named>(x : U)'
    // that implements a virtual 'Score<T : Named & Aged>(x : T)' is encoded
    // as that one is, 'Score:o.Named,', and so found by a call through the
    // base (ContextAnalyzer::AdoptVirtualBoundOrder). Nothing else changes:
    // the parameter is still read as its first bound with the others beside it.
    void SetEncodedBound(const std::wstring &n, size_t index) {
      encoded_bounds[n] = index;
    }

    void ClearEncodedBounds() {
      encoded_bounds.clear();
    }

    const std::map<std::wstring, size_t> &GetEncodedBounds() const {
      return encoded_bounds;
    }

    // a lambda is written in a method, whose type parameters it may name
    void AddGenericNames(const Method* enclosing) {
      generic_names.insert(enclosing->generic_names.begin(), enclosing->generic_names.end());
      generic_bounds.insert(enclosing->generic_bounds.begin(), enclosing->generic_bounds.end());
    }

  private:
    Method(const std::wstring& f, const int l, const int p, const int ml, const int mp, const std::wstring& n,
           MethodType m, bool s, bool c) : ParseNode(f, l, p) {
      mid_line_num = ml;
      mid_line_pos = mp;
      end_line_num = end_line_pos = -1;
      name = n;
      method_type = m;
      is_static = s;
      is_native = c;
      is_lambda = false;
      is_spawn_body = false;
      statements = nullptr;
      return_type = nullptr;
      leaving = nullptr;
      declarations = nullptr;
      id = -1;
      has_and_or = false;
      is_mcp_entry = false;
      original = nullptr;
    }

    Method(const std::wstring& f, const int l, const int p, const int ml, const int mp, const std::wstring& n) : ParseNode(f, l, p) {
      mid_line_num = ml;
      mid_line_pos = mp;
      end_line_num = end_line_pos = -1;
      name = n;
      method_type = PRIVATE_METHOD;
      is_static = true;
      is_native = false;
      is_lambda = true;
      is_spawn_body = false;
      statements = nullptr;
      return_type = nullptr;
      leaving = nullptr;
      declarations = nullptr;
      id = -1;
      has_and_or = false;
      is_mcp_entry = false;
      original = nullptr;
    }

    ~Method() {
    }

    std::wstring EncodeType(Type* type, Class* klass, ParsedProgram* program, Linker* linker);

    std::wstring EncodeFunctionType(std::vector<Type*> &func_params, Type* func_rtrn,Class* klass, ParsedProgram* program, Linker* linker);

    std::wstring EncodeType(Type* type);

    std::wstring EncodeUserType(Type* type);

    // the type arguments of 'type'; by their full names when given the class the
    // method is declared in, as written otherwise
    std::wstring EncodeGenerics(Type* type, Class* klass, ParsedProgram* program, Linker* linker);

    std::wstring ReplaceSubstring(std::wstring s, const std::wstring f, const std::wstring &r) {
      const size_t index = s.find(f);
      if(index != std::string::npos) {
        s.replace(index, f.size(), r);
      }

      return s;
    }

  public:
    void SetId();

    int GetId() {
      return id;
    }

    bool IsNative() {
      return is_native;
    }

    bool IsLambda() {
      return is_lambda;
    }

    bool IsMcpEntry() {
      return is_mcp_entry;
    }

    void SetMcpEntry(bool e) {
      is_mcp_entry = e;
    }

    // a lambda in the text the compiler writes for a 'model', and not one the user wrote in its body
    bool IsCompilerWritten() const {
      return is_compiler_written;
    }

    void SetCompilerWritten(bool w) {
      is_compiler_written = w;
    }

    // the block of a 'spawn': a lambda that runs as a thread and returns nothing
    bool IsSpawnBody() {
      return is_spawn_body;
    }

    void SetSpawnBody(bool s) {
      is_spawn_body = s;
    }

    void SetReturn(Type* r) {
      return_type = r;
    }

    inline int GetMidLineNumber() {
      return mid_line_num;
    }

    inline int GetMidLinePosition() {
      return mid_line_pos;
    }

    inline int GetEndLineNumber() {
      return end_line_num;
    }

    inline int GetEndLinePosition() {
      return end_line_pos;
    }

    void SetEndLineNumber(int el) {
      end_line_num = el;
    }

    void SetEndLinePosition(int ep) {
      end_line_pos = ep;
    }

    void EncodeSignature() {
      // return type
      parsed_return = EncodeType(return_type);

      // name
      parsed_name = name + L':';

      // params
      std::vector<Declaration*> declaration_list = declarations->GetDeclarations();
      for(size_t i = 0; i < declaration_list.size(); ++i) {
        SymbolEntry* entry = declaration_list[i]->GetEntry();
        if(entry) {
          parsed_name += EncodeType(entry->GetType());
        }
      }
    }

    void EncodeUserName();

    // a parameter's type as EncodeSignature(klass, ..) writes it
    std::wstring EncodeParameterType(Type* type, Class* klass, ParsedProgram* program, Linker* linker) {
      return EncodeType(type, klass, program, linker);
    }

    void EncodeSignature(Class* klass, ParsedProgram* program, Linker* linker) {
      encoded_return = EncodeType(return_type, klass, program, linker);

      // name
      encoded_name = name + L':';

      // params
      std::vector<Declaration*> declaration_list = declarations->GetDeclarations();
      for(size_t i = 0; i < declaration_list.size(); ++i) {
        SymbolEntry* entry = declaration_list[i]->GetEntry();
        if(entry) {
          encoded_name += EncodeType(entry->GetType(), klass, program, linker) + L',';
        }
      }
    }

    void SetDeclarations(DeclarationList* d) {
      declarations = d;
    }

    bool HasAndOr() {
      return has_and_or;
    }

    void SetAndOr(bool ao) {
      has_and_or = ao;
    }

    void SetOriginal(Method* o) {
      original = o;
    }

    // A named-argument forwarder (#1244) takes its parameters in a call's written
    // order, so they do not sit in the original's slots: for each parameter of the
    // original, the declaration that receives it here, or the assignment of its
    // default when the call skips it. Empty for an ordinary default alternate.
    void SetForwardedParameters(const std::vector<Declaration*> &d, const std::vector<Assignment*> &a) {
      forwarded_declarations = d;
      forwarded_defaults = a;
    }

    bool IsNamedForwarder() {
      return !forwarded_declarations.empty();
    }

    Declaration* GetForwardedDeclaration(size_t i) {
      return i < forwarded_declarations.size() ? forwarded_declarations[i] : nullptr;
    }

    Assignment* GetForwardedDefault(size_t i) {
      return i < forwarded_defaults.size() ? forwarded_defaults[i] : nullptr;
    }

    bool IsAlt() {
      return original;
    }

    Method* GetOriginal() {
      return original;
    }

    bool IsStatic() {
      return is_static;
    }

    bool IsVirtual() {
      return statements == nullptr;
    }

    MethodType GetMethodType() {
      return method_type;
    }

    void SetStatements(StatementList* s) {
      statements = s;
    }

    void SetSymbolTable(SymbolTable *t) {
      symbol_table = t;
    }

    SymbolTable* GetSymbolTable() {
      return symbol_table;
    }

    const std::wstring GetName() const {
      return name;
    }

    const std::wstring GetParsedName() {
      if(parsed_name.size() == 0) {
        EncodeSignature();
      }

      return parsed_name;
    }

    const std::wstring GetUserName() {
      if(user_name.size() == 0) {
        EncodeUserName();
      }

      return user_name;
    }

    const std::wstring GetEncodedName() const {
      return encoded_name;
    }

    const std::wstring GetEncodedReturn() {
      if(encoded_return.size() == 0) {
        EncodeSignature();
      }

      return encoded_return;
    }

    DeclarationList* GetDeclarations() {
      return declarations;
    }

    StatementList* GetStatements() {
      return statements;
    }

    Type* GetReturn() {
      return return_type;
    }

    Leaving* GetLeaving() {
      return leaving;
    }

    void SetLeaving(Leaving* l) {
      leaving = l;
    }

    void SetClass(Class* k) {
      klass = k;
    }

    Class* GetClass() {
      return klass;
    }

#ifdef _DIAG_LIB
    void SetExpressions(std::vector<Expression*> e) {
      diagnostic_expressions = e;
    }

    std::vector <Expression*> GetExpressions() {
      return diagnostic_expressions;
    }

    void AddMethodCall(MethodCall* method_call) {
      diagnostic_method_calls.push_back(method_call);
    }

    std::vector <MethodCall*> GetMethodCalls() {
      return diagnostic_method_calls;
    }
#endif
  };

  /****************************
   * class Class
   ****************************/
  class Class : public ParseNode {
    friend class TreeFactory;
    int end_line_num;
    int end_line_pos;
    int id;
    int lambda_id;
    std::wstring name;
    std::wstring parent_name;
    std::multimap<const std::wstring, Method*> unqualified_methods;
    std::map<const std::wstring, Method*> methods;
    std::vector<Method*> method_list;
    std::unordered_set<std::wstring> method_names;   // AddMethod's duplicate index
    int next_method_id;
    std::vector<Statement*> statements;
    SymbolTable* symbol_table;
    Class* parent;
    LibraryClass* lib_parent;
    std::vector<Class*> interfaces;
    std::vector<LibraryClass*> lib_interfaces;
    std::vector<Class*> children;
    bool is_virtual;
    bool is_generic;
    bool was_called;
    bool is_interface;
    bool is_public;
    bool is_record;
    bool is_readonly_record;
    bool is_model = false;
    bool is_json = false;                       // 'class Name : json': the compiler writes JsonSchema, JsonFill and FromJson
    std::vector<std::wstring> json_optional;    // the fields 'json(a, b)' marks optional
    MethodCall* anonymous_call;
    std::vector<std::wstring> interface_names;
    std::vector<Class*> generic_classes;
    Type* generic_interface;                       // primary/erasure bound (first)
    std::vector<Type*> extra_generic_interfaces;   // additional bounds (T : A & B & ...)
    std::vector<std::pair<std::wstring, std::vector<Type*> > > bound_arguments;
    GenericVariance generic_variance = GENERIC_INVARIANT;  // out/in declaration-site variance
#ifdef _DIAG_LIB
    std::vector<Expression*> diagnostic_expressions;
#endif

    Class(const std::wstring& f, const int l, const int p, const int el, const int ep, const std::wstring& n, const std::wstring& pn,
          std::vector<std::wstring> &e, std::vector<Class*> &g, bool s, bool i) : ParseNode(f, l, p) {
      end_line_num = el;
      end_line_pos = ep;
      name = n;
      parent_name = pn;
      is_interface = i;
      is_public = s;
      id = -1;
      lambda_id = 0;
      next_method_id = -1;
      parent = nullptr;
      lib_parent = nullptr;
      interface_names = e;
      generic_classes = g;
      is_virtual = is_generic = was_called = false;
      is_record = is_readonly_record = false;
      anonymous_call = nullptr;
      symbol_table = nullptr;
      generic_interface = nullptr;
    }

    Class(const std::wstring& f, const int l, const int p, const int el, const int ep, const std::wstring& n,
          const std::wstring &pn, std::vector<std::wstring> &e) : ParseNode(f, l, p) {
      end_line_num = el;
      end_line_pos = ep;
      name = n;
      parent_name = pn;
      is_interface = false;
      is_public = true;
      id = -1;
      lambda_id = 0;
      next_method_id = -1;
      interface_names = e;
      parent = nullptr;
      lib_parent = nullptr;
      is_virtual = is_generic = was_called = false;
      is_record = is_readonly_record = false;
      anonymous_call = nullptr;
      symbol_table = nullptr;
      generic_interface = nullptr;
    }

    Class(const std::wstring& f, const int l, const int p, const int el, const int ep, const std::wstring& n, bool g) : ParseNode(f, l, p) {
      end_line_num = el;
      end_line_pos = ep;
      name = n;
      is_interface = !g;
      is_public = true;
      id = -1;
      lambda_id = 0;
      next_method_id = -1;
      parent = nullptr;
      lib_parent = nullptr;
      is_virtual = was_called = false;
      is_generic = g;
      is_record = is_readonly_record = false;
      anonymous_call = nullptr;
      symbol_table = nullptr;
      generic_interface = nullptr;
    }

    ~Class() {
    }

  public:
    inline int GetEndLineNumber() {
      return end_line_num;
    }

    inline int GetEndLinePosition() {
      return end_line_pos;
    }

    void SetEndLineNumber(int el) {
      end_line_num = el;
    }

    void SetEndLinePosition(int ep) {
      end_line_pos = ep;
    }

    void SetId(int i) {
      id = i;
    }

    int NextLambda() {
      return lambda_id++;
    }

    int GetId() {
      return id;
    }

    void SetCalled(bool c) {
      was_called = c;
    }

    bool GetCalled() {
      return was_called;
    }

    void SetGenericInterface(const std::wstring &n) {
      generic_interface = TypeFactory::Instance()->MakeType(CLASS_TYPE, n);
      interface_names.push_back(n);
    }

    // Adds an additional bound for compound constraints (T : A & B). The first
    // bound stays in generic_interface (the erasure type); extras are validated
    // as further constraints but do not change erasure.
    void AddGenericInterface(const std::wstring &n) {
      extra_generic_interfaces.push_back(TypeFactory::Instance()->MakeType(CLASS_TYPE, n));
      interface_names.push_back(n);
    }

    // The type arguments written in a bound, 'T : Compare<T>', by the bound's
    // name. The bound is met as the bare class; they are kept to be checked.
    void AddBoundArguments(const std::wstring &n, const std::vector<Type*> &a) {
      bound_arguments.push_back(std::make_pair(n, a));
    }

    const std::vector<std::pair<std::wstring, std::vector<Type*> > > &GetBoundArguments() const {
      return bound_arguments;
    }

    Type* GetGenericInterface() {
      return generic_interface;
    }

    void SetVariance(GenericVariance v) {
      generic_variance = v;
    }

    GenericVariance GetVariance() {
      return generic_variance;
    }

    // All bounds (primary first, then extras) for full constraint validation.
    std::vector<Type*> GetAllGenericInterfaces() {
      std::vector<Type*> all;
      if(generic_interface) {
        all.push_back(generic_interface);
      }
      for(size_t i = 0; i < extra_generic_interfaces.size(); ++i) {
        all.push_back(extra_generic_interfaces[i]);
      }
      return all;
    }

    const std::wstring GetName() const {
      return name;
    }

    std::wstring GetBundleName() {
      const size_t index = name.find_last_of(L'.');
      if(index != std::string::npos) {
        return name.substr(0, index);
      }

      return L"Default";
    }

    const std::wstring GetParentName() const {
      return parent_name;
    }

    void SetParentName(std::wstring n) {
      parent_name = n;
    }

    void SetSymbolTable(SymbolTable *t) {
      symbol_table = t;
    }

    SymbolTable* GetSymbolTable() {
      return symbol_table;
    }

    void SetAnonymousCall(MethodCall* c) {
      anonymous_call = c;
    }

    MethodCall* GetAnonymousCall() {
      return anonymous_call;
    }

    bool AddMethod(Method* m) {
      // Indexed, not scanned. This walked every method already added and
      // compared parsed names, and GetParsedName() returns by VALUE -- so a
      // class with n methods built n*(n-1)/2 wstring copies just to reject
      // duplicates. Parsing one class of 1600 methods spent 1394 ms here,
      // against 209 ms for the whole context phase; time per method grew
      // 0.19 ms -> 0.87 ms between 200 and 1600 methods, ~3.8x per doubling.
      //
      // Same semantics: a duplicate parsed name is rejected without being
      // added, method_list keeps insertion order (emit depends on it), and
      // the name is recorded only once the method is accepted.
      const std::wstring parsed_name = m->GetParsedName();
      if(!method_names.insert(parsed_name).second) {
        return false;
      }
      method_list.push_back(m);
      m->SetClass(this);

      return true;
    }

    void SetVirtual(bool v) {
      is_virtual = v;
    }

    bool IsVirtual() {
      return is_virtual;
    }

    bool IsInterface() {
      return is_interface;
    }

    bool IsPublic() {
      return is_public;
    }

    void SetJson(bool j, const std::vector<std::wstring>& optional) {
      is_json = j;
      json_optional = optional;
    }

    bool IsJson() {
      return is_json;
    }

    // the class a 'model' is written out as: its one function that holds the user's lines is Run, and the
    // rest is glue the compiler wrote
    void SetModel(bool m) {
      is_model = m;
    }

    bool IsModel() {
      return is_model;
    }

    const std::vector<std::wstring>& GetJsonOptional() {
      return json_optional;
    }

    void SetRecord(bool r) {
      is_record = r;
    }

    bool IsRecord() {
      return is_record;
    }

    void SetReadonlyRecord(bool r) {
      is_readonly_record = r;
    }

    bool IsReadonlyRecord() {
      return is_readonly_record;
    }

    bool HasGenerics() {
      return !generic_classes.empty();
    }

    int GenericIndex(const std::wstring& n) {
      for(size_t i = 0; i < generic_classes.size(); ++i) {
        if(n == generic_classes[i]->GetName()) {
          return (int)i;
        }
      }

      return -1;
    }

    const std::vector<Class*> GetGenericClasses() {
      return generic_classes;
    }

    void SetGenericClasses(const std::vector<Class*> &g) {
      generic_classes = g;
    }

    bool HasGenericInterface() {
      return generic_interface != nullptr;
    }

    std::vector<std::wstring> GetInterfaceNames() {
      return interface_names;
    }

    const std::vector<std::wstring> GetGenericStrings() {
      std::vector<std::wstring> generic_strings;

      for(size_t i = 0; i < generic_classes.size(); ++i) {
        Class* generic_class = generic_classes[i];
        std::wstring generic_string = generic_class->GetName();
        generic_string += L'|';
        // Encode all bounds separated by '&'. A single bound emits exactly the
        // old "name|bound" form, so existing libraries serialize byte-identically.
        if(generic_class->HasGenericInterface()) {
          const std::vector<Type*> bounds = generic_class->GetAllGenericInterfaces();
          for(size_t b = 0; b < bounds.size(); ++b) {
            if(b > 0) {
              generic_string += L'&';
            }
            generic_string += bounds[b]->GetName();
          }
        }
        // Append variance only when non-default ("name|bound|out"/"|in"); invariant
        // params emit "name|bound" exactly as before, so existing libraries are
        // byte-identical.
        if(generic_class->GetVariance() == GENERIC_COVARIANT) {
          generic_string += L"|out";
        }
        else if(generic_class->GetVariance() == GENERIC_CONTRAVARIANT) {
          generic_string += L"|in";
        }
        generic_strings.push_back(generic_string);
      }

      return generic_strings;
    }

    Class* GetGenericClass(const std::wstring& n) {
      const int index = GenericIndex(n);
      if(index > -1) {
        return generic_classes[index];
      }

      return nullptr;
    }

    bool IsGeneric() {
      return is_generic;
    }

    void AddStatement(Statement* s) {
      statements.push_back(s);
    }

    std::vector<Statement*> GetStatements() {
      return statements;
    }

    Method* GetMethod(const std::wstring &n) {
      std::map<const std::wstring, Method*>::iterator result = methods.find(n);
      if(result != methods.end()) {
        return result->second;
      }

      return nullptr;
    }

    std::vector<Method*> GetUnqualifiedMethods(const std::wstring &n) {
      std::vector<Method*> results;
      std::pair<std::multimap<const std::wstring, Method*>::iterator, std::multimap<const std::wstring, Method*>::iterator> result;
      result = unqualified_methods.equal_range(n);
      std::multimap<const std::wstring, Method*>::iterator iter = result.first;
      for(iter = result.first; iter != result.second; ++iter) {
        results.push_back(iter->second);
      }

      return results;
    }

    std::vector<Method*> GetAllUnqualifiedMethods(const std::wstring &n) {
      if(n == L"New") {
        return GetUnqualifiedMethods(n);
      }

      // A method a nearer class declares with the same encoded parameters
      // stands in place of the farther one, as a library's class lists them
      // (ContextAnalyzer::InheritedLibraryMethods). Both were listed, so a
      // child's 'Mx<T>(x : T)' over a parent's 'Mx(x : Base)' was called from
      // a library and the parent's from source.
      std::vector<Method*> results = GetUnqualifiedMethods(n);
      std::set<std::wstring> seen;
      for(size_t i = 0; i < results.size(); ++i) {
        const std::wstring &name = results[i]->GetEncodedName();
        const size_t start = name.find(L':');
        seen.insert(start == std::wstring::npos ? name : name.substr(start));
      }
      Class* next = parent;
      while(next) {
        std::vector<Method*> next_results = next->GetUnqualifiedMethods(n);
        for(size_t i = 0; i < next_results.size(); ++i) {
          const std::wstring &name = next_results[i]->GetEncodedName();
          const size_t start = name.find(L':');
          if(seen.insert(start == std::wstring::npos ? name : name.substr(start)).second) {
            results.push_back(next_results[i]);
          }
        }
        next = next->GetParent();
      }
      return results;
    }

    const std::vector<Method*> GetMethods() {
      return method_list;
    }

    void SetParent(Class* p) {
      parent = p;
    }

    Class* GetParent() {
      return parent;
    }

    void SetLibraryParent(LibraryClass* p) {
      lib_parent = p;
    }

    LibraryClass* GetLibraryParent() {
      return lib_parent;
    }

    void SetInterfaces(std::vector<Class*>& i) {
      interfaces = i;
    }

    std::vector<Class*> GetInterfaces() {
      return interfaces;
    }

    void SetLibraryInterfaces(std::vector<LibraryClass*>& i) {
      lib_interfaces = i;
    }

    std::vector<LibraryClass*> GetLibraryInterfaces() {
      return lib_interfaces;
    }

    void AddChild(Class* c) {
      children.push_back(c);
    }

    std::vector<Class*> GetChildren() {
      return children;
    }

    void AssociateMethods();

    void AssociateMethod(Method* method);

    bool HasDefaultNew();

    int NextMethodId() {
      return ++next_method_id;
    }

#ifdef _DIAG_LIB
    void SetExpressions(std::vector<Expression*> &e) {
      diagnostic_expressions = e;
    }

    std::vector < Expression*> GetExpressions() {
      return diagnostic_expressions;
    }
#endif
  };

  /****************************
   * MethodCall class
   ****************************/
  class MethodCall : public Statement, public Expression {
    friend class TreeFactory;
    bool is_map_literal = false;
    // the bound a call on a value of a type parameter was found in, where it is not
    // the first: the value is cast to it before the call (ContextAnalyzer::SelectBoundClass)
    Class* bound_receiver_klass = nullptr;
    LibraryClass* bound_receiver_lib_klass = nullptr;
    EnumItem* enum_item;
    Class* original_klass;
    Class* anonymous_klass;
    Method* method;
    LibraryClass* original_lib_klass;
    LibraryMethod* lib_method;
    LibraryEnumItem* lib_enum_item;
    std::wstring variable_name;
    std::wstring method_name;
    std::map<std::wstring, Type*> method_generic_bindings;
    std::vector<size_t> named_eval_order;
    std::vector<SymbolEntry*> named_temps;
    ExpressionList* expressions;
    SymbolEntry* entry;
    MethodCallType call_type;
    Type* array_type;
    Variable* variable;
    bool is_enum_call;
    Type* func_rtrn;
    bool is_func_def;
    bool is_dyn_func_call;
    instructions::MemoryType is_rouge_return;
    SymbolEntry* dyn_func_entry;
    MethodCall* func_ref_unwrap;
    std::vector<Type*> concrete_types;
    std::vector<Type*> receiver_generics;
    int mid_line_num;
    int mid_line_pos;
    bool is_try_intrinsic;
    // defaulted in-class: the constructor in tree.cpp that builds 'New' calls never set it
    bool is_try_guarded = false;
    bool is_otherwise_intrinsic;
    bool is_class_receiver = false;
    std::wstring array_type_parameter;
    bool on_parameter_bound = false;
    bool written_is_result = false;
    bool is_unqualified = false;
    Type* chain_receiver = nullptr;
    // Subscript applied to the RESULT of this call, as in 'GetItems()[0]'.
    // Distinct from Variable::indices, which subscripts a named variable.
    // Defaulted in-class so the five constructors need not each set it.
    ExpressionList* call_indices = nullptr;
    // A curried application 'F(a)(b)': this link calls the function value the
    // previous link returned. It has no name; the analyzer binds it to a hidden
    // local holding that value (#1184).
    bool is_curried_call = false;
    // A hole of a prompt literal, 'Slot("name", name)': 0 for any other call, 1 for '{name}', and for
    // '{name : Type}' 2 String, 3 Int, 4 Float, 5 Bool, 6 Char, 7 Byte (docs/design/AGENT_SYNTAX.md).
    int prompt_hole = 0;

    MethodCall(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num,
               const int end_line_pos, MethodCallType t, const std::wstring &v, ExpressionList* e);

    MethodCall(const std::wstring& file_name, const int line_num, const int line_pos, const int ml, const int mp,
               const int end_line_num, const int end_line_pos, const std::wstring& v, const std::wstring& m,
               ExpressionList* e) : Statement(file_name, line_num, line_pos, end_line_num, end_line_pos), Expression(file_name, line_num, line_pos) {
      mid_line_num = ml;
      mid_line_pos = mp;
      variable_name = v;
      call_type = METHOD_CALL;
      method_name = m;
      expressions = e;
      entry = dyn_func_entry = nullptr;
      method = nullptr;
      array_type = nullptr;
      variable = nullptr;
      enum_item = nullptr;
      method = nullptr;
      lib_method = nullptr;
      lib_enum_item = nullptr;
      original_klass = nullptr;
      original_lib_klass = nullptr;
      is_enum_call = is_func_def = is_dyn_func_call = false;
      func_ref_unwrap = nullptr;
      is_rouge_return = instructions::NIL_TYPE;
      func_rtrn = nullptr;
      anonymous_klass = nullptr;
      is_try_intrinsic = is_otherwise_intrinsic = is_try_guarded = false;
    }

    MethodCall(const std::wstring& file_name, const int line_num, const int line_pos, const int end_line_num,
               const int end_line_pos, const std::wstring& v, const std::wstring &m) : Statement(file_name, line_num, line_pos, end_line_num, end_line_pos), Expression(file_name, line_num, line_pos) {
      mid_line_num = mid_line_pos = -1;
      variable_name = v;
      call_type = ENUM_CALL;
      method_name = m;
      expressions = nullptr;
      entry = dyn_func_entry = nullptr;
      method = nullptr;
      array_type = nullptr;
      variable = nullptr;
      enum_item = nullptr;
      method = nullptr;
      lib_method = nullptr;
      lib_enum_item = nullptr;
      original_klass = nullptr;
      original_lib_klass = nullptr;
      is_enum_call = is_func_def = is_dyn_func_call = false;
      func_ref_unwrap = nullptr;
      is_rouge_return = instructions::NIL_TYPE;
      func_rtrn = nullptr;
      anonymous_klass = nullptr;
      is_try_intrinsic = is_otherwise_intrinsic = is_try_guarded = false;
    }

    MethodCall(const std::wstring& file_name, const int line_num, const int line_pos, const int end_line_num,
               const int end_line_pos, Variable* v) : Statement(file_name, line_num, line_pos, end_line_num, end_line_pos), Expression(file_name, line_num, line_pos) {
      mid_line_num = mid_line_pos = -1;
      call_type = ENUM_CALL;
      variable = v;
      expressions = nullptr;
      entry = dyn_func_entry = nullptr;
      method = nullptr;
      array_type = nullptr;
      enum_item = nullptr;
      method = nullptr;
      lib_method = nullptr;
      lib_enum_item = nullptr;
      original_klass = nullptr;
      original_lib_klass = nullptr;
      is_enum_call = is_func_def = is_dyn_func_call = false;
      func_ref_unwrap = nullptr;
      is_rouge_return = instructions::NIL_TYPE;
      func_rtrn = nullptr;
      anonymous_klass = nullptr;
      is_try_intrinsic = is_otherwise_intrinsic = is_try_guarded = false;
    }

    MethodCall(const std::wstring& file_name, const int line_num, const int line_pos, const int ml, const int mp,
               const int end_line_num, const int end_line_pos, Variable* v, const std::wstring& m,
               ExpressionList* e) : Statement(file_name, line_num, line_pos, end_line_num, end_line_pos), Expression(file_name, line_num, line_pos) {
      mid_line_num = ml;
      mid_line_pos = mp;
      variable = v;
      call_type = METHOD_CALL;
      method_name = m;
      expressions = e;
      entry = dyn_func_entry = nullptr;
      method = nullptr;
      array_type = nullptr;
      enum_item = nullptr;
      method = nullptr;
      lib_method = nullptr;
      lib_enum_item = nullptr;
      original_klass = nullptr;
      original_lib_klass = nullptr;
      is_enum_call = is_func_def = is_dyn_func_call = false;
      func_ref_unwrap = nullptr;
      func_rtrn = nullptr;
      is_rouge_return = instructions::NIL_TYPE;
      anonymous_klass = nullptr;
      is_try_intrinsic = is_otherwise_intrinsic = is_try_guarded = false;
    }

    ~MethodCall() {
    }

  public:
    // parse time: this call is inside a Try() region (a '?->' earlier in its
    // chain), so a later '?->' adds no second Try()
    bool IsTryGuarded() const { return is_try_guarded; }
    void SetTryGuarded(bool v) { is_try_guarded = v; }
    bool IsTryIntrinsic() const { return is_try_intrinsic; }
    void SetTryIntrinsic(bool v) { is_try_intrinsic = v; }

    // The name before '->' is a class and never a variable: 'infer M()', 'sample Dist()' and the class
    // the compiler writes for a 'model' or an 'agent', whose names a program's variables may share.
    // 'T->New[n]' of a method's own type parameter: the parser names the
    // bound, and this is the parameter whose array it is
    const std::wstring &GetArrayTypeParameter() const { return array_type_parameter; }
    void SetArrayTypeParameter(const std::wstring &n) { array_type_parameter = n; }
    // a call on a value of a class that a type parameter in scope may be held as (its bound, or a parent of it)
    bool IsOnParameterBound() const { return on_parameter_bound; }
    void SetOnParameterBound(bool b) { on_parameter_bound = b; }
    // what is written after the call, 'Make(a)<Dog>', is the whole of what a generic method returns (its 'T')
    bool IsWrittenResult() const { return written_is_result; }
    void SetWrittenResult(bool b) { written_is_result = b; }

    bool IsClassReceiver() const { return is_class_receiver; }
    void SetClassReceiver() { is_class_receiver = true; }

    // 'Run(x)', with nothing before it: the variable name is the class the call is written in, put there
    // by the parser. It is not a name in the program, so no variable is meant by it.
    bool IsUnqualified() const { return is_unqualified; }
    void SetUnqualified(bool u = true) { is_unqualified = u; }

    // the name of the receiver is never looked up as a variable
    bool HasNoVariableReceiver() const { return is_class_receiver || is_unqualified; }

    // Subscript applied to this call's result: 'GetItems()[0]'
    ExpressionList* GetCallIndices() { return call_indices; }
    void SetCallIndices(ExpressionList* i) { call_indices = i; }

    // 'F(a)(b)': this link applies the previous link's function-valued result
    bool IsCurriedCall() const { return is_curried_call; }
    void SetCurriedCall() { is_curried_call = true; }
    int GetPromptHole() const { return prompt_hole; }
    void SetPromptHole(int h) { prompt_hole = h; }
    bool IsOtherwiseIntrinsic() const { return is_otherwise_intrinsic; }
    void SetOtherwiseIntrinsic(bool v) { is_otherwise_intrinsic = v; }

    void SetFunctionalReturn(Type* r) {
      func_rtrn = r;
      is_func_def = true;
    }

    Type* GetFunctionalReturn() {
      return func_rtrn;
    }

    bool IsFunctionDefinition() {
      return is_func_def;
    }

    void SetFunctionalCall(SymbolEntry* e) {
      dyn_func_entry = e;
      is_dyn_func_call = true;
    }

    bool IsFunctionalCall() {
      return is_dyn_func_call;
    }

    inline int GetMidLineNumber() {
      return mid_line_num;
    }

    inline int GetMidLinePosition() {
      return mid_line_pos;
    }

    inline void SetMidLinePosition(int ml, int mp) {
      mid_line_num = ml;
      mid_line_pos = mp;
    }

    SymbolEntry* GetFunctionalEntry() {
      return dyn_func_entry;
    }

    // For a desugared direct FuncRef call `v(args)`: the synthesized `v->Get()`
    // unwrap whose result is materialized into the functional-entry temp before
    // the DYN_MTHD_CALL. Null for ordinary `fn()` functional calls.
    void SetFuncRefUnwrap(MethodCall* m) {
      func_ref_unwrap = m;
    }

    MethodCall* GetFuncRefUnwrap() {
      return func_ref_unwrap;
    }

    void SetEnumCall(bool e) {
      is_enum_call = e;
    }

    bool IsEnumCall() {
      return is_enum_call;
    }

    void SetRougeReturn(instructions::MemoryType t) {
      is_rouge_return = t;
    }

    instructions::MemoryType GetRougeReturn() {
      return is_rouge_return;
    }

    MethodCallType GetCallType() {
      return call_type;
    }

    Type* GetArrayType() {
      return array_type;
    }

    const std::wstring GetVariableName() const {
      return variable_name;
    }

    // the constructor of a map literal, once the analyzer has named its class
    void SetMapLiteral() {
      is_map_literal = true;
    }

    bool IsMapLiteral() {
      return is_map_literal;
    }

    void SetVariableName(const std::wstring v) {
      variable_name = v;
    }

    void SetEntry(SymbolEntry* e) {
      entry = e;
    }

    Variable* GetVariable() {
      return variable;
    }

    void SetVariable(Variable* v) {
      variable = v;
    }

    SymbolEntry* GetEntry() {
      return entry;
    }

    const std::wstring GetMethodName() const {
      return method_name;
    }

    // a call with named arguments is bound to its generated forwarder (#1244)
    void SetMethodName(const std::wstring &m) {
      method_name = m;
    }

    // A named call to a library method (#1244): its arguments are passed in
    // parameter order but evaluated as written. Each written argument is stored
    // in a hidden local first; GetNamedEvalOrder lists their positions in the
    // argument list in written order, and GetNamedTemps the local for each
    // position (nullptr for a placeholder or the mask).
    const std::vector<size_t> &GetNamedEvalOrder() {
      return named_eval_order;
    }

    const std::vector<SymbolEntry*> &GetNamedTemps() {
      return named_temps;
    }

    void SetNamedEvaluation(const std::vector<size_t> &o, const std::vector<SymbolEntry*> &t) {
      named_eval_order = o;
      named_temps = t;
    }

    // a generic method's type arguments, inferred from this call's arguments (#1242)
    const std::map<std::wstring, Type*> &GetMethodGenericBindings() {
      return method_generic_bindings;
    }

    void SetMethodGenericBindings(const std::map<std::wstring, Type*> &b) {
      method_generic_bindings = b;
    }

    void SetEnumName(const std::wstring &v, const std::wstring& m) {
      method_name = m;
      variable_name = v;
    }

    const std::vector<Type*> GetConcreteTypes() {
      return concrete_types;
    }

    bool HasConcreteTypes() {
      return concrete_types.size() > 0;
    }

    void SetConcreteTypes(std::vector<Type*> &c) {
      concrete_types  = c;
    }

    ExpressionType GetExpressionType() {
      return METHOD_CALL_EXPR;
    }

    StatementType GetStatementType() {
      return METHOD_CALL_STMT;
    }

    ExpressionList* GetCallingParameters() {
      return expressions;
    }

    void SetCallingParameters(ExpressionList* e) {
      expressions = e;
    }

    void SetEnumItem(EnumItem* i, const std::wstring &enum_name) {
      enum_item = i;
      SetEvalType(TypeFactory::Instance()->MakeType(CLASS_TYPE, enum_name), false);
    }

    void SetMethod(Method* m, bool set_rtrn = true) {
      method = m;
      if(set_rtrn) {
        eval_type = TypeFactory::Instance()->MakeType(m->GetReturn());
        if(method_call) {
          method_call->SetEvalType(eval_type, false);
        }
      }
    }

    void SetLibraryEnumItem(LibraryEnumItem* i, const std::wstring &enum_name) {
      lib_enum_item = i;
      SetEvalType(TypeFactory::Instance()->MakeType(CLASS_TYPE, enum_name), false);
    }

    // The type arguments of the value this call is made on, when that value is
    // the previous call's result: `m->Find(k)->Insert(x)` makes Insert on a
    // Set<String>. SetMethod/SetLibraryMethod replace eval_type with the raw
    // return, so they cannot live there (#1182).
    void SetReceiverGenerics(const std::vector<Type*>& g) {
      receiver_generics = g;
    }

    const std::vector<Type*>& GetReceiverGenerics() const {
      return receiver_generics;
    }

    // The type of the value this call is made on, when that value is an
    // expression and not a variable: the previous link of a chain, a '?:', a
    // '??', the receiver of a '?->'.
    void SetChainReceiver(Type* t) {
      chain_receiver = t;
    }

    Type* GetChainReceiver() const {
      return chain_receiver;
    }

    void SetLibraryMethod(LibraryMethod* l, bool set_rtrn = true) {
      lib_method = l;
      if(set_rtrn) {
        eval_type = TypeFactory::Instance()->MakeType(l->GetReturn());
        if(method_call) {
          method_call->SetEvalType(eval_type, false);
        }
      }
    }

    EnumItem* GetEnumItem() {
      return enum_item;
    }

    LibraryEnumItem* GetLibraryEnumItem() {
      return lib_enum_item;
    }

    Method* GetMethod() {
      return method;
    }

    LibraryMethod* GetLibraryMethod() {
      return lib_method;
    }

    void SetAnonymousClass(Class* c) {
      anonymous_klass = c;
    }

    void SetOriginalClass(Class* c) {
      original_klass = c;
    }

    void SetOriginalLibraryClass(LibraryClass* c) {
      original_lib_klass = c;
    }

  public:
    void SetBoundReceiver(Class* c, LibraryClass* l) {
      bound_receiver_klass = c;
      bound_receiver_lib_klass = c ? nullptr : l;
    }

    Class* GetBoundReceiverClass() {
      return bound_receiver_klass;
    }

    LibraryClass* GetBoundReceiverLibraryClass() {
      return bound_receiver_lib_klass;
    }

  };

  /*************************
   * Lambda expression class
   *************************/
  class Lambda : public Expression {
    friend class TreeFactory;
    int end_line_num;
    int end_line_pos;
    Type* type;
    std::wstring name;
    Method* method;
    ExpressionList* parameters;
    MethodCall* method_call;
    std::vector<std::pair<SymbolEntry*, SymbolEntry*> > copies;

  public:
    Lambda(const std::wstring& file_name, const int line_num, const int line_pos, const int el, const int ep, Type* t, const std::wstring &n, Method* m, ExpressionList* p) : Expression(file_name, line_num, line_pos) {
      end_line_num = el;
      end_line_pos = ep;
      type = t;
      name = n;
      method = m;
      parameters = p;
      method_call = nullptr;
    }

    ~Lambda() {
    }

    ExpressionType GetExpressionType() {
      return LAMBDA_EXPR;
    }

    const std::wstring GetName() {
      return name;
    }

    inline int GetEndLineNumber() {
      return end_line_num;
    }

    inline int GetEndLinePosition() {
      return end_line_pos;
    }

    void SetEndLineNumber(int el) {
      end_line_num = el;
    }

    void SetEndLinePosition(int ep) {
      end_line_pos = ep;
    }

    Type* GetLambdaType() {
      return type;
    }

    Method* GetMethod() {
      return method;
    }

    ExpressionList* GetParameters() {
      return parameters;
    }

    MethodCall* GetMethodCall() {
      return method_call;
    }

    void SetMethodCall(MethodCall* c) {
      method_call = c;
    }

    void AddClosure(SymbolEntry* var_entry, SymbolEntry* capture_entry) {
      copies.push_back(std::pair<SymbolEntry*, SymbolEntry*>(var_entry, capture_entry));
    }

    inline bool HasClosure(SymbolEntry* capture_entry) {
      return GetClosure(capture_entry) != nullptr;
    }

    inline SymbolEntry* GetClosure(SymbolEntry* capture_entry) {
      for(size_t i = 0; i < copies.size(); ++i) {
        if(copies[i].second == capture_entry) {
          return copies[i].first;
        }
      }

      return nullptr;
    }

    std::vector<std::pair<SymbolEntry*, SymbolEntry*> > GetClosures() {
      return copies;
    }
  };

  /****************************
   * TreeFactory class
   ****************************/
  class TreeFactory {
    // The factory this THREAD is currently allocating into. A ParsedProgram owns
    // its own and binds it while being parsed or analyzed, so two threads can work
    // on two programs at once. This used to be one process-wide pointer shared by
    // every parse and analysis in the process, which is why concurrent diagnostics
    // had to be serialized behind a global lock, and why destroying one program
    // freed the AST of every other one (issue #659).
    static thread_local TreeFactory* instance;

    std::vector<ParseNode*> nodes;
    std::vector<Statement*> statements;
    std::vector<Expression*> expressions;
    std::vector<DeclarationList*> declaration_lists;
    std::vector<StatementList*> statement_lists;
    std::vector<ExpressionList*> expression_lists;
    std::vector<MethodCall*> calls;
    std::vector<SymbolEntry*> entries;
    std::vector<Declaration*> declarations;

  public:
    TreeFactory() {
    }

    ~TreeFactory() {
      Clear();
    }

    // The factory bound to this thread. Falls back to a lazily created per-thread
    // one for the few allocations that happen outside any program; that fallback is
    // what the whole compiler used to share.
    static TreeFactory* Instance();

    // Binds `factory` for this thread and returns the previous binding so a caller
    // can restore it. Prefer ScopedProgramFactories to calling this directly.
    static TreeFactory* Bind(TreeFactory* factory) {
      TreeFactory* previous = instance;
      instance = factory;
      return previous;
    }

    void Clear() {
      while(!nodes.empty()) {
        ParseNode* tmp = nodes.back();
        nodes.pop_back();
        // delete
        delete tmp;
        tmp = nullptr;
      }

      while(!expressions.empty()) {
        Expression* tmp = expressions.back();
        expressions.pop_back();
        // delete
        delete tmp;
        tmp = nullptr;
      }

      while(!statements.empty()) {
        Statement* tmp = statements.back();
        statements.pop_back();
        // delete
        delete tmp;
        tmp = nullptr;
      }

      while(!declaration_lists.empty()) {
        DeclarationList* tmp = declaration_lists.back();
        declaration_lists.pop_back();
        // delete
        delete tmp;
        tmp = nullptr;
      }
      declaration_lists.clear();

      while(!statement_lists.empty()) {
        StatementList* tmp = statement_lists.back();
        statement_lists.pop_back();
        // delete
        delete tmp;
        tmp = nullptr;
      }

      while(!expression_lists.empty()) {
        ExpressionList* tmp = expression_lists.back();
        expression_lists.pop_back();
        // delete
        delete tmp;
        tmp = nullptr;
      }

      while(!calls.empty()) {
        MethodCall* tmp = calls.back();
        calls.pop_back();
        // delete
        delete tmp;
        tmp = nullptr;
      }

      while(!entries.empty()) {
        SymbolEntry* tmp = entries.back();
        entries.pop_back();
        // delete
        delete tmp;
        tmp = nullptr;
      }

      // Deliberately does NOT touch `instance`. Clear() used to end in
      // `delete instance`, i.e. delete this, so releasing one program tore down
      // the factory the rest of the process was still allocating into.
      // Ownership now belongs to the ParsedProgram, whose destructor deletes it.
    }

    Alias* MakeAlias(const std::wstring& file_name, const int line_num, const int line_pos, const std::wstring& name) {
      Alias* tmp = new Alias(file_name, line_num, line_pos, name);
      nodes.push_back(tmp);
      return tmp;
    }

    Enum* MakeEnum(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos, const std::wstring &name, INT64_VALUE offset) {
      Enum* tmp = new Enum(file_name, line_num, line_pos, end_line_num, end_line_pos, name, offset);
      nodes.push_back(tmp);
      return tmp;
    }

    Enum* MakeEnum(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos, const std::wstring &name) {
      Enum* tmp = new Enum(file_name, line_num, line_pos, end_line_num, end_line_pos, name);
      nodes.push_back(tmp);
      return tmp;
    }

    EnumItem* MakeEnumItem(const std::wstring &file_name, const int line_num, const int line_pos, const std::wstring &name, Enum* e) {
      EnumItem* tmp = new EnumItem(file_name, line_num, line_pos, name, e);
      nodes.push_back(tmp);
      return tmp;
    }

    Class* MakeClass(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos, const std::wstring &name,
                     const std::wstring &parent_name, std::vector<std::wstring> &interfaces, std::vector<Class*> generics, bool is_public, bool is_interface) {
      Class* tmp = new Class(file_name, line_num, line_pos, end_line_num, end_line_pos, name, parent_name, interfaces, generics, is_public, is_interface);
      nodes.push_back(tmp);
      return tmp;
    }

    Class* MakeClass(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos, const std::wstring &name,
                     const std::wstring &parent_name, std::vector<std::wstring> &interfaces) {
      Class* tmp = new Class(file_name, line_num, line_pos, end_line_num, end_line_pos, name, parent_name, interfaces);
      nodes.push_back(tmp);
      return tmp;
    }

    Class* MakeClass(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos, const std::wstring &name, bool is_generic) {
      Class* tmp = new Class(file_name, line_num, line_pos, end_line_num, end_line_pos, name, is_generic);
      nodes.push_back(tmp);
      return tmp;
    }

    Method* MakeMethod(const std::wstring &file_name, const int line_num, const int line_pos, const int mid_line_num, const int mid_line_pos, const std::wstring &name,
                       MethodType type, bool is_function, bool is_native) {
      Method* tmp = new Method(file_name, line_num, line_pos, mid_line_num, mid_line_pos, name, type, is_function, is_native);
      nodes.push_back(tmp);
      return tmp;
    }

    Method* MakeMethod(const std::wstring& file_name, const int line_num, const int line_pos, const int mid_line_num, const int mid_line_pos, const std::wstring& name) {
      Method* tmp = new Method(file_name, line_num, line_pos, mid_line_num, mid_line_pos, name);
      nodes.push_back(tmp);
      return tmp;
    }

    Lambda* MakeLambda(const std::wstring& file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos, Type* t, const std::wstring &n, Method* m, ExpressionList* p) {
      Lambda* tmp = new Lambda(file_name, line_num, line_pos, end_line_num, end_line_pos, t, n, m, p);
      nodes.push_back(tmp);
      return tmp;
    }

    StatementList* MakeStatementList() {
      StatementList* tmp = new StatementList;
      statement_lists.push_back(tmp);
      return tmp;
    }

    DeclarationList* MakeDeclarationList() {
      DeclarationList* tmp = new DeclarationList;
      declaration_lists.push_back(tmp);
      return tmp;
    }

    ExpressionList* MakeExpressionList() {
      ExpressionList* tmp = new ExpressionList;
      expression_lists.push_back(tmp);
      return tmp;
    }

    SystemStatement* MakeSystemStatement(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos, instructions::InstructionType instr) {
      SystemStatement* tmp = new SystemStatement(file_name, line_num, line_pos, end_line_num, end_line_pos, instr);
      statements.push_back(tmp);
      return tmp;
    }

    SystemStatement* MakeSystemStatement(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos, instructions::Traps trap) {
      SystemStatement* tmp = new SystemStatement(file_name, line_num, line_pos, end_line_num, end_line_pos, trap);
      statements.push_back(tmp);
      return tmp;
    }

    SimpleStatement* MakeSimpleStatement(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos, Expression* expression) {
      SimpleStatement* tmp = new SimpleStatement(file_name, line_num, line_pos, end_line_num, end_line_pos, expression);
      statements.push_back(tmp);
      return tmp;
    }

    EmptyStatement* MakeEmptyStatement(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos) {
      EmptyStatement*  tmp = new EmptyStatement(file_name, line_num, line_pos, end_line_num, end_line_pos);
      statements.push_back(tmp);
      return tmp;
    }

    StringConcat* MakeStringConcat(std::list<Expression*> e, std::unordered_map<Expression*, Method*> ms, std::unordered_map<Expression*, LibraryMethod*> ls) {
      StringConcat* tmp = new StringConcat(std::move(e), std::move(ms), std::move(ls));
      expressions.push_back(tmp);
      return tmp;
    }

    Variable* MakeVariable(const std::wstring &file_name, const int line_num, const int line_pos, const std::wstring &name) {
      Variable* tmp = new Variable(file_name, line_num, line_pos, name);
      expressions.push_back(tmp);
      return tmp;
    }

    Cond* MakeCond(const std::wstring &file_name, const int line_num, const int line_pos, Expression* c, Expression* s, Expression* e) {
      Cond* tmp = new Cond(file_name, line_num, line_pos, c, s, e);
      expressions.push_back(tmp);
      return tmp;
    }

    SequenceExpression* MakeSequenceExpression(const std::wstring &file_name, const int line_num, const int line_pos, Expression* value) {
      SequenceExpression* tmp = new SequenceExpression(file_name, line_num, line_pos, value);
      expressions.push_back(tmp);
      return tmp;
    }

    StaticArray* MakeStaticArray(const std::wstring &file_name, const int line_num, const int line_pos, ExpressionList* exprs) {
      StaticArray* tmp = new StaticArray(file_name, line_num, line_pos, exprs);
      expressions.push_back(tmp);
      return tmp;
    }

    Declaration* MakeDeclaration(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos, SymbolEntry* entry,
                                 Declaration* child, Assignment* assign) {
      Declaration* tmp = new Declaration(file_name, line_num, line_pos, end_line_num, end_line_pos, entry, child, assign);
      statements.push_back(tmp);
      return tmp;
    }

    Declaration* MakeDeclaration(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos, SymbolEntry* entry, Assignment* assign) {
      Declaration* tmp = new Declaration(file_name, line_num, line_pos, end_line_num, end_line_pos, entry, nullptr, assign);
      statements.push_back(tmp);
      return tmp;
    }

    Declaration* MakeDeclaration(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos, SymbolEntry* entry, Declaration* child) {
      Declaration* tmp = new Declaration(file_name, line_num, line_pos, end_line_num, end_line_pos, entry, child);
      statements.push_back(tmp);
      return tmp;
    }

    CalculatedExpression* MakeCalculatedExpression(const std::wstring &file_name, const int line_num, const int line_pos,
                                                   ExpressionType type, Expression* lhs, Expression* rhs) {
      CalculatedExpression* tmp = new CalculatedExpression(file_name, line_num, line_pos, type, lhs, rhs);
      expressions.push_back(tmp);
      return tmp;
    }

    CalculatedExpression* MakeCalculatedExpression(const std::wstring &file_name, const int line_num, const int line_pos, ExpressionType type) {
      CalculatedExpression* tmp = new CalculatedExpression(file_name, line_num, line_pos, type);
      expressions.push_back(tmp);
      return tmp;
    }

    IntegerLiteral* MakeIntegerLiteral(const std::wstring &file_name, const int line_num, const int line_pos, INT64_VALUE value) {
      IntegerLiteral* tmp = new IntegerLiteral(file_name, line_num, line_pos, value);
      expressions.push_back(tmp);
      return tmp;
    }

    FloatLiteral* MakeFloatLiteral(const std::wstring &file_name, const int line_num, const int line_pos, FLOAT_VALUE value) {
      FloatLiteral* tmp = new FloatLiteral(file_name, line_num, line_pos, value);
      expressions.push_back(tmp);
      return tmp;
    }

    CharacterLiteral* MakeCharacterLiteral(const std::wstring &file_name, const int line_num, const int line_pos, wchar_t value) {
      CharacterLiteral* tmp = new CharacterLiteral(file_name, line_num, line_pos, value);
      expressions.push_back(tmp);
      return tmp;
    }

    CharacterString* MakeCharacterString(const std::wstring &file_name, const int line_num, const int line_pos,
                                         const std::wstring &char_string, const bool is_lit) {
      CharacterString* tmp = new CharacterString(file_name, line_num, line_pos, char_string, is_lit);
      expressions.push_back(tmp);
      return tmp;
    }

    NilLiteral* MakeNilLiteral(const std::wstring &file_name, const int line_num, const int line_pos) {
      NilLiteral* tmp = new NilLiteral(file_name, line_num, line_pos);
      expressions.push_back(tmp);
      return tmp;
    }

    BooleanLiteral* MakeBooleanLiteral(const std::wstring &file_name, const int line_num, const int line_pos, bool boolean) {
      BooleanLiteral* tmp = new BooleanLiteral(file_name, line_num, line_pos, boolean);
      expressions.push_back(tmp);
      return tmp;
    }

    MethodCall* MakeMethodCall(const std::wstring &file_name, const int line_num, const int line_pos,
                               const int end_line_num, const int end_line_pos, MethodCallType type,
                               const std::wstring &value, ExpressionList* exprs) {
      MethodCall* tmp = new MethodCall(file_name, line_num, line_pos, end_line_num, end_line_pos, type, value, exprs);
      calls.push_back(tmp);
      return tmp;
    }

    MethodCall* MakeMethodCall(const std::wstring& file_name, const int line_num, const int line_pos,
                               const int mid_line_num, const int mid_line_pos,
                               const int end_line_num, const int end_line_pos,
                               const std::wstring& v, const std::wstring& m, ExpressionList* e) {
      MethodCall* tmp = new MethodCall(file_name, line_num, line_pos, mid_line_num, mid_line_pos, end_line_num, end_line_pos, v, m, e);
      calls.push_back(tmp);
      return tmp;
    }

    MethodCall* MakeMethodCall(const std::wstring& file_name, const int line_num, const int line_pos,
                               const int mid_line_num, const int mid_line_pos,
                               const int end_line_num, const int end_line_pos,
                               Variable* v, const std::wstring& m, ExpressionList* e) {
      MethodCall* tmp = new MethodCall(file_name, line_num, line_pos, mid_line_num, mid_line_pos, end_line_num, end_line_pos, v, m, e);
      calls.push_back(tmp);
      return tmp;
    }

    MethodCall* MakeMethodCall(const std::wstring& file_name, const int line_num, const int line_pos,
                               const int end_line_num, const int end_line_pos,
                               const std::wstring& v, const std::wstring& m) {
      MethodCall* tmp = new MethodCall(file_name, line_num, line_pos, end_line_num, end_line_pos, v, m);
      calls.push_back(tmp);
      return tmp;
    }

    MethodCall* MakeMethodCall(const std::wstring& file_name, const int line_num, const int line_pos,
                               const int end_line_num, const int end_line_pos, Variable* v) {
      MethodCall* tmp = new MethodCall(file_name, line_num, line_pos, end_line_num, end_line_pos, v);
      calls.push_back(tmp);
      return tmp;
    }

    If* MakeIf(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos,
               Expression* expression, StatementList* if_statements, If* next = nullptr) {
      If* tmp = new If(file_name, line_num, line_pos, end_line_num, end_line_pos, expression, if_statements, next);
      statements.push_back(tmp);
      return tmp;
    }

    Break* MakeBreakContinue(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos, StatementType type) {
      Break* tmp = new Break(file_name, line_num, line_pos, end_line_num, end_line_pos, type);
      statements.push_back(tmp);
      return tmp;
    }

    DoWhile* MakeDoWhile(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos,
                         Expression* expression, StatementList* stmts) {
      DoWhile* tmp = new DoWhile(file_name, line_num, line_pos, end_line_num, end_line_pos, expression, stmts);
      statements.push_back(tmp);
      return tmp;
    }

    While* MakeWhile(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos,
                     Expression* expression, StatementList* stmts) {
      While* tmp = new While(file_name, line_num, line_pos, end_line_num, end_line_pos, expression, stmts);
      statements.push_back(tmp);
      return tmp;
    }

    For* MakeFor(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos,
                 StatementList* pre_stmts, Expression* cond_expr, StatementList* update_stmts, StatementList* stmts) {
      For* tmp = new For(file_name, line_num, line_pos, end_line_num, end_line_pos, pre_stmts, cond_expr, update_stmts, stmts);
      statements.push_back(tmp);
      return tmp;
    }

    For* MakeFor(const std::wstring& file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos,
                 StatementList* pre_stmts, Expression* cond_expr, StatementList* update_stmts, Assignment* bind_assignment, StatementList* stmts) {
      For* tmp = new For(file_name, line_num, line_pos, end_line_num, end_line_pos, pre_stmts, cond_expr, update_stmts, bind_assignment, stmts);
      statements.push_back(tmp);
      return tmp;
    }

    Try* MakeTry(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos,
                 StatementList* body, const std::vector<TryHandler*> &handlers, StatementList* finally_stmts, SymbolEntry* error_entry, SymbolEntry* raise_entry) {
      Try* tmp = new Try(file_name, line_num, line_pos, end_line_num, end_line_pos, body, handlers, finally_stmts, error_entry, raise_entry);
      statements.push_back(tmp);
      return tmp;
    }

    Using* MakeUsing(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos,
                     Statement* resource, StatementList* body, StatementList* close, SymbolEntry* raise_entry) {
      Using* tmp = new Using(file_name, line_num, line_pos, end_line_num, end_line_pos, resource, body, close, raise_entry);
      statements.push_back(tmp);
      return tmp;
    }

    CriticalSection* MakeCriticalSection(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos, Variable* var, StatementList* stmts) {
      CriticalSection* tmp = new CriticalSection(file_name, line_num, line_pos, end_line_num, end_line_pos, var, stmts);
      statements.push_back(tmp);
      return tmp;
    }

    Select* MakeSelect(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos, Assignment* eval_assignment,
                       std::map<ExpressionList*, StatementList*> &statement_map, std::vector<StatementList*> &statement_lists, StatementList* other) {
      Select* tmp = new Select(file_name, line_num, line_pos, end_line_num, end_line_pos, eval_assignment,
                               statement_map, statement_lists, other);
      statements.push_back(tmp);
      return tmp;
    }

    Return* MakeReturn(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos, Expression* expression) {
      Return* tmp = new Return(file_name, line_num, line_pos, end_line_num, end_line_pos, expression);
      statements.push_back(tmp);
      return tmp;
    }

    Leaving* MakeLeaving(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos, StatementList* stmts) {
      Leaving* tmp = new Leaving(file_name, line_num, line_pos, end_line_num, end_line_pos, stmts);
      statements.push_back(tmp);
      return tmp;
    }

    Assignment* MakeAssignment(const std::wstring &file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos,
                               Assignment* child, Variable* variable, Expression* expression) {
      Assignment* tmp = new Assignment(file_name, line_num, line_pos, end_line_num, end_line_pos, child, variable, expression);
      statements.push_back(tmp);
      return tmp;
    }

    Assignment* MakeAssignment(const std::wstring &file_name, const int line_num, const int line_pos,
                               const int end_line_num, const int end_line_pos, Variable* variable, Expression* expression) {
      Assignment* tmp = new Assignment(file_name, line_num, line_pos, end_line_num, end_line_pos, variable, expression);
      statements.push_back(tmp);
      return tmp;
    }

    OperationAssignment* MakeOperationAssignment(const std::wstring &file_name, const int line_num, const int line_pos,
                                                 const int end_line_num, const int end_line_pos, Variable* variable,
                                                 Expression* expression, StatementType stmt_type) {
      OperationAssignment* tmp = new OperationAssignment(file_name, line_num, line_pos, end_line_num, end_line_pos, variable, expression, stmt_type);
      statements.push_back(tmp);
      return tmp;
    }

    SymbolEntry* MakeSymbolEntry(const std::wstring& file_name, const int line_num, const int line_pos,
                                 const std::wstring& n, Type* t, bool s, bool c, bool e = false) {
      SymbolEntry* tmp = new SymbolEntry(file_name, line_num, line_pos, n, t, s, c, e);
      entries.push_back(tmp);
      return tmp;
    }

    SymbolEntry* MakeSymbolEntry(const std::wstring &n, Type* t, bool s, bool c, bool e = false) {
      SymbolEntry* tmp = new SymbolEntry(t ? t->GetFileName() : L"", t ? t->GetLineNumber() : -1, t ? t->GetLinePosition() : -1, n, t, s, c, e);
      entries.push_back(tmp);
      return tmp;
    }
  };

  /****************************
   * ParsedBundle class
   ****************************/
  class ParsedBundle : public ParseNode {
    std::wstring name;
    int line_num;
    int line_pos;
    int end_line_num;
    int end_line_pos;

    SymbolTableManager* symbol_table;

    std::unordered_map<std::wstring, Alias*> aliases;
    std::vector<Alias*> aliases_list;

    std::unordered_map<std::wstring, Enum*> enums;
    std::vector<Enum*> enum_list;

    std::unordered_map<std::wstring, Class*> classes;
    std::vector<Class*> class_list;

  public:
    ParsedBundle(const std::wstring& f, const int l, const int p, std::wstring &n, SymbolTableManager *t) : ParseNode(f, l, p) {
      name = n;
      symbol_table = t;
      line_num = l;
      line_pos = p;
      // until the parser records the closing brace
      end_line_num = l;
      end_line_pos = p;
    }

    ~ParsedBundle() {
      delete symbol_table;
      symbol_table = nullptr;
    }

    inline int GetEndLineNumber() {
      return end_line_num;
    }

    inline int GetEndLinePosition() {
      return end_line_pos;
    }

    void SetEndLineNumber(int el) {
      end_line_num = el;
    }

    void SetEndLinePosition(int ep) {
      end_line_pos = ep;
    }

    const std::wstring GetName() const {
      return name;
    }

    void AddEnum(Enum* e) {
      enums.insert(std::pair<std::wstring, Enum*>(e->GetName(), e));
      enum_list.push_back(e);
    }

    Enum* GetEnum(const std::wstring &e) {
      std::unordered_map<std::wstring, Enum*>::iterator result = enums.find(e);
      if(result != enums.end()) {
        return result->second;
      }

      return nullptr;
    }

    void AddLambdas(Alias* a) {
      aliases.insert(std::pair<std::wstring, Alias*>(a->GetName(), a));
      aliases_list.push_back(a);
    }

    Alias* GetAlias(const std::wstring& a) {
      std::unordered_map<std::wstring, Alias*>::iterator result = aliases.find(a);
      if(result != aliases.end()) {
        return result->second;
      }

      return nullptr;
    }

    void AddClass(Class* cls) {
      classes.insert(std::pair<std::wstring, Class*>(cls->GetName(), cls));
      class_list.push_back(cls);
    }

    Class* GetClass(const std::wstring &n) {
      std::unordered_map<std::wstring, Class*>::iterator result = classes.find(n);
      if(result != classes.end()) {
        return result->second;
      }

      return nullptr;
    }

    const std::vector<Alias*> GetAliases() {
      return aliases_list;
    }

    const std::vector<Enum*> GetEnums() {
      return enum_list;
    }

    const std::vector<Class*> GetClasses() {
      return class_list;
    }

    SymbolTableManager* GetSymbolTableManager() {
      return symbol_table;
    }
  };

  // Static-array literal pool comparators: strict-weak ordering by length,
  // then element CONTENTS, so identical literals dedup to one pool entry and
  // distinct literals never collide. (Comparing the heap pointer instead of
  // contents defeated dedup, and the old bool comparator used '==', which
  // made std::map treat ANY two distinct bool literals as equivalent — every
  // bool array literal after the first silently reused the first one's data.)
  struct int_string_comp {
    bool operator() (IntStringHolder* lhs, IntStringHolder* rhs) const {
      if(lhs->length != rhs->length) {
        return lhs->length < rhs->length;
      }
      return memcmp(lhs->value, rhs->value, lhs->length * sizeof(INT64_VALUE)) < 0;
    }
  };

  struct byte_string_comp {
    bool operator() (ByteStringHolder* lhs, ByteStringHolder* rhs) const {
      if(lhs->length != rhs->length) {
        return lhs->length < rhs->length;
      }
      return memcmp(lhs->value, rhs->value, lhs->length * sizeof(char)) < 0;
    }
  };

  struct float_string_comp {
    bool operator() (FloatStringHolder* lhs, FloatStringHolder* rhs) const {
      if(lhs->length != rhs->length) {
        return lhs->length < rhs->length;
      }
      return memcmp(lhs->value, rhs->value, lhs->length * sizeof(FLOAT_VALUE)) < 0;
    }
  };

  struct bool_string_comp {
    bool operator() (BoolStringHolder* lhs, BoolStringHolder* rhs) const {
      if(lhs->length != rhs->length) {
        return lhs->length < rhs->length;
      }
      return memcmp(lhs->value, rhs->value, lhs->length * sizeof(bool)) < 0;
    }
  };

  /****************************
   * ParsedProgram class
   ****************************/
  class ParsedProgram {
    // see SetElementwiseStringLiterals
    std::set<std::wstring> elementwise_literal_methods;
    bool elementwise_literals_all = false;

    std::map<IntStringHolder*, int, int_string_comp> int_string_ids;
    std::vector<IntStringHolder*> int_strings;

    std::map<FloatStringHolder*, int, float_string_comp> float_string_ids;
    std::vector<FloatStringHolder*> float_strings;

    std::map<BoolStringHolder*, int, bool_string_comp> bool_string_ids;
    std::vector<BoolStringHolder*> bool_strings;

    std::map<ByteStringHolder*, int, byte_string_comp> byte_string_ids;
    std::vector<ByteStringHolder*> byte_strings;

    std::map<std::wstring, int> char_string_ids;
    std::vector<std::wstring> char_strings;

    std::map<std::wstring, std::vector<std::wstring>> lib_use_mapping;
    std::vector<std::wstring> lib_use_names;
    std::vector<std::wstring> tiered_use_names;

    std::map<std::wstring, std::vector<Type*>> lib_static_mapping;

    std::vector<ParsedBundle*> bundles;
    std::vector<std::wstring> bundle_names;
    Class* start_class;
    Method* start_method;
    Linker* linker; // deleted elsewhere

    // Owned. This program's AST nodes and types, replacing the process-wide
    // TreeFactory/TypeFactory singletons (issue #659).
    TreeFactory* tree_factory;
    TypeFactory* type_factory;
#ifdef _DIAG_LIB
    std::vector<Diagnostic> error_diagnostics;
    std::vector<Diagnostic> warning_diagnostics;
#endif

    // the argument shapes calls with named arguments use, by method name (#1244)
    std::map<std::wstring, std::set<std::vector<std::wstring> > > named_call_shapes;

  public:
    void AddNamedCallShape(const std::wstring &method_name, const std::vector<std::wstring> &shape) {
      named_call_shapes[method_name].insert(shape);
    }

    const std::set<std::vector<std::wstring> > GetNamedCallShapes(const std::wstring &method_name) {
      std::map<std::wstring, std::set<std::vector<std::wstring> > >::iterator result = named_call_shapes.find(method_name);
      if(result != named_call_shapes.end()) {
        return result->second;
      }
      return std::set<std::vector<std::wstring> >();
    }

    ParsedProgram() {
      linker = nullptr;
      start_class = nullptr;
      start_method = nullptr;
      // This program's own AST and type storage. Previously both were process-wide
      // singletons, so releasing one program destroyed every other program's nodes
      // and no two threads could parse or analyze at the same time (issue #659).
      tree_factory = new TreeFactory;
      type_factory = new TypeFactory;
    }

    ~ParsedProgram() {
      // clean up
      while(!bundles.empty()) {
        ParsedBundle* tmp = bundles.back();
        bundles.pop_back();
        // delete
        delete tmp;
        tmp = nullptr;
      }

      // Release this program's nodes and types, and nobody else's. Order matters:
      // the bundles above are torn down first, exactly as when this cleared the
      // shared factories.
      delete tree_factory;
      tree_factory = nullptr;

      delete type_factory;
      type_factory = nullptr;
    }

    // This program's factories. Bind them with ScopedProgramFactories around any
    // work that builds or extends its AST.
    TreeFactory* GetTreeFactory() {
      return tree_factory;
    }

    TypeFactory* GetTypeFactory() {
      return type_factory;
    }

#ifdef _DIAG_LIB
    const std::vector<Diagnostic> GetErrorDiagnostics() {
      return error_diagnostics;
    }

    void SetErrorDiagnostics(const std::vector<Diagnostic>& diagnostics) {
      error_diagnostics = diagnostics;
    }

    const std::vector<Diagnostic> GetWarningDiagnostics() {
      return warning_diagnostics;
    }

    void SetWarningDiagnostics(const std::vector<Diagnostic>& diagnostics) {
      warning_diagnostics = diagnostics;
    }

    bool FindMethodOrClass(const std::wstring uri, const int line_num, Class* &found_klass, Method* &found_method, SymbolTable*& table);

#endif

    std::wstring GetFileName() const {
      if(lib_use_mapping.size() > 0) {
        return lib_use_mapping.begin()->first;
      }

      return L"unknown";
    }

    void AddUses(std::vector<std::wstring> &u, std::vector<Type*> &s, const std::wstring &f) {
      for(size_t i = 0; i < u.size(); ++i) {
        std::vector<std::wstring>::iterator found = find(lib_use_names.begin(), lib_use_names.end(), u[i]);
        if(found == lib_use_names.end()) {
          lib_use_names.push_back(u[i]);
        }
      }

      lib_use_mapping[f] = u;
      lib_static_mapping[f] = s;
    }

    bool HasBundleName(const std::wstring &name) {
      if(name.back() != L'#') {
        std::vector<std::wstring>::iterator found = find(bundle_names.begin(), bundle_names.end(), name);
        return found != bundle_names.end();
      }

      return true;
    }

    const std::vector<std::wstring>& GetLibUses();

    const std::vector<std::wstring>& GetLibUses(const std::wstring &f) {
      return lib_use_mapping[f];
    }

    const std::vector<Type*> GetStaticUses(const std::wstring& f) {
      return lib_static_mapping[f];
    }

    void AddBundle(ParsedBundle* b) {
      bundle_names.push_back(b->GetName());
      bundles.push_back(b);
    }

    ParsedBundle* GetBundle(const std::wstring n) {
      for(size_t i = 0; i < bundles.size(); ++i) {
        ParsedBundle* bundle = bundles[i];
        if(bundle->GetName() == n) {
          return bundle;
        }
      }

      return nullptr;
    }

    const std::vector<ParsedBundle*> GetBundles() {
      return bundles;
    }

    void AddIntString(std::vector<Expression*> &int_elements, int id) {
      INT64_VALUE* int_array = new INT64_VALUE[int_elements.size()];
      for(size_t i = 0; i < int_elements.size(); ++i) {
        int_array[i] = static_cast<IntegerLiteral*>(int_elements[i])->GetValue();
      }

      IntStringHolder* holder = new IntStringHolder;
      holder->value = int_array;
      holder->length = (int)int_elements.size();

      int_string_ids.insert(std::pair<IntStringHolder*, int>(holder, id));
      int_strings.push_back(holder);
    }

    int GetIntStringId(std::vector<Expression*> &int_elements) {
      INT64_VALUE* int_array = new INT64_VALUE[int_elements.size()];
      for(size_t i = 0; i < int_elements.size(); ++i) {
        int_array[i] = static_cast<IntegerLiteral*>(int_elements[i])->GetValue();
      }

      IntStringHolder* holder = new IntStringHolder;
      holder->value = int_array;
      holder->length = (int)int_elements.size();

      std::map<IntStringHolder*, int, int_string_comp>::iterator result = int_string_ids.find(holder);
      if(result != int_string_ids.end()) {
        delete[] holder->value;
        holder->value = nullptr;
        delete holder;
        holder = nullptr;

        return result->second;
      }

      delete[] holder->value;
      holder->value = nullptr;
      delete holder;
      holder = nullptr;

      return -1;
    }

    std::vector<IntStringHolder*> GetIntStrings() {
      return int_strings;
    }

    void AddFloatString(std::vector<Expression*> &float_elements, int id) {
      FLOAT_VALUE* float_array = new FLOAT_VALUE[float_elements.size()];
      for(size_t i = 0; i < float_elements.size(); ++i) {
        float_array[i] = static_cast<FloatLiteral*>(float_elements[i])->GetValue();
      }

      FloatStringHolder* holder = new FloatStringHolder;
      holder->value = float_array;
      holder->length = (int)float_elements.size();

      float_string_ids.insert(std::pair<FloatStringHolder*, int>(holder, id));
      float_strings.push_back(holder);
    }

    void AddBoolString(std::vector<Expression*>& bool_elements, int id) {
      bool* bool_array = new bool[bool_elements.size()];
      for(size_t i = 0; i < bool_elements.size(); ++i) {
        bool_array[i] = static_cast<BooleanLiteral*>(bool_elements[i])->GetValue();
      }

      BoolStringHolder* holder = new BoolStringHolder;
      holder->value = bool_array;
      holder->length = (int)bool_elements.size();

      bool_string_ids.insert(std::pair<BoolStringHolder*, int>(holder, id));
      bool_strings.push_back(holder);
    }

    int GetBoolStringId(std::vector<Expression*>& Bool_elements) {
      bool* bool_array = new bool[Bool_elements.size()];
      for(size_t i = 0; i < Bool_elements.size(); ++i) {
        bool_array[i] = static_cast<BooleanLiteral*>(Bool_elements[i])->GetValue();
      }

      BoolStringHolder* holder = new BoolStringHolder;
      holder->value = bool_array;
      holder->length = (int)Bool_elements.size();

      std::map<BoolStringHolder*, int, bool_string_comp>::iterator result = bool_string_ids.find(holder);
      if(result != bool_string_ids.end()) {
        delete[] holder->value;
        holder->value = nullptr;
        delete holder;
        holder = nullptr;

        return result->second;
      }

      delete[] holder->value;
      holder->value = nullptr;
      delete holder;
      holder = nullptr;

      return -1;
    }

    std::vector<BoolStringHolder*> GetBoolStrings() {
      return bool_strings;
    }










    void AddByteString(std::vector<Expression*>& byte_elements, int id) {
      char* byte_array = new char[byte_elements.size()];
      for(size_t i = 0; i < byte_elements.size(); ++i) {
        byte_array[i] = (char)static_cast<IntegerLiteral*>(byte_elements[i])->GetValue();
      }

      ByteStringHolder* holder = new ByteStringHolder;
      holder->value = byte_array;
      holder->length = (int)byte_elements.size();

      byte_string_ids.insert(std::pair<ByteStringHolder*, int>(holder, id));
      byte_strings.push_back(holder);
    }

    int GetByteStringId(std::vector<Expression*>& byte_elements) {
      char* byte_array = new char[byte_elements.size()];
      for(size_t i = 0; i < byte_elements.size(); ++i) {
        byte_array[i] = (char)static_cast<IntegerLiteral*>(byte_elements[i])->GetValue();
      }

      ByteStringHolder* holder = new ByteStringHolder;
      holder->value = byte_array;
      holder->length = (int)byte_elements.size();

      std::map<ByteStringHolder*, int, byte_string_comp>::iterator result = byte_string_ids.find(holder);
      if(result != byte_string_ids.end()) {
        delete[] holder->value;
        holder->value = nullptr;
        delete holder;
        holder = nullptr;

        return result->second;
      }

      delete[] holder->value;
      holder->value = nullptr;
      delete holder;
      holder = nullptr;

      return -1;
    }

    std::vector<ByteStringHolder*> GetByteStrings() {
      return byte_strings;
    }










    int GetFloatStringId(std::vector<Expression*> &float_elements) {
      FLOAT_VALUE* float_array = new FLOAT_VALUE[float_elements.size()];
      for(size_t i = 0; i < float_elements.size(); ++i) {
        float_array[i] = static_cast<FloatLiteral*>(float_elements[i])->GetValue();
      }

      FloatStringHolder* holder = new FloatStringHolder;
      holder->value = float_array;
      holder->length = (int)float_elements.size();

      std::map<FloatStringHolder*, int, float_string_comp>::iterator result = float_string_ids.find(holder);
      if(result != float_string_ids.end()) {
        delete[] holder->value;
        holder->value = nullptr;
        delete holder;
        holder = nullptr;

        return result->second;
      }

      delete[] holder->value;
      holder->value = nullptr;
      delete holder;
      holder = nullptr;

      return -1;
    }

    std::vector<FloatStringHolder*> GetFloatStrings() {
      return float_strings;
    }

    void AddCharString(const std::wstring &s, int id) {
      char_string_ids.insert(std::pair<std::wstring, int>(s, id));
      char_strings.push_back(s);
    }

    int GetCharStringId(const std::wstring &s) {
      std::map<std::wstring, int>::iterator result = char_string_ids.find(s);
      if(result != char_string_ids.end()) {
        return result->second;
      }

      return -1;
    }

    std::vector<std::wstring> GetCharStrings() {
      return char_strings;
    }

    Class* GetClass(const std::wstring &n) {
      for(size_t i = 0; i < bundles.size(); ++i) {
        Class* klass = bundles[i]->GetClass(n);
        if(klass) {
          return klass;
        }
      }

      return nullptr;
    }

    Enum* GetEnum(const std::wstring &n) {
      for(size_t i = 0; i < bundles.size(); ++i) {
        Enum* e = bundles[i]->GetEnum(n);
        if(e) {
          return e;
        }
      }

      return nullptr;
    }

    Alias* GetAlias(const std::wstring& n) {
      for(size_t i = 0; i < bundles.size(); ++i) {
        Alias* a = bundles[i]->GetAlias(n);
        if(a) {
          return a;
        }
      }

      return nullptr;
    }

    void SetLinker(Linker* l) {
      linker = l;
    }

    Linker* GetLinker() {
      return linker;
    }

    // A short String literal is copied from the operand stack (STRING_LITERAL_STACK_MAX,
    // context.h), which costs a word for each element on top of what already waits
    // there. Where that takes a method past the loader's limit the compilation is
    // made again with the literals of those methods (named by their encoded names),
    // or of every method, built an element at a time instead: see
    // backend::StackDepth::Retry (stack_depth.h), the only caller.
    void SetElementwiseStringLiterals(const std::set<std::wstring>& methods, bool all) {
      elementwise_literal_methods = methods;
      elementwise_literals_all = all;
    }

    bool ElementwiseStringLiterals(const std::wstring& method) const {
      return elementwise_literals_all || elementwise_literal_methods.find(method) != elementwise_literal_methods.end();
    }

    // this is such a second or third attempt (its warnings were shown by the first)
    bool IsStringLiteralRetry() const {
      return elementwise_literals_all || !elementwise_literal_methods.empty();
    }

    void SetStart(Class* c, Method* m) {
      start_class = c;
      start_method = m;
    }

    Class* GetStartClass() {
      return start_class;
    }

    Method* GetStartMethod() {
      return start_method;
    }
  };

  /****************************
   * ScopedProgramFactories class
   ****************************/

  // Binds a program's TreeFactory and TypeFactory for the calling thread and
  // restores the previous bindings on the way out, so that every node and type
  // allocated in between belongs to that program.
  //
  // Wrap anything that builds or extends a program's AST -- parsing it, analyzing
  // it, answering a diagnostics query against it. Without a binding, allocations
  // land in a per-thread fallback factory that nothing ever frees.
  //
  // Restoring rather than clearing is what makes nesting safe: string
  // interpolation parses an expression with a second Parser part-way through
  // parsing the outer program, and that expression has to end up owned by the
  // outer program, which is exactly what happens when the inner scope leaves the
  // outer binding in place (issue #659).
  class ScopedProgramFactories {
    TreeFactory* previous_tree;
    TypeFactory* previous_type;

  public:
    ScopedProgramFactories(ParsedProgram* program) {
      previous_tree = TreeFactory::Bind(program ? program->GetTreeFactory() : nullptr);
      previous_type = TypeFactory::Bind(program ? program->GetTypeFactory() : nullptr);
    }

    ~ScopedProgramFactories() {
      TreeFactory::Bind(previous_tree);
      TypeFactory::Bind(previous_type);
    }

    ScopedProgramFactories(const ScopedProgramFactories&) = delete;
    ScopedProgramFactories& operator=(const ScopedProgramFactories&) = delete;
  };

  /****************************
   * The type a sub-expression actually pushes on the stack.
   *
   * A trailing cast or method-call chain changes it: `(12.0 + x)->As(Int)` pushes
   * an Int though the addition's own eval type is Float, and
   * `s->ToUpper()->Size()` pushes an Int though the first link returns a String.
   * Anything that selects an opcode or an overload from an operand's type has to
   * ask for the END of the chain, not the head.
   *
   * Getting this wrong is not a wrong answer, it is a crash: a comparison picked a
   * FLOAT opcode for integer operands (bit-compared ints, handed XMM operands to
   * the JIT), string interpolation (#1107) and '+' concatenation picked
   * String:Append's OBJECT overload for an Int and dereferenced the integer as a
   * pointer.
   *
   * Reads eval types only; it never re-analyzes (analysis has side effects, #752).
   ****************************/
  /****************************
   * True when the single argument of `T->New[x]` is an ARRAY to copy rather
   * than a size: a whole array variable, or a static array literal.
   *
   * An indexed variable is a scalar. `Int->New[counts[c]]` allocates counts[c]
   * elements; it is not a copy of counts. A variable's eval type keeps the
   * array's dimension even when indexed, so testing the dimension alone took
   * that form for the copy constructor, and $Int:Copy then treated the element
   * VALUE as an array pointer: an access violation reading (count + 0x10).
   ****************************/
  inline bool IsArrayCopySource(Expression* e)
  {
    if(!e || !e->GetEvalType() || !e->GetEvalType()->GetDimension()) {
      return false;
    }

    if(e->GetExpressionType() == STAT_ARY_EXPR) {
      return true;
    }

    return e->GetExpressionType() == VAR_EXPR && !static_cast<Variable*>(e)->GetIndices();
  }

  inline Type* EffectiveStackType(Expression* e)
  {
    Type* type = e->GetEvalType();

    MethodCall* mc = e->GetMethodCall();
    if(mc) {
      while(mc->GetMethodCall()) {
        mc = mc->GetMethodCall();
      }
      if(mc->GetTypeOf()) {
        type = TypeFactory::Instance()->MakeType(BOOLEAN_TYPE);
      }
      else if(mc->GetCastType()) {
        type = mc->GetCastType();
      }
      else if(mc->GetEvalType()) {
        type = mc->GetEvalType();
      }
    }
    else if(e->GetCastType()) {
      type = e->GetCastType();
    }

    return type;
  }
}
