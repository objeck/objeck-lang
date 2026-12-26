/***************************************************************************
 * Language parse tree.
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

#include "tree.h"

using namespace frontend;

/****************************
 * Expression class
 ****************************/
void Expression::SetMethodCall(MethodCall* call)
{
  if(call) {
    method_call = call;
    call->SetPreviousExpression(this);
  }
}

/****************************
 * CharacterString class
 ****************************/
bool CharacterString::AddSegment(const std::wstring& orig)
{
  if(!is_processed) {
    std::wstring escaped_str;
    int skip = 2;
    bool is_unicode_str = false;
    bool is_num_str = false;

    wchar_t* check;
    for(size_t i = 0; i < orig.size(); ++i) {
      wchar_t c = orig[i];

      if(is_num_str) {
        // at most three octal digits: a digit after them is text
        const size_t start = i;
        size_t end = i;
        while(end < orig.size() && end - start < 3 && orig[end] >= L'0' && orig[end] <= L'7') {
          end++;
        }
        const std::wstring escaped_sub_str = orig.substr(start, end - start);
        const wchar_t value = (wchar_t)std::wcstol(escaped_sub_str.c_str(), &check, 8);
        if(escaped_sub_str.c_str() != check) {
          escaped_str += value;
          i += escaped_sub_str.size() - 1;
          is_num_str = false;
        }
        else {
          return false;
        }
      }
      else if(is_unicode_str) {
        // as many hex digits as the escape has (two for \x, four for \u) and no more: every
        // hex digit that followed was taken, so "\u000c1" was the one character U+00C1
        const size_t start = i + 1;
        const size_t width = CharacterString::EscapeDigits(c);
        const std::wstring escaped_sub_str = orig.substr(start, width);
        if(CharacterString::HasHexDigits(escaped_sub_str.c_str(), escaped_sub_str.size(), width)) {
          const wchar_t value = (wchar_t)std::wcstol(escaped_sub_str.c_str(), &check, 16);
          escaped_str += value;
          i += escaped_sub_str.size();
          is_unicode_str = false;
        }
        else {
          return false;
        }
      }
      else if(!is_lit && skip > 1 && c == L'\\' && i + 1 < orig.size()) {
        wchar_t cc = orig[i + 1];
        switch(cc) {
        case L'"':
          escaped_str += L'\"';
          skip = 0;
          break;

        case L'\\':
          escaped_str += L'\\';
          skip = 0;
          break;

        // '\$' is a dollar sign: it is how '{$' is written as text, since '{\$name}'
        // is not read as an interpolation. The scanner accepted the escape and this
        // switch did not know it, so the backslash stayed in the string.
        case L'$':
          escaped_str += L'$';
          skip = 0;
          break;

        case L'n':
          escaped_str += L'\n';
          skip = 0;
          break;

        case L'r':
          escaped_str += L'\r';
          skip = 0;
          break;

        case L't':
          escaped_str += L'\t';
          skip = 0;
          break;

        case L'a':
          escaped_str += L'\a';
          skip = 0;
          break;

        case L'b':
          escaped_str += L'\b';
          skip = 0;
          break;

        // ESC; MSVC has no '\e' literal, so spell it on every platform
        case L'e':
          escaped_str += L'\x1b';
          skip = 0;
          break;

        case L'f':
          escaped_str += L'\f';
          skip = 0;
          break;

        case L'0':
        case L'1':
        case L'2':
        case L'3':
        case L'4':
        case L'5':
        case L'6':
        case L'7':
        case L'8':
        case L'9':
          is_num_str = true;
          skip = 0;
          break;

        case L'x':
        case L'X':
        case L'u':
        case L'U':
          is_unicode_str = true;
          skip = 0;
          break;

        default:
          if(skip <= 1) {
            skip++;
          }
          break;
        }
      }

      if(skip > 1) {
        escaped_str += c;
      }
      else {
        skip++;
      }
    }

    // set string
    segments.push_back(new CharacterStringSegment(escaped_str));
  }

  return true;

}

/****************************
 * TreeFactory class
 ****************************/

thread_local TreeFactory* TreeFactory::instance = nullptr;

TreeFactory* TreeFactory::Instance()
{
  if(!instance) {
    // No program bound on this thread. Allocations land in a per-thread fallback
    // that nothing frees -- correct but leaky, so every path that builds a
    // program's AST should bind through ScopedProgramFactories instead.
    instance = new TreeFactory;
  }

  return instance;
}

/****************************
 * SymbolEntry class
 ****************************/
