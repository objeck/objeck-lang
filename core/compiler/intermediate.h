/***************************************************************************
 * Translates a parse tree into an intermediate format.  This format is
 * used for optimizations and target output.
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

#include "tree.h"
#include "emit.h"
#include <set>
#include <map>

using namespace frontend;
using namespace backend;

class IntermediateEmitter;

/****************************
 * Translates a parse tree
 * into intermediate code. Also
 * identifies basic blocks
 * for optimization.
 ****************************/
class IntermediateEmitter {
  ParsedProgram* parsed_program;
  ParsedBundle* parsed_bundle;
  IntermediateBlock* imm_block;
  IntermediateProgram* imm_program;
  IntermediateClass* imm_klass;
  IntermediateMethod* imm_method;
  Class* current_class;
  Method* current_method;
  SymbolTable* current_table;
  Statement* current_statement;
  int conditional_label;
  int unconditional_label;
  bool is_lib;
  bool is_debug;
  friend class SelectArrayTree;
  bool is_new_inst;
  // NOTE: used to determine if two instantiated
  // objects instances need to be swapped as
  // method parameters
  int new_char_str_count;
  int cur_line_num;
  LibraryClass*  string_cls;
  long string_cls_id;
  std::stack<std::pair<int, int> > break_labels;
  // critical() sections open at this point of the method, innermost last, and
  // how many were open when each enclosing loop began (#1117)
  // the critical sections and try blocks a jump out of the current point
  // leaves, innermost last (#1117, #1247)
  std::vector<Statement*> active_criticals;
  std::stack<size_t> break_critical_depth;
  void EmitCriticalUnlocks(size_t keep_depth, Statement* statement);
  bool is_str_array;
  // A postfix update ('i++') waiting for the end of its statement: either one
  // update, or the updates of an operand that only one path evaluates (an arm of
  // '?:', the default of '??', ..), which run only if 'flag_id', a hidden local
  // set on that path, says the operand was evaluated (DeferConditionalOperand).
  //
  // The element of an indexed target that is read and written, evaluated once
  // (BeginIndexCapture): 'temps' are hidden Int locals that hold the subscripts
  // of its last '[..]', and 'array_temp' a hidden array local that holds the
  // array they index -- the row, for a jagged element -- or -1 when the array
  // is the variable itself, read again.
  struct IndexCapture {
    std::vector<long> temps;
    long array_temp = -1;
    bool keeps_array = false;
    bool is_resolved = false;
  };
  struct PostUpdate {
    OperationAssignment* update = nullptr;
    long flag_id = -1;
    std::vector<PostUpdate> guarded;
    // the element 'update' changes is the one that was read (EmitVariable)
    bool has_index_capture = false;
    IndexCapture index_capture;
  };
  typedef std::queue<PostUpdate> PostUpdateQueue;
  PostUpdateQueue post_statements;
  // set while a statement's condition is emitted (EmitConditionBranch): EmitBranch then
  // emits the queued updates before each conditional jump
  bool branch_emits_post_statements = false;
  void EmitPostStatements();
  void EmitPostUpdate(PostUpdate &post_update);
  void EmitConditionBranch(Expression* expression, long target_label, bool jump_if_true);
  // "at the end of the operand": where DeferConditionalOperand sets the flag by default
  static const size_t END_OF_OPERAND = (size_t)-1;
  void BeginConditionalOperand(PostUpdateQueue &outer_post_statements);
  void DeferConditionalOperand(PostUpdateQueue &outer_post_statements, size_t split_mark, size_t evaluated_mark = END_OF_OPERAND);
  void DeferPostStatements(PostUpdateQueue &outer_post_statements, size_t split_mark, size_t evaluated_mark);
  // Locals the emitter adds to the method it is emitting, after the declared
  // ones: the flags of deferred postfix updates (reused once their updates are
  // emitted) and typed temporaries
  int next_local_id = 0;
  int hidden_local_count = 0;
  std::vector<long> free_post_flags;
  // flags whose updates were emitted while a conditional operand was open: not
  // reused until the outermost one closes (ReleasePostFlag)
  std::vector<long> held_post_flags;
  int open_conditional_operands = 0;
  void ReleasePostFlag(long flag_id);
  // indexed targets whose subscripts are being evaluated once, and the locals
  // that are free to hold the subscripts of the next one
  std::map<Variable*, IndexCapture> index_captures;
  std::vector<long> free_index_temps;
  bool IsRepeatableIndex(Expression* expression);
  bool BeginIndexCapture(Variable* variable, bool is_deferred);
  void EndIndexCapture(Variable* variable);
  // An array temporary is declared as the kind of array it holds, so one is used
  // again only for an array of the same kind and class
  typedef std::pair<instructions::ParamType, std::wstring> ArrayTempType;
  std::map<ArrayTempType, std::vector<long> > free_array_temps;
  std::map<long, ArrayTempType> array_temp_types;
  // The temporaries the method's interpolations test an object for Nil with, by the class
  // each is declared of. An interpolation holds one only between storing a value and
  // loading it back, and a nested one finishes inside the outer value's expression, so one
  // for a class is enough; one per interpolation ran a long method out of local space.
  std::map<std::wstring, long> nil_temps;
  long NewArrayTemp(Type* type, bool is_element);
  void FreeArrayTemp(long temp);
  void EmitArrayVariable(Variable* variable, MemoryContext mem_context);
  void ResolveCapturedTarget(Variable* variable, MemoryContext mem_context);
  void EmitCapturedElement(Variable* variable, MemoryContext mem_context, bool is_load);
  instructions::InstructionType ElementInstruction(frontend::Type* type, bool is_load);
  long NewHiddenLocal(instructions::ParamType kind, const std::wstring &label, const std::wstring &type_name = L"");
  // the value of a '?->' chain (EmitTryIntrinsic)
  enum { GUARDED_REFERENCE, GUARDED_VALUE, GUARDED_FLOAT };
  int GuardedResultKind(MethodCall* method_call);
  bool ChainTryResultIsFloat(MethodCall* method_call);
  bool IsEnumType(Type* type);
  long guarded_float_temp = -1;
  long GuardedFloatTemp();

