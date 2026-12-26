/***************************************************************************
 * Defines internal language types.
 *
 * Copyright (c) 2025, Randy Hollines
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, hare permitted provided that the following conditions are met:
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

#include "types.h"

#if defined(_WIN64)
// declared here: the names <windows.h> defines clash with the compiler's
extern "C" __declspec(dllimport) void __stdcall GetCurrentThreadStackLimits(unsigned long long* low, unsigned long long* high);
#elif defined(__APPLE__) || defined(__GLIBC__)
#include <pthread.h>
#endif

using namespace frontend;

const wchar_t* const STACK_IS_LOW_MESSAGE =
  L"Nesting is too deep: this expression has more operators, calls or parentheses inside each other than the compiler can hold"
  L"\n\tSplit it into several statements or temporary variables";

/****************************
 * The lowest address of this
 * thread's stack, or 0 where
 * it cannot be asked for
 ****************************/
static size_t StackLowAddress()
{
#if defined(_WIN64)
  unsigned long long low = 0;
  unsigned long long high = 0;
  GetCurrentThreadStackLimits(&low, &high);
  return static_cast<size_t>(low);
#elif defined(__APPLE__)
  const size_t high = reinterpret_cast<size_t>(pthread_get_stackaddr_np(pthread_self()));
  const size_t size = pthread_get_stacksize_np(pthread_self());
  return high > size ? high - size : 0;
#elif defined(__GLIBC__)
  pthread_attr_t attrs;
  if(pthread_getattr_np(pthread_self(), &attrs)) {
    return 0;
  }
  void* low = nullptr;
  size_t size = 0;
  const bool is_known = !pthread_attr_getstack(&attrs, &low, &size);
  pthread_attr_destroy(&attrs);
  return is_known ? reinterpret_cast<size_t>(low) : 0;
#else
  return 0;
#endif
}

bool StackIsLow()
{
  // the largest leaf (a cast's messages) takes 10 KB, and the guard pages are part of what is counted
  static const size_t STACK_RESERVED = 128 * 1024;
  static thread_local const size_t low = StackLowAddress();

  const char marker = 0;
  return low && reinterpret_cast<size_t>(&marker) < low + STACK_RESERVED;
}

/****************************
 * TypeFactory class
 ****************************/

thread_local TypeFactory* TypeFactory::instance = nullptr;

TypeFactory* TypeFactory::Instance()
{
  if(!instance) {
    // Per-thread fallback for allocations outside any program; see tree.cpp.
    instance = new TypeFactory;
  }

  return instance;
}

/****************************
 * Basic data type classes.
 ****************************/
Type* Type::CharStringType()
{
  return TypeFactory::Instance()->MakeType(CLASS_TYPE, L"System.String");
}

/********************************
 * Routines for parsing library
 * encode strings
 ********************************/
std::vector<frontend::Type*> TypeParser::ParseParameters(const std::wstring& param_str)
{
  std::vector<frontend::Type*> types;

  size_t index = 0;
  while(index < param_str.size()) {
    frontend::Type* type = nullptr;
    int dimension = 0;
    switch(param_str[index]) {
    case 'l':
      type = frontend::TypeFactory::Instance()->MakeType(frontend::BOOLEAN_TYPE);
      index++;
      break;

    case 'b':
      type = frontend::TypeFactory::Instance()->MakeType(frontend::BYTE_TYPE);
      index++;
      break;

    case 'i':
      type = frontend::TypeFactory::Instance()->MakeType(frontend::INT_TYPE);
      index++;
      break;

    case 'f':
      type = frontend::TypeFactory::Instance()->MakeType(frontend::FLOAT_TYPE);
      index++;
      break;

    case 'c':
      type = frontend::TypeFactory::Instance()->MakeType(frontend::CHAR_TYPE);
      index++;
      break;

    case 'n':
      type = frontend::TypeFactory::Instance()->MakeType(frontend::NIL_TYPE);
      index++;
      break;

    case 'm': {
      size_t start = index;

      ParseFuncStr(param_str, index);

      const std::wstring name = param_str.substr(start, index - start);
      type = frontend::TypeFactory::Instance()->MakeType(frontend::FUNC_TYPE, name);
      SetFuncType(type);
    }
      break;

    case 'o': {
      // "o." then the class name. A string that ends inside the tag ("o", or
      // "i,o") left index past the end, and the substr below threw
      // std::out_of_range, which nothing catches: the compiler aborted on a
      // library whose type string was cut short.
      index += 2;
      if(index > param_str.size()) {
        index = param_str.size();
      }
      const size_t start = index;
      while(index < param_str.size() && param_str[index] != L'*' && param_str[index] != L',' && param_str[index] != L'<') {
        index++;
      }
      size_t end = index;
      const std::wstring& cls_name = param_str.substr(start, end - start);
      type = frontend::TypeFactory::Instance()->MakeType(frontend::CLASS_TYPE, cls_name);
    }
      break;

    default:
      // no recognised tag -- type stays null; the index++ at the bottom of the
      // loop still advances, so a malformed string terminates rather than spins
      break;
    }

    // set generics. The switch has no tag for every possible character, so type
    // can be null here -- the 'if(type)' guard further down says as much, but
    // this dereference was left unguarded, and linker.cpp calls this on type
    // strings read out of .obl files. ParseGenerics is still called when type is
    // null so that index advances past the generic block exactly as before;
    // only the assignment is skipped.
    if(index < param_str.size() && param_str[index] == L'<') {
      const std::vector<frontend::Type*> generics = ParseGenerics(index, param_str);
      if(type) {
        type->SetGenerics(generics);
      }

      // ParseGenerics stops ON the closing '>' rather than past it, so this
      // consumes it -- exactly as ParseType does for a return type. Without it
      // the dimension scan below saw '>' instead of '*' and left the dimension
      // at 0, so a GENERIC ARRAY parameter came back out of a .obl as a plain
      // generic: Vector[]<IntRef> read as Vector<IntRef>, and no caller outside
      // the library could match the signature (#998).
      //
      // Only generic arrays were affected. A non-generic array has no '>' in
      // the way, and a generic array in RETURN position goes through ParseType,
      // which already had this line.
      if(index < param_str.size() && param_str[index] == L'>') {
        index++;
      }
    }

    // set dimension
    while(index < param_str.size() && param_str[index] == L'*') {
      dimension++;
      index++;
    }

    if(type) {
      type->SetDimension(dimension);
      types.push_back(type);
    }

#ifdef _DEBUG
    assert(index >= param_str.size() || param_str[index] == L',' || param_str[index] == L'>');
#endif
    index++;
  }

  return types;
}