SymbolEntry* SymbolEntry::Copy()
{
  SymbolEntry* copy = TreeFactory::Instance()->MakeSymbolEntry(name, type, is_static, is_local, is_self);
  copy->SetReference(is_reference);
  return copy;
}

void SymbolEntry::SetId(int i)
{
  if(id < 0) {
    id = i;
    for(size_t j = 0; j < variables.size(); ++j) {
      variables[j]->SetId(i);
    }
  }
}

/****************************
 * Method class
 ****************************/

std::wstring Method::EncodeType(Type* type, Class* klass, ParsedProgram* program, Linker* linker)
{
  std::wstring name;
  if(type) {
    // type
    switch(type->GetType()) {
    case BOOLEAN_TYPE:
      name = L'l';
      break;

    case BYTE_TYPE:
      name = L'b';
      break;

    case INT_TYPE:
      name = L'i';
      break;

    case FLOAT_TYPE:
      name = L'f';
      break;

    case CHAR_TYPE:
      name = L'c';
      break;

    case NIL_TYPE:
      name = L'n';
      break;

    case VAR_TYPE:
      name = L'v';
      break;

    case CLASS_TYPE: {
      name = L"o.";
      const std::vector<std::wstring>& uses = program->GetLibUses();

      // a jagged array's row type (#1246): its base class by its full name
      if(IsRowTypeName(type->GetName())) {
        int levels = 0;
        std::wstring base = RowTypeBase(type->GetName(), levels);
        if(base != L"Bool" && base != L"Byte" && base != L"Char" && base != L"Int" && base != L"Float") {
          // as written, the class's own bundle's, then each use's (see below)
          Class* base_klass = program->GetClass(base);
          if(!base_klass && klass->GetName().find(L'.') != std::wstring::npos) {
            base_klass = program->GetClass(klass->GetBundleName() + L"." + base);
          }
          for(size_t k = 0; !base_klass && k < uses.size(); ++k) {
            base_klass = program->GetClass(uses[k] + L"." + base);
          }
          if(base_klass) {
            base = base_klass->GetName();
          }
          else if(linker) {
            LibraryClass* base_lib_klass = linker->SearchClassLibraries(base, uses);
            if(base_lib_klass) {
              base = base_lib_klass->GetName();
            }
          }
        }
        name += RowTypeName(base, levels);
        for(int k = 0; k < type->GetDimension(); ++k) {
          name += L'*';
        }
        return name;
      }

      // program class check: as written, then in the class's own bundle, then
      // through each use. The own bundle came after every use, so a parameter
      // of a type the bundle declares was encoded as a used bundle's class of
      // the same name, unlike its declaration (the analyzer's search order).
      // (a type parameter of the method: the bound it is encoded as, see SetEncodedBound)
      std::wstring type_klass_name = type->GetName();
      if(!type->GetMethodGeneric().empty() && !encoded_bounds.empty()) {
        std::map<std::wstring, size_t>::const_iterator encoded = encoded_bounds.find(type->GetMethodGeneric());
        std::map<std::wstring, std::vector<std::wstring> >::const_iterator bounds = generic_bounds.find(type->GetMethodGeneric());
        if(encoded != encoded_bounds.end() && bounds != generic_bounds.end() && encoded->second < bounds->second.size()) {
          type_klass_name = bounds->second[encoded->second];
        }
      }
      const std::wstring own_bundle = klass->GetName().find(L'.') == std::wstring::npos ? L"" : klass->GetBundleName();
      Class* prgm_klass = program->GetClass(type_klass_name);
      if(!prgm_klass && !own_bundle.empty()) {
        prgm_klass = program->GetClass(own_bundle + L"." + type_klass_name);
      }

      if(prgm_klass) {
        name += prgm_klass->GetName();
      }
      else {
        // full path resolution
        for(size_t i = 0; !prgm_klass && i < uses.size(); ++i) {
          prgm_klass = program->GetClass(uses[i] + L"." + type_klass_name);
        }

        // program enum check
        if(prgm_klass) {
          name += prgm_klass->GetName();
        }
        else {
          // as written, the class's own enum, the own bundle's, then each use's
          Enum* prgm_enum = program->GetEnum(type_klass_name);
          if(!prgm_enum) {
            prgm_enum = program->GetEnum(klass->GetName() + L"#" + type_klass_name);
          }
          if(!prgm_enum && !own_bundle.empty()) {
            prgm_enum = program->GetEnum(own_bundle + L"." + type_klass_name);
          }
          for(size_t i = 0; !prgm_enum && i < uses.size(); ++i) {
            prgm_enum = program->GetEnum(uses[i] + L"." + type_klass_name);
          }

          if(prgm_enum) {
            name += prgm_enum->GetName();
          }
          else {
            const std::wstring type_klass_name_ext = klass->GetName() + L"#" + type_klass_name;
            prgm_enum = program->GetEnum(type_klass_name_ext);
            if(prgm_enum) {
              name += type_klass_name_ext;
            }
          }
        }
      }

      // search libraries
      if(name == L"o.") {
        prgm_klass = klass->GetGenericClass(type_klass_name);
        if(prgm_klass) {
          name += prgm_klass->GetName();
        }
      }

      // search libraries
      if(name == L"o.") {
        LibraryClass* lib_klass = linker->SearchClassLibraries(type_klass_name, uses);
        if(lib_klass) {
          name += lib_klass->GetName();
        }
        else {
          LibraryEnum* lib_enum = linker->SearchEnumLibraries(type_klass_name, uses);
          if(lib_enum) {
            name += lib_enum->GetName();
          }
          else {
            const std::wstring type_klass_name_ext = klass->GetName() + L"#" + type_klass_name;
            lib_enum = linker->SearchEnumLibraries(type_klass_name_ext, uses);
            if(lib_enum) {
              name += type_klass_name_ext;
            }
          }
        }
      }
#ifdef _DEBUG
//      assert(name != L"o.");
#endif
    }
      break;

    case FUNC_TYPE:  {
      name = L"m.";
      if(type->GetName().size() == 0) {
        std::vector<Type*> func_params = type->GetFunctionParameters();
        name += EncodeFunctionType(func_params, type->GetFunctionReturn(), klass, program, linker);
      }
      else {
        name += type->GetName();
      }
    }
      break;

    case ALIAS_TYPE:
      break;
    }

    // generics
    if(type->HasGenerics()) {
      name += EncodeGenerics(type, klass, program, linker);
    }

    // dimension
    for(int i = 0; i < type->GetDimension(); ++i) {
      name += L'*';
    }
  }

  return name;
}