  // emit operations
  void EmitStrings();
  void EmitLibraries(Linker* linker);
  void EmitBundles();
  IntermediateEnum* EmitEnum(Enum* eenum);
  IntermediateClass* EmitClass(Class* klass);
  bool IsModelGlue(Method* method);
  IntermediateMethod* EmitMethod(Method* method);
  void EmitLambda(Lambda* lambda);
  void EmitStatement(Statement* statement);
  void EmitIf(If* if_stmt);
  void EmitIf(If* if_stmt, int next_label, int end_label);
  void EmitDoWhile(DoWhile* do_while_stmt);
  void EmitWhile(While* while_stmt);
  void EmitSelect(Select* select_stmt);
  bool IsIntegerSelect(Select* select_stmt);
  bool IsDenseInt(Select* select_stmt);
  void EmitSelectJumpTable(Select* select_stmt);
  void EmitFor(For* for_stmt);
  void EmitCriticalSection(CriticalSection* critical_stmt);
  void EmitTry(Try* try_stmt);
  void EmitUsing(Using* using_stmt);
  void EmitIndices(ExpressionList* indices);
  void EmitExpressions(ExpressionList* parameters);
  void EmitExpression(Expression* expression);
  void EmitStaticArray(StaticArray* array);
  void EmitStringConcat(StringConcat* str_concat);
  void EmitConcatToString(SymbolEntry* concat_entry, Method* inst_mthd, LibraryMethod* inst_lib_mthd);
  void EmitInterpolatedObject(CharacterString* char_str, bool is_string, Method* inst_mthd, LibraryMethod* inst_lib_mthd);
  void EmitAppendObject(SymbolEntry* concat_entry, bool is_string, Method* inst_mthd, LibraryMethod* inst_lib_mthd);
  void EmitCharacterString(CharacterString* char_str);
  void EmitCharacterStringSegment(CharacterStringSegment* segment, CharacterString* char_str);
  void EmitAppendCharacterStringSegment(CharacterStringSegment* segment, CharacterString* char_str);
  void EmitConditional(Cond* conditional);
  void EmitSequence(SequenceExpression* sequence);
  bool IsFloatConditional(Cond* conditional);
  // What the and/or temporary holds, for the inliner (ClassifyAndOrTemp)
  static const int AND_OR_STORE_NIL = -2;
  int and_or_stores;
  int and_or_type;
  void EmitAndOrStore(Statement* statement, Expression* expression, instructions::InstructionType type, int kind);
  int ConditionalTempKind(Cond* conditional);
  int ReferenceTypeKind(Type* type);
  void ClassifyAndOrTemp();
  void EmitTryIntrinsic(MethodCall* method_call, Expression* expression, bool is_nested);
  void EmitOtherwiseIntrinsic(MethodCall* method_call, Expression* expression, bool value_resolved = false);
  void EmitAndOr(CalculatedExpression* expression);
  void EmitBranch(Expression* expression, long target_label, bool jump_if_true);
  void EmitCalculation(CalculatedExpression* expression);
  void EmitCast(Expression* expression);
  void EmitCastStep(Expression* expression, frontend::Type* base_type, frontend::Type* cast_type);
  void EmitTypeOf(Expression* expression);
  bool IsScalarByte(Type* type);
  void EmitByteNarrowing();
  bool IsByteNarrowed(Expression* expression);
  void EmitVariable(Variable* variable);
  void EmitAssignment(Assignment* assignment);
  void EmitStringConcat(OperationAssignment* assignment);
  void EmitDeclaration(Declaration* declaration);
  // True when a call's receiver is a primitive, meaning it resolves to a static
  // function on the hidden '$' class ($Int, $Float, ...) that takes the
  // receiver as its FIRST parameter.
  bool ReceiverIsFirstParameter(MethodCall* method_call);
  bool ReceiverIsTypeParameter(MethodCall* method_call);
  bool FunctionValueReturnsObject(MethodCall* method_call);
  void EmitCurriedCall(MethodCall* method_call);
  // Set while the deferred arguments of such a call are being emitted.
  bool emitting_deferred_params = false;
  void EmitMethodCallParameters(MethodCall* method_call);
  void EmitNamedArgumentTemps(MethodCall* method_call);
  void EmitCallArgument(MethodCall* method_call, const size_t i);
  void EmitArgumentsUnderReceiver(MethodCall* method_call, Expression* expression, bool under_receiver);
  void EmitMethodCallExpression(MethodCall* method_call, bool is_variable = false, bool is_closure = false);
  void EmitMethodCall(MethodCall* method_call, bool is_nested);
  void EmitCallIndices(MethodCall* method_call, size_t* subscript_mark = nullptr);
  void EmitMethodCallStatement(MethodCall* method_call);
  void EmitSimpleStatement(SimpleStatement* simple);
  void EmitSystemDirective(SystemStatement* statement);
  int CalculateEntrySpace(SymbolTable* table, int &index, IntermediateDeclarations* parameters, Class* owner, bool is_static);
  // how a variable, or a value a method returns, is declared (AddDeclaration)
  static const instructions::ParamType NO_DECLARATION = static_cast<instructions::ParamType>(0);
  int AddDeclaration(SymbolEntry* entry, Class* owner, IntermediateDeclarations* declarations);
  instructions::ParamType DeclaredKind(Type* type, Class* owner, std::wstring &type_name);
  std::vector<bool> VaryingParameters(const std::wstring &class_name);
  bool DeclaredClass(Type* type, Class* owner, std::wstring &class_name);
  bool DeclaredObject(Type* type, Class* owner, std::wstring &type_name, bool exact = false);
  std::wstring TypeTerm(const std::wstring &class_name, const std::vector<Type*> &arguments);
  std::wstring CastTypeTerm(Expression* expression, const std::wstring &class_name);
  std::wstring NewTypeTerm(MethodCall* method_call, const std::wstring &class_name);
  std::wstring TypeOfTerm(Type* type_of, const std::wstring &class_name);
  bool IsEnumArray(Type* type);
  std::wstring DeclaredFunction(Type* type, Class* owner);
  int CalculateEntrySpace(IntermediateDeclarations* parameters, bool is_static);
  int AddTypesSlot(Class* klass, int &index, IntermediateDeclarations* declarations, int &types_slot);
  // the index of the word the class being emitted holds its type arguments in, -1 for none
  int current_types_slot = -1;

