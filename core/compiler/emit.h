/***************************************************************************
* Defines how the intermediate code is written to output files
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
* from this software without specific prior written permission.fd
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

#include "types.h"
#include "linker.h"
#include "tree.h"
#include "../shared/instrs.h"
#include "../shared/version.h"

using namespace instructions;

namespace backend {
  class IntermediateClass;

  std::wstring ReplaceSubstring(std::wstring s, const std::wstring &f, const std::wstring &r);

  /****************************
   * Intermediate class
   ****************************/
  class Intermediate {

  public:
    Intermediate() {
    }

    virtual ~Intermediate() {
    }

  protected:
    inline void WriteString(const std::wstring &in, OutputStream& out_stream) {
      out_stream.WriteString(in);
    }

    inline void WriteByte(uint8_t value, OutputStream& out_stream) {
      out_stream.WriteByte(value);
    }

    inline void WriteInt(int32_t value, OutputStream& out_stream) {
      out_stream.WriteInt(value);
    }

    inline void WriteInt64(int64_t value, OutputStream& out_stream) {
      out_stream.WriteInt64(value);
    }

    inline void WriteUnsigned(unsigned long value, OutputStream& out_stream) {
      out_stream.WriteUnsigned(static_cast<int>(value));
    }

    inline void WriteChar(wchar_t value, OutputStream& out_stream) {
      out_stream.WriteChar(value);
    }

    inline void WriteDouble(FLOAT_VALUE value, OutputStream& out_stream) {
      out_stream.WriteDouble(value);
    }
  };

  /****************************
  * IntermediateInstruction class
  ****************************/
  class IntermediateInstruction : public Intermediate {
    friend class IntermediateFactory;

    InstructionType type;
    long operand;
    long operand2;
    long operand3;
    FLOAT_VALUE operand4;
    std::wstring operand5;
    std::wstring operand6;
    INT64_VALUE operand7;
    long line_num;
    frontend::Statement* statement;
    frontend::Expression* expression;

    IntermediateInstruction(frontend::Statement* s, frontend::Expression* e, long l, InstructionType t) {
      line_num = l;
      statement = s;
      expression = e;
      type = t;
    }

#ifdef _WIN32
    IntermediateInstruction(frontend::Statement* s, frontend::Expression* e, long l, InstructionType t, long o1) {
      line_num = l;
      statement = s;
      expression = e;
      type = t;
      operand = o1;
    }
#endif

    IntermediateInstruction(frontend::Statement* s, frontend::Expression* e, long l, InstructionType t, INT64_VALUE o7) {
      line_num = l;
      statement = s;
      expression = e;
      type = t;
      operand7 = o7;
      operand = (long)o7;
    }

    IntermediateInstruction(frontend::Statement* s, frontend::Expression* e, long l, InstructionType t, long o1, long o2) {
      line_num = l;
      statement = s;
      expression = e;
      type = t;
      operand = o1;
      operand2 = o2;
    }

    IntermediateInstruction(frontend::Statement* s, frontend::Expression* e, long l, InstructionType t, long o1, long o2, long o3) {
      line_num = l;
      statement = s;
      expression = e;
      type = t;
      operand = o1;
      operand2 = o2;
      operand3 = o3;
    }

    IntermediateInstruction(frontend::Statement* s, frontend::Expression* e, long l, InstructionType t, FLOAT_VALUE o4) {
      line_num = l;
      statement = s;
      expression = e;
      type = t;
      operand4 = o4;
    }

    IntermediateInstruction(frontend::Statement* s, frontend::Expression* e, long l, InstructionType t, std::wstring o5) {
      line_num = l;
      statement = s;
      expression = e;
      type = t;
      operand5 = o5;
    }

    IntermediateInstruction(frontend::Statement* s, frontend::Expression* e, long l, InstructionType t, long o3, std::wstring o5, std::wstring o6) {
      line_num = l;
      statement = s;
      expression = e;
      type = t;
      operand3 = o3;
      operand5 = o5;
      operand6 = o6;
    }

    IntermediateInstruction(LibraryInstr* lib_instr) {
      type = lib_instr->GetType();
      line_num = lib_instr->GetLineNumber();
      statement = nullptr;
      expression = nullptr;
      operand = lib_instr->GetOperand();
      operand2 = lib_instr->GetOperand2();
      operand3 = lib_instr->GetOperand3();
      operand4 = lib_instr->GetOperand4();
      operand5 = lib_instr->GetOperand5();
      operand6 = lib_instr->GetOperand6();
      operand7 = lib_instr->GetOperand7();
    }

    ~IntermediateInstruction() {
    }

  public:
    InstructionType GetType() {
      return type;
    }

    // takes the instruction off the line it was written for (-1 is no line, as in a program built without debug
    // symbols): a debugger does not stop on it
    void SetLineNumber(long l) {
      line_num = l;
    }

    frontend::Statement* GetStatement() {
      return statement;
    }

    frontend::Expression* GetExpression() {
      return expression;
    }

    long GetOperand() {
      return operand;
    }

    long GetOperand2() {
      return operand2;
    }

    long GetOperand3() {
      return operand3;
    }

    INT64_VALUE GetOperand7() {
      return operand7;
    }

    FLOAT_VALUE GetOperand4() {
      return operand4;
    }

    // a class's name and a method's, in a library's instruction (LIB_MTHD_CALL)
    const std::wstring& GetOperand5() {
      return operand5;
    }

    const std::wstring& GetOperand6() {
      return operand6;
    }

    void SetOperand(long o1) {
      operand = o1;
    }

    void SetOperand2(long o2) {
      operand2 = o2;
    }

    void SetOperand3(long o3) {
      operand3 = o3;
    }

    // the type arguments a 'new', a cast or a type test names ('Cell<o.Dog,>'), empty for none
    void SetOperand6(const std::wstring &o6) {
      operand6 = o6;
    }

    void Debug(size_t i);

    void Write(bool is_debug, OutputStream& out_stream);
  };

  /****************************
   * IntermediateFactory class
   ****************************/
  class IntermediateFactory {
    static IntermediateFactory* instance;
    std::vector<IntermediateInstruction*> instructions;

  public:
    static IntermediateFactory* Instance();

    void Clear() {
      // Freed in the order they were made, in one pass. This used to erase the
      // front element of the vector before deleting it, which moves every
      // remaining pointer down a slot each time: with the ~160,000 instructions a
      // program using the query library creates, the compiler spent about 1.3 of the
      // 1.5 seconds of a build copying memory to free memory. Swapped out first, so a
      // destructor that reached back into the factory would find it empty.
      std::vector<IntermediateInstruction*> doomed;
      doomed.swap(instructions);
      for(IntermediateInstruction* tmp : doomed) {
        delete tmp;
      }

      delete instance;
      instance = nullptr;
    }

    IntermediateInstruction* MakeInstruction(frontend::Statement* s, long l, InstructionType t) {
      IntermediateInstruction* tmp = new IntermediateInstruction(s, nullptr, l, t);
      instructions.push_back(tmp);
      return tmp;
    }

    IntermediateInstruction* MakeInstruction(frontend::Statement* s, long l, InstructionType t, long o1) {
      IntermediateInstruction* tmp = new IntermediateInstruction(s, nullptr, l, t, o1, -1);
      instructions.push_back(tmp);
      return tmp;
    }

    IntermediateInstruction* MakeIntLitInstruction(frontend::Statement* s, long l, INT64_VALUE o7) {
      IntermediateInstruction* tmp = new IntermediateInstruction(s, nullptr, l, LOAD_INT_LIT, o7);
      instructions.push_back(tmp);
      return tmp;
    }

    IntermediateInstruction* MakeInstruction(frontend::Statement* s, long l, InstructionType t, long o1, long o2) {
      IntermediateInstruction* tmp = new IntermediateInstruction(s, nullptr, l, t, o1, o2);
      instructions.push_back(tmp);
      return tmp;
    }

    IntermediateInstruction* MakeInstruction(frontend::Statement* s, long l, InstructionType t, long o1, long o2, long o3) {
      IntermediateInstruction* tmp = new IntermediateInstruction(s, nullptr, l, t, o1, o2, o3);
      instructions.push_back(tmp);
      return tmp;
    }

    IntermediateInstruction* MakeInstruction(frontend::Statement* s, long l, InstructionType t, FLOAT_VALUE o4) {
      IntermediateInstruction* tmp = new IntermediateInstruction(s, nullptr, l, t, o4);
      instructions.push_back(tmp);
      return tmp;
    }

    IntermediateInstruction* MakeInstruction(frontend::Statement* s, long l, InstructionType t, std::wstring o5) {
      IntermediateInstruction* tmp = new IntermediateInstruction(s, nullptr, l, t, o5);
      instructions.push_back(tmp);
      return tmp;
    }

    IntermediateInstruction* MakeInstruction(frontend::Statement* s, long l, InstructionType t, long o3, std::wstring o5, std::wstring o6) {
      IntermediateInstruction* tmp = new IntermediateInstruction(s, nullptr, l, t, o3, o5, o6);
      instructions.push_back(tmp);
      return tmp;
    }

    IntermediateInstruction* MakeInstruction(frontend::Statement* s, frontend::Expression* e, long l, InstructionType t) {
      IntermediateInstruction* tmp = new IntermediateInstruction(s, e, l, t);
      instructions.push_back(tmp);
      return tmp;
    }

    IntermediateInstruction* MakeInstruction(frontend::Statement* s, frontend::Expression* e, long l, InstructionType t, long o1) {
      IntermediateInstruction* tmp = new IntermediateInstruction(s, e, l, t, o1, -1);
      instructions.push_back(tmp);
      return tmp;
    }

    IntermediateInstruction* MakeIntLitInstruction(frontend::Statement* s, frontend::Expression* e, long l, INT64_VALUE o7) {
      IntermediateInstruction* tmp = new IntermediateInstruction(s, e, l, LOAD_INT_LIT, o7);
      instructions.push_back(tmp);
      return tmp;
    }

    IntermediateInstruction* MakeInstruction(frontend::Statement* s, frontend::Expression* e, long l, InstructionType t, long o1, long o2) {
      IntermediateInstruction* tmp = new IntermediateInstruction(s, e, l, t, o1, o2);
      instructions.push_back(tmp);
      return tmp;
    }

    IntermediateInstruction* MakeInstruction(frontend::Statement* s, frontend::Expression* e, long l, InstructionType t, long o1, long o2, long o3) {
      IntermediateInstruction* tmp = new IntermediateInstruction(s, e, l, t, o1, o2, o3);
      instructions.push_back(tmp);
      return tmp;
    }

    IntermediateInstruction* MakeInstruction(frontend::Statement* s, frontend::Expression* e, long l, InstructionType t, FLOAT_VALUE o4) {
      IntermediateInstruction* tmp = new IntermediateInstruction(s, e, l, t, o4);
      instructions.push_back(tmp);
      return tmp;
    }

    IntermediateInstruction* MakeInstruction(frontend::Statement* s, frontend::Expression* e, long l, InstructionType t, std::wstring o5) {
      IntermediateInstruction* tmp = new IntermediateInstruction(s, e, l, t, o5);
      instructions.push_back(tmp);
      return tmp;
    }

    IntermediateInstruction* MakeInstruction(frontend::Statement* s, frontend::Expression* e, long l, InstructionType t, long o3, std::wstring o5, std::wstring o6) {
      IntermediateInstruction* tmp = new IntermediateInstruction(s, e, l, t, o3, o5, o6);
      instructions.push_back(tmp);
      return tmp;
    }

    // copy of an instruction attributed to another statement, used when an
    // optimization splices instructions into a caller (the optimizer groups
    // instructions by statement, e.g. DeadStoreEdit)
    IntermediateInstruction* MakeInstruction(frontend::Statement* s, IntermediateInstruction* src) {
      IntermediateInstruction* tmp = new IntermediateInstruction(*src);
      tmp->statement = s;
      instructions.push_back(tmp);
      return tmp;
    }

    //
    // instructions without related parse nodes
    //
    IntermediateInstruction* MakeInstruction(long l, InstructionType t) {
      IntermediateInstruction* tmp = new IntermediateInstruction(nullptr, nullptr, l, t);
      instructions.push_back(tmp);
      return tmp;
    }

    IntermediateInstruction* MakeInstruction(long l, InstructionType t, long o1) {
      IntermediateInstruction* tmp = new IntermediateInstruction(nullptr, nullptr, l, t, o1, -1);
      instructions.push_back(tmp);
      return tmp;
    }

    IntermediateInstruction* MakeIntLitInstruction(long l, INT64_VALUE o7) {
      IntermediateInstruction* tmp = new IntermediateInstruction(nullptr, nullptr, l, LOAD_INT_LIT, o7);
      instructions.push_back(tmp);
      return tmp;
    }

    IntermediateInstruction* MakeInstruction(long l, InstructionType t, long o1, long o2) {
      IntermediateInstruction* tmp = new IntermediateInstruction(nullptr, nullptr, l, t, o1, o2);
      instructions.push_back(tmp);
      return tmp;
    }

    IntermediateInstruction* MakeInstruction(long l, InstructionType t, long o1, long o2, long o3) {
      IntermediateInstruction* tmp = new IntermediateInstruction(nullptr, nullptr, l, t, o1, o2, o3);
      instructions.push_back(tmp);
      return tmp;
    }

    IntermediateInstruction* MakeInstruction(long l, InstructionType t, FLOAT_VALUE o4) {
      IntermediateInstruction* tmp = new IntermediateInstruction(nullptr, nullptr, l, t, o4);
      instructions.push_back(tmp);
      return tmp;
    }

    IntermediateInstruction* MakeInstruction(long l, InstructionType t, long o3, std::wstring o5, std::wstring o6) {
      IntermediateInstruction* tmp = new IntermediateInstruction(nullptr, nullptr, l, t, o3, o5, o6);
      instructions.push_back(tmp);
      return tmp;
    }

    //
    // library instructions
    //
    IntermediateInstruction* MakeInstruction(LibraryInstr* lib_instr) {
      IntermediateInstruction* tmp = new IntermediateInstruction(lib_instr);
      instructions.push_back(tmp);
      return tmp;
    }
  };

  /****************************
   * Block class
   ****************************/
  class IntermediateBlock : public Intermediate {
    std::vector<IntermediateInstruction*> instructions;

  public:
    IntermediateBlock() {
    }

    ~IntermediateBlock() {
    }

    void AddInstruction(IntermediateInstruction* i) {
      instructions.push_back(i);
    }

    void AddInstructions(std::vector<IntermediateInstruction*> &i) {
      instructions = std::move(i);
    }

    // puts instructions before the one at 'position' (a count of instructions
    // taken earlier with GetSize)
    void InsertInstructions(size_t position, const std::vector<IntermediateInstruction*> &i) {
      if(position <= instructions.size()) {
        instructions.insert(instructions.begin() + position, i.begin(), i.end());
      }
    }

    void Remove(std::pair<size_t, size_t> &range) {
      const size_t start_edit = range.first;
      const size_t end_edit = range.second;

      if(start_edit < end_edit && end_edit < instructions.size()) {
        instructions.erase(instructions.begin() + start_edit, instructions.begin() + end_edit);
      }
    }

    std::vector<IntermediateInstruction*> GetInstructions() {
      return instructions;
    }

    int GetSize() {
      return (int)instructions.size();
    }

    void Clear() {
      instructions.clear();
    }

    bool IsEmpty() {
      return instructions.size() == 0;
    }

    // the last instruction, and taking it off again, to put it somewhere else
    IntermediateInstruction* GetLast() {
      return instructions.empty() ? nullptr : instructions.back();
    }

    void RemoveLast() {
      if(!instructions.empty()) {
        instructions.pop_back();
      }
    }

    void RemoveLastInstruction() {
      if(!instructions.empty()) {
        instructions.pop_back();
      }
    }

    void Write(bool is_debug, OutputStream& out_stream);

    void Debug() {
      if(instructions.size() > 0) {
        GetLogger() << L"instructions:" << std::endl;
        for(size_t i = 0; i < instructions.size(); ++i) {
          instructions[i]->Debug(i);
        }
        GetLogger() << L"--" << std::endl;
      }
    }
  };

  /****************************
   * Method class
   **************************/
  class IntermediateMethod : public Intermediate {
    int id;
    std::wstring name;
    std::wstring rtrn_name;
    int space;
    int params;
    frontend::MethodType type;
    bool is_native;
    bool is_function;
    bool is_lib;
    bool is_virtual;
    bool has_and_or;
    // What the and/or temporary (local id 0 of a method that has one) holds over
    // the whole method, as the emitter saw it: AND_OR_TEMP_UNKNOWN when it could
    // not say, otherwise the declaration that fits every value stored there --
    // INT_PARM for values that are never references, a reference type when every
    // store is a reference of that one kind. The inliner declares the temporary's
    // copy in the caller's frame from this (ItermediateOptimizer::InlineMethod).
    int and_or_temp_type;
    bool is_lambda;
    // the 'obr --mcp' entry the compiler wrote for a class with tagged functions;
    // written into the method's record, in a program and in a library
    bool is_mcp_entry;
    int instr_count;
    std::vector<IntermediateBlock*> blocks;
    IntermediateDeclarations* entries;
    IntermediateClass* klass;
    std::wstring rtrn_type_name;
    // a library method's parameter names, and which take a default value (#1244)
    std::vector<std::wstring> param_names;
    std::vector<bool> param_defaults;
    // where its own type parameters stand in its signature (#1242)
    std::vector<std::pair<std::wstring, std::wstring> > generic_marks;

  public:
    IntermediateMethod(int i, const std::wstring &n, bool v, bool h, bool l, const std::wstring &r,
                       frontend::MethodType t, bool nt, bool f, int c, int p,
                       IntermediateDeclarations* e, IntermediateClass* k) {
      id = i;
      name = n;
      is_virtual = v;
      has_and_or = h;
      is_lambda = l;
      rtrn_name = r;
      type = t;
      is_native = nt;
      is_function = f;
      space = c;
      params = p;
      entries = e;
      is_lib = false;
      klass = k;
      instr_count = 0;
      and_or_temp_type = AND_OR_TEMP_UNKNOWN;
      is_mcp_entry = false;
    }

    IntermediateMethod(LibraryMethod* lib_method, IntermediateClass* k) {
      // set attributes
      id = lib_method->GetId();
      name = lib_method->GetName();
      is_virtual = lib_method->IsVirtual();
      has_and_or = lib_method->HasAndOr();
      is_lambda = lib_method->IsLambda();
      rtrn_name = lib_method->GetEncodedReturn();
      type = lib_method->GetMethodType();
      is_native = lib_method->IsNative();
      is_function = lib_method->IsStatic();
      space = lib_method->GetSpace();
      params = lib_method->GetNumParams();
      entries = lib_method->GetEntries();
      is_lib = true;
      instr_count = 0;
      // as the library's compiler recorded it; unknown from an older one
      and_or_temp_type = lib_method->GetAndOrTempType();
      is_mcp_entry = lib_method->IsMcpEntry();
      rtrn_type_name = lib_method->GetReturnTypeName();
      klass = k;
      param_names = lib_method->GetParameterNames();
      param_defaults = lib_method->GetParameterDefaults();
      generic_marks = lib_method->GetGenericMarks();

      // process instructions
      IntermediateBlock* block = new IntermediateBlock;
      std::vector<LibraryInstr*> lib_instructions = lib_method->GetInstructions();
      for(size_t i = 0; i < lib_instructions.size(); ++i) {
        block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(lib_instructions[i]));
      }
      AddBlock(block);
    }

    void SetParameters(const std::vector<std::wstring> &n, const std::vector<bool> &d) {
      param_names = n;
      param_defaults = d;
    }

    void SetGenericMarks(const std::vector<std::pair<std::wstring, std::wstring> > &m) {
      generic_marks = m;
    }

    // whether the method casts a value to a type parameter (the 'x' mark)
    bool HasParameterCast() const {
      for(size_t i = 0; i < generic_marks.size(); ++i) {
        if(generic_marks[i].first == L"x") {
          return true;
        }
      }
      return false;
    }

    // The class, or the function type, of what the method returns: as a declaration
    // names it (IntermediateDeclaration::GetTypeName), or RETURNS_ENUM
    void SetReturnTypeName(const std::wstring &n) {
      rtrn_type_name = n;
    }

    void SetMcpEntry(bool e) {
      is_mcp_entry = e;
    }

    bool IsMcpEntry() {
      return is_mcp_entry;
    }

    ~IntermediateMethod() {
      // clean up
      while(!blocks.empty()) {
        IntermediateBlock* tmp = blocks.front();
        blocks.erase(blocks.begin());
        // delete
        delete tmp;
        tmp = nullptr;
      }

      if(!is_lib) {
        delete entries;
        entries = nullptr;
      }
    }

    int GetId() {
      return id;
    }

    IntermediateDeclarations* GetEntries() {
      return entries;
    }

    // a function has no instance of its own
    bool IsFunction() {
      return is_function;
    }

    IntermediateClass* GetClass() {
      return klass;
    }

    int GetSpace() {
      return space;
    }

    void SetSpace(int s) {
      space = s;
    }

    std::wstring GetName() {
      return name;
    }

    bool IsVirtual() {
      return is_virtual;
    }

    bool IsNative() {
      return is_native;
    }

    bool IsLibrary() {
      return is_lib;
    }

    void AddBlock(IntermediateBlock* b) {
      instr_count += b->GetSize();
      blocks.push_back(b);
    }

    int GetInstructionCount() {
      return instr_count;
    }

    bool HasAndOr() {
      return has_and_or;
    }

    static const int AND_OR_TEMP_UNKNOWN = -1;

    int GetAndOrTempType() {
      return and_or_temp_type;
    }

    void SetAndOrTempType(int t) {
      and_or_temp_type = t;
    }

    int GetNumParams() {
      return params;
    }

    // the encoded return type ("i", "o.System.String", "m.(i,)~i", "n")
    const std::wstring& GetReturnName() {
      return rtrn_name;
    }

    // Takes every instruction off the lines of the source, for a method the compiler wrote and the user did not
    // (the glue of a 'model'): the program is then built with no line for a debugger to stop on there. A line
    // number is a debug-information detail: nothing else reads it.
    void HideLines() {
      for(size_t i = 0; i < blocks.size(); ++i) {
        const std::vector<IntermediateInstruction*> instructions = blocks[i]->GetInstructions();
        for(size_t j = 0; j < instructions.size(); ++j) {
          instructions[j]->SetLineNumber(-1);
        }
      }
    }

    std::vector<IntermediateBlock*> GetBlocks() {
      return blocks;
    }

    void SetBlocks(std::vector<IntermediateBlock*> b) {
      blocks = std::move(b);
    }

    void Write(bool emit_lib, bool is_debug, ClassIds* class_ids, OutputStream &out_stream);

    void Debug();
  };

  /****************************
   * Class class
   ****************************/
  class IntermediateClass : public Intermediate {
    int id;
    std::wstring name;
    int pid;
    std::vector<int> interface_ids;
    std::wstring parent_name;
    std::vector<std::wstring> interface_names;
    std::vector<std::wstring> generic_classes;
    // for each type parameter, whether it is declared 'out' or 'in'
    std::vector<bool> generic_varies;
    // ... and which: a frontend::GenericVariance each
    std::vector<unsigned char> generic_variance;
    // the word of an instance that holds the instance's own type arguments, -1 for none
    int types_slot = -1;
    int cls_space;
    int inst_space;
    std::vector<IntermediateBlock*> blocks;
    std::vector<IntermediateMethod*> methods;
    std::map<int, IntermediateMethod*> method_map;
    IntermediateDeclarations* cls_entries;
    IntermediateDeclarations* inst_entries;
    std::map<IntermediateDeclarations*, std::pair<std::wstring, int> > closure_entries;
    bool is_lib;
    bool is_interface;
    bool is_public;
    bool is_virtual;
    bool is_debug;
    std::wstring file_name;

  public:
    IntermediateClass(int i, const std::wstring &n, int pi, const std::wstring &p, std::vector<int> infs, std::vector<std::wstring> in, bool is_inf, bool is_pub,
                      std::vector<std::wstring> gen, bool is_vrtl, int cs, int is, IntermediateDeclarations* ce, IntermediateDeclarations* ie,
                      const std::wstring &fn, bool d) {
      id = i;
      name = n;
      pid = pi;
      parent_name = p;
      interface_ids = infs;
      interface_names = in;
      generic_classes = gen;
      for(const std::wstring& generic : gen) {
        const size_t last = generic.rfind(L'|');
        const std::wstring variance = last == std::wstring::npos ? L"" : generic.substr(last + 1);
        generic_varies.push_back(variance == L"out" || variance == L"in");
        generic_variance.push_back(variance == L"out" ? frontend::GENERIC_COVARIANT : variance == L"in" ? frontend::GENERIC_CONTRAVARIANT : frontend::GENERIC_INVARIANT);
      }
      is_interface = is_inf;
      is_public = is_pub;
      is_virtual = is_vrtl;
      cls_space = cs;
      inst_space = is;
      cls_entries = ce;
      inst_entries = ie;
      is_lib = false;
      is_debug = d;
      file_name = fn;
    }

    IntermediateClass(LibraryClass* lib_klass, int pi) {
      // set attributes
      id = lib_klass->GetId();
      name = lib_klass->GetName();
      pid = pi;
      interface_ids = lib_klass->GetInterfaceIds();
      parent_name = lib_klass->GetParentName();
      interface_names = lib_klass->GetInterfaceNames();
      for(LibraryClass* generic : lib_klass->GetGenericClasses()) {
        generic_varies.push_back(generic->GetVariance() != frontend::GENERIC_INVARIANT);
        generic_variance.push_back((unsigned char)generic->GetVariance());
      }
      types_slot = lib_klass->GetTypesSlot();
      is_interface = lib_klass->IsInterface();
      is_public = lib_klass->IsPublic();
      is_virtual = lib_klass->IsVirtual();
      is_debug = lib_klass->IsDebug();
      cls_space = lib_klass->GetClassSpace();
      inst_space = lib_klass->GetInstanceSpace();
      cls_entries = lib_klass->GetClassEntries();
      inst_entries = lib_klass->GetInstanceEntries();
      closure_entries = lib_klass->GetLambaEntries();

      // process methods
      std::map<const std::wstring, LibraryMethod*> lib_methods = lib_klass->GetMethods();
      std::map<const std::wstring, LibraryMethod*>::iterator mthd_iter;
      for(mthd_iter = lib_methods.begin(); mthd_iter != lib_methods.end(); ++mthd_iter) {
        LibraryMethod* lib_method = mthd_iter->second;
        IntermediateMethod* imm_method = new IntermediateMethod(lib_method, this);
        AddMethod(imm_method);
      }

      file_name = lib_klass->GetFileName();
      is_lib = true;
    }

    // the type of an instance within the class: 'Collection.Vector<o.$0,>' (IntermediateEmitter::VaryingParameters
    // says why an 'out' or 'in' parameter is '?')
    std::wstring GetSelfTypeName() const {
      std::wstring type_name = name;
      if(!generic_varies.empty()) {
        type_name += L'<';
        for(size_t i = 0; i < generic_varies.size(); ++i) {
          type_name += generic_varies[i] ? L"o.?," : L"o.$" + std::to_wstring(i) + L',';
        }
        type_name += L'>';
      }
      return type_name;
    }

    ~IntermediateClass() {
      // clean up
      while(!blocks.empty()) {
        IntermediateBlock* tmp = blocks.front();
        blocks.erase(blocks.begin());
        // delete
        delete tmp;
        tmp = nullptr;
      }

      // clean up
      while(!methods.empty()) {
        IntermediateMethod* tmp = methods.front();
        methods.erase(methods.begin());
        // delete
        delete tmp;
        tmp = nullptr;
      }

      if(!is_lib) {
        if(cls_entries) {
          delete cls_entries;
          cls_entries = nullptr;
        }

        if(inst_entries) {
          delete inst_entries;
          inst_entries = nullptr;
        }
      }

      std::map<IntermediateDeclarations*, std::pair<std::wstring, int> >::iterator entries_iter;
      for(entries_iter = closure_entries.begin(); entries_iter != closure_entries.end(); ++entries_iter) {
        IntermediateDeclarations* tmp = entries_iter->first;
        delete tmp;
        tmp = nullptr;
      }
      closure_entries.clear();
    }

    int GetId() {
      return id;
    }

    const std::wstring &GetName() {
      return name;
    }

    // the source file the class was written in (a library's, as it was compiled)
    const std::wstring &GetFileName() {
      return file_name;
    }

    bool IsLibrary() {
      return is_lib;
    }

    int GetInstanceSpace() {
      return inst_space;
    }

    int GetClassSpace() {
      return cls_space;
    }

    // the word of an instance that holds the instance's own type arguments, -1 for none
    int GetTypesSlot() const {
      return types_slot;
    }

    void SetTypesSlot(int s) {
      types_slot = s;
    }

    void AddMethod(IntermediateMethod* m) {
      methods.push_back(m);
      method_map.insert(std::pair<int, IntermediateMethod*>(m->GetId(), m));
    }

    void AddBlock(IntermediateBlock* b) {
      blocks.push_back(b);
    }

    // Returns nullptr when this class has no method with that id. The old
    // version dereferenced end() on a miss -- the assert is _DEBUG-only, so a
    // release build segfaulted with no diagnostic at all (#958).
    IntermediateMethod* GetMethod(int id) {
      std::map<int, IntermediateMethod*>::iterator result = method_map.find(id);
      if(result == method_map.end()) {
        return nullptr;
      }
      return result->second;
    }

    std::vector<IntermediateMethod*> GetMethods() {
      return methods;
    }

    void AddClosureDeclarations(const std::wstring mthd_name, const int mthd_id, IntermediateDeclarations* dclrs) {
      closure_entries[dclrs] = std::pair<std::wstring, int>(mthd_name, mthd_id);
    }

    void Write(bool emit_lib, ClassIds* class_ids, OutputStream& out_stream);

    void Debug() {
      GetLogger() << L"=========================================================" << std::endl;
      GetLogger() << L"Class: id=" << id << L"; name='" << name << L"'; parent='" << parent_name
            << L"'; pid=" << pid << L";\n interface=" << (is_interface ? L"true" : L"false")
            << L"; virtual=" << is_virtual << L"; num_generics=" << generic_classes.size()
            << L"; num_methods=" << methods.size() << L"; class_mem_size=" << cls_space
            << L";\n instance_mem_size=" << inst_space << L"; is_debug="
            << (is_debug  ? L"true" : L"false") << std::endl;
      GetLogger() << std::endl << "Interfaces:" << std::endl;
      for(size_t i = 0; i < interface_names.size(); ++i) {
        GetLogger() << L"\t" << interface_names[i] << std::endl;
      }
      GetLogger() << L"=========================================================" << std::endl;
      cls_entries->Debug(false);
      GetLogger() << L"---------------------------------------------------------" << std::endl;
      inst_entries->Debug(false);
      GetLogger() << L"=========================================================" << std::endl;
      for(size_t i = 0; i < blocks.size(); ++i) {
        blocks[i]->Debug();
      }

      for(size_t i = 0; i < methods.size(); ++i) {
        methods[i]->Debug();
      }
    }
  };

  /****************************
   * EnumItem class
   ****************************/
  class IntermediateEnumItem : public Intermediate {
    std::wstring name;
    INT64_VALUE id;

  public:
    IntermediateEnumItem(const std::wstring &n, const INT64_VALUE i) {
      name = n;
      id = i;
    }

    IntermediateEnumItem(LibraryEnumItem* i) {
      name = i->GetName();
      id = i->GetId();
    }

    void Write(OutputStream& out_stream);

    void Debug() {
      GetLogger() << L"Item: name='" << name << L"'; id='" << id << std::endl;
    }
  };

  /****************************
   * Enum class
   ****************************/
  class IntermediateEnum : public Intermediate {
    std::wstring name;
    INT64_VALUE offset;
    // a 'consts' group, not an 'enum': written to a library, whose readers
    // cannot tell the two apart by the offset and the items (LibraryEnum::IsConsts)
    bool is_consts;
    std::vector<IntermediateEnumItem*> items;

  public:
    IntermediateEnum(const std::wstring &n, const INT64_VALUE o, const bool c) {
      name = n;
      offset = o;
      is_consts = c;
    }

    IntermediateEnum(LibraryEnum* e) {
      name = e->GetName();
      offset = e->GetOffset();
      is_consts = e->IsConsts();
      // write items
      std::map<const std::wstring, LibraryEnumItem*> items = e->GetItems();
      std::map<const std::wstring, LibraryEnumItem*>::iterator iter;
      for(iter = items.begin(); iter != items.end(); ++iter) {
        LibraryEnumItem* lib_enum_item = iter->second;
        IntermediateEnumItem* imm_enum_item = new IntermediateEnumItem(lib_enum_item);
        AddItem(imm_enum_item);
      }
    }

    ~IntermediateEnum() {
      while(!items.empty()) {
        IntermediateEnumItem* tmp = items.back();
        items.pop_back();
        // delete
        delete tmp;
        tmp = nullptr;
      }
    }

    void AddItem(IntermediateEnumItem* i) {
      items.push_back(i);
    }

    void Write(OutputStream& out_stream);

    void Debug() {
      GetLogger() << L"=========================================================" << std::endl;
      GetLogger() << L"Enum: name='" << name << L"'; items=" << items.size() << std::endl;
      GetLogger() << L"=========================================================" << std::endl;

      for(size_t i = 0; i < items.size(); ++i) {
        items[i]->Debug();
      }
    }
  };

  /****************************
   * Program class
   ****************************/
  class IntermediateProgram : public Intermediate {
    static IntermediateProgram* instance;
    int class_id;
    int method_id;
    std::vector<std::wstring> alias_encodings;
    std::vector<IntermediateEnum*> enums;
    std::vector<IntermediateClass*> classes;
    std::map<int, IntermediateClass*> class_map;
    std::vector<std::wstring> char_strings;
    std::vector<frontend::BoolStringHolder*> bool_strings;
    std::vector<frontend::ByteStringHolder*> byte_strings;
    std::vector<frontend::IntStringHolder*> int_strings;
    std::vector<frontend::FloatStringHolder*> float_strings;
    std::vector<std::wstring> bundle_names;
    int num_src_classes;
    int num_lib_classes;
    int string_cls_id;

    IntermediateProgram() {
      num_src_classes = num_lib_classes = 0;
      string_cls_id = -1;
    }

  public:
    static IntermediateProgram* Instance() {
      if(!instance) {
        instance = new IntermediateProgram();
      }

      return instance;
    }

    // Frees the program, if there is one. A FileEmitter does this when it goes;
    // a compilation that throws before it gets that far (CompilerFatal from the
    // translator or the optimizer) leaves the program behind, and the next
    // compilation in a host that keeps running would build on its remains.
    static void Release() {
      if(instance) {
        delete instance;
      }
    }

    ~IntermediateProgram() {
      // clean up
      while(!enums.empty()) {
        IntermediateEnum* tmp = enums.back();
        enums.pop_back();
        // delete
        delete tmp;
        tmp = nullptr;
      }

      while(!classes.empty()) {
        IntermediateClass* tmp = classes.back();
        classes.pop_back();
        // delete
        delete tmp;
        tmp = nullptr;
      }

      while(!int_strings.empty()) {
        frontend::IntStringHolder* tmp = int_strings.back();
        delete[] tmp->value;
        tmp->value = nullptr;
        int_strings.pop_back();
        delete tmp;
        tmp = nullptr;
      }

      while(!bool_strings.empty()) {
        frontend::BoolStringHolder* tmp = bool_strings.back();
        delete[] tmp->value;
        tmp->value = nullptr;
        bool_strings.pop_back();
        delete tmp;
        tmp = nullptr;
      }

      while(!byte_strings.empty()) {
        frontend::ByteStringHolder* tmp = byte_strings.back();
        delete[] tmp->value;
        tmp->value = nullptr;
        byte_strings.pop_back();
        delete tmp;
        tmp = nullptr;
      }

      while(!float_strings.empty()) {
        frontend::FloatStringHolder* tmp = float_strings.back();
        delete[] tmp->value;
        tmp->value = nullptr;
        float_strings.pop_back();
        // delete
        delete tmp;
        tmp = nullptr;
      }

      IntermediateFactory::Instance()->Clear();

      instance = nullptr;
    }

    void AddClass(IntermediateClass* c) {
      classes.push_back(c);
      class_map.insert(std::pair<int, IntermediateClass*>(c->GetId(), c));
    }

    // Returns nullptr when no class carries that id. See GetMethod above: a
    // miss used to dereference end(), which is how a library's own class ids
    // leaking into a program build turned into a bare SIGSEGV (#958).
    IntermediateClass* GetClass(int id) {
      std::map<int, IntermediateClass*>::iterator result = class_map.find(id);
      if(result == class_map.end()) {
        return nullptr;
      }
      return result->second;
    }

    void AddAliasEncoding(const std::wstring &a) {
      alias_encodings.push_back(a);
    }

    void AddEnum(IntermediateEnum* e) {
      enums.push_back(e);
    }

    std::vector<IntermediateClass*> GetClasses() {
      return classes;
    }

    void SetCharStrings(std::vector<std::wstring> &s) {
      char_strings = std::move(s);
    }

    void SetIntStrings(std::vector<frontend::IntStringHolder*> &s) {
      int_strings = std::move(s);
    }

    void SetBoolStrings(std::vector<frontend::BoolStringHolder*> &s) {
      bool_strings = std::move(s);
    }

    void SetByteStrings(std::vector<frontend::ByteStringHolder*> &s) {
      byte_strings = std::move(s);
    }

    void SetFloatStrings(std::vector<frontend::FloatStringHolder*> &s) {
      float_strings = std::move(s);
    }

    void SetStartIds(int c, int m) {
      class_id = c;
      method_id = m;
    }

    void SetBundleNames(std::vector<std::wstring> &n) {
      bundle_names = std::move(n);
    }

    void SetStringClassId(int i) {
      string_cls_id = i;
    }

    void Write(bool emit_lib, bool is_debug, OutputStream& out_stream, bool mute);

    void Debug() {
      GetLogger() << L"Program: enums=" << enums.size() << L", classes=" << classes.size() << L"; start_ids=" << class_id << L"," << method_id << std::endl;
      // enums
      for(size_t i = 0; i < enums.size(); ++i) {
        enums[i]->Debug();
      }
      // classes
      for(size_t i = 0; i < classes.size(); ++i) {
        classes[i]->Debug();
      }
    }

    inline std::wstring ToString(int v) {
      std::wostringstream str;
      str << v;
      return str.str();
    }
  };

  /****************************
   * FileEmitter class
   ****************************/
  class FileEmitter {
    IntermediateProgram* program;
    std::wstring file_name;
    bool emit_lib;
    bool is_debug;
    bool show_asm;

    std::string ReplaceExt(const std::string &org, const std::string &ext) {
      std::string str(org);

      size_t i = str.rfind('.', str.size());
      if(i != std::string::npos) {
        str.replace(i + 1, ext.size(), ext);
      }

      return str;
    }

  public:
    FileEmitter(IntermediateProgram* p, bool l, bool d, bool s, const std::wstring &n) {
      program = p;
      emit_lib = l;
      is_debug = d;
      show_asm = s;
      file_name = n;

      if(show_asm) {
        OpenLogger(ReplaceExt(UnicodeToBytes(file_name), "obm"));
      }
    }

    ~FileEmitter() {
      // CloseLogger() closes a wofstream, and close() sets failbit on an I/O
      // error. A destructor is implicitly noexcept, so if that ever became a
      // throw it would call terminate() rather than report. Nothing sets an
      // iostream exception mask today, so this cannot fire as written -- the
      // guard is here so that enabling one later cannot turn a failed log close
      // into an abort of the whole compiler.
      if(show_asm) {
        try {
          CloseLogger();
        }
        catch(...) {
          // a failed close of the .obm log must not take the process down
        }
      }

      delete program;
      program = nullptr;
    }

    void Emit();
#ifdef _MODULE
    char* GetBinary();
#endif
  };
}