std::wstring Method::EncodeGenerics(Type* type, Class* klass, ParsedProgram* program, Linker* linker)
{
  std::wstring name = L"<";

  const std::vector<Type*> generic_types = type->GetGenerics();
  for(size_t i = 0; i < generic_types.size(); ++i) {
    Type* generic_type = generic_types[i];

    // A type argument is written by its full name, as the class it is an
    // argument of is. It was written as the source spelled it, 'Vector<ToolCall>',
    // and nothing in a library says which bundles its source used, so a caller
    // resolved the short name through its OWN uses: with another library's
    // 'ToolCall' in reach it typed the elements as that class, and the program
    // failed the loader's check or called the wrong class's method. A class
    // type parameter encodes as itself, and a name nothing resolves is kept.
    std::wstring generic_name = generic_type->GetName();
    if(klass && program && generic_type->GetType() == CLASS_TYPE && !generic_name.empty()) {
      Type* bare_type = TypeFactory::Instance()->MakeType(CLASS_TYPE, generic_name);
      const std::wstring encoded = EncodeType(bare_type, klass, program, linker);
      if(encoded.size() > 2) {
        generic_name = encoded.substr(2);
      }
    }

    // add type and sub-types
    name += generic_name;
    if(generic_type->HasGenerics()) {
      name += EncodeGenerics(generic_type, klass, program, linker);
    }

    // add more types
    if(i + 1 < generic_types.size()) {
      name += L'|';
    }
  }
  name += L'>';

  return name;
}

std::wstring Method::EncodeFunctionType(std::vector<Type*> &func_params, Type* func_rtrn, Class* klass, ParsedProgram* program, Linker* linker)
{
  std::wstring encoded_name = L"(";
  for(size_t i = 0; i < func_params.size(); ++i) {
    // encode params, each with its dimension (EncodeType writes it). It was
    // written here a second time, so a library's '(Dog[]) ~ Dog' was read back
    // as '(Dog[][]) ~ Dog': the lambda that fits was refused, and one over a
    // Dog[,] was taken and failed when it ran.
    encoded_name += EncodeType(func_params[i], klass, program, linker);
    encoded_name += L',';
  }

  // encode return
  encoded_name += L")~";
  encoded_name += EncodeType(func_rtrn, klass, program, linker);

  return encoded_name;
}