  // emits class cast checks
  // whole_expression: the expression, call chain included, has already been emitted
  void EmitClassCast(Expression* expression, bool whole_expression = false);
  bool IsOwnClassCast(Expression* expression);
  bool CastsCallResult(MethodCall* method_call);
  bool CastsToScalar(MethodCall* method_call);

  Class* SearchProgramClasses(const std::wstring &klass_name);

  Enum* SearchProgramEnums(const std::wstring &eenum_name);

  std::wstring ToString(int v) {
    std::wostringstream str;
    str << v;
    return str.str();
  }

  std::wstring ToString(double d) {
    std::wostringstream str;
    str << d;
    return str.str();
  }

  // creates a new basic block
  void NewBlock() {
    // new basic block
    imm_block = new IntermediateBlock;
    if(current_method) {
      imm_method->AddBlock(imm_block);
    } else {
      imm_klass->AddBlock(imm_block);
    }
  }

  inline bool IntStringHolderEqual(IntStringHolder* lhs, IntStringHolder* rhs) {
    if(lhs->length != rhs->length) {
      return false;
    }

    for(int i = 0; i < lhs->length; ++i) {
      if(lhs->value[i] != rhs->value[i]) {
        return false;
      }
    }

    return true;
  }

  inline bool BoolStringHolderEqual(BoolStringHolder* lhs, BoolStringHolder* rhs) {
    if(lhs->length != rhs->length) {
      return false;
    }

    for(int i = 0; i < lhs->length; ++i) {
      if(lhs->value[i] != rhs->value[i]) {
        return false;
      }
    }

    return true;
  }