std::vector<frontend::Type*> TypeParser::ParseGenerics(size_t &index, const std::wstring &generic_str)
{
  std::vector<frontend::Type*> generic_types;

  do {
    index++;
    size_t start = index;
    while(index < generic_str.size() && generic_str[index] != L'|' && generic_str[index] != L'<' && generic_str[index] != L'>') {
      index++;
    }
    size_t end = index;

    const std::wstring generic_name = generic_str.substr(start, end - start);
    Type* type = frontend::TypeFactory::Instance()->MakeType(frontend::CLASS_TYPE, generic_name);

    if(index < generic_str.size() && generic_str[index] == L'<') {
      type->SetGenerics(ParseGenerics(index, generic_str));
      // The nested list stops ON its own '>', as this one does for its caller.
      // Left there, it read as THIS list's end: 'Duo<Vector<String>|String>'
      // lost every argument after a nested one, and what followed the type was
      // parsed from inside it ("Undefined class or enum: 'lection.Vector'").
      if(index < generic_str.size() && generic_str[index] == L'>') {
        index++;
      }
    }
    generic_types.push_back(type);
  }
  while(index < generic_str.size() && generic_str[index] != L'>');

  return generic_types;
}

frontend::Type* TypeParser::ParseType(const std::wstring& type_name)
{
  frontend::Type* type = nullptr;

  size_t index = 0;
  switch(type_name[index]) {
  case L'l':
    type = frontend::TypeFactory::Instance()->MakeType(frontend::BOOLEAN_TYPE);
    index++;
    break;

  case L'b':
    type = frontend::TypeFactory::Instance()->MakeType(frontend::BYTE_TYPE);
    index++;
    break;

  case L'i':
    type = frontend::TypeFactory::Instance()->MakeType(frontend::INT_TYPE);
    index++;
    break;

  case L'f':
    type = frontend::TypeFactory::Instance()->MakeType(frontend::FLOAT_TYPE);
    index++;
    break;

  case L'c':
    type = frontend::TypeFactory::Instance()->MakeType(frontend::CHAR_TYPE);
    index++;
    break;

  case L'n':
    type = frontend::TypeFactory::Instance()->MakeType(frontend::NIL_TYPE);
    index++;
    break;

  case L'm': {
    const size_t start = index;

    int nested_count = 1;
    const std::wstring prefix = L"m.(";
    size_t found = type_name.find(prefix);
    while(found != std::wstring::npos) {
      nested_count++;
      found = type_name.find(prefix, found + prefix.size());
    }

    // index can reach size() here, when the string has fewer '~' than "m.("
    // (a function type cut short). The read was defined all the same --
    // operator[] at size() yields L'\0' on a const string -- but it is spelled
    // out so the bound does not rest on that.
    while(nested_count--) {
      while(index < type_name.size() && type_name[index] != L'~') {
        index++;
      }
      if(index < type_name.size() && type_name[index] == L'~') {
        index++;
      }
    }

    while(index < type_name.size() && type_name[index] != L',') {
      index++;
    }

    const std::wstring name = type_name.substr(start, index - start);
    type = frontend::TypeFactory::Instance()->MakeType(frontend::FUNC_TYPE, name);
    SetFuncType(type);
  }
    break;

  case L'o':
    // "o." then the class name; a lone "o" has no name to take (and substr(2)
    // on it threw std::out_of_range, see ParseParameters), so it is unparseable
    if(type_name.size() < 2) {
      break;
    }
    index = 2;
    while(index < type_name.size() && type_name[index] != L'*' && type_name[index] != L'<') {
      index++;
    }
    type = frontend::TypeFactory::Instance()->MakeType(frontend::CLASS_TYPE, type_name.substr(2, index - 2));
    break;

  default:
    // no recognised tag -- leaves type null, handled by the guard below
    break;
  }

  // The switch had no default, so a type string starting with anything other
  // than l/b/i/f/c/n/m/o left type null and fell straight into the two
  // dereferences below. An EMPTY string reaches here too: operator[](0) on an
  // empty wstring yields L'\0', which matches no case.
  //
  // This is reachable from outside the compiler, not just from its own output --
  // linker.cpp and linker.h call this on type strings read out of .obl library
  // files, so a corrupt or hand-crafted library crashed the compiler here.
  // Return null instead of faulting; the string is unparseable.
  if(!type) {
    return nullptr;
  }

  // set generics
  if(index < type_name.size() && type_name[index] == L'<') {
    type->SetGenerics(ParseGenerics(index, type_name));
    index++;
  }

  // set dimension
  int dimension = 0;
  while(index < type_name.size() && type_name[index] == L'*') {
    dimension++;
    index++;
  }
  type->SetDimension(dimension);

  return type;
}