std::wstring Method::EncodeType(Type* type) {
  std::wstring name;
  if(type) {
    // type
    switch(type->GetType()) {
    case BOOLEAN_TYPE:
      name = L'l';
      break;

    case BYTE_TYPE:
      name = L'b';
      break;

    case INT_TYPE:
      name = L'i';
      break;

    case FLOAT_TYPE:
      name = L'f';
      break;

    case CHAR_TYPE:
      name = L'c';
      break;

    case NIL_TYPE:
      name = L'n';
      break;

    case VAR_TYPE:
      name = L'v';
      break;

    case CLASS_TYPE:
      name = L"o.";
      name += type->GetName();
      break;

    case FUNC_TYPE:
      name = L'm';
      break;

    case ALIAS_TYPE:
      break;
    }

    // generics
    if(type->HasGenerics()) {
      name += EncodeGenerics(type, nullptr, nullptr, nullptr);
    }

    // dimension
    for(int i = 0; i < type->GetDimension(); ++i) {
      name += L'*';
    }
  }

  return name;
}

std::wstring Method::EncodeUserType(Type* type) {
  std::wstring name;
  if(type) {
    // type
    switch(type->GetType()) {
    case BOOLEAN_TYPE:
      name = L"Bool";
      break;

    case BYTE_TYPE:
      name = L"Byte";
      break;

    case INT_TYPE:
      name = L"Int";
      break;

    case FLOAT_TYPE:
      name = L"Float";
      break;

    case CHAR_TYPE:
      name = L"Char";
      break;

    case NIL_TYPE:
      name = L"Nil";
      break;

    case VAR_TYPE:
      name = L"Var";
      break;

    case CLASS_TYPE:
      name = ReplaceSubstring(type->GetName(), L"#", L"->");
      if(type->HasGenerics()) {
        const std::vector<frontend::Type*> generic_types = type->GetGenerics();
        name += L'<';
        for(size_t i = 0; i < generic_types.size(); ++i) {
          frontend::Type* generic_type = generic_types[i];
          name += generic_type->GetName();
          if(i + 1 < generic_types.size()) {
            name += L',';
          }
        }
        name += L'>';
      }
      break;

    case FUNC_TYPE: {
      name = L'(';
      std::vector<Type*> func_params = type->GetFunctionParameters();
      for(size_t i = 0; i < func_params.size(); ++i) {
        name += EncodeUserType(func_params[i]);
        if(i + 1 < func_params.size()) {
          name += L", ";
        }
      }
      name += L") ~ ";
      name += EncodeUserType(type->GetFunctionReturn());
    }
      break;

    case ALIAS_TYPE:
      break;
    }

    // dimension
    for(int i = 0; i < type->GetDimension(); ++i) {
      name += L"[]";
    }
  }

  return name;
}

void Method::EncodeUserName() {
  bool is_new_private = false;
  if(is_static) {
    user_name = L"function : ";
  }
  else {
    switch(method_type) {
    case NEW_PUBLIC_METHOD:
      break;

    case NEW_PRIVATE_METHOD:
      is_new_private = true;
      break;

    case PUBLIC_METHOD:
      user_name = L"method : public : ";
      break;

    case PRIVATE_METHOD:
      user_name = L"method : private : ";
      break;
    }
  }

  if(is_native) {
    user_name += L"native : ";
  }

  // name
  user_name += ReplaceSubstring(name, L":", L"->");

  // private new
  if(is_new_private) {
    user_name += L" : private ";
  }

  // params
  user_name += L'(';

  std::vector<Declaration*> declaration_list = declarations->GetDeclarations();
  for (size_t i = 0; i < declaration_list.size(); ++i) {
    SymbolEntry* entry = declaration_list[i]->GetEntry();
    if(entry) {
      user_name += EncodeUserType(entry->GetType());
      if(i + 1 < declaration_list.size()) {
        user_name += L", ";
      }
    }
  }
  user_name += L") ~ ";

  user_name += EncodeUserType(return_type);
}

void Method::SetId()
{
  if(klass) {
    id = klass->NextMethodId();
  }
}

/****************************
 * StaticArray class
 ****************************/