  inline bool ByteStringHolderEqual(ByteStringHolder* lhs, ByteStringHolder* rhs) {
    if(lhs->length != rhs->length) {
      return false;
    }

    for(int i = 0; i < lhs->length; ++i) {
      if(lhs->value[i] != rhs->value[i]) {
        return false;
      }
    }

    return true;
  }

  inline bool FloatStringHolderEqual(FloatStringHolder* lhs, FloatStringHolder* rhs) {
    if(lhs->length != rhs->length) {
      return false;
    }

    for(int i = 0; i < lhs->length; ++i) {
      if(lhs->value[i] != rhs->value[i]) {
        return false;
      }
    }

    return true;
  }

  void EmitOperatorVariable(Variable* variable, MemoryContext mem_context);

 public:
  IntermediateEmitter(ParsedProgram* p, bool l, bool d) {
    parsed_program = p;
    is_lib = l;
    is_debug = d;
    // note: negative numbers are used
    // for method inlining in VM
    imm_program = IntermediateProgram::Instance();
    // 1,073,741,824 conditional labels
    conditional_label = -1;
    // 1,073,741,824 unconditional labels
    unconditional_label = (2 << 29) - 1;
    is_new_inst = false;
    new_char_str_count = 0;
    and_or_stores = 0;
    and_or_type = AND_OR_STORE_NIL;
    cur_line_num = -1;
    string_cls = nullptr;
    string_cls_id = -1;
    is_str_array = false;
  }

  ~IntermediateEmitter() {
  }

  void Translate();

  IntermediateProgram* GetProgram() {
    return imm_program;
  }

  int GetUnconditionalLabel() {
    return unconditional_label;
  }
};

/****************************
 * Creates a binary search tree
 * for case statements.
 ****************************/
enum SelectOperation {
  CASE_LESS,
  CASE_EQUAL,
  CASE_LESS_OR_EQUAL
};

class SelectNode {
  int id;
  INT64_VALUE value;
  INT64_VALUE value2;
  SelectOperation operation;
  SelectNode* left;
  SelectNode* right;

public:
  SelectNode(int i, INT64_VALUE v) {
    id = i;
    value = v;
    operation = CASE_EQUAL;
    left = nullptr;
    right = nullptr;
  }

  SelectNode(int i, INT64_VALUE v, SelectNode* l, SelectNode* r) {
    id = i;
    operation = CASE_LESS;
    value = v;
    left = l;
    right = r;
  }

  SelectNode(int i, INT64_VALUE v, INT64_VALUE v2, SelectNode* l, SelectNode* r) {
    id = i;
    operation = CASE_LESS_OR_EQUAL;
    value = v;
    value2 = v2;
    left = l;
    right = r;
  }

  ~SelectNode() {
    if(left) {
      delete left;
      left = nullptr;
    }

    if(right) {
      delete right;
      right = nullptr;
    }
  }

  int GetId() {
    return id;
  }

  INT64_VALUE GetValue() {
    return value;
  }

  INT64_VALUE GetValue2() {
    return value2;
  }

  SelectOperation GetOperation() {
    return operation;
  }

  SelectNode* GetLeft() {
    return left;
  }

  SelectNode* GetRight() {
    return right;
  }
};

class SelectArrayTree {
  INT64_VALUE* values;
  SelectNode* root;
  IntermediateEmitter* emitter;
  std::map<INT64_VALUE, int> value_label_map;
  Select* select;
  int other_label;

  SelectNode* Divide(int start, int end);
  void Emit(SelectNode* node, int end_label);

public:
  SelectArrayTree(Select* s, IntermediateEmitter* e);

  ~SelectArrayTree() {
    delete[] values;
    values = nullptr;

    delete root;
    root = nullptr;
  }

  void Emit();
};