void TypeParser::ParseFuncStr(const std::wstring& param_str, size_t &index)
{
  // skip to the ')' matching the first '(' -- depth is tracked over the whole
  // span so a parameter list holding several function types, e.g.
  // "m.(m.(i,)~i,m.(i,)~i,)~i", ends at the right ')'
  while(index < param_str.size() && param_str[index] != L'(') {
    index++;
  }
  int nest_count = 0;
  while(index < param_str.size()) {
    if(param_str[index] == L'(') {
      nest_count++;
    }
    else if(param_str[index] == L')' && --nest_count == 0) {
      index++;
      break;
    }
    index++;
  }

#ifdef _DEBUG
  assert(param_str[index] == L'~');
#endif
  index++;

  if(index < param_str.size() && param_str[index] == L'm') {
    ParseFuncStr(param_str, index);
  }
  else {
    while(index < param_str.size() && param_str[index] != L',') {
      index++;
    }
  }

#ifdef _DEBUG
  assert(param_str[index] == L',');
#endif
}

void TypeParser::SetFuncType(frontend::Type* func_type)
{
  const std::wstring func_name = func_type->GetName();

  // Parameters sit between the first '(' and its MATCHING ')'. Taking the last
  // '(' and the first ')' read the inner parameter list of a nested function
  // type: "m.(m.(i,)~i,i,)~i" parsed as one Int parameter, so a call through a
  // variable of type ((Int) ~ Int, Int) ~ Int failed with a size mismatch.
  size_t start = func_name.find(L'(');
  size_t middle = std::wstring::npos;
  if(start != std::wstring::npos) {
    int nesting = 0;
    for(size_t i = start; i < func_name.size(); ++i) {
      if(func_name[i] == L'(') {
        nesting++;
      }
      else if(func_name[i] == L')' && --nesting == 0) {
        middle = i;
        break;
      }
    }
  }

  if(start != std::wstring::npos && middle != std::wstring::npos) {
    start++;
    const std::wstring params_str = func_name.substr(start, middle - start);
    std::vector<frontend::Type*> func_params = ParseParameters(params_str);
    func_type->SetFunctionParameters(func_params);

    // parse return: everything after ")~" (a function-typed return contains
    // commas of its own, so stopping at the next ',' truncated it)
    middle += 2;
    if(middle <= func_name.size()) {
      const std::wstring rtrn_str = func_name.substr(middle);
      frontend::Type* func_rtrn = ParseType(rtrn_str);
      func_type->SetFunctionReturn(func_rtrn);
    }
  }
}

bool frontend::EndsWith(std::wstring const& str, std::wstring const& ending)
{
  if(str.length() >= ending.length()) {
    return str.compare(str.length() - ending.length(), ending.length(), ending) == 0;
  }

  return false;
}

void frontend::RemoveSubString(std::wstring& str_in, const std::wstring& find)
{
  size_t start = str_in.find(find);
  while(start != std::wstring::npos) {
    str_in.erase(start, find.size());
    start = str_in.find(find);
  }
}