void StaticArray::Validate(StaticArray* array) {
  std::vector<Expression*> static_array = array->GetElements()->GetExpressions();
  for(size_t i = 0; i < static_array.size(); ++i) {
    if(static_array[i]) {
      if(static_array[i]->GetExpressionType() == STAT_ARY_EXPR) {
        // the dimension count is the shape's, set by ComputeShape
        Validate(static_cast<StaticArray*>(static_array[i]));
      }
      else {
        // an element that is not a literal makes the array one built at run time (#1245)
        switch(static_array[i]->GetExpressionType()) {
        case CHAR_LIT_EXPR:
        case INT_LIT_EXPR:
        case FLOAT_LIT_EXPR:
        case BOOLEAN_LIT_EXPR:
        case CHAR_STR_EXPR:
          break;

        default:
          is_dynamic = true;
          array->is_dynamic = true;
          break;
        }

        // check lengths
        if(cur_width == -1) {
          cur_width = (int)static_array.size();
        }
        if(cur_width != (int)static_array.size()) {
          matching_lengths = false;
        }
        // check types
        if(cur_type == VAR_EXPR) {
          cur_type = static_array[i]->GetExpressionType();
        }
        else if(cur_type != static_array[i]->GetExpressionType()) {
          matching_types = false;
        }
      }
    }
  }
}

// The extent of each dimension, following the first element down, then a check that
// every sub-array at each depth has that extent and the same kind of elements. This
// replaces counting a dimension each time a first element was a sub-array, which
// counted one per row below the top: a 3-D literal of two planes was "4-D".
void StaticArray::ComputeShape() {
  shape.clear();
  StaticArray* level = this;
  while(level) {
    std::vector<Expression*> items = level->GetElements()->GetExpressions();
    shape.push_back((int)items.size());
    if(!items.empty() && items[0] && items[0]->GetExpressionType() == STAT_ARY_EXPR) {
      level = static_cast<StaticArray*>(items[0]);
    }
    else {
      level = nullptr;
    }
  }

  dim = (int)shape.size();
  if(!IsRectangular(this, 0)) {
    matching_lengths = false;
  }
}

bool StaticArray::IsRectangular(StaticArray* array, size_t depth) {
  std::vector<Expression*> items = array->GetElements()->GetExpressions();
  if(depth >= shape.size() || (int)items.size() != shape[depth]) {
    return false;
  }

  const bool nested = depth + 1 < shape.size();
  for(size_t i = 0; i < items.size(); ++i) {
    const bool is_array = items[i] && items[i]->GetExpressionType() == STAT_ARY_EXPR;
    if(is_array != nested) {
      return false;
    }
    if(nested && !IsRectangular(static_cast<StaticArray*>(items[i]), depth + 1)) {
      return false;
    }
  }

  return true;
}

// the element at one index per dimension, outermost first
Expression* StaticArray::ElementAt(const std::vector<int>& index) {
  StaticArray* level = this;
  for(size_t d = 0; d < index.size(); ++d) {
    Expression* item = level->GetElements()->GetExpressions()[index[d]];
    if(d + 1 == index.size()) {
      return item;
    }
    level = static_cast<StaticArray*>(item);
  }

  return nullptr;
}

// The elements in the order the VM stores a multi-dimensional array: the first
// index varies fastest, so a[i, j] of an n x m array is at i + j * n. Only 2-D
// literals used to be reordered (by hand, as rows and columns); a 3-D one was refused.
ExpressionList* StaticArray::GetAllElements() {
  if(!all_elements) {
    all_elements = TreeFactory::Instance()->MakeExpressionList();

    int total = 1;
    for(size_t d = 0; d < shape.size(); ++d) {
      total *= shape[d];
    }

    std::vector<int> index(shape.size(), 0);
    for(int k = 0; k < total; ++k) {
      int rest = k;
      for(size_t d = 0; d < shape.size(); ++d) {
        index[d] = rest % shape[d];
        rest /= shape[d];
      }
      all_elements->AddExpression(ElementAt(index));
    }
  }

  return all_elements;
}

// The extents innermost first, the order the emitter pushes them in reverse so the
// array instruction pops them outermost first
std::vector<int> StaticArray::GetSizes() {
  if(!sizes.size()) {
    for(int d = (int)shape.size() - 1; d > -1; --d) {
      sizes.push_back(shape[d]);
    }
  }

  return sizes;
}

/****************************
 * Variable class
 ****************************/
Variable* Variable::Copy() {
  Variable* v = TreeFactory::Instance()->MakeVariable(file_name, line_num, line_pos, name);

  v->entry = entry;
  v->pre_operation = pre_operation;
  v->checked_pre_operation = checked_pre_operation;
  v->post_operation = post_operation;
  v->checked_post_operation = checked_post_operation;
  v->concrete_types = concrete_types;
  v->is_alt = is_alt;
  v->is_special = is_special;
  v->is_compiler_written = is_compiler_written;

  return v;
}

/****************************
 * Declaration class
 ****************************/
