/***************************************************************************
 * Translates a parse tree into an intermediate format.  This format
 * is used for optimizations and target output.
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
 * noTice, this list of conditions and the following disclaimer in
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

#include "intermediate.h"
#include "linker.h"
/****************************
 * CaseArrayTree constructor
 ****************************/
SelectArrayTree::SelectArrayTree(Select* s, IntermediateEmitter* e)
{
  select = s;
  emitter = e;
  std::map<INT64_VALUE, StatementList*> label_statements = select->GetLabelStatements();
  values = new INT64_VALUE[label_statements.size()];
  // map and sort values
  int i = 0;
  std::map<INT64_VALUE, StatementList*>::iterator iter;
  // labels that share an arm ('label 0: label 1: { .. }', '0 | 1 => ..') share its
  // target: the arm is emitted once (Emit)
  std::map<StatementList*, int> arm_labels;
  for(iter = label_statements.begin(); iter != label_statements.end(); ++iter) {
    values[i] = iter->first;
    std::map<StatementList*, int>::iterator arm = arm_labels.find(iter->second);
    if(arm == arm_labels.end()) {
      arm = arm_labels.insert(std::pair<StatementList*, int>(iter->second, ++emitter->conditional_label)).first;
    }
    value_label_map[iter->first] = arm->second;
    i++;
  }
  // map other
  if(select->GetOther()) {
    other_label = ++emitter->conditional_label;
  }
  // create tree
  root = Divide(0, (int)label_statements.size() - 1);
}

/****************************
 * Divides value array
 ****************************/
SelectNode* SelectArrayTree::Divide(int start, int end)
{
  const int size =  end - start + 1;
  if(size < 4) {
    if(size == 1) {
      return new SelectNode(++emitter->conditional_label, values[start]);
    }
    // The label ids are handed out in a FIXED order. These used to be three `++conditional_label`
    // in one argument list, whose evaluation order C++ leaves unspecified: g++ evaluates the
    // arguments right to left (right child, left child, then the node), Apple clang left to
    // right, so the same source compiled to different jump operands on arm64 (8 of the 61
    // libraries). The order below is what g++ produced, so no committed .obl changes.
    else if(size == 2) {
      SelectNode* right = new SelectNode(++emitter->conditional_label, values[start + 1]);
      SelectNode* left = new SelectNode(++emitter->conditional_label, values[start]);
      SelectNode* node = new SelectNode(++emitter->conditional_label, values[start + 1], left, right);
      return node;
    }
    else {
      SelectNode* right = new SelectNode(++emitter->conditional_label, values[start + 2]);
      SelectNode* left = new SelectNode(++emitter->conditional_label, values[start]);
      SelectNode* node = new SelectNode(++emitter->conditional_label,
                                        values[start + 1], values[start + 2], left, right);
      return node;
    }
  }
  else {
    SelectNode* node;
    const int middle = size / 2 + start;
    if(size % 2 == 0) {
      SelectNode* left = Divide(start, middle - 1);
      SelectNode* right = Divide(middle, end);
      node = new SelectNode(++emitter->conditional_label,
                            values[middle], left, right);
    }
    else {
      SelectNode* left = Divide(start, middle - 1);
      SelectNode* right = Divide(middle + 1, end);
      node = new SelectNode(++emitter->conditional_label, values[middle],
                            values[middle], left, right);
    }

    return node;
  }
}

/****************************
 * Emits code for a case statement
 ****************************/
void SelectArrayTree::Emit()
{
  emitter->cur_line_num = select->GetLineNumber();

  emitter->EmitExpression(select->GetAssignment()->GetExpression());
  // the selector, an Int, Char or enum, waits in the and/or temporary
  // the subject's 'i++' runs before the dispatch, on the way to every arm; and
  // before the store, as an update may use the temporary itself ('a[x ?? 0]++')
  emitter->EmitPostStatements();
  emitter->EmitAndOrStore(select, nullptr, STOR_INT_VAR, INT_PARM);

  int end_label = ++emitter->unconditional_label;
  Emit(root, end_label);
  // write statements
  //
  // An arm that several labels name is emitted once, at the first of them. It
  // used to be emitted once per label, and emitting a tree twice is not
  // repeatable: a variable's postfix update is taken off its node the first
  // time (EmitVariable), so the second copy had none. With
  // `match n { 0 | 1 => i++, other => 0 }` only n = 0 incremented i.
  std::map<INT64_VALUE, StatementList*> label_statements = select->GetLabelStatements();
  std::map<INT64_VALUE, StatementList*>::iterator iter;
  std::set<StatementList*> emitted_arms;
  for(iter = label_statements.begin(); iter != label_statements.end(); ++iter) {
    if(!emitted_arms.insert(iter->second).second) {
      continue;
    }
    emitter->imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(select, emitter->cur_line_num, LBL, (long)value_label_map[iter->first]));
    StatementList* statement_list = iter->second;
    std::vector<Statement*> statements = statement_list->GetStatements();
    for(size_t i = 0; i < statements.size(); ++i) {
      emitter->EmitStatement(statements[i]);
    }
    emitter->imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(select, emitter->cur_line_num, JMP, end_label, -1));
  }

  if(select->GetOther()) {
    emitter->imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(select, emitter->cur_line_num, LBL, (long)other_label));
    StatementList* statement_list = select->GetOther();
    std::vector<Statement*> statements = statement_list->GetStatements();
    for(size_t i = 0; i < statements.size(); ++i) {
      emitter->EmitStatement(statements[i]);
    }
    emitter->imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(select, emitter->cur_line_num, JMP, end_label, -1));
  }
  emitter->imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(select, emitter->cur_line_num, LBL, (long)end_label));
}

/****************************
 * Emits code for a case statement
 ****************************/
void SelectArrayTree::Emit(SelectNode* node, int end_label)
{
  if(node != nullptr) {
    SelectNode* left = node->GetLeft();
    SelectNode* right = node->GetRight();

    emitter->imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(emitter->cur_line_num, LBL, (long)node->GetId()));
    if(node->GetOperation() == CASE_LESS) {
      const INT64_VALUE value = node->GetValue();
      // evaluate less then
      emitter->imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(emitter->cur_line_num, value));
      emitter->imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(emitter->cur_line_num, LOAD_INT_VAR, 0, LOCL));
      emitter->imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(emitter->cur_line_num, LES_INT));
    }
    else if(node->GetOperation() == CASE_EQUAL) {
      const INT64_VALUE value = node->GetValue();
      // evaluate equal to
      emitter->imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(emitter->cur_line_num, value));
      emitter->imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(emitter->cur_line_num, LOAD_INT_VAR, 0, LOCL));
      emitter->imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(emitter->cur_line_num, EQL_INT));
      // true
      emitter->imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(emitter->cur_line_num, JMP, value_label_map[value], true));
      // false
      if(select->GetOther()) {
        emitter->imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(emitter->cur_line_num, JMP, other_label, -1));
      }
      else {
        emitter->imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(emitter->cur_line_num, JMP, end_label, -1));
      }
    }
    else {
      // evaluate equal to
      const INT64_VALUE value = node->GetValue();
      emitter->imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(emitter->cur_line_num, value));
      emitter->imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(emitter->cur_line_num, LOAD_INT_VAR, 0, LOCL));
      emitter->imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(emitter->cur_line_num, EQL_INT));
      // true
      emitter->imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(emitter->cur_line_num, JMP, value_label_map[value], true));
      // evaluate less then
      emitter->imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(emitter->cur_line_num, node->GetValue2()));
      emitter->imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(emitter->cur_line_num, LOAD_INT_VAR, 0, LOCL));
      emitter->imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(emitter->cur_line_num, LES_INT));
    }

    if(left != nullptr && right != nullptr) {
      emitter->imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(emitter->cur_line_num, JMP, left->GetId(), true));
      emitter->imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(emitter->cur_line_num, JMP, right->GetId(), -1));
    }

    Emit(left, end_label);
    Emit(right, end_label);
  }
}

/****************************
 * Starts the process of
 * translating the parse tree.
 ****************************/
void IntermediateEmitter::Translate()
{
  parsed_program->GetLinker()->ResloveExternalClasses();
  int class_id = 0;

#ifndef _SYSTEM
  std::vector<LibraryClass*> lib_classes = parsed_program->GetLinker()->GetAllClasses();
  for(size_t i = 0; i < lib_classes.size(); ++i) {
    LibraryClass* lib_class = lib_classes[i];
    // find "System.String"
    if(string_cls_id < 0 && lib_class->GetName() == L"System.String") {
      string_cls = lib_class;
      string_cls_id = class_id;
    }
    // assign class ids
    if(is_lib || lib_class->GetCalled()) {
      lib_class->SetId(class_id++);
    }
  }

  // resolve referenced interfaces: against the program's uses and the class's own bundle,
  // since a library built before its interface names were qualified holds them as written
  // ('implements SubwordTokenizer' inside System.NLP)
  for(size_t i = 0; i < lib_classes.size(); ++i) {
    LibraryClass* lib_class = lib_classes[i];
    std::vector<std::wstring> interface_names = lib_class->GetInterfaceNames();
    std::vector<std::wstring> uses = parsed_program->GetLibUses();
    const std::wstring& class_name = lib_class->GetName();
    const size_t bundle_end = class_name.find_last_of(L'.');
    if(bundle_end != std::wstring::npos) {
      uses.push_back(class_name.substr(0, bundle_end));
    }
    for(size_t j = 0; j < interface_names.size(); ++j) {
      LibraryClass* inf_klass = parsed_program->GetLinker()->SearchClassLibraries(interface_names[j], uses);
      if(inf_klass) {
        lib_class->AddInterfaceId(inf_klass->GetId());
      }
    }
  }
#endif

  // process bundles
  std::vector<ParsedBundle*> bundles = parsed_program->GetBundles();
  for(size_t i = 0; i < bundles.size(); ++i) {
    std::vector<Class*> classes = bundles[i]->GetClasses();
    for(size_t j = 0; j < classes.size(); ++j) {
      classes[j]->SetId(class_id++);
    }
  }

  // emit strings
  EmitStrings();
  // emit libraries
  EmitLibraries(parsed_program->GetLinker());
  // emit program
  EmitBundles();

  imm_program->SetStringClassId(static_cast<int>(string_cls_id));

  Class* start_class = parsed_program->GetStartClass();
  Method* start_method = parsed_program->GetStartMethod();
  imm_program->SetStartIds((start_class ? start_class->GetId() : -1), (start_method ? start_method->GetId() : -1));

#ifdef _DEBUG
  assert(break_labels.empty());
#endif
}

/****************************
 * Translates libraries
 ****************************/
void IntermediateEmitter::EmitLibraries(Linker* linker)
{
  if(linker && !is_lib) {
    // resolve external libraries
    linker->ResolveExternalMethodCalls();
    // write enums
    std::vector<LibraryEnum*> lib_enums = linker->GetAllEnums();
    for(size_t i = 0; i < lib_enums.size(); ++i) {
      imm_program->AddEnum(new IntermediateEnum(lib_enums[i]));
    }
    // write classes
    std::vector<LibraryClass*> lib_classes = linker->GetAllClasses();
    for(size_t i = 0; i < lib_classes.size(); ++i) {
      if(is_lib || lib_classes[i]->GetCalled()) {
        LibraryClass* parent_class = linker->SearchClassLibraries(lib_classes[i]->GetParentName(), parsed_program->GetLibUses());
        imm_program->AddClass(new IntermediateClass(lib_classes[i], parent_class ? parent_class->GetId() : -1));
      }
    }
  }
}

/****************************
 * Emits strings
 ****************************/
void IntermediateEmitter::EmitStrings()
{
  std::vector<std::wstring> char_string_values = parsed_program->GetCharStrings();
  std::vector<IntStringHolder*> int_string_values = parsed_program->GetIntStrings();
  std::vector<BoolStringHolder*> bool_string_values = parsed_program->GetBoolStrings();
  std::vector<ByteStringHolder*> byte_string_values = parsed_program->GetByteStrings();
  std::vector<FloatStringHolder*> float_string_values = parsed_program->GetFloatStrings();

  Linker* linker = parsed_program->GetLinker();
  if(linker && !is_lib) {
    std::vector<Library*> libraries = linker->GetAllUsedLibraries();

    // create master list of library strings
    std::vector<std::wstring> lib_char_string_values;
    std::vector<IntStringHolder*> lib_int_string_values;
    std::vector<BoolStringHolder*> lib_bool_string_values;
    std::vector<ByteStringHolder*> lib_byte_string_values;
    std::vector<FloatStringHolder*> lib_float_string_values;

    for(size_t i = 0; i < libraries.size(); ++i) {
      Library* library = libraries[i];

      // byte string processing
      std::vector<ByteStringInstruction*> byte_str_insts = library->GetByteStringInstructions();
      for(size_t i = 0; i < byte_str_insts.size(); ++i) {
        // check for duplicates
        bool found = false;

        // byte string processing
        for(size_t j = 0; !found && j < lib_byte_string_values.size(); ++j) {
          if(ByteStringHolderEqual(byte_str_insts[i]->value, lib_byte_string_values[j])) {
            found = true;
          }
        }
        // add string
        if(!found) {
          lib_byte_string_values.push_back(byte_str_insts[i]->value);
        }
      }
      // bool string processing
      std::vector<BoolStringInstruction*> bool_str_insts = library->GetBoolStringInstructions();
      for(size_t i = 0; i < bool_str_insts.size(); ++i) {
        // check for duplicates
        bool found = false;

        // boolean string processing
        for(size_t j = 0; !found && j < lib_bool_string_values.size(); ++j) {
          if(BoolStringHolderEqual(bool_str_insts[i]->value, lib_bool_string_values[j])) {
            found = true;
          }
        }
        // add string
        if(!found) {
          lib_bool_string_values.push_back(bool_str_insts[i]->value);
        }
      }
      // char string processing
      std::vector<CharStringInstruction*> char_str_insts = library->GetCharStringInstructions();
      for(size_t i = 0; i < char_str_insts.size(); ++i) {
        // check for duplicate
        bool found = false;
        for(size_t j = 0; !found && j < lib_char_string_values.size(); ++j) {
          if(char_str_insts[i]->value == lib_char_string_values[j]) {
            found = true;
          }
        }
        // add string
        if(!found) {
          lib_char_string_values.push_back(char_str_insts[i]->value);
        }
      }
      // int string processing
      std::vector<IntStringInstruction*> int_str_insts = library->GetIntStringInstructions();
      for(size_t i = 0; i < int_str_insts.size(); ++i) {
        // check for duplicates
        bool found = false;
        for(size_t j = 0; !found && j < lib_int_string_values.size(); ++j) {
          if(IntStringHolderEqual(int_str_insts[i]->value, lib_int_string_values[j])) {
            found = true;
          }
        }
        // add string
        if(!found) {
          lib_int_string_values.push_back(int_str_insts[i]->value);
        }
      }
      // float string processing
      std::vector<FloatStringInstruction*> float_str_insts = library->GetFloatStringInstructions();
      for(size_t i = 0; i < float_str_insts.size(); ++i) {
        // check for duplicates
        bool found = false;
        for(size_t j = 0; !found && j < lib_float_string_values.size(); ++j) {
          if(FloatStringHolderEqual(float_str_insts[i]->value, lib_float_string_values[j])) {
            found = true;
          }
        }
        // add string
        if(!found) {
          lib_float_string_values.push_back(float_str_insts[i]->value);
        }
      }
    }

    //
    // merge in library strings
    //

    // bool string processing
    for(size_t i = 0; i < lib_bool_string_values.size(); ++i) {
      // check for duplicates
      bool found = false;
      for(size_t j = 0; !found && j < bool_string_values.size(); ++j) {
        if(lib_bool_string_values[i] == bool_string_values[j]) {
          found = true;
        }
      }
      // add string
      if(!found) {
        bool_string_values.push_back(lib_bool_string_values[i]);
      }
    }

    // byte string processing
    for(size_t i = 0; i < lib_byte_string_values.size(); ++i) {
      // check for duplicates
      bool found = false;
      for(size_t j = 0; !found && j < byte_string_values.size(); ++j) {
        if(lib_byte_string_values[i] == byte_string_values[j]) {
          found = true;
        }
      }
      // add string
      if(!found) {
        byte_string_values.push_back(lib_byte_string_values[i]);
      }
    }

    // char string processing
    for(size_t i = 0; i < lib_char_string_values.size(); ++i) {
      // check for duplicates
      bool found = false;
      for(size_t j = 0; !found && j < char_string_values.size(); ++j) {
        if(lib_char_string_values[i] == char_string_values[j]) {
          found = true;
        }
      }
      // add string
      if(!found) {
        char_string_values.push_back(lib_char_string_values[i]);
      }
    }

    // int string processing
    for(size_t i = 0; i < lib_int_string_values.size(); ++i) {
      // check for duplicates
      bool found = false;
      for(size_t j = 0; !found && j < int_string_values.size(); ++j) {
        if(IntStringHolderEqual(lib_int_string_values[i], int_string_values[j])) {
          found = true;
        }
      }
      // add string
      if(!found) {
        int_string_values.push_back(lib_int_string_values[i]);
      }
    }

    // float string processing
    for(size_t i = 0; i < lib_float_string_values.size(); ++i) {
      // check for duplicates
      bool found = false;
      for(size_t j = 0; !found && j < float_string_values.size(); ++j) {
        if(FloatStringHolderEqual(lib_float_string_values[i], float_string_values[j])) {
          found = true;
        }
      }
      // add string
      if(!found) {
        float_string_values.push_back(lib_float_string_values[i]);
      }
    }

    // update indices
    for(size_t i = 0; i < libraries.size(); ++i) {
      Library* library = libraries[i];

      // char string processing
      std::vector<CharStringInstruction*> char_str_insts = library->GetCharStringInstructions();
      for(size_t i = 0; i < char_str_insts.size(); ++i) {
        bool found = false;
        for(size_t j = 0; !found && j < char_string_values.size(); ++j) {
          if(char_str_insts[i]->value == char_string_values[j]) {
            std::vector<LibraryInstr*> instrs = char_str_insts[i]->instrs;
            for(size_t k = 0; k < instrs.size(); ++k) {
              instrs[k]->SetOperand7(j);
            }
            found = true;
          }
        }
#ifdef _DEBUG
        assert(found);
#endif
      }
      // int string processing
      std::vector<IntStringInstruction*> int_str_insts = library->GetIntStringInstructions();
      for(size_t i = 0; i < int_str_insts.size(); ++i) {
        bool found = false;
        for(size_t j = 0; !found && j < int_string_values.size(); ++j) {
          if(IntStringHolderEqual(int_str_insts[i]->value, int_string_values[j])) {
            std::vector<LibraryInstr*> instrs = int_str_insts[i]->instrs;
            for(size_t k = 0; k < instrs.size(); ++k) {
              instrs[k]->SetOperand7(j);
            }
            found = true;
          }
        }
#ifdef _DEBUG
        assert(found);
#endif
      }
      // float string processing
      std::vector<FloatStringInstruction*> float_str_insts = library->GetFloatStringInstructions();
      for(size_t i = 0; i < float_str_insts.size(); ++i) {
        bool found = false;
        for(size_t j = 0; !found && j < float_string_values.size(); ++j) {
          if(FloatStringHolderEqual(float_str_insts[i]->value, float_string_values[j])) {
            std::vector<LibraryInstr*> instrs = float_str_insts[i]->instrs;
            for(size_t k = 0; k < instrs.size(); ++k) {
              instrs[k]->SetOperand7(j);
            }
            found = true;
          }
        }
#ifdef _DEBUG
        assert(found);
#endif
      }
    }
  }
  // set static strings
  imm_program->SetCharStrings(char_string_values);
  imm_program->SetBoolStrings(bool_string_values);
  imm_program->SetByteStrings(byte_string_values);
  imm_program->SetIntStrings(int_string_values);
  imm_program->SetFloatStrings(float_string_values);
}

/****************************
 * Translates bundles
 ****************************/
void IntermediateEmitter::EmitBundles()
{
  // translate program into intermediate form process bundles
  std::vector<std::wstring> bundle_names;
  std::vector<ParsedBundle*> bundles = parsed_program->GetBundles();
  for(size_t i = 0; i < bundles.size(); ++i) {
    parsed_bundle = bundles[i];
    bundle_names.push_back(parsed_bundle->GetName());

    // emit alias
    std::vector<Alias*> aliases = parsed_bundle->GetAliases();
    for(size_t j = 0; j < aliases.size(); ++j) {
      imm_program->AddAliasEncoding(aliases[j]->GetEncodedName());
    }

    // emit enums and consts
    std::vector<Enum*> enums = parsed_bundle->GetEnums();
    for(size_t j = 0; j < enums.size(); ++j) {
      IntermediateEnum* eenum = EmitEnum(enums[j]);
      if(eenum) {
        imm_program->AddEnum(eenum);
      }
    }

    // emit classes
    std::vector<Class*> classes = parsed_bundle->GetClasses();
    for(size_t j = 0; j < classes.size(); ++j) {
      if(is_lib || classes[j]->GetCalled()) {
        IntermediateClass* klass = EmitClass(classes[j]);
        if(klass) {
          imm_program->AddClass(klass);
        }
      }
    }
  }
  imm_program->SetBundleNames(bundle_names);
}

/****************************
 * Translates a enum
 ****************************/
IntermediateEnum* IntermediateEmitter::EmitEnum(Enum* eenum)
{
  cur_line_num = eenum->GetLineNumber();

  IntermediateEnum* imm_eenum = new IntermediateEnum(eenum->GetName(), eenum->GetOffset(), eenum->IsConsts());
  std::map<const std::wstring, EnumItem*>items =  eenum->GetItems();
  // copy items
  std::map<const std::wstring, EnumItem*>::iterator iter;
  for(iter = items.begin(); iter != items.end(); ++iter) {
    imm_eenum->AddItem(new IntermediateEnumItem(iter->second->GetName(), iter->second->GetId()));
  }

  return imm_eenum;
}

/****************************
 * Translates a class
 ****************************/
IntermediateClass* IntermediateEmitter::EmitClass(Class* klass)
{
  cur_line_num = klass->GetLineNumber();
  imm_klass = nullptr;

  current_class = klass;
  current_table = current_class->GetSymbolTable();
  current_method = nullptr;
  current_statement = nullptr;

  // entries
#ifdef _DEBUG
  GetLogger() << L"---------- Intermediate ---------" << std::endl;
  GetLogger() << L"Class variables (class): name=" << klass->GetName() << std::endl;
#endif
  IntermediateDeclarations* cls_entries = new IntermediateDeclarations;
  int cls_space = CalculateEntrySpace(cls_entries, true);

#ifdef _DEBUG
  GetLogger() << L"Class variables (instance): name=" << klass->GetName() << std::endl;
#endif
  IntermediateDeclarations* inst_entries = new IntermediateDeclarations;
  int inst_space = CalculateEntrySpace(inst_entries, false);

  // set parent id
  std::wstring parent_name;
  int pid = -1;
  Class* parent = current_class->GetParent();
  if(parent) {
    pid = parent->GetId();
    parent_name = parent->GetName();
  }
  else {
    LibraryClass* lib_parent = current_class->GetLibraryParent();
    if(lib_parent) {
      pid = lib_parent->GetId();
      parent_name = lib_parent->GetName();
    }
  }

  // process interfaces: ids, and the names a library keeps for the programs that link it.
  // Those names are the resolved, fully qualified ones, not the source's: the source may say
  // 'implements SubwordTokenizer' inside bundle System.NLP, and a program that links the
  // library resolves the name against its OWN uses -- which need not include System.NLP --
  // so the class lost the interface and a cast to it failed at run time.
  std::vector<int> interface_ids;
  std::vector<std::wstring> interface_names;
  std::vector<Class*> interfaces = current_class->GetInterfaces();
  for(size_t i = 0; i < interfaces.size(); ++i) {
    interface_ids.push_back(interfaces[i]->GetId());
    interface_names.push_back(interfaces[i]->GetName());
  }
  std::vector<LibraryClass*> lib_interfaces = current_class->GetLibraryInterfaces();
  for(size_t i = 0; i < lib_interfaces.size(); ++i) {
    interface_ids.push_back(lib_interfaces[i]->GetId());
    interface_names.push_back(lib_interfaces[i]->GetName());
  }
  if(interface_names.empty()) {
    interface_names = current_class->GetInterfaceNames();
  }

  // get short file name
  const std::wstring &file_name = current_class->GetFileName();
  size_t offset = file_name.find_last_of(L"/\\");
  std::wstring short_file_name;
  if(offset == std::wstring::npos) {
    short_file_name = file_name;
  }
  else {
    short_file_name = file_name.substr(offset + 1);
  }

  imm_klass = new IntermediateClass(current_class->GetId(), current_class->GetName(),  pid, parent_name, interface_ids, interface_names,
                                    current_class->IsInterface(), current_class->IsPublic(), current_class->GetGenericStrings(),  current_class->IsVirtual(),
                                    cls_space, inst_space, cls_entries, inst_entries, short_file_name, is_debug);
  imm_klass->SetTypesSlot(current_types_slot);
  // block
  NewBlock();

  // declarations
  std::vector<Statement*> statements = klass->GetStatements();
  for(size_t i = 0; i < statements.size(); ++i) {
    EmitDeclaration(static_cast<Declaration*>(statements[i]));
  }

  // methods
  std::vector<Method*> methods = klass->GetMethods();
  for(size_t i = 0; i < methods.size(); ++i) {
    imm_klass->AddMethod(EmitMethod(methods[i]));
  }

  current_class = nullptr;

  return imm_klass;
}

/****************************
 * Whether a method of a model's class was
 * written by the compiler and not the user.
 * A model is written out as a class: Run
 * holds the user's lines; Model, which makes
 * the model, and the lambda in it that calls
 * Run are glue laid on the line of the
 * header, where a breakpoint stopped in each
 * of them. A lambda in the user's own body is
 * the user's, and keeps its lines: the parser
 * says which text a lambda was read from.
 ****************************/
bool IntermediateEmitter::IsModelGlue(Method* method)
{
  if(!current_class || !current_class->IsModel()) {
    return false;
  }
  if(!method->IsLambda()) {
    return method->GetName() != current_class->GetName() + L":Run";
  }

  return method->IsCompilerWritten();
}

/****************************
 * Translates a method
 ****************************/
IntermediateMethod* IntermediateEmitter::EmitMethod(Method* method)
{
  cur_line_num = method->GetLineNumber();

  current_method = method;
  current_table = current_method->GetSymbolTable();
  active_criticals.clear();
  and_or_stores = 0;
  and_or_type = AND_OR_STORE_NIL;

  // gather information
  IntermediateDeclarations* entries = new IntermediateDeclarations;

#ifdef _DEBUG
  GetLogger() << L"Method variables (local): name=" << method->GetName() << std::endl;
#endif
  int space = CalculateEntrySpace(entries, false);
  if(space > LOCAL_SIZE) {
    const std::wstring error_msg =  current_method->GetFileName() + L':' +
      ToString(current_method->GetLineNumber()) + L": Local space has been exceeded by " +
      ToString(space - LOCAL_SIZE) + L" bytes.";
    throw CompilerFatal(error_msg);
  }

  std::vector<Declaration*> declarations = method->GetDeclarations()->GetDeclarations();
  int num_params = 0;
  for(size_t i = 0; i < declarations.size(); ++i) {
    if(declarations[i]->GetEntry()->GetType()->GetType() == frontend::FUNC_TYPE) {
      num_params += 2;
    }
    else {
      num_params++;
    }
  }
  imm_method = new IntermediateMethod(method->GetId(), method->GetEncodedName(), method->IsVirtual(),
                                      method->HasAndOr(), method->IsLambda(), method->GetEncodedReturn(),
                                      method->GetMethodType(), method->IsNative(), method->IsStatic(),
                                      space, num_params, entries, imm_klass);
  imm_method->SetMcpEntry(method->IsMcpEntry());
  if(method->GetReturn() && (method->GetReturn()->GetType() == frontend::CLASS_TYPE || method->GetReturn()->GetType() == frontend::FUNC_TYPE)) {
    std::wstring rtrn_type_name;
    const instructions::ParamType kind = DeclaredKind(method->GetReturn(), current_class, rtrn_type_name);
    // (a constructor gives an instance of its class as it is, whatever it is called with)
    if(method->GetMethodType() == NEW_PUBLIC_METHOD || method->GetMethodType() == NEW_PRIVATE_METHOD) {
      rtrn_type_name = imm_klass->GetSelfTypeName();
    }
    if(kind == INT_PARM || kind == INT_ARY_PARM) {
      rtrn_type_name = RETURNS_ENUM;
    }
    imm_method->SetReturnTypeName(rtrn_type_name);
  }

  // the parameters' names as written, and which take a default (#1244)
  {
    std::vector<std::wstring> param_names;
    std::vector<bool> param_defaults;
    for(size_t i = 0; i < declarations.size(); ++i) {
      const std::wstring scoped = declarations[i]->GetEntry()->GetName();
      const size_t start = scoped.find_last_of(L':');
      param_names.push_back(start == std::wstring::npos ? scoped : scoped.substr(start + 1));
      param_defaults.push_back(declarations[i]->GetAssignment() != nullptr);
    }
    imm_method->SetParameters(param_names, param_defaults);

    // where the method's own type parameters stand: 'p<i>' a parameter, 'r' the return (#1242)
    std::vector<std::pair<std::wstring, std::wstring> > marks;
    for(size_t i = 0; i < declarations.size(); ++i) {
      declarations[i]->GetEntry()->GetType()->GetMethodGenericMarks(L"p" + std::to_wstring(i), marks);
    }
    if(method->GetReturn()) {
      method->GetReturn()->GetMethodGenericMarks(L"r", marks);
    }
    // (a mark lists the bounds beside the one the name is encoded with: where
    // that is not the first written, Method::SetEncodedBound, every other one)
    if(!method->GetEncodedBounds().empty()) {
      for(size_t i = 0; i < marks.size(); ++i) {
        const std::wstring generic_name = marks[i].second.substr(0, marks[i].second.find(L'&'));
        std::map<std::wstring, size_t>::const_iterator encoded = method->GetEncodedBounds().find(generic_name);
        std::map<std::wstring, std::vector<std::wstring> >::const_iterator bounds = method->GetGenericBounds().find(generic_name);
        if(encoded != method->GetEncodedBounds().end() && bounds != method->GetGenericBounds().end() &&
           encoded->second < bounds->second.size()) {
          std::wstring mark = generic_name;
          for(size_t j = 0; j < bounds->second.size(); ++j) {
            if(j != encoded->second) {
              mark += L'&' + bounds->second[j];
            }
          }
          marks[i].second = std::move(mark);
        }
      }
    }
    // and 'g' for a type parameter that stands in no parameter and not in
    // the return, 'One<T>() ~ Int': nothing else says the method has one, and
    // a reference to it was taken from a library that is refused from source
    for(std::map<std::wstring, std::vector<std::wstring> >::const_iterator bound = method->GetGenericBounds().begin();
        !method->IsLambda() && bound != method->GetGenericBounds().end(); ++bound) {
      bool placed = false;
      for(size_t i = 0; !placed && i < marks.size(); ++i) {
        placed = marks[i].second.substr(0, marks[i].second.find(L'&')) == bound->first;
      }
      if(!placed) {
        marks.push_back(std::make_pair(std::wstring(L"g"), bound->first));
      }
    }
    // and 'x' for a method that casts a value to a type parameter, which the
    // optimizer does not inline (ItermediateOptimizer::CanInlineMethod)
    if(method->HasParameterCast()) {
      marks.push_back(std::make_pair(std::wstring(L"x"), std::wstring(L"cast")));
    }
    imm_method->SetGenericMarks(marks);
  }

  if(!method->IsVirtual()) {
    // block
    NewBlock();

    // declarations
    for(int i = (int)declarations.size() - 1; i >= 0; i--) {
      SymbolEntry* entry = declarations[i]->GetEntry();
      if(!entry->IsSelf()) {
        switch(entry->GetType()->GetType()) {
        case frontend::BOOLEAN_TYPE:
        case frontend::BYTE_TYPE:
        case frontend::CHAR_TYPE:
        case frontend::INT_TYPE:
        case frontend::CLASS_TYPE:
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, STOR_INT_VAR, entry->GetId(), LOCL));
          break;

        case frontend::FLOAT_TYPE:
          if(entry->GetType()->GetDimension() > 0) {
            imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, STOR_INT_VAR, entry->GetId(), LOCL));
          }
          else {
            imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, STOR_FLOAT_VAR, entry->GetId(), LOCL));
          }
          break;

        case frontend::FUNC_TYPE:
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, STOR_FUNC_VAR, entry->GetId(), LOCL));
          break;

        default:
          break;
        }
      }
    }

    // A Byte parameter wraps on entry, as a local does on store (#1176). It is
    // re-stored after the prologue rather than masked inside it: the JIT reads
    // the first num_params instructions as the parameter stores.
    for(size_t i = 0; i < declarations.size(); ++i) {
      SymbolEntry* entry = declarations[i]->GetEntry();
      if(!entry->IsSelf() && IsScalarByte(entry->GetType())) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, LOAD_INT_VAR, entry->GetId(), LOCL));
        EmitByteNarrowing();
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, STOR_INT_VAR, entry->GetId(), LOCL));
      }
    }

    // statements
    bool end_return = false;
    StatementList* statement_list = method->GetStatements();
    if(statement_list) {
      std::vector<Statement*> statements = statement_list->GetStatements();
      for(size_t i = 0; i < statements.size(); ++i) {
        EmitStatement(statements[i]);
      }
      // check to see if the last statement was a return statement
      if(statements.size() > 0 && statements.back()->GetStatementType() == RETURN_STMT) {
        end_return = true;
      }
    }

    // return instance if this is constructor call
    if(!method->IsAlt() && (method->GetMethodType() == NEW_PUBLIC_METHOD ||
          method->GetMethodType() == NEW_PRIVATE_METHOD)) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, LOAD_INST_MEM));
    }

    if(method->IsAlt()) {
      Method* original = method->GetOriginal();
      std::vector<Declaration*> original_params = original->GetDeclarations()->GetDeclarations();

      const int diff_offset = original->HasAndOr() ? 1 : 0;
      for(size_t i = 0; i < original_params.size(); ++i) {
        SymbolEntry* var_entry = original_params[i]->GetEntry();
        // A named-argument forwarder (#1244) takes its parameters in a call's
        // written order, so the original's slots are not its own: load each
        // from the declaration or default assignment that holds it here.
        int var_id = var_entry->GetId() - diff_offset;
        if(method->IsNamedForwarder()) {
          Declaration* forwarded = method->GetForwardedDeclaration(i);
          Assignment* forwarded_default = method->GetForwardedDefault(i);
          SymbolEntry* forwarded_entry = forwarded ? forwarded->GetEntry() :
            (forwarded_default ? forwarded_default->GetVariable()->GetEntry() : nullptr);
          if(forwarded_entry) {
            var_id = forwarded_entry->GetId() - (method->HasAndOr() ? 1 : 0);
          }
        }
        switch(var_entry->GetType()->GetType()) {
        case frontend::BOOLEAN_TYPE:
        case frontend::BYTE_TYPE:
        case frontend::CHAR_TYPE:
        case frontend::INT_TYPE:
        case frontend::CLASS_TYPE:
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, LOAD_INT_VAR, var_id, LOCL));
          break;

        case frontend::FLOAT_TYPE:
          if(var_entry->GetType()->GetDimension() > 0) {
            imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, LOAD_INT_VAR, var_id, LOCL));
          }
          else {
            imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, LOAD_FLOAT_VAR, var_id, LOCL));
          }
          break;

        case frontend::FUNC_TYPE:
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, LOAD_FUNC_VAR, var_id, LOCL));
          break;

        default:
          break;
        }
      }

      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, LOAD_INST_MEM));

      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, LIB_MTHD_CALL, 0, original->GetClass()->GetName(), original->GetEncodedName()));
      }
      else {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, MTHD_CALL, original->GetClass()->GetId(), original->GetId(), 0L));
      }
    }

    // add return statement if one hasn't been added
    if(!end_return) {
      if(method->GetLeaving()) {
        std::vector<Statement*> leavings = method->GetLeaving()->GetStatements()->GetStatements();
        for(size_t i = 0; i < leavings.size(); ++i) {
          EmitStatement(leavings[i]);
        }
      }
      // A method that returns a value and does not end in 'return' ends in a statement
      // every path of which returns, so this return is never reached -- except through
      // a 'try' whose handlers did not match: its end re-raises the error, and the
      // instruction after that is this one. Run or not, it returned with nothing on
      // the operand stack where the caller takes a word, which the loader refuses
      // (docs/SECURITY_MODEL.md). So it returns the type's zero: Nil, 0 or 0.0.
      // (A constructor returns its instance, a forwarder its callee's value, and a
      // library method that ends in a system directive what the directive left.)
      const bool own_value = !method->IsAlt() && method->GetMethodType() != NEW_PUBLIC_METHOD &&
        method->GetMethodType() != NEW_PRIVATE_METHOD && method->GetReturn() &&
        method->GetReturn()->GetType() != frontend::NIL_TYPE && statement_list &&
        statement_list->GetStatements().size() > 0 &&
        statement_list->GetStatements().back()->GetStatementType() != SYSTEM_STMT;
      if(own_value) {
        frontend::Type* rtrn_type = method->GetReturn();
        if(rtrn_type->GetDimension() == 0 && rtrn_type->GetType() == frontend::FLOAT_TYPE) {
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(nullptr), cur_line_num, LOAD_FLOAT_LIT, (FLOAT_VALUE)0.0));
        }
        else if(rtrn_type->GetDimension() == 0 && rtrn_type->GetType() == frontend::FUNC_TYPE) {
          // a function value is two words: its closure, then its id
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(cur_line_num, 0));
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(cur_line_num, 0));
        }
        else {
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(cur_line_num, 0));
        }
      }
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, RTRN));
    }
  }

  ClassifyAndOrTemp();

  // The glue of a model has no line for a debugger to stop on.
  if(IsModelGlue(method)) {
    imm_method->HideLines();
  }

  current_method = nullptr;
  current_table = nullptr;

  return imm_method;
}

/****************************
 * A store to the and/or temporary (local id 0 of a method that has one) of a
 * value whose kind the emitter knows: INT_PARM for a value that is never a
 * reference (a Bool, Int, Char, Byte, enum, or the raw bits of a Float), a
 * reference ParamType for an object or array, AND_OR_STORE_NIL for a Nil, and
 * AND_OR_TEMP_UNKNOWN when it cannot say. Every store that goes through here is
 * counted; ClassifyAndOrTemp compares the count with the stores the method
 * actually holds, so a site that writes the temporary without telling leaves
 * the method unclassified rather than wrongly classified.
 ****************************/
void IntermediateEmitter::EmitAndOrStore(Statement* statement, Expression* expression, InstructionType type, int kind)
{
  if(expression) {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, expression, cur_line_num, type, 0, LOCL));
  }
  else {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, type, 0, LOCL));
  }

  and_or_stores++;
  if(kind == AND_OR_STORE_NIL || and_or_type == IntermediateMethod::AND_OR_TEMP_UNKNOWN) {
    // Nil is the zero every kind can hold; unknown stays unknown
  }
  else if(and_or_type == AND_OR_STORE_NIL) {
    and_or_type = kind;
  }
  else if(and_or_type != kind) {
    // an Int here and an object there, or two kinds of reference: no single
    // declaration fits the temporary
    and_or_type = IntermediateMethod::AND_OR_TEMP_UNKNOWN;
  }
}

/****************************
 * The declaration a value of this type takes in the and/or temporary: INT_PARM
 * for a value that is not a reference, a reference ParamType, AND_OR_STORE_NIL
 * for Nil, or AND_OR_TEMP_UNKNOWN. A class type counts as an object only when
 * the name is found as a class: an enum (an Int) and a class share CLASS_TYPE,
 * and a name that is neither -- a generic's type parameter -- is left unknown
 * rather than guessed.
 ****************************/
int IntermediateEmitter::ReferenceTypeKind(Type* type)
{
  if(!type) {
    return IntermediateMethod::AND_OR_TEMP_UNKNOWN;
  }

  const bool is_array = type->GetDimension() > 0;
  switch(type->GetType()) {
  case frontend::NIL_TYPE:
    return AND_OR_STORE_NIL;

  case frontend::BOOLEAN_TYPE:
  case frontend::BYTE_TYPE:
    return is_array ? BYTE_ARY_PARM : INT_PARM;

  case frontend::CHAR_TYPE:
    return is_array ? CHAR_ARY_PARM : INT_PARM;

  case frontend::INT_TYPE:
    return is_array ? INT_ARY_PARM : INT_PARM;

  case frontend::FLOAT_TYPE:
    // a Float's bits in the temporary are not a reference
    return is_array ? FLOAT_ARY_PARM : INT_PARM;

  case frontend::CLASS_TYPE: {
    const std::wstring name = type->GetName();
    if(SearchProgramClasses(name) || parsed_program->GetLinker()->SearchClassLibraries(name, parsed_program->GetLibUses())) {
      return is_array ? OBJ_ARY_PARM : OBJ_PARM;
    }
    if(IsEnumType(type)) {
      return is_array ? INT_ARY_PARM : INT_PARM;
    }
    return IntermediateMethod::AND_OR_TEMP_UNKNOWN;
  }

  default:
    return IntermediateMethod::AND_OR_TEMP_UNKNOWN;
  }
}

/****************************
 * Whether a class type names an enum or a consts group, whose values are Ints,
 * and not a class (the two share CLASS_TYPE)
 ****************************/
bool IntermediateEmitter::IsEnumType(Type* type)
{
  const std::wstring name = type->GetName();
  if(SearchProgramClasses(name) || parsed_program->GetLinker()->SearchClassLibraries(name, parsed_program->GetLibUses())) {
    return false;
  }

  return SearchProgramEnums(name) || (current_class && SearchProgramEnums(current_class->GetName() + L"#" + name)) ||
    parsed_program->GetLinker()->SearchEnumLibraries(name, parsed_program->GetLibUses());
}

// (an enum's array is made as the Int[] it is declared)
bool IntermediateEmitter::IsEnumArray(Type* type)
{
  std::wstring class_name;
  return type && type->GetType() == frontend::CLASS_TYPE && DeclaredClass(type, current_class, class_name);
}

/****************************
 * What a conditional's branches leave in the and/or temporary (see
 * EmitAndOrStore). The base type is the one AnalyzeConditional computed, with
 * the dimension of the value the branches yield; a cast that would change a
 * value into a reference or back is left unknown.
 ****************************/
int IntermediateEmitter::ConditionalTempKind(Cond* conditional)
{
  if(IsFloatConditional(conditional)) {
    return INT_PARM;
  }

  const int kind = ReferenceTypeKind(conditional->GetBaseType());
  if(kind == IntermediateMethod::AND_OR_TEMP_UNKNOWN) {
    return kind;
  }

  Type* cast_type = conditional->GetCastType();
  if(cast_type && kind != AND_OR_STORE_NIL) {
    const bool is_value = kind == INT_PARM;
    switch(cast_type->GetType()) {
    case frontend::BOOLEAN_TYPE:
    case frontend::BYTE_TYPE:
    case frontend::CHAR_TYPE:
    case frontend::INT_TYPE:
    case frontend::FLOAT_TYPE:
      if(!is_value && cast_type->GetDimension() == 0) {
        return IntermediateMethod::AND_OR_TEMP_UNKNOWN;
      }
      break;

    case frontend::CLASS_TYPE: {
      const int cast_kind = ReferenceTypeKind(cast_type);
      if(cast_kind == IntermediateMethod::AND_OR_TEMP_UNKNOWN || (cast_kind == INT_PARM) != is_value) {
        return IntermediateMethod::AND_OR_TEMP_UNKNOWN;
      }
    }
      break;

    default:
      return IntermediateMethod::AND_OR_TEMP_UNKNOWN;
    }
  }

  return kind;
}

/****************************
 * Records on the method what its and/or temporary holds, for the inliner.
 *
 * The temporary has no declaration: in the method's own frame the collector
 * reads it conservatively (the interpreter) or through a typed spill slot (the
 * JIT). Inlined, it becomes a declared local of the caller, and a declaration
 * has one type. Declared Int -- as every inlined temporary was -- an object a
 * conditional left there was no root: the reference maps typed the word the
 * join loads from it an Int, and a collection while it waited on the operand
 * stack neither marked nor relocated it (gc_inline_conditional_temp.obs).
 *
 * Counted against the stores the method really holds, before any optimization:
 * the Try(), Otherwise() and closure sites write the temporary without saying
 * what they store, and so might a site added later. Any such store leaves the
 * method unknown, which the inliner reads as "do not inline".
 ****************************/
void IntermediateEmitter::ClassifyAndOrTemp()
{
  if(!imm_method || !current_method->HasAndOr()) {
    return;
  }

  int stores = 0;
  std::vector<IntermediateBlock*> blocks = imm_method->GetBlocks();
  for(size_t i = 0; i < blocks.size(); ++i) {
    std::vector<IntermediateInstruction*> instrs = blocks[i]->GetInstructions();
    for(size_t j = 0; j < instrs.size(); ++j) {
      IntermediateInstruction* instr = instrs[j];
      switch(instr->GetType()) {
      case STOR_INT_VAR:
      case COPY_INT_VAR:
      case STOR_FLOAT_VAR:
      case COPY_FLOAT_VAR:
      case STOR_FUNC_VAR:
      case COPY_FUNC_VAR:
        if(instr->GetOperand() == 0 && instr->GetOperand2() == LOCL) {
          stores++;
        }
        break;

      default:
        break;
      }
    }
  }

  if(stores != and_or_stores || and_or_type == IntermediateMethod::AND_OR_TEMP_UNKNOWN) {
    imm_method->SetAndOrTempType(IntermediateMethod::AND_OR_TEMP_UNKNOWN);
  }
  else if(and_or_type == AND_OR_STORE_NIL) {
    // never written, or only ever Nil
    imm_method->SetAndOrTempType(INT_PARM);
  }
  else {
    imm_method->SetAndOrTempType(and_or_type);
  }
}

/****************************
 * Translates a lambda expression
 ****************************/
void IntermediateEmitter::EmitLambda(Lambda* lambda)
{
  long closure_space = 0;
  IntermediateDeclarations* closure_dclrs = new IntermediateDeclarations;
  std::vector<std::pair<SymbolEntry*, SymbolEntry*> > closure_copies = lambda->GetClosures();
  // Closure captures are stored at closure-LOCAL offsets (0-based per lambda),
  // matching the positional GC closure-declaration scan. They were excluded from
  // class-instance numbering, so assign their ids here. Without this, a second
  // capturing lambda inherits class-global ids and its stores overflow the
  // per-lambda closure allocation (heap corruption).
  //
  // An id is a WORD offset, and a function value takes two words (closure_space
  // below, and local numbering in EmitDeclarations). Numbering one per capture
  // put a capture that follows a function value on that value's second word:
  // `\(Int) ~ Int : (x) => f(x) + k` with f captured first overwrote f with k --
  // a crash in every mode, and FEATURES.md's Compose example among the victims.
  int closure_id = 0;
  for(size_t i = 0; i < closure_copies.size(); ++i) {
    closure_copies[i].first->SetId(closure_id);
    closure_id += closure_copies[i].second->GetType()->GetType() == frontend::FUNC_TYPE ? 2 : 1;
  }
  for(size_t i = 0; i < closure_copies.size(); ++i) {
    closure_space += AddDeclaration(closure_copies[i].second, current_class, closure_dclrs);
  }
  closure_space *= sizeof(INT64_VALUE);

  // add closure
  MethodCall* method_call = lambda->GetMethodCall();
  imm_klass->AddClosureDeclarations(lambda->GetMethod()->GetEncodedName(), method_call->GetMethod()->GetId(), closure_dclrs);

  // allocate closure space and copy variables
  if(closure_space > 0) {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, lambda, cur_line_num, NEW_FUNC_INST, closure_space));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, lambda, cur_line_num, STOR_INT_VAR, 0, LOCL));

    for(size_t i = 0; i < closure_copies.size(); ++i) {
      std::pair<SymbolEntry*, SymbolEntry*> copy = closure_copies[i];
      SymbolEntry* var_entry = copy.first;
      SymbolEntry* capture_entry = copy.second;

      // memory context
      MemoryContext mem_context;
      if(capture_entry->IsLocal()) {
        mem_context = LOCL;
      }
      else if(capture_entry->IsStatic()) {
        mem_context = CLS;
      }
      else {
        mem_context = INST;
      }

      if(capture_entry->IsSelf()) {
        // the instance the lambda is created in; there is no field to load from it
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, lambda, cur_line_num, LOAD_INST_MEM));
      }
      else if(mem_context == INST) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, lambda, cur_line_num, LOAD_INST_MEM));
      }
      else if(mem_context == CLS) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, lambda, cur_line_num, LOAD_CLS_MEM));
      }

      switch(capture_entry->IsSelf() ? frontend::VAR_TYPE : capture_entry->GetType()->GetType()) {
      case frontend::BOOLEAN_TYPE:
      case frontend::BYTE_TYPE:
      case frontend::CHAR_TYPE:
      case frontend::INT_TYPE:
      case frontend::CLASS_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, lambda, cur_line_num, LOAD_INT_VAR, capture_entry->GetId(), mem_context));
        break;
      case frontend::FLOAT_TYPE:
        if(capture_entry->GetType()->GetDimension() > 0) {
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, lambda, cur_line_num, LOAD_INT_VAR, capture_entry->GetId(), mem_context));
        }
        else {
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, lambda, cur_line_num, LOAD_FLOAT_VAR, capture_entry->GetId(), mem_context));
        }
        break;
      case frontend::FUNC_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, lambda, cur_line_num, LOAD_FUNC_VAR, capture_entry->GetId(), mem_context));
        break;
      default:
        break;
      }

      // memory context
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, lambda, cur_line_num, LOAD_INT_VAR, 0, LOCL));

      switch(var_entry->GetType()->GetType()) {
      case frontend::BOOLEAN_TYPE:
      case frontend::BYTE_TYPE:
      case frontend::CHAR_TYPE:
      case frontend::INT_TYPE:
      case frontend::CLASS_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, lambda, cur_line_num, STOR_INT_VAR, var_entry->GetId(), INST));
        break;
      case frontend::FLOAT_TYPE:
        if(var_entry->GetType()->GetDimension() > 0) {
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, lambda, cur_line_num, STOR_INT_VAR, var_entry->GetId(), INST));
        }
        else {
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, lambda, cur_line_num, STOR_FLOAT_VAR, var_entry->GetId(), INST));
        }
        break;
      case frontend::FUNC_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, lambda, cur_line_num, STOR_FUNC_VAR, var_entry->GetId(), INST));
        break;
      default:
        break;
      }
    }

    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, lambda, cur_line_num, LOAD_INT_VAR, 0, LOCL));
  }
  // no closures
  else {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, lambda, cur_line_num, 0L));
  }

  EmitMethodCallExpression(method_call, false, true);
}

/****************************
 * Before a level down the tree: see
 * ContextAnalyzer::CheckStack
 ****************************/
static void CheckStack(ParseNode* node)
{
  if(node && StackIsLow()) {
    throw CompilerFatal(node->GetFileName() + L":(" + std::to_wstring(node->GetLineNumber()) + L',' + std::to_wstring(node->GetLinePosition()) + L"): " + STACK_IS_LOW_MESSAGE);
  }
}

/****************************
 * Translates a statement
 ****************************/
void IntermediateEmitter::EmitStatement(Statement* statement)
{
  CheckStack(statement);
  cur_line_num = statement->GetLineNumber();

  current_statement = statement;

  switch(statement->GetStatementType()) {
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
        EmitDeclaration(declarations.top());
        declarations.pop();
      }
    }
    else {
      EmitDeclaration(static_cast<Declaration*>(statement));
    }
  }
    break;

  case METHOD_CALL_STMT:
    EmitMethodCallStatement(static_cast<MethodCall*>(statement));
    break;

  case ADD_ASSIGN_STMT:
    if(static_cast<OperationAssignment*>(statement)->IsStringConcat()) {
      EmitStringConcat(static_cast<OperationAssignment*>(statement));
      new_char_str_count = 0;
    }
    else {
      EmitAssignment(static_cast<Assignment*>(statement));
    }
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
        EmitAssignment(assignments.top());
        assignments.pop();
      }
    }
    else {
      EmitAssignment(assignment);
    }
  }
    break;

  case SUB_ASSIGN_STMT:
  case MUL_ASSIGN_STMT:
  case DIV_ASSIGN_STMT:
    EmitAssignment(static_cast<Assignment*>(statement));
    break;

  case SIMPLE_STMT:
    EmitSimpleStatement(static_cast<SimpleStatement*>(statement));
    break;

  case RETURN_STMT: {
    Expression* expression = static_cast<Return*>(statement)->GetExpression();
    if(expression) {
      EmitExpression(expression);
      // a method declared '~ Byte' returns a wrapped value (#1176)
      Type* rtrn_type = current_method->GetReturn();
      if(rtrn_type && rtrn_type->GetType() == frontend::BYTE_TYPE && rtrn_type->GetDimension() == 0 &&
         !IsByteNarrowed(expression)) {
        EmitByteNarrowing();
      }
    }
    // post statements, all of them (see the end of this function)
    EmitPostStatements();
    // leaving: as for finally, a returned string literal on the stack must not
    // pair with the leaving block's own literals (#1247)
    if(current_method->GetLeaving()) {
      const int saved_char_str_count = new_char_str_count;
      new_char_str_count = 0;
      std::vector<Statement*> leavings = current_method->GetLeaving()->GetStatements()->GetStatements();
      for(size_t i = 0; i < leavings.size(); ++i) {
        EmitStatement(leavings[i]);
      }
      new_char_str_count = saved_char_str_count;
    }
    // early return in constructor must push instance for caller
    if(!expression && (current_method->GetMethodType() == NEW_PUBLIC_METHOD ||
          current_method->GetMethodType() == NEW_PRIVATE_METHOD)) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, LOAD_INST_MEM));
    }
    EmitCriticalUnlocks(0, statement);
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, RTRN));
    new_char_str_count = 0;
  }
    break;

  case IF_STMT:
    EmitIf(static_cast<If*>(statement));
    break;

  case SELECT_STMT:
    EmitSelect(static_cast<Select*>(statement));
    break;

  case DO_WHILE_STMT:
    EmitDoWhile(static_cast<DoWhile*>(statement));
    break;

  case WHILE_STMT:
    EmitWhile(static_cast<While*>(statement));
    break;

  case FOR_STMT:
    EmitFor(static_cast<For*>(statement));
    break;

  case BREAK_STMT: {
    const std::pair<int, int> break_continue_label = break_labels.top();
    EmitCriticalUnlocks(break_critical_depth.top(), statement);
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, JMP, break_continue_label.first, -1));
  }
    break;

  case CONTINUE_STMT: {
    const std::pair<int, int> break_continue_label = break_labels.top();
    EmitCriticalUnlocks(break_critical_depth.top(), statement);
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, JMP, break_continue_label.second, -1));
  }
    break;

  case CRITICAL_STMT:
    EmitCriticalSection(static_cast<CriticalSection*>(statement));
    break;

  case TRY_STMT:
    EmitTry(static_cast<Try*>(statement));
    break;

  case USING_STMT:
    EmitUsing(static_cast<Using*>(statement));
    break;

  case SYSTEM_STMT:
    EmitSystemDirective(static_cast<SystemStatement*>(statement));
    break;

  case LEAVING_STMT:
  case EMPTY_STMT:
    break;

  default:
    throw CompilerFatal(L"internal error");
  }

  // Every postfix update the statement queued runs here. One was emitted per
  // statement: with two in a statement ('k := i++ + j++;') the second stayed
  // queued and ran after the NEXT statement, so that statement still read the
  // old value; left over at the end of a 'match' arm or a method it never ran.
  EmitPostStatements();

  current_statement = nullptr;
}

/****************************
 * Translates a nested method
 * call
 ****************************/
// What the last call of a '?->' chain leaves as the chain's value:
//   GUARDED_REFERENCE  an object or an array, for which Nil (0) means "missing"
//   GUARDED_VALUE      a Bool, Byte, Char, Int or enum value, for which 0 is a
//                      value like any other (#1172)
//   GUARDED_FLOAT      a Float, likewise (0.0), and not an integer word: it
//                      needs a Float temporary to cross the region's labels in
// Only the first two were told apart, and by the declared return type alone,
// so a Float and an enum counted as references: `p?->Floats()[0] ?? -1.0`
// gave -1.0 for an element of 0.0, and an enum's item 0 gave the default too.
int IntermediateEmitter::GuardedResultKind(MethodCall* method_call)
{
  if(!method_call) {
    return GUARDED_REFERENCE;
  }

  Type* rtrn = nullptr;
  if(method_call->GetMethod()) {
    rtrn = method_call->GetMethod()->GetReturn();
  }
  else if(method_call->GetLibraryMethod()) {
    rtrn = method_call->GetLibraryMethod()->GetReturn();
  }

  // an array is a reference, unless the call's result is subscripted
  // ('p?->Items()[0]'): the value is then the element
  if(!rtrn || (rtrn->GetDimension() > 0 && !method_call->GetCallIndices())) {
    return GUARDED_REFERENCE;
  }

  // '->As(..)' on the call converts the word it left (EmitCast)
  Type* cast_type = method_call->GetCastType();
  const bool cast_is_scalar = cast_type && cast_type->GetDimension() == 0;
  switch(rtrn->GetType()) {
  case frontend::BOOLEAN_TYPE:
    return GUARDED_VALUE;

  case frontend::BYTE_TYPE:
  case frontend::CHAR_TYPE:
  case frontend::INT_TYPE:
    return cast_is_scalar && cast_type->GetType() == frontend::FLOAT_TYPE ? GUARDED_FLOAT : GUARDED_VALUE;

  case frontend::FLOAT_TYPE:
    return cast_is_scalar && cast_type->GetType() != frontend::CLASS_TYPE &&
      cast_type->GetType() != frontend::FLOAT_TYPE ? GUARDED_VALUE : GUARDED_FLOAT;

  case frontend::CLASS_TYPE:
    // an enum or consts value is an Int; a class, or a name that cannot be
    // told (a type parameter), is a reference
    return IsEnumType(rtrn) ? GUARDED_VALUE : GUARDED_REFERENCE;

  default:
    return GUARDED_REFERENCE;
  }
}

// true if any link of the chain is Try() or Otherwise() ('?->' and '??' desugar to them)
static bool ChainHasIntrinsic(MethodCall* method_call)
{
  for(MethodCall* link = method_call; link; link = link->GetMethodCall()) {
    if(link->IsTryIntrinsic() || link->IsOtherwiseIntrinsic()) {
      return true;
    }
  }

  return false;
}

// True if the chain's value is the one word a Try() region or an Otherwise()
// leaves: calls after a Try() run inside its region, so only calls after a
// trailing Otherwise() decide the result themselves
static bool ChainEndsInTryResult(MethodCall* method_call)
{
  bool ends_in_intrinsic_result = false;
  bool after_otherwise = false;
  for(MethodCall* link = method_call; link; link = link->GetMethodCall()) {
    if(link->IsTryIntrinsic()) {
      ends_in_intrinsic_result = true;
      after_otherwise = false;
    }
    else if(link->IsOtherwiseIntrinsic()) {
      ends_in_intrinsic_result = true;
      after_otherwise = true;
    }
    else if(after_otherwise) {
      ends_in_intrinsic_result = false;
    }
  }

  return ends_in_intrinsic_result;
}

// Whether the one word such a chain leaves (ChainEndsInTryResult) is a Float:
// its Try() region's last call yields one, which the region keeps as a Float
// with or without a default (EmitTryIntrinsic). A statement that discards the
// word drops it as what it is.
bool IntermediateEmitter::ChainTryResultIsFloat(MethodCall* method_call)
{
  bool in_region = false;
  MethodCall* last_guarded_call = nullptr;
  for(MethodCall* link = method_call; link; link = link->GetMethodCall()) {
    if(link->IsTryIntrinsic()) {
      in_region = true;
      last_guarded_call = nullptr;
    }
    else if(link->IsOtherwiseIntrinsic()) {
      // the default takes the place of the region's value, as the same kind
      in_region = false;
    }
    else if(in_region) {
      last_guarded_call = link;
    }
  }

  return GuardedResultKind(last_guarded_call) == GUARDED_FLOAT;
}

/****************************
 * Translates an expression used as a statement: a receiver that is not a plain
 * call or variable -- a literal, a concatenation, anything in parentheses --
 * with a call chain, `("[" + t + "]")->Size();`. Its value is discarded.
 *
 * The expression emitters drop a discarded value only on some of their paths
 * (a literal receiver's chain did; a parenthesised call's, `(F(k))->Abs();`, and
 * a parenthesised '??', `(t ?? "x")->Size();`, did not, and left the word on the
 * operand stack each time the statement ran). So the value is dropped here,
 * once, and the mark that makes those paths drop it is lifted while the
 * expression is emitted.
 ****************************/
void IntermediateEmitter::EmitSimpleStatement(SimpleStatement* simple)
{
  Expression* expression = simple->GetExpression();
  MethodCall* tail = expression->GetMethodCall();
  while(tail && tail->GetMethodCall()) {
    tail = tail->GetMethodCall();
  }
  if(!tail) {
    EmitExpression(expression);
    return;
  }

  const instructions::MemoryType discarded = tail->GetRougeReturn();
  tail->SetRougeReturn(instructions::NIL_TYPE);
  EmitExpression(expression);
  tail->SetRougeReturn(discarded);

  // a Try() region, or an Otherwise() that ends the chain, leaves one word
  // whatever the last guarded call returns (Nil for one that returns nothing)
  // ('(v?->M())->N();' is a call itself, and starts at the Try())
  MethodCall* chain = expression->GetExpressionType() == METHOD_CALL_EXPR ? static_cast<MethodCall*>(expression) : expression->GetMethodCall();
  if(ChainEndsInTryResult(chain)) {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(simple, cur_line_num,
                                                                               ChainTryResultIsFloat(chain) ? POP_FLOAT : POP_INT));
    return;
  }

  switch(discarded) {
  case instructions::INT_TYPE:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(simple, cur_line_num, POP_INT));
    break;

  case instructions::FLOAT_TYPE:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(simple, cur_line_num, POP_FLOAT));
    break;

  case instructions::FUNC_TYPE:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(simple, cur_line_num, POP_INT));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(simple, cur_line_num, POP_INT));
    break;

  default:
    break;
  }
}

void IntermediateEmitter::EmitMethodCallStatement(MethodCall* method_call)
{
  // find end of nested call
  if(method_call->IsFunctionDefinition()) {
    if(method_call->GetMethod()) {
      if(!method_call->GetMethod()->IsLambda()) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(static_cast<Statement*>(method_call), cur_line_num, 0L));
      }

      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, LIB_FUNC_DEF, -1,
                                                                                   method_call->GetMethod()->GetClass()->GetName(),
                                                                                   method_call->GetMethod()->GetEncodedName()));
      }
      else {
        const INT64_VALUE method_cls_id = PackFunctionValue((int)(method_call->GetMethod()->GetClass()->GetId()), (int)(method_call->GetMethod()->GetId()));
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(static_cast<Statement*>(method_call), cur_line_num, method_cls_id));
      }
    }
    else {
      if(!method_call->GetLibraryMethod()->IsLambda()) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(static_cast<Statement*>(method_call), cur_line_num, 0L));
      }

      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, LIB_FUNC_DEF, -1,
                                                                                   method_call->GetLibraryMethod()->GetLibraryClass()->GetName(),
                                                                                   method_call->GetLibraryMethod()->GetName()));
      }
      else {
        const INT64_VALUE method_cls_id = PackFunctionValue((int)(method_call->GetLibraryMethod()->GetLibraryClass()->GetId()), (int)(method_call->GetLibraryMethod()->GetId()));
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(static_cast<Statement*>(method_call), cur_line_num, method_cls_id));
      }
    }
  }
  else if(method_call->IsFunctionalCall() && !ChainHasIntrinsic(method_call)) {
    MethodCall* tail = method_call;
    while(tail->GetMethodCall()) {
      tail = tail->GetMethodCall();
    }

    // emit parameters for nested call
    MethodCall* temp = tail;
    while(temp) {
      EmitMethodCallParameters(temp);
      // update
      temp = static_cast<MethodCall*>(temp->GetPreviousExpression());
    }

    // Desugared direct FuncRef call `v()`: compute `v->Get()` (leaving the
    // `() ~ R` func value on the stack) and materialize it into the functional
    // temp, so the LOAD_FUNC_VAR + DYN_MTHD_CALL below work unchanged.
    MethodCall* func_ref_unwrap = method_call->GetFuncRefUnwrap();
    if(func_ref_unwrap) {
      EmitMethodCall(func_ref_unwrap, true);
      SymbolEntry* tmp_entry = method_call->GetFunctionalEntry();
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, STOR_FUNC_VAR, tmp_entry->GetId(), LOCL));
    }

    // emit function variable
    MemoryContext mem_context;
    SymbolEntry* entry = method_call->GetFunctionalEntry();
    if(entry->IsLocal()) {
      mem_context = LOCL;
    }
    else if(entry->IsStatic()) {
      mem_context = CLS;
    }
    else {
      mem_context = INST;
    }

    // emit the correct self variable
    if(mem_context == INST) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, LOAD_INST_MEM));
    }
    else if(mem_context == CLS) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, LOAD_CLS_MEM));
    }
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, LOAD_FUNC_VAR, entry->GetId(), mem_context));

    // Determine the func-ref's ACTUAL return type for the DYN_MTHD_CALL operand2.
    // GetRougeReturn() is only set for standalone calls (it stays NIL in
    // assignment / return / expression context), but the JIT relies on operand2
    // to marshal the call result; a wrong NIL there underflows the JIT working
    // stack. The interpreter ignores operand2, so this is safe for it. The POP
    // (result-discard) logic below stays keyed on GetRougeReturn() unchanged.
    instructions::MemoryType dyn_rtrn = instructions::NIL_TYPE;
    Type* dyn_fret = entry->GetType() ? entry->GetType()->GetFunctionReturn() : nullptr;
    if(dyn_fret && dyn_fret->GetType() != frontend::NIL_TYPE) {
      if(dyn_fret->GetDimension() > 0) {
        dyn_rtrn = instructions::INT_TYPE;
      }
      else {
        switch(dyn_fret->GetType()) {
        case frontend::BOOLEAN_TYPE:
        case frontend::BYTE_TYPE:
        case frontend::CHAR_TYPE:
        case frontend::INT_TYPE:
        case frontend::CLASS_TYPE:
          dyn_rtrn = instructions::INT_TYPE;
          break;
        case frontend::FLOAT_TYPE:
          dyn_rtrn = instructions::FLOAT_TYPE;
          break;
        case frontend::FUNC_TYPE:
          dyn_rtrn = instructions::FUNC_TYPE;
          break;
        default:
          break;
        }
      }
    }

    // emit dynamic call (operand2 = real return type so the JIT can marshal it)
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, DYN_MTHD_CALL, entry->GetType()->GetFunctionParameterCount(), dyn_rtrn));
    // its subscript and cast, 'f()[1]->PrintLine();', as in EmitMethodCallExpression
    EmitCallIndices(method_call);
    EmitCast(method_call);
    // 'f()->As(C)', and an unwritten conversion: 'k : Kid := f()'
    if(IsOwnClassCast(method_call)) {
      EmitClassCast(method_call);
    }

    // discard the result for standalone calls (rogue return is only set then)
    if(!method_call->GetMethodCall()) {
      switch(method_call->GetRougeReturn()) {
      case instructions::INT_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, POP_INT));
        break;
      case instructions::FLOAT_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, POP_FLOAT));
        break;
      case instructions::FUNC_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, POP_INT));
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, POP_INT));
        break;
      default:
        break;
      }
    }

    // check nesting
    Type* nested_type = entry->GetType();
    if(nested_type->GetType() == frontend::FUNC_TYPE) {
      nested_type = nested_type->GetFunctionReturn();
    }
    bool is_nested = method_call->GetMethodCall() && nested_type->GetType() == CLASS_TYPE &&
      (nested_type->GetDimension() == 0 || method_call->GetCallIndices()) && !method_call->GetTypeOf() &&
      !SearchProgramEnums(nested_type->GetName()) && !parsed_program->GetLinker()->SearchEnumLibraries(nested_type->GetName(), parsed_program->GetLibUses());

    // emit nested method calls
    method_call = method_call->GetMethodCall();
    while(method_call) {
      EmitMethodCall(method_call, is_nested);
      // subscript on the call result: GetItems()[0]
      EmitCallIndices(method_call);
      EmitCast(method_call);

      // pop return value if not used
      if(!method_call->GetMethodCall()) {
        switch(method_call->GetRougeReturn()) {
        case instructions::INT_TYPE:
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, POP_INT));
          break;

        case instructions::FLOAT_TYPE:
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, POP_FLOAT));
          break;

        case instructions::FUNC_TYPE:
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, POP_INT));
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, POP_INT));
          break;

        default:
          break;
        }
      }
      // next call
      if(method_call->GetMethod()) {
        Method* method = method_call->GetMethod();
        if(method->GetReturn()->GetType() == CLASS_TYPE && !CastsToScalar(method_call)) {
          bool is_enum = parsed_program->GetLinker()->SearchEnumLibraries(method->GetReturn()->GetName(), parsed_program->GetLibUses()) ||
            SearchProgramEnums(method->GetReturn()->GetName());
          if(!is_enum) {
            is_nested = true;
          }
          else {
            is_nested = false;
          }
        }
        else {
          is_nested = false;
        }
      }
      else if(method_call->GetLibraryMethod()) {
        LibraryMethod* lib_method = method_call->GetLibraryMethod();
        if(lib_method->GetReturn()->GetType() == CLASS_TYPE && !CastsToScalar(method_call)) {
          bool is_enum = parsed_program->GetLinker()->SearchEnumLibraries(lib_method->GetReturn()->GetName(), parsed_program->GetLibUses()) ||
            SearchProgramEnums(lib_method->GetReturn()->GetName());
          if(!is_enum) {
            is_nested = true;
          }
          else {
            is_nested = false;
          }
        }
        else {
          is_nested = false;
        }
      }
      else {
        is_nested = FunctionValueReturnsObject(method_call);
      }
      method_call = method_call->GetMethodCall();
    }
  }
  else if(ChainHasIntrinsic(method_call)) {
    // `t?->Show();` as a statement. This path emitted each link as a plain
    // call and never opened the Try() region, so Try() went out as an ordinary
    // call on @self -- Nil in a function -- and the program died with a Nil
    // dereference (#1113). The expression path handles Try(); emit the chain
    // there and drop the one word its region leaves.
    EmitExpression(static_cast<Expression*>(method_call));
    MethodCall* tail = method_call;
    while(tail->GetMethodCall()) {
      tail = tail->GetMethodCall();
    }
    if(ChainEndsInTryResult(method_call)) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num,
                                                                                 ChainTryResultIsFloat(method_call) ? POP_FLOAT : POP_INT));
    }
    else {
      switch(tail->GetRougeReturn()) {
      case instructions::INT_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, POP_INT));
        break;

      case instructions::FLOAT_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, POP_FLOAT));
        break;

      case instructions::FUNC_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, POP_INT));
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, POP_INT));
        break;

      default:
        break;
      }
    }
  }
  else {
    MethodCall* tail = method_call;
    while(tail->GetMethodCall()) {
      tail = tail->GetMethodCall();
    }

    // emit parameters for nested call
    MethodCall* temp = tail;
    while(temp) {
      EmitMethodCallParameters(temp);
      // update
      temp = static_cast<MethodCall*>(temp->GetPreviousExpression());
    }

    // emit method calls
    bool is_nested = false;
    do {
      EmitMethodCall(method_call, is_nested);
      // subscript on the call result: GetItems()[0]
      EmitCallIndices(method_call);
      EmitCast(method_call);

      // pop return value if not used
      if(!method_call->GetMethodCall()) {
        switch(method_call->GetRougeReturn()) {
        case instructions::INT_TYPE:
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, POP_INT));
          break;

        case instructions::FLOAT_TYPE:
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, POP_FLOAT));
          break;

        case instructions::FUNC_TYPE:
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, POP_INT));
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, POP_INT));
          break;

        default:
          break;
        }
      }

      // next call
      if(method_call->GetMethod()) {
        Method* method = method_call->GetMethod();
        if(method->GetReturn()->GetType() == CLASS_TYPE && !CastsToScalar(method_call)) {
          bool is_enum = parsed_program->GetLinker()->SearchEnumLibraries(method->GetReturn()->GetName(), parsed_program->GetLibUses()) ||
            SearchProgramEnums(method->GetReturn()->GetName());
          if(!is_enum) {
            is_nested = true;
          }
          else {
            is_nested = false;
          }
        }
        else {
          is_nested = false;
        }
      }
      else if(method_call->GetLibraryMethod()) {
        LibraryMethod* lib_method = method_call->GetLibraryMethod();
        if(lib_method->GetReturn()->GetType() == CLASS_TYPE && !CastsToScalar(method_call)) {
          bool is_enum = parsed_program->GetLinker()->SearchEnumLibraries(lib_method->GetReturn()->GetName(), parsed_program->GetLibUses()) ||
            SearchProgramEnums(lib_method->GetReturn()->GetName());
          if(!is_enum) {
            is_nested = true;
          }
          else {
            is_nested = false;
          }
        }
        else {
          is_nested = false;
        }
      }
      else {
        is_nested = FunctionValueReturnsObject(method_call);
      }

      // class cast
      if(CastsCallResult(method_call)) {
        EmitClassCast(method_call);
      }

      // update
      method_call = method_call->GetMethodCall();
    }
    while(method_call);
  }
}

/****************************
 * Translates a system
 * directive. Only used in
 * bootstrap.
 ****************************/
void IntermediateEmitter::EmitSystemDirective(SystemStatement* statement)
{
  cur_line_num = statement->GetLineNumber();

  switch(statement->GetId()) {


    //----------- copy instructions -----------
  case CPY_BYTE_ARY:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 1, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 2, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 3, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 4, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, CPY_BYTE_ARY));
    break;

  case CPY_CHAR_ARY:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 1, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 2, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 3, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 4, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, CPY_CHAR_ARY));
    break;

  case CPY_INT_ARY:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 1, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 2, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 3, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 4, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, CPY_INT_ARY));
    break;

  case CPY_FLOAT_ARY:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 1, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 2, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 3, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 4, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, CPY_FLOAT_ARY));
    break;

  case instructions::ZERO_BYTE_ARY:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, ZERO_BYTE_ARY));
    break;

  case instructions::ZERO_CHAR_ARY:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, ZERO_CHAR_ARY));
    break;

  case instructions::ZERO_INT_ARY:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, ZERO_INT_ARY));
    break;

  case instructions::ZERO_FLOAT_ARY:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, ZERO_FLOAT_ARY));
    break;

    //----------- math instructions -----------
  case instructions::S2I:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INST_MEM));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 0, INST));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, S2I));
    break;

  case instructions::S2F:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INST_MEM));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 0, INST));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, S2F));
    break;

  case instructions::I2S:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 1, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 2, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, I2S));
    break;

  case instructions::F2S:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 1, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, F2S));
    break;

  case instructions::LOAD_INST_UID:
    // an ID the collector cannot change: the address was one, and moved with the object
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INST_MEM));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, instructions::INST_STABLE_ID));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 2L));
    break;

  case instructions::LOAD_ARY_SIZE:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_ARY_SIZE));
    break;

  case instructions::FLOR_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, FLOR_FLOAT));
    break;

  case instructions::CEIL_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, CEIL_FLOAT));
    break;

  case instructions::TRUNC_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRUNC_FLOAT));
    break;

  case instructions::SQRT_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, SQRT_FLOAT));
    break;

  case instructions::GAMMA_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, GAMMA_FLOAT));
    break;

  case instructions::NAN_INT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, NAN_INT));
    break;

  case instructions::INF_INT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, INF_INT));
    break;

  case instructions::NEG_INF_INT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, NEG_INF_INT));
    break;

  case instructions::NAN_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, NAN_FLOAT));
    break;

  case instructions::INF_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, INF_FLOAT));
    break;

  case instructions::NEG_INF_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, NEG_INF_FLOAT));
    break;

  case instructions::SIN_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, SIN_FLOAT));
    break;

  case instructions::COS_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, COS_FLOAT));
    break;

  case instructions::TAN_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TAN_FLOAT));
    break;

  case instructions::ASIN_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, ASIN_FLOAT));
    break;

  case instructions::ACOS_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, ACOS_FLOAT));
    break;

  case instructions::ATAN_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, ATAN_FLOAT));
    break;

  case instructions::LOG2_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOG2_FLOAT));
    break;

  case instructions::CBRT_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, CBRT_FLOAT));
    break;

  case instructions::ATAN2_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 1, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, ATAN2_FLOAT));
    break;

  case instructions::ACOSH_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, ACOSH_FLOAT));
    break;

  case instructions::ASINH_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, ASINH_FLOAT));
    break;

  case instructions::ATANH_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, ATANH_FLOAT));
    break;

  case instructions::COSH_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, COSH_FLOAT));
    break;

  case instructions::SINH_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, SINH_FLOAT));
    break;

  case instructions::TANH_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TANH_FLOAT));
    break;

  case instructions::MOD_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 1, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, MOD_FLOAT));
    break;

  case instructions::LOG_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOG_FLOAT));
    break;

  case instructions::ROUND_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, ROUND_FLOAT));
    break;

  case instructions::EXP_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, EXP_FLOAT));
    break;

  case instructions::LOG10_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOG10_FLOAT));
    break;

  case instructions::RAND_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, RAND_FLOAT));
    break;

  case instructions::POW_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, 1, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, POW_FLOAT));
    break;

  case ASYNC_MTHD_CALL:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, ASYNC_MTHD_CALL, -1, 1L, -1L));
    break;

  case EXT_LIB_LOAD:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, EXT_LIB_LOAD));
    break;

  case EXT_LIB_UNLOAD:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, EXT_LIB_UNLOAD));
    break;

  case EXT_LIB_FUNC_CALL:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, EXT_LIB_FUNC_CALL));
    break;

  case THREAD_MUTEX:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, THREAD_MUTEX));
    break;

  case THREAD_JOIN:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, THREAD_JOIN));
    break;

  case THREAD_SLEEP:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, THREAD_SLEEP));
    break;

  case CRITICAL_START:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, CRITICAL_START));
    break;

  case CRITICAL_END:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, CRITICAL_END));
    break;

    /////////////////////////////////////////
    // -------------- traps -------------- //
    /////////////////////////////////////////




















    // -------------- standard i/o --------------





    // -------------- standard error i/o --------------




    //----------- ip socket methods -----------
  case instructions::SOCK_TCP_HOST_NAME: {
    // copy and create Char[]
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, (256 + 1)));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, NEW_CHAR_ARY, 1L));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, instructions::SOCK_TCP_HOST_NAME));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP_RTRN, 2L));
#ifdef _SYSTEM
    if(string_cls_id < 0) {
      Class* klass = SearchProgramClasses(L"System.String");
#ifdef _DEBUG
      assert(klass);
#endif
      string_cls_id = klass->GetId();
    }
#endif

    // create 'System.String' instance
    if(is_lib) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LIB_NEW_OBJ_INST, L"System.String"));
    }
    else {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, NEW_OBJ_INST, (long)string_cls_id));
    }
    // note: method ID is position dependent
    if(is_lib) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LIB_MTHD_CALL, 0,
                                                                                 L"System.String", L"System.String:New:c*,"));
    }
    else {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, MTHD_CALL, string_cls_id, 2L, 0L));
    }

  }
    break;
















    //----------- secure ip socket methods -----------











    //----------- DTLS socket methods -----------

    //----------- socket option methods -----------

    //----------- HTTP/2 methods -----------

  case instructions::HTTP2_REQUEST:
    // Http2Request pops: body(top), content_type, path, verb, instance(bottom)
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INST_MEM));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 0, LOCL)); // verb
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 1, LOCL)); // path
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 3, LOCL)); // content_type
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 2, LOCL)); // body
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, instructions::HTTP2_REQUEST));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 6L));
    break;

  case instructions::HTTP2_REQUEST_HDRS:
    // Http2Request pops: body(top), content_type, path, verb, instance(bottom)
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INST_MEM));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 0, LOCL)); // verb
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 1, LOCL)); // path
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 3, LOCL)); // content_type
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 2, LOCL)); // body
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 4, LOCL)); // headers
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, instructions::HTTP2_REQUEST_HDRS));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 7L));
    break;

    //----------- HTTP/3 methods -----------

  case instructions::HTTP3_REQUEST:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INST_MEM));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 0, LOCL)); // verb
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 1, LOCL)); // path
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 3, LOCL)); // content_type
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 2, LOCL)); // body
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, instructions::HTTP3_REQUEST));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 6L));
    break;

  case instructions::HTTP3_REQUEST_HDRS:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INST_MEM));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 0, LOCL)); // verb
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 1, LOCL)); // path
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 3, LOCL)); // content_type
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 2, LOCL)); // body
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 4, LOCL)); // headers
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, instructions::HTTP3_REQUEST_HDRS));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 7L));
    break;



























































    //----------- serialization methods -----------
  case SERL_CHAR:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, SERL_CHAR));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 1L));
    break;

  case SERL_INT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, SERL_INT));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 1L));
    break;

  case SERL_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, SERL_FLOAT));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 1L));
    break;

  case SERL_OBJ_INST:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, SERL_OBJ_INST));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 1L));
    break;

  case SERL_BYTE_ARY:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, SERL_BYTE_ARY));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 1L));
    break;

  case SERL_CHAR_ARY:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, SERL_CHAR_ARY));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 1L));
    break;

  case SERL_INT_ARY:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, SERL_INT_ARY));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 1L));
    break;

  case SERL_OBJ_ARY:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, SERL_OBJ_ARY));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 1L));
    break;

  case SERL_FLOAT_ARY:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, SERL_FLOAT_ARY));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 1L));
    break;

  case DESERL_CHAR:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, DESERL_CHAR));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 1L));
    break;

  case DESERL_INT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, DESERL_INT));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 1L));
    break;

  case DESERL_FLOAT:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, DESERL_FLOAT));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 1L));
    break;

  case DESERL_OBJ_INST:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, DESERL_OBJ_INST));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 1L));
    break;

  case DESERL_BYTE_ARY:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, DESERL_BYTE_ARY));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 1L));
    break;

  case DESERL_CHAR_ARY:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, DESERL_CHAR_ARY));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 1L));
    break;

  case DESERL_INT_ARY:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, DESERL_INT_ARY));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 1L));
    break;

  case DESERL_OBJ_ARY:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, DESERL_OBJ_ARY));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 1L));
    break;

  case DESERL_FLOAT_ARY:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, DESERL_FLOAT_ARY));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 1L));
    break;

    //----------- compression methods -----------




    //----------- file methods -----------








    //----------- file functions -----------











    //----------- pipe functions -----------

    //----------- directory functions -----------

  case SET_SIGNAL:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 1, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, instructions::SET_SIGNAL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 3L));
    break;

  case RAISE_SIGNAL:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, 0, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, instructions::RAISE_SIGNAL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRAP, 2L));
    break;

  default: {
    // The traps whose emitted code is a plain list of loads, the trap id and a TRAP: the
    // shape is stated in core/shared/trap_table.h (see the column notes there) and written
    // here, so a new trap of that kind needs no case. A trap with an unusual shape is
    // marked CUSTOM in the table and has its own case above.
    struct TrapShape {
      INT64_VALUE id;
      const char* words;
      bool returns;
    };
    static const TrapShape trap_shapes[] = {
#define OBJK_EMIT_TRAP(name, shape) { instructions::name, shape, false },
#define OBJK_EMIT_RTRN(name, shape) { instructions::name, shape, true },
#define OBJK_EMIT_CUSTOM(name, shape)
#define OBJK_EMIT_NONE(name, shape)
#define OBJK_TRAP(name, kw, emit, shape) OBJK_EMIT_##emit(name, shape)
#include "../shared/trap_table.h"
#undef OBJK_EMIT_TRAP
#undef OBJK_EMIT_RTRN
#undef OBJK_EMIT_CUSTOM
#undef OBJK_EMIT_NONE
    };

    for(const TrapShape& trap : trap_shapes) {
      if(trap.id != statement->GetId()) {
        continue;
      }

      long local_id = 0;
      long words = 1;
      for(const char* word = trap.words; *word; ++word, ++words) {
        switch(*word) {
        case 'S':
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INST_MEM));
          break;

        case 'i':
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, local_id++, LOCL));
          break;

        case 'f':
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_FLOAT_VAR, local_id++, LOCL));
          break;

        case '0':
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, 0));
          break;

        default:
          throw CompilerFatal(statement->GetFileName() + L':' + ToString(statement->GetLineNumber()) +
                              L": internal error: bad word in the trap table's shape for system directive " +
                              ToString(static_cast<int>(statement->GetId())));
        }
      }
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(statement, cur_line_num, trap.id));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, trap.returns ? TRAP_RTRN : TRAP, words));
      return;
    }

    // A directive the parser accepts but nothing here emits compiled to no
    // code at all: the method ran with nothing on its operand stack and
    // returned whatever lay there. All 18 SOCK_DTLS_* traps were dead that way
    // from the day they were added. Refuse to produce such code.
    throw CompilerFatal(statement->GetFileName() + L':' + ToString(statement->GetLineNumber()) +
                        L": internal error: no code emitted for system directive " +
                        ToString(static_cast<int>(statement->GetId())));
  }
  }
}

/****************************
 * Emits every postfix update ('i++', 'i--') that is waiting.
 *
 * An update is queued when its variable is read and emitted later, so the
 * expression it is written in sees the value from before it. 'Later' has to be
 * a point the program reaches whenever it read the variable: a subject that is
 * dispatched on emits its updates here, before control divides. Left in the
 * queue, an update went into whichever branch was emitted next and ran only
 * when that branch did (`match i++ { 0 => .., 1 => .. }` incremented for 0 and
 * for no other value). An update written in an operand that only one path
 * evaluates waits behind a flag instead (DeferConditionalOperand).
 *
 * The updates are assignments: they leave the operand stack as they found it,
 * so a value the expression has already pushed stays where it is.
 ****************************/
void IntermediateEmitter::EmitPostStatements()
{
  while(!post_statements.empty()) {
    PostUpdate post_update = post_statements.front();
    post_statements.pop();
    EmitPostUpdate(post_update);
  }
}

void IntermediateEmitter::EmitPostUpdate(PostUpdate &post_update)
{
  if(post_update.update) {
    // the element that was read: its subscripts are the ones evaluated then
    Variable* target = post_update.update->GetVariable();
    if(post_update.has_index_capture) {
      index_captures[target] = post_update.index_capture;
    }
    EmitAssignment(post_update.update);
    if(post_update.has_index_capture) {
      EndIndexCapture(target);
    }
    return;
  }

  // the updates of an operand one path evaluates: skipped unless it was
  const long skip_label = ++conditional_label;
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, cur_line_num, LOAD_INT_VAR, post_update.flag_id, LOCL));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, cur_line_num, JMP, skip_label, 0L));
  // An update can queue one of its own (the 'k++' of 'a[k++]++'). It belongs
  // to the same operand, so it is emitted before the skip label, not left for
  // the statement's queue.
  PostUpdateQueue outer_post_statements;
  outer_post_statements.swap(post_statements);
  for(size_t i = 0; i < post_update.guarded.size(); ++i) {
    EmitPostUpdate(post_update.guarded[i]);
  }
  EmitPostStatements();
  post_statements.swap(outer_post_statements);
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, cur_line_num, LBL, skip_label));
  ReleasePostFlag(post_update.flag_id);
}

/****************************
 * Gives back the flag of a deferred update that has been emitted: nothing
 * reads it after that, and the next operand that needs a flag takes it, so a
 * method needs as many as it has pending at once, not one per operand.
 *
 * Not while a conditional operand is open, though. An operand whose flag is set
 * where it STARTS (DeferConditionalOperand's 'evaluated_mark') learns that it
 * needs one only when it ends, and must not take a flag that something inside
 * it used meanwhile: in `(a & ((match (t ? i++ : 5) { .. }) + j++ > 0)) ? ..`
 * the second operand of '&' took the flag the match's subject had just given
 * back, and the subject's own clearing of it, which runs after the operand has
 * set it, made the operand's j++ depend on t. Such flags wait until the
 * outermost operand has closed and chosen its own.
 ****************************/
void IntermediateEmitter::ReleasePostFlag(long flag_id)
{
  if(open_conditional_operands > 0) {
    held_post_flags.push_back(flag_id);
  }
  else {
    free_post_flags.push_back(flag_id);
  }
}

/****************************
 * Brackets an operand that only one path evaluates: an arm of '?:', the
 * default of '??', the second operand of '&' or '|', the arguments and the
 * subscript of a '?->' call. Its postfix updates belong to that path. Left in
 * the statement's queue they ran at the end of the statement whether the
 * operand had been evaluated or not: `current ?? IntRef->New(i++)` incremented
 * i for a non-Nil 'current'.
 *
 * Begin sets aside what the statement has queued so far (those run on every
 * path, at its end). DeferConditionalOperand puts the statement's own back and
 * queues the operand's behind them, as one entry that runs only if the operand
 * was evaluated.
 *
 * So an update still takes effect at the END of its statement, as one written
 * outside such an operand does. Emitting it with the operand instead (as
 * v2026.11.4 did for a while before its release) changed what the rest of the
 * statement saw: `i := take ? i++ : 0` assigned the old i over the update and
 * lost it, and `r?->Take(@i++)` ran Take with @i already updated, where
 * `r->Take(@i++)` runs it with the old one.
 *
 * Whether the operand was evaluated is kept in a hidden Int local: cleared at
 * 'split_mark', a point every path through the statement passes before the
 * paths divide, and set at 'evaluated_mark' -- by default here, the end of the
 * operand; a caller whose operand ends in a jump gives its start. Both are
 * instruction counts (imm_block->GetSize()) taken as the code was emitted: the
 * stores are inserted there afterwards, because only now is it known that the
 * operand queued an update at all, and an operand that queues none (nearly
 * every one) must cost nothing.
 ****************************/
void IntermediateEmitter::BeginConditionalOperand(PostUpdateQueue &outer_post_statements)
{
  outer_post_statements.swap(post_statements);
  open_conditional_operands++;
}

void IntermediateEmitter::DeferConditionalOperand(PostUpdateQueue &outer_post_statements, size_t split_mark, size_t evaluated_mark)
{
  open_conditional_operands--;
  if(post_statements.empty()) {
    post_statements.swap(outer_post_statements);
  }
  else {
    DeferPostStatements(outer_post_statements, split_mark, evaluated_mark);
  }

  // the flags given back inside the outermost operand can be taken again
  // (ReleasePostFlag)
  if(open_conditional_operands == 0) {
    free_post_flags.insert(free_post_flags.end(), held_post_flags.begin(), held_post_flags.end());
    held_post_flags.clear();
  }
}

void IntermediateEmitter::DeferPostStatements(PostUpdateQueue &outer_post_statements, size_t split_mark, size_t evaluated_mark)
{
  PostUpdate deferred;
  if(free_post_flags.empty()) {
    deferred.flag_id = NewHiddenLocal(INT_PARM, L"#post_update#");
  }
  else {
    deferred.flag_id = free_post_flags.back();
    free_post_flags.pop_back();
  }
  while(!post_statements.empty()) {
    deferred.guarded.push_back(post_statements.front());
    post_statements.pop();
  }

  // evaluated: the later position first, so that the earlier one stays valid
  std::vector<IntermediateInstruction*> evaluated;
  evaluated.push_back(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, cur_line_num, 1L));
  evaluated.push_back(IntermediateFactory::Instance()->MakeInstruction(current_statement, cur_line_num, STOR_INT_VAR, deferred.flag_id, LOCL));
  imm_block->InsertInstructions(evaluated_mark == END_OF_OPERAND ? (size_t)imm_block->GetSize() : evaluated_mark, evaluated);

  std::vector<IntermediateInstruction*> not_evaluated;
  not_evaluated.push_back(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, cur_line_num, 0L));
  not_evaluated.push_back(IntermediateFactory::Instance()->MakeInstruction(current_statement, cur_line_num, STOR_INT_VAR, deferred.flag_id, LOCL));
  imm_block->InsertInstructions(split_mark, not_evaluated);

  post_statements.swap(outer_post_statements);
  post_statements.push(deferred);
}

/****************************
 * An indexed target that is read and then written -- 'a[i] += v', '++a[i]' and
 * 'a[i]++' -- names ONE element: the array that holds it and its subscripts
 * are evaluated once, and the write goes where the read came from. The read
 * and the write were each emitted from the same expressions:
 *
 *   - `v := a[k++]++;` read a[0], queued 'k += 1' and then the element's own
 *     update, and at the end of the statement that update emitted 'a[k]' again
 *     with k already 1: a[1] was incremented, a[0] never. The same for any
 *     subscript that another update of the statement changes
 *     (`a[k]++ + k++`), in a branch of '?:', in a condition, in arguments.
 *   - `a[F()] += 5;` and `a[F()]++;` called F twice, `v := ++a[F()];` and
 *     `v := a[F()]++;` three times.
 *   - `v := Take(@a[0]++, Replace());`, where Replace assigns another array to
 *     @a: the read came from the old array and the update, emitted from '@a'
 *     again at the end of the statement, went to the new one. The same for a
 *     row of a jagged array that the statement replaces.
 *
 * Begin marks the target. The first time its element is wanted
 * (EmitCapturedElement) the subscripts are evaluated into hidden Int locals,
 * and the array into a hidden array local when the write comes later or the
 * array is a row; after that the element is loaded and stored through those
 * locals. End gives the locals back.
 *
 * 'is_deferred': the write comes at the end of the statement (a postfix
 * update), so anything the statement does lies between it and the read: every
 * such target is marked and its array is kept. Otherwise only the operation
 * lies between them, and a target whose subscripts read the same both times --
 * names, literals, arithmetic on them, by far the most common -- is not
 * marked: it is emitted twice as it always was.
 *
 * Returns false, and marks nothing, when the target needs no local or is
 * marked already (by the read that holds this write's element).
 ****************************/
bool IntermediateEmitter::BeginIndexCapture(Variable* variable, bool is_deferred)
{
  ExpressionList* indices = variable->GetIndices();
  if(!indices || index_captures.find(variable) != index_captures.end()) {
    return false;
  }

  std::vector<ExpressionList*> groups = variable->GetChainedIndices();
  const bool is_jagged = !groups.empty();
  groups.push_back(indices);
  bool needed = is_deferred;
  for(size_t i = 0; !needed && i < groups.size(); ++i) {
    const std::vector<Expression*> expressions = groups[i]->GetExpressions();
    for(size_t j = 0; !needed && j < expressions.size(); ++j) {
      needed = !IsRepeatableIndex(expressions[j]);
    }
  }
  if(!needed) {
    return false;
  }

  IndexCapture capture;
  capture.keeps_array = is_deferred || is_jagged;
  index_captures[variable] = std::move(capture);
  return true;
}

void IntermediateEmitter::EndIndexCapture(Variable* variable)
{
  std::map<Variable*, IndexCapture>::iterator found = index_captures.find(variable);
  if(found == index_captures.end()) {
    return;
  }

  free_index_temps.insert(free_index_temps.end(), found->second.temps.begin(), found->second.temps.end());
  if(found->second.array_temp > -1) {
    FreeArrayTemp(found->second.array_temp);
  }
  index_captures.erase(found);
}

/****************************
 * Whether a subscript emitted twice in a row gives the same value twice and
 * does nothing else: a literal, a variable, an element of an array with such
 * subscripts, an enum item, or arithmetic on those. A call does not (it may
 * return something else, and it runs twice), nor does a variable with a '++'
 * or '--' of its own.
 ****************************/
bool IntermediateEmitter::IsRepeatableIndex(Expression* expression)
{
  if(!expression) {
    return false;
  }

  switch(expression->GetExpressionType()) {
  case INT_LIT_EXPR:
  case CHAR_LIT_EXPR:
    return !expression->GetMethodCall();

  case VAR_EXPR: {
    Variable* variable = static_cast<Variable*>(expression);
    if(variable->GetMethodCall() || variable->GetPreStatement() || variable->GetPostStatement() ||
       !variable->GetChainedIndices().empty()) {
      return false;
    }
    if(variable->GetIndices()) {
      const std::vector<Expression*> expressions = variable->GetIndices()->GetExpressions();
      for(size_t i = 0; i < expressions.size(); ++i) {
        if(!IsRepeatableIndex(expressions[i])) {
          return false;
        }
      }
    }
    return true;
  }

  case METHOD_CALL_EXPR: {
    MethodCall* method_call = static_cast<MethodCall*>(expression);
    return method_call->GetCallType() == ENUM_CALL && !method_call->GetMethodCall();
  }

  case ADD_EXPR:
  case SUB_EXPR:
  case MUL_EXPR:
  case DIV_EXPR:
  case MOD_EXPR:
  case SHL_EXPR:
  case SHR_EXPR:
  case BIT_AND_EXPR:
  case BIT_OR_EXPR:
  case BIT_XOR_EXPR: {
    CalculatedExpression* calculated = static_cast<CalculatedExpression*>(expression);
    return !calculated->GetMethodCall() && IsRepeatableIndex(calculated->GetLeft()) && IsRepeatableIndex(calculated->GetRight());
  }

  default:
    return false;
  }
}

/****************************
 * The array variable itself: an array's address, from the frame, the instance
 * or the class.
 ****************************/
void IntermediateEmitter::EmitArrayVariable(Variable* variable, MemoryContext mem_context)
{
  if(mem_context == INST) {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_INST_MEM));
    if(variable->GetLambdaSelf()) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_INT_VAR, variable->GetLambdaSelf()->GetId(), INST));
    }
  }
  else if(mem_context == CLS) {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_CLS_MEM));
  }
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_INT_VAR, variable->GetId(), mem_context));
}

/****************************
 * Evaluates a marked target (BeginIndexCapture), once: afterwards its element
 * is the one the hidden locals name. In the order the program is written:
 *
 *   a[S]             S, then 'a'
 *   rows[S0][S1]     S0, then 'rows', and the row is taken; then S1
 *
 * so each array is read when its own subscripts have been evaluated, and a row
 * is settled before the next subscripts run. That is the order a statement
 * that assigns to the element has (the parser reads the row into a local
 * first, ParseVariableOperation). The value form evaluated every subscript
 * first, last group first: `v := rows[F()][G()];` called G before F, and
 * `v := ++rows[First()][ReplaceRow()];` incremented the row ReplaceRow had
 * just put there where `rows[First()][ReplaceRow()] += 1;` incremented the
 * row that was there before.
 ****************************/
void IntermediateEmitter::ResolveCapturedTarget(Variable* variable, MemoryContext mem_context)
{
  if(index_captures[variable].is_resolved) {
    return;
  }

  // the subscripts may hold targets of their own, which take and give back
  // locals while they are emitted: this one's are taken after each
  const std::vector<ExpressionList*> chained = variable->GetChainedIndices();
  const std::vector<frontend::Type*> chained_types = variable->GetChainedTypes();
  long array_temp = -1;
  if(!chained.empty()) {
    EmitIndices(variable->GetIndices());
    EmitArrayVariable(variable, mem_context);
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_INT_ARY_ELM,
                                                                               (long)variable->GetIndices()->GetExpressions().size(), mem_context));
    // (a chained type is that of the row its subscripts index)
    array_temp = NewArrayTemp(chained_types.empty() ? variable->GetBaseType() : chained_types[0], chained_types.empty());
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, STOR_INT_VAR, array_temp, LOCL));
    for(size_t k = 0; k + 1 < chained.size(); ++k) {
      EmitIndices(chained[k]);
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_INT_VAR, array_temp, LOCL));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num,
                                                                                 k < chained_types.size() ? ElementInstruction(chained_types[k], true) : LOAD_INT_ARY_ELM,
                                                                                 (long)chained[k]->GetExpressions().size(), LOCL));
      FreeArrayTemp(array_temp);
      array_temp = NewArrayTemp(k + 1 < chained_types.size() ? chained_types[k + 1] : variable->GetBaseType(), k + 1 >= chained_types.size());
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, STOR_INT_VAR, array_temp, LOCL));
    }
  }

  const std::vector<Expression*> expressions = (chained.empty() ? variable->GetIndices() : chained.back())->GetExpressions();
  std::vector<long> temps;
  for(size_t i = 0; i < expressions.size(); ++i) {
    EmitExpression(expressions[i]);
    long temp;
    if(free_index_temps.empty()) {
      temp = NewHiddenLocal(INT_PARM, L"#index#");
    }
    else {
      temp = free_index_temps.back();
      free_index_temps.pop_back();
    }
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, STOR_INT_VAR, temp, LOCL));
    temps.push_back(temp);
  }

  if(chained.empty() && index_captures[variable].keeps_array) {
    EmitArrayVariable(variable, mem_context);
    array_temp = NewArrayTemp(variable->GetEntry()->GetType(), false);
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, STOR_INT_VAR, array_temp, LOCL));
  }

  IndexCapture &capture = index_captures[variable];
  capture.temps = std::move(temps);
  capture.array_temp = array_temp;
  capture.is_resolved = true;
}

// A hidden local for an array: one of 'type', or, for a row of a jagged array, one
// whose elements are of 'type'
long IntermediateEmitter::NewArrayTemp(Type* type, bool is_element)
{
  Type* array_type = TypeFactory::Instance()->MakeType(type);
  ArrayTempType temp_type(OBJ_ARY_PARM, L"");
  if(!is_element || array_type->GetDimension() == 0) {
    if(is_element) {
      array_type->SetDimension(1);
    }
    temp_type.first = DeclaredKind(array_type, current_class, temp_type.second);
  }

  std::vector<long> &free_temps = free_array_temps[temp_type];
  if(free_temps.empty()) {
    const long temp = NewHiddenLocal(temp_type.first, L"#array#", temp_type.second);
    array_temp_types[temp] = std::move(temp_type);
    return temp;
  }

  const long temp = free_temps.back();
  free_temps.pop_back();
  return temp;
}

void IntermediateEmitter::FreeArrayTemp(long temp)
{
  free_array_temps[array_temp_types[temp]].push_back(temp);
}

/****************************
 * Loads, or stores the value on the stack into, the element of a marked
 * target.
 ****************************/
void IntermediateEmitter::EmitCapturedElement(Variable* variable, MemoryContext mem_context, bool is_load)
{
  ResolveCapturedTarget(variable, mem_context);

  const IndexCapture capture = index_captures[variable];
  for(size_t i = 0; i < capture.temps.size(); ++i) {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_INT_VAR, capture.temps[i], LOCL));
  }
  if(capture.array_temp > -1) {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_INT_VAR, capture.array_temp, LOCL));
  }
  else {
    EmitArrayVariable(variable, mem_context);
  }

  const std::vector<frontend::Type*> chained_types = variable->GetChainedTypes();
  frontend::Type* element_type = variable->GetChainedIndices().empty() || chained_types.empty() ? variable->GetBaseType() : chained_types.back();
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, ElementInstruction(element_type, is_load),
                                                                             (long)capture.temps.size(), capture.array_temp > -1 ? LOCL : mem_context));
}

/****************************
 * Adds a local to the method being emitted, after the ones its symbol table
 * declares, and returns its id. For what only the emitter knows it needs: the
 * analyzer has numbered and sized the declared locals already (EmitMethod).
 ****************************/
long IntermediateEmitter::NewHiddenLocal(instructions::ParamType kind, const std::wstring &label, const std::wstring &type_name)
{
  const int words = kind == FUNC_PARM ? 2 : 1;
  const int space = imm_method->GetSpace() + words * (int)sizeof(INT64_VALUE);
  if(space > LOCAL_SIZE) {
    throw CompilerFatal(current_method->GetFileName() + L':' + ToString(current_method->GetLineNumber()) +
                        L": Local space has been exceeded by " + ToString(space - LOCAL_SIZE) + L" bytes.");
  }
  imm_method->SetSpace(space);
  imm_method->GetEntries()->AddParameter(new IntermediateDeclaration(current_method->GetName() + L':' + label +
                                                                     ToString(hidden_local_count++), kind, false, type_name));
  const long id = next_local_id;
  next_local_id += words;

  return id;
}

/****************************
 * Translates an 'select' statement
 ****************************/
void IntermediateEmitter::EmitSelect(Select* select_stmt)
{
  cur_line_num = select_stmt->GetLineNumber();

  const size_t n = select_stmt->GetLabelStatements().size();
  if(n == 1) {
    // get statement and value
    std::map<INT64_VALUE, StatementList*> label_statements = select_stmt->GetLabelStatements();
    std::map<INT64_VALUE, StatementList*>::iterator iter = label_statements.begin();
    INT64_VALUE value = iter->first;
    StatementList* statement_list = iter->second;

    // set labels
    long end_label = ++unconditional_label;
    long other_label = 0;
    if(select_stmt->GetOther()) {
      other_label = ++conditional_label;
    }

    // emit code
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(select_stmt, cur_line_num, value));
    EmitExpression(select_stmt->GetAssignment()->GetExpression());
    // the subject's 'i++' runs before the test, on the way to every arm
    EmitPostStatements();
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(select_stmt, cur_line_num, EQL_INT));
    if(select_stmt->GetOther()) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(select_stmt, cur_line_num, JMP, other_label, false));
    }
    else {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(select_stmt, cur_line_num, JMP, end_label, false));
    }

    // label statements
    std::vector<Statement*> statements = statement_list->GetStatements();
    for(size_t i = 0; i < statements.size(); ++i) {
      EmitStatement(statements[i]);
    }
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(select_stmt, cur_line_num, JMP, end_label, -1));

    // other statements
    if(select_stmt->GetOther()) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(select_stmt, cur_line_num, LBL, other_label));
      StatementList* statement_list = select_stmt->GetOther();
      std::vector<Statement*> statements = statement_list->GetStatements();
      for(size_t i = 0; i < statements.size(); ++i) {
        EmitStatement(statements[i]);
      }
    }
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(select_stmt, cur_line_num, LBL, end_label));
  }
  else if(IsIntegerSelect(select_stmt) && IsDenseInt(select_stmt)) {
    EmitSelectJumpTable(select_stmt);
  }
  else {
    SelectArrayTree tree(select_stmt, this);
    tree.Emit();
  }
}

bool IntermediateEmitter::IsIntegerSelect(Select* select_stmt)
{
  const auto& labels = select_stmt->GetLabelStatements();
  const INT64_VALUE min_val = labels.begin()->first;
  const INT64_VALUE max_val = labels.rbegin()->first;
  return min_val >= (INT64_VALUE)INT32_MIN && max_val <= (INT64_VALUE)INT32_MAX;
}

bool IntermediateEmitter::IsDenseInt(Select* select_stmt)
{
  const auto& labels = select_stmt->GetLabelStatements();
  const size_t n = labels.size();
  const INT64_VALUE min_val = labels.begin()->first;
  const INT64_VALUE max_val = labels.rbegin()->first;
  if(max_val < min_val) return false;
  const INT64_VALUE range = max_val - min_val + 1;
  if(range <= 0 || range > 65536LL) return false;
  return range <= (INT64_VALUE)(2 * n);
}

void IntermediateEmitter::EmitSelectJumpTable(Select* select_stmt)
{
  cur_line_num = select_stmt->GetLineNumber();
  const auto& label_stmts = select_stmt->GetLabelStatements();

  // assign a target label to each case; labels that share an arm
  // ('label 0: label 1: { .. }', '0 | 1 => ..') share its target
  std::map<INT64_VALUE, long> value_to_label;
  std::map<StatementList*, long> arm_labels;
  for(const auto& entry : label_stmts) {
    std::map<StatementList*, long>::iterator arm = arm_labels.find(entry.second);
    if(arm == arm_labels.end()) {
      arm = arm_labels.insert(std::pair<StatementList*, long>(entry.second, ++conditional_label)).first;
    }
    value_to_label[entry.first] = arm->second;
  }
  long default_label = ++conditional_label;
  long end_label = ++unconditional_label;

  const INT64_VALUE min_val = label_stmts.begin()->first;
  const INT64_VALUE max_val = label_stmts.rbegin()->first;
  const long range = (long)(max_val - min_val + 1);

  // evaluate select expression; result consumed by JMP_TABLE
  EmitExpression(select_stmt->GetAssignment()->GetExpression());
  // the subject's 'i++' runs before the dispatch, on the way to every arm
  EmitPostStatements();

  // JMP_TABLE header: base(min_val), range, default_label
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(
    select_stmt, cur_line_num, JMP_TABLE, (long)min_val, range, default_label));

  // one slot per value in [min_val..max_val], pointing to case label or default
  for(long offset = 0; offset < range; ++offset) {
    INT64_VALUE val = min_val + (INT64_VALUE)offset;
    auto it = value_to_label.find(val);
    long slot_target = (it != value_to_label.end()) ? it->second : default_label;
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(
      select_stmt, cur_line_num, JMP_TABLE_SLOT, slot_target));
  }

  // case bodies: a shared arm once, at the first of its labels (emitting it per
  // label left every copy but the first without the arm's postfix updates, see
  // SelectArrayTree::Emit)
  std::set<StatementList*> emitted_arms;
  for(const auto& entry : label_stmts) {
    if(!emitted_arms.insert(entry.second).second) {
      continue;
    }
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(
      select_stmt, cur_line_num, LBL, value_to_label[entry.first]));
    for(Statement* stmt : entry.second->GetStatements()) {
      EmitStatement(stmt);
    }
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(
      select_stmt, cur_line_num, JMP, end_label, -1));
  }

  // default (other) block
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(
    select_stmt, cur_line_num, LBL, default_label));
  if(select_stmt->GetOther()) {
    for(Statement* stmt : select_stmt->GetOther()->GetStatements()) {
      EmitStatement(stmt);
    }
  }
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(
    select_stmt, cur_line_num, JMP, end_label, -1));

  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(
    select_stmt, cur_line_num, LBL, end_label));
}

/****************************
 * Translates a 'do/while' statement
 ****************************/
void IntermediateEmitter::EmitDoWhile(DoWhile* do_while_stmt)
{
  cur_line_num = do_while_stmt->GetLineNumber();

  // continue label
  const long unconditional_continue = ++unconditional_label;
  const long break_label = ++unconditional_label;
  break_labels.push(std::pair<int, int>(break_label, unconditional_continue));
  break_critical_depth.push(active_criticals.size());

  // conditional expression
  const long conditional = ++conditional_label;
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(do_while_stmt, cur_line_num, LBL, conditional));

  // statements
  std::vector<Statement*> do_while_statements = do_while_stmt->GetStatements()->GetStatements();
  for(size_t i = 0; i < do_while_statements.size(); ++i) {
    EmitStatement(do_while_statements[i]);
  }

  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(do_while_stmt, cur_line_num, LBL, unconditional_continue));

  // conditional: back to the top while it holds
  //
  // A postfix update in the condition ('while(n-- > 0)') runs between the test
  // and the jump, on the way round and on the way out (EmitConditionBranch).
  // v2026.9.1 emitted it after the loop's break label instead, outside the
  // loop: 'n' never changed between rounds and the loop never ended
  // (core_do_while_post_op.obs).
  EmitConditionBranch(do_while_stmt->GetExpression(), conditional, true);

  std::pair<int, int> break_continue_label = break_labels.top();
  break_labels.pop();
  break_critical_depth.pop();
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(do_while_stmt, cur_line_num, LBL, (long)break_continue_label.first));
}

/****************************
 * Emits the test of an 'if', 'while', 'for' or 'do/while': a jump to
 * 'target_label' taken when 'expression' is 'jump_if_true'.
 *
 * A postfix update in such a condition ('while(i++ < n)') takes effect every
 * time the condition is tested, between the test and the jump. So the block
 * or loop body reads the updated value, the update has also been made when a
 * loop's test fails and the loop is left, an operand that '&' or '|' skips
 * makes none, and the second operand of '&' or '|' reads what the first one
 * updated (EmitBranch emits each operand's updates before that operand's own
 * jump).
 *
 * Until v2026.11.4 a 'while' or 'for' left its updates queued across the jump
 * and the body's first statement emitted them (the end of an empty body). The
 * first statement of the body read the value from before the update, leaving
 * the loop skipped the update, and an operand that was skipped made it anyway.
 * A 'do/while' evaluated its condition as a value, which made every update
 * after the whole condition: the second operand of '&' read the old value.
 ****************************/
void IntermediateEmitter::EmitConditionBranch(Expression* expression, long target_label, bool jump_if_true)
{
  // restored, not cleared: a condition can hold another statement's condition
  // (a lambda's body)
  const bool outer_branch_emits = branch_emits_post_statements;
  branch_emits_post_statements = true;
  EmitBranch(expression, target_label, jump_if_true);
  branch_emits_post_statements = outer_branch_emits;
}

/****************************
 * Translates a 'while' statement
 ****************************/
void IntermediateEmitter::EmitWhile(While* while_stmt)
{
  cur_line_num = while_stmt->GetLineNumber();

  // conditional expression
  const long unconditional = ++unconditional_label;
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(while_stmt, cur_line_num, LBL, unconditional));

  const int break_label = ++conditional_label;
  break_labels.push(std::pair<int, int>(break_label, unconditional));
  break_critical_depth.push(active_criticals.size());
  EmitConditionBranch(while_stmt->GetExpression(), break_label, false);

  // statements
  std::vector<Statement*> while_statements = while_stmt->GetStatements()->GetStatements();
  for(size_t i = 0; i < while_statements.size(); ++i) {
    EmitStatement(while_statements[i]);
  }

  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(while_stmt, cur_line_num, JMP, unconditional, -1));

  std::pair<int, int> break_continue_label = break_labels.top();
  break_labels.pop();
  break_critical_depth.pop();
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(while_stmt, cur_line_num, LBL, (long)break_continue_label.first));
}

/****************************
 * Translates an 'for' statement
 ****************************/
void IntermediateEmitter::EmitFor(For* for_stmt)
{
  cur_line_num = for_stmt->GetLineNumber();

  //
  // TODO: error handling
  //

  if(for_stmt->IsRange()) {
    CalculatedExpression* calc_expr = static_cast<CalculatedExpression*>(for_stmt->GetExpression());
    Expression* right_expr = calc_expr->GetRight();

    bool is_float = false;
    long range_id = -1;
    if(right_expr->GetExpressionType() == VAR_EXPR) {
      Variable* variable = static_cast<Variable*>(right_expr);
      variable->SetId(variable->GetEntry()->GetId());
      EmitVariable(variable);
      // a captured range is held in its own frame local (see AnalyzeFor); a local
      // range variable has no holder and is its own slot, as before (#866)
      range_id = for_stmt->GetRangeEntry() ? for_stmt->GetRangeEntry()->GetId() : variable->GetId();

      if(variable->GetEntry()) {
        const std::wstring range_type_name = variable->GetEntry()->GetType()->GetName();
        is_float = range_type_name == L"System.FloatRange";
      }
    }
    else if(right_expr->GetExpressionType() == METHOD_CALL_EXPR) {
      // load pre-condition
      MethodCall* mthd_call = static_cast<MethodCall*>(right_expr);
      EmitMethodCallParameters(mthd_call);
      EmitMethodCall(mthd_call, false);
      range_id = for_stmt->GetRangeEntry()->GetId();

      if(mthd_call->GetLibraryMethod() && mthd_call->GetLibraryMethod()->GetLibraryClass()) {
        LibraryClass* bar = mthd_call->GetLibraryMethod()->GetLibraryClass();
        const std::wstring range_type_name = bar->GetName();
        is_float = range_type_name == L"System.FloatRange";
      }
    }

    // 'FloatRange'
    if(is_float) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, STOR_INT_VAR, range_id, LOCL));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LOAD_INT_VAR, range_id, LOCL));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LOAD_FLOAT_VAR, 0, INST));
      Declaration* dclr_stmt = (static_cast<Declaration*>(for_stmt->GetPreStatements()->GetStatements().front()));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, STOR_FLOAT_VAR, dclr_stmt->GetEntry()->GetId(), LOCL));

      // 0
      long unconditional = ++unconditional_label;
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LBL, unconditional));

      // 1
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LOAD_INT_VAR, range_id, LOCL));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LOAD_FLOAT_VAR, 1, INST));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LOAD_FLOAT_VAR, dclr_stmt->GetEntry()->GetId(), LOCL));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LES_FLOAT));

      // 2
      const long break_label = ++conditional_label;
      const long unconditional_continue = ++unconditional_label;
      break_labels.push(std::pair<int, int>(break_label, unconditional_continue));
      break_critical_depth.push(active_criticals.size());
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, JMP, break_label, false));

      // 3
      std::vector<Statement*> for_statements = for_stmt->GetStatements()->GetStatements();
      for(size_t i = 0; i < for_statements.size(); ++i) {
        EmitStatement(for_statements[i]);
      }

      // 4
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LBL, unconditional_continue));

      // 5
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LOAD_INT_VAR, range_id, LOCL));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LOAD_FLOAT_VAR, 2, INST));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LOAD_FLOAT_VAR, dclr_stmt->GetEntry()->GetId(), LOCL));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, ADD_FLOAT));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, STOR_FLOAT_VAR, dclr_stmt->GetEntry()->GetId(), LOCL));

      // 6
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, JMP, unconditional, -1));
      std::pair<int, int> break_continue_label = break_labels.top();
      break_labels.pop();
      break_critical_depth.pop();
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LBL, (long)break_continue_label.first));
    }
    // 'CharRange' and 'IntRange'
    else {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, STOR_INT_VAR, range_id, LOCL));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LOAD_INT_VAR, range_id, LOCL));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LOAD_INT_VAR, 0, INST));
      Declaration* dclr_stmt = (static_cast<Declaration*>(for_stmt->GetPreStatements()->GetStatements().front()));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, STOR_INT_VAR, dclr_stmt->GetEntry()->GetId(), LOCL));

      // 0
      long unconditional = ++unconditional_label;
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LBL, unconditional));

      // 1
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LOAD_INT_VAR, range_id, LOCL));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LOAD_INT_VAR, 1, INST));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LOAD_INT_VAR, dclr_stmt->GetEntry()->GetId(), LOCL));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LES_INT));

      // 2
      const long break_label = ++conditional_label;
      const long unconditional_continue = ++unconditional_label;
      break_labels.push(std::pair<int, int>(break_label, unconditional_continue));
      break_critical_depth.push(active_criticals.size());
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, JMP, break_label, false));

      // 3
      std::vector<Statement*> for_statements = for_stmt->GetStatements()->GetStatements();
      for(size_t i = 0; i < for_statements.size(); ++i) {
        EmitStatement(for_statements[i]);
      }

      // 4
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LBL, unconditional_continue));

      // 5
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LOAD_INT_VAR, range_id, LOCL));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LOAD_INT_VAR, 2, INST));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LOAD_INT_VAR, dclr_stmt->GetEntry()->GetId(), LOCL));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, ADD_INT));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, STOR_INT_VAR, dclr_stmt->GetEntry()->GetId(), LOCL));

      // 6
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, JMP, unconditional, -1));
      std::pair<int, int> break_continue_label = break_labels.top();
      break_labels.pop();
      break_critical_depth.pop();
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LBL, (long)break_continue_label.first));
    }
#ifdef _DEBUG
    assert(range_id > -1);
#endif
  }
  // declared values
  else {
    std::vector<Statement*> pre_statements = for_stmt->GetPreStatements()->GetStatements();
    for(size_t i = 0; i < pre_statements.size(); ++i) {
      EmitStatement(pre_statements[i]);
    }

    // conditional expression
    long unconditional = ++unconditional_label;
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LBL, unconditional));

    // break and continue
    const long break_label = ++conditional_label;
    const long unconditional_continue = ++unconditional_label;
    break_labels.push(std::pair<int, int>(break_label, unconditional_continue));
    break_critical_depth.push(active_criticals.size());
    EmitConditionBranch(for_stmt->GetExpression(), break_label, false);

    // statements
    std::vector<Statement*> for_statements = for_stmt->GetStatements()->GetStatements();
    for(size_t i = 0; i < for_statements.size(); ++i) {
      EmitStatement(for_statements[i]);
    }

    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LBL, unconditional_continue));

    // update statement
    std::vector<Statement*> update_statements = for_stmt->GetUpdateStatements()->GetStatements();
    for(size_t i = 0; i < update_statements.size(); ++i) {
      EmitStatement(update_statements[i]);
    }

    // conditional jump
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, JMP, unconditional, -1));

    std::pair<int, int> break_continue_label = break_labels.top();
    break_labels.pop();
    break_critical_depth.pop();
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(for_stmt, cur_line_num, LBL, (long)break_continue_label.first));
  }
}

/****************************
 * Translates an 'if' statement
 ****************************/
void IntermediateEmitter::EmitIf(If* if_stmt)
{
  cur_line_num = static_cast<Statement*>(if_stmt)->GetLineNumber();

  long end_label = ++unconditional_label;
  EmitIf(if_stmt, ++conditional_label, static_cast<int>(end_label));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(if_stmt, cur_line_num, LBL, end_label));
}

void IntermediateEmitter::EmitIf(If* if_stmt, int next_label, int end_label)
{
  if(if_stmt) {
    // expression
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(if_stmt, cur_line_num, LBL, (long)next_label));
    // the condition branches to the next arm (or the end) when false
    //
    // A postfix update in the condition runs before that branch, on the way to
    // either side. It used to stay queued across the jump and was emitted by
    // the first statement of the 'if' block, so it ran only when the condition
    // held: 'if(i++ = 5) { .. } else { .. }' left i unchanged on the 'else'
    // side, and after an 'else if' that tested 'i++' again.
    long conditional = ++conditional_label;
    if(if_stmt->GetNext() || if_stmt->GetElseStatements()) {
      EmitConditionBranch(if_stmt->GetExpression(), conditional, false);
    }
    else {
      EmitConditionBranch(if_stmt->GetExpression(), end_label, false);
    }

    // statements
    std::vector<Statement*> if_statements = if_stmt->GetIfStatements()->GetStatements();
    for(size_t i = 0; i < if_statements.size(); ++i) {
      EmitStatement(if_statements[i]);
    }
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(if_stmt, cur_line_num, JMP, end_label, -1));

    // edge case for empty 'if' statements
    if(if_statements.size() == 0 && !if_stmt->GetNext()) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(if_stmt, cur_line_num, POP_INT));
    }

    // if-else
    if(if_stmt->GetNext()) {
      EmitIf(if_stmt->GetNext(), static_cast<int>(conditional), end_label);
    }
    // else
    if(if_stmt->GetElseStatements()) {
      // label
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(if_stmt, cur_line_num, LBL, conditional));
      // statements
      std::vector<Statement*> else_statements = if_stmt->GetElseStatements()->GetStatements();
      for(size_t i = 0; i < else_statements.size(); ++i) {
        EmitStatement(else_statements[i]);
      }
    }
  }
}

/****************************
 * Translates critical section
 ****************************/
void IntermediateEmitter::EmitCriticalSection(CriticalSection* critical_stmt)
{
  cur_line_num = critical_stmt->GetLineNumber();

  StatementList* statement_list = critical_stmt->GetStatements();
  std::vector<Statement*> statements = statement_list->GetStatements();

  // The variable is read once. The mutex it names is kept in a local of the section's
  // own and that one is released: the body may give the variable another mutex, or
  // Nil, and the one taken then stayed held for ever
  EmitVariable(critical_stmt->GetVariable());
  const long lock_local = NewHiddenLocal(OBJ_PARM, L"#critical#", L"System.Concurrency.ThreadMutex");
  critical_stmt->SetLockLocal(lock_local);
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(critical_stmt, cur_line_num, STOR_INT_VAR, lock_local, LOCL));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(critical_stmt, cur_line_num, LOAD_INT_VAR, lock_local, LOCL));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(critical_stmt, cur_line_num, CRITICAL_START));

  active_criticals.push_back(critical_stmt);
  for(size_t i = 0; i < statements.size(); ++i) {
    EmitStatement(statements[i]);
  }
  active_criticals.pop_back();

  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(critical_stmt, cur_line_num, LOAD_INT_VAR, critical_stmt->GetLockLocal(), LOCL));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(critical_stmt, cur_line_num, CRITICAL_END));
}

/****************************
 * Releases the critical() sections a jump leaves, innermost first. Only the
 * fall-through exit of a critical section emitted CRITICAL_END, so `return`
 * inside one never unlocked: the next caller deadlocked on POSIX's
 * non-recursive mutex, and on Windows the re-entrant CRITICAL_SECTION stayed
 * held against every other thread (#1117). `break` and `continue` leave the
 * sections opened inside their loop. The mutex is only loaded and popped, so a
 * return value already on the stack is untouched.
 ****************************/
void IntermediateEmitter::EmitCriticalUnlocks(size_t keep_depth, Statement* statement)
{
  for(size_t i = active_criticals.size(); i > keep_depth; --i) {
    Statement* active = active_criticals[i - 1];
    if(active->GetStatementType() == TRY_STMT) {
      // a jump out of a try block closes its open region, then runs its
      // finally block (#1247); the analyzer keeps a finally block from jumping
      Try* try_stmt = static_cast<Try*>(active);
      if(try_stmt->GetEmitPhase() < 2) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRY_END));
      }
      if(try_stmt->GetFinally()) {
        const int phase = try_stmt->GetEmitPhase();
        try_stmt->SetEmitPhase(2);
        // a returned string literal is on the stack: it is not the first of a
        // pair the finally block's own literals would swap with
        const int saved_char_str_count = new_char_str_count;
        new_char_str_count = 0;
        std::vector<Statement*> finally_stmts = try_stmt->GetFinally()->GetStatements();
        for(size_t j = 0; j < finally_stmts.size(); ++j) {
          EmitStatement(finally_stmts[j]);
        }
        new_char_str_count = saved_char_str_count;
        try_stmt->SetEmitPhase(phase);
      }
    }
    else if(active->GetStatementType() == USING_STMT) {
      // a jump out of a 'using' body leaves its try region, then closes the
      // resource; a returned value is on the stack and stays there
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, TRY_END));
      const int saved_char_str_count = new_char_str_count;
      new_char_str_count = 0;
      std::vector<Statement*> close_stmts = static_cast<Using*>(active)->GetClose()->GetStatements();
      for(size_t j = 0; j < close_stmts.size(); ++j) {
        EmitStatement(close_stmts[j]);
      }
      new_char_str_count = saved_char_str_count;
    }
    else {
      CriticalSection* critical_stmt = static_cast<CriticalSection*>(active);
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, LOAD_INT_VAR, critical_stmt->GetLockLocal(), LOCL));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(statement, cur_line_num, CRITICAL_END));
    }
  }
}

/****************************
 * Translates 'using(w := E) { body }' (docs/design/USING_BLOCK.md):
 *
 *   w := E; raise := Nil
 *   TRY_START H1; body; TRY_END; JMP NORMAL
 * H1:
 *   raise := GetLastError()          -- the body raised
 *   TRY_START H2; close; TRY_END; JMP RAISE
 * H2:
 *   GetLastError() dropped           -- the original error wins over one from Close()
 * RAISE:
 *   Raise(raise)
 * NORMAL:
 *   close                            -- an error from Close() propagates
 *
 * 'close' is 'if(w <> Nil) { w->Close(); }'. EmitCriticalUnlocks emits TRY_END
 * and the same close before each return, break and continue that leaves the
 * body, with a returned value on the operand stack.
 ****************************/
void IntermediateEmitter::EmitUsing(Using* using_stmt)
{
  cur_line_num = using_stmt->GetLineNumber();
  const long raise_id = using_stmt->GetRaiseEntry()->GetId();
  const long handler_label = ++unconditional_label;
  const long handler_error_label = ++unconditional_label;
  const long raise_label = ++unconditional_label;
  const long normal_label = ++unconditional_label;
  std::vector<Statement*> close_stmts = using_stmt->GetClose()->GetStatements();

  EmitStatement(using_stmt->GetResource());

  // raise := Nil
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(using_stmt, cur_line_num, 0L));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(using_stmt, cur_line_num, STOR_INT_VAR, raise_id, LOCL));

  // the body's region
  active_criticals.push_back(using_stmt);
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(using_stmt, cur_line_num, TRY_START, handler_label, -1));
  std::vector<Statement*> body = using_stmt->GetBody()->GetStatements();
  for(size_t i = 0; i < body.size(); ++i) {
    EmitStatement(body[i]);
  }
  active_criticals.pop_back();
  cur_line_num = using_stmt->GetLineNumber();
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(using_stmt, cur_line_num, TRY_END));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(using_stmt, cur_line_num, JMP, normal_label, -1));

  // the body raised: remember the error, close in a region of its own
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(using_stmt, cur_line_num, LBL, handler_label));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(using_stmt, cur_line_num, instructions::RUNTIME_GET_LAST_ERROR));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(using_stmt, cur_line_num, TRAP_RTRN, 1L));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(using_stmt, cur_line_num, STOR_INT_VAR, raise_id, LOCL));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(using_stmt, cur_line_num, TRY_START, handler_error_label, -1));
  const int saved_char_str_count = new_char_str_count;
  new_char_str_count = 0;
  for(size_t i = 0; i < close_stmts.size(); ++i) {
    EmitStatement(close_stmts[i]);
  }
  new_char_str_count = saved_char_str_count;
  cur_line_num = using_stmt->GetLineNumber();
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(using_stmt, cur_line_num, TRY_END));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(using_stmt, cur_line_num, JMP, raise_label, -1));

  // Close() raised too: that error is dropped, the original goes on
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(using_stmt, cur_line_num, LBL, handler_error_label));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(using_stmt, cur_line_num, instructions::RUNTIME_GET_LAST_ERROR));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(using_stmt, cur_line_num, TRAP_RTRN, 1L));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(using_stmt, cur_line_num, POP_INT));

  // Raise(raise)
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(using_stmt, cur_line_num, LBL, raise_label));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(using_stmt, cur_line_num, LOAD_INT_VAR, raise_id, LOCL));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(using_stmt, cur_line_num, 0L));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(using_stmt, cur_line_num, instructions::RUNTIME_RAISE));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(using_stmt, cur_line_num, TRAP, 3L));

  // the body ended normally: an error from Close() is the caller's
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(using_stmt, cur_line_num, LBL, normal_label));
  new_char_str_count = 0;
  for(size_t i = 0; i < close_stmts.size(); ++i) {
    EmitStatement(close_stmts[i]);
  }
  new_char_str_count = 0;
}

/****************************
 * Translates 'try { } on(e : T) { }
 * finally { }' (#1247):
 *
 *   raise := Nil
 *   TRY_START H1; body; TRY_END; JMP AFTER
 * H1:
 *   error := GetLastError()
 *   TRY_START H2
 *     each 'on': error TypeOf T? e := error; handler; JMP DONE
 *     raise := error            -- nothing matched
 * DONE:
 *   TRY_END; JMP AFTER
 * H2:
 *   raise := GetLastError()     -- a handler failed
 * AFTER:
 *   finally
 *   raise <> Nil? Raise(raise)
 *
 * The handlers run in a region of their own, so finally runs before an
 * error raised in one of them goes on.
 ****************************/
void IntermediateEmitter::EmitTry(Try* try_stmt)
{
  cur_line_num = try_stmt->GetLineNumber();
  const long error_id = try_stmt->GetErrorEntry()->GetId();
  const long raise_id = try_stmt->GetRaiseEntry()->GetId();
  const long handler_label = ++unconditional_label;
  const long handler_error_label = ++unconditional_label;
  const long done_label = ++unconditional_label;
  const long after_label = ++unconditional_label;

  // raise := Nil
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(try_stmt, cur_line_num, 0L));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, STOR_INT_VAR, raise_id, LOCL));

  // the body's region
  active_criticals.push_back(try_stmt);
  try_stmt->SetEmitPhase(0);
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, TRY_START, handler_label, -1));
  std::vector<Statement*> body = try_stmt->GetBody()->GetStatements();
  for(size_t i = 0; i < body.size(); ++i) {
    EmitStatement(body[i]);
  }
  cur_line_num = try_stmt->GetLineNumber();
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, TRY_END));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, JMP, after_label, -1));

  // the error the body raised
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, LBL, handler_label));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(try_stmt, cur_line_num, instructions::RUNTIME_GET_LAST_ERROR));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, TRAP_RTRN, 1L));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, STOR_INT_VAR, error_id, LOCL));

  // the handlers, in their own region
  try_stmt->SetEmitPhase(1);
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, TRY_START, handler_error_label, -1));
  const std::vector<TryHandler*> &handlers = try_stmt->GetHandlers();
  for(size_t i = 0; i < handlers.size(); ++i) {
    TryHandler* handler = handlers[i];
    cur_line_num = handler->line_num;
    const long next_label = ++unconditional_label;

    // error TypeOf T?
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, LOAD_INT_VAR, error_id, LOCL));
    const std::wstring &type_name = handler->type->GetName();
    if(SearchProgramClasses(type_name)) {
      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, LIB_OBJ_TYPE_OF, type_name));
      }
      else {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, OBJ_TYPE_OF, (long)SearchProgramClasses(type_name)->GetId()));
      }
    }
    else if(is_lib) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, LIB_OBJ_TYPE_OF, type_name));
    }
    else {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, OBJ_TYPE_OF,
        (long)parsed_program->GetLinker()->SearchClassLibraries(type_name, parsed_program->GetLibUses())->GetId()));
    }
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, JMP, next_label, false));

    // e := error
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, LOAD_INT_VAR, error_id, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, STOR_INT_VAR, handler->entry->GetId(), LOCL));

    std::vector<Statement*> statements = handler->statements->GetStatements();
    for(size_t j = 0; j < statements.size(); ++j) {
      EmitStatement(statements[j]);
    }
    cur_line_num = handler->line_num;
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, JMP, done_label, -1));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, LBL, next_label));
  }

  // nothing matched: raise it again after finally
  cur_line_num = try_stmt->GetLineNumber();
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, LOAD_INT_VAR, error_id, LOCL));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, STOR_INT_VAR, raise_id, LOCL));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, LBL, done_label));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, TRY_END));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, JMP, after_label, -1));

  // a handler raised: it goes on after finally
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, LBL, handler_error_label));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(try_stmt, cur_line_num, instructions::RUNTIME_GET_LAST_ERROR));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, TRAP_RTRN, 1L));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, STOR_INT_VAR, raise_id, LOCL));

  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, LBL, after_label));
  try_stmt->SetEmitPhase(2);
  active_criticals.pop_back();

  // finally
  if(try_stmt->GetFinally()) {
    std::vector<Statement*> finally_stmts = try_stmt->GetFinally()->GetStatements();
    for(size_t i = 0; i < finally_stmts.size(); ++i) {
      EmitStatement(finally_stmts[i]);
    }
  }

  // raise <> Nil? Raise(raise) -- the message is read from the error itself
  cur_line_num = try_stmt->GetLineNumber();
  const long end_label = ++unconditional_label;
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, LOAD_INT_VAR, raise_id, LOCL));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(try_stmt, cur_line_num, 0L));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, EQL_INT));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, JMP, end_label, true));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, LOAD_INT_VAR, raise_id, LOCL));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(try_stmt, cur_line_num, 0L));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(try_stmt, cur_line_num, instructions::RUNTIME_RAISE));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, TRAP, 3L));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(try_stmt, cur_line_num, LBL, end_label));
}

/****************************
 * Translates an expression
 ****************************/
void IntermediateEmitter::EmitExpression(Expression* expression)
{
  CheckStack(expression);
  // a '+' that joins text is emitted as the concatenation the analysis made of it
  if(expression->GetExpressionType() == ADD_EXPR && expression->GetPreviousExpression() &&
     expression->GetPreviousExpression()->GetExpressionType() == STR_CONCAT_EXPR) {
    expression = expression->GetPreviousExpression();
  }

  cur_line_num = expression->GetLineNumber();

  switch(expression->GetExpressionType()) {
  case LAMBDA_EXPR:
    EmitLambda(static_cast<Lambda*>(expression));
    break;

  case COND_EXPR:
    EmitConditional(static_cast<Cond*>(expression));
    break;

  case STMT_SEQ_EXPR:
    EmitSequence(static_cast<SequenceExpression*>(expression));
    break;

  case CHAR_STR_EXPR:
    EmitCharacterString(static_cast<CharacterString*>(expression));
    break;

  case STAT_ARY_EXPR: {
    // '["a", "b"][1]': the indices go beneath the literal, as for a variable
    StaticArray* array = static_cast<StaticArray*>(expression);
    ExpressionList* indices = array->GetIndices();
    if(indices) {
      EmitIndices(indices);
    }
    EmitStaticArray(array);
    if(indices) {
      instructions::InstructionType instr;
      switch(array->GetType()) {
      case frontend::BOOLEAN_TYPE:
      case frontend::BYTE_TYPE:
        instr = LOAD_BYTE_ARY_ELM;
        break;

      case frontend::CHAR_TYPE:
        instr = LOAD_CHAR_ARY_ELM;
        break;

      case frontend::FLOAT_TYPE:
        instr = LOAD_FLOAT_ARY_ELM;
        break;

      default:
        instr = LOAD_INT_ARY_ELM;
        break;
      }
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, array, cur_line_num, instr,
                                                                                 (long)indices->GetExpressions().size(), LOCL));
      // the element's cast, as a variable's: '[1, 2][0]->As(Float)' was the bits of the Int
      if(array->GetCastType()) {
        EmitCast(array);
      }
      if(IsOwnClassCast(array)) {
        EmitClassCast(array);
      }
    }
  }
    break;

  case STR_CONCAT_EXPR:
    EmitStringConcat(static_cast<StringConcat*>(expression));
    break;

  case METHOD_CALL_EXPR:
    EmitMethodCallExpression(static_cast<MethodCall*>(expression));
    break;

  case BOOLEAN_LIT_EXPR:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, expression, cur_line_num, (long)static_cast<BooleanLiteral*>(expression)->GetValue()));
    break;

  case CHAR_LIT_EXPR:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LOAD_CHAR_LIT, (long)static_cast<CharacterLiteral*>(expression)->GetValue()));
    EmitCast(expression);
    break;

  case INT_LIT_EXPR:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, expression, cur_line_num, static_cast<IntegerLiteral*>(expression)->GetValue()));
    EmitCast(expression);
    break;

  case FLOAT_LIT_EXPR:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LOAD_FLOAT_LIT, static_cast<FloatLiteral*>(expression)->GetValue()));
    EmitCast(expression);
    break;

  case NIL_LIT_EXPR:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, expression, cur_line_num, 0L));
    break;

  case VAR_EXPR:
    EmitVariable(static_cast<Variable*>(expression));
    // catch dynamic class casting
    EmitClassCast(expression, true);
    break;

  case AND_EXPR:
  case OR_EXPR:
    EmitAndOr(static_cast<CalculatedExpression*>(expression));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LOAD_INT_VAR, 0, LOCL));
    break;

  case BIT_NOT_EXPR:
    EmitExpression(static_cast<CalculatedExpression*>(expression)->GetLeft());
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, BIT_NOT_INT));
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
    EmitCalculation(static_cast<CalculatedExpression*>(expression));
    break;

  }

  // A call's own TypeOf(..) is emitted with the call, by EmitCast: emitting it
  // here as well checked twice, `h->Find("a")->TypeOf(IntRef)` tested the Bool
  // the first check pushed, and the result was a crash.
  if(expression->GetTypeOf() && expression->GetExpressionType() != VAR_EXPR && expression->GetExpressionType() != METHOD_CALL_EXPR) {
    frontend::Type* type_of = expression->GetTypeOf();
#ifdef _DEBUG
    assert(type_of->GetType() == frontend::CLASS_TYPE);
#endif
    // a class has no id in a library until the program that uses it is linked
    IntermediateInstruction* type_of_instr;
    if(is_lib) {
      type_of_instr = IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LIB_OBJ_TYPE_OF, type_of->GetName());
    }
    else {
      long id;
      if(SearchProgramClasses(type_of->GetName())) {
        id = SearchProgramClasses(type_of->GetName())->GetId();
      }
      else {
        id = parsed_program->GetLinker()->SearchClassLibraries(type_of->GetName(), parsed_program->GetLibUses())->GetId();
      }
      type_of_instr = IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, OBJ_TYPE_OF, id);
    }
    type_of_instr->SetOperand6(TypeOfTerm(type_of, type_of->GetName()));
    imm_block->AddInstruction(type_of_instr);
  }

  // note: all nested method calls of type METHOD_CALL_EXPR
  // are processed above
  if(expression->GetExpressionType() != METHOD_CALL_EXPR && expression->GetExpressionType() != VAR_EXPR) {
    // method call
    MethodCall* method_call = expression->GetMethodCall();

    // note: this is not clean. literals are considered
    // expressions and turned into instances of 'System.String'
    // objects are considered nested if a method call is present
    // a concatenation leaves its String on the stack just as a literal does:
    // `("a" + b)->ToUpper()` (the chain moves to the concatenation node in analysis)
    // (and 'Nil->As(C)->M()' its Nil)
    bool is_nested = expression->GetExpressionType() == CHAR_STR_EXPR || expression->GetExpressionType() == STR_CONCAT_EXPR ||
      (expression->GetExpressionType() == NIL_LIT_EXPR && expression->GetCastType() && expression->GetCastType()->GetType() == frontend::CLASS_TYPE);
    // so does one element of a String[] literal: '["a", "b"][1]->Size()'
    if(expression->GetExpressionType() == STAT_ARY_EXPR && static_cast<StaticArray*>(expression)->GetIndices() &&
       static_cast<StaticArray*>(expression)->GetType() == frontend::CLASS_TYPE) {
      is_nested = true;
    }
    // after a 'TypeOf(..)' it is a Bool, the first parameter of a '$Bool' function that takes the instance
    // word too, which EmitMethodCall pushes for any receiver that is not an object
    if(expression->GetTypeOf()) {
      is_nested = false;
    }
    while(method_call) {
      // handle Try() intrinsic
      if(method_call->IsTryIntrinsic()) {
        EmitTryIntrinsic(method_call, expression, is_nested);
        break;
      }
      // handle Otherwise() intrinsic
      if(method_call->IsOtherwiseIntrinsic()) {
        EmitOtherwiseIntrinsic(method_call, expression);
        break;
      }

      // declarations
      //
      // Here the receiver -- a string literal, an interpolated string, or the
      // previous call's result in a chain -- is already on the stack when the
      // arguments are emitted. An instance method pops its instance first, so
      // every argument has to be swapped beneath it. A static function (the
      // '$Int'/'$Char' helpers behind primitive and primitive-array receivers)
      // takes the receiver as parameter 0 instead, which is the order the stack
      // already has.
      //
      // This used to be keyed on 'new_char_str_count', which only a string
      // literal sets and every nested EmitMethodCall clears: an argument such
      // as 'G->Zero()' dropped the swap for the arguments after it, and a
      // chained receiver never got one, so the call popped an argument as its
      // instance. The counter is still cleared around each argument so a
      // literal inside an argument cannot pair with the receiver.
      //
      // A conditional receiver ('(t ? "a" : "b")->SubString(..)') reaches the
      // same emitter by a different route and obeys the same rule (#863).
      const bool is_instance_call = (method_call->GetMethod() && !method_call->GetMethod()->IsStatic()) ||
        (method_call->GetLibraryMethod() && !method_call->GetLibraryMethod()->IsStatic());
      const bool swap_under_receiver = !is_str_array && is_instance_call;
      new_char_str_count = 0;
      // a link whose receiver is parameter 0 gets its arguments from
      // EmitMethodCall, after the receiver (see ReceiverIsFirstParameter)
      if(!ReceiverIsFirstParameter(method_call)) {
        EmitArgumentsUnderReceiver(method_call, expression, swap_under_receiver);
      }
      new_char_str_count = 0;

      // emit call
      //
      // 'is_nested' tells EmitMethodCall that the value already on the stack is
      // the call's instance, so it must not push the instance-memory word. That
      // is only true of an instance method: a static '$Int'/'$Char'/'$Float'/
      // '$BaseArray' helper takes the receiver as parameter 0 and still needs
      // that word. A conditional receiver forced the flag on for every call in
      // the chain regardless of what the call resolved to, so '(t ? 3 : 4)->
      // Max(1)' and '(t ? "abcdef" : "xy")->Size()->Max(1)' lost it and the
      // callee read the receiver as its instance word -- an access violation
      // with no output at every -opt level, interpreted and JIT-compiled alike.
      //
      // '(t ? intAry : otherIntAry)->Size()' now runs instead of crashing but
      // still answers wrongly: AnalyzeConditional zeroes the conditional's
      // dimension, so the receiver is typed as a scalar and the call resolves
      // to 'System.$Int:Size'. That mistyping is a separate defect -- the
      // hoisted form 'x := t ? p : q; x->Size()' has always answered wrongly.
      // a sequence's value is on the stack as a conditional's is
      EmitMethodCall(method_call, is_nested || ((expression->GetExpressionType() == COND_EXPR ||
                                                 expression->GetExpressionType() == STMT_SEQ_EXPR) && is_instance_call));
      // subscript on the call result: GetItems()[0]
      EmitCallIndices(method_call);

      // pop return value if not used
      if(!method_call->GetMethodCall()) {
        switch(method_call->GetRougeReturn()) {
        case instructions::INT_TYPE:
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, POP_INT));
          break;

        case instructions::FLOAT_TYPE:
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, POP_FLOAT));
          break;

        case instructions::FUNC_TYPE:
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, POP_INT));
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, POP_INT));
          break;

        default:
          break;
        }
      }


      EmitCast(method_call);
      if(CastsCallResult(method_call)) {
        EmitClassCast(method_call);
      }

      // next call
      if(method_call->GetMethod()) {
        Method* method = method_call->GetMethod();
        if(method->GetReturn()->GetType() == CLASS_TYPE && !CastsToScalar(method_call)) {
          bool is_enum = parsed_program->GetLinker()->SearchEnumLibraries(method->GetReturn()->GetName(), parsed_program->GetLibUses()) ||
            SearchProgramEnums(method->GetReturn()->GetName());
          if(!is_enum) {
            is_nested = true;
          }
          else {
            is_nested = false;
          }
        }
        else {
          is_nested = false;
        }
      }
      else if(method_call->GetLibraryMethod()) {
        LibraryMethod* lib_method = method_call->GetLibraryMethod();
        if(lib_method->GetReturn()->GetType() == CLASS_TYPE && !CastsToScalar(method_call)) {
          bool is_enum = parsed_program->GetLinker()->SearchEnumLibraries(lib_method->GetReturn()->GetName(), parsed_program->GetLibUses()) ||
            SearchProgramEnums(lib_method->GetReturn()->GetName());
          if(!is_enum) {
            is_nested = true;
          }
          else {
            is_nested = false;
          }
        }
        else {
          is_nested = false;
        }
      }
      else {
        is_nested = FunctionValueReturnsObject(method_call);
      }

      method_call = method_call->GetMethodCall();
    }
  }
}

/****************************
 * Translates a method call
 * expression and supports
 * dynamic functions.
 ****************************/
void IntermediateEmitter::EmitMethodCallExpression(MethodCall* method_call, bool is_variable, [[maybe_unused]] bool is_closure) {
  // find end of nested call
  if(method_call->IsFunctionDefinition()) {
    if(method_call->GetMethod()) {
      if(!method_call->GetMethod()->IsLambda()) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, 0L));
      }

      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LIB_FUNC_DEF, -1,
                                                                                   method_call->GetMethod()->GetClass()->GetName(),
                                                                                   method_call->GetMethod()->GetEncodedName()));

      }
      else {
        const INT64_VALUE method_cls_id = PackFunctionValue((int)(method_call->GetMethod()->GetClass()->GetId()), (int)(method_call->GetMethod()->GetId()));
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, method_cls_id));
      }
    }
    else {
      if(!method_call->GetLibraryMethod()->IsLambda()) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, 0L));
      }

      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LIB_FUNC_DEF, -1,
                                                                                   method_call->GetLibraryMethod()->GetLibraryClass()->GetName(),
                                                                                   method_call->GetLibraryMethod()->GetName()));
      }
      else {
        const INT64_VALUE method_cls_id = PackFunctionValue((int)(method_call->GetLibraryMethod()->GetLibraryClass()->GetId()), (int)(method_call->GetLibraryMethod()->GetId()));
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, method_cls_id));
      }
    }
  }
  else if(method_call->IsFunctionalCall()) {
    MethodCall* tail = method_call;
    while(tail->GetMethodCall()) {
      tail = tail->GetMethodCall();
    }

    // emit parameters for nested call (skip intrinsics)
    MethodCall* temp = tail;
    while(temp) {
      if(!temp->IsTryIntrinsic() && !temp->IsOtherwiseIntrinsic()) {
        EmitMethodCallParameters(temp);
      }
      // update
      temp = static_cast<MethodCall*>(temp->GetPreviousExpression());
    }

    // Desugared direct FuncRef call `v()`: compute `v->Get()` (leaving the
    // `() ~ R` func value on the stack) and materialize it into the functional
    // temp, so the LOAD_FUNC_VAR + DYN_MTHD_CALL below work unchanged.
    MethodCall* func_ref_unwrap = method_call->GetFuncRefUnwrap();
    if(func_ref_unwrap) {
      EmitMethodCall(func_ref_unwrap, true);
      SymbolEntry* tmp_entry = method_call->GetFunctionalEntry();
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, STOR_FUNC_VAR, tmp_entry->GetId(), LOCL));
    }

    // emit function variable
    MemoryContext mem_context;
    SymbolEntry* entry = method_call->GetFunctionalEntry();
    if(entry->IsLocal()) {
      mem_context = LOCL;
    }
    else if(entry->IsStatic()) {
      mem_context = CLS;
    }
    else {
      mem_context = INST;
    }

    //
    if(mem_context == INST) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
    }
    else if(mem_context == CLS) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_CLS_MEM));
    }
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_FUNC_VAR, entry->GetId(), mem_context));

    // operand2 = the func-ref's ACTUAL return type (GetRougeReturn() is NIL in
    // assignment/expression context, but the JIT needs the real type to marshal
    // the result; the interpreter ignores operand2). POP-discard logic below
    // stays keyed on GetRougeReturn() unchanged. Mirrors the fix at the other
    // functional-call emission site.
    instructions::MemoryType dyn_rtrn = instructions::NIL_TYPE;
    Type* dyn_fret = entry->GetType() ? entry->GetType()->GetFunctionReturn() : nullptr;
    if(dyn_fret && dyn_fret->GetType() != frontend::NIL_TYPE) {
      if(dyn_fret->GetDimension() > 0) {
        dyn_rtrn = instructions::INT_TYPE;
      }
      else {
        switch(dyn_fret->GetType()) {
        case frontend::BOOLEAN_TYPE:
        case frontend::BYTE_TYPE:
        case frontend::CHAR_TYPE:
        case frontend::INT_TYPE:
        case frontend::CLASS_TYPE:
          dyn_rtrn = instructions::INT_TYPE;
          break;
        case frontend::FLOAT_TYPE:
          dyn_rtrn = instructions::FLOAT_TYPE;
          break;
        case frontend::FUNC_TYPE:
          dyn_rtrn = instructions::FUNC_TYPE;
          break;
        default:
          break;
        }
      }
    }

    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, DYN_MTHD_CALL, entry->GetType()->GetFunctionParameterCount(), dyn_rtrn));
    // 'f()[1]'
    EmitCallIndices(method_call);
    // the call's own cast: `h(4)->As(Float)`, and the I2F an Int result needs as
    // an operand of `h(4) * 2.0`. Only the chained calls below got one, so the
    // Int's bits were read as a Float (4.9e-323 for 10).
    EmitCast(method_call);
    // 'f()->As(C)', and an unwritten conversion: 'k : Kid := f()'
    if(IsOwnClassCast(method_call)) {
      EmitClassCast(method_call);
    }
    if(!method_call->GetMethodCall()) {
      switch(method_call->GetRougeReturn()) {
      case instructions::INT_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, POP_INT));
        break;
      case instructions::FLOAT_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, POP_FLOAT));
        break;
      case instructions::FUNC_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, POP_INT));
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(static_cast<Statement*>(method_call), cur_line_num, POP_INT));
        break;
      default:
        break;
      }
    }

    // emit nested calls -- after a functional call (DYN_MTHD_CALL) the result
    // is left on the stack, so the first chained call is nested when the
    // function returns an object. Mirrors the statement-emission site; without
    // this, `fn()->Method()` in expression context loaded `self` as the
    // receiver instead of the call result (pre-existing functional-chaining bug).
    Type* nested_type = entry->GetType();
    if(nested_type->GetType() == frontend::FUNC_TYPE) {
      nested_type = nested_type->GetFunctionReturn();
    }
    bool is_nested = method_call->GetMethodCall() && nested_type->GetType() == CLASS_TYPE &&
      (nested_type->GetDimension() == 0 || method_call->GetCallIndices()) && !method_call->GetTypeOf() &&
      !SearchProgramEnums(nested_type->GetName()) && !parsed_program->GetLinker()->SearchEnumLibraries(nested_type->GetName(), parsed_program->GetLibUses());
    method_call = method_call->GetMethodCall();
    while(method_call) {
      // 'f() ?? 3': the result is the receiver
      if(method_call->IsTryIntrinsic()) {
        EmitTryIntrinsic(method_call, static_cast<Expression*>(method_call), true);
        return;
      }
      if(method_call->IsOtherwiseIntrinsic()) {
        EmitOtherwiseIntrinsic(method_call, static_cast<Expression*>(method_call));
        return;
      }

      EmitMethodCall(method_call, is_nested);
      // subscript on the call result: GetItems()[0]
      EmitCallIndices(method_call);
      EmitCast(method_call);
      if(CastsCallResult(method_call)) {
        EmitClassCast(method_call);
      }

      // next call
      if(method_call->GetMethod()) {
        Method* method = method_call->GetMethod();
        if(method->GetReturn()->GetType() == CLASS_TYPE && !CastsToScalar(method_call)) {
          bool is_enum = parsed_program->GetLinker()->SearchEnumLibraries(method->GetReturn()->GetName(), parsed_program->GetLibUses()) ||
            SearchProgramEnums(method->GetReturn()->GetName());
          if(!is_enum) {
            is_nested = true;
          }
          else {
            is_nested = false;
          }
        }
        else {
          is_nested = false;
        }
      }
      else if(method_call->GetLibraryMethod()) {
        LibraryMethod* lib_method = method_call->GetLibraryMethod();
        if(lib_method->GetReturn()->GetType() == CLASS_TYPE && !CastsToScalar(method_call)) {
          bool is_enum = parsed_program->GetLinker()->SearchEnumLibraries(lib_method->GetReturn()->GetName(), parsed_program->GetLibUses()) ||
            SearchProgramEnums(lib_method->GetReturn()->GetName());
          if(!is_enum) {
            is_nested = true;
          }
          else {
            is_nested = false;
          }
        }
        else {
          is_nested = false;
        }
      }
      else {
        is_nested = FunctionValueReturnsObject(method_call);
      }
      method_call = method_call->GetMethodCall();
    }
  }
  else {
    // rewind calling parameters
    if(!is_variable) {
      MethodCall* tail = method_call;
      while(tail->GetMethodCall()) {
        tail = tail->GetMethodCall();
      }

      // emit parameters for nested call (skip intrinsics)
      MethodCall* temp = tail;
      while(temp) {
        if(!temp->IsTryIntrinsic() && !temp->IsOtherwiseIntrinsic()) {
          EmitMethodCallParameters(temp);
        }
        temp = static_cast<MethodCall*>(temp->GetPreviousExpression());
      }
    }

    bool is_nested = is_variable ? true : false;
    do {
      // handle Try()/Otherwise() intrinsics - must load receiver first if it's the first call in chain
      if(method_call->IsTryIntrinsic() || method_call->IsOtherwiseIntrinsic()) {
        // Load the receiver variable if this is the first call (not already on stack)
        if(!is_nested) {
          Variable* variable = method_call->GetVariable();
          SymbolEntry* entry = method_call->GetEntry();
          if(variable && method_call->GetCallType() == METHOD_CALL) {
            EmitVariable(variable);
            // 'named->As(Dog) ?? pup': the receiver's own cast, checked before the Nil test
            if(method_call->IsOtherwiseIntrinsic() && variable->GetCastType() && variable->GetCastType()->GetType() == frontend::CLASS_TYPE) {
              EmitClassCast(variable);
            }
            EmitClassCast(method_call);
          }
          // `@self?->M()`: the receiver is the instance itself. Its entry has no
          // slot (id -1), so loading it read a field that does not exist; the
          // guarded call then ran on garbage, which worked only while the
          // method never touched @self -- and failed once the region started
          // testing its receiver for Nil (#1172)
          else if(entry && entry->IsSelf()) {
            imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
          }
          else if(entry) {
            MemoryContext mem_context;
            if(entry->IsLocal()) {
              mem_context = LOCL;
            } else if(entry->IsStatic()) {
              mem_context = CLS;
            } else {
              mem_context = INST;
            }
            if(mem_context == INST) {
              imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
            } else if(mem_context == CLS) {
              imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_CLS_MEM));
            }
            switch(entry->GetType()->GetType()) {
            case frontend::BOOLEAN_TYPE:
            case frontend::BYTE_TYPE:
            case frontend::CHAR_TYPE:
            case frontend::INT_TYPE:
            case frontend::CLASS_TYPE:
              imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INT_VAR, entry->GetId(), mem_context));
              break;
            case frontend::FLOAT_TYPE:
              if(entry->GetType()->GetDimension() > 0) {
                imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INT_VAR, entry->GetId(), mem_context));
              } else {
                imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_FLOAT_VAR, entry->GetId(), mem_context));
              }
              break;
            default:
              break;
            }
          }
        }

        if(method_call->IsTryIntrinsic()) {
          EmitTryIntrinsic(method_call, static_cast<Expression*>(method_call), is_nested);
        } else {
          EmitOtherwiseIntrinsic(method_call, static_cast<Expression*>(method_call));
        }
        break;
      }

      EmitMethodCall(method_call, is_nested);
      // subscript on the call result: GetItems()[0]
      EmitCallIndices(method_call);
      EmitCast(method_call);
      if(CastsCallResult(method_call)) {
        EmitClassCast(method_call);
      }

      // next call
      if(method_call->GetMethod()) {
        Method* method = method_call->GetMethod();
        if(method->GetReturn()->GetType() == CLASS_TYPE && !CastsToScalar(method_call)) {
          bool is_enum = parsed_program->GetLinker()->SearchEnumLibraries(method->GetReturn()->GetName(), parsed_program->GetLibUses()) ||
            SearchProgramEnums(method->GetReturn()->GetName());
          if(!is_enum) {
            is_nested = true;
          }
          else {
            is_nested = false;
          }
        }
        else {
          is_nested = false;
        }
      }
      else if(method_call->GetLibraryMethod()) {
        LibraryMethod* lib_method = method_call->GetLibraryMethod();
        if(lib_method->GetReturn()->GetType() == CLASS_TYPE && !CastsToScalar(method_call)) {
          bool is_enum = parsed_program->GetLinker()->SearchEnumLibraries(lib_method->GetReturn()->GetName(), parsed_program->GetLibUses()) ||
            SearchProgramEnums(lib_method->GetReturn()->GetName());
          if(!is_enum) {
            is_nested = true;
          }
          else {
            is_nested = false;
          }
        }
        else {
          is_nested = false;
        }
      }
      else {
        is_nested = FunctionValueReturnsObject(method_call);
      }
      // process next method
      method_call = method_call->GetMethodCall();
    }
    while(method_call);
  }
}

/****************************
 * Translates string concatenation expressions
 ****************************/
void IntermediateEmitter::EmitStringConcat(StringConcat* str_concat)
{
  // create 'System.String' instance
  SymbolEntry* concat_entry = str_concat->GetConcat();
  if(is_lib) {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, str_concat, cur_line_num, LIB_NEW_OBJ_INST, L"System.String"));
  }
  else {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, str_concat, cur_line_num, NEW_OBJ_INST, string_cls_id));
  }

  // note: method ID is position dependent
  if(is_lib) {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, str_concat, cur_line_num, LIB_MTHD_CALL, 0L, L"System.String", L"System.String:New:"));
  }
  else {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, str_concat, cur_line_num, MTHD_CALL, string_cls_id, 0L, 0L));
  }
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, str_concat, cur_line_num, STOR_INT_VAR, concat_entry->GetId(), LOCL));

  // append expression
  std::list<Expression*> concat_exprs = str_concat->GetExpressions();
  std::list<Expression*>::iterator iter;
  for(iter = concat_exprs.begin(); iter != concat_exprs.end(); iter++) {
    Expression* concat_expr = *iter;
    EmitExpression(concat_expr);

    frontend::Type* concat_type = frontend::EffectiveStackType(concat_expr);
    switch(concat_type->GetType()) {
    case frontend::BOOLEAN_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, str_concat, cur_line_num, LOAD_INT_VAR, concat_entry->GetId(), LOCL));
      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, str_concat, cur_line_num, LIB_MTHD_CALL, 0, L"System.String", L"System.String:Append:l,"));
      }
      else {
        LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:l,");
#ifdef _DEBUG
        assert(string_append_method);
#endif
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, str_concat, cur_line_num, MTHD_CALL,
          (INT_VALUE)string_cls->GetId(), string_append_method->GetId(), 0L));
      }
      new_char_str_count = 0;
      break;

    case frontend::BYTE_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, str_concat, cur_line_num, LOAD_INT_VAR, concat_entry->GetId(), LOCL));
      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, str_concat, cur_line_num, LIB_MTHD_CALL, 0, L"System.String", L"System.String:Append:b,"));
      }
      else {
        LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:b,");
#ifdef _DEBUG
        assert(string_append_method);
#endif
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, str_concat, cur_line_num, MTHD_CALL,
          (INT_VALUE)string_cls->GetId(), string_append_method->GetId(), 0L));
      }
      new_char_str_count = 0;
      break;

    case frontend::CHAR_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, str_concat, cur_line_num, LOAD_INT_VAR, concat_entry->GetId(), LOCL));
      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, str_concat, cur_line_num, LIB_MTHD_CALL, 0, L"System.String", L"System.String:Append:c,"));
      }
      else {
        LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:c,");
#ifdef _DEBUG
        assert(string_append_method);
#endif
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, str_concat, cur_line_num, MTHD_CALL,
          (INT_VALUE)string_cls->GetId(), string_append_method->GetId(), 0L));
      }
      new_char_str_count = 0;
      break;

    case frontend::INT_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, str_concat, cur_line_num, LOAD_INT_VAR,
        concat_entry->GetId(), LOCL));
      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, str_concat, cur_line_num, LIB_MTHD_CALL, 0,
          L"System.String", L"System.String:Append:i,"));
      }
      else {
        LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:i,");
#ifdef _DEBUG
        assert(string_append_method);
#endif
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, str_concat, cur_line_num, MTHD_CALL,
          (INT_VALUE)string_cls->GetId(),
          string_append_method->GetId(), 0L));
      }
      new_char_str_count = 0;
      break;

    case frontend::FLOAT_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, str_concat, cur_line_num, LOAD_INT_VAR, concat_entry->GetId(), LOCL));
      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, str_concat, cur_line_num, LIB_MTHD_CALL, 0, L"System.String", L"System.String:Append:f,"));
      }
      else {
        LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:f,");
#ifdef _DEBUG
        assert(string_append_method);
#endif
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, str_concat, cur_line_num, MTHD_CALL, string_cls->GetId(), string_append_method->GetId(), 0L));
      }
      new_char_str_count = 0;
      break;

    case frontend::CLASS_TYPE:
      // process string instance
      if(concat_type->GetName() == L"System.String" || concat_type->GetName() == L"String") {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, str_concat, cur_line_num, LOAD_INT_VAR, concat_entry->GetId(), LOCL));

        if(is_lib) {
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, str_concat, cur_line_num, LIB_MTHD_CALL, 0, L"System.String", L"System.String:Append:o.System.String,"));
        }
        else {
          LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:o.System.String,");
#ifdef _DEBUG
          assert(string_append_method);
#endif
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, str_concat, cur_line_num, MTHD_CALL,
            (INT_VALUE)string_cls->GetId(), string_append_method->GetId(), 0L));
        }
      }
      else {
        Method* inst_mthd = str_concat->GetMethod(concat_expr);
        LibraryMethod* inst_lib_mthd = str_concat->GetLibraryMethod(concat_expr);
        EmitConcatToString(concat_entry, inst_mthd, inst_lib_mthd);
      }
      new_char_str_count = 0;
      break;

    default:
      break;
    }
  }

  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, str_concat, cur_line_num, LOAD_INT_VAR, concat_entry->GetId(), LOCL));
}

/****************************
 * Translates an element array.
 * This creates a new array
 * and copies content.
 ****************************/
void IntermediateEmitter::EmitStaticArray(StaticArray* array) {
  cur_line_num = array->GetLineNumber();

  // An element that is not a literal (#1245): allocate the array, store each
  // element in the order written, and leave the array on the stack. It is built
  // in a hidden local -- a slot of its own, never the shared temp in slot 0 that
  // a '?:' or '&' uses, since an element may contain one.
  if(array->IsDynamic()) {
    SymbolEntry* entry = array->GetDynamicEntry();
    std::vector<Expression*> elements = array->GetElements()->GetExpressions();
    const long tmp_id = entry->GetId();

    instructions::InstructionType new_instr;
    instructions::InstructionType store_instr;
    switch(entry->GetType()->GetType()) {
    case frontend::BOOLEAN_TYPE:
    case frontend::BYTE_TYPE:
      new_instr = NEW_BYTE_ARY;
      store_instr = STOR_BYTE_ARY_ELM;
      break;

    case frontend::CHAR_TYPE:
      new_instr = NEW_CHAR_ARY;
      store_instr = STOR_CHAR_ARY_ELM;
      break;

    case frontend::FLOAT_TYPE:
      new_instr = NEW_FLOAT_ARY;
      store_instr = STOR_FLOAT_ARY_ELM;
      break;

    case frontend::INT_TYPE:
      new_instr = NEW_INT_ARY;
      store_instr = STOR_INT_ARY_ELM;
      break;

    default:
      // a class, string, function or generic element: an array the collector
      // scans (GC roots phase 6). An enum's is an Int[], as it is declared
      new_instr = IsEnumArray(entry->GetType()) ? NEW_INT_ARY : NEW_OBJ_ARY;
      store_instr = STOR_INT_ARY_ELM;
      break;
    }

    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, array, cur_line_num, (long)elements.size()));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, array, cur_line_num, new_instr, 1L));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, array, cur_line_num, STOR_INT_VAR, tmp_id, LOCL));

    // Each element is a whole expression of its own. 'new_char_str_count' pairs
    // string literals that are the two operands of one operation (EmitCharacter
    // String swaps the second under the first); counted across elements, the
    // second string literal in '["a", "b", v]' got a SWAP_INT with one value
    // on the stack, and the program crashed (0xC0000005) at every -opt level.
    // Saved and restored as for a string interpolation's segments.
    const int saved_char_str_count = new_char_str_count;
    for(size_t i = 0; i < elements.size(); ++i) {
      new_char_str_count = 0;
      EmitExpression(elements[i]);
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, array, cur_line_num, (long)i));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, array, cur_line_num, LOAD_INT_VAR, tmp_id, LOCL));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, array, cur_line_num, store_instr, 1L, LOCL));
    }
    new_char_str_count = saved_char_str_count;

    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, array, cur_line_num, LOAD_INT_VAR, tmp_id, LOCL));
    return;
  }

  if(array->GetType() != frontend::CLASS_TYPE) {
    // emit dimensions
    std::vector<int> sizes = array->GetSizes();
    for(int i = (int)sizes.size() - 1; i > -1; i--) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, array, cur_line_num, sizes[i]));
    }

    // write copy instructions
    switch(array->GetType()) {
    case frontend::INT_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, array, cur_line_num, NEW_INT_ARY, (long)array->GetDimension()));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, array, cur_line_num, array->GetId()));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, array, cur_line_num, instructions::CPY_INT_STR_ARY));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, array, cur_line_num, TRAP_RTRN, 3L));
      break;

    case frontend::BOOLEAN_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, array, cur_line_num, NEW_BYTE_ARY, (long)array->GetDimension()));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, array, cur_line_num, array->GetId()));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, array, cur_line_num, instructions::CPY_BOOL_STR_ARY));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, array, cur_line_num, TRAP_RTRN, 3L));
      break;

    case frontend::BYTE_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, array, cur_line_num, NEW_BYTE_ARY, (long)array->GetDimension()));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, array, cur_line_num, array->GetId()));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, array, cur_line_num, instructions::CPY_BYTE_STR_ARY));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, array, cur_line_num, TRAP_RTRN, 3L));
      break;

    case frontend::FLOAT_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, array, cur_line_num, NEW_FLOAT_ARY, (long)array->GetDimension()));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, array, cur_line_num, array->GetId()));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, array, cur_line_num, instructions::CPY_FLOAT_STR_ARY));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, array, cur_line_num, TRAP_RTRN, 3L));
      break;

    case frontend::CHAR_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, array, cur_line_num, NEW_CHAR_ARY, (long)array->GetDimension()));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, array, cur_line_num, array->GetId()));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, array, cur_line_num, instructions::CPY_CHAR_STR_ARY));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, array, cur_line_num, TRAP_RTRN, 3L));
      break;

    default:
      break;
    }
  }
  else if(array->GetDynamicEntry()) {
    // A long String literal (ContextAnalyzer::AnalyzeStaticArray): the array is made
    // first and kept in a hidden local, and each string is stored as 'a[i, j] := "s"'
    // stores it, so the operand stack holds one element at a time, not all of them.
    const long tmp_id = array->GetDynamicEntry()->GetId();
    const long dim = (long)array->GetDimension();
    std::vector<Expression*> all_elements = array->GetAllElements()->GetExpressions();
    std::vector<int> sizes = array->GetSizes();
    for(int i = (int)sizes.size() - 1; i > -1; i--) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, array, cur_line_num, sizes[i]));
    }
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, array, cur_line_num, NEW_OBJ_ARY, dim));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, array, cur_line_num, STOR_INT_VAR, tmp_id, LOCL));

    // element k of the flattened literal is at the subscripts that are k's digits,
    // the outermost dimension first and fastest (StaticArray::GetAllElements);
    // 'sizes' holds the extents innermost first
    is_str_array = true;
    for(size_t k = 0; k < all_elements.size(); ++k) {
      EmitCharacterString(static_cast<CharacterString*>(all_elements[k]));
      size_t rest = k;
      for(int d = (int)sizes.size() - 1; d > -1; d--) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, array, cur_line_num, (long)(rest % sizes[d])));
        rest /= sizes[d];
      }
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, array, cur_line_num, LOAD_INT_VAR, tmp_id, LOCL));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, array, cur_line_num, STOR_INT_ARY_ELM, dim, LOCL));
    }
    is_str_array = false;

    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, array, cur_line_num, LOAD_INT_VAR, tmp_id, LOCL));
  }
  else {
    // create string literals
    is_str_array = true;
    std::vector<Expression*> all_elements = array->GetAllElements()->GetExpressions();
    for(int i = (int)all_elements.size() - 1; i > -1; i--) {
      EmitCharacterString(static_cast<CharacterString*>(all_elements[i]));
    }
    is_str_array = false;

    // emit dimensions, in the order the primitive arrays above emit them. Emitted the
    // other way round, a String literal's dimensions were swapped:
    // '[["a", "b", "c"], ["d", "e", "f"]]' was a 3 x 2 array holding a 2 x 3 one's
    // elements, so a[0, 1] read "e" and a[1, 2] was out of bounds
    std::vector<int> sizes = array->GetSizes();
    for(int i = (int)sizes.size() - 1; i > -1; i--) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, array, cur_line_num, sizes[i]));
    }

    // create string array
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, array, cur_line_num, NEW_OBJ_ARY, (long)array->GetDimension()));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, array, cur_line_num, instructions::CPY_CHAR_STR_ARYS));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, array, cur_line_num, TRAP_RTRN, (long)(all_elements.size() + 2)));
  }
}

/****************************
 * Translates a '?' expression.
 ****************************/
void IntermediateEmitter::EmitConditional(Cond* conditional)
{
  cur_line_num = static_cast<Expression*>(conditional)->GetLineNumber();

  // The branches' value meets at the join in a local -- the JIT needs an empty
  // working stack at a label -- and it is stored and loaded as what it is. A
  // Float went through the and/or temporary as an Int: the interpreter moved
  // the 64 bits unchanged, but the JIT will not store a float register with an
  // integer store, so every method holding a Float conditional silently stayed
  // interpreted. A function reference (two words) has a hidden local of its
  // own (AnalyzeConditional).
  InstructionType stor_type = STOR_INT_VAR;
  InstructionType load_type = LOAD_INT_VAR;
  long temp_id = 0;
  if(conditional->GetFuncTemp()) {
    stor_type = STOR_FUNC_VAR;
    load_type = LOAD_FUNC_VAR;
    temp_id = conditional->GetFuncTemp()->GetId();
  }
  else if(IsFloatConditional(conditional)) {
    stor_type = STOR_FLOAT_VAR;
    load_type = LOAD_FLOAT_VAR;
  }

  // what the and/or temporary gets from this conditional, for the inliner; a
  // function reference has a typed local of its own and is not counted
  const bool in_and_or = !conditional->GetFuncTemp();
  const int temp_kind = in_and_or ? ConditionalTempKind(conditional) : IntermediateMethod::AND_OR_TEMP_UNKNOWN;

  // conditional
  long end_label = ++unconditional_label;
  // if-expression
  long cond = ++conditional_label;
  // the test's own updates stay the statement's (it is always evaluated)
  const size_t split_mark = imm_block->GetSize();
  const bool outer_branch_emits = branch_emits_post_statements;
  branch_emits_post_statements = false;
  EmitBranch(conditional->GetCondExpression(), cond, false);
  branch_emits_post_statements = outer_branch_emits;
  // Each branch's postfix updates are the branch's (DeferConditionalOperand):
  // left in the statement's queue, 't ? 7 : i++' incremented i for a true t.
  // They wait for the end of the statement all the same: 'i := t ? i++ : 0'
  // ends with the update made, as 'i := i++' does.
  PostUpdateQueue outer_post_statements;
  BeginConditionalOperand(outer_post_statements);
  EmitExpression(conditional->GetExpression());
  // (its 'TypeOf(..)' is emitted once, after it, by EmitExpression)
  if(conditional->GetCastType()) {
    EmitCast(conditional);
  }
  DeferConditionalOperand(outer_post_statements, split_mark);
  if(in_and_or) {
    EmitAndOrStore(current_statement, conditional, stor_type, temp_kind);
  }
  else {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, conditional, cur_line_num, stor_type, temp_id, LOCL));
  }
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, conditional, cur_line_num, JMP, end_label, -1));
  new_char_str_count = 0;
  // else-expression
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, conditional, cur_line_num, LBL, cond));
  BeginConditionalOperand(outer_post_statements);
  EmitExpression(conditional->GetElseExpression());
  if(conditional->GetCastType()) {
    EmitCast(conditional);
  }
  DeferConditionalOperand(outer_post_statements, split_mark);
  if(in_and_or) {
    EmitAndOrStore(current_statement, conditional, stor_type, temp_kind);
  }
  else {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, conditional, cur_line_num, stor_type, temp_id, LOCL));
  }
  new_char_str_count = 0;
  // expression end
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, conditional, cur_line_num, LBL, end_label));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, conditional, cur_line_num, load_type, temp_id, LOCL));
  // The class of the value is checked as a variable's is, whether the conversion is written or not; it was
  // only in an argument. A conversion of what a call after it returns is not of this value.
  if(IsOwnClassCast(conditional)) {
    EmitClassCast(conditional);
  }
}

/****************************
 * Translates statements that run where an expression is evaluated, then loads
 * the value they left in a hidden local. The enclosing statement is part way
 * through its own expression, so what it tracks per statement is set aside:
 * a post-increment it has queued runs after it, not after one of these, and a
 * string literal it has pushed does not pair with one of theirs.
 ****************************/
void IntermediateEmitter::EmitSequence(SequenceExpression* sequence)
{
  Statement* outer_statement = current_statement;
  PostUpdateQueue outer_post_statements;
  outer_post_statements.swap(post_statements);
  const int outer_char_str_count = new_char_str_count;
  new_char_str_count = 0;

  const std::vector<Statement*>& statements = sequence->GetStatements();
  for(size_t i = 0; i < statements.size(); ++i) {
    EmitStatement(statements[i]);
  }

  post_statements.swap(outer_post_statements);
  new_char_str_count = outer_char_str_count;
  current_statement = outer_statement;
  cur_line_num = static_cast<Expression*>(sequence)->GetLineNumber();

  EmitExpression(sequence->GetValue());
  // a cast of the value, as for a variable ('->TypeOf(..)' is emitted by EmitExpression)
  if(sequence->GetCastType()) {
    EmitCast(sequence);
  }
  if(IsOwnClassCast(sequence)) {
    EmitClassCast(sequence);
  }
}

/****************************
 * Whether a conditional's
 * branches leave a Float word:
 * its type as EmitCast leaves
 * it, after any I2F or F2I
 ****************************/
bool IntermediateEmitter::IsFloatConditional(Cond* conditional)
{
  Type* base_type = conditional->GetBaseType();
  if(!base_type) {
    return false;
  }

  Type* cast_type = conditional->GetCastType();
  switch(base_type->GetType()) {
  case frontend::BYTE_TYPE:
  case frontend::CHAR_TYPE:
  case frontend::INT_TYPE:
    // 'f : Float := c ? 1 : 2' -- EmitCast converts each branch with I2F
    return cast_type && cast_type->GetType() == frontend::FLOAT_TYPE;

  case frontend::FLOAT_TYPE:
    // 'i : Int := c ? 1.5 : 2.5' -- EmitCast converts each branch with F2I
    if(cast_type && cast_type->GetType() != frontend::CLASS_TYPE && cast_type->GetType() != frontend::FLOAT_TYPE) {
      return false;
    }
    // A Float[] is a reference, an Int word. The base type's dimension, not
    // the eval type's: assigning to an element ('m[i, 0] := c ? 1.0 : 0.0')
    // replaces the eval type with the variable's, dimension and all.
    return base_type->GetDimension() == 0;

  case frontend::CLASS_TYPE:
    // an enum's value is an Int, which EmitCast converts as one
    return cast_type && cast_type->GetType() == frontend::FLOAT_TYPE && base_type->GetDimension() == 0 &&
      (SearchProgramEnums(base_type->GetName()) ||
       parsed_program->GetLinker()->SearchEnumLibraries(base_type->GetName(), parsed_program->GetLibUses()));

  default:
    return false;
  }
}

/****************************
 * Translates a 'Try()' intrinsic
 * in a method call chain.
 * Wraps remaining chain calls
 * in TRY_START/TRY_END.
 ****************************/
void IntermediateEmitter::EmitTryIntrinsic(MethodCall* method_call, Expression* expression, bool is_nested)
{
  long handler_label = ++unconditional_label;
  long end_label = ++unconditional_label;
  // A cast written on the receiver, 'b?->As(Dog)->Bark()', is guarded as the call is. It was made
  // before the region, and a value of another class ended the program: it is taken off and made
  // inside (a Nil casts to Nil, so the Nil test below is the same on either side of it). There
  // may be two of one cast, the variable's and the call's.
  std::vector<IntermediateInstruction*> receiver_casts;
  while(imm_block->GetLast() && (imm_block->GetLast()->GetType() == OBJ_INST_CAST || imm_block->GetLast()->GetType() == LIB_OBJ_INST_CAST)) {
    receiver_casts.insert(receiver_casts.begin(), imm_block->GetLast());
    imm_block->RemoveLast();
  }
  // before the Nil test and the region: every path passes here, whichever of
  // the guarded operands it goes on to evaluate (DeferConditionalOperand)
  const size_t region_mark = imm_block->GetSize();

  // Nothing the region consumes may be on the stack when it opens. TRY_START
  // records the operand stack position, and recovery unwinds DOWN to it
  // (#1067). The receiver -- and, on most emission paths, every guarded call's
  // arguments -- used to be pushed first, so the mark counted words the failing
  // call had already consumed. An interpreted callee faulting mid-expression
  // then left them below the mark: `r?->Div(1, 0) = Nil` compared stale
  // operands and answered false, a caller's pending argument read as Nil, and
  // every recovery leaked words until a loop of them overflowed the stack
  // (#1171). So the receiver is parked in the Try() slot across TRY_START and
  // the guarded calls' arguments are emitted inside the region, below.
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, STOR_INT_VAR, 0, LOCL));

  // A Nil receiver goes straight to the handler, before the region opens (so
  // no try record is pushed to unwind). It used to rely on the guarded call
  // faulting, and a method that never touches @self runs on Nil without one:
  // `n?->Zero() ?? -1` answered 0 for a Nil n. The zero test in ?? had hidden
  // that until value results stopped being tested against 0 (#1172).
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LOAD_INT_VAR, 0, LOCL));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, expression, cur_line_num, 0L));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, EQL_INT));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, JMP, handler_label, 1L));

  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, TRY_START, handler_label, -1));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LOAD_INT_VAR, 0, LOCL));
  for(IntermediateInstruction* receiver_cast : receiver_casts) {
    imm_block->AddInstruction(receiver_cast);
  }

  // skip Try() itself and process rest of chain
  // The receiver is already on the stack, so chained calls should be nested
  is_nested = true;
  method_call = method_call->GetMethodCall();
  MethodCall* last_call = nullptr;
  while(method_call) {
    const int result_kind = method_call->IsOtherwiseIntrinsic() ? GuardedResultKind(last_call) : GUARDED_REFERENCE;
    if(result_kind != GUARDED_REFERENCE) {
      // `s?->Size() ?? -1`: the guarded call yields a value type, which 0 cannot
      // stand in for -- Size() of "" IS 0 -- so the default replaces only a
      // failure, never a value. Testing the value against 0 made a real 0
      // indistinguishable from a recovered error (#1172). The handler takes the
      // default itself and the success path keeps the value as it is.
      //
      // A Float crosses the labels in a Float temporary of its own, not in the
      // and/or slot as an integer word (see EmitConditional on why).
      InstructionType stor_type = STOR_INT_VAR;
      InstructionType load_type = LOAD_INT_VAR;
      long result_id = 0;
      if(result_kind == GUARDED_FLOAT) {
        stor_type = STOR_FLOAT_VAR;
        load_type = LOAD_FLOAT_VAR;
        result_id = GuardedFloatTemp();
      }
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, stor_type, result_id, LOCL));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, TRY_END));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, JMP, end_label, -1));

      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LBL, handler_label));
      const std::vector<Expression*>& defaults = method_call->GetCallingParameters()->GetExpressions();
      // the default's postfix updates are made only when the default is taken
      // (DeferConditionalOperand)
      PostUpdateQueue outer_post_statements;
      BeginConditionalOperand(outer_post_statements);
      EmitExpression(defaults[0]);
      DeferConditionalOperand(outer_post_statements, region_mark);
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, stor_type, result_id, LOCL));
      new_char_str_count = 0;

      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LBL, end_label));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, load_type, result_id, LOCL));
      // A conversion of the '??' result -- `(p?->Ratio() ?? -1.5)->As(Int)`,
      // `f : Float := p?->Count() ?? -1` -- is of whichever value was taken,
      // so it is made here, once the two paths have met. It was made on the
      // default alone: the call's own value went on unconverted, a Float where
      // an Int was declared, and the loader refused the program.
      EmitCast(method_call);
      // the rest of the chain, after the Otherwise(), with no Nil test
      EmitOtherwiseIntrinsic(method_call, expression, true);
      return;
    }

    if(method_call->IsOtherwiseIntrinsic()) {
      // end try scope before Otherwise
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, STOR_INT_VAR, 0, LOCL));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, TRY_END));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, JMP, end_label, -1));

      // error handler: push Nil
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LBL, handler_label));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, expression, cur_line_num, 0L));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, STOR_INT_VAR, 0, LOCL));
      new_char_str_count = 0;

      // end of try
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LBL, end_label));

      // load try result and handle Otherwise
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LOAD_INT_VAR, 0, LOCL));
      EmitOtherwiseIntrinsic(method_call, expression);
      return;
    }

    // normal method call in chain: its arguments go under the receiver that is
    // on the stack (a '$' helper whose receiver is parameter 0 gets them from
    // EmitMethodCall instead), as in EmitExpression's chain
    //
    // The arguments are evaluated only for a receiver that is not Nil, so their
    // postfix updates are made only then (DeferConditionalOperand):
    // 'none?->Take(i++)' incremented i though the call, and its argument, were
    // skipped. They are made at the end of the statement, after the call, as
    // an unguarded call's are: 'r?->Take(@i++)' ran Take with @i already
    // updated while they were emitted here, before the call. The flag is set
    // once the arguments are on the stack, so a call that then raises an error
    // (recovered below) keeps its arguments' updates.
    PostUpdateQueue outer_post_statements;
    BeginConditionalOperand(outer_post_statements);
    const size_t arguments_mark = imm_block->GetSize();
    bool arguments_emitted = false;
    if(!ReceiverIsFirstParameter(method_call) && method_call->GetCallingParameters()) {
      const bool is_instance_call = (method_call->GetMethod() && !method_call->GetMethod()->IsStatic()) ||
        (method_call->GetLibraryMethod() && !method_call->GetLibraryMethod()->IsStatic());
      new_char_str_count = 0;
      EmitArgumentsUnderReceiver(method_call, expression, is_instance_call && !is_str_array);
      new_char_str_count = 0;
      DeferConditionalOperand(outer_post_statements, region_mark);
      arguments_emitted = true;
    }
    EmitMethodCall(method_call, is_nested);
    if(!arguments_emitted) {
      // EmitMethodCall emitted the arguments itself, and the call after them:
      // the flag is set where they start
      DeferConditionalOperand(outer_post_statements, region_mark, arguments_mark);
    }
    // subscript on the call result: 'provider?->Items()[0]'. The chain loops in
    // EmitExpression emit it; this one did not, so the array itself was left
    // where its element was expected.
    //
    // The subscript is evaluated only when the call before it returned, so its
    // postfix updates are the guarded path's, like the arguments' above. The
    // arguments' bracket is closed by now, and the updates went to the
    // statement's queue: `none?->Items()[i++] ?? -1` incremented i though
    // neither the call nor the subscript ran. The flag is set once the
    // subscript is on the stack, before the element is read: a subscript that
    // is out of bounds (an error, recovered below) keeps its updates, as a
    // call that raises keeps its arguments'.
    BeginConditionalOperand(outer_post_statements);
    size_t subscript_mark = END_OF_OPERAND;
    EmitCallIndices(method_call, &subscript_mark);
    DeferConditionalOperand(outer_post_statements, region_mark, subscript_mark);
    EmitCast(method_call);
    if(CastsCallResult(method_call)) {
      EmitClassCast(method_call);
    }

    // update is_nested
    if(method_call->GetMethod()) {
      Method* method = method_call->GetMethod();
      if(method->GetReturn()->GetType() == CLASS_TYPE && !CastsToScalar(method_call)) {
        bool is_enum = parsed_program->GetLinker()->SearchEnumLibraries(method->GetReturn()->GetName(), parsed_program->GetLibUses()) ||
          SearchProgramEnums(method->GetReturn()->GetName());
        is_nested = !is_enum;
      }
      else {
        is_nested = false;
      }
    }
    else if(method_call->GetLibraryMethod()) {
      LibraryMethod* lib_method = method_call->GetLibraryMethod();
      if(lib_method->GetReturn()->GetType() == CLASS_TYPE && !CastsToScalar(method_call)) {
        bool is_enum = parsed_program->GetLinker()->SearchEnumLibraries(lib_method->GetReturn()->GetName(), parsed_program->GetLibUses()) ||
          SearchProgramEnums(lib_method->GetReturn()->GetName());
        is_nested = !is_enum;
      }
      else {
        is_nested = false;
      }
    }
    else {
      is_nested = FunctionValueReturnsObject(method_call);
    }

    last_call = method_call;
    method_call = method_call->GetMethodCall();
  }

  // A guarded call that returns nothing -- `t?->Show()` with Show() ~ Nil --
  // leaves no word for the region's result: the store below then took a word
  // the region never pushed, and the program failed with a Nil dereference at
  // its first such call (#1113). Its result is Nil, as on the error path.
  if(last_call) {
    Type* last_rtrn = nullptr;
    if(last_call->GetMethod()) {
      last_rtrn = last_call->GetMethod()->GetReturn();
    }
    else if(last_call->GetLibraryMethod()) {
      last_rtrn = last_call->GetLibraryMethod()->GetReturn();
    }
    if(last_rtrn && last_rtrn->GetType() == frontend::NIL_TYPE) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, expression, cur_line_num, 0L));
    }
  }

  // end of chain without Otherwise - store result and end try
  //
  // A Float result ('x := p?->Ratio();') is a Float on both paths: the value,
  // or 0.0 where the others yield Nil. It went through the and/or slot as an
  // integer word, and the Nil path's was an integer 0.
  if(GuardedResultKind(last_call) == GUARDED_FLOAT) {
    const long result_id = GuardedFloatTemp();
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, STOR_FLOAT_VAR, result_id, LOCL));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, TRY_END));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, JMP, end_label, -1));

    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LBL, handler_label));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LOAD_FLOAT_LIT, (FLOAT_VALUE)0.0));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, STOR_FLOAT_VAR, result_id, LOCL));
    new_char_str_count = 0;

    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LBL, end_label));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LOAD_FLOAT_VAR, result_id, LOCL));
    return;
  }

  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, STOR_INT_VAR, 0, LOCL));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, TRY_END));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, JMP, end_label, -1));

  // error handler: push Nil
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LBL, handler_label));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, expression, cur_line_num, 0L));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, STOR_INT_VAR, 0, LOCL));
  new_char_str_count = 0;

  // end
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LBL, end_label));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LOAD_INT_VAR, 0, LOCL));
}

/****************************
 * The Float local a '?->' region's Float result waits in while the value path
 * and the error path meet. One per method: a region reads it back before
 * anything else can store to it, as the regions share the and/or slot.
 ****************************/
long IntermediateEmitter::GuardedFloatTemp()
{
  if(guarded_float_temp < 0) {
    guarded_float_temp = NewHiddenLocal(FLOAT_PARM, L"#guarded_float#");
  }

  return guarded_float_temp;
}

/****************************
 * Translates an 'Otherwise()'
 * intrinsic in a method call
 * chain. Receiver value is
 * already on the stack.
 ****************************/
void IntermediateEmitter::EmitOtherwiseIntrinsic(MethodCall* method_call, Expression* expression, bool value_resolved)
{
  // value_resolved: a Try() region already chose between the value and the
  // default (#1172); only the chain after the Otherwise() is left to emit
  if(!value_resolved) {
  long end_label = ++unconditional_label;
  // before the Nil test (DeferConditionalOperand)
  const size_t split_mark = imm_block->GetSize();

  // save receiver to var 0
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, STOR_INT_VAR, 0, LOCL));

  // nil check: var 0 != 0
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LOAD_INT_VAR, 0, LOCL));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, expression, cur_line_num, 0L));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, NEQL_INT));

  // jump if not Nil
  long skip_label = ++conditional_label;
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, JMP, skip_label, 1L));

  // Nil path: evaluate default expression
  const std::vector<Expression*>& args = method_call->GetCallingParameters()->GetExpressions();
  // The default is a whole expression of its own: a string literal in it must not
  // pair with one the receiver left counted (EmitCharacterString swaps the second
  // of a pair under the first). `("q" ?? "x")` got a SWAP_INT here that put the
  // word under the receiver's into the slot instead of the default.
  new_char_str_count = 0;
  // the default's postfix updates are made on the Nil path alone
  // (DeferConditionalOperand)
  PostUpdateQueue outer_post_statements;
  BeginConditionalOperand(outer_post_statements);
  EmitExpression(args[0]);
  DeferConditionalOperand(outer_post_statements, split_mark);
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, STOR_INT_VAR, 0, LOCL));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, JMP, end_label, -1));
  new_char_str_count = 0;

  // not Nil: keep receiver
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LBL, skip_label));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LBL, end_label));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LOAD_INT_VAR, 0, LOCL));
  // a conversion of the result is of whichever value was taken (see the
  // value default in EmitTryIntrinsic), and so is the check of its class
  EmitCast(method_call);
  if(IsOwnClassCast(method_call)) {
    EmitClassCast(method_call);
  }
  }

  // Emit the rest of the chain, the way EmitTryIntrinsic does. Both callers
  // break out of their chain loop right after calling this, so without it
  // anything written after Otherwise() is dropped -- silently, producing a
  // wrong value rather than an error: 'x->Otherwise("abc")->ToUpper()' yielded
  // "abc", and a second Otherwise (which is what 'a ?? b ?? c' desugars to)
  // never ran at all.
  //
  // The result is on the stack, so chained calls are nested. A chained
  // Otherwise() recurses here and re-consumes that value as its receiver.
  MethodCall* tail_call = method_call->GetMethodCall();
  // Nested only for an object result. A value -- `(x ?? -1)->PrintLine()` --
  // is the receiver of a static $Int/$Char helper, which takes it as parameter
  // 0 and still needs the instance word; passing it as nested dropped that
  // word and the call crashed with no output (#1172).
  Type* otherwise_type = method_call->GetEvalType();
  bool is_nested = otherwise_type && otherwise_type->GetType() == frontend::CLASS_TYPE && otherwise_type->GetDimension() == 0 &&
    !parsed_program->GetLinker()->SearchEnumLibraries(otherwise_type->GetName(), parsed_program->GetLibUses()) &&
    !SearchProgramEnums(otherwise_type->GetName());
  while(tail_call) {
    if(tail_call->IsTryIntrinsic()) {
      EmitTryIntrinsic(tail_call, expression, is_nested);
      return;
    }

    if(tail_call->IsOtherwiseIntrinsic()) {
      EmitOtherwiseIntrinsic(tail_call, expression);
      return;
    }

    // the call's arguments go under the receiver on the stack, as in
    // EmitTryIntrinsic's chain: this loop emitted none, so
    // `(s?->ToUpper() ?? "x")->Equals("ABC")` ran Equals with no argument
    // and crashed (#1172)
    if(!ReceiverIsFirstParameter(tail_call) && tail_call->GetCallingParameters()) {
      const bool is_instance_call = (tail_call->GetMethod() && !tail_call->GetMethod()->IsStatic()) ||
        (tail_call->GetLibraryMethod() && !tail_call->GetLibraryMethod()->IsStatic());
      new_char_str_count = 0;
      EmitArgumentsUnderReceiver(tail_call, expression, is_instance_call && !is_str_array);
      new_char_str_count = 0;
    }

    EmitMethodCall(tail_call, is_nested);
    // subscript on the call result: '(provider ?? fallback)->Items()[0]' (see
    // EmitTryIntrinsic)
    EmitCallIndices(tail_call);
    EmitCast(tail_call);
    if(CastsCallResult(tail_call)) {
      EmitClassCast(tail_call);
    }

    // update is_nested
    if(tail_call->GetMethod()) {
      Method* method = tail_call->GetMethod();
      if(method->GetReturn()->GetType() == CLASS_TYPE && !CastsToScalar(tail_call)) {
        const bool is_enum = parsed_program->GetLinker()->SearchEnumLibraries(method->GetReturn()->GetName(), parsed_program->GetLibUses()) ||
          SearchProgramEnums(method->GetReturn()->GetName());
        is_nested = !is_enum;
      }
      else {
        is_nested = false;
      }
    }
    else if(tail_call->GetLibraryMethod()) {
      LibraryMethod* lib_method = tail_call->GetLibraryMethod();
      if(lib_method->GetReturn()->GetType() == CLASS_TYPE && !CastsToScalar(tail_call)) {
        const bool is_enum = parsed_program->GetLinker()->SearchEnumLibraries(lib_method->GetReturn()->GetName(), parsed_program->GetLibUses()) ||
          SearchProgramEnums(lib_method->GetReturn()->GetName());
        is_nested = !is_enum;
      }
      else {
        is_nested = false;
      }
    }
    else {
      is_nested = FunctionValueReturnsObject(method_call);
    }

    tail_call = tail_call->GetMethodCall();
  }
}

// EffectiveStackType lives in tree.h: context.cpp needs it too.

/****************************
 * Translates character std::wstring.
 * This creates a new byte array
 * and copies content.
 ****************************/
void IntermediateEmitter::EmitCharacterString(CharacterString* char_str)
{
  cur_line_num = char_str->GetLineNumber();

  std::vector<CharacterStringSegment*> segments = char_str->GetSegments();
  for(size_t i = 0; i < segments.size(); ++i) {
    if(i == 0) {
      EmitCharacterStringSegment(segments[i], char_str);
    }
    else {
      EmitAppendCharacterStringSegment(segments[i], char_str);
    }
  }

  if(segments.size() > 1) {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, cur_line_num, LOAD_INT_VAR,
                                                                               char_str->GetConcat()->GetId(), LOCL));
  }
}

void IntermediateEmitter::EmitAppendCharacterStringSegment(CharacterStringSegment* segment, CharacterString* char_str)
{
  cur_line_num = char_str->GetLineNumber();

  SymbolEntry* concat_entry = char_str->GetConcat();
  if(segment->GetType() == STRING) {
    EmitCharacterStringSegment(segment, nullptr);
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LOAD_INT_VAR,
                                                                               concat_entry->GetId(), LOCL));
    if(is_lib) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LIB_MTHD_CALL, 0,
                                                                                 L"System.String",
                                                                                 L"System.String:Append:o.System.String,"));
    }
    else {
      LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:o.System.String,");
#ifdef _DEBUG
      assert(string_append_method);
#endif
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, MTHD_CALL,
                                                                                 (INT_VALUE)string_cls->GetId(),
                                                                                 string_append_method->GetId(), 0L));
    }
  }
  else if(segment->GetType() == ENTRY) {
    SymbolEntry* var_entry = segment->GetEntry();
    MemoryContext mem_context;
    if(var_entry->IsLocal()) {
      mem_context = LOCL;
    }
    else if(var_entry->IsStatic()) {
      mem_context = CLS;
    }
    else {
      mem_context = INST;
    }

    // emit the correct context
    if(mem_context == INST) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LOAD_INST_MEM));
    }
    else if(mem_context == CLS) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LOAD_CLS_MEM));
    }

    switch(var_entry->GetType()->GetType()) {
    case frontend::BOOLEAN_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LOAD_INT_VAR,
        var_entry->GetId(), mem_context));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LOAD_INT_VAR,
        concat_entry->GetId(), LOCL));
      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LIB_MTHD_CALL, 0,
          L"System.String", L"System.String:Append:l,"));
      }
      else {
        LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:l,");
#ifdef _DEBUG
        assert(string_append_method);
#endif
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, MTHD_CALL,
          (INT_VALUE)string_cls->GetId(),
          string_append_method->GetId(), 0L));
      }
      new_char_str_count = 0;
      break;

    case frontend::BYTE_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LOAD_INT_VAR,
        var_entry->GetId(), mem_context));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LOAD_INT_VAR,
        concat_entry->GetId(), LOCL));
      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LIB_MTHD_CALL, 0,
          L"System.String", L"System.String:Append:b,"));
      }
      else {
        LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:b,");
#ifdef _DEBUG
        assert(string_append_method);
#endif
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, MTHD_CALL,
          (INT_VALUE)string_cls->GetId(),
          string_append_method->GetId(), 0L));
      }
      new_char_str_count = 0;
      break;

    case frontend::CHAR_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LOAD_INT_VAR,
        var_entry->GetId(), mem_context));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LOAD_INT_VAR,
        concat_entry->GetId(), LOCL));
      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LIB_MTHD_CALL, 0,
          L"System.String", L"System.String:Append:c,"));
      }
      else {
        LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:c,");
#ifdef _DEBUG
        assert(string_append_method);
#endif
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, MTHD_CALL,
          (INT_VALUE)string_cls->GetId(),
          string_append_method->GetId(), 0L));
      }
      new_char_str_count = 0;
      break;

    case frontend::INT_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LOAD_INT_VAR,
        var_entry->GetId(), mem_context));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LOAD_INT_VAR,
        concat_entry->GetId(), LOCL));
      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LIB_MTHD_CALL, 0,
          L"System.String", L"System.String:Append:i,"));
      }
      else {
        LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:i,");
#ifdef _DEBUG
        assert(string_append_method);
#endif
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, MTHD_CALL,
          (INT_VALUE)string_cls->GetId(),
          string_append_method->GetId(), 0L));
      }
      new_char_str_count = 0;
      break;

    case frontend::FLOAT_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LOAD_FLOAT_VAR,
        var_entry->GetId(), mem_context));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LOAD_INT_VAR,
        concat_entry->GetId(), LOCL));
      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LIB_MTHD_CALL, 0,L"System.String", L"System.String:Append:f,"));
      }
      else {
        LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:f,");
#ifdef _DEBUG
        assert(string_append_method);
#endif
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, MTHD_CALL, string_cls->GetId(), string_append_method->GetId(), 0L));
      }
      new_char_str_count = 0;
      break;

    case frontend::CLASS_TYPE: {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LOAD_INT_VAR,
        var_entry->GetId(), mem_context));
      const bool is_string = var_entry->GetType()->GetName() == L"System.String" || var_entry->GetType()->GetName() == L"String";
      EmitInterpolatedObject(char_str, is_string, segment->GetMethod(), segment->GetLibraryMethod());
      new_char_str_count = 0;
    }
      break;

    default:
      break;
    }
  }
  // EXPRESSION type - method calls, array access, etc.
  else if(segment->GetType() == EXPRESSION) {
    Expression* expr = segment->GetExpression();
    // The END of the chain, not the head: `{$s->ToUpper()->Size()}` pushes an Int
    // while the expression's own eval type is String, and the Append overload is
    // chosen from this. Picking the object overload for an Int made Append
    // dereference the integer (#1107).
    Type* eval_type = EffectiveStackType(expr);

    // Save and reset new_char_str_count to prevent SWAP_INT from being emitted
    // when emitting nested CharacterString expressions
    int saved_char_str_count = new_char_str_count;
    new_char_str_count = 0;

    // Emit the expression
    EmitExpression(expr);

    // Restore count (will be reset to 0 at end of this block anyway)
    new_char_str_count = saved_char_str_count;

    // Handle based on result type
    switch(eval_type->GetType()) {
    case frontend::BOOLEAN_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LOAD_INT_VAR,
        concat_entry->GetId(), LOCL));
      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LIB_MTHD_CALL, 0,
          L"System.String", L"System.String:Append:l,"));
      }
      else {
        LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:l,");
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, MTHD_CALL,
          (INT_VALUE)string_cls->GetId(), string_append_method->GetId(), 0L));
      }
      break;

    case frontend::BYTE_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LOAD_INT_VAR,
        concat_entry->GetId(), LOCL));
      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LIB_MTHD_CALL, 0,
          L"System.String", L"System.String:Append:b,"));
      }
      else {
        LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:b,");
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, MTHD_CALL,
          (INT_VALUE)string_cls->GetId(), string_append_method->GetId(), 0L));
      }
      break;

    case frontend::CHAR_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LOAD_INT_VAR,
        concat_entry->GetId(), LOCL));
      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LIB_MTHD_CALL, 0,
          L"System.String", L"System.String:Append:c,"));
      }
      else {
        LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:c,");
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, MTHD_CALL,
          (INT_VALUE)string_cls->GetId(), string_append_method->GetId(), 0L));
      }
      break;

    case frontend::INT_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LOAD_INT_VAR,
        concat_entry->GetId(), LOCL));
      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LIB_MTHD_CALL, 0,
          L"System.String", L"System.String:Append:i,"));
      }
      else {
        LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:i,");
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, MTHD_CALL,
          (INT_VALUE)string_cls->GetId(), string_append_method->GetId(), 0L));
      }
      break;

    case frontend::FLOAT_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LOAD_INT_VAR,
        concat_entry->GetId(), LOCL));
      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LIB_MTHD_CALL, 0,
          L"System.String", L"System.String:Append:f,"));
      }
      else {
        LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:f,");
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, MTHD_CALL,
          (INT_VALUE)string_cls->GetId(), string_append_method->GetId(), 0L));
      }
      break;

    case frontend::CLASS_TYPE: {
      const bool is_string = eval_type->GetName() == L"System.String" || eval_type->GetName() == L"String";
      EmitInterpolatedObject(char_str, is_string, segment->GetMethod(), segment->GetLibraryMethod());
    }
      break;

    default:
      break;
    }
    new_char_str_count = 0;
  }
}

/****************************
 * Appends an interpolated object, which is on the stack, to the string being built: a String
 * directly, anything else through its ToString. A Nil reads as "Nil" rather than stopping the
 * program (String->Append(Nil) itself still raises). The value goes through a temporary and
 * the branches join on an empty working stack, as the JIT requires at a label. A value with
 * no ToString is an enum or consts Int, for which 0 is a value, so it is never tested.
 ****************************/
void IntermediateEmitter::EmitInterpolatedObject(CharacterString* char_str, bool is_string, Method* inst_mthd, LibraryMethod* inst_lib_mthd)
{
  SymbolEntry* concat_entry = char_str->GetConcat();
  const bool is_object = is_string || inst_mthd || inst_lib_mthd;
  if(char_str->GetNilStringId() < 0 || !is_object) {
    EmitAppendObject(concat_entry, is_string, inst_mthd, inst_lib_mthd);
    return;
  }

  // (declared as what it holds: an instance of the class whose ToString is called)
  const std::wstring class_name = is_string ? std::wstring(L"System.String") :
    (inst_mthd ? inst_mthd->GetClass()->GetName() : inst_lib_mthd->GetLibraryClass()->GetName());
  std::map<std::wstring, long>::iterator known_temp = nil_temps.find(class_name);
  if(known_temp == nil_temps.end()) {
    known_temp = nil_temps.insert(std::make_pair(class_name, NewHiddenLocal(OBJ_PARM, L"#_var_interp_#", class_name))).first;
  }
  const long nil_temp = known_temp->second;

  const long nil_label = ++conditional_label;
  const long end_label = ++unconditional_label;

  // test the value for Nil
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, STOR_INT_VAR, nil_temp, LOCL));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, char_str, cur_line_num, 0));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LOAD_INT_VAR, nil_temp, LOCL));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, EQL_INT));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, JMP, nil_label, 1L));

  // a value: append it as before
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LOAD_INT_VAR, nil_temp, LOCL));
  EmitAppendObject(concat_entry, is_string, inst_mthd, inst_lib_mthd);
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, JMP, end_label, -1L));

  // Nil: append the literal "Nil"
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LBL, nil_label));
  const std::wstring nil_text = L"Nil";
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, char_str, cur_line_num, (INT_VALUE)nil_text.size()));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, NEW_CHAR_ARY, 1L));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, char_str, cur_line_num, char_str->GetNilStringId()));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, char_str, cur_line_num, instructions::CPY_CHAR_STR_ARY));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, TRAP_RTRN, 3L));
  if(is_lib) {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LIB_NEW_OBJ_INST, L"System.String"));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LIB_MTHD_CALL, 0L,
                                                                               L"System.String", L"System.String:New:c*,"));
  }
  else {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, NEW_OBJ_INST, string_cls_id));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, MTHD_CALL, string_cls_id, 2L, 0L));
  }
  EmitAppendObject(concat_entry, true, nullptr, nullptr);

  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LBL, end_label));
}

// appends the String or object on the stack to the string being built
void IntermediateEmitter::EmitAppendObject(SymbolEntry* concat_entry, bool is_string, Method* inst_mthd, LibraryMethod* inst_lib_mthd)
{
  if(!is_string) {
    EmitConcatToString(concat_entry, inst_mthd, inst_lib_mthd);
    return;
  }

  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, LOAD_INT_VAR, concat_entry->GetId(), LOCL));
  if(is_lib) {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, LIB_MTHD_CALL, 0, L"System.String", L"System.String:Append:o.System.String,"));
  }
  else {
    LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:o.System.String,");
#ifdef _DEBUG
    assert(string_append_method);
#endif
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, MTHD_CALL, (INT_VALUE)string_cls->GetId(), string_append_method->GetId(), 0L));
  }
}

void IntermediateEmitter::EmitConcatToString(SymbolEntry* concat_entry, Method* inst_mthd, LibraryMethod* inst_lib_mthd) {
  // No ToString: the analyzer only lets an enum or consts value through without
  // one, and those are Int values on the stack -- append the integer.
  if(!inst_mthd && !inst_lib_mthd) {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, LOAD_INT_VAR, concat_entry->GetId(), LOCL));
    if(is_lib) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, LIB_MTHD_CALL, 0, L"System.String", L"System.String:Append:i,"));
    }
    else {
      LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:i,");
#ifdef _DEBUG
      assert(string_append_method);
#endif
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, MTHD_CALL, string_cls->GetId(), string_append_method->GetId(), 0L));
    }
    return;
  }

  // Call ToString method if provided (for program or library classes)
  if(inst_mthd || inst_lib_mthd) {
    // library output
    if(is_lib) {
      // program class
      if(inst_mthd) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, LIB_MTHD_CALL, 0, inst_mthd->GetClass()->GetName(), inst_mthd->GetEncodedName()));
      }
      // library class
      else {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, LIB_MTHD_CALL, 0, inst_lib_mthd->GetLibraryClass()->GetName(), inst_lib_mthd->GetName()));
      }
    }
    else {
      // program class
      if(inst_mthd) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, MTHD_CALL, inst_mthd->GetClass()->GetId(), inst_mthd->GetId(), 0L));

      }
      // library class
      else {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, MTHD_CALL, inst_lib_mthd->GetLibraryClass()->GetId(), inst_lib_mthd->GetId(), 0L));
      }
    }
  }

  // append string value
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, LOAD_INT_VAR,  concat_entry->GetId(), LOCL));
  if(is_lib) {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, LIB_MTHD_CALL, 0, L"System.String", L"System.String:Append:o.System.String,"));
  }
  else {
    LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:o.System.String,");
#ifdef _DEBUG
    assert(string_append_method);
#endif
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(cur_line_num, MTHD_CALL, string_cls->GetId(), string_append_method->GetId(), 0L));
  }
}

void IntermediateEmitter::EmitCharacterStringSegment(CharacterStringSegment* segment, CharacterString* char_str)
{
#ifdef _SYSTEM
  if(string_cls_id < 0) {
    Class* klass = SearchProgramClasses(L"System.String");
#ifdef _DEBUG
    assert(klass);
#endif
    string_cls_id = klass->GetId();
  }
#endif

  if(segment->GetString().size() > 0) {
    // copy and create Char[]
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, char_str, cur_line_num, segment->GetString().size()));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, NEW_CHAR_ARY, 1L));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, char_str, cur_line_num, segment->GetId()));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, char_str, cur_line_num, instructions::CPY_CHAR_STR_ARY));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, TRAP_RTRN, 3L));

    // 'New(Char[])' ends a string at the first NUL, as a C buffer does. A literal
    // that holds one is made with its offset and length.
    const bool has_nul = segment->GetString().find(L'\0') != std::wstring::npos;
    if(has_nul) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, char_str, cur_line_num, 0));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, char_str, cur_line_num, segment->GetString().size()));
    }

    // create 'System.String' instance
    if(is_lib) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LIB_NEW_OBJ_INST, L"System.String"));
    }
    else {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, NEW_OBJ_INST, string_cls_id));
    }
    // note: method ID is position dependent
    if(is_lib) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LIB_MTHD_CALL, 0L,
                                                                                 L"System.String", has_nul ? L"System.String:New:c*,i,i," : L"System.String:New:c*,"));
    }
    else {
      long new_id = 2;
      if(has_nul) {
#ifdef _SYSTEM
        Method* ranged = SearchProgramClasses(L"System.String")->GetMethod(L"System.String:New:c*,i,i,");
#else
        LibraryMethod* ranged = string_cls->GetMethod(L"System.String:New:c*,i,i,");
#endif
        new_id = ranged->GetId();
      }
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, MTHD_CALL, string_cls_id, new_id, 0L));
    }
  }
  else {
    // create 'System.String' instance
    if(is_lib) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LIB_NEW_OBJ_INST, L"System.String"));
    }
    else {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, NEW_OBJ_INST, string_cls_id));
    }
    // note: method ID is position dependent
    if(is_lib) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, LIB_MTHD_CALL, 0L,
                                                                                 L"System.String", L"System.String:New:"));
    }
    else {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, MTHD_CALL, string_cls_id, 0L, 0L));
    }
  }

  if(char_str && char_str->GetConcat()) {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, STOR_INT_VAR, char_str->GetConcat()->GetId(), LOCL));
  }
  // check for stack swap
  new_char_str_count++;
  if(char_str && !is_str_array && new_char_str_count >= 2) {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, char_str, cur_line_num, SWAP_INT));
    new_char_str_count = 0;
  }
}

/****************************
 * Emits a jump to 'target_label' taken when 'expression' is 'jump_if_true'.
 * `&`, `|` and `<>` (which the parser spells as `x <> true`) become
 * short-circuit jumps: the source-left operand is evaluated first and the
 * source-right one only when the left did not decide -- the same order as
 * EmitAndOr -- but no value is produced, so nothing has to cross a label
 * through the slot-0 temporary that value-context connectives still need.
 * Every comparison lands right before the JMP that consumes it, the shape
 * both JIT backends fuse into a compare-and-branch.
 ****************************/
void IntermediateEmitter::EmitBranch(Expression* expression, long target_label, bool jump_if_true)
{
  CheckStack(expression);
  const ExpressionType type = expression->GetExpressionType();
  if(type == AND_EXPR || type == OR_EXPR) {
    CalculatedExpression* calc = static_cast<CalculatedExpression*>(expression);
    cur_line_num = calc->GetLineNumber();
    // ParseLogic stores the source-left operand in 'right' and the source-right
    // operand in 'left'
    Expression* first = calc->GetRight();
    Expression* second = calc->GetLeft();
    // AND is false as soon as one side is false; OR is true as soon as one side
    // is true. When the jump's sense matches that, both sides jump straight to
    // the target; otherwise the first side skips past the second side's test.
    const bool is_and = (type == AND_EXPR);
    // In a statement's condition each operand's postfix updates are emitted
    // before its own jump (below). In the test of '?:' they wait for the end
    // of the enclosing statement, and the second operand's must then wait
    // behind a flag (DeferConditionalOperand): `(a & (i++ > 0)) ? 1 : 2`
    // incremented i for a false a, which never evaluated 'i++ > 0'. The
    // operand ends in a jump, so the flag is set where it starts.
    const size_t split_mark = imm_block->GetSize();
    PostUpdateQueue outer_post_statements;
    if(is_and != jump_if_true) {
      EmitBranch(first, target_label, jump_if_true);
      const size_t second_mark = imm_block->GetSize();
      BeginConditionalOperand(outer_post_statements);
      EmitBranch(second, target_label, jump_if_true);
      DeferConditionalOperand(outer_post_statements, split_mark, second_mark);
    }
    else {
      const long skip_label = ++conditional_label;
      EmitBranch(first, skip_label, !jump_if_true);
      const size_t second_mark = imm_block->GetSize();
      BeginConditionalOperand(outer_post_statements);
      EmitBranch(second, target_label, jump_if_true);
      DeferConditionalOperand(outer_post_statements, split_mark, second_mark);
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LBL, skip_label));
    }
    return;
  }
  // logical not: `<> x` parses as `x <> true` (operand in 'left', literal in
  // 'right') -- invert the jump instead of comparing against the literal
  if(type == NEQL_EXPR) {
    CalculatedExpression* calc = static_cast<CalculatedExpression*>(expression);
    Expression* left = calc->GetLeft();
    Expression* right = calc->GetRight();
    if(left && right && right->GetExpressionType() == BOOLEAN_LIT_EXPR &&
       static_cast<BooleanLiteral*>(right)->GetValue() &&
       left->GetEvalType() && left->GetEvalType()->GetType() == BOOLEAN_TYPE) {
      EmitBranch(left, target_label, !jump_if_true);
      return;
    }
  }
  // anything else: evaluate, then jump on the value
  EmitExpression(expression);
  // The postfix updates of a statement's condition (EmitConditionBranch) run
  // here, between the test and the jump, so both sides of the branch have
  // them -- and, for an operand of '&'/'|', only when that operand was
  // evaluated. They are assignments: the tested value waits on the stack.
  //
  // The test of '?:' is the exception (the flag is off): it is always
  // evaluated, so its updates stay the enclosing statement's.
  if(branch_emits_post_statements) {
    EmitPostStatements();
  }
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, JMP, target_label, jump_if_true ? 1L : 0L));
  // The jump consumed the value, and with it any string literal the test pushed
  // ('s = "hi"'). The count of literals waiting to be paired must not carry into
  // what follows: the first literal of the branch's body counted as a second one
  // and got a SWAP_INT over a stack of one, which the load-time verifier refuses.
  new_char_str_count = 0;
}

/****************************
 * Translates a calculation
 ****************************/
void IntermediateEmitter::EmitAndOr(CalculatedExpression* expression)
{
  cur_line_num = expression->GetLineNumber();

  switch(expression->GetExpressionType()) {
  case AND_EXPR: {
    // The parser stores the source-LEFT operand in 'right' (ParseLogic swaps
    // them), so this evaluates left to right and short-circuits: the source-
    // right operand runs only when the left was true. The value must reach
    // the join through slot 0 (the JIT needs an empty working stack at a
    // label); in a condition EmitBranch avoids the temporary altogether.
    const size_t split_mark = imm_block->GetSize();
    EmitExpression(expression->GetRight());
    long label = ++conditional_label;
    // AND jump
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, JMP, label, 1L));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, expression, cur_line_num, 0L));
    EmitAndOrStore(current_statement, expression, STOR_INT_VAR, INT_PARM);
    long end = ++unconditional_label;
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, JMP, end, -1));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LBL, label));
    // emit left: the operand the short circuit skips, so its postfix updates
    // are made only when it is evaluated (DeferConditionalOperand):
    // 'false & (i++ > 0)' incremented i
    PostUpdateQueue outer_post_statements;
    BeginConditionalOperand(outer_post_statements);
    EmitExpression(expression->GetLeft());
    DeferConditionalOperand(outer_post_statements, split_mark);
    EmitAndOrStore(current_statement, expression, STOR_INT_VAR, INT_PARM);
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LBL, end));
  }
    break;

  case OR_EXPR: {
    // emit right
    const size_t split_mark = imm_block->GetSize();
    EmitExpression(expression->GetRight());
    long label = ++conditional_label;
    // OR jump
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, JMP, label, 0L));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, expression, cur_line_num, 1L));
    EmitAndOrStore(current_statement, expression, STOR_INT_VAR, INT_PARM);
    long end = ++unconditional_label;
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, JMP, end, -1));
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LBL, label));
    // emit left: skipped when the first operand is true (see AND_EXPR)
    PostUpdateQueue outer_post_statements;
    BeginConditionalOperand(outer_post_statements);
    EmitExpression(expression->GetLeft());
    DeferConditionalOperand(outer_post_statements, split_mark);
    EmitAndOrStore(current_statement, expression, STOR_INT_VAR, INT_PARM);
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LBL, end));
  }
    break;

  default:
    break;
  }
}

/****************************
 * True when the expression evaluates to a scalar Float VALUE: either a
 * dimension-0 Float, or an INDEXED Float array access (the element). An
 * unindexed Float array variable compares as a reference (integer compare).
 * Used to pick EQL_FLOAT/NEQL_FLOAT vs EQL_INT/NEQL_INT; the old
 * dimension-only test classified `values[i] <> values[j]` as an integer
 * compare, which bit-compared floats in the interpreter and crashed the
 * JIT compiler (int compare handed XMM operands).
 ****************************/
static bool IsScalarFloat(frontend::Expression* e)
{
  // The comparison opcode must match what the operand actually pushes, not what
  // the sub-expression's own eval type says -- see EffectiveStackType.
  frontend::Type* type = EffectiveStackType(e);

  if(!type || type->GetType() != frontend::FLOAT_TYPE) {
    return false;
  }

  if(type->GetDimension() < 1) {
    return true;
  }

  if(e->GetExpressionType() == frontend::VAR_EXPR) {
    frontend::Variable* var = static_cast<frontend::Variable*>(e);
    if(var->GetIndices()) {
      return true;
    }
  }

  return false;
}

/****************************
 * Translates a calculation
 ****************************/
void IntermediateEmitter::EmitCalculation(CalculatedExpression* expression)
{
  cur_line_num = expression->GetLineNumber();

  Expression* right = expression->GetRight();
  // EmitExpression emits an operand's whole attached call chain, with the calls'
  // arguments, casts and Try()/Otherwise() handling. A nested calculation used to
  // be emitted here by hand, with only its FIRST attached call, so
  // '(a * b)->Sin()->Abs()->Log() * 2.0' silently dropped Abs() and Log().
  EmitExpression(right);

  Expression* left = expression->GetLeft();
  // EmitExpression emits an operand's whole attached call chain, with the calls'
  // arguments, casts and Try()/Otherwise() handling. A nested calculation used to
  // be emitted here by hand, with only its FIRST attached call, so
  // '(a * b)->Sin()->Abs()->Log() * 2.0' silently dropped Abs() and Log().
  EmitExpression(left);

  EntryType eval_type = expression->GetEvalType()->GetType();
  switch(expression->GetExpressionType()) {
  case EQL_EXPR:
    if(IsScalarFloat(left) || IsScalarFloat(right)) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, EQL_FLOAT));
    } else {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, EQL_INT));
    }
    EmitCast(expression);
    break;

  case NEQL_EXPR:
    if(IsScalarFloat(left) || IsScalarFloat(right)) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, NEQL_FLOAT));
    } else {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, NEQL_INT));
    }
    EmitCast(expression);
    break;

  case LES_EXPR:
    if(IsScalarFloat(left) || IsScalarFloat(right)) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LES_FLOAT));
    } else {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LES_INT));
    }
    EmitCast(expression);
    break;

  case GTR_EXPR:
    if(IsScalarFloat(left) || IsScalarFloat(right)) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, GTR_FLOAT));
    } else {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, GTR_INT));
    }
    EmitCast(expression);
    break;

  case LES_EQL_EXPR:
    if(IsScalarFloat(left) || IsScalarFloat(right)) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LES_EQL_FLOAT));
    } else {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LES_EQL_INT));
    }
    EmitCast(expression);
    break;

  case GTR_EQL_EXPR:
    if(IsScalarFloat(left) || IsScalarFloat(right)) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, GTR_EQL_FLOAT));
    } else {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, GTR_EQL_INT));
    }
    EmitCast(expression);
    break;

  case ADD_EXPR:
    if(eval_type == frontend::FLOAT_TYPE) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, ADD_FLOAT));
    } else {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, ADD_INT));
    }
    EmitCast(expression);
    break;

  case SUB_EXPR:
    if(eval_type == frontend::FLOAT_TYPE) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, SUB_FLOAT));
    } else {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, SUB_INT));
    }
    EmitCast(expression);
    break;

  case MUL_EXPR:
    if(eval_type == frontend::FLOAT_TYPE) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, MUL_FLOAT));
    } else {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, MUL_INT));
    }
    EmitCast(expression);
    break;

  case DIV_EXPR:
    if(eval_type == frontend::FLOAT_TYPE) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, DIV_FLOAT));
    } else {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, DIV_INT));
    }
    EmitCast(expression);
    break;

  case MOD_EXPR:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, MOD_INT));
    EmitCast(expression);
    break;

  case SHL_EXPR:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, SHL_INT));
    EmitCast(expression);
    break;

  case SHR_EXPR:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, SHR_INT));
    EmitCast(expression);
    break;

  case BIT_AND_EXPR:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, BIT_AND_INT));
    EmitCast(expression);
    break;

  case BIT_OR_EXPR:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, BIT_OR_INT));
    EmitCast(expression);
    break;

  case BIT_XOR_EXPR:
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, BIT_XOR_INT));
    EmitCast(expression);
    break;

  default:
    break;
  }
}

/****************************
 * Translates a type cast
 ****************************/
/****************************
 * Byte narrowing (#1176): a value
 * that lands in a scalar Byte -- a
 * store, parameter, return or cast --
 * keeps its low 8 bits, exactly as a
 * Byte[] element store does. The mask
 * is plain bytecode, so the interpreter,
 * both JITs and the optimizer agree on it.
 ****************************/
bool IntermediateEmitter::IsScalarByte(Type* type)
{
  return type && type->GetType() == frontend::BYTE_TYPE && type->GetDimension() == 0;
}

void IntermediateEmitter::EmitByteNarrowing()
{
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, cur_line_num, 0xff));
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, cur_line_num, BIT_AND_INT));
}

// True when the value 'expression' leaves on the stack is already 0..255: a
// Byte variable or Byte[] element, a cast to Byte (EmitCast masked it), or a
// literal in range. Anything computed -- 'b + 1', a call -- is masked.
bool IntermediateEmitter::IsByteNarrowed(Expression* expression)
{
  if(!expression || expression->GetMethodCall()) {
    return false;
  }

  if(expression->GetCastType()) {
    return IsScalarByte(expression->GetCastType());
  }

  switch(expression->GetExpressionType()) {
  // the declared type, not the eval type: an Int variable stored into a Byte
  // carries the target's type as its eval type
  case VAR_EXPR: {
    Variable* variable = static_cast<Variable*>(expression);
    SymbolEntry* entry = variable->GetEntry();
    if(!entry || !entry->GetType() || entry->GetType()->GetType() != frontend::BYTE_TYPE) {
      return false;
    }
    // a Byte[] element, or a scalar Byte
    return variable->GetIndices() || entry->GetType()->GetDimension() == 0;
  }

  case INT_LIT_EXPR: {
    const INT64_VALUE value = static_cast<IntegerLiteral*>(expression)->GetValue();
    return value >= 0 && value <= 0xff;
  }

  case CHAR_LIT_EXPR: {
    const INT64_VALUE value = static_cast<CharacterLiteral*>(expression)->GetValue();
    return value >= 0 && value <= 0xff;
  }

  default:
    return false;
  }
}

void IntermediateEmitter::EmitCast(Expression* expression)
{
  cur_line_num = expression->GetLineNumber();

  if(expression->GetCastType()) {
    frontend::Type* cast_type = expression->GetCastType();
    Type* base_type;
    if(expression->GetExpressionType() == METHOD_CALL_EXPR) {
      MethodCall* call = static_cast<MethodCall*>(expression);
      if(call->GetCallType() == ENUM_CALL) {
        base_type = expression->GetEvalType();
      }
      else if(call->GetMethod()) {
        base_type = call->GetMethod()->GetReturn();
      }
      else if(call->GetLibraryMethod()) {
        base_type = call->GetLibraryMethod()->GetReturn();
      }
      else {
        base_type = expression->GetBaseType();
      }
    }
    else {
      base_type = expression->GetBaseType();
    }

    // the cast written on a number comes before a conversion of it to another numeric type
    // (Expression::SetConversionType); an enum item's is made where the item is emitted
    frontend::Type* written = expression->GetWrittenCastType();
    if(written) {
      if(!(expression->GetExpressionType() == METHOD_CALL_EXPR && static_cast<MethodCall*>(expression)->GetCallType() == ENUM_CALL)) {
        EmitCastStep(expression, base_type, written);
      }
      EmitCastStep(expression, written, cast_type);
      return;
    }
    EmitCastStep(expression, base_type, cast_type);
  }
  else if(expression->GetTypeOf()) {
    EmitTypeOf(expression);
  }
}

void IntermediateEmitter::EmitCastStep(Expression* expression, frontend::Type* base_type, frontend::Type* cast_type)
{
  {
    switch(base_type->GetType()) {
    case frontend::BYTE_TYPE:
    case frontend::CHAR_TYPE:
    case frontend::INT_TYPE:
      if(cast_type->GetType() == frontend::FLOAT_TYPE) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, I2F));
      }
      // 'v->As(Byte)' wraps as a Byte store does (#1176)
      else if(base_type->GetType() != frontend::BYTE_TYPE && IsScalarByte(cast_type)) {
        EmitByteNarrowing();
      }
      break;

    case frontend::FLOAT_TYPE:
      if(cast_type->GetType() != CLASS_TYPE && cast_type->GetType() != frontend::FLOAT_TYPE) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, F2I));
        if(IsScalarByte(cast_type)) {
          EmitByteNarrowing();
        }
      }
      break;

    // an enum or consts value is an Int ('e->As(Float)', 'f : Float := o->Level()'); enum item
    // literals get their I2F where the literal is emitted
    case frontend::CLASS_TYPE:
      if(cast_type->GetType() == frontend::FLOAT_TYPE &&
         !(expression->GetExpressionType() == METHOD_CALL_EXPR && static_cast<MethodCall*>(expression)->GetCallType() == ENUM_CALL) &&
         (SearchProgramEnums(base_type->GetName()) ||
          parsed_program->GetLinker()->SearchEnumLibraries(base_type->GetName(), parsed_program->GetLibUses()))) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, I2F));
      }
      // an enum value is an Int, so 'e->As(Byte)' wraps too (#1176)
      else if(IsScalarByte(cast_type) && (SearchProgramEnums(base_type->GetName()) ||
              parsed_program->GetLinker()->SearchEnumLibraries(base_type->GetName(), parsed_program->GetLibUses()))) {
        EmitByteNarrowing();
      }
      break;

    default:
      break;
    }
  }
}

void IntermediateEmitter::EmitTypeOf(Expression* expression)
{
  {
    frontend::Type* type_of = expression->GetTypeOf();
#ifdef _DEBUG
    assert(type_of->GetType() == frontend::CLASS_TYPE);
#endif
    IntermediateInstruction* type_of_instr;
    if(SearchProgramClasses(type_of->GetName())) {
      if(is_lib) {
        type_of_instr = IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LIB_OBJ_TYPE_OF, type_of->GetName());
      }
      else {
        long id = SearchProgramClasses(type_of->GetName())->GetId();
        type_of_instr = IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, OBJ_TYPE_OF, id);
      }
    }
    else {
      if(is_lib) {
        type_of_instr = IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LIB_OBJ_TYPE_OF, type_of->GetName());
      }
      else {
        long id = parsed_program->GetLinker()->SearchClassLibraries(type_of->GetName(), parsed_program->GetLibUses())->GetId();
        type_of_instr = IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, OBJ_TYPE_OF, id);
        expression->GetTypeOf()->SetResolved(true);
      }
    }
    type_of_instr->SetOperand6(TypeOfTerm(type_of, type_of->GetName()));
    imm_block->AddInstruction(type_of_instr);

    // `s->ToUpper()->TypeOf(String)->ToString()`: the next call is a static
    // '$Bool' helper, which takes the Bool as parameter 0 and still needs the
    // instance word (as in EmitExpression's TypeOf); without it the helper read
    // the Bool as its instance and crashed. Only after a real call: the bare
    // `v->TypeOf(T)->M()` node is no call, and that path already pushes it.
    // Nor after a call that returns an Int[] or the like: the next call pushes it for those.
    frontend::Type* returned = nullptr;
    if(expression->GetExpressionType() == METHOD_CALL_EXPR) {
      MethodCall* call = static_cast<MethodCall*>(expression);
      returned = call->GetMethod() ? call->GetMethod()->GetReturn() : (call->GetLibraryMethod() ? call->GetLibraryMethod()->GetReturn() : nullptr);
    }
    if(expression->GetMethodCall() && returned && returned->GetType() == frontend::CLASS_TYPE) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LOAD_INST_MEM));
    }
  }
}

/****************************
 * Translates variable
 ****************************/
void IntermediateEmitter::EmitVariable(Variable* variable)
{
  cur_line_num = variable->GetLineNumber();

  // A call attached to a primitive receiver compiles into a static function on
  // the hidden '$' class ($Int, $Float, ...) whose FIRST parameter is the
  // receiver -- that is how the resolver encodes it, prepending the receiver's
  // encoding to the written arguments. So the receiver's value has to reach the
  // stack before those arguments. An object receiver is passed as the instance
  // instead, and its arguments still go first.
  // A scalar cast makes the receiver a scalar: 'e->As(Int)->Abs()' on an enum
  // or consts variable (whose base type is its class) is an Int receiver.
  frontend::Type* receiver_type = variable->GetBaseType();
  if(variable->GetCastType() && variable->GetCastType()->GetType() != frontend::CLASS_TYPE) {
    receiver_type = variable->GetCastType();
  }
  // a jagged array's row, or an element read through chained subscripts (#1246)
  if(variable->IsRowValue()) {
    receiver_type = variable->GetEvalType();
  }
  else if(!variable->GetChainedTypes().empty()) {
    receiver_type = variable->GetChainedTypes().back();
  }

  bool receiver_is_first_param = false;
  if(variable->GetMethodCall()) {
    switch(receiver_type->GetType()) {
    case frontend::BOOLEAN_TYPE:
    case frontend::BYTE_TYPE:
    case frontend::CHAR_TYPE:
    case frontend::INT_TYPE:
    case frontend::FLOAT_TYPE:
    case frontend::FUNC_TYPE:
      receiver_is_first_param = true;
      break;

    default:
      break;
    }
  }

  auto emit_attached_call_parameters = [this, variable]() {
    if(!variable->GetMethodCall()) {
      return;
    }

    MethodCall* tail = variable->GetMethodCall();
    while(tail->GetMethodCall()) {
      tail = tail->GetMethodCall();
    }

    // emit parameters for nested call (skip intrinsics)
    MethodCall* temp = tail;
    while(temp && temp != variable->GetMethodCall()) {
      if(!temp->IsTryIntrinsic() && !temp->IsOtherwiseIntrinsic()) {
        EmitMethodCallParameters(temp);
      }
      // update
      temp = static_cast<MethodCall*>(temp->GetPreviousExpression());
    }

    // emit parameters last call
    if(!variable->GetMethodCall()->IsTryIntrinsic() && !variable->GetMethodCall()->IsOtherwiseIntrinsic()) {
      EmitMethodCallParameters(variable->GetMethodCall());
    }
  };

  // emit subsequent method call parameters
  if(!receiver_is_first_param) {
    emit_attached_call_parameters();
  }

  // self: the instance, then whatever is attached to it. `@self->TypeOf(T)` and
  // `@self->As(T)->M()` used to stop at the instance: the test and the cast were
  // never emitted, so `if(@self->TypeOf(T))` was always taken and the chain
  // returned @self itself in place of M()'s result.
  if(variable->GetEntry()->IsSelf()) {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_INST_MEM));
    EmitCast(variable);
    if(variable->GetMethodCall()) {
      EmitClassCast(variable);
      EmitMethodCallExpression(static_cast<MethodCall*>(variable->GetMethodCall()), true);

      MethodCall* tail = static_cast<MethodCall*>(variable->GetMethodCall());
      while(tail->GetMethodCall()) {
        tail = tail->GetMethodCall();
      }
      variable->SetEvalType(tail->GetCastType() ? tail->GetCastType() : tail->GetEvalType(), false);
    }
    return;
  }

  // pre-statement
  // '++a[F()]' writes the element and then reads it: one element, so its
  // subscripts are evaluated once, by the write (BeginIndexCapture)
  OperationAssignment* pre_stmt = variable->GetPreStatement();
  bool pre_capture = false;
  if(pre_stmt) {
    pre_capture = BeginIndexCapture(variable, false);
    EmitAssignment(pre_stmt);
    variable->SetPreStatement(nullptr);
  }

  // 'a[k++]++' reads the element here and writes it at the end of the
  // statement: the subscripts evaluated for the read are kept for the write
  OperationAssignment* post_stmt = variable->GetPostStatement();
  const bool post_capture = post_stmt && BeginIndexCapture(variable, true);

  // indices
  ExpressionList* indices = variable->GetIndices();

  // memory context
  MemoryContext mem_context;
  if(variable->GetEntry()->IsLocal()) {
    mem_context = LOCL;
  } else if(variable->GetEntry()->IsStatic()) {
    mem_context = CLS;
  } else {
    mem_context = INST;
  }

  // array variable
  if(indices) {
    int dimension = (int)indices->GetExpressions().size();
    // 'rows[i][j]' (#1246): each chained group's indices go beneath the array it
    // indexes, so they are emitted innermost first, before the first group's
    const std::vector<ExpressionList*> chained = variable->GetChainedIndices();
    // a jagged element whose subscripts hold a call or an update of their own
    // is evaluated in the order it is written (ResolveCapturedTarget)
    const bool order_capture = !chained.empty() && BeginIndexCapture(variable, false);
    if(index_captures.find(variable) != index_captures.end()) {
      EmitCapturedElement(variable, mem_context, true);
      if(order_capture) {
        EndIndexCapture(variable);
      }
    }
    else {
      for(int k = (int)chained.size() - 1; k > -1; --k) {
        EmitIndices(chained[k]);
      }
      EmitIndices(indices);

      // load instance or class memory
      if(mem_context == INST) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_INST_MEM));
        if(variable->GetLambdaSelf()) { imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_INT_VAR, variable->GetLambdaSelf()->GetId(), INST)); }
      } else if(mem_context == CLS) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_CLS_MEM));
      }

      switch(variable->GetBaseType()->GetType()) {
      case frontend::BYTE_TYPE:
      case frontend::BOOLEAN_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_INT_VAR, variable->GetId(), mem_context));
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_BYTE_ARY_ELM, dimension, mem_context));
        break;

      case frontend::CHAR_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_INT_VAR, variable->GetId(), mem_context));
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_CHAR_ARY_ELM, dimension, mem_context));
        break;

      case frontend::INT_TYPE:
      case frontend::CLASS_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_INT_VAR, variable->GetId(), mem_context));
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_INT_ARY_ELM, dimension, mem_context));
        break;

      case frontend::FLOAT_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_INT_VAR, variable->GetId(), mem_context));
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_FLOAT_ARY_ELM, dimension, mem_context));
        break;

      default:
        break;
      }

      // then each chained group loads from the array the one before it left
      const std::vector<frontend::Type*> chained_types = variable->GetChainedTypes();
      for(size_t k = 0; k < chained.size() && k < chained_types.size(); ++k) {
        instructions::InstructionType load_instr;
        switch(chained_types[k]->GetType()) {
        case frontend::BYTE_TYPE:
        case frontend::BOOLEAN_TYPE:
          load_instr = LOAD_BYTE_ARY_ELM;
          break;

        case frontend::CHAR_TYPE:
          load_instr = LOAD_CHAR_ARY_ELM;
          break;

        case frontend::FLOAT_TYPE:
          load_instr = LOAD_FLOAT_ARY_ELM;
          break;

        default:
          load_instr = LOAD_INT_ARY_ELM;
          break;
        }
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, load_instr,
                                                                                   (long)chained[k]->GetExpressions().size(), LOCL));
      }
    }
  }
  // scalar variable
  else {
    // load instance or class memory
    if(mem_context == INST) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_INST_MEM));
      if(variable->GetLambdaSelf()) { imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_INT_VAR, variable->GetLambdaSelf()->GetId(), INST)); }
    } else if(mem_context == CLS) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_CLS_MEM));
    }

    switch(variable->GetBaseType()->GetType()) {
    case frontend::BOOLEAN_TYPE:
    case frontend::BYTE_TYPE:
    case frontend::CHAR_TYPE:
    case frontend::INT_TYPE:
    case frontend::CLASS_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_INT_VAR, variable->GetId(), mem_context));
      break;

    case frontend::FLOAT_TYPE:
      if(variable->GetEntry()->GetType()->GetDimension() > 0) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_INT_VAR, variable->GetId(), mem_context));
      } else {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_FLOAT_VAR, variable->GetId(), mem_context));
      }
      break;

    case frontend::FUNC_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_FUNC_VAR, variable->GetId(), mem_context));
      break;

    default:
      break;
    }
  }

  EmitCast(variable);

  // the receiver is now on the stack, so a primitive's arguments follow it
  if(receiver_is_first_param) {
    emit_attached_call_parameters();
  }

  // emit subsequent method calls
  if(variable->GetMethodCall()) {
    switch(receiver_type->GetType()) {
    case frontend::BOOLEAN_TYPE:
    case frontend::BYTE_TYPE:
    case frontend::CHAR_TYPE:
    case frontend::INT_TYPE:
    case frontend::FLOAT_TYPE:
    case frontend::FUNC_TYPE:
      // 'n->As(Tone)->ToString()': a call on an enum pushes the instance word itself
      if(!(variable->GetCastType() && variable->GetCastType()->GetType() == frontend::CLASS_TYPE && variable->GetMethodCall()->IsEnumCall())) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_INST_MEM));
      }
      break;

    default:
      EmitClassCast(variable);
      break;
    }
    EmitMethodCallExpression(static_cast<MethodCall*>(variable->GetMethodCall()), true);

    // set cast type
    MethodCall* tail = static_cast<MethodCall*>(variable->GetMethodCall());
    while(tail->GetMethodCall()) {
      tail = tail->GetMethodCall();
    }
    variable->SetEvalType(tail->GetCastType() ? tail->GetCastType() : tail->GetEvalType(), false);
  }

  if(pre_capture) {
    EndIndexCapture(variable);
  }

  // set post statement
  if(post_stmt) {
    PostUpdate post_update;
    post_update.update = post_stmt;
    if(post_capture) {
      // the update takes the subscripts with it (EmitPostUpdate)
      post_update.has_index_capture = true;
      post_update.index_capture = index_captures[variable];
      index_captures.erase(variable);
    }
    post_statements.push(post_update);
    variable->SetPostStatement(nullptr);
  }
}

/****************************
 * Translates array indices
 ****************************/
void IntermediateEmitter::EmitIndices(ExpressionList* indices)
{
  EmitExpressions(indices);
}

/****************************
 * Translates an assignment
 * statement
 ****************************/
void IntermediateEmitter::EmitAssignment(Assignment* assignment)
{
  cur_line_num = assignment->GetLineNumber();

  // expression
  EmitExpression(assignment->GetExpression());

  // assignment
  Variable* variable = assignment->GetVariable();
  ExpressionList* indices = variable->GetIndices();
  MemoryContext mem_context;

  // a scalar Byte wraps on store, as a Byte[] element does (#1176): the value
  // of ':=' now, a compound operator's result after its operation below
  const bool narrow_byte = !indices && IsScalarByte(variable->GetEntry()->GetType());
  if(narrow_byte && assignment->GetStatementType() == ASSIGN_STMT && !IsByteNarrowed(assignment->GetExpression())) {
    EmitByteNarrowing();
  }

  // memory context
  if(variable->GetEntry()->IsLocal()) {
    mem_context = LOCL;
  }
  else if(variable->GetEntry()->IsStatic()) {
    mem_context = CLS;
  }
  else {
    mem_context = INST;
  }

  // array variable
  if(indices) {
    // 'a[F()] += v' reads and writes one element: F is called once
    const bool index_capture = assignment->GetStatementType() != ASSIGN_STMT && BeginIndexCapture(variable, false);

    // operation assignment
    EntryType eval_type = variable->GetEvalType()->GetType();
    switch(assignment->GetStatementType()) {
    case ADD_ASSIGN_STMT:
      EmitOperatorVariable(variable, mem_context);
      if(eval_type == frontend::FLOAT_TYPE) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, ADD_FLOAT));
      }
      else {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, ADD_INT));
      }
      break;

    case SUB_ASSIGN_STMT:
      EmitOperatorVariable(variable, mem_context);
      if(eval_type == frontend::FLOAT_TYPE) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, SUB_FLOAT));
      }
      else {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, SUB_INT));
      }
      break;

    case MUL_ASSIGN_STMT:
      EmitOperatorVariable(variable, mem_context);
      if(eval_type == frontend::FLOAT_TYPE) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, MUL_FLOAT));
      }
      else {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, MUL_INT));
      }
      break;

    case DIV_ASSIGN_STMT:
      EmitOperatorVariable(variable, mem_context);
      if(eval_type == frontend::FLOAT_TYPE) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, DIV_FLOAT));
      }
      else {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, DIV_INT));
      }
      break;

    default:
      break;
    }

    // the element a read of this statement settled (BeginIndexCapture)
    if(index_captures.find(variable) != index_captures.end()) {
      EmitCapturedElement(variable, mem_context, false);
    }
    else {
      int dimension = (int)indices->GetExpressions().size();
      // 'rows[i][j]++' written in an expression: the element is stored in the
      // last row, which is read as EmitVariable reads it. (A statement that
      // assigns to one is rewritten by the parser, ParseVariableOperation, and
      // has no chained group here.) The update emitted 'rows[j] := rows[j] + 1'
      // instead, an Int where a row belongs, and the program crashed.
      const std::vector<ExpressionList*> chained = variable->GetChainedIndices();
      if(!chained.empty()) {
        EmitIndices(chained.back());
        for(int k = (int)chained.size() - 2; k > -1; --k) {
          EmitIndices(chained[k]);
        }
      }
      EmitIndices(indices);

      // load instance or class memory
      if(mem_context == INST) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LOAD_INST_MEM));
        if(variable->GetLambdaSelf()) { imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LOAD_INT_VAR, variable->GetLambdaSelf()->GetId(), INST)); }
      } else if(mem_context == CLS) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LOAD_CLS_MEM));
      }

      if(!chained.empty()) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LOAD_INT_VAR, variable->GetId(), mem_context));
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LOAD_INT_ARY_ELM, dimension, mem_context));
        const std::vector<frontend::Type*> chained_types = variable->GetChainedTypes();
        for(size_t k = 0; k + 1 < chained.size() && k < chained_types.size(); ++k) {
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, ElementInstruction(chained_types[k], true),
                                                                                     (long)chained[k]->GetExpressions().size(), LOCL));
        }
        if(chained_types.size() == chained.size()) {
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, ElementInstruction(chained_types.back(), false),
                                                                                     (long)chained.back()->GetExpressions().size(), LOCL));
        }
      }
      else switch(variable->GetBaseType()->GetType()) {
      case frontend::BYTE_TYPE:
      case frontend::BOOLEAN_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LOAD_INT_VAR, variable->GetId(), mem_context));
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, STOR_BYTE_ARY_ELM, dimension, mem_context));
        break;

      case frontend::CHAR_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LOAD_INT_VAR, variable->GetId(), mem_context));
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, STOR_CHAR_ARY_ELM, dimension, mem_context));
        break;

      case frontend::INT_TYPE:
      case frontend::CLASS_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LOAD_INT_VAR, variable->GetId(), mem_context));
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, STOR_INT_ARY_ELM, dimension, mem_context));
        break;

      case frontend::FLOAT_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LOAD_INT_VAR, variable->GetId(), mem_context));
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, STOR_FLOAT_ARY_ELM, dimension, mem_context));
        break;

      default:
        break;
      }
    }

    if(index_capture) {
      EndIndexCapture(variable);
    }
  }
  // scalar variable
  else {
    // load instance or class memory
    if(mem_context == INST) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LOAD_INST_MEM));
      if(variable->GetLambdaSelf()) { imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LOAD_INT_VAR, variable->GetLambdaSelf()->GetId(), INST)); }
    }
    else if(mem_context == CLS) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LOAD_CLS_MEM));
    }

    // operation assignment
    EntryType eval_type = variable->GetEvalType()->GetType();
    switch(assignment->GetStatementType()) {
    case ADD_ASSIGN_STMT:
      EmitOperatorVariable(variable, mem_context);
      if(eval_type == frontend::FLOAT_TYPE) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, ADD_FLOAT));
      }
      else {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, ADD_INT));
      }
      if(narrow_byte) {
        EmitByteNarrowing();
      }
      // load instance or class memory
      if(mem_context == INST) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LOAD_INST_MEM));
        if(variable->GetLambdaSelf()) { imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LOAD_INT_VAR, variable->GetLambdaSelf()->GetId(), INST)); }
      }
      else if(mem_context == CLS) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LOAD_CLS_MEM));
      }
      break;

    case SUB_ASSIGN_STMT:
      EmitOperatorVariable(variable, mem_context);
      if(eval_type == frontend::FLOAT_TYPE) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, SUB_FLOAT));
      }
      else {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, SUB_INT));
      }
      if(narrow_byte) {
        EmitByteNarrowing();
      }
      // load instance or class memory
      if(mem_context == INST) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LOAD_INST_MEM));
        if(variable->GetLambdaSelf()) { imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LOAD_INT_VAR, variable->GetLambdaSelf()->GetId(), INST)); }
      }
      else if(mem_context == CLS) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LOAD_CLS_MEM));
      }
      break;

    case MUL_ASSIGN_STMT:
      EmitOperatorVariable(variable, mem_context);
      if(eval_type == frontend::FLOAT_TYPE) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, MUL_FLOAT));
      }
      else {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, MUL_INT));
      }
      if(narrow_byte) {
        EmitByteNarrowing();
      }
      // load instance or class memory
      if(mem_context == INST) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LOAD_INST_MEM));
        if(variable->GetLambdaSelf()) { imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LOAD_INT_VAR, variable->GetLambdaSelf()->GetId(), INST)); }
      }
      else if(mem_context == CLS) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LOAD_CLS_MEM));
      }
      break;

    case DIV_ASSIGN_STMT:
      EmitOperatorVariable(variable, mem_context);
      if(eval_type == frontend::FLOAT_TYPE) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, DIV_FLOAT));
      }
      else {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, DIV_INT));
      }
      if(narrow_byte) {
        EmitByteNarrowing();
      }
      // load instance or class memory
      if(mem_context == INST) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LOAD_INST_MEM));
        if(variable->GetLambdaSelf()) { imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LOAD_INT_VAR, variable->GetLambdaSelf()->GetId(), INST)); }
      }
      else if(mem_context == CLS) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LOAD_CLS_MEM));
      }
      break;

    default:
      break;
    }

    switch(variable->GetBaseType()->GetType()) {
    case frontend::BOOLEAN_TYPE:
    case frontend::BYTE_TYPE:
    case frontend::CHAR_TYPE:
    case frontend::INT_TYPE:
    case frontend::CLASS_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, STOR_INT_VAR, variable->GetId(), mem_context));
      break;

    case frontend::FLOAT_TYPE:
      if(variable->GetEntry()->GetType()->GetDimension() > 0) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, STOR_INT_VAR, variable->GetId(), mem_context));
      }
      else {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, STOR_FLOAT_VAR, variable->GetId(), mem_context));
      }
      break;

    case frontend::FUNC_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, STOR_FUNC_VAR, variable->GetId(), mem_context));
      break;

    default:
      break;
    }
  }

  new_char_str_count = 0;
}

/****************************
 * Translates string concatenation
 * statement
 ****************************/
void IntermediateEmitter::EmitStringConcat(OperationAssignment* assignment)
{
  EmitExpression(assignment->GetExpression());
  EmitVariable(assignment->GetVariable());

  Expression* expression = assignment->GetExpression();
  while(expression->GetMethodCall()) {
    expression = expression->GetMethodCall();
  }

  // append 'Char'
  if(expression->GetEvalType()->GetType() == CHAR_TYPE) {
    LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:c,");
#ifdef _DEBUG
    assert(string_append_method);
#endif
    if(is_lib) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LIB_MTHD_CALL, 0,
                                                                                 L"System.String",
                                                                                 string_append_method->GetName()));

    }
    else {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, MTHD_CALL,
                                                                                 (INT_VALUE)string_cls->GetId(),
                                                                                 string_append_method->GetId(), 1L));
    }
  }
  // append 'Byte'
  else if(expression->GetEvalType()->GetType() == BYTE_TYPE) {
    LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:b,");
#ifdef _DEBUG
    assert(string_append_method);
#endif
    if(is_lib) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LIB_MTHD_CALL, 0,
                                                                                 L"System.String",
                                                                                 string_append_method->GetName()));

    }
    else {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, MTHD_CALL,
                                                                                 (INT_VALUE)string_cls->GetId(),
                                                                                 string_append_method->GetId(), 1L));
    }
  }
  // append 'Int'
  else if(expression->GetEvalType()->GetType() == frontend::INT_TYPE) {
    LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:i,");
#ifdef _DEBUG
    assert(string_append_method);
#endif
    if(is_lib) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LIB_MTHD_CALL, 0,
                                                                                 L"System.String",
                                                                                 string_append_method->GetName()));

    }
    else {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, MTHD_CALL,
                                                                                 (INT_VALUE)string_cls->GetId(),
                                                                                 string_append_method->GetId(), 1L));
    }
  }
  // append 'Float'
  else if(expression->GetEvalType()->GetType() == frontend::FLOAT_TYPE) {
    LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:f,");
#ifdef _DEBUG
    assert(string_append_method);
#endif
    if(is_lib) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LIB_MTHD_CALL, 0,
                                                                                 L"System.String",
                                                                                 string_append_method->GetName()));

    }
    else {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, MTHD_CALL,
                                                                                 (INT_VALUE)string_cls->GetId(),
                                                                                 string_append_method->GetId(), 1L));
    }
  }
  // append 'Bool'
  else if(expression->GetEvalType()->GetType() == BOOLEAN_TYPE) {
    LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:l,");
#ifdef _DEBUG
    assert(string_append_method);
#endif
    if(is_lib) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LIB_MTHD_CALL, 0,
                                                                                 L"System.String",
                                                                                 string_append_method->GetName()));

    }
    else {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, MTHD_CALL,
                                                                                 (INT_VALUE)string_cls->GetId(),
                                                                                 string_append_method->GetId(), 1L));
    }
  }
  // append string
  else {
    is_str_array = true;

    LibraryMethod* string_append_method = string_cls->GetMethod(L"System.String:Append:o.System.String,");
#ifdef _DEBUG
    assert(string_append_method);
#endif
    if(is_lib) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, LIB_MTHD_CALL, 0,
                                                                                 L"System.String",
                                                                                 string_append_method->GetName()));

    }
    else {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(assignment, cur_line_num, MTHD_CALL,
                                                                                 (INT_VALUE)string_cls->GetId(),
                                                                                 string_append_method->GetId(), 1L));
    }
    is_str_array = false;
  }
}

/****************************
 * Translates a declaration
 ****************************/
void IntermediateEmitter::EmitDeclaration(Declaration* declaration)
{
  Statement* statement = declaration->GetAssignment();
  if(statement) {
    EmitStatement(statement);
    return;
  }

  // A local declared without an initializer lives in a fixed frame slot that
  // the VM zeroes once, when the method is entered. Inside a loop the
  // declaration runs again every iteration, so without a store here the local
  // kept the previous iteration's value: 'x : Int; if(c) { x := 5; };' read 5
  // on the later iterations that skipped the assignment. The slot is also a GC
  // root, so a stale object stayed reachable. Reset it to 0 / 0.0 / Nil each
  // time the declaration executes. Outside a loop it executes once, right
  // after the zeroed entry, so nothing is emitted there.
  SymbolEntry* entry = declaration->GetEntry();
  if(break_labels.empty() || !entry || !entry->IsLocal() || entry->IsSelf()) {
    return;
  }

  frontend::Type* type = entry->GetType();
  if(!type) {
    return;
  }

  Statement* stmt = static_cast<Statement*>(declaration);
  IntermediateFactory* factory = IntermediateFactory::Instance();
  const long line = declaration->GetLineNumber();
  if(type->GetDimension() == 0 && type->GetType() == frontend::FLOAT_TYPE) {
    imm_block->AddInstruction(factory->MakeInstruction(stmt, line, LOAD_FLOAT_LIT, (FLOAT_VALUE)0.0));
    imm_block->AddInstruction(factory->MakeInstruction(stmt, line, STOR_FLOAT_VAR, entry->GetId(), LOCL));
  }
  else if(type->GetDimension() == 0 && type->GetType() == frontend::FUNC_TYPE) {
    // a function reference is two words: the method id and the instance
    imm_block->AddInstruction(factory->MakeIntLitInstruction(stmt, line, 0));
    imm_block->AddInstruction(factory->MakeIntLitInstruction(stmt, line, 0));
    imm_block->AddInstruction(factory->MakeInstruction(stmt, line, STOR_FUNC_VAR, entry->GetId(), LOCL));
  }
  else {
    imm_block->AddInstruction(factory->MakeIntLitInstruction(stmt, line, 0));
    imm_block->AddInstruction(factory->MakeInstruction(stmt, line, STOR_INT_VAR, entry->GetId(), LOCL));
  }
}

/****************************
 * Translates a method call
 * parameters
 ****************************/
/****************************
 * True when a link's result is an object a following link is called on:
 * a curried link 'F(a)(b)' has no Method to read its return type from.
 ****************************/
bool IntermediateEmitter::FunctionValueReturnsObject(MethodCall* method_call)
{
  if(!method_call->IsFunctionalCall() || !method_call->GetFunctionalEntry()) {
    return false;
  }

  frontend::Type* func_type = method_call->GetFunctionalEntry()->GetType();
  frontend::Type* rtrn = func_type ? func_type->GetFunctionReturn() : nullptr;
  if(!rtrn || rtrn->GetType() != CLASS_TYPE || rtrn->GetDimension() > 0) {
    return false;
  }

  return !parsed_program->GetLinker()->SearchEnumLibraries(rtrn->GetName(), parsed_program->GetLibUses()) &&
    !SearchProgramEnums(rtrn->GetName());
}

/****************************
 * A curried link 'F(a)(b)': the function value F(a) left on the stack is
 * stored into the link's hidden local, the arguments follow, and the call is
 * the one a function variable makes (#1184). The arguments are emitted here,
 * after the value, so 'F(a)(b)' evaluates a before b.
 ****************************/
void IntermediateEmitter::EmitCurriedCall(MethodCall* method_call)
{
  SymbolEntry* entry = method_call->GetFunctionalEntry();
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, STOR_FUNC_VAR, entry->GetId(), LOCL));

  emitting_deferred_params = true;
  EmitMethodCallParameters(method_call);

  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_FUNC_VAR, entry->GetId(), LOCL));

  // operand2 = the real return type, which the JIT needs to marshal the result
  instructions::MemoryType dyn_rtrn = instructions::NIL_TYPE;
  frontend::Type* dyn_fret = entry->GetType() ? entry->GetType()->GetFunctionReturn() : nullptr;
  if(dyn_fret && dyn_fret->GetType() != frontend::NIL_TYPE) {
    if(dyn_fret->GetDimension() > 0) {
      dyn_rtrn = instructions::INT_TYPE;
    }
    else {
      switch(dyn_fret->GetType()) {
      case frontend::BOOLEAN_TYPE:
      case frontend::BYTE_TYPE:
      case frontend::CHAR_TYPE:
      case frontend::INT_TYPE:
      case frontend::CLASS_TYPE:
        dyn_rtrn = instructions::INT_TYPE;
        break;

      case frontend::FLOAT_TYPE:
        dyn_rtrn = instructions::FLOAT_TYPE;
        break;

      case frontend::FUNC_TYPE:
        dyn_rtrn = instructions::FUNC_TYPE;
        break;

      default:
        break;
      }
    }
  }
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, DYN_MTHD_CALL, entry->GetType()->GetFunctionParameterCount(), dyn_rtrn));
}

/****************************
 * True when a call is a function of one of the hidden '$' classes ($Int,
 * $Float, ...), which takes the value it is called on as its first
 * parameter. An enum's value is such a receiver though its type is written
 * as a class: 'e->Pow(3)' is Int->Pow(e, 3). Taken for an object, its
 * argument was emitted first and Pow computed 3^e.
 ****************************/
static bool CallsPrimitiveFunction(MethodCall* method_call)
{
  LibraryMethod* lib_method = method_call->GetLibraryMethod();
  return lib_method && lib_method->IsStatic() && lib_method->GetLibraryClass() &&
    lib_method->GetLibraryClass()->GetName().compare(0, 8, L"System.$") == 0;
}

bool IntermediateEmitter::ReceiverIsFirstParameter(MethodCall* method_call)
{
  // A call written as 'v->Name(args)' on a primitive resolves to a static
  // function on the hidden '$' class, and the resolver binds the receiver to
  // parameter 0 -- it builds the lookup name by prepending the receiver's
  // encoding to the arguments'. The receiver's value therefore has to reach the
  // stack before those arguments. Object receivers are passed as the instance
  // instead, so their arguments are still emitted first.
  //
  // A whole array is such a receiver too, whatever its element type: 'a->Fill(7)'
  // on an Int[] is Int->Fill(a, 7), and on an object array the function is on
  // '$BaseArray' (ContextAnalyzer's receiver encoding: 'i*,', 'o.System.Base*').
  // Treating arrays as objects put the array after its arguments, so every
  // multi-argument call on one swapped them: 'block->CompressZlib(1)' passed 1 as
  // the array.
  //
  if(!method_call) {
    return false;
  }

  // a curried link's arguments follow the function value (EmitCurriedCall)
  if(method_call->IsCurriedCall()) {
    return true;
  }

  // A Variable receiver: a whole array ('arr->Fill(n)'), a jagged array's row
  // ('rows[i]->Fill(n)'), or one element ('arr[i]->Pow(n)', a scalar primitive).
  Variable* variable = method_call->GetVariable();
  if(variable) {
    if(method_call->GetCallType() != METHOD_CALL || !variable->GetBaseType()) {
      return false;
    }

    SymbolEntry* var_entry = variable->GetEntry();
    if(!variable->GetIndices() && var_entry && var_entry->GetType()->GetDimension() > 0) {
      return true;
    }

    // a jagged array's row is an array (#1246)
    if(variable->IsRowValue()) {
      return true;
    }
    frontend::Type* element_type = variable->GetChainedTypes().empty() ? variable->GetBaseType() : variable->GetChainedTypes().back();

    switch(element_type->GetType()) {
    case frontend::BOOLEAN_TYPE:
    case frontend::BYTE_TYPE:
    case frontend::CHAR_TYPE:
    case frontend::INT_TYPE:
    case frontend::FLOAT_TYPE:
      return true;

    // an enum's value
    case frontend::CLASS_TYPE:
      return CallsPrimitiveFunction(method_call);

    default:
      return false;
    }
  }

  // A link whose receiver is the PREVIOUS call's primitive result:
  // `IdI(2)->Pow(3)`, `v->Pow(3.0)->Pow(2.0)`. That result is parameter 0 of the
  // '$' helper just the same; emitted up front with the chain's other arguments,
  // the 3 sat beneath the 2 and Pow computed 3^2.
  Expression* prev = method_call->GetPreviousExpression();
  if(method_call->GetCallType() == METHOD_CALL && prev && prev->GetExpressionType() == METHOD_CALL_EXPR &&
     !method_call->GetVariable() && !method_call->GetEntry()) {
    MethodCall* prev_call = static_cast<MethodCall*>(prev);
    frontend::Type* prev_type = nullptr;
    if(prev_call->GetTypeOf()) {
      return false;
    }
    // an enum's item, 'Tone->LOW->Pow(3)'
    else if(prev_call->GetCallType() == ENUM_CALL && !prev_call->GetCastType()) {
      return CallsPrimitiveFunction(method_call);
    }
    else if(prev_call->GetCastType() && !(prev_call->GetVariable() && prev_call->GetVariable()->GetCastType() == prev_call->GetCastType())) {
      prev_type = prev_call->GetCastType();
    }
    else if(prev_call->GetMethod()) {
      prev_type = prev_call->GetMethod()->GetReturn();
    }
    else if(prev_call->GetLibraryMethod()) {
      prev_type = prev_call->GetLibraryMethod()->GetReturn();
    }
    // 'F(a)(b)->Max(c)': the curried link's result is the receiver
    else if(prev_call->IsCurriedCall() && prev_call->GetFunctionalEntry() && prev_call->GetFunctionalEntry()->GetType()) {
      prev_type = prev_call->GetFunctionalEntry()->GetType()->GetFunctionReturn();
    }
    // 'f()[0]->Pow(2)', 'f()->Pow(2)': what a function value returns. With no
    // type found for it the receiver was taken for an object, and Pow
    // computed 2^10 for an element of 10.
    else if(prev_call->IsFunctionalCall() && prev_call->GetFunctionalEntry() && prev_call->GetFunctionalEntry()->GetType()) {
      prev_type = prev_call->GetFunctionalEntry()->GetType()->GetFunctionReturn();
    }

    // an array result is parameter 0 as any whole array is
    // (one that is indexed is its element: 'Items()[i]->Add(5)' on an object
    // is a call on an instance, its arguments emitted first. Taken for the
    // array, the 5 was emitted after the element and was the call's receiver.)
    const bool is_element = prev_call->GetCallIndices() != nullptr;
    if(prev_type && prev_type->GetDimension() > 0 && !is_element) {
      return true;
    }

    if(prev_type && (prev_type->GetDimension() == 0 || is_element)) {
      switch(prev_type->GetType()) {
      case frontend::BOOLEAN_TYPE:
      case frontend::BYTE_TYPE:
      case frontend::CHAR_TYPE:
      case frontend::INT_TYPE:
      case frontend::FLOAT_TYPE:
        return true;

      // An enum's value is an Int: 'Tones()[0]->Pow(3)' and 'One()->Pow(3)' are
      // Int->Pow(value, 3), a function of a hidden '$' class, which no call on
      // an object is.
      case frontend::CLASS_TYPE:
        return CallsPrimitiveFunction(method_call);

      default:
        return false;
      }
    }
    return false;
  }

  if(!method_call->GetEntry()) {
    return false;
  }

  SymbolEntry* entry = method_call->GetEntry();
  if(entry->IsSelf()) {
    return false;
  }

  if(entry->GetType()->GetDimension() > 0) {
    return true;
  }

  switch(entry->GetType()->GetType()) {
  case frontend::BOOLEAN_TYPE:
  case frontend::BYTE_TYPE:
  case frontend::CHAR_TYPE:
  case frontend::INT_TYPE:
  case frontend::FLOAT_TYPE:
    return true;

  // an enum's value
  case frontend::CLASS_TYPE:
    return CallsPrimitiveFunction(method_call);

  default:
    return false;
  }
}

/****************************
 * True when a Try() or an Otherwise() precedes a call in its chain. The
 * intrinsic emits the rest of the chain itself, each call's arguments with it:
 * EmitTryIntrinsic INSIDE its region, after the receiver, and
 * EmitOtherwiseIntrinsic once the value the call is made on is on the stack.
 *
 * Only a call after a Try() was held back here, so one after an Otherwise()
 * had its arguments emitted twice wherever a caller rewinds the chain to emit
 * arguments first (a variable receiver): `Use("m", (p ?? "x")->Equals("abc"))`
 * left the first "abc" on the stack under the call, and Use received it in
 * place of "m". Found by checking the operand stack's height at each return.
 ****************************/
static bool FollowsTryOrOtherwise(MethodCall* method_call)
{
  Expression* prev = method_call->GetPreviousExpression();
  while(prev && prev->GetExpressionType() == METHOD_CALL_EXPR) {
    MethodCall* prev_call = static_cast<MethodCall*>(prev);
    if(prev_call->IsOtherwiseIntrinsic() || prev_call->IsTryIntrinsic()) {
      return true;
    }
    prev = prev_call->GetPreviousExpression();
  }

  return false;
}

void IntermediateEmitter::EmitMethodCallParameters(MethodCall* method_call)
{
  // Callers emit a call's arguments before the call itself, which would put
  // them underneath a primitive receiver. Those arguments are emitted later
  // instead, by EmitMethodCall, once the receiver is on the stack.
  // (The mark is for THIS call. Left on, a call among the arguments whose own are emitted later had them
  // emitted here as well: 'F(a)(F(b)(c))' was invalid bytecode, and took twice the time at each level.)
  const bool is_deferred = emitting_deferred_params;
  emitting_deferred_params = false;
  if(!is_deferred && ReceiverIsFirstParameter(method_call)) {
    return;
  }
  // a call after a Try() or an Otherwise() gets its arguments from the intrinsic
  if(!is_deferred && FollowsTryOrOtherwise(method_call)) {
    return;
  }

  cur_line_num = static_cast<Statement*>(method_call)->GetLineNumber();

  // new array
  if(method_call->GetCallType() == NEW_ARRAY_CALL) {
    std::vector<Expression*> expressions = method_call->GetCallingParameters()->GetExpressions();

    for(size_t i = 0; i < expressions.size(); ++i) {
      EmitExpression(expressions[i]);
      EmitClassCast(expressions[i], true);
    }

    is_new_inst = false;
  }
  // enum call
  else if(method_call->GetCallType() == ENUM_CALL) {
    // The item's own conversion, 'Tone->HIGH->As(Float)', is written on this node. With a call after
    // it, 'Tone->HIGH->As(Float)->Pow(3.0)', the item is held by that call (AnalyzeEnumCall), whose
    // conversion is of its result: read there, the item went to a Float's method as an Int (0 for
    // the Pow, and 1.4822e-323 for a PrintLine), and in 'Tone->HIGH->Pow(2)->As(Float)' it went to
    // an Int's method as a Float (refused when the program was loaded).
    // An item converted to a Byte keeps its low 8 bits, as any value does (#1176): 'b :=
    // Big->B->As(Byte)' for an item of 301 stored 301.
    // (the cast written on the item, where a conversion to another numeric type follows it: the
    // conversion is then made by EmitCast, from the type the cast gives)
    frontend::Type* item_cast = static_cast<Expression*>(method_call)->GetWrittenCastType() ?
      static_cast<Expression*>(method_call)->GetWrittenCastType() : method_call->GetCastType();
    if(method_call->GetMethodCall() && method_call->GetMethodCall()->GetCallType() != ENUM_CALL) {
      method_call = method_call->GetMethodCall();
    }

    if(method_call->GetEnumItem()) {
      const INT64_VALUE value = IsScalarByte(item_cast) ? (method_call->GetEnumItem()->GetId() & 0xff) : method_call->GetEnumItem()->GetId();
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, value));
      if(item_cast && item_cast->GetType() == frontend::FLOAT_TYPE && item_cast->GetDimension() == 0) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, I2F));
      }
    }
    else {
      // '@self' or '@parent' reference
      if(method_call->GetVariable()) {
        EmitVariable(method_call->GetVariable());
      }
      else if(method_call->GetLibraryEnumItem()) {
        const INT64_VALUE value = IsScalarByte(item_cast) ? (method_call->GetLibraryEnumItem()->GetId() & 0xff) : method_call->GetLibraryEnumItem()->GetId();
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeIntLitInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, value));
        // a library's item, 'Runtime->ErrorKind->NIL_DEREFERENCE->As(Float)', as a program's
        if(item_cast && item_cast->GetType() == frontend::FLOAT_TYPE && item_cast->GetDimension() == 0) {
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, I2F));
        }
      }
    }
    is_new_inst = false;
  }
  // instance
  else if(method_call->GetCallType() == NEW_INST_CALL) {
    // declarations
    std::vector<Expression*> expressions = method_call->GetCallingParameters()->GetExpressions();
    for(size_t i = 0; i < expressions.size(); ++i) {
      EmitExpression(expressions[i]);
      EmitClassCast(expressions[i], true);
      new_char_str_count = 0;
    }

    // new object instance
    // (with the type arguments a generic class is given: NewTypeTerm)
    Method* method = method_call->GetMethod();
    IntermediateInstruction* new_instr;
    std::wstring new_class_name;
    if(method) {
      new_class_name = method->GetClass()->GetName();
      if(is_lib) {
        new_instr = IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LIB_NEW_OBJ_INST, new_class_name);
      }
      else {
        new_instr = IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, NEW_OBJ_INST, (long)method->GetClass()->GetId());
      }
    }
    else {
      LibraryMethod* lib_method = method_call->GetLibraryMethod();
      new_class_name = lib_method->GetLibraryClass()->GetName();

      if(is_lib) {
        new_instr = IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LIB_NEW_OBJ_INST, new_class_name);
      }
      else {
        long klass_id = lib_method->GetLibraryClass()->GetId();
        new_instr = IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, NEW_OBJ_INST, klass_id);
      }
    }
    new_instr->SetOperand6(NewTypeTerm(method_call, new_class_name));
    imm_block->AddInstruction(new_instr);
    is_new_inst = true;
  }
  // method call
  else {
    // declarations
    if(method_call->GetCallingParameters()) {
      const size_t count = method_call->GetCallingParameters()->GetExpressions().size();
      EmitNamedArgumentTemps(method_call);
      for(size_t i = 0; i < count; ++i) {
        EmitCallArgument(method_call, i);
      }
    }
    is_new_inst = false;
  }
}

/****************************
 * A named call to a library method
 * (#1244) passes its arguments in
 * parameter order but evaluates them
 * in the order written: each goes
 * into its own hidden local first.
 * Stack-neutral, so it may run with
 * a chain's receiver on the stack.
 ****************************/
void IntermediateEmitter::EmitNamedArgumentTemps(MethodCall* method_call)
{
  const std::vector<Expression*> expressions = method_call->GetCallingParameters()->GetExpressions();
  const std::vector<size_t> &eval_order = method_call->GetNamedEvalOrder();
  const std::vector<SymbolEntry*> &temps = method_call->GetNamedTemps();
  if(eval_order.empty() || temps.size() != expressions.size()) {
    return;
  }

  for(size_t k = 0; k < eval_order.size(); ++k) {
    const size_t p = eval_order[k];
    EmitExpression(expressions[p]);
    EmitClassCast(expressions[p], true);
    new_char_str_count = 0;
    const bool is_float = temps[p]->GetType()->GetType() == frontend::FLOAT_TYPE && temps[p]->GetType()->GetDimension() == 0;
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num,
                                                                               is_float ? STOR_FLOAT_VAR : STOR_INT_VAR, temps[p]->GetId(), LOCL));
  }
}

/****************************
 * Emits a call's i-th argument: its
 * hidden local, when a named call
 * evaluated it already, or else the
 * expression itself
 ****************************/
void IntermediateEmitter::EmitCallArgument(MethodCall* method_call, const size_t i)
{
  const std::vector<Expression*> expressions = method_call->GetCallingParameters()->GetExpressions();
  const std::vector<SymbolEntry*> &temps = method_call->GetNamedTemps();
  if(!method_call->GetNamedEvalOrder().empty() && temps.size() == expressions.size() && temps[i]) {
    const bool is_float = temps[i]->GetType()->GetType() == frontend::FLOAT_TYPE && temps[i]->GetType()->GetDimension() == 0;
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num,
                                                                               is_float ? LOAD_FLOAT_VAR : LOAD_INT_VAR, temps[i]->GetId(), LOCL));
  }
  else {
    EmitExpression(expressions[i]);
    EmitClassCast(expressions[i], true);
  }
  new_char_str_count = 0;
}

/****************************
 * Translates a method call
 ****************************/
/****************************
 * Emits the arguments of a call whose receiver is on the stack already (a
 * link of a guarded chain, or one after a literal, a conditional or a '??'),
 * and leaves the receiver above them, where an instance method takes its
 * instance from ('under_receiver'; a static function's receiver is its first
 * parameter and stays below).
 *
 * Each argument is swapped under the receiver. A function value is two words
 * and a swap moves one, so 'h?->First()->Apply(f)' called Apply on a word of
 * f: with such an argument the receiver waits in a local of its own instead.
 ****************************/
void IntermediateEmitter::EmitArgumentsUnderReceiver(MethodCall* method_call, Expression* expression, bool under_receiver)
{
  const std::vector<Expression*> arguments = method_call->GetCallingParameters()->GetExpressions();
  bool two_words = false;
  for(size_t i = 0; under_receiver && i < arguments.size(); ++i) {
    // what the argument leaves on the stack is its last link's: a
    // 'h->Items()[1]->Callback()' starts with an 'Item[]' and ends with a
    // function
    Expression* last = arguments[i];
    while(last->GetMethodCall()) {
      last = last->GetMethodCall();
    }
    frontend::Type* type = last->GetCastType() ? last->GetCastType() : last->GetEvalType();
    if(type && type->GetType() == frontend::FUNC_TYPE && type->GetDimension() == 0) {
      two_words = true;
    }
  }

  // (a local for each such call: an argument may hold another)
  long receiver = -1;
  if(two_words) {
    receiver = NewHiddenLocal(OBJ_PARM, L"#receiver#", L"System.Base");
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, STOR_INT_VAR, receiver, LOCL));
  }

  EmitNamedArgumentTemps(method_call);
  for(size_t i = 0; i < arguments.size(); ++i) {
    EmitCallArgument(method_call, i);
    if(under_receiver && !two_words) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, SWAP_INT));
    }
  }

  if(two_words) {
    imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LOAD_INT_VAR, receiver, LOCL));
  }
}

/****************************
 * Emits the subscript applied to a call's RESULT, as in 'GetItems()[0]'.
 *
 * The call has already left the array reference on top of the stack, but
 * LOAD_*_ARY_ELM pops the array FIRST and reads its indices from beneath it.
 * So the index is emitted and then swapped under the array reference.
 *
 * Only a single dimension is supported; the context analyzer rejects anything
 * else, so reaching here with more is a compiler bug rather than user error.
 *
 * 'subscript_mark', when given, receives the instruction count after the
 * subscript and before the element is read (see EmitTryIntrinsic).
 ****************************/
void IntermediateEmitter::EmitCallIndices(MethodCall* method_call, size_t* subscript_mark)
{
  ExpressionList* indices = method_call->GetCallIndices();
  if(!indices) {
    return;
  }

  std::vector<Expression*> index_exprs = indices->GetExpressions();
  if(index_exprs.size() != 1) {
    return;
  }

  EmitExpression(index_exprs[0]);
  if(subscript_mark) {
    *subscript_mark = imm_block->GetSize();
  }
  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, SWAP_INT));

  // the array the call returns: the call's own type is that of its cast, 'Items()[1]->As(Char)'
  Type* type = static_cast<Expression*>(method_call)->GetEvalType();
  if(method_call->GetMethod()) {
    type = method_call->GetMethod()->GetReturn();
  }
  else if(method_call->GetLibraryMethod()) {
    type = method_call->GetLibraryMethod()->GetReturn();
  }
  else if(method_call->IsFunctionalCall() && method_call->GetFunctionalEntry() && method_call->GetFunctionalEntry()->GetType()->GetFunctionReturn()) {
    type = method_call->GetFunctionalEntry()->GetType()->GetFunctionReturn();
  }
  const frontend::EntryType base = type ? type->GetType() : frontend::INT_TYPE;

  instructions::InstructionType instr;
  switch(base) {
  case frontend::BYTE_TYPE:
    instr = LOAD_BYTE_ARY_ELM;
    break;

  case frontend::CHAR_TYPE:
    instr = LOAD_CHAR_ARY_ELM;
    break;

  case frontend::FLOAT_TYPE:
    instr = LOAD_FLOAT_ARY_ELM;
    break;

  // A Bool[] is allocated as NEW_BYTE_ARY and a local element of one is read
  // with LOAD_BYTE_ARY_ELM, so reading a call's result with the int-width load
  // pulled several bytes from the element offset instead of one. The value then
  // depended on the neighbouring elements and on the platform's layout, which
  // is why a different boolean expression misevaluated on each backend.
  case frontend::BOOLEAN_TYPE:
    instr = LOAD_BYTE_ARY_ELM;
    break;

  // object, string and int elements are all reference/int width
  default:
    instr = LOAD_INT_ARY_ELM;
    break;
  }

  imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, instr, 1, LOCL));
}

/****************************
 * Whether a call's receiver is a value of a type parameter (as
 * ItermediateOptimizer::ReceiverIsTypeParameter has it)
 ****************************/
bool IntermediateEmitter::ReceiverIsTypeParameter(MethodCall* method_call)
{
  if(method_call->IsOnParameterBound()) {
    return true;
  }
  frontend::Type* receiver = nullptr;
  if(method_call->GetEntry()) {
    receiver = method_call->GetEntry()->GetType();
  }
  else if(method_call->GetVariable()) {
    receiver = method_call->GetVariable()->GetEvalType();
  }
  else if(method_call->GetPreviousExpression()) {
    receiver = method_call->GetPreviousExpression()->GetEvalType();
  }

  return receiver && (!receiver->GetMethodGeneric().empty() || !receiver->GetClassGeneric().empty() || !receiver->GetScopeGeneric().empty());
}

void IntermediateEmitter::EmitMethodCall(MethodCall* method_call, bool is_nested)
{
  cur_line_num = static_cast<Statement*>(method_call)->GetLineNumber();

  // 'F(a)(b)': the previous link left a function value on the stack
  if(method_call->IsCurriedCall()) {
    EmitCurriedCall(method_call);
    return;
  }

  // new array
  if(method_call->GetCallType() == NEW_ARRAY_CALL) {
    std::vector<Expression*> expressions = method_call->GetCallingParameters()->GetExpressions();
    // array copy constructor
    if(expressions.size() == 1 && frontend::IsArrayCopySource(expressions[0])) {

      // Each element type's copy constructor is a call into System.$<T>:Copy.
      // A library build must emit that call symbolically: the ids below are
      // local to the .obl being written, and the program that links it numbers
      // its own classes. Baking them in wrote a MTHD_CALL whose class id the
      // consuming build had never heard of, and the optimizer then looked it
      // up and dereferenced a map::end() -- a bare SIGSEGV out of obc, with no
      // message and no output file (#958).
      Type* type = method_call->GetArrayType();
      switch(type->GetType()) {
      // Bool[] copies through $Byte:Copy, as it allocates and indexes through
      // the byte instructions (NEW_BYTE_ARY, LOAD_BYTE_ARY_ELM) -- the same
      // pairing the new-array-instance switch below already makes. There is no
      // System.$Bool:Copy to call, and leaving BOOLEAN_TYPE out of this switch
      // did not fail loudly: it fell to the default, emitted nothing, and left
      // the source reference on the stack as the result, so 'Bool->New[src]'
      // silently handed back src itself. Writing through src then changed the
      // copy.
      case frontend::BOOLEAN_TYPE:
      case BYTE_TYPE: {
        LibraryClass* lib_class = parsed_program->GetLinker()->SearchClassLibraries(L"System.$Byte", parsed_program->GetLibUses());
        if(lib_class) {
          LibraryMethod* lib_mthd = lib_class->GetMethod(L"System.$Byte:Copy:b*,");
          if(lib_mthd) {
            imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
            if(is_lib) {
              imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LIB_MTHD_CALL, 0L, L"System.$Byte", L"System.$Byte:Copy:b*,"));
            }
            else {
              imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, MTHD_CALL, lib_class->GetId(), lib_mthd->GetId(), lib_mthd->IsNative()));
            }
          }
        }
      }
        break;

      case frontend::CHAR_TYPE: {
        LibraryClass* lib_class = parsed_program->GetLinker()->SearchClassLibraries(L"System.$Char", parsed_program->GetLibUses());
        if(lib_class) {
          LibraryMethod* lib_mthd = lib_class->GetMethod(L"System.$Char:Copy:c*,");
          if(lib_mthd) {
            imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
            if(is_lib) {
              imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LIB_MTHD_CALL, 0L, L"System.$Char", L"System.$Char:Copy:c*,"));
            }
            else {
              imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, MTHD_CALL, lib_class->GetId(), lib_mthd->GetId(), lib_mthd->IsNative()));
            }
          }
        }
      }
        break;

      case frontend::INT_TYPE: {
        LibraryClass* lib_class = parsed_program->GetLinker()->SearchClassLibraries(L"System.$Int", parsed_program->GetLibUses());
        if(lib_class) {
          LibraryMethod* lib_mthd = lib_class->GetMethod(L"System.$Int:Copy:i*,");
          if(lib_mthd) {
            imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
            if(is_lib) {
              imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LIB_MTHD_CALL, 0L, L"System.$Int", L"System.$Int:Copy:i*,"));
            }
            else {
              imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, MTHD_CALL, lib_class->GetId(), lib_mthd->GetId(), lib_mthd->IsNative()));
            }
          }
        }
      }
        break;

      case frontend::FLOAT_TYPE: {
        LibraryClass* lib_class = parsed_program->GetLinker()->SearchClassLibraries(L"System.$Float", parsed_program->GetLibUses());
        if(lib_class) {
          LibraryMethod* lib_mthd = lib_class->GetMethod(L"System.$Float:Copy:f*,");
          if(lib_mthd) {
            imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
            if(is_lib) {
              imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LIB_MTHD_CALL, 0L, L"System.$Float", L"System.$Float:Copy:f*,"));
            }
            else {
              imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, MTHD_CALL, lib_class->GetId(), lib_mthd->GetId(), lib_mthd->IsNative()));
            }
          }
        }
      }
        break;

      default:
        break;
      }
    }
    // new array instance
    else {
      switch(method_call->GetArrayType()->GetType()) {
      case frontend::BYTE_TYPE:
      case frontend::BOOLEAN_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, NEW_BYTE_ARY, (long)expressions.size()));
        break;

      case frontend::CHAR_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, NEW_CHAR_ARY, (long)expressions.size()));
        break;

      case frontend::INT_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, NEW_INT_ARY, (long)expressions.size()));
        break;

      case frontend::CLASS_TYPE:
        // an array of references, which the collector scans (GC roots phase 6); an
        // enum's is an Int[], as it is declared
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num,
                                                                                   IsEnumArray(method_call->GetArrayType()) ? NEW_INT_ARY : NEW_OBJ_ARY, (long)expressions.size()));
        break;

      case frontend::FLOAT_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, NEW_FLOAT_ARY, (long)expressions.size()));
        break;

      default:
        break;
      }
    }
  }
  else {
    // literal and variable method calls
    Variable* variable = method_call->GetVariable();
    SymbolEntry* entry = method_call->GetEntry();

    bool is_index_size = false;
    // set when an array receiver is loaded below; its instance word is pushed once
    // the receiver's arguments are on the stack, since the array is parameter 0
    bool array_receiver_loaded = false;
    if(variable && variable->IsInternalVariable()) {
      entry = variable->GetEntry();
      is_index_size = true;
    }

    if(variable && method_call->GetCallType() == METHOD_CALL) {
      // emit variable, then the receiver's own 'As' cast; any other class cast
      // on the call converts its result and follows the call (CastsCallResult)
      EmitVariable(variable);
      if(!CastsCallResult(method_call)) {
        EmitClassCast(method_call);
      }
      // '(v->As(C))->M()': the cast is the variable's alone, and M() ran on whatever v holds
      else if(variable->GetCastType() && variable->GetCastType()->GetType() == frontend::CLASS_TYPE) {
        EmitClassCast(variable);
      }

      // An unindexed object array receiver reached through a variable (e.g. an
      // array captured by a lambda, which is resolved as a closure-copy variable)
      // needs the instance memory pushed after it, exactly like the array entry
      // path below. Without it Size()/array calls pop one value too many (#849).
      Type* receiver_type = variable->GetCastType() ? variable->GetCastType() :
        (variable->GetEntry() ? variable->GetEntry()->GetType() : nullptr);
      if(!variable->GetIndices() && receiver_type &&
         receiver_type->GetType() == CLASS_TYPE && receiver_type->GetDimension() > 0) {
        array_receiver_loaded = true;
      }
      // a jagged array's row, 'rows[i]->Size()', is an array receiver too (#1246)
      else if(variable->IsRowValue()) {
        array_receiver_loaded = true;
      }
    }
    else if(variable && method_call->GetTypeOf()) {
      EmitVariable(variable);
    }
    else if(entry) {
      // memory context
      MemoryContext mem_context;
      if(entry->IsLocal()) {
        mem_context = LOCL;
      }
      else if(entry->IsStatic()) {
        mem_context = CLS;
      }
      else {
        mem_context = INST;
      }

      if(entry->GetType()->GetDimension() > 0 && entry->GetType()->GetType() == CLASS_TYPE) {
        // load instance or class memory
        if(mem_context == INST) {
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
        } else if(mem_context == CLS) {
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_CLS_MEM));
        }
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INT_VAR, entry->GetId(), mem_context));
        array_receiver_loaded = true;
      }
      else if(!entry->IsSelf()) {
        switch(entry->GetType()->GetType()) {
        case frontend::BOOLEAN_TYPE:
        case frontend::BYTE_TYPE:
        case frontend::CHAR_TYPE:
        case frontend::INT_TYPE:
        case frontend::CLASS_TYPE:
          // load instance or class memory
          if(mem_context == INST) {
            imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
          } else if(mem_context == CLS) {
            imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_CLS_MEM));
          }
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INT_VAR, entry->GetId(), mem_context));
          break;

        case frontend::FLOAT_TYPE:
          // load instance or class memory
          if(mem_context == INST) {
            imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
          }
          else if(mem_context == CLS) {
            imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_CLS_MEM));
          }

          if(entry->GetType()->GetDimension() > 0) {
            imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INT_VAR, entry->GetId(), mem_context));
          }
          else {
            imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_FLOAT_VAR, entry->GetId(), mem_context));
          }
          break;

        case frontend::FUNC_TYPE:
          // load instance or class memory
          if(mem_context == INST) {
            imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
          } else if(mem_context == CLS) {
            imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_CLS_MEM));
          }
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_FUNC_VAR, entry->GetId(), mem_context));
          break;

        default:
          break;
        }
      } else {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
      }
    }

    // the receiver is on the stack now, so its arguments follow it
    if(ReceiverIsFirstParameter(method_call)) {
      emitting_deferred_params = true;
      EmitMethodCallParameters(method_call);
    }

    // then an array receiver's instance word, last, as for any static '$' call
    if(array_receiver_loaded) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
    }

    // A jagged array's element, 'rows[i][j]->PrintLine()' (#1246), has the last
    // array's element type, not the entry's row type: a primitive one is a
    // static '$' call that takes the instance word, as any primitive receiver.
    if(variable && !variable->IsRowValue() && !variable->GetChainedTypes().empty()) {
      switch(variable->GetChainedTypes().back()->GetType()) {
      case frontend::BOOLEAN_TYPE:
      case frontend::BYTE_TYPE:
      case frontend::CHAR_TYPE:
      case frontend::INT_TYPE:
      case frontend::FLOAT_TYPE:
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
        break;

      default:
        break;
      }
    }

    // program method call
    if(method_call->GetMethod()) {
      Method* method = method_call->GetMethod();
      if(method_call->GetCallType() == PARENT_CALL ||
         (method->GetMethodType() != NEW_PUBLIC_METHOD &&
          method->GetMethodType() != NEW_PRIVATE_METHOD) ||
         // a constructor naming its own overload ('Node->New(n - 1)' inside 'Node:New(n)') still
         // builds a new object, so the receiver is not loaded like it is for a plain call
         (current_method == method && !is_new_inst)) {
        if(entry) {
          switch(entry->GetType()->GetType()) {
          case frontend::BOOLEAN_TYPE:
          case frontend::BYTE_TYPE:
          case frontend::CHAR_TYPE:
          case frontend::INT_TYPE:
          case frontend::FLOAT_TYPE:
          case frontend::FUNC_TYPE:
            imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
            break;

          case frontend::CLASS_TYPE:
            // an enum array entry receiver was already loaded like an object array
            if(!array_receiver_loaded &&
               (parsed_program->GetLinker()->SearchEnumLibraries(entry->GetType()->GetName(), parsed_program->GetLibUses()) ||
                SearchProgramEnums(entry->GetType()->GetName()))) {
              imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
            }
            break;

          default:
            break;
          }
          // enum check
          if(entry->GetType()->GetType() == frontend::CLASS_TYPE && !array_receiver_loaded &&
             SearchProgramEnums(entry->GetType()->GetName())) {
            imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
          }
        }
        // a scalar cast makes the receiver a scalar ('e->As(Int)->PrintLine()' on an enum variable)
        else if(!is_nested && (!variable || variable->GetEntry()->GetType()->GetType() != CLASS_TYPE ||
                               (variable->GetCastType() && variable->GetCastType()->GetType() != CLASS_TYPE))) {
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
        }
        else if(method_call->IsEnumCall() && !array_receiver_loaded) {
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
        }
      }
      else if((current_method->GetMethodType() == NEW_PUBLIC_METHOD || current_method->GetMethodType() == NEW_PRIVATE_METHOD) &&
              (method->GetMethodType() == NEW_PUBLIC_METHOD || method->GetMethodType() == NEW_PRIVATE_METHOD) && !is_new_inst) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
      }
    }
    // library method call
    else if(method_call->GetLibraryMethod()) {
      LibraryMethod* lib_method = method_call->GetLibraryMethod();
      if(lib_method->GetMethodType() != NEW_PUBLIC_METHOD &&
         lib_method->GetMethodType() != NEW_PRIVATE_METHOD) {
        if(entry) {
          switch(entry->GetType()->GetType()) {
          case frontend::BOOLEAN_TYPE:
          case frontend::BYTE_TYPE:
          case frontend::CHAR_TYPE:
          case frontend::INT_TYPE:
          case frontend::FLOAT_TYPE:
          case frontend::FUNC_TYPE:
            imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
            break;

          case frontend::CLASS_TYPE:
            // an enum array entry receiver was already loaded like an object array
            if((!array_receiver_loaded &&
                (parsed_program->GetLinker()->SearchEnumLibraries(entry->GetType()->GetName(), parsed_program->GetLibUses()) ||
                 SearchProgramEnums(entry->GetType()->GetName()))) || is_index_size) {
              imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
            }
            break;

          default:
            break;
          }
          // (A library's enum is loaded by the case above, as a program's
          // is. It was loaded here a second time: every call on a variable
          // of a library's enum, 'e->Pow(3)' or 'e->PrintLine()' for an 'e :=
          // Runtime->ErrorKind->INDEX_OUT_OF_BOUNDS', left a word on the
          // stack, and the program was refused when it was loaded.)
        }
        // a scalar cast makes the receiver a scalar ('e->As(Int)->PrintLine()' on an enum variable)
        else if(!is_nested && (!variable || variable->GetEntry()->GetType()->GetType() != CLASS_TYPE ||
                               (variable->GetCastType() && variable->GetCastType()->GetType() != CLASS_TYPE))) {
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
        }
        else if(method_call->IsEnumCall() && !array_receiver_loaded) {
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
        }
        // note: localized hack for edge case
        else if(is_nested && !array_receiver_loaded && lib_method->GetLibraryClass()->GetName() == BASE_ARRAY_CLASS_ID) {
          imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
        }
      }
      // a constructor calling another one needs the current instance as its receiver; so does 'Parent(...)'
      // from an ordinary method, as the program-method branch above already does for PARENT_CALL
      else if((method_call->GetCallType() == PARENT_CALL ||
               current_method->GetMethodType() == NEW_PUBLIC_METHOD || current_method->GetMethodType() == NEW_PRIVATE_METHOD) &&
              (lib_method->GetMethodType() == NEW_PUBLIC_METHOD || lib_method->GetMethodType() == NEW_PRIVATE_METHOD) && !is_new_inst) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LOAD_INST_MEM));
      }
    }

    // a call found in another bound of a type parameter than its first: the value is
    // of the first as far as the image says, so it is cast to the bound the method is of
    // (the receiver is the word on top, under no argument)
    if(ReceiverIsFirstParameter(method_call)) {
    }
    else if(method_call->GetBoundReceiverClass()) {
      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LIB_OBJ_INST_CAST, method_call->GetBoundReceiverClass()->GetName()));
      }
      else {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, OBJ_INST_CAST, (long)method_call->GetBoundReceiverClass()->GetId()));
      }
    }
    else if(method_call->GetBoundReceiverLibraryClass()) {
      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LIB_OBJ_INST_CAST, method_call->GetBoundReceiverLibraryClass()->GetName()));
      }
      else {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, OBJ_INST_CAST, (long)method_call->GetBoundReceiverLibraryClass()->GetId()));
      }
    }
    // In a library, a method of a class called on a value of a type parameter,
    // '@v->Name()' in a 'Box<T : Animal>': where the program that links the
    // library puts a getter in place of its call, the value is read as an
    // Animal, and as far as the image says it is a 'T' ("a variable the
    // object's class does not declare", when the program is loaded). A
    // program's own call is kept a call (ItermediateOptimizer::
    // ReceiverIsTypeParameter); a library's cannot say so to the program that
    // links it, so the value is cast to the method's class, which it is.
    else if(is_lib && ReceiverIsTypeParameter(method_call)) {
      if(method_call->GetMethod() && !method_call->GetMethod()->IsStatic() && !method_call->GetMethod()->IsVirtual() &&
         method_call->GetMethod()->GetMethodType() != NEW_PUBLIC_METHOD && method_call->GetMethod()->GetMethodType() != NEW_PRIVATE_METHOD &&
         !method_call->GetMethod()->GetClass()->IsInterface()) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LIB_OBJ_INST_CAST, method_call->GetMethod()->GetClass()->GetName()));
      }
      else if(!method_call->GetMethod() && method_call->GetLibraryMethod() && !method_call->GetLibraryMethod()->IsStatic() &&
              !method_call->GetLibraryMethod()->IsVirtual() && method_call->GetLibraryMethod()->GetMethodType() != NEW_PUBLIC_METHOD &&
              method_call->GetLibraryMethod()->GetMethodType() != NEW_PRIVATE_METHOD &&
              !method_call->GetLibraryMethod()->GetLibraryClass()->IsInterface() &&
              method_call->GetLibraryMethod()->GetLibraryClass()->GetName() != L"System.Base") {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LIB_OBJ_INST_CAST, method_call->GetLibraryMethod()->GetLibraryClass()->GetName()));
      }
    }

    // program method call
    if(method_call->GetMethod()) {
      Method* method = method_call->GetMethod();
      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LIB_MTHD_CALL, method->IsNative(),
                                                                                   method->GetClass()->GetName(),
                                                                                   method->GetEncodedName()));
      } else {
        int klass_id = method->GetClass()->GetId();
        int method_id = method->GetId();
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, MTHD_CALL, klass_id, method_id, method->IsNative()));
      }
    }
    // library method call
    else if(method_call->GetLibraryMethod()) {
      LibraryMethod* lib_method = method_call->GetLibraryMethod();
      if(is_lib) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, LIB_MTHD_CALL, lib_method->IsNative(),
                                                                                   lib_method->GetLibraryClass()->GetName(),
                                                                                   lib_method->GetName()));
      } else {
        int klass_id = lib_method->GetLibraryClass()->GetId();
        int method_id = lib_method->GetId();
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, static_cast<Expression*>(method_call), cur_line_num, MTHD_CALL, klass_id, method_id, lib_method->IsNative()));
      }
    }
  }

  new_char_str_count = 0;
  is_new_inst = false;
}

/****************************
 * Emits expressions
 ****************************/
void IntermediateEmitter::EmitExpressions(ExpressionList* declarations)
{
  std::vector<Expression*> expressions = declarations->GetExpressions();
  for(size_t i = 0; i < expressions.size(); ++i) {
    EmitExpression(expressions[i]);
  }
}

/****************************
 * Calculates the memory space
 * needed for a method or class
 ****************************/
int IntermediateEmitter::CalculateEntrySpace(SymbolTable* table, int &index, IntermediateDeclarations* declarations, Class* owner, bool is_static)
{
  if(table) {
    int var_space = 0;
    std::vector<SymbolEntry*> entries = table->GetEntries();

    for(size_t i = 0; i < entries.size(); ++i) {
      SymbolEntry* entry = entries[i];
      if(entry->IsClosureEntry()) {
        continue;
      }
      if(!entry->IsSelf() && entry->IsStatic() == is_static) {
        const int words = AddDeclaration(entry, owner, declarations);
        if(words > 0) {
          entry->SetId(index);
          index += words;
          var_space += words;
        }
      }
    }

    return var_space * sizeof(INT64_VALUE);
  }

  return 0;
}

/****************************
 * Declares a variable: a local, a field or a capture of a class ('owner', which
 * says what its type parameters and its own enums are called). Returns the words
 * it takes, two for a function value.
 *
 * The declaration is what the collector walks a frame and an object by, and what
 * the verifier (vm/arch/ref_map.h) holds the code to: besides its kind it says
 * which class an object, or an element of an object array, is of, and which
 * function type a function value has.
 ****************************/
int IntermediateEmitter::AddDeclaration(SymbolEntry* entry, Class* owner, IntermediateDeclarations* declarations)
{
  Type* type = entry->GetType();
  std::wstring type_name;
  const instructions::ParamType kind = DeclaredKind(type, owner, type_name);
  if(kind == NO_DECLARATION) {
    return 0;
  }

#ifdef _DEBUG
  GetLogger() << L"\t" << IntermediateDeclarations::KindName(kind) << L": name=" << entry->GetName()
    << L", type='" << type_name << L"', dim=" << type->GetDimension() << std::endl;
#endif
  const bool is_bool = type->GetType() == frontend::BOOLEAN_TYPE && type->GetDimension() == 0;
  IntermediateDeclaration* declaration = new IntermediateDeclaration(entry->GetName(), kind, is_bool, type_name);
  declarations->AddParameter(declaration);
  // (a parent's field in a class below it)
  if(owner != current_class) {
    declaration->ForgetClassParameters();
  }

  return kind == FUNC_PARM ? 2 : 1;
}

/****************************
 * How a variable of a type is declared, and the name its declaration records
 * (IntermediateDeclaration::GetTypeName).
 ****************************/
instructions::ParamType IntermediateEmitter::DeclaredKind(Type* type, Class* owner, std::wstring &type_name)
{
  type_name.clear();
  const bool is_array = type->GetDimension() > 0;
  switch(type->GetType()) {
  case frontend::BOOLEAN_TYPE:
    // Bool arrays are allocated as byte arrays (NEW_BYTE_ARY), so declare them as such
  case frontend::BYTE_TYPE:
    return is_array ? BYTE_ARY_PARM : INT_PARM;

  case frontend::INT_TYPE:
    return is_array ? INT_ARY_PARM : INT_PARM;

  case frontend::CHAR_TYPE:
    return is_array ? CHAR_ARY_PARM : CHAR_PARM;

  case frontend::FLOAT_TYPE:
    return is_array ? FLOAT_ARY_PARM : FLOAT_PARM;

  case frontend::CLASS_TYPE:
    if(DeclaredObject(type, owner, type_name)) {
      return is_array ? INT_ARY_PARM : INT_PARM;
    }
    return is_array ? OBJ_ARY_PARM : OBJ_PARM;

  case frontend::FUNC_TYPE:
    type_name = DeclaredFunction(type, owner);
    return FUNC_PARM;

  default:
    return NO_DECLARATION;
  }
}

/****************************
 * A function type as a declaration records it: the encoding a method's signature
 * uses, with every class by its full name, an enum as the Int it is and 'o.?' for
 * an object whose class is not said (a type parameter), which a signature spells
 * as if 'T' were a class.
 ****************************/
std::wstring IntermediateEmitter::DeclaredFunction(Type* type, Class* owner)
{
  std::vector<Type*> words = type->GetFunctionParameters();
  const size_t params = words.size();
  words.push_back(type->GetFunctionReturn());

  std::wstring encoded = L"m.(";
  for(size_t i = 0; i < words.size(); ++i) {
    Type* word = words[i];
    if(i == params) {
      encoded += L")~";
    }
    if(!word) {
      // a type known by its spelling only: it says nothing here
      return L"";
    }

    std::wstring class_name;
    switch(word->GetType()) {
    case frontend::NIL_TYPE:
      encoded += L'n';
      break;
    case frontend::BOOLEAN_TYPE:
      encoded += L'l';
      break;
    case frontend::BYTE_TYPE:
      encoded += L'b';
      break;
    case frontend::INT_TYPE:
      encoded += L'i';
      break;
    case frontend::CHAR_TYPE:
      encoded += L'c';
      break;
    case frontend::FLOAT_TYPE:
      encoded += L'f';
      break;
    case frontend::CLASS_TYPE:
      if(DeclaredObject(word, owner, class_name)) {
        encoded += L'i';
      }
      else {
        encoded += L"o." + (class_name.empty() ? std::wstring(L"?") : class_name);
      }
      break;
    case frontend::FUNC_TYPE: {
      const std::wstring nested = DeclaredFunction(word, owner);
      if(nested.empty()) {
        return L"";
      }
      encoded += nested;
    }
      break;
    default:
      return L"";
    }
    for(int j = 0; j < word->GetDimension(); ++j) {
      encoded += L'*';
    }
    if(i < params) {
      encoded += L',';
    }
  }

  return encoded;
}

/****************************
 * The class a type names, as a declaration records it: with the types a generic
 * class is given ('Collection.Vector<o.System.String,>'), or the type parameter it
 * is, '$0' for a class's first and '%T' for a method's own T. True for an enum, and
 * no name when nothing is known (DeclaredClass).
 ****************************/
bool IntermediateEmitter::DeclaredObject(Type* type, Class* owner, std::wstring &type_name, bool exact)
{
  // For the type an instruction names: a type parameter that reads as its bound,
  // and is known for one only by a note (Type::GetTermParameter, or the one the
  // analyzer keeps for a parameter that came through a call). The bound is not the
  // type: a method's own parameter is not known when the program runs, a class's
  // is the instance's, and one of neither is not known.
  if(exact) {
    const std::wstring &parameter = type->GetTermParameter().empty() ? type->GetScopeGeneric() : type->GetTermParameter();
    if(!parameter.empty()) {
      const int index = parameter[0] == L'%' || (current_method && current_method->HasGenericName(parameter)) ? -1 : owner->GenericIndex(parameter);
      type_name = index > -1 ? L'$' + std::to_wstring(index) : std::wstring(L"?");
      return false;
    }
  }

  if(DeclaredClass(type, owner, type_name)) {
    return true;
  }

  if(type_name.empty()) {
    if(!type->GetMethodGeneric().empty()) {
      type_name = L'%' + type->GetMethodGeneric();
    }
    else {
      const int index = owner->GenericIndex(type->GetClassGeneric().empty() ? type->GetName() : type->GetClassGeneric());
      if(index > -1) {
        type_name = L'$' + std::to_wstring(index);
      }
    }
    return false;
  }

  if(type->HasGenerics()) {
    const std::vector<Type*> arguments = type->GetGenerics();
    type_name += L'<';
    const std::vector<bool> varies = VaryingParameters(type_name.substr(0, type_name.size() - 1));
    for(size_t i = 0; i < arguments.size(); ++i) {
      std::wstring argument;
      // (an instruction's type says an 'out' or 'in' argument too: the run-time check
      // knows the parameter's variance, where the loader's comparison does not)
      if(!arguments[i] || arguments[i]->GetType() != frontend::CLASS_TYPE || arguments[i]->GetDimension() > 0 ||
         DeclaredObject(arguments[i], owner, argument, exact) || argument.empty() || type->IsAsserted() ||
         (!exact && i < varies.size() && varies[i])) {
        argument = L"?";
      }
      type_name += L"o." + argument + L',';
    }
    type_name += L'>';
  }

  return false;
}

/****************************
 * The type arguments an instruction names for a generic class, as it records them:
 * 'Cell<o.Dog,>', 'Collection.Vector<o.$0,>' in a method of a class whose first type
 * parameter is given, 'o.%T' for a method's own T and 'o.?' for what is not known.
 * Empty when the class takes none or is not given one each. The VM keeps the type an
 * instance is made with in the instance and holds a cast and a type test to it
 * (docs/DESIGN_GENERIC_CAST_CHECK.md).
 *
 * A function and a lambda have no instance to read the class's type parameters
 * from, so each is '?' there.
 ****************************/
std::wstring IntermediateEmitter::TypeTerm(const std::wstring &class_name, const std::vector<Type*> &arguments)
{
  if(arguments.empty() || !current_class || arguments.size() != VaryingParameters(class_name).size()) {
    return L"";
  }

  std::wstring term = class_name + L'<';
  for(Type* argument : arguments) {
    std::wstring name;
    if(!argument || argument->GetType() != frontend::CLASS_TYPE || argument->GetDimension() > 0 ||
       DeclaredObject(argument, current_class, name, true) || name.empty()) {
      name = L"?";
    }
    term += L"o." + name + L',';
  }
  term += L'>';

  if(!current_method || current_method->IsStatic() || current_method->IsLambda()) {
    term = IntermediateDeclaration::MapTypeParameters(term, [](const std::wstring &parameter) {
      return parameter[0] == L'$' || parameter[0] == L'&' ? std::wstring(L"?") : parameter;
    });
  }

  return term;
}

// the type a cast names, when the class it casts to is that type's
std::wstring IntermediateEmitter::CastTypeTerm(Expression* expression, const std::wstring &class_name)
{
  Type* type = expression->GetToType();
  // A cast written to a type parameter of the method's class, 'v->As(T)': the class
  // cast to is the parameter's bound, and '$0' beside it says which type argument of
  // the instance the object is held to (ContextAnalyzer::CheckCastToParameter).
  // The parameter is known by the cast that was written, which reads as the bound and
  // keeps the parameter's name; a conversion of what a chain returns names another
  // class, or is left out (EmitClassCast).
  Type* written = expression->GetCastType();
  if(written && written->GetType() == frontend::CLASS_TYPE && written->GetDimension() == 0 && !written->HasGenerics() &&
     written->GetMethodGeneric().empty() && written->GetName() == class_name && current_class && current_method &&
     !current_method->IsStatic() && !current_method->IsLambda()) {
    const std::wstring &parameter = written->GetClassGeneric().empty() ? written->GetName() : written->GetClassGeneric();
    const int index = current_method->HasGenericName(parameter) ? -1 : current_class->GenericIndex(parameter);
    if(index > -1) {
      return L'$' + std::to_wstring(index);
    }
  }
  if(!type || type->GetType() != frontend::CLASS_TYPE || type->GetDimension() > 0 || !type->HasGenerics() || type->IsAsserted()) {
    return L"";
  }
  // (DeclaredClass looks a name up in the class being emitted)
  std::wstring named;
  if(!current_class || DeclaredClass(type, current_class, named) || named != class_name) {
    return L"";
  }

  return TypeTerm(class_name, type->GetGenerics());
}

// the type a 'new' makes an instance of: the arguments written at the call, or the
// ones its type was resolved to
std::wstring IntermediateEmitter::NewTypeTerm(MethodCall* method_call, const std::wstring &class_name)
{
  if(method_call->HasConcreteTypes()) {
    return TypeTerm(class_name, method_call->GetConcreteTypes());
  }

  Type* type = method_call->GetEvalType();
  std::wstring named;
  if(!type || type->GetType() != frontend::CLASS_TYPE || type->GetDimension() > 0 || !type->HasGenerics() || type->IsAsserted() ||
     DeclaredClass(type, current_class, named) || named != class_name) {
    return L"";
  }

  return TypeTerm(class_name, type->GetGenerics());
}

// the type a 'TypeOf' names
std::wstring IntermediateEmitter::TypeOfTerm(Type* type_of, const std::wstring &class_name)
{
  if(!type_of || type_of->GetDimension() > 0 || !type_of->HasGenerics()) {
    return L"";
  }

  return TypeTerm(class_name, type_of->GetGenerics());
}

/****************************
 * The type parameters of a class declared 'out' or 'in'. A 'Producer<Dog>' is
 * passed as a 'Producer<Animal>', so what such an argument is says nothing the
 * loader could hold another to; it is recorded as unsaid.
 ****************************/
std::vector<bool> IntermediateEmitter::VaryingParameters(const std::wstring &class_name)
{
  std::vector<bool> varies;
  if(Class* klass = SearchProgramClasses(class_name)) {
    for(Class* parameter : klass->GetGenericClasses()) {
      varies.push_back(parameter->GetVariance() != frontend::GENERIC_INVARIANT);
    }
  }
  else if(LibraryClass* lib_klass = parsed_program->GetLinker()->SearchClassLibraries(class_name, parsed_program->GetLibUses())) {
    for(LibraryClass* parameter : lib_klass->GetGenericClasses()) {
      varies.push_back(parameter->GetVariance() != frontend::GENERIC_INVARIANT);
    }
  }

  return varies;
}

/****************************
 * The class a type names, by its full name, in the analyzer's order of search. True
 * when the name is an enum's, which is held as an Int. The class name is left empty
 * for a type parameter and for an array taken as an element (a jagged array's row):
 * nothing is known of the object there.
 ****************************/
bool IntermediateEmitter::DeclaredClass(Type* type, Class* owner, std::wstring &class_name)
{
  class_name.clear();
  const std::wstring name = type->GetName();
  // (a type parameter resolved to its bound is still one)
  if(IsRowTypeName(name) || !type->GetMethodGeneric().empty() || !type->GetClassGeneric().empty()) {
    return false;
  }

  Class* klass = parsed_program->GetClass(name);
  if(!klass) {
    if(parsed_program->GetEnum(name) || parsed_program->GetEnum(owner->GetName() + L"#" + name)) {
      return true;
    }
    if(owner->GetGenericClass(name)) {
      return false;
    }
    klass = SearchProgramClasses(name);
  }
  if(klass) {
    class_name = klass->GetName();
    return false;
  }

  if(SearchProgramEnums(name)) {
    return true;
  }

  LibraryClass* lib_klass = parsed_program->GetLinker()->SearchClassLibraries(name, parsed_program->GetLibUses());
  if(lib_klass) {
    class_name = lib_klass->GetName();
    return false;
  }

  return parsed_program->GetLinker()->SearchEnumLibraries(name, parsed_program->GetLibUses()) != nullptr;
}

/****************************
 * The word an instance of a generic class holds its type arguments in: the id of
 * a descriptor the VM keeps (vm/arch/type_desc.h), 0 while they are not known.
 * It is the last field the first generic class of a line of parents declares,
 * and the classes below it inherit it, so it sits at one index in all of them.
 * Last, because a native library and the debugger find the fields of a library's
 * class by number. No program can name it ('#'), the loader refuses bytecode
 * that reads or writes it, and it is not serialized.
 *
 * Returns the bytes added; 'types_slot' is the word's index, -1 for none so far.
 ****************************/
int IntermediateEmitter::AddTypesSlot(Class* klass, int &index, IntermediateDeclarations* declarations, int &types_slot)
{
  if(types_slot > -1 || !klass->HasGenerics() || klass->IsInterface()) {
    return 0;
  }

  declarations->AddParameter(new IntermediateDeclaration(klass->GetName() + L":#types", INT_PARM));
  types_slot = index++;

  return sizeof(INT64_VALUE);
}

/****************************
 * Calculates the memory space
 * needed for a method or class
 ****************************/
int IntermediateEmitter::CalculateEntrySpace(IntermediateDeclarations* declarations, bool is_static)
{
  int size = 0;
  int index = 0;
  int types_slot = -1;

  // class
  if(!current_method) {
    std::stack<Class*> parents;

    // setup dependency order
    Class* parent = current_class->GetParent();
    LibraryClass* lib_parent = current_class->GetLibraryParent();
    while(parent || lib_parent) {
      if(parent) {
        parents.push(parent);

        // next
        lib_parent = parent->GetLibraryParent();
        parent = parent->GetParent();
      }
      else if(lib_parent) {
        break;
      }
    }

    // emit derived library dependencies
    if(lib_parent) {
      if(is_static) {
        size += lib_parent->GetClassSpace();
        // update entries
        std::vector<IntermediateDeclaration*> lib_cls_dclrs = lib_parent->GetClassEntries()->GetParameters();
        for(size_t i = 0; i < lib_cls_dclrs.size(); ++i) {
          declarations->AddParameter(lib_cls_dclrs[i]->CopyForChild());
        }
      }
      else {
        size += lib_parent->GetInstanceSpace();
        // update entries
        std::vector<IntermediateDeclaration*> lib_inst_dclrs = lib_parent->GetInstanceEntries()->GetParameters();
        for(size_t i = 0; i < lib_inst_dclrs.size(); ++i) {
          declarations->AddParameter(lib_inst_dclrs[i]->CopyForChild());
        }
        // (the word a generic class above holds its type arguments in is among them)
        types_slot = lib_parent->GetTypesSlot();
      }
      index = size / sizeof(INT64_VALUE);
    }

    // emit source dependencies
    while(!parents.empty()) {
      parent = parents.top();
      parents.pop();

      SymbolTable* table = parsed_bundle->GetSymbolTableManager()->GetSymbolTable(parent->GetName());
      // parent may be defined in another file
      if(!table) {
        Class* prgm_cls = SearchProgramClasses(parent->GetName());
        if(prgm_cls) {
          table = prgm_cls->GetSymbolTable();
        }
      }
      size += CalculateEntrySpace(table, index, declarations, parent, is_static);
      if(!is_static) {
        size += AddTypesSlot(parent, index, declarations, types_slot);
      }
    }

    // emit current class
    size += CalculateEntrySpace(current_table, index, declarations, current_class, is_static);
    if(!is_static) {
      size += AddTypesSlot(current_class, index, declarations, types_slot);
      current_types_slot = types_slot;
    }
  }
  // method
  else {
    // Locals only, in bytes. The and/or temporary takes local id 0, so the
    // declared locals start at id 1, but its word is not counted here: the
    // VM adds two words to every frame, the instance and the and/or slot
    // (StackMethod::NewMemory, GetStackFrame's FRAME_MEM_SIZE), and the
    // optimizer's inliner and LICM rely on the same convention. The old
    // 'size = 1' here was dead -- overwritten on the next line -- and in the
    // wrong unit besides. LOCAL_SIZE bounds this value, not the whole frame.
    if(current_method->HasAndOr()) {
      index = 1;
    }
    size = CalculateEntrySpace(current_table, index, declarations, current_class, false);
    // where the emitter's own locals start (NewHiddenLocal)
    next_local_id = index;
    hidden_local_count = 0;
    free_post_flags.clear();
    held_post_flags.clear();
    open_conditional_operands = 0;
    guarded_float_temp = -1;
    index_captures.clear();
    free_index_temps.clear();
    free_array_temps.clear();
    array_temp_types.clear();
    nil_temps.clear();
  }

  return size;
}

/****************************
 * Whether a call returns a type
 * parameter and its result is cast to a
 * scalar. A 'T' that a written type
 * argument or a function value makes an
 * enum is a number, though the method is
 * declared to return an object:
 * 'Free()<Color>->As(Int)->PrintLine()'
 * was refused when it was loaded.
 * (A scalar cast on a call to any other
 * method is the receiver's, which the
 * parser copies to the call:
 * 'e->As(Int)->ToString()'.)
 ****************************/
bool IntermediateEmitter::CastsToScalar(MethodCall* method_call)
{
  frontend::Type* cast_type = method_call->GetCastType();
  if(!cast_type || cast_type->GetType() == frontend::CLASS_TYPE) {
    return false;
  }

  frontend::Type* rtrn = method_call->GetMethod() ? method_call->GetMethod()->GetReturn() :
    (method_call->GetLibraryMethod() ? method_call->GetLibraryMethod()->GetReturn() : nullptr);
  return rtrn && !rtrn->GetMethodGeneric().empty();
}

/****************************
 * Whether a call's class cast
 * converts its result, emitted
 * after the call. A call on a
 * variable receiver
 * ('x->As(T)->M()', 'rows[i]->M()')
 * also carries the receiver's
 * 'As' cast, which the parser
 * copies to it; that one converts
 * the receiver and goes before.
 * Every cast on such a call used
 * to go before, so a result
 * conversion -- 'c : Compare :=
 * rows[i]->Get(n)', Get returning
 * an interface -- cast the Row
 * element instead: 'Invalid object
 * cast: Row to System.Compare'.
 ****************************/
bool IntermediateEmitter::CastsCallResult(MethodCall* method_call)
{
  Variable* variable = method_call->GetVariable();
  if(!variable) {
    return true;
  }
  if(method_call->GetCallType() != METHOD_CALL) {
    return false;
  }

  frontend::Type* receiver_cast = variable->GetCastType();
  return !(receiver_cast && receiver_cast->GetType() == frontend::CLASS_TYPE && method_call->GetCastType());
}

/****************************
 * Whether an expression's class
 * cast is of its own value: one
 * that is written, 'f()->As(C)',
 * or any if no call follows. The
 * unwritten conversion of
 * 'k : Kid := f()->M()' is of
 * what M() returns. Nor is a
 * conversion to the type the value
 * has, 'v : H := f(item)' for a
 * function that returns H, which
 * cannot fail: it would be made for
 * each element of a Map().
 ****************************/
bool IntermediateEmitter::IsOwnClassCast(Expression* expression)
{
  if(expression->IsToOwnType() && !expression->GetCastType()) {
    const bool to_interface = (expression->GetToClass() && expression->GetToClass()->IsInterface()) ||
      (expression->GetToLibraryClass() && expression->GetToLibraryClass()->IsInterface());
    if(expression->GetExpressionType() != COND_EXPR || to_interface) {
      return false;
    }
  }

  return !expression->GetMethodCall() || (expression->GetCastType() && expression->GetCastType()->GetType() == frontend::CLASS_TYPE);
}

void IntermediateEmitter::EmitClassCast(Expression* expression, bool whole_expression)
{
  // ensure scalar cast (one element of an array a call returned, 'Items()[0]->As(C)', is one)
  if(expression->GetExpressionType() == METHOD_CALL_EXPR && !static_cast<MethodCall*>(expression)->GetCallIndices()) {
    if(static_cast<MethodCall*>(expression)->GetLibraryMethod()) {
      if(static_cast<MethodCall*>(expression)->GetLibraryMethod()->GetReturn()->GetDimension() > 0) {
        return;
      }
    }
    else if(static_cast<MethodCall*>(expression)->GetMethod()) {
      if(static_cast<MethodCall*>(expression)->GetMethod()->GetReturn()->GetDimension() > 0) {
        return;
      }
    }
  }
  else if(expression->GetExpressionType() == VAR_EXPR) {
    if(static_cast<Variable*>(expression)->GetEntry()->GetType()->GetDimension() > 0 &&
       !static_cast<Variable*>(expression)->GetIndices()) {
      return;
    }
  }

  // `Show(u->As(IntRef)->Get() + 1)`: the head's to-class is its OWN As(IntRef),
  // which the receiver already got before the chain ran. Applied again here it
  // checked the chain's result -- an Int read as an object (a crash), a String
  // rejected as "Invalid object cast". A conversion of the result to a
  // parameter's type names a different class and is still emitted.
  if(whole_expression && expression->GetMethodCall() && expression->GetCastType() && expression->GetCastType()->GetType() == frontend::CLASS_TYPE) {
    const std::wstring& cast_name = expression->GetCastType()->GetName();
    if((expression->GetToClass() && expression->GetToClass()->GetName() == cast_name) ||
       (expression->GetToLibraryClass() && expression->GetToLibraryClass()->GetName() == cast_name)) {
      return;
    }
  }

  // checked where the value was made
  if(whole_expression && !expression->GetMethodCall() && IsOwnClassCast(expression) &&
     (expression->GetExpressionType() == COND_EXPR || expression->GetExpressionType() == STAT_ARY_EXPR ||
      (expression->GetExpressionType() == METHOD_CALL_EXPR && static_cast<MethodCall*>(expression)->IsFunctionalCall()))) {
    return;
  }

  // The cast written on the value, where a conversion follows it that does not show it would
  // pass: checked first, with the type the cast names (ContextAnalyzer::KeepWrittenTarget).
  if(expression->GetWrittenToClass() || expression->GetWrittenToLibraryClass()) {
    const std::wstring written_name = expression->GetWrittenToClass() ? expression->GetWrittenToClass()->GetName() : expression->GetWrittenToLibraryClass()->GetName();
    IntermediateInstruction* written_instr;
    if(is_lib) {
      written_instr = IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, LIB_OBJ_INST_CAST, written_name);
    }
    else {
      const long written_id = expression->GetWrittenToClass() ? (long)expression->GetWrittenToClass()->GetId() : (long)expression->GetWrittenToLibraryClass()->GetId();
      written_instr = IntermediateFactory::Instance()->MakeInstruction(current_statement, expression, cur_line_num, OBJ_INST_CAST, written_id);
    }
    Type* conversion_type = expression->GetToType();
    expression->SetToType(expression->GetWrittenToType());
    written_instr->SetOperand6(CastTypeTerm(expression, written_name));
    expression->SetToType(conversion_type);
    imm_block->AddInstruction(written_instr);
  }

  // class cast
  if(expression->GetToClass() && !(expression->GetExpressionType() == METHOD_CALL_EXPR &&
     static_cast<MethodCall*>(expression)->GetCallType() == NEW_ARRAY_CALL)) {
    IntermediateInstruction* cast_instr;
    if(is_lib) {
      cast_instr = IntermediateFactory::Instance()->MakeInstruction(current_statement, expression,cur_line_num, LIB_OBJ_INST_CAST, expression->GetToClass()->GetName());
    }
    else {
      cast_instr = IntermediateFactory::Instance()->MakeInstruction(current_statement, expression,cur_line_num, OBJ_INST_CAST, (long)expression->GetToClass()->GetId());
    }
    cast_instr->SetOperand6(CastTypeTerm(expression, expression->GetToClass()->GetName()));
    imm_block->AddInstruction(cast_instr);
  }
  // class library cast
  else if(expression->GetToLibraryClass() && !(expression->GetExpressionType() == METHOD_CALL_EXPR &&
          static_cast<MethodCall*>(expression)->GetCallType() == NEW_ARRAY_CALL)) {
    IntermediateInstruction* cast_instr;
    if(is_lib) {
      cast_instr = IntermediateFactory::Instance()->MakeInstruction(current_statement, expression,cur_line_num, LIB_OBJ_INST_CAST, expression->GetToLibraryClass()->GetName());
    }
    else {
      cast_instr = IntermediateFactory::Instance()->MakeInstruction(current_statement, expression,cur_line_num, OBJ_INST_CAST, (long)expression->GetToLibraryClass()->GetId());
    }
    cast_instr->SetOperand6(CastTypeTerm(expression, expression->GetToLibraryClass()->GetName()));
    imm_block->AddInstruction(cast_instr);
  }
}

frontend::Class* IntermediateEmitter::SearchProgramClasses(const std::wstring& klass_name)
{
  Class* klass = parsed_program->GetClass(klass_name);
  if(!klass) {
    klass = parsed_program->GetClass(parsed_bundle->GetName() + L"." + klass_name);
    if(!klass) {
      std::vector<std::wstring> uses = parsed_program->GetLibUses();
      for(size_t i = 0; !klass && i < uses.size(); ++i) {
        klass = parsed_program->GetClass(uses[i] + L"." + klass_name);
      }
    }
  }

  return klass;
}

frontend::Enum* IntermediateEmitter::SearchProgramEnums(const std::wstring& eenum_name)
{
  Enum* eenum = parsed_program->GetEnum(eenum_name);
  if(!eenum) {
    eenum = parsed_program->GetEnum(parsed_bundle->GetName() + L"." + eenum_name);
    if(!eenum) {
      std::vector<std::wstring> uses = parsed_program->GetLibUses();
      for(size_t i = 0; !eenum && i < uses.size(); ++i) {
        eenum = parsed_program->GetEnum(uses[i] + L"." + eenum_name);
      }
    }
  }

  return eenum;
}

/****************************
 * The instruction that loads or stores an element of an array of 'type'
 ****************************/
instructions::InstructionType IntermediateEmitter::ElementInstruction(frontend::Type* type, bool is_load)
{
  switch(type->GetType()) {
  case frontend::BYTE_TYPE:
  case frontend::BOOLEAN_TYPE:
    return is_load ? LOAD_BYTE_ARY_ELM : STOR_BYTE_ARY_ELM;

  case frontend::CHAR_TYPE:
    return is_load ? LOAD_CHAR_ARY_ELM : STOR_CHAR_ARY_ELM;

  case frontend::FLOAT_TYPE:
    return is_load ? LOAD_FLOAT_ARY_ELM : STOR_FLOAT_ARY_ELM;

  default:
    return is_load ? LOAD_INT_ARY_ELM : STOR_INT_ARY_ELM;
  }
}

void IntermediateEmitter::EmitOperatorVariable(Variable* variable, MemoryContext mem_context)
{
  // indices
  ExpressionList* indices = variable->GetIndices();

  // array variable
  if(indices) {
    int dimension = (int)indices->GetExpressions().size();
    // 'rows[i][j]': as EmitVariable reads it, each chained group beneath the
    // array it indexes. The element is in the last row; the rows are arrays.
    if(index_captures.find(variable) != index_captures.end()) {
      EmitCapturedElement(variable, mem_context, true);
      return;
    }
    const std::vector<ExpressionList*> chained = variable->GetChainedIndices();
    for(int k = (int)chained.size() - 1; k > -1; --k) {
      EmitIndices(chained[k]);
    }
    EmitIndices(indices);

    // load instance or class memory
    if(mem_context == INST) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable,cur_line_num, LOAD_INST_MEM));
      if(variable->GetLambdaSelf()) { imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_INT_VAR, variable->GetLambdaSelf()->GetId(), INST)); }
    }
    else if(mem_context == CLS) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable,cur_line_num, LOAD_CLS_MEM));
    }

    if(!chained.empty()) {
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_INT_VAR, variable->GetId(), mem_context));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, LOAD_INT_ARY_ELM, dimension, mem_context));
      const std::vector<frontend::Type*> chained_types = variable->GetChainedTypes();
      for(size_t k = 0; k < chained.size() && k < chained_types.size(); ++k) {
        imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable, cur_line_num, ElementInstruction(chained_types[k], true),
                                                                                   (long)chained[k]->GetExpressions().size(), LOCL));
      }
      return;
    }

    switch(variable->GetBaseType()->GetType()) {
    case frontend::BYTE_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable,cur_line_num, LOAD_INT_VAR, variable->GetId(), mem_context));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable,cur_line_num, LOAD_BYTE_ARY_ELM, dimension, mem_context));
      break;

    case frontend::CHAR_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable,cur_line_num, LOAD_INT_VAR, variable->GetId(), mem_context));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable,cur_line_num, LOAD_CHAR_ARY_ELM, dimension, mem_context));
      break;

    case frontend::INT_TYPE:
    // an element of an enum array: without the load, 'tones[1] += 1' added its operand to the subscript
    case frontend::CLASS_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable,cur_line_num, LOAD_INT_VAR, variable->GetId(), mem_context));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable,cur_line_num, LOAD_INT_ARY_ELM, dimension, mem_context));
      break;

    case frontend::FLOAT_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable,cur_line_num, LOAD_INT_VAR, variable->GetId(), mem_context));
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable,cur_line_num, LOAD_FLOAT_ARY_ELM, dimension, mem_context));
      break;

    default:
      break;
    }
  }
  else {
    switch(variable->GetBaseType()->GetType()) {
    case frontend::BOOLEAN_TYPE:
    case frontend::BYTE_TYPE:
    case frontend::CHAR_TYPE:
    case frontend::INT_TYPE:
    case frontend::CLASS_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable,cur_line_num, LOAD_INT_VAR, variable->GetId(), mem_context));
      break;

    case frontend::FLOAT_TYPE:
      imm_block->AddInstruction(IntermediateFactory::Instance()->MakeInstruction(current_statement, variable,cur_line_num, LOAD_FLOAT_VAR, variable->GetId(), mem_context));
      break;

    default:
      break;
    }
  }
}