Declaration* Declaration::Copy() {
  if(assignment) {
    return TreeFactory::Instance()->MakeDeclaration(file_name, line_num, line_pos, GetEndLineNumber(), GetEndLinePosition(), entry->Copy(), child, assignment);
  }

  return TreeFactory::Instance()->MakeDeclaration(file_name, line_num, line_pos, GetEndLineNumber(), GetEndLinePosition(), entry->Copy(), child);
}

/****************************
 * MethodCall class
 ****************************/
MethodCall::MethodCall(const std::wstring& file_name, const int line_num, const int line_pos, const int end_line_num, const int end_line_pos,
                       MethodCallType t, const std::wstring& v, ExpressionList* e) : Statement(file_name, line_num, line_pos, end_line_num, end_line_pos), Expression(file_name, line_num, line_pos)
{
  mid_line_num = mid_line_pos = -1;
  variable_name = v;
  call_type = t;
  method_name = L"New";
  expressions = e;
  entry = dyn_func_entry = nullptr;
  method = nullptr;
  // the other four MethodCall constructors null this; omitting it here left an
  // indeterminate pointer that IntermediateEmitter tests with if(func_ref_unwrap)
  // and then emits through, so non-null garbage meant emitting a bogus call
  func_ref_unwrap = nullptr;
  array_type = nullptr;
  variable = nullptr;
  enum_item = nullptr;
  method = nullptr;
  lib_method = nullptr;
  lib_enum_item = nullptr;
  original_klass = nullptr;
  original_lib_klass = nullptr;
  is_enum_call = is_func_def = is_dyn_func_call = false;
  func_rtrn = nullptr;
  is_rouge_return = instructions::INT_TYPE; // constructor
  anonymous_klass = nullptr;
  is_try_intrinsic = is_otherwise_intrinsic = false;

  if(variable_name == BOOL_CLASS_ID) {
    array_type = TypeFactory::Instance()->MakeType(BOOLEAN_TYPE);
  }
  else if(variable_name == BYTE_CLASS_ID) {
    array_type = TypeFactory::Instance()->MakeType(BYTE_TYPE);
  }
  else if(variable_name == INT_CLASS_ID) {
    array_type = TypeFactory::Instance()->MakeType(INT_TYPE);
  }
  else if(variable_name == FLOAT_CLASS_ID) {
    array_type = TypeFactory::Instance()->MakeType(FLOAT_TYPE);
  }
  else if(variable_name == CHAR_CLASS_ID) {
    array_type = TypeFactory::Instance()->MakeType(CHAR_TYPE);
  }
  else if(variable_name == NIL_CLASS_ID) {
    array_type = TypeFactory::Instance()->MakeType(NIL_TYPE);
  }
  else if(variable_name == VAR_CLASS_ID) {
    array_type = TypeFactory::Instance()->MakeType(VAR_TYPE);
  }
  else {
    array_type = TypeFactory::Instance()->MakeType(CLASS_TYPE, variable_name);
  }
  array_type->SetDimension((int)expressions->GetExpressions().size());
  SetEvalType(array_type, false);
}

/****************************
 * ScopeTable class
 ****************************/
std::vector<SymbolEntry*> ScopeTable::GetEntries()
{
  std::vector<SymbolEntry*> entries_list;
  std::map<const std::wstring, SymbolEntry*>::iterator iter;
  for(iter = entries.begin(); iter != entries.end(); ++iter) {
    SymbolEntry* entry = iter->second;
    entries_list.push_back(entry);
  }

  return entries_list;
}

SymbolEntry* ScopeTable::GetEntry(const std::wstring& name)
{
  std::map<const std::wstring, SymbolEntry*>::iterator result = entries.find(name);
  if(result != entries.end()) {
    return result->second;
  }

  return nullptr;
}

/****************************
 * SymbolTable class
 ****************************/
SymbolEntry* SymbolTable::GetEntry(const std::wstring& name)
{
  ScopeTable* tmp = iter_ptr;
  while(tmp) {
    SymbolEntry* entry = tmp->GetEntry(name);
    if(entry) {
      return entry;
    }
    tmp = tmp->GetParent();
  }

  return nullptr;
}

bool SymbolTable::AddEntry(SymbolEntry* e, bool is_var)
{
  // see of we have this entry
  ScopeTable* tmp;
  if(is_var) {
    tmp = iter_ptr;
  }
  else {
    tmp = parse_ptr;
  }

  if(!tmp) {
    return false;
  }

  // A name is declared once in a block; a block may declare a name that an
  // enclosing block already has, and its own variable then hides the outer one
  // until the block ends. The parser used to refuse that for every name it
  // knew of, but a type-inferred local ('n := 3') is declared only in
  // analysis, so 'n : String' in an inner block was accepted after an inferred
  // outer 'n' and refused after a typed one. A variable that analysis adds
  // (is_var) is one no enclosing scope resolved, so every scope is still checked.
  if(!is_var) {
    if(tmp->GetEntry(e->GetName())) {
      return false;
    }
  }
  else {
    while(tmp) {
      SymbolEntry* entry = tmp->GetEntry(e->GetName());
      if(entry) {
        return false;
      }
      tmp = tmp->GetParent();
    }
  }

  // add new entry
  if(is_var) {
    iter_ptr->AddEntry(e);
  }
  else {
    parse_ptr->AddEntry(e);
  }
  entries.push_back(e);
  return true;
}

/****************************
 * class Class
 ****************************/
void Class::AssociateMethods()
{
  for(size_t i = 0; i < method_list.size(); ++i) {
    AssociateMethod(method_list[i]);
  }
}

void Class::AssociateMethod(Method* method)
{
  methods.insert(std::pair<std::wstring, Method*>(method->GetEncodedName(), method));

  // add to unqualified names to list
  const std::wstring& encoded_name = method->GetEncodedName();
  const size_t start = encoded_name.find(':');
  if(start != std::wstring::npos) {
    const size_t end = encoded_name.find(':', start + 1);
    if(end != std::wstring::npos) {
      const std::wstring& unqualified_name = encoded_name.substr(start + 1, end - start - 1);
      unqualified_methods.insert(std::pair<std::wstring, Method*>(unqualified_name, method));
    }
  }
}

bool Class::HasDefaultNew()
{
  const std::wstring default_new_str = name + L":New:";
  for(size_t i = 0; i < method_list.size(); ++i) {
    if(method_list[i]->GetParsedName() == default_new_str) {
      return true;
    }
  }

  return false;
}

/****************************
 * class Lambda
 ****************************/
std::wstring Alias::EncodeType(Type* type, ParsedProgram* program, Linker* linker)
{
  std::wstring name;
  if(type) {
    // type
    switch(type->GetType()) {
    case BOOLEAN_TYPE:
      name = L'l';
      break;

    case BYTE_TYPE:
      name = L'b';
      break;

    case INT_TYPE:
      name = L'i';
      break;

    case FLOAT_TYPE:
      name = L'f';
      break;

    case CHAR_TYPE:
      name = L'c';
      break;

    case NIL_TYPE:
      name = L'n';
      break;

    case VAR_TYPE:
      name = L'v';
      break;

    case CLASS_TYPE: {
      name = L"o.";
      const std::vector<std::wstring>& uses = program->GetLibUses();

      // program class check
      const std::wstring type_klass_name = type->GetName();
      Class* prgm_klass = program->GetClass(type_klass_name);
      if(prgm_klass) {
        name += prgm_klass->GetName();
      }
      else {
        // full path resolution
        for(size_t i = 0; !prgm_klass && i < uses.size(); ++i) {
          prgm_klass = program->GetClass(uses[i] + L"." + type_klass_name);
        }

        // program enum check
        if(prgm_klass) {
          name += prgm_klass->GetName();
        }
        else {
          // full path resolution
          Enum* prgm_enum = program->GetEnum(type_klass_name);
          for(size_t i = 0; !prgm_enum && i < uses.size(); ++i) {
            prgm_enum = program->GetEnum(uses[i] + L"." + type_klass_name);
          }

          if(prgm_enum) {
            name += prgm_enum->GetName();
          }
        }
      }

      // search libraries
      if(name == L"o.") {
        LibraryClass* lib_klass = linker->SearchClassLibraries(type_klass_name, uses);
        if(lib_klass) {
          name += lib_klass->GetName();
        }
        else {
          LibraryEnum* lib_enum = linker->SearchEnumLibraries(type_klass_name, uses);
          if(lib_enum) {
            name += lib_enum->GetName();
          }
        }
      }
    }
      break;

    case FUNC_TYPE: {
      name = L"m.";
      if(type->GetName().size() == 0) {
        name += EncodeFunctionType(type->GetFunctionParameters(), type->GetFunctionReturn(), program, linker);
      }
      else {
        name += type->GetName();
      }
    }
      break;

    case ALIAS_TYPE:
      break;
    }

    // generics: '<A|B<C>>', as a method's signature writes them and as the
    // library reader parses them. They were written 'Vector|A', which no reader
    // takes apart, so an alias with a type argument could not be used from its
    // library: "Undefined class or enum: 'Collection.Vector|A'".
    if(type->HasGenerics()) {
      const std::vector<Type*> generic_types = type->GetGenerics();
      name += L'<';
      for(size_t i = 0; i < generic_types.size(); ++i) {
        Type* generic_type = generic_types[i];
        // by its full name, with its own arguments; a name nothing resolves is kept
        std::wstring generic_name = generic_type->GetName();
        if(generic_type->GetType() == CLASS_TYPE && !generic_name.empty()) {
          const std::wstring encoded = EncodeType(generic_type, program, linker);
          if(encoded.size() > 2 && encoded[2] != L'<') {
            generic_name = encoded.substr(2);
          }
        }
        name += generic_name;
        if(i + 1 < generic_types.size()) {
          name += L'|';
        }
      }
      name += L'>';
    }

    // dimension
    for(int i = 0; i < type->GetDimension(); ++i) {
      name += L'*';
    }
  }

  return name;
}

std::wstring Alias::EncodeFunctionType(std::vector<Type*> func_params, Type* func_rtrn, ParsedProgram* program, Linker* linker)
{
  std::wstring encoded_name = L"(";
  for(size_t i = 0; i < func_params.size(); ++i) {
    // encode params, each with its dimension (see Method::EncodeFunctionType)
    encoded_name += EncodeType(func_params[i], program, linker);
    encoded_name += L',';
  }

  // encode return
  encoded_name += L")~";
  encoded_name += EncodeType(func_rtrn, program, linker);

  return encoded_name;
}

/****************************
 * class Lambda
 ****************************/
const std::vector<std::wstring>& ParsedProgram::GetLibUses() {
  // Sort into tiers:
  // 1. System bundles
  // 2. User bundles
  // 3. Library bundles
  if(tiered_use_names.empty()) {
    std::vector<std::wstring> top_level;
    std::vector<std::wstring> mid_level;
    std::vector<std::wstring> bottom_level;

    for(size_t i = 0; i < lib_use_names.size(); ++i) {
      const std::wstring use_name = lib_use_names[i];
      if(use_name.rfind(L"System", 0) == 0) {
        top_level.push_back(use_name);
      }
      // each use once: it went into a tier once per program bundle compared
      // with it (the library tier once per bundle it did not start with)
      else {
        bool is_program = false;
        for(size_t j = 0; !is_program && j < bundle_names.size(); ++j) {
          is_program = use_name.rfind(bundle_names[j], 0) == 0;
        }

        if(is_program) {
          mid_level.push_back(use_name);
        }
        else {
          bottom_level.push_back(use_name);
        }
      }
    }

    tiered_use_names.insert(tiered_use_names.end(), top_level.begin(), top_level.end());
    tiered_use_names.insert(tiered_use_names.end(), mid_level.begin(), mid_level.end());
    tiered_use_names.insert(tiered_use_names.end(), bottom_level.begin(), bottom_level.end());
  }

  return tiered_use_names;
}


#ifdef _DIAG_LIB
bool ParsedProgram::FindMethodOrClass(const std::wstring uri, const int line_num, Class*& found_klass, Method*& found_method, SymbolTable*& table)
{
  found_klass = nullptr; found_method = nullptr; table = nullptr;

  // bundles
  for(size_t i = 0; i < bundles.size(); ++i) {
    ParsedBundle* bundle = bundles[i];

    // classes
    std::vector<Class*> klasses = bundle->GetClasses();
    for(size_t j = 0; j < klasses.size(); ++j) {
      Class* klass = klasses[j];
      if(klass->GetFileName() == uri) {
        // methods
        std::vector<Method*> methods = klass->GetMethods();
        for(size_t k = 0; k < methods.size(); ++k) {
          Method* method = methods[k];
          // Both ends convert from the parser's 1-based lines to the 0-based
          // lines the editor sends. Converting only the start let every method
          // overrun onto the next declaration, because SetEndLineNumber records
          // the line of the token *after* the closing brace -- so a request
          // positioned on the second method of a class resolved to the first.
          const int start_line = method->GetLineNumber() - 1;
          const int end_line = method->GetEndLineNumber() - 1;

          if(start_line <= line_num && end_line > line_num) {
            table = bundle->GetSymbolTableManager()->GetSymbolTable(method->GetParsedName());
            found_method = method;
            return true;
          }
        }

        const int start_line = klass->GetLineNumber() - 1;
        const int end_line = klass->GetEndLineNumber();

        if(start_line <= line_num && end_line > line_num) {
          table = bundle->GetSymbolTableManager()->GetSymbolTable(klass->GetName());
          found_klass = klass;
          return true;
        }
      }
    }
  }

  return false;
}
#endif
