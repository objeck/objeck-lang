/***************************************************************************
 * Reference maps: which operand-stack words hold references, per instruction.
 *
 * Copyright (c) 2026, Randy Hollines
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
 * - Neither the name of the Objeck Team nor the names of its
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
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
 * LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
 * NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 ***************************************************************************/

#ifndef __REF_MAP_H__
#define __REF_MAP_H__

#include "../common.h"
#include "../../shared/trap_signatures.h"
#include "../../shared/stack_limit.h"
#include <vector>
#include <string>
#include <cwchar>
#include <utility>
#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <map>

// The collector does not know which operand-stack words are references: the
// interpreter pushes an object, an array and an Int the same way, so every word
// was scanned and relocated on a guess (docs/GC_ROOTS_DESIGN.md). A RefMap is
// what a method's bytecode says instead: for every instruction, the height of
// the operand stack on entry and the kind of each word on it, and the kind of
// the and/or slot, which no declaration types.
//
// One forward pass gives every pushed value an id and every instruction its
// entry stack as a list of ids. Values meet where control flow joins (the ids
// at the same depth are unified) and where they are used: a value stored to a
// typed local, passed as a typed parameter, returned, or used in arithmetic
// takes that kind, whatever produced it. That is how a trap's result, which
// carries no type of its own, and an element of an array whose element type
// the bytecode does not name get one. A value nothing types stays UNKNOWN, and
// one typed two ways (a reference returned as an Int, as GetInstanceID does)
// is CONFLICT; the collector treats both as references, as it treated every
// word before.
//
// The stack effects mirror dispatch.cpp's handlers. The map is checked against
// the live stack at every collection when OBJECK_GC_ROOTS=audit is set: the
// segments of a thread's frames must add up to its stack position.


  enum RefKind : uint8_t {
    RK_UNKNOWN = 0,
    RK_LIT,       // an integer literal: an Int, or Nil where a reference is expected
    RK_INT,
    RK_FLOAT,
    RK_REF,
    RK_CONFLICT
  };

  inline const wchar_t* RefKindName(uint8_t k) {
    switch(k) {
    case RK_LIT: return L"lit";
    case RK_INT: return L"int";
    case RK_FLOAT: return L"float";
    case RK_REF: return L"ref";
    case RK_CONFLICT: return L"conflict";
    default: return L"unknown";
    }
  }

  // What Loader::Verify keeps across the methods of one program: for each method,
  // which of its parameter words and whether its return are typed with a class of
  // the program or an array -- a word that is then a reference or Nil, never a
  // number. A method's name spells its parameter types, and an enum's name is not
  // a class's: `Paint(c : Color)` takes an Int, `Print(s : String)` an object.
  namespace ref_map_detail {
    class Builder;
  }
  class RefMap;

  struct VerifyContext {
    VerifyContext() : builder(nullptr), map(nullptr) {}
    ~VerifyContext();
    // One builder and one map serve every method of a program (RefMap::Verify):
    // their tables keep their storage from one method to the next, where a builder
    // per method allocated and freed some forty vectors each time.
    ref_map_detail::Builder* builder;
    RefMap* map;

    // The types declarations name, taken apart: a class with its type arguments, a
    // type parameter, an array, a function type. Two that are the same are one. The
    // first is the type nothing is said of.
    enum TermKind : uint8_t {
      TK_UNSAID,
      TK_CLASS,     // 'value' is its id; its type arguments
      TK_ARRAY,     // of the one in 'args'
      TK_NUMBERS,   // 'value' is an ArrayKind
      TK_WORD,      // a number, or no value: 'value' is its letter
      TK_FUNCTION,  // its parameters, then its return
      TK_PARAMETER, // a type parameter of the method, or of its class
      // what a type parameter of a method called, or of an instance made, stands for at
      // one instruction, and what one of an inlined method does
      TK_VARIABLE
    };
    struct Term {
      uint8_t kind = TK_UNSAID;
      long value = 0;
      std::vector<int> args;
    };
    std::vector<Term> terms;
    std::map<std::vector<long>, int> term_ids;
    std::unordered_map<std::wstring, int> parsed_terms;
    std::unordered_map<std::wstring, long> parameter_ids;
    // what a program lists (Loader::ResolveDeclaredTypes), and the term of each once asked
    const std::vector<std::wstring>* declared_types = nullptr;
    std::vector<int> declared_terms;
    // by class id: how many type parameters it has
    std::vector<int> class_arity;

    struct Signature {
      std::vector<uint8_t> object_param;   // by parameter word, the first parameter first
      bool object_return = false;
      // the class a parameter's or the return's name spells, -1 where it spells none
      // or one that cannot be told from a generic's parameter (an unqualified name)
      std::vector<long> param_class;
      long return_class = -1;
      // "m.(i,)~i" for both words of a function-typed parameter, empty otherwise.
      // The table itself is empty for a method with no such parameter, which is
      // nearly every method (it was a string per parameter of every signature).
      std::vector<std::wstring> param_function;
    };
    std::unordered_map<StackMethod*, Signature> signatures;

    // Whether a method uses the instance it is called with. A function (the
    // language's static method) is called with whatever instance its caller has,
    // so a receiver of another class is only wrong where the callee reads it: it
    // loads a field through it, stores, passes or returns it, hands it to a trap
    // or to a method that does one of those ('hands_self_to', met once every
    // method has been walked).
    // Kept in one table for the whole program, a row per method, found by the
    // method's class and id (MethodRow): a map from the method's address and a
    // vector per method were an allocation or two for every method of every
    // program loaded, most of the cost of the class rules. 'hands_self_to' is the
    // rows [hands_first, hands_end) of 'handed'.
    struct MethodFacts {
      bool reads_self = false;
      uint32_t hands_first = 0;
      uint32_t hands_end = 0;
    };
    std::vector<MethodFacts> methods;
    std::vector<long> handed;
    // the rows of the methods that do not read their instance themselves and hand
    // it on: the only ones whose answer can still change (Loader::Verify)
    std::vector<long> hands_on;
    // by class id: the row of the class's method 0 (filled on first use)
    std::vector<long> first_row;

    // the row of a method's facts, -1 for a method that has none (no class, or an
    // id outside its class's methods: the loader refuses those before any is asked)
    long MethodRow(StackProgram* prgm, StackMethod* mthd) {
      if(first_row.empty()) {
        const long num = prgm->GetClassNumber();
        first_row.assign(num > 0 ? num + 1 : 1, 0);
        long rows = 0;
        for(long i = 0; i < num; ++i) {
          first_row[i] = rows;
          StackClass* each = prgm->GetClass(i);
          rows += each && each->GetMethodCount() > 0 ? each->GetMethodCount() : 0;
        }
        first_row[num > 0 ? num : 0] = rows;
        methods.assign(rows, MethodFacts());
      }
      StackClass* cls = mthd ? mthd->GetClass() : nullptr;
      if(!cls) {
        return -1;
      }
      const long id = cls->GetId();
      if(id < 0 || id + 1 >= (long)first_row.size() || mthd->GetId() < 0 ||
         first_row[id] + mthd->GetId() >= first_row[id + 1]) {
        return -1;
      }
      return first_row[id] + mthd->GetId();
    }

    // Related(have, want), remembered: the same few pairs are asked for at every
    // call of a function from a method of another class, and each answer walked
    // the class hierarchy with two vectors of its own
    struct RelatedEntry { long have = -1; long want = -1; bool related = false; };
    RelatedEntry related_cache[256];
    RelatedEntry is_a_cache[256];
    // the ids of two classes whose declarations say too little (Builder::FitsClass)
    static const long CLASS_NOT_LOOKED_UP = -2;
    long base_class = CLASS_NOT_LOOKED_UP;
    long error_class = CLASS_NOT_LOOKED_UP;
    // a call whose receiver is known to be an instance of 'cls', which is not the
    // callee's class nor one that inherits from it
    struct ReceiverCheck { StackMethod* caller; long ip; StackMethod* callee; long cls; };
    std::vector<ReceiverCheck> receiver_checks;
    // by class id: 1 for a class some class lists as an interface (filled on first use)
    std::vector<char> is_interface;
    // by class id: the largest instance among the class and those that inherit
    // from it, in bytes (filled on first use)
    std::vector<INT64_VALUE> family_size;
  };

  class RefMap {
  public:
    bool ok;
    std::wstring error;
    long error_ip;
    // per instruction: operand-stack height on entry, -1 where unreachable
    std::vector<int> height;
    // per instruction: words it pops before it can collect
    std::vector<int> pops;
    // per instruction: kinds of the entry stack, bottom first, at kinds[offset[i]]
    std::vector<uint32_t> offset;
    std::vector<uint8_t> kinds;
    // per instruction: kind of the and/or slot on entry (RK_UNKNOWN when unset)
    std::vector<uint8_t> andor;
    // a verifying build: the most words the operand stack stands above the method's
    // arguments on entry to an instruction, the number the limit is held against
    // (-1 where the walk did not finish). Read by OBJECK_STACK_DEPTH_OUT only
    // (Loader::Verify), which checks the compiler's count of it against this one.
    long growth;

    RefMap() : ok(false), error_ip(-1), growth(-1) {}

    inline uint8_t Kind(long ip, int depth) const {
      return kinds[offset[ip] + depth];
    }

    // 'verify' builds the map for Loader::Verify rather than for the JIT: a local the
    // method does not declare is an untyped slot rather than a failure (the frame bound
    // the loader checks is what keeps it safe), and a non-zero integer literal read
    // through as an array or object is a failure.
    static RefMap* Build(StackProgram* prgm, StackMethod* method, bool verify = false, VerifyContext* context = nullptr);

    // Load-time verification of one method with the context's builder: true when
    // the method must be refused, with the rule it broke and where. The map
    // itself is not kept.
    static bool Verify(StackProgram* prgm, StackMethod* method, VerifyContext* context, std::wstring& why, long& where);
    // the same for what a class declares, once its program's methods have been verified
    static bool VerifyClass(StackClass* cls, VerifyContext* context, std::wstring& why);
  };

  namespace ref_map_detail {

    // Words a method may push above its arguments: CallStack::OP_HEADROOM (1024)
    // less a margin for the words one instruction pushes past its entry height.
    // The compiler measures against the same number (shared/stack_limit.h).
    static const size_t MAX_OPERAND_GROWTH = instructions::OPERAND_STACK_MAX_GROWTH;

    inline uint8_t MergeKind(uint8_t a, uint8_t b) {
      if(a == b) return a;
      if(a == RK_UNKNOWN) return b;
      if(b == RK_UNKNOWN) return a;
      if(a == RK_CONFLICT || b == RK_CONFLICT) return RK_CONFLICT;
      // a literal is an Int or Nil: it takes either
      if(a == RK_LIT && (b == RK_INT || b == RK_REF)) return b;
      if(b == RK_LIT && (a == RK_INT || a == RK_REF)) return a;
      return RK_CONFLICT;
    }

    // a declaration's words, bottom (lowest address) first: a func-ref is its
    // packed class/method id, then its closure
    struct SlotType {
      uint8_t kind;
      uint8_t elem;
      // load-time verification only: what a reference is (SHAPE_NONE where the
      // declaration does not say)
      uint8_t shape;
      // 1 for a function value's first word (its id), 2 for its second (its closure)
      uint8_t part;
      // which array a declaration names (ArrayKind bits), 0 where it names none
      uint8_t ary;
    };

    // Load-time verification: an array's elements are one, four (or two) or eight
    // bytes wide and Ints, Floats or references, and the interpreter reads them as
    // whatever the instruction says. A Byte[] indexed as an Int[] is read eight
    // times past its end. An Int[] and an object array are not told apart: both
    // are read with the same instructions, and an array of an enum is declared
    // one and allocated as the other ('ColumnType->New[0]' is NEW_OBJ_ARY, and
    // the parameter that takes it an INT_ARY_PARM).
    enum ArrayKind : uint8_t { AK_BYTE = 1, AK_CHAR = 2, AK_WORD = 4, AK_FLOAT = 8, AK_ANY = 15 };

    // An object and an array are both references, and the interpreter reads them
    // differently: an array's size and dimensions sit in its first words, where an
    // object keeps its fields.
    enum Shape : uint8_t { SHAPE_NONE = 0, SHAPE_OBJECT = 1, SHAPE_ARRAY = 2 };

    inline SlotType DclrType(ParamType type) {
      switch(type) {
      case CHAR_PARM:
      case INT_PARM:
        return { RK_INT, RK_UNKNOWN };
      case FLOAT_PARM:
        return { RK_FLOAT, RK_UNKNOWN };
      case BYTE_ARY_PARM:
        return { RK_REF, RK_INT, SHAPE_ARRAY, 0, AK_BYTE };
      case CHAR_ARY_PARM:
        return { RK_REF, RK_INT, SHAPE_ARRAY, 0, AK_CHAR };
      case INT_ARY_PARM:
        return { RK_REF, RK_INT, SHAPE_ARRAY, 0, AK_WORD };
      case FLOAT_ARY_PARM:
        return { RK_REF, RK_FLOAT, SHAPE_ARRAY, 0, AK_FLOAT };
      case OBJ_PARM:
        return { RK_REF, RK_UNKNOWN, SHAPE_OBJECT };
      case OBJ_ARY_PARM:
        return { RK_REF, RK_REF, SHAPE_ARRAY, 0, AK_WORD };
      default:
        return { RK_UNKNOWN, RK_UNKNOWN };
      }
    }

    // memory words of a declaration list (instance, class or closure memory),
    // laid out as the collector walks them (CheckMemory)
    inline void DclrLayout(StackDclr** dclrs, long num, std::vector<SlotType>& out) {
      out.clear();
      for(long i = 0; i < num; ++i) {
        if(dclrs[i]->type == FUNC_PARM) {
          out.push_back({ RK_INT, RK_UNKNOWN, SHAPE_NONE, 1 });
          out.push_back({ RK_REF, RK_UNKNOWN, SHAPE_NONE, 2 });
        }
        else {
          out.push_back(DclrType(dclrs[i]->type));
        }
      }
    }

    // A method's arguments as stack words, the first one deepest. GetParamCount
    // counts words, as the JIT's callbacks do: a func-ref parameter, one
    // declaration, is two (its closure, then its id on top, as LOAD_FUNC_VAR
    // pushes them)
    inline void ParamWords(StackMethod* method, std::vector<SlotType>& out) {
      out.clear();
      // a count below zero (a malformed image the loader should have refused) must not
      // become a 2^64-word table
      const size_t words = method->GetParamCount() > 0 ? (size_t)method->GetParamCount() : 0;
      StackDclr** dclrs = method->GetDeclarations();
      const long num_dclrs = method->GetNumberDeclarations();
      for(long i = 0; i < num_dclrs && out.size() < words; ++i) {
        if(dclrs[i]->type == FUNC_PARM) {
          out.push_back({ RK_REF, RK_UNKNOWN, SHAPE_NONE, 2 });
          out.push_back({ RK_INT, RK_UNKNOWN, SHAPE_NONE, 1 });
        }
        else {
          out.push_back(DclrType(dclrs[i]->type));
        }
      }
      // declarations that do not cover the words leave them untyped
      while(out.size() < words) {
        out.push_back({ RK_UNKNOWN, RK_UNKNOWN });
      }
      out.resize(words);
    }

    // an encoded return type ("i", "o.System.String", "b*", "m.(i,)~i", "n")
    // as stack words, bottom first
    inline void ReturnWords(const std::wstring& name, MemoryType type, std::vector<SlotType>& out) {
      out.clear();
      if(name.empty()) {
        switch(type) {
        case NIL_TYPE: return;
        case FLOAT_TYPE: out.push_back({ RK_FLOAT, RK_UNKNOWN }); return;
        case FUNC_TYPE: out.push_back({ RK_REF, RK_UNKNOWN, SHAPE_NONE, 2 }); out.push_back({ RK_INT, RK_UNKNOWN, SHAPE_NONE, 1 }); return;
        case BYTE_ARY_TYPE:
        case CHAR_ARY_TYPE: out.push_back({ RK_REF, RK_INT, SHAPE_ARRAY }); return;
        default: out.push_back({ RK_UNKNOWN, RK_UNKNOWN }); return;
        }
      }
      const wchar_t c = name[0];
      if(c == L'n') {
        return;
      }
      if(c == L'm') {
        out.push_back({ RK_REF, RK_UNKNOWN, SHAPE_NONE, 2 });
        out.push_back({ RK_INT, RK_UNKNOWN, SHAPE_NONE, 1 });
        return;
      }
      size_t stars = 0;
      for(size_t i = name.size(); i > 0 && name[i - 1] == L'*'; --i) {
        ++stars;
      }
      uint8_t base;
      switch(c) {
      case L'i': case L'l': case L'c': case L'b': base = RK_INT; break;
      case L'f': base = RK_FLOAT; break;
      case L'o': base = RK_REF; break;
      default: base = RK_UNKNOWN; break;
      }
      if(stars == 0) {
        out.push_back({ base, RK_UNKNOWN, static_cast<uint8_t>(base == RK_REF ? SHAPE_OBJECT : SHAPE_NONE) });
      }
      else if(stars == 1) {
        uint8_t ary = 0;
        switch(c) {
        case L'b': case L'l': ary = AK_BYTE; break;
        case L'c': ary = AK_CHAR; break;
        case L'i': case L'o': ary = AK_WORD; break;
        case L'f': ary = AK_FLOAT; break;
        default: break;
        }
        out.push_back({ RK_REF, base, SHAPE_ARRAY, 0, ary });
      }
      else {
        // Int[,] and Int[][] are spelled alike here: leave the elements to the uses
        out.push_back({ RK_REF, RK_UNKNOWN, SHAPE_ARRAY });
      }
    }

    // 'cls' is 'ancestor', inherits from it, or implements it (an interface's own
    // parents count). Every class is a System.Base.
    inline bool ClassIsA(StackProgram* prgm, long cls, long ancestor) {
      if(cls == ancestor) {
        return true;
      }
      const long num = prgm->GetClassNumber();
      if(cls < 0 || cls >= num || ancestor < 0 || ancestor >= num) {
        return false;
      }
      long* hierarchy = prgm->GetHierarchy();
      long** interfaces = prgm->GetInterfaces();
      // the usual case: up the parents, and each one's interfaces
      long at = cls;
      for(long depth = 0; at >= 0 && at < num && depth <= num; ++depth) {
        if(at == ancestor) {
          return true;
        }
        if(interfaces && interfaces[at]) {
          for(long* inf = interfaces[at]; *inf != INF_ENDING; ++inf) {
            if(*inf == ancestor) {
              return true;
            }
          }
        }
        at = hierarchy ? hierarchy[at] : -1;
      }
      StackClass* target = prgm->GetClass(ancestor);
      if(target && target->GetName() == L"System.Base") {
        return true;
      }
      // an interface that extends another
      std::vector<char> seen(num, 0);
      std::vector<long> work(1, cls);
      seen[cls] = 1;
      while(!work.empty()) {
        at = work.back();
        work.pop_back();
        if(at == ancestor) {
          return true;
        }
        const long parent = hierarchy ? hierarchy[at] : -1;
        if(parent >= 0 && parent < num && !seen[parent]) {
          seen[parent] = 1;
          work.push_back(parent);
        }
        if(interfaces && interfaces[at]) {
          for(long* inf = interfaces[at]; *inf != INF_ENDING; ++inf) {
            if(*inf >= 0 && *inf < num && !seen[*inf]) {
              seen[*inf] = 1;
              work.push_back(*inf);
            }
          }
        }
      }
      return false;
    }

    // Two families of rules that can be switched off on their own, because a rule
    // that buys nothing is only a chance to refuse a valid program, and a valid
    // program that is refused has no way round it.
    //
    // CLASS_RULES: a reference's class where an image spells one, the receiver,
    // argument, return and trap-object checks on it, and the kind of an instance
    // variable. ON since the campaign of 2026-11-27 (30,000 changes of 344
    // programs): it refuses 3 of the 19 changed programs that crashed the VM (a
    // method's own instance used as an unrelated class), and none of the valid
    // images of the corpus gate (tools/fuzz/adhoc/obe_corpus_gate.py). On the
    // campaign before it, with other seeds, it refused none of the crashes, which
    // is why it was written and left off.
    //
    // What it protects: a program file changed so that an object is used as a
    // class it is not is refused at load, where the VM read or wrote the wrong
    // object's memory. What it costs: load time only, nothing once a program
    // runs. Measured on Linux x64 against the same tree with the constant false
    // and the code as it was before the rules were made cheaper: loading takes
    // under 1% more instructions (callgrind: 'hello' start to finish 24.34
    // against 24.56 million, the largest image of the corpus, load only, 192.6
    // against 194.1 million) and about 2.6% more time ('hello' 4.18 against 4.29
    // ms, the largest image 30.2 against 31.0 ms). The rules' own work is 2.3 to
    // 2.9% of a load's instructions; the rest was won back from the parsing of
    // signatures the verifier does with or without them. As first written the
    // rules cost 7 to 8% (CheckClasses made three vectors and a map entry for
    // every method and walked each method's values twice).
    //
    // To turn it off again set this to false: nothing else depends on it
    // (run_vm_flag_tests.py section 34 then fails its three class cases, which
    // is the reminder to take them out).
    //
    // ARRAY_KIND_RULES: Byte, Char, Float and word arrays told apart by the
    // instructions alone. OFF: CheckDeclaredTypes does it from what the arrays are
    // declared, which an image records since 0xffc1
    // (docs/design/OBE_TYPE_VERIFIER.md, section 0).
    static const bool CLASS_RULES = true;
    static const bool ARRAY_KIND_RULES = false;

    class Builder {
      StackProgram* prgm;
      StackMethod* method;
      bool verify;
      VerifyContext* context;
      StackInstr* instrs;
      long count;
      RefMap* map;

      // Values: union-find, each class with two kinds -- what produced it ('kind':
      // a typed load, NEW_*, LOAD_INST_MEM, a call's return type) and what it is
      // used as ('use': a store to a typed slot, an argument, a return,
      // arithmetic) -- an element kind (arrays) and an origin. The use decides:
      // a value the program goes on to treat as an Int is an Int, whatever
      // produced it. GetInstanceID() inlined at -opt s3 is LOAD_INST_MEM, a
      // reference, returned as an Int; typed by its producer it was relocated
      // when its object moved (#1452). An object still in use is kept by its
      // references, not by an Int that equals its address, and nothing turns
      // an Int back into one.
      enum Origin : uint8_t { ORIGIN_NONE = 0, ORIGIN_SELF, ORIGIN_CLS, ORIGIN_MIXED };
      std::vector<int> parent;
      std::vector<uint8_t> kind;
      std::vector<uint8_t> use;
      std::vector<uint8_t> elem;
      std::vector<uint8_t> origin;
      // Load-time verification (Loader::Verify), which does not change what the maps
      // say: 'deref' marks a value some instruction needs to be a reference (an array
      // or object it reads through, a call's receiver, a store to a reference local);
      // 'lit_ip' is where a non-zero integer literal entered the value, -1 for none.
      // Nil is the literal zero, so only a non-zero literal used as a reference is
      // refused: it is an address nobody allocated.
      std::vector<uint8_t> deref;
      std::vector<long> lit_ip;
      // Load-time verification only, one per value (empty for the JIT's maps): what
      // made the value and what it is used as, kept apart from 'kind' and 'use',
      // which the maps are built from and which fold a disagreement into
      // RK_CONFLICT. A value made as one thing and read as another is what the
      // interpreter cannot survive: it has no types at run time, so a number read
      // through as an address, or an object read as an array, faults in the VM.
      enum Fact : uint8_t {
        F_LIT = 1,      // an integer literal
        F_INT = 2,      // arithmetic, a comparison, an Int local, parameter, field or return
        F_FLOAT = 4,
        F_REF = 8,
        F_CLS = 16,     // class memory (LOAD_CLS_MEM): not a heap object
        F_FUNC = 32     // a function value's id word, loaded, passed in or returned
      };
      struct Facts {
        uint8_t made = 0;
        uint8_t used = 0;
        uint8_t shape_made = 0;
        uint8_t shape_used = 0;
        long deref_ip = -1;
        long object_ip = -1;
        long array_ip = -1;
        long float_ip = -1;
        long word_ip = -1;
        // the class NEW_OBJ_INST made it an instance of: NO_CLASS for none, MANY_CLASSES
        // where two meet
        long cls_made = NO_CLASS;
        // the method's own instance (LOAD_INST_MEM): passed on when values meet
        bool from_self = false;
        // Whether anything took the value off the stack other than a call to a
        // method that is not virtual, and the local it is a load of (-1 for none,
        // -2 for one that is no local's id). These two are THIS value's alone,
        // not its root's: Pop writes the first for every word every instruction
        // takes, so it is one store there and no Find, and Union does not pass
        // them on. CheckClasses reads them through the ring of the values that
        // met, for the few values it asks about.
        bool consumed = false;
        long load_id = -1;
        // where the value was first used as a function value's id word, -1 for never
        long func_ip = -1;
        // the arrays it was made as (ArrayKind bits), those every use of it allows,
        // and the first use that allows fewer than all
        uint8_t ary_made = 0;
        uint8_t ary_used = AK_ANY;
        long ary_ip = -1;
      };
      static const long NO_CLASS = -1;
      static const long MANY_CLASSES = -2;
      // what NEW_FUNC_INST makes: a lambda's captures, not an instance of any class
      static const long CLOSURE = -3;
      std::vector<Facts> facts;
      long cur_ip = 0;

      // Load-time verification: the class a reference has where it is used -- the
      // static type of the expression that made it, as far as an image spells one:
      // NEW_OBJ_INST, OBJ_INST_CAST, the method's own instance, a parameter or a
      // call's result whose name spells a qualified class, a trap's result. Not
      // more than that, deliberately. The compiler checks that a cast is between
      // related classes and then, in a call chain, does not always write the cast
      // ('worker->Call(Nil, 5000)->GetValue()->As(IntRef)->Get()' calls IntRef:Get
      // on GetValue's System.Base with no OBJ_INST_CAST between), so a valid
      // program may use a reference as any class RELATED to its static type, and
      // only an unrelated class is a verdict (Related). For the same reason a
      // claim is never carried through a local or a field (a variable's static
      // type is its declaration's, which an image does not record: 'b : Base :=
      // Dog->New()' then 'b->As(Cat)' behind a type test is valid) nor across a
      // join ('c ? cat : dog' has their common type, not both): two different
      // claims that meet are no claim. A parameter's slot is the exception: its
      // declared class is in the method's name.
      // Kept apart from the values above (a second union-find over the same ids)
      // because a cast makes the same reference a new class.
      struct ClassSet {
        long ids[1];
        uint8_t n = 0;
        // values of different or unknown types met here: nothing is claimed
        bool mixed = false;
        void Add(long cls) {
          if(mixed) {
            return;
          }
          if(n == 0) {
            ids[n++] = cls;
          }
          else if(ids[0] != cls) {
            n = 0;
            mixed = true;
          }
        }
        void Meet(const ClassSet& other) {
          if(mixed || other.mixed || n != other.n || (n == 1 && ids[0] != other.ids[0])) {
            n = 0;
            mixed = true;
          }
        }
      };
      std::vector<int> class_parent;
      std::vector<ClassSet> claims;
      enum ReqKind : uint8_t { REQ_ARGUMENT, REQ_RETURN, REQ_TRAP, REQ_STORE };
      // 'value' must be an instance of 'cls', or of one of the classes 'any_of' names
      struct ClassReq { int value; long cls; const wchar_t* any_of; long ip; uint8_t kind; };
      std::vector<ClassReq> class_reqs;
      std::unordered_map<long, std::vector<SlotType> > layouts;
      long layout_cls = -1;
      const std::vector<SlotType>* layout_last = nullptr;
      bool frame_trap = false;
      std::vector<long> param_slot_class;
      // the values LOAD_INST_MEM made, and the tables CheckClasses works in: kept
      // from one method to the next like every other table of the builder
      // set as soon as a field is read or written through the instance: the
      // method reads its instance, and CheckClasses has nothing to work out
      bool reads_self_seen = false;
      // Pop notes what it takes only while that can still matter: under the class
      // rules, until the method is known to read its instance
      bool track_consumed = false;
      std::vector<int> self_values;
      std::vector<int> self_roots;
      std::vector<char> scratch_holds_self;
      std::vector<char> scratch_is_self;
      std::vector<long> scratch_stored;

      // Load-time verification of function values. One is two words: its id (the tag,
      // a class id and a method id packed in a literal) and its closure. Nothing at
      // run time relates the method the id names to the DYN_MTHD_CALL that calls it
      // or to the closure it is called with, and the collector finds a closure's
      // layout through the id beside it. So, per value: what it was made as ('tag',
      // 'made_ip'), the other values it has met ('ring': the members of its union,
      // which the facts above only sum), and where a function type is spelled for
      // it ('spelled': a parameter's or a call's result's "m.(i,)~i").
      enum Tag : uint8_t { TAG_NONE = 0, TAG_TYPED, TAG_LIT, TAG_CLOSURE_NEW, TAG_FUNC_WORD, TAG_SELF };
      std::vector<uint8_t> tag;
      std::vector<long> made_ip;
      std::vector<int> ring;
      std::vector<const std::wstring*> spelled;
      std::vector<long> func_load_slot;
      // a use of two words as a function value: 'words' < 0 where the use names no
      // signature (a store to a local or a field)
      // ('args': where a DYN_MTHD_CALL's arguments begin in dyn_args, the first parameter
      // first, and 'result' the word it leaves; 'type': the function type spelled for it)
      struct FuncUse { int id; int closure; long ip; long words; int rtrn_words; bool rtrn_float;
                       long args; int result; const std::wstring* type; };
      std::vector<int> dyn_args;
      std::vector<FuncUse> func_uses;
      struct FuncStore { long slot; int id; };
      std::vector<FuncStore> func_stores;
      // the lambda each closure was made for (nullptr where two meet)
      std::unordered_map<int, StackMethod*> closure_lambda;

      // "m.(i,o.System.String,m.(i,)~i,)~f": the words its parameters take and its return
      static bool ParseFunctionType(const std::wstring& type, long& words, int& rtrn_words, bool& rtrn_float) {
        if(type.size() < 5 || type[0] != L'm' || type[1] != L'.' || type[2] != L'(') {
          return false;
        }
        words = 0;
        long depth = 1;
        size_t at = 3;
        size_t start = 3;
        for(; at < type.size() && depth > 0; ++at) {
          const wchar_t c = type[at];
          if(c == L'(') {
            ++depth;
          }
          else if(c == L')') {
            --depth;
          }
          else if(c == L',' && depth == 1) {
            words += (type[start] == L'm' && start + 1 < type.size() && type[start + 1] == L'.') ? 2 : 1;
            start = at + 1;
          }
        }
        if(depth != 0 || at >= type.size() || type[at] != L'~') {
          return false;
        }
        std::vector<SlotType> rtrn;
        ReturnWords(type.substr(at + 1), INT_TYPE, rtrn);
        rtrn_words = static_cast<int>(rtrn.size());
        rtrn_float = rtrn.size() == 1 && rtrn[0].kind == RK_FLOAT;
        return true;
      }

      // two words used as a function value: the id on top, the closure below it
      void UseFunction(int id, int closure, long ip, long words = -1, int rtrn_words = 0, bool rtrn_float = false,
                       long args = -1, const std::wstring* type = nullptr) {
        if(!verify) {
          return;
        }
        Facts& f = facts[Find(id)];
        if(f.func_ip < 0) {
          f.func_ip = ip;
        }
        // the callee runs with the closure as its instance, and the collector marks it
        MarkRef(closure);
        func_uses.push_back({ id, closure, ip, words, rtrn_words, rtrn_float, args, -1, type });
      }

      void UseFunctionAs(int id, int closure, long ip, const std::wstring& type) {
        long words;
        int rtrn_words;
        bool rtrn_float;
        if(ParseFunctionType(type, words, rtrn_words, rtrn_float)) {
          UseFunction(id, closure, ip, words, rtrn_words, rtrn_float, -1, &type);
        }
        else {
          UseFunction(id, closure, ip);
        }
      }

      // the method a function literal names: nullptr unless it is the tag, a class
      // and a method of the program that has a body
      StackMethod* FunctionOf(INT64_VALUE literal) {
        if((literal & ~(INT64_VALUE)0xFFFFFFFFLL) != (INT64_VALUE)FUNC_VALUE_TAG) {
          return nullptr;
        }
        StackClass* cls = prgm->GetClass((long)((literal >> 16) & 0xFFFF));
        StackMethod* mthd = cls ? cls->GetMethod((long)(literal & 0xFFFF)) : nullptr;
        return mthd && mthd->GetInstructionCount() > 0 ? mthd : nullptr;
      }

      static bool ReturnsWithoutValue(StackMethod* m);
      bool CheckFunctions();

      // A value given where a reference is declared for the collector or a callee to read
      // through: a new closure's capture, a field of the method's own class, an argument of
      // a call through a function value. False when it is a number, or an object for an
      // array or the other way round; what it holds as a load of a local is met with the
      // declaration when the locals are (CheckFacts).
      struct GivenRef { int value; long ip; SlotType declared; const wchar_t* why; };
      std::vector<GivenRef> given_refs;

      bool GiveRef(int value, long ip, const SlotType& declared, const wchar_t* why) {
        const int v = Find(value);
        const Facts& given = facts[v];
        const uint8_t shape = given.shape_made | (given.from_self && !method->IsLambda() ? SHAPE_OBJECT : SHAPE_NONE);
        if(lit_ip[v] >= 0 || (given.made & (F_INT | F_FLOAT | F_CLS | F_FUNC)) ||
           ((shape & SHAPE_OBJECT) && declared.shape == SHAPE_ARRAY) || ((shape & SHAPE_ARRAY) && declared.shape == SHAPE_OBJECT)) {
          return Fail(ip, why);
        }
        given_refs.push_back({ value, ip, declared, why });
        return true;
      }

      bool FitsFunctionType(const FuncUse& use, StackMethod* named);
      bool FitsSpelledType(const FuncUse& use, const std::wstring& type);

      // the class a reference is of, as far as the method says: its static class, or for a
      // load of a local the one class of everything stored there
      std::vector<ClassSet> slot_classes;
      long StaticClass(int value) {
        ClassSet claimed;
        ClassesOf(value, claimed);
        if(claimed.n == 1) {
          return claimed.ids[0];
        }
        const long slot = facts[Find(value)].load_id;
        if(slot >= 0 && slot < (long)slot_classes.size() && slot_classes[slot].n == 1) {
          return slot_classes[slot].ids[0];
        }
        return -1;
      }

      int ClassFind(int v) {
        while(class_parent[v] != v) {
          class_parent[v] = class_parent[class_parent[v]];
          v = class_parent[v];
        }
        return v;
      }

      void ClassUnion(int a, int b) {
        a = ClassFind(a);
        b = ClassFind(b);
        if(a != b) {
          class_parent[b] = a;
          claims[a].Meet(claims[b]);
          std::swap(type_ring[a], type_ring[b]);
        }
      }

      void Claim(int v, long cls) {
        if(CLASS_RULES && verify && cls >= 0) {
          claims[ClassFind(v)].Add(cls);
        }
      }

      // the same for a value NewValue just made, which nothing has met yet
      void ClaimNew(int v, long cls) {
        if(CLASS_RULES && cls >= 0) {
          claims[v].Add(cls);
        }
      }

      // an instance's fields as its class declares them, by word
      const std::vector<SlotType>& LayoutOf(long cls_id) {
        // a method's field accesses are nearly all through its own instance: the
        // class asked for last is kept (a map's entry does not move)
        if(cls_id == layout_cls) {
          return *layout_last;
        }
        std::unordered_map<long, std::vector<SlotType> >::iterator found = layouts.find(cls_id);
        if(found == layouts.end()) {
          found = layouts.insert(std::make_pair(cls_id, std::vector<SlotType>())).first;
          StackClass* cls = prgm->GetClass(cls_id);
          if(cls) {
            DclrLayout(cls->GetInstanceDeclarations(), cls->GetNumberInstanceDeclarations(), found->second);
          }
        }
        layout_cls = cls_id;
        layout_last = &found->second;
        return found->second;
      }

      void ClassesOf(int v, ClassSet& out) {
        out = claims[ClassFind(v)];
      }

      // the class a parameter's slot is declared with (its name spells it), -1 for
      // any other local
      // (Asked at every load and store of a local, so it only reads the table: Run
      // fills it while it makes the parameters' values, where the method's
      // signature is in hand anyway.)
      long ParamSlotClass(long id) {
        return id >= 0 && id < (long)param_slot_class.size() ? param_slot_class[id] : -1;
      }

      void ReadParamSlotClasses(const VerifyContext::Signature& own) {
        const size_t first = method->HasAndOr() ? 1 : 0;
        const size_t words = method->GetParamCount() > 0 ? (size_t)method->GetParamCount() : 0;
        for(size_t word = 0; CLASS_RULES && word < words && word < own.param_class.size(); ++word) {
          if(own.param_class[word] >= 0) {
            param_slot_class.resize(first + word + 1, -1);
            param_slot_class[first + word] = own.param_class[word];
          }
        }
      }

      bool IsInterface(long cls) {
        if(!context) {
          return true;
        }
        if(context->is_interface.empty()) {
          const long num = prgm->GetClassNumber();
          context->is_interface.assign(num > 0 ? num : 1, 0);
          long** interfaces = prgm->GetInterfaces();
          for(long i = 0; interfaces && i < num; ++i) {
            for(long* inf = interfaces[i]; inf && *inf != INF_ENDING; ++inf) {
              if(*inf >= 0 && *inf < num) {
                context->is_interface[*inf] = 1;
              }
            }
          }
        }
        return cls < 0 || cls >= (long)context->is_interface.size() || context->is_interface[cls] != 0;
      }

      // The most memory an object of static class 'cls' can have: the object is an
      // instance of that class or, behind a cast the compiler did not write, of
      // one that inherits from it.
      INT64_VALUE FamilySize(long cls) {
        if(context->family_size.empty()) {
          const long num = prgm->GetClassNumber();
          context->family_size.assign(num > 0 ? num : 1, 0);
          long* hierarchy = prgm->GetHierarchy();
          for(long i = 0; i < num; ++i) {
            StackClass* each = prgm->GetClass(i);
            const INT64_VALUE size = each ? each->GetInstanceMemorySize() : 0;
            long at = i;
            for(long depth = 0; at >= 0 && at < num && depth <= num; ++depth) {
              if(size > context->family_size[at]) {
                context->family_size[at] = size;
              }
              at = hierarchy ? hierarchy[at] : -1;
            }
          }
        }
        return cls >= 0 && cls < (long)context->family_size.size() ? context->family_size[cls] : 0;
      }

      // Whether a reference of static class 'have' may be an instance of 'want': one
      // inherits from the other (a cast up, or a cast down the compiler did not
      // write), or either is an interface (any class's descendant may implement it)
      bool Related(long have, long want) {
        if(have == want || IsInterface(have) || IsInterface(want)) {
          return true;
        }
        if(!context) {
          return IsA(have, want) || IsA(want, have);
        }
        VerifyContext::RelatedEntry& entry = context->related_cache[((size_t)have * 37 + (size_t)want) & 255];
        if(entry.have != have || entry.want != want) {
          entry.have = have;
          entry.want = want;
          entry.related = IsA(have, want) || IsA(want, have);
        }
        return entry.related;
      }

      bool CheckClasses();

      // Load-time verification: what a value is, as the declarations say (StackDclr::
      // cls): one for each producer. Values that meet keep each its own ('type_ring',
      // the members of a class union), so a use is held to every one of them.
      enum DeclaredKind : uint8_t {
        DK_ANY = 0,     // nothing says
        DK_NIL,
        DK_NUMBER,
        DK_OBJECT,      // of 'cls'
        DK_OBJECTS,     // an array of objects of 'cls'
        DK_NEW_OBJECTS, // the same, just made: what it is stored to says of what
        DK_NUMBERS,     // a Byte, Char, Int or Float array
        DK_CLOSURE,
        DK_FUNCTION,
        DK_CLASS_MEMORY,
        DK_NO_INSTANCE, // the instance word of a function, which has no instance
        DK_PENDING      // a field or an element, until its receiver or array is known
      };
      // 'cls' is the class of an object, or of an array's objects, and for DK_NUMBERS
      // which array it is (an ArrayKind)
      struct DeclaredType {
        uint8_t kind = DK_ANY;
        long cls = instructions::DCLR_CLASS_UNSAID;
        const std::wstring* func = nullptr;
        // what is said beyond that, a generic class's type arguments or a type parameter
        // (VerifyContext::Term); 0 when there is no more. An array's is its elements'.
        int term = 0;

        bool operator==(const DeclaredType& other) const {
          return kind == other.kind && cls == other.cls && term == other.term && (func == other.func || (func && other.func && *func == *other.func));
        }
      };
      static DeclaredType NumbersOf(long array_kind) {
        DeclaredType type;
        type.kind = DK_NUMBERS;
        type.cls = array_kind;
        return type;
      }
      static long ArrayKindOf(wchar_t letter) {
        return letter == L'b' || letter == L'l' ? AK_BYTE : letter == L'c' ? AK_CHAR : letter == L'f' ? AK_FLOAT : AK_WORD;
      }
      std::vector<DeclaredType> types;
      std::vector<int> type_ring;
      struct TypeUse { int value; DeclaredType want; long ip; const wchar_t* what; bool met; };
      std::vector<TypeUse> type_uses;
      std::vector<DeclaredType> local_types;
      struct ArrayUse { int value; uint8_t allowed; long ip; };
      std::vector<ArrayUse> array_uses;
      // a function value's id loaded through a receiver, and a call through one: what
      // they give is known once the receiver, or the value, is
      struct FunctionLoad { int receiver; long index; int id; long ip; bool load; };
      std::vector<FunctionLoad> function_links;
      struct FunctionCall { int id; int result; long args; long words; long ip; };
      std::vector<FunctionCall> function_calls;
      std::unordered_map<std::wstring, DeclaredType> word_types;

      // a word of a function type a declaration records ("i", "o.A.B*", "o.?", "m.(..)~i")
      DeclaredType TypeOfWord(const std::wstring& text) {
        std::unordered_map<std::wstring, DeclaredType>::iterator found = word_types.find(text);
        if(found != word_types.end()) {
          return found->second;
        }
        DeclaredType type;
        const bool is_array = text.size() > 1 && text.back() == L'*';
        if(text.empty()) {
          type.kind = DK_ANY;
        }
        else if(text[0] == L'm') {
          type.kind = DK_FUNCTION;
        }
        else if(text[0] == L'o') {
          size_t end = text.size();
          while(end > 2 && text[end - 1] == L'*') {
            --end;
          }
          const std::wstring name = text.substr(2, end - 2);
          type.kind = is_array ? DK_OBJECTS : DK_OBJECT;
          StackClass* cls = name == L"?" ? nullptr : prgm->GetClass(name);
          type.cls = cls ? cls->GetId() : (name == L"?" ? instructions::DCLR_CLASS_UNSAID : instructions::DCLR_CLASS_ABSENT);
        }
        else {
          type.kind = DK_NUMBER;
          if(is_array) {
            type = NumbersOf(ArrayKindOf(text[0]));
          }
        }
        found = word_types.insert(std::make_pair(text, type)).first;
        if(type.kind == DK_FUNCTION) {
          found->second.func = &found->first;
        }
        return found->second;
      }

      // the words of "m.(a,b,)~c": its parameters, then its return
      static bool FunctionWords(const std::wstring& type, std::vector<std::wstring>& out) {
        out.clear();
        if(type.size() < 5 || type[0] != L'm' || type[1] != L'.' || type[2] != L'(') {
          return false;
        }
        long depth = 1;
        size_t at = 3;
        size_t start = 3;
        for(; at < type.size() && depth > 0; ++at) {
          if(type[at] == L'(') {
            ++depth;
          }
          else if(type[at] == L')') {
            --depth;
          }
          else if(type[at] == L',' && depth == 1) {
            out.push_back(type.substr(start, at - start));
            start = at + 1;
          }
        }
        if(depth != 0 || at >= type.size() || type[at] != L'~') {
          return false;
        }
        out.push_back(type.substr(at + 1));
        return true;
      }

      DeclaredType TypeOf(const StackDclr* dclr) {
        DeclaredType type;
        switch(dclr->type) {
        case OBJ_PARM: type.kind = DK_OBJECT; type.cls = dclr->cls; break;
        case OBJ_ARY_PARM: type.kind = DK_OBJECTS; type.cls = dclr->cls; break;
        case BYTE_ARY_PARM: type = NumbersOf(AK_BYTE); break;
        case CHAR_ARY_PARM: type = NumbersOf(AK_CHAR); break;
        case INT_ARY_PARM: type = NumbersOf(AK_WORD); break;
        case FLOAT_ARY_PARM: type = NumbersOf(AK_FLOAT); break;
        case FUNC_PARM: type.kind = DK_FUNCTION; type.func = &dclr->func_type; break;
        default: type.kind = DK_NUMBER; break;
        }
        if(context && dclr->type_id > 0) {
          type.term = dclr->type == FUNC_PARM ? ParseTerm(dclr->func_type) : DeclaredTerm(dclr->type_id);
        }
        return type;
      }

      // A parameter: what it is declared, or where that is a type parameter resolved to
      // its bound, the bound the method's name spells ('Max<T : Compare>(a : T, b : T)').
      // (Not so for what is returned: the caller has it as the argument for the
      // parameter, which may be a class below the bound.)
      DeclaredType ParamTypeOf(const StackDclr* dclr, const VerifyContext::Signature* sig, size_t word) {
        DeclaredType type = TypeOf(dclr);
        if((type.kind == DK_OBJECT || type.kind == DK_OBJECTS) && type.cls == instructions::DCLR_CLASS_UNSAID &&
           sig && word < sig->param_class.size() && sig->param_class[word] >= 0) {
          type.cls = sig->param_class[word];
        }
        return type;
      }

      DeclaredType ReturnTypeOf(StackMethod* m) {
        DeclaredType type;
        const std::wstring& name = m->GetReturnName();
        if(name.empty() || name[0] == L'm') {
          return type;
        }
        const bool is_array = name.back() == L'*';
        if(name[0] == L'o' && m->GetReturnClass() != instructions::DCLR_CLASS_ENUM) {
          type.kind = is_array ? DK_OBJECTS : DK_OBJECT;
          type.cls = m->GetReturnClass();
          type.term = context && m->GetReturnTypeId() > 0 ? DeclaredTerm(m->GetReturnTypeId()) : 0;
        }
        else if(is_array) {
          type = NumbersOf(ArrayKindOf(name[0]));
        }
        else {
          type.kind = DK_NUMBER;
        }
        return type;
      }

      static DeclaredType ObjectOf(long cls, int term = 0) {
        DeclaredType type;
        type.kind = DK_OBJECT;
        type.cls = cls;
        type.term = term;
        return type;
      }

      void SetType(int v, const DeclaredType& type) {
        if(verify) {
          types[v] = type;
        }
      }

      void UseType(int v, const DeclaredType& want, long ip, const wchar_t* what) {
        if(verify && (want.kind == DK_OBJECT || want.kind == DK_OBJECTS || want.kind == DK_NUMBERS || want.kind == DK_FUNCTION ||
                      want.kind == DK_NUMBER)) {
          type_uses.push_back({ v, want, ip, what, false });
        }
      }

      // Whether a value declared as one type fits where another is wanted. UNPROVEN: the
      // image does not say. Most of them are a generic's result used as its argument
      // ('names->Get(i)->Size()'): the compiler checked it, and neither the declaration
      // ("T") nor an instruction records it. Not a reason to refuse a program.
      enum Fit : uint8_t { FITS, UNPROVEN, REFUSED };

      // Type arguments (VerifyContext::Term). A method called is taken as declared with
      // a variable for each type parameter it has: what is passed, and the instance it is
      // called on, say what the variable is at least, and what its result is used as what
      // it is at most. Each at least is held to each at most (TermFits), so nothing beside
      // a call need say what it was inferred to stand for.
      typedef VerifyContext::Term Term;
      struct TermBounds { std::vector<int> least; std::vector<int> most; };
      std::unordered_map<int, TermBounds> term_bounds;
      std::unordered_set<uint64_t> terms_met;
      std::unordered_map<uint64_t, int> call_variables;
      int MakeTerm(uint8_t kind, long value, const std::vector<int>& args = std::vector<int>());
      int ParseTerm(const std::wstring& text);
      int ParseTermAt(const std::wstring& text, size_t& at, int depth = 0);
      std::vector<std::pair<int, int>> term_pairs;
      int DeclaredTerm(int type_id);
      int TermOf(const DeclaredType& type);
      int TermOfMethod(StackMethod* named, long ip);
      DeclaredType TypeOfTerm(int term);
      int ArityOf(long cls);
      int VariableAt(long ip, int parameter);
      // the type parameters in a term replaced: by the variables of an instruction, or by
      // the type arguments of an instance ('of', where not one it is given is known)
      int AtCall(int term, long ip);
      int InInstance(int term, int of);
      DeclaredType AtCall(DeclaredType type, long ip) {
        type.term = type.term ? AtCall(type.term, ip) : 0;
        return type;
      }
      DeclaredType InstanceOf(long cls, long ip);
      Fit TermFits(int have, int want);
      // what is known of a variable, for a member of it to be found
      int KnownTerm(int term);
      // whether a type parameter is one of the class whose method this is
      inline bool IsOwnParameter(long value) {
        return value >= 0 && method->GetClass() && value < (long)ArityOf(method->GetClass()->GetId());
      }
      Fit FitsClass(long have, long want);
      Fit FitsType(int value, const DeclaredType& want);
      Fit FitsFunction(StackMethod* named, const std::wstring& type);
      Fit FitsWord(const std::wstring& have, const std::wstring& want);
      Fit FieldOf(int value, long context_of, long index, DeclaredType& out);
      // where a verdict is met: false refuses the program
      bool Accept(Fit fit, long ip, const wchar_t* why) {
        return fit != REFUSED || Fail(ip, why);
      }
      std::unordered_map<int, long> new_array_class;
      long BaseClass() {
        return NamedClass(context->base_class, L"System.Base");
      }
      long ErrorClass() {
        return NamedClass(context->error_class, L"System.Error");
      }
      long NamedClass(long& id, const wchar_t* name) {
        if(id == VerifyContext::CLASS_NOT_LOOKED_UP) {
          StackClass* cls = prgm->GetClass(name);
          id = cls ? cls->GetId() : -1;
        }
        return id;
      }
      bool CheckDeclaredTypes();
      bool CheckOwnDeclarations();
      // a local's loads and stores, met after the pass: a local is typed by its
      // declaration alone, so what was stored says what a load can be
      struct LocalUse { long id; int value; long ip; };
      std::vector<LocalUse> local_loads;
      std::vector<LocalUse> local_stores;
      // Returns and the height each was reached at: every instruction's effect on
      // the stack is known, a trap's from its row (core/shared/trap_signatures.h)
      struct ReturnAt { long ip; long height; };
      std::vector<ReturnAt> returns;

      // field accesses: the receiver, and the context the instruction names
      struct ReceiverUse { int value; long context; long ip; long end; };
      // calls, to compare a receiver's class with the callee's once values have met
      struct CallUse { int receiver; long callee_cls; long ip; StackMethod* callee; };
      std::vector<CallUse> calls;

      bool IsA(long cls, long ancestor) {
        return ClassIsA(prgm, cls, ancestor);
      }
      std::vector<ReceiverUse> receivers;

      static uint8_t FactOf(uint8_t k) {
        switch(k) {
        case RK_LIT: return F_LIT;
        case RK_INT: return F_INT;
        case RK_FLOAT: return F_FLOAT;
        case RK_REF: return F_REF;
        default: return 0;
        }
      }

      // what made the value (a producer's fact, verification only)
      void Made(int v, uint8_t k, uint8_t shape = SHAPE_NONE) {
        if(verify) {
          Facts& f = facts[Find(v)];
          f.made |= FactOf(k);
          f.shape_made |= shape;
        }
      }

      void UseObject(int v) {
        if(verify) {
          Facts& f = facts[Find(v)];
          f.shape_used |= SHAPE_OBJECT;
          if(f.object_ip < 0) {
            f.object_ip = cur_ip;
          }
        }
      }

      void UseArray(int v) {
        if(verify) {
          Facts& f = facts[Find(v)];
          f.shape_used |= SHAPE_ARRAY;
          if(f.array_ip < 0) {
            f.array_ip = cur_ip;
          }
        }
      }

      // (an array of a known kind is an array: NEW_*_ARY did not say so before, and a
      // new Char[] passed where String:New takes a String was read as an object)
      void MadeArrayKind(int v, uint8_t made) {
        if(verify && made) {
          Facts& f = facts[Find(v)];
          if(ARRAY_KIND_RULES) {
            f.ary_made |= made;
          }
          f.shape_made |= SHAPE_ARRAY;
        }
      }

      void UseArrayKind(int v, uint8_t allowed) {
        if(verify && allowed && allowed != AK_ANY) {
          array_uses.push_back({ v, allowed, cur_ip });
        }
        if(ARRAY_KIND_RULES && verify && allowed && allowed != AK_ANY) {
          Facts& f = facts[Find(v)];
          f.ary_used &= allowed;
          if(f.ary_ip < 0) {
            f.ary_ip = cur_ip;
          }
        }
      }

      // entry state per instruction
      // (one arena for every instruction's entry stack: 'state_at' and 'state_size'
      // find an instruction's; a vector per instruction was an allocation each)
      std::vector<int> arena;
      std::vector<uint32_t> state_at;
      std::vector<uint32_t> state_size;
      // reused by every step and call rather than built and freed in each
      std::vector<int> work;
      std::vector<int> entry_stack;
      std::vector<SlotType> scratch_params;
      std::vector<SlotType> scratch_rtrn;
      std::vector<int> andor_state;
      // Load-time verification only: the and/or slot is reused for unrelated
      // temporaries (a select's selector, a lambda's closure), so its value meets at a
      // join even where nothing reads it any more. Meeting a literal with a closure
      // there put the literal's 'lit_ip' on a value read through as an object and
      // refused valid programs. The meets are held back until the slot's liveness is
      // known and made only where a path goes on to read it.
      struct AndOrJoin { long to; int known; int arriving; };
      // Load-time verification only: the try regions an instruction is inside, as an
      // index into 'tries' (0 is none). The interpreter keeps its handlers beside the
      // call stack and trusts the code to open and close them in pairs.
      struct TryRegion { int outer; long handler; size_t height; };
      std::vector<TryRegion> tries;
      std::vector<int> try_state;
      int cur_try = 0;
      std::vector<AndOrJoin> andor_joins;
      std::vector<std::pair<long, long> > edges;
      std::vector<bool> seen;
      std::vector<long> worklist;
      // the lowest the stack goes inside the instruction being stepped
      size_t min_height = 0;

      // locals by id
      std::vector<SlotType> locals;
      std::vector<bool> local_is_andor;

      // constraints resolved after the pass
      // 'load': the value comes from the element or field (it produces the value);
      // otherwise it goes there (a use of the value)
      struct ElemLink { int array; int value; bool load; long ip; };
      struct FieldLink { int receiver; long index; int value; bool load; long context; long ip; };
      std::vector<ElemLink> elem_links;
      // a cast's result, what was cast and to which class
      struct CastLink { int value; int of; long cls; };
      std::vector<CastLink> cast_links;
      std::vector<FieldLink> field_links;
      std::vector<SlotType> self_fields;
      std::vector<SlotType> class_fields;
      // load-time verification: a lambda's instance is its closure, laid out by the
      // captures declared for it
      std::vector<SlotType> closure_fields;

      int NewValue(uint8_t k, uint8_t e = RK_UNKNOWN, uint8_t o = ORIGIN_NONE) {
        const int id = static_cast<int>(parent.size());
        parent.push_back(id);
        kind.push_back(k);
        use.push_back(RK_UNKNOWN);
        elem.push_back(e);
        origin.push_back(o);
        deref.push_back(0);
        lit_ip.push_back(-1);
        if(verify) {
          facts.push_back(Facts());
          facts.back().made = FactOf(k);
          class_parent.push_back(id);
          claims.push_back(ClassSet());
          types.push_back(DeclaredType());
          types.back().kind = k == RK_INT || k == RK_FLOAT ? DK_NUMBER : DK_ANY;
          type_ring.push_back(id);
          tag.push_back(k == RK_UNKNOWN || k == RK_LIT ? TAG_NONE : TAG_TYPED);
          made_ip.push_back(-1);
          ring.push_back(id);
          spelled.push_back(nullptr);
          func_load_slot.push_back(-1);
        }
        return id;
      }

      int Find(int v) {
        while(parent[v] != v) {
          parent[v] = parent[parent[v]];
          v = parent[v];
        }
        return v;
      }

      // 'classes' false joins two names of one reference that may be known as
      // different classes (a cast's operand and its result)
      void Union(int a, int b, bool classes = true) {
        if(verify && classes) {
          ClassUnion(a, b);
        }
        a = Find(a);
        b = Find(b);
        if(a == b) {
          return;
        }
        parent[b] = a;
        if(verify) {
          // two rings become one
          std::swap(ring[a], ring[b]);
        }
        kind[a] = MergeKind(kind[a], kind[b]);
        use[a] = MergeKind(use[a], use[b]);
        elem[a] = MergeKind(elem[a], elem[b]);
        if(origin[a] != origin[b]) {
          origin[a] = ORIGIN_MIXED;
        }
        deref[a] |= deref[b];
        if(lit_ip[a] < 0) {
          lit_ip[a] = lit_ip[b];
        }
        if(verify) {
          Facts& fa = facts[a];
          const Facts& fb = facts[b];
          fa.made |= fb.made;
          fa.used |= fb.used;
          fa.shape_made |= fb.shape_made;
          fa.shape_used |= fb.shape_used;
          if(fa.deref_ip < 0) fa.deref_ip = fb.deref_ip;
          if(fa.object_ip < 0) fa.object_ip = fb.object_ip;
          if(fa.array_ip < 0) fa.array_ip = fb.array_ip;
          if(fa.float_ip < 0) fa.float_ip = fb.float_ip;
          if(fa.word_ip < 0) fa.word_ip = fb.word_ip;
          fa.from_self = fa.from_self || fb.from_self;
          if(fa.func_ip < 0) fa.func_ip = fb.func_ip;
          fa.ary_made |= fb.ary_made;
          fa.ary_used &= fb.ary_used;
          if(fa.ary_ip < 0) fa.ary_ip = fb.ary_ip;
          if(fa.cls_made == NO_CLASS) {
            fa.cls_made = fb.cls_made;
          }
          else if(fb.cls_made != NO_CLASS && fb.cls_made != fa.cls_made) {
            fa.cls_made = MANY_CLASSES;
          }
        }
      }

      // the value is read through as an object or array
      void MarkRef(int v) {
        v = Find(v);
        deref[v] = 1;
        if(verify && facts[v].deref_ip < 0) {
          facts[v].deref_ip = cur_ip;
        }
      }

      // a use of the value as k (and, an array, with elements e)
      void Constrain(int v, uint8_t k, uint8_t e = RK_UNKNOWN) {
        v = Find(v);
        if(k != RK_UNKNOWN) {
          use[v] = MergeKind(use[v], k);
        }
        if(e != RK_UNKNOWN) {
          elem[v] = MergeKind(elem[v], e);
        }
        if(verify) {
          Facts& f = facts[v];
          f.used |= FactOf(k);
          if(k == RK_FLOAT && f.float_ip < 0) {
            f.float_ip = cur_ip;
          }
          else if((k == RK_INT || k == RK_REF) && f.word_ip < 0) {
            f.word_ip = cur_ip;
          }
        }
      }

      // what a value is: its use when it has one, else what produced it
      uint8_t Effective(int v) {
        v = Find(v);
        const uint8_t u = use[v];
        if(u == RK_INT || u == RK_FLOAT || u == RK_REF || u == RK_CONFLICT) {
          return u;
        }
        return kind[v] == RK_LIT ? RK_INT : kind[v];
      }

      // a producer's fact about the value
      void Produce(int v, uint8_t k, uint8_t e = RK_UNKNOWN) {
        v = Find(v);
        if(k != RK_UNKNOWN) {
          kind[v] = MergeKind(kind[v], k);
        }
        if(e != RK_UNKNOWN) {
          elem[v] = MergeKind(elem[v], e);
        }
      }

      bool Fail(long ip, const std::wstring& why) {
        if(map->ok) {
          map->ok = false;
          map->error = why;
          map->error_ip = ip;
        }
        return false;
      }

      // control reaches 'to' with 'stack' and 'andor'
      bool Flow(long from, long to, const std::vector<int>& stack, int andor) {
        if(to < 0 || to >= count) {
          return Fail(from, L"a jump outside the method");
        }
        if(verify) {
          // The depth limit (see Run), before this state is kept: a copy of the stack
          // is kept for every instruction, so a method that only pushes cost memory
          // with the square of its length before the walk ended and the check after
          // it ran: 42 GB to refuse 50,000 pushes (a String literal, as obc 2026.11.3
          // compiled one), and a crafted image is as long as its author likes.
          if(stack.size() > entry_stack.size() + MAX_OPERAND_GROWTH) {
            return Fail(to, L"the operand stack grows to " + std::to_wstring(stack.size() - entry_stack.size()) +
                        L" words past the arguments, more than a call's room");
          }
          edges.push_back({ from, to });
        }
        if(!seen[to]) {
          seen[to] = true;
          state_at[to] = static_cast<uint32_t>(arena.size());
          state_size[to] = static_cast<uint32_t>(stack.size());
          arena.insert(arena.end(), stack.begin(), stack.end());
          andor_state[to] = andor;
          if(verify) {
            try_state[to] = cur_try;
          }
          worklist.push_back(to);
          return true;
        }
        if(verify && try_state[to] != cur_try) {
          return Fail(to, L"control flow joins inside different try regions");
        }
        const size_t known_size = state_size[to];
        const size_t known_at = state_at[to];
        if(known_size != stack.size()) {
          return Fail(to, L"stack heights differ where control flow joins (" +
                      std::to_wstring(known_size) + L" and " + std::to_wstring(stack.size()) + L")");
        }
        for(size_t i = 0; i < stack.size(); ++i) {
          Union(arena[known_at + i], stack[i]);
        }
        // every path carries the slot's value (Run starts it as the zero the frame
        // is entered with), so it meets like a stack word
        if(andor >= 0 && andor_state[to] >= 0) {
          if(verify) {
            andor_joins.push_back({ to, andor_state[to], andor });
          }
          else {
            Union(andor_state[to], andor);
          }
        }
        return true;
      }

      bool Pop(std::vector<int>& stack, long ip, int& v, bool consume = true) {
        if(stack.empty()) {
          return Fail(ip, L"the operand stack runs out");
        }
        v = stack.back();
        stack.pop_back();
        if(track_consumed && consume) {
          facts[v].consumed = true;
        }
        if(stack.size() < min_height) {
          min_height = stack.size();
        }
        return true;
      }

      bool PopKind(std::vector<int>& stack, long ip, uint8_t k, uint8_t e = RK_UNKNOWN) {
        int v;
        if(!Pop(stack, ip, v)) {
          return false;
        }
        Constrain(v, k, e);
        return true;
      }

      // a value read through as an array or an object: the same pop, and a non-zero
      // integer literal reaching it is refused. A reference-typed local, a return or a
      // parameter may hold an Int the program calls an object (an enum is one), so only
      // a use that reads memory through it counts.
      bool PopRef(std::vector<int>& stack, long ip, uint8_t e = RK_UNKNOWN, uint8_t allowed = AK_ANY) {
        int v;
        if(!Pop(stack, ip, v)) {
          return false;
        }
        Constrain(v, RK_REF, e);
        MarkRef(v);
        UseArray(v);
        UseArrayKind(v, allowed);
        return true;
      }

      // an array an instruction copies from, copies to or clears
      bool PopArray(std::vector<int>& stack, long ip, uint8_t allowed = AK_ANY) {
        int v;
        if(!Pop(stack, ip, v)) {
          return false;
        }
        Constrain(v, RK_REF);
        MarkRef(v);
        UseArray(v);
        UseArrayKind(v, allowed);
        return true;
      }

      // a value an instruction reads through as an object
      bool PopObject(std::vector<int>& stack, long ip) {
        int v;
        if(!Pop(stack, ip, v)) {
          return false;
        }
        Constrain(v, RK_REF);
        MarkRef(v);
        UseObject(v);
        return true;
      }

      // The receiver of a field access that is not a local's: the instance or the
      // class memory the instruction's context names. The interpreter reads the field
      // from whatever is on the stack, and the loader bounded the field's id by the
      // context it was written with.
      bool PopReceiver(std::vector<int>& stack, long ip, long context, int& receiver) {
        if(!Pop(stack, ip, receiver)) {
          return false;
        }
        MarkRef(receiver);
        if(verify) {
          // (this value's own flag: set on what LOAD_INST_MEM made and on a root
          // one of those met, so true only for a value that is the instance)
          if(facts[receiver].from_self) {
            reads_self_seen = true;
            track_consumed = false;
          }
          const StackInstr& in = instrs[ip];
          const long width = (in.GetType() == LOAD_FUNC_VAR || in.GetType() == STOR_FUNC_VAR) ? 2 : 1;
          receivers.push_back({ receiver, context, ip, in.GetOperand() + width });
          // an instance variable is read from an object, never from an array
          if(context == INST) {
            UseObject(receiver);
          }
        }
        return true;
      }

      // "o.System.String" names a class of the program; "o.Color" (an enum) and
      // "o.T" (a generic's parameter) do not. Any array is a reference.
      bool NamesObject(const std::wstring& type) {
        if(type.empty()) {
          return false;
        }
        if(type.back() == L'*') {
          return true;
        }
        return type.size() > 2 && type[0] == L'o' && type[1] == L'.' && prgm->GetClass(type.substr(2)) != nullptr;
      }

      // The class "o.System.String" or "o.Collection.Vector<T>" spells, -1 for none.
      // Only a qualified name counts: "o.T" may be a generic's parameter and a
      // program may have a class of that name too, and nothing in an image says
      // which is meant. (An enum's name is not a class's, qualified or not.)
      long QualifiedClass(const std::wstring& type) {
        if(type.size() < 3 || type[0] != L'o' || type[1] != L'.' || type.back() == L'*') {
          return -1;
        }
        const size_t generic = type.find(L'<');
        const std::wstring name = type.substr(2, generic == std::wstring::npos ? generic : generic - 2);
        if(name.find(L'.') == std::wstring::npos || name.find(L'#') != std::wstring::npos) {
          return -1;
        }
        StackClass* cls = prgm->GetClass(name);
        return cls ? cls->GetId() : -1;
      }

      // What a type's name says (NamesObject, QualifiedClass), kept by the name. A
      // program spells a few dozen types thousands of times ("o.System.String" in
      // most signatures), and each answer cut the name out of the signature and
      // looked a class up by name. Found by a hash of the characters and compared
      // in full; two names with one hash are answered without being kept.
      struct TypeFacts {
        std::wstring type;
        bool names_object = false;
        long qualified_class = -1;
      };
      std::unordered_map<size_t, TypeFacts> type_facts;
      TypeFacts unkept_type;

      const TypeFacts& FactsOfType(const wchar_t* at, size_t size) {
        size_t hash = 1469598103934665603ULL;
        for(size_t i = 0; i < size; ++i) {
          hash = (hash ^ (size_t)at[i]) * 1099511628211ULL;
        }
        std::unordered_map<size_t, TypeFacts>::iterator found = type_facts.find(hash);
        if(found != type_facts.end() && found->second.type.size() == size &&
           (size == 0 || wmemcmp(found->second.type.data(), at, size) == 0)) {
          return found->second;
        }
        TypeFacts& facts_of = found == type_facts.end() ? type_facts[hash] : unkept_type;
        facts_of.type.assign(at, size);
        facts_of.names_object = NamesObject(facts_of.type);
        facts_of.qualified_class = QualifiedClass(facts_of.type);
        return facts_of;
      }

      // A callee's parameter and return words and its signature, by the row of its
      // facts (VerifyContext::MethodRow). Each call parsed the callee's name for the
      // words and looked its signature up in a map; a library method is called
      // from hundreds of places.
      struct CalleeWords {
        bool read = false;
        std::vector<SlotType> params;
        std::vector<SlotType> rtrn;
        const VerifyContext::Signature* sig = nullptr;
      };
      std::vector<CalleeWords> callee_words;

      // The words the method being walked returns, read from its return type once
      // for the method: every RTRN of it, and the check of their heights, parsed
      // the type's name again.
      std::vector<SlotType> own_rtrn;
      bool own_rtrn_read = false;
      // and its signature, which every RTRN of it looked up in the map again
      const VerifyContext::Signature* own_signature_read = nullptr;

      const VerifyContext::Signature& OwnSignature() {
        if(!own_signature_read) {
          own_signature_read = &SignatureOf(method);
        }
        return *own_signature_read;
      }

      const std::vector<SlotType>& OwnReturnWords() {
        if(!own_rtrn_read) {
          own_rtrn_read = true;
          ReturnWords(method->GetReturnName(), method->GetReturn(), own_rtrn);
        }
        return own_rtrn;
      }

      // nullptr for a callee with no row
      const CalleeWords* WordsOf(StackMethod* callee) {
        const long row = context->MethodRow(prgm, callee);
        if(row < 0) {
          return nullptr;
        }
        if(callee_words.size() < context->methods.size()) {
          callee_words.resize(context->methods.size());
        }
        CalleeWords& words = callee_words[row];
        if(!words.read) {
          words.read = true;
          ParamWords(callee, words.params);
          ReturnWords(callee->GetReturnName(), callee->GetReturn(), words.rtrn);
          words.sig = &SignatureOf(callee);
        }
        return &words;
      }

      // which of a method's parameter words and whether its return hold objects,
      // read once from its name ("Class:Method:o.System.String*,i,m.(i,)~i,")
      const VerifyContext::Signature& SignatureOf(StackMethod* m) {
        std::unordered_map<StackMethod*, VerifyContext::Signature>::iterator found = context->signatures.find(m);
        if(found != context->signatures.end()) {
          return found->second;
        }
        VerifyContext::Signature& sig = context->signatures[m];
        const std::wstring& name = m->GetName();
        const size_t first = name.find(L':');
        const size_t second = first == std::wstring::npos ? first : name.find(L':', first + 1);
        if(second != std::wstring::npos) {
          long depth = 0;
          size_t start = second + 1;
          for(size_t i = second + 1; i < name.size(); ++i) {
            const wchar_t c = name[i];
            if(c == L'(') {
              ++depth;
            }
            else if(c == L')') {
              --depth;
            }
            else if(c == L',' && depth == 0) {
              if(i - start > 1 && name[start] == L'm' && name[start + 1] == L'.') {
                // a function value: its closure, then its id
                const std::wstring type = name.substr(start, i - start);
                sig.object_param.push_back(0);
                sig.object_param.push_back(0);
                sig.param_class.push_back(-1);
                sig.param_class.push_back(-1);
                // (the words before it, which are not function values)
                sig.param_function.resize(sig.param_class.size() - 2);
                sig.param_function.push_back(type);
                sig.param_function.push_back(type);
              }
              else {
                const TypeFacts& type = FactsOfType(name.data() + start, i - start);
                sig.object_param.push_back(type.names_object ? 1 : 0);
                sig.param_class.push_back(type.qualified_class);
              }
              start = i + 1;
            }
          }
        }
        const std::wstring& rtrn = m->GetReturnName();
        const TypeFacts& returned = FactsOfType(rtrn.data(), rtrn.size());
        sig.object_return = !(rtrn.size() > 1 && rtrn[0] == L'm' && rtrn[1] == L'.') && returned.names_object;
        sig.return_class = returned.qualified_class;
        return sig;
      }

      // a value of a declared type: a local, a field, a parameter or a return
      int NewSlotValue(const SlotType& slot) {
        const int value = NewValue(slot.kind, slot.elem);
        if(verify) {
          facts[value].shape_made = slot.shape;
          facts[value].ary_made = ARRAY_KIND_RULES ? slot.ary : 0;
          if(slot.part == 1) {
            facts[value].made = F_FUNC;
          }
          else if(slot.part == 2) {
            tag[value] = TAG_FUNC_WORD;
          }
        }
        return value;
      }

      // a value passed, returned or stored where a declaration types it
      void ConstrainSlot(int v, const SlotType& slot) {
        Constrain(v, slot.kind, slot.elem);
        if(slot.shape == SHAPE_OBJECT) {
          UseObject(v);
        }
        else if(slot.shape == SHAPE_ARRAY) {
          UseArray(v);
          UseArrayKind(v, slot.ary);
        }
      }

      // An array's sizes, one for each dimension, are popped into 'size_t indices[8]' by the
      // interpreter (ProcessNewArray and its Byte and Char forms) and by the JIT's helpers
      // (jit_common.cpp), which do not count them: a ninth wrote past that buffer. obc holds
      // 'Type->New[...]' to 8 sizes ("Array dimensions cannot exceed 8") but not an array
      // literal, which is an array of as many dimensions as it is nested deep: nine levels,
      // '[[[[[[[[[1]]]]]]]]]', compiled and ran over the buffer in silence, 100 ended in
      // "Array allocation size overflow" and 2,000 at the operand stack's limit, none of
      // which names the cause. It is refused here, by its cause, before the method can run.
      static const long MAX_ARRAY_DIMENSIONS = 8;
      bool ArrayDimensions(long ip, long dimensions) {
        if(dimensions > MAX_ARRAY_DIMENSIONS) {
          return Fail(ip, L"an array of " + std::to_wstring(dimensions) + L" dimensions is created, and an array has at most " +
                      std::to_wstring(MAX_ARRAY_DIMENSIONS) + L". An array literal nested that deep ('[[[...]]]') makes one:"
                      L" use fewer dimensions, or hold arrays in a jagged array ('Type[][]') or a class");
        }
        return true;
      }

      bool PopN(std::vector<int>& stack, long ip, long n, uint8_t k = RK_UNKNOWN) {
        for(long i = 0; i < n; ++i) {
          if(!PopKind(stack, ip, k)) {
            return false;
          }
        }
        return true;
      }

      void PushWords(std::vector<int>& stack, const std::vector<SlotType>& words) {
        for(size_t i = 0; i < words.size(); ++i) {
          stack.push_back(NewSlotValue(words[i]));
        }
      }

      bool AndOrLocal(long id) {
        return id >= 0 && id < (long)local_is_andor.size() && local_is_andor[id];
      }

      bool LocalType(long ip, long id, SlotType& out) {
        if(id < 0 || id >= (long)locals.size()) {
          // no declaration covers the word: the collector does not see what it holds,
          // and compiled code has no place for it
          if(verify && context) {
            return Fail(ip, L"a word of the frame the method does not declare");
          }
          if(verify && id >= 0) {
            out = { RK_UNKNOWN, RK_UNKNOWN };
            return true;
          }
          return Fail(ip, L"a local beyond the method's declarations (id " + std::to_wstring(id) + L")");
        }
        out = locals[id];
        return true;
      }

      // "A|B|C" holds 'name' (a trap's contexts: the methods it may stand in)
      static bool ListHolds(const wchar_t* list, const std::wstring& name) {
        const wchar_t* at = list;
        while(*at) {
          const wchar_t* end = at;
          while(*end && *end != L'|') {
            ++end;
          }
          if(static_cast<size_t>(end - at) == name.size() && name.compare(0, name.size(), at, name.size()) == 0) {
            return true;
          }
          at = *end ? end + 1 : end;
        }
        return false;
      }

      // the arrays a trap's word may be, as ArrayKind bits
      static uint8_t TrapArrays(unsigned char words) {
        using namespace trap_signatures;
        return static_cast<uint8_t>(((words & W_BYTE_ARY) ? AK_BYTE : 0) | ((words & W_CHAR_ARY) ? AK_CHAR : 0) |
                                    ((words & (W_INT_ARY | W_OBJ_ARY)) ? AK_WORD : 0) | ((words & W_FLOAT_ARY) ? AK_FLOAT : 0));
      }

      // a word a trap takes: the kind its row names (core/shared/trap_signatures.h)
      void ConstrainTrapWord(int v, const trap_signatures::Arg& arg) {
        using namespace trap_signatures;
        const unsigned char words = arg.words;
        if(words == W_ANY) {
          return;
        }
        const unsigned char arrays = W_BYTE_ARY | W_CHAR_ARY | W_INT_ARY | W_FLOAT_ARY | W_OBJ_ARY;
        const bool reference = (words & (arrays | W_OBJ)) != 0;
        if(words == W_FLOAT) {
          Constrain(v, RK_FLOAT);
        }
        else if(words == W_INT) {
          Constrain(v, RK_INT);
        }
        else if(reference && !(words & (W_INT | W_FLOAT))) {
          // the handler reads through it
          Constrain(v, RK_REF);
          MarkRef(v);
          if(!(words & W_OBJ)) {
            UseArray(v);
            UseArrayKind(v, TrapArrays(words));
          }
          else if(!(words & arrays)) {
            UseObject(v);
            if(arg.classes) {
              if(CLASS_RULES) class_reqs.push_back({ v, -1, arg.classes, cur_ip, REQ_TRAP });
            }
          }
        }
      }

      // the word a trap leaves
      int NewTrapResult(const trap_signatures::Arg& result) {
        using namespace trap_signatures;
        const int value = NewValue(RK_UNKNOWN);
        const unsigned char words = result.words;
        const unsigned char arrays = W_BYTE_ARY | W_CHAR_ARY | W_INT_ARY | W_FLOAT_ARY | W_OBJ_ARY;
        if(words == W_ANY) {
          return value;
        }
        if(words == W_FLOAT) {
          Made(value, RK_FLOAT);
          types[value].kind = DK_NUMBER;
        }
        else if(words == W_INT) {
          Made(value, RK_INT);
          types[value].kind = DK_NUMBER;
        }
        else if(!(words & (W_INT | W_FLOAT))) {
          if(!(words & W_OBJ)) {
            Made(value, RK_REF, SHAPE_ARRAY);
            types[value].kind = (words & W_OBJ_ARY) ? DK_OBJECTS : DK_NUMBERS;
            types[value].cls = (words & W_OBJ_ARY) ? (long)instructions::DCLR_CLASS_UNSAID : (long)TrapArrays(words);
            // one array named: the result is that one
            const uint8_t made = TrapArrays(words);
            if(made == AK_BYTE || made == AK_CHAR || made == AK_WORD || made == AK_FLOAT) {
              MadeArrayKind(value, made);
            }
          }
          else if(!(words & arrays)) {
            Made(value, RK_REF, SHAPE_OBJECT);
            // one class named: the result is an instance of it
            if(result.classes && !wcschr(result.classes, L'|')) {
              StackClass* cls = prgm->GetClass(result.classes);
              if(cls) {
                Claim(value, cls->GetId());
                types[value] = ObjectOf(cls->GetId());
              }
            }
          }
        }
        return value;
      }

      // Load-time verification of TRAP and TRAP_RTRN. A trap's handler pops what its
      // own id says, whatever the instruction's count is, and pushes a result or
      // not: the row is that declaration. The id is the literal just below (the
      // loader checked it is one, and no jump lands between the two).
      // Whether the TRAP_RTRN at 'ip' leaves a word: every one does but a trap the
      // table says pushes nothing. An id the table does not hold (or one that is not
      // a literal) keeps the word, as before the table was read here.
      bool TrapRtrnPushes(long ip) {
        if(ip > 0 && instrs[ip - 1].GetType() == LOAD_INT_LIT) {
          const trap_signatures::Row* row = trap_signatures::Find(instrs[ip - 1].GetInt64Operand());
          if(row && row->rtrn && !row->pushes) {
            return false;
          }
        }
        return true;
      }

      bool StepTrap(std::vector<int>& stack, long ip, bool rtrn, long count) {
        const trap_signatures::Row* row = nullptr;
        if(ip > 0 && instrs[ip - 1].GetType() == LOAD_INT_LIT) {
          row = trap_signatures::Find(instrs[ip - 1].GetInt64Operand());
        }
        if(!row) {
          return Fail(ip, L"a trap id the compiler does not write");
        }
        if(row->rtrn != rtrn) {
          return Fail(ip, std::wstring(L"trap ") + row->name + (row->rtrn ? L" is written TRAP_RTRN" : L" is written TRAP"));
        }
        if(row->count >= 0 && row->count != count) {
          return Fail(ip, std::wstring(L"trap ") + row->name + L" takes " + std::to_wstring(row->count) +
                      L" words, not " + std::to_wstring(count));
        }
        // a handler that reads its caller's frame or instance is given them by the
        // library method the directive was written in, and by no other
        if(row->instance) {
          frame_trap = true;
          track_consumed = false;
        }
        if(row->contexts && !ListHolds(row->contexts, method->GetName())) {
          return Fail(ip, std::wstring(L"trap ") + row->name + L" outside the library method whose frame it reads");
        }
        int v;
        // the id
        if(!Pop(stack, ip, v)) return false;
        if(row->count < 0) {
          // a literal array of strings: one word for each element, then the array,
          // which comes back (Loader::CheckLiteralCopy checked the shape whole)
          int array = -1;
          for(long i = 1; i < count; ++i) {
            if(!Pop(stack, ip, v)) return false;
            if(i == 1) {
              array = v;
            }
          }
          stack.push_back(array >= 0 ? array : NewTrapResult(row->result));
          return true;
        }
        int first = -1;
        for(long i = count - 2; i >= 0; --i) {
          if(!Pop(stack, ip, v)) return false;
          ConstrainTrapWord(v, row->args[i]);
          if(i == 0) {
            first = v;
          }
        }
        if(row->pushes) {
          // a literal copy hands back the array it filled
          const long long id = row->id;
          const bool copy = id == instructions::CPY_CHAR_STR_ARY || id == instructions::CPY_INT_STR_ARY ||
                            id == instructions::CPY_BOOL_STR_ARY || id == instructions::CPY_BYTE_STR_ARY ||
                            id == instructions::CPY_FLOAT_STR_ARY;
          stack.push_back(copy && first >= 0 ? first : NewTrapResult(row->result));
        }
        return true;
      }

      // LOAD_FUNC_VAR and STOR_FUNC_VAR take two words of the frame: those of a local
      // declared a function value, where the method declares the slot at all
      bool FunctionLocal(long ip, long id) {
        SlotType declared;
        if(verify && context && (!LocalType(ip, id, declared) || !LocalType(ip, id + 1, declared))) {
          return false;
        }
        if(verify && id >= 0 && id < (long)locals.size() && !AndOrLocal(id) && locals[id].part != 1) {
          return Fail(ip, L"a function value read from or stored to a local that is not one");
        }
        return true;
      }

      // A Float is not read from or stored to a local declared a reference or a
      // function value (the collector reads those words as addresses), and a
      // Float local is read and written as a Float. An Int local may hold one: the
      // temporary of an inlined 'a ? b : c' over Floats is declared Int.
      bool FloatLocal(long ip, long id, bool as_float) {
        SlotType declared;
        if(verify && context && !LocalType(ip, id, declared)) {
          return false;
        }
        if(!verify || id < 0 || id >= (long)locals.size() || AndOrLocal(id)) {
          return true;
        }
        if(as_float && (locals[id].kind == RK_REF || locals[id].part != 0)) {
          return Fail(ip, L"a Float read from or stored to a local that holds a reference");
        }
        if(!as_float && locals[id].kind == RK_FLOAT) {
          return Fail(ip, L"an integer or a reference read from or stored to a Float local");
        }
        return true;
      }

      bool Step(long ip);
      void ResolveLinks();
      bool CheckFacts();

      // the and/or slot's meets at the joins where it is read before it is written again
      void MeetLiveAndOrJoins() {
        if(andor_joins.empty()) {
          return;
        }
        // backward liveness of the slot over the edges Flow saw
        std::vector<char> live(count, 0);
        bool changed = true;
        while(changed) {
          changed = false;
          for(size_t i = edges.size(); i-- > 0; ) {
            const long from = edges[i].first;
            const long to = edges[i].second;
            const StackInstr& in = instrs[from];
            bool now;
            if(in.GetType() == LOAD_LOCL_INT_VAR && AndOrLocal(in.GetOperand())) {
              now = true;
            }
            else if((in.GetType() == STOR_LOCL_INT_VAR || in.GetType() == COPY_LOCL_INT_VAR) && AndOrLocal(in.GetOperand())) {
              now = false;
            }
            else {
              now = live[to] != 0;
              // other edges out of this instruction (a jump has two) also count
              if(!now) {
                continue;
              }
            }
            if(now && !live[from]) {
              live[from] = 1;
              changed = true;
            }
          }
        }
        for(size_t i = 0; i < andor_joins.size(); ++i) {
          if(live[andor_joins[i].to]) {
            Union(andor_joins[i].known, andor_joins[i].arriving);
          }
        }
      }

    public:
      bool CheckClassDeclarations(StackClass* cls, std::wstring& why);
      Builder(StackProgram* p, StackMethod* m, RefMap* r, bool v = false, VerifyContext* c = nullptr) :
        prgm(p), method(m), verify(v), context(c), map(r) {
        instrs = m->GetInstructions();
        count = m->GetInstructionCount();
        // (as Reset sets it: the first method of a program is walked without one)
        track_consumed = CLASS_RULES && verify;
      }

      // The same builder for another method: every table emptied, its storage kept.
      // ('layouts' is a class's declarations and stays.) A member added to this
      // class is added here, or one method's facts reach the next.
      void Reset(StackMethod* m, RefMap* r) {
        method = m;
        map = r;
        instrs = m->GetInstructions();
        count = m->GetInstructionCount();
        cur_ip = 0;
        frame_trap = false;
        reads_self_seen = false;
        own_rtrn_read = false;
        own_signature_read = nullptr;
        track_consumed = CLASS_RULES && verify;
        layout_cls = -1;
        self_values.clear();
        min_height = 0;
        parent.clear();
        kind.clear();
        use.clear();
        elem.clear();
        origin.clear();
        deref.clear();
        lit_ip.clear();
        facts.clear();
        class_parent.clear();
        claims.clear();
        types.clear();
        type_ring.clear();
        type_uses.clear();
        array_uses.clear();
        function_links.clear();
        function_calls.clear();
        local_types.clear();
        term_bounds.clear();
        terms_met.clear();
        call_variables.clear();
        class_reqs.clear();
        param_slot_class.clear();
        tag.clear();
        made_ip.clear();
        ring.clear();
        spelled.clear();
        func_load_slot.clear();
        func_uses.clear();
        dyn_args.clear();
        given_refs.clear();
        func_stores.clear();
        closure_lambda.clear();
        local_loads.clear();
        local_stores.clear();
        returns.clear();
        calls.clear();
        receivers.clear();
        arena.clear();
        state_at.clear();
        state_size.clear();
        work.clear();
        entry_stack.clear();
        scratch_params.clear();
        scratch_rtrn.clear();
        andor_state.clear();
        try_state.clear();
        tries.clear();
        andor_joins.clear();
        edges.clear();
        seen.clear();
        worklist.clear();
        locals.clear();
        local_is_andor.clear();
        elem_links.clear();
      cast_links.clear();
        field_links.clear();
        self_fields.clear();
        class_fields.clear();
        closure_fields.clear();
      }

      void Run();
    };

    inline bool Builder::Step(long ip) {
      std::vector<int>& stack = work;
      stack.assign(arena.begin() + state_at[ip], arena.begin() + state_at[ip] + state_size[ip]);
      int andor = andor_state[ip];
      StackInstr* instr = &instrs[ip];
      const long op1 = instr->GetOperand();
      const long op2 = instr->GetOperand2();
      const int entry_height = static_cast<int>(stack.size());
      bool falls_through = true;
      SlotType slot;
      int v;
      min_height = stack.size();
      cur_ip = ip;
      const int entry_andor = andor;
      const int entry_try = cur_try = verify ? try_state[ip] : 0;

      switch(instr->GetType()) {
      case LOAD_INT_LIT: {
        const int lit = NewValue(RK_LIT);
        if(instr->GetInt64Operand() != 0) {
          lit_ip[lit] = ip;
        }
        if(verify) {
          tag[lit] = TAG_LIT;
          made_ip[lit] = ip;
          types[lit].kind = instr->GetInt64Operand() ? DK_NUMBER : DK_NIL;
        }
        stack.push_back(lit);
      }
        break;

      case LOAD_CHAR_LIT:
        stack.push_back(NewValue(RK_INT));
        break;

      case NAN_INT: case INF_INT: case NEG_INF_INT:
        // a float's bits that the caller holds as an Int (Int->NaN()): the maps type
        // the word as a float, and verification takes it for either
        v = NewValue(RK_FLOAT);
        if(verify) {
          facts[v].made = 0;
        }
        stack.push_back(v);
        break;

      case LOAD_FLOAT_LIT:
      case NAN_FLOAT: case INF_FLOAT: case NEG_INF_FLOAT:
      case RAND_FLOAT:
        stack.push_back(NewValue(RK_FLOAT));
        break;

      case LOAD_LOCL_INT_VAR:
        if(!LocalType(ip, op1, slot) || !FloatLocal(ip, op1, false)) return false;
        if(AndOrLocal(op1)) {
          stack.push_back(andor);
        }
        else {
          const int value = NewSlotValue(slot);
          if(verify) {
            // A local's declaration does not say what a load is: the temporary of an
            // inlined 'a ? b : c' over objects is declared an Int. What was stored
            // does (CheckFacts), so only a reference's declaration counts here.
            if(slot.kind != RK_REF) {
              facts[value].made = 0;
            }
            local_loads.push_back({ op1, value, ip });
            if(op1 >= 0 && op1 < (long)local_types.size()) {
              types[value] = local_types[op1];
            }
            if(CLASS_RULES) {
              facts[value].load_id = op1 >= 0 ? op1 : -2;
              if(!param_slot_class.empty()) {
                Claim(value, ParamSlotClass(op1));
              }
            }
          }
          stack.push_back(value);
        }
        break;

      case STOR_LOCL_INT_VAR:
      case COPY_LOCL_INT_VAR:
        if(!LocalType(ip, op1, slot) || !FloatLocal(ip, op1, false)) return false;
        if(instr->GetType() == STOR_LOCL_INT_VAR) {
          // (kept in a local, the instance is not read yet: the inliner parks a
          // function's caller's instance in one to hand it on)
          if(!Pop(stack, ip, v, false)) return false;
        }
        else {
          if(stack.empty()) return Fail(ip, L"the operand stack runs out");
          v = stack.back();
        }
        if(AndOrLocal(op1)) {
          andor = v;
        }
        else {
          Constrain(v, slot.kind, slot.elem);
          UseArrayKind(v, slot.ary);
          if(verify) {
            local_stores.push_back({ op1, v, ip });
            if(op1 >= 0 && op1 < (long)local_types.size()) {
              UseType(v, local_types[op1], ip, L"a value stored to a local declared of another type");
            }
            const long declared = (CLASS_RULES && !param_slot_class.empty()) ? ParamSlotClass(op1) : -1;
            if(declared >= 0) {
              if(CLASS_RULES) class_reqs.push_back({ v, declared, nullptr, ip, REQ_STORE });
            }
          }
        }
        break;

      case LOAD_CLS_INST_INT_VAR: {
        int receiver;
        if(!PopReceiver(stack, ip, op2, receiver)) return false;
        const int value = NewValue(RK_UNKNOWN);
        if(verify) {
          types[value].kind = DK_PENDING;
        }
        field_links.push_back({ receiver, op1, value, true, op2, ip });
        stack.push_back(value);
      }
        break;

      case STOR_CLS_INST_INT_VAR: {
        int receiver;
        if(!PopReceiver(stack, ip, op2, receiver) || !Pop(stack, ip, v)) return false;
        field_links.push_back({ receiver, op1, v, false, op2, ip });
      }
        break;

      case COPY_CLS_INST_INT_VAR: {
        int receiver;
        if(!PopReceiver(stack, ip, op2, receiver)) return false;
        if(stack.empty()) return Fail(ip, L"the operand stack runs out");
        field_links.push_back({ receiver, op1, stack.back(), false, op2, ip });
      }
        break;

      case LOAD_FLOAT_VAR:
        if(op2 == LOCL && !FloatLocal(ip, op1, true)) return false;
        if(op2 != LOCL && !PopReceiver(stack, ip, op2, v)) return false;
        stack.push_back(NewValue(RK_FLOAT));
        break;

      case STOR_FLOAT_VAR:
        if(op2 == LOCL && !FloatLocal(ip, op1, true)) return false;
        if(op2 != LOCL && !PopReceiver(stack, ip, op2, v)) return false;
        if(!PopKind(stack, ip, RK_FLOAT)) return false;
        break;

      case COPY_FLOAT_VAR:
        if(op2 == LOCL && !FloatLocal(ip, op1, true)) return false;
        if(op2 != LOCL && !PopReceiver(stack, ip, op2, v)) return false;
        if(stack.empty()) return Fail(ip, L"the operand stack runs out");
        Constrain(stack.back(), RK_FLOAT);
        break;

      case LOAD_FUNC_VAR: {
        if(op2 != LOCL && !PopReceiver(stack, ip, op2, v)) return false;
        if(op2 == LOCL && !FunctionLocal(ip, op1)) return false;
        const int closure = NewValue(RK_REF);
        const int id = NewValue(RK_INT);
        if(verify) {
          tag[closure] = TAG_FUNC_WORD;
          types[closure].kind = DK_CLOSURE;
          facts[id].made = F_FUNC;
          if(op2 == LOCL) {
            func_load_slot[id] = op1;
            if(op1 >= 0 && op1 < (long)local_types.size()) {
              types[id] = local_types[op1];
            }
          }
          else {
            types[id].kind = DK_PENDING;
            function_links.push_back({ v, op1, id, ip, true });
          }
        }
        stack.push_back(closure);
        stack.push_back(id);
      }
        break;

      case STOR_FUNC_VAR: {
        if(op2 != LOCL && !PopReceiver(stack, ip, op2, v)) return false;
        if(op2 == LOCL && !FunctionLocal(ip, op1)) return false;
        int id;
        int closure;
        if(!Pop(stack, ip, id) || !Pop(stack, ip, closure)) return false;
        Constrain(id, RK_INT);
        Constrain(closure, RK_REF);
        UseFunction(id, closure, ip);
        if(verify && op2 == LOCL) {
          func_stores.push_back({ op1, id });
          if(op1 >= 0 && op1 < (long)local_types.size()) {
            UseType(id, local_types[op1], ip, L"a function value stored to a local of another function type");
          }
        }
        else if(verify) {
          function_links.push_back({ v, op1, id, ip, false });
        }
      }
        break;

      case LOAD_CLS_MEM:
        // class memory is not a heap object: never marked, never moved
        v = NewValue(RK_INT, RK_UNKNOWN, ORIGIN_CLS);
        if(verify) {
          facts[v].made = F_CLS;
          types[v].kind = DK_CLASS_MEMORY;
        }
        stack.push_back(v);
        break;

      case LOAD_INST_MEM:
        v = NewValue(RK_REF, RK_UNKNOWN, ORIGIN_SELF);
        if(verify) {
          tag[v] = TAG_SELF;
          facts[v].from_self = true;
          self_values.push_back(v);
          // (a lambda's instance is its closure)
          if(!method->IsLambda() && method->GetClass()) {
            ClaimNew(v, method->GetClass()->GetId());
            // (a function has none: the word is whatever its caller had, only handed on)
            if(method->IsFunction()) {
              types[v].kind = DK_NO_INSTANCE;
            }
            else {
              types[v] = InstanceOf(method->GetClass()->GetId(), -1);
            }
          }
          else {
            types[v].kind = DK_CLOSURE;
          }
        }
        stack.push_back(v);
        break;

      case LOAD_BYTE_ARY_ELM:
      case LOAD_CHAR_ARY_ELM:
        if(!PopRef(stack, ip, RK_UNKNOWN, instr->GetType() == LOAD_BYTE_ARY_ELM ? AK_BYTE : AK_CHAR) ||
           !PopN(stack, ip, op1, RK_INT)) return false;
        stack.push_back(NewValue(RK_INT));
        break;

      case LOAD_FLOAT_ARY_ELM:
        if(!PopRef(stack, ip, RK_FLOAT, AK_FLOAT) || !PopN(stack, ip, op1, RK_INT)) return false;
        stack.push_back(NewValue(RK_FLOAT));
        break;

      case LOAD_INT_ARY_ELM: {
        int array;
        if(!Pop(stack, ip, array)) return false;
        Constrain(array, RK_REF);
        MarkRef(array);
        UseArray(array);
        UseArrayKind(array, AK_WORD);
        if(!PopN(stack, ip, op1, RK_INT)) return false;
        const int value = NewValue(RK_UNKNOWN);
        if(verify) {
          types[value].kind = DK_PENDING;
        }
        elem_links.push_back({ array, value, true, ip });
        stack.push_back(value);
      }
        break;

      case STOR_BYTE_ARY_ELM:
      case STOR_CHAR_ARY_ELM:
        if(!PopRef(stack, ip, RK_UNKNOWN, instr->GetType() == STOR_BYTE_ARY_ELM ? AK_BYTE : AK_CHAR) ||
           !PopN(stack, ip, op1, RK_INT) || !PopKind(stack, ip, RK_INT)) return false;
        break;

      case STOR_FLOAT_ARY_ELM:
        if(!PopRef(stack, ip, RK_FLOAT, AK_FLOAT) || !PopN(stack, ip, op1, RK_INT) || !PopKind(stack, ip, RK_FLOAT)) return false;
        break;

      case STOR_INT_ARY_ELM: {
        int array;
        if(!Pop(stack, ip, array)) return false;
        Constrain(array, RK_REF);
        MarkRef(array);
        UseArray(array);
        UseArrayKind(array, AK_WORD);
        if(!PopN(stack, ip, op1, RK_INT) || !Pop(stack, ip, v)) return false;
        elem_links.push_back({ array, v, false, ip });
      }
        break;

      case LOAD_ARY_SIZE:
        if(!PopRef(stack, ip)) return false;
        stack.push_back(NewValue(RK_INT));
        break;

      // comparisons take references too (identity, Nil checks)
      case EQL_INT: case NEQL_INT: case LES_INT: case GTR_INT: case LES_EQL_INT: case GTR_EQL_INT:
        if(!PopN(stack, ip, 2)) return false;
        stack.push_back(NewValue(RK_INT));
        break;

      case EQL_FLOAT: case NEQL_FLOAT: case LES_FLOAT: case GTR_FLOAT: case LES_EQL_FLOAT: case GTR_EQL_FLOAT:
        if(!PopN(stack, ip, 2, RK_FLOAT)) return false;
        stack.push_back(NewValue(RK_INT));
        break;

      case AND_INT: case OR_INT: case ADD_INT: case SUB_INT: case MUL_INT: case DIV_INT: case MOD_INT:
      case BIT_AND_INT: case BIT_OR_INT: case BIT_XOR_INT: case SHL_INT: case SHR_INT:
        if(!PopN(stack, ip, 2, RK_INT)) return false;
        stack.push_back(NewValue(RK_INT));
        break;

      case BIT_NOT_INT:
        if(!PopKind(stack, ip, RK_INT)) return false;
        stack.push_back(NewValue(RK_INT));
        break;

      case ADD_FLOAT: case SUB_FLOAT: case MUL_FLOAT: case DIV_FLOAT:
      case ATAN2_FLOAT: case MOD_FLOAT: case POW_FLOAT:
        if(!PopN(stack, ip, 2, RK_FLOAT)) return false;
        stack.push_back(NewValue(RK_FLOAT));
        break;

      case FLOR_FLOAT: case CEIL_FLOAT: case TRUNC_FLOAT: case SIN_FLOAT: case COS_FLOAT: case TAN_FLOAT:
      case ASIN_FLOAT: case ACOS_FLOAT: case ATAN_FLOAT: case LOG2_FLOAT: case CBRT_FLOAT: case COSH_FLOAT:
      case SINH_FLOAT: case TANH_FLOAT: case ACOSH_FLOAT: case ASINH_FLOAT: case ATANH_FLOAT: case LOG_FLOAT:
      case ROUND_FLOAT: case EXP_FLOAT: case LOG10_FLOAT: case SQRT_FLOAT: case GAMMA_FLOAT:
        if(!PopKind(stack, ip, RK_FLOAT)) return false;
        stack.push_back(NewValue(RK_FLOAT));
        break;

      case I2F:
        if(!PopKind(stack, ip, RK_INT)) return false;
        stack.push_back(NewValue(RK_FLOAT));
        break;

      case F2I:
        if(!PopKind(stack, ip, RK_FLOAT)) return false;
        stack.push_back(NewValue(RK_INT));
        break;

      case S2I:
        if(!PopArray(stack, ip, AK_CHAR) || !PopKind(stack, ip, RK_INT)) return false;
        stack.push_back(NewValue(RK_INT));
        break;

      case S2F:
        if(!PopArray(stack, ip, AK_CHAR)) return false;
        stack.push_back(NewValue(RK_FLOAT));
        break;

      case I2S:
        if(!PopArray(stack, ip, AK_CHAR) || !PopKind(stack, ip, RK_INT) || !PopKind(stack, ip, RK_INT)) return false;
        break;

      case F2S:
        if(!PopArray(stack, ip, AK_CHAR) || !PopKind(stack, ip, RK_FLOAT)) return false;
        break;

      case MTHD_CALL:
      case MTHD_CALL_JIT: {
        StackClass* cls = prgm->GetClass(op1);
        StackMethod* callee = cls ? cls->GetMethod(op2) : nullptr;
        if(!callee) {
          return Fail(ip, L"a call to an unknown method");
        }
        // (one that is virtual is looked up when it is called: ResolveVirtualTarget)
        if(verify && !callee->IsVirtual() && callee->GetInstructionCount() < 1) {
          return Fail(ip, L"a call to a method that has no body");
        }
        // the receiver on top, then the arguments, the last one nearest it
        int receiver_value;
        // (handing the instance on to a method that is not virtual is not yet a use
        // of it: a function is called with whatever instance its caller has)
        if(!Pop(stack, ip, receiver_value, !verify || callee->IsVirtual())) return false;
        MarkRef(receiver_value);
        if(verify) {
          // (not marked as an object: a primitive array's helper function takes the
          // array as its receiver word, 'values->Size()' before it is inlined)
          calls.push_back({ receiver_value, op1, ip, callee });
          if(!callee->IsFunction()) {
            UseType(receiver_value, InstanceOf(op1, ip), ip, L"a method called on an object of another class");
          }
          // (the declarations of its parameters, by word)
          StackDclr** taken = callee->GetDeclarations();
          size_t word = 0;
          const size_t param_words = callee->GetParamCount();
          for(long i = 0; i < callee->GetNumberDeclarations() && word < param_words; ++i) {
            const size_t at = word + (taken[i]->type == FUNC_PARM ? 1 : 0);
            if(at < param_words && stack.size() + word >= param_words) {
              UseType(stack[stack.size() - param_words + at], AtCall(ParamTypeOf(taken[i], context ? &SignatureOf(callee) : nullptr, word), ip), ip, L"an argument of another type than the parameter is declared");
            }
            word += taken[i]->type == FUNC_PARM ? 2 : 1;
          }
        }
        // what the callee takes and returns, read from its name once for the
        // program, not at every call of it
        const CalleeWords* words = (verify && context) ? WordsOf(callee) : nullptr;
        if(!words) {
          ParamWords(callee, scratch_params);
          ReturnWords(callee->GetReturnName(), callee->GetReturn(), scratch_rtrn);
        }
        const std::vector<SlotType>& params = words ? words->params : scratch_params;
        const VerifyContext::Signature* sig = words ? words->sig : ((verify && context) ? &SignatureOf(callee) : nullptr);
        int function_id = -1;
        for(size_t i = params.size(); i > 0; --i) {
          if(!Pop(stack, ip, v)) return false;
          ConstrainSlot(v, params[i - 1]);
          // a function value: its id was on top, its closure is this word
          if(verify && params[i - 1].part == 1) {
            function_id = v;
          }
          else if(verify && params[i - 1].part == 2 && function_id >= 0) {
            if(sig && i - 1 < sig->param_function.size() && !sig->param_function[i - 1].empty()) {
              UseFunctionAs(function_id, v, ip, sig->param_function[i - 1]);
            }
            else {
              UseFunction(function_id, v, ip);
            }
            function_id = -1;
          }
          // the callee reads a class-typed or array parameter through
          if(sig && i - 1 < sig->object_param.size() && sig->object_param[i - 1]) {
            MarkRef(v);
          }
          if(sig && i - 1 < sig->param_class.size() && sig->param_class[i - 1] >= 0) {
            if(CLASS_RULES) class_reqs.push_back({ v, sig->param_class[i - 1], nullptr, ip, REQ_ARGUMENT });
          }
        }
        const std::vector<SlotType>& rtrn = words ? words->rtrn : scratch_rtrn;
        // a placeholder body returns without the value its type names, and the
        // caller would go on to read a word nobody pushed
        if(verify && ReturnsWithoutValue(callee)) {
          return Fail(ip, L"a call to a method whose body returns no value where its type names one");
        }
        PushWords(stack, rtrn);
        if(verify && rtrn.size() == 1) {
          types[stack.back()] = AtCall(ReturnTypeOf(callee), ip);
        }
        else if(verify && rtrn.size() == 2) {
          types[stack[stack.size() - 2]].kind = DK_CLOSURE;
          types[stack.back()].kind = DK_FUNCTION;
          types[stack.back()].func = &callee->GetReturnFunctionType();
          if(context && callee->GetReturnTypeId() > 0) {
            types[stack.back()].term = AtCall(ParseTerm(callee->GetReturnFunctionType()), ip);
          }
        }
        if(sig && rtrn.size() == 1 && sig->return_class >= 0) {
          ClaimNew(stack.back(), sig->return_class);
        }
        if(verify && rtrn.size() == 2 && rtrn[1].part == 1) {
          spelled[stack.back()] = &callee->GetReturnName();
        }
      }
        break;

      case DYN_MTHD_CALL:
      case DYN_MTHD_CALL_JIT: {
        // the func-ref's id on top, its closure below, then operand arguments
        int id;
        if(!Pop(stack, ip, id) || !Pop(stack, ip, v)) return false;
        Constrain(id, RK_INT);
        // the closure the callee runs with as its instance
        Constrain(v, RK_REF);
        MarkRef(v);
        long args = -1;
        if(verify && op1 >= 0 && op1 <= (long)stack.size()) {
          args = (long)dyn_args.size();
          dyn_args.insert(dyn_args.end(), stack.end() - op1, stack.end());
        }
        if(!PopN(stack, ip, op1)) return false;
        std::vector<SlotType>& rtrn = scratch_rtrn;
        ReturnWords(L"", (MemoryType)op2, rtrn);
        UseFunction(id, v, ip, op1, static_cast<int>(rtrn.size()), rtrn.size() == 1 && rtrn[0].kind == RK_FLOAT, args);
        PushWords(stack, rtrn);
        if(verify) {
          const int left = rtrn.empty() ? -1 : stack.back();
          for(size_t i = 0; i < rtrn.size(); ++i) {
            types[stack[stack.size() - 1 - i]].kind = i ? DK_CLOSURE : DK_PENDING;
          }
          function_calls.push_back({ id, left, args, op1, ip });
          if(rtrn.size() == 1) {
            func_uses.back().result = stack.back();
          }
        }
      }
        break;

      case JMP:
        if(op2 >= 0 && !PopKind(stack, ip, RK_INT)) return false;
        if(!Flow(ip, instr->JumpTargetIndex(), stack, andor)) return false;
        falls_through = op2 >= 0;
        break;

      case LBL:
      case END_STMTS:
      case ASYNC_MTHD_CALL:
      case THREAD_JOIN:
      case THREAD_MUTEX:
      case EXT_LIB_LOAD:
      case EXT_LIB_UNLOAD:
      case EXT_LIB_FUNC_CALL:
        break;

      case TRY_START:
        // a handler resumes with the stack as it was here (PushTryHandler)
        if(!Flow(ip, instr->JumpTargetIndex(), stack, andor)) return false;
        if(verify) {
          const TryRegion opened = { cur_try, instr->JumpTargetIndex(), stack.size() };
          size_t i = 1;
          while(i < tries.size() && (tries[i].outer != opened.outer || tries[i].handler != opened.handler || tries[i].height != opened.height)) {
            ++i;
          }
          if(i == tries.size()) {
            tries.push_back(opened);
          }
          cur_try = static_cast<int>(i);
        }
        break;

      case TRY_END:
        if(verify) {
          if(!cur_try) {
            return Fail(ip, L"the end of a try region that is not open");
          }
          cur_try = tries[cur_try].outer;
        }
        break;

      case RTRN: {
        const std::vector<SlotType>& rtrn = OwnReturnWords();
        if(verify) {
          // the handler would name a frame that is gone
          if(cur_try) {
            return Fail(ip, L"a return inside a try region");
          }
          returns.push_back({ ip, (long)stack.size() });
        }
        if(stack.size() >= rtrn.size()) {
          for(size_t i = 0; i < rtrn.size(); ++i) {
            ConstrainSlot(stack[stack.size() - rtrn.size() + i], rtrn[i]);
          }
          if(track_consumed) {
            for(size_t i = 0; i < rtrn.size(); ++i) {
              facts[stack[stack.size() - rtrn.size() + i]].consumed = true;
            }
          }
          if(verify && rtrn.size() == 2 && rtrn[1].part == 1) {
            UseFunctionAs(stack[stack.size() - 1], stack[stack.size() - 2], ip, method->GetReturnName());
          }
          if(verify && rtrn.size() == 2) {
            DeclaredType want;
            want.kind = DK_FUNCTION;
            want.func = &method->GetReturnFunctionType();
            want.term = context && method->GetReturnTypeId() > 0 ? ParseTerm(*want.func) : 0;
            UseType(stack.back(), want, ip, L"a value returned of another type than the method declares");
          }
          if(verify && rtrn.size() == 1) {
            UseType(stack.back(), ReturnTypeOf(method), ip, L"a value returned of another type than the method declares");
          }
          if(verify && context && rtrn.size() == 1) {
            const VerifyContext::Signature& own = OwnSignature();
            // the caller reads a class-typed or array result through
            if(own.object_return) {
              MarkRef(stack.back());
            }
            if(own.return_class >= 0) {
              if(CLASS_RULES) class_reqs.push_back({ stack.back(), own.return_class, nullptr, ip, REQ_RETURN });
            }
          }
        }
        falls_through = false;
      }
        break;

      case NEW_BYTE_ARY:
      case NEW_CHAR_ARY:
        if(!ArrayDimensions(ip, op1) || !PopN(stack, ip, op1, RK_INT)) return false;
        stack.push_back(NewValue(RK_REF, RK_INT));
        MadeArrayKind(stack.back(), instr->GetType() == NEW_BYTE_ARY ? AK_BYTE : AK_CHAR);
        if(verify) types[stack.back()] = NumbersOf(instr->GetType() == NEW_BYTE_ARY ? AK_BYTE : AK_CHAR);
        break;

      case NEW_INT_ARY:
        // an Int[] (GC roots phase 6): its elements are Ints
        if(!ArrayDimensions(ip, op1) || !PopN(stack, ip, op1, RK_INT)) return false;
        stack.push_back(NewValue(RK_REF, RK_INT));
        MadeArrayKind(stack.back(), AK_WORD);
        if(verify) types[stack.back()] = NumbersOf(AK_WORD);
        break;

      case NEW_OBJ_ARY:
        if(!ArrayDimensions(ip, op1) || !PopN(stack, ip, op1, RK_INT)) return false;
        stack.push_back(NewValue(RK_REF));
        MadeArrayKind(stack.back(), AK_WORD);
        if(verify) types[stack.back()].kind = DK_NEW_OBJECTS;
        break;

      case NEW_FLOAT_ARY:
        if(!ArrayDimensions(ip, op1) || !PopN(stack, ip, op1, RK_INT)) return false;
        stack.push_back(NewValue(RK_REF, RK_FLOAT));
        MadeArrayKind(stack.back(), AK_FLOAT);
        if(verify) types[stack.back()] = NumbersOf(AK_FLOAT);
        break;

      case NEW_OBJ_INST:
        v = NewValue(RK_REF);
        if(verify) {
          facts[v].shape_made = SHAPE_OBJECT;
          facts[v].cls_made = op1;
          types[v] = InstanceOf(op1, ip);
          Claim(v, op1);
        }
        stack.push_back(v);
        break;

      case NEW_FUNC_INST:
        v = NewValue(RK_REF);
        if(verify) {
          facts[v].cls_made = CLOSURE;
          types[v].kind = DK_CLOSURE;
          tag[v] = TAG_CLOSURE_NEW;
          made_ip[v] = ip;
        }
        stack.push_back(v);
        break;

      case CPY_BYTE_ARY: case CPY_CHAR_ARY: case CPY_INT_ARY: case CPY_FLOAT_ARY: {
        const InstructionType copy = instr->GetType();
        const uint8_t allowed = copy == CPY_BYTE_ARY ? AK_BYTE : copy == CPY_CHAR_ARY ? AK_CHAR :
                                copy == CPY_FLOAT_ARY ? AK_FLOAT : AK_WORD;
        // length, source offset, source, destination offset, destination
        if(!PopKind(stack, ip, RK_INT) || !PopKind(stack, ip, RK_INT) || !PopArray(stack, ip, allowed) ||
           !PopKind(stack, ip, RK_INT) || !PopArray(stack, ip, allowed)) return false;
        stack.push_back(NewValue(RK_INT));
      }
        break;

      case ZERO_BYTE_ARY: case ZERO_CHAR_ARY: case ZERO_INT_ARY: case ZERO_FLOAT_ARY: {
        const InstructionType zero = instr->GetType();
        if(!PopArray(stack, ip, zero == ZERO_BYTE_ARY ? AK_BYTE : zero == ZERO_CHAR_ARY ? AK_CHAR :
                                zero == ZERO_FLOAT_ARY ? AK_FLOAT : AK_WORD)) return false;
      }
        break;

      case OBJ_INST_CAST: {
        // the same reference comes back (or Nil)
        if(!Pop(stack, ip, v)) return false;
        Constrain(v, RK_REF);
        // the cast reads the object's class
        MarkRef(v);
        if(verify) {
          // the same reference, and from here an instance of the class the cast
          // names: the interpreter and the compiled code stop the program otherwise
          const int cast = NewValue(RK_UNKNOWN);
          Union(v, cast, false);
          Claim(cast, op1);
          types[cast] = ObjectOf(op1);
          if(context && (types[v].kind == DK_PENDING || (types[v].kind == DK_OBJECT && types[v].term))) {
            cast_links.push_back({ cast, v, op1 });
            types[cast].kind = DK_PENDING;
          }
          stack.push_back(cast);
        }
        else {
          stack.push_back(v);
        }
      }
        break;

      case OBJ_TYPE_OF:
        if(!Pop(stack, ip, v)) return false;
        Constrain(v, RK_REF);
        MarkRef(v);
        stack.push_back(NewValue(RK_INT));
        break;

      case TRAP: {
        if(verify) {
          if(!StepTrap(stack, ip, false, op1)) return false;
          break;
        }
        // the trap id and its arguments, none typed here
        if(!PopN(stack, ip, op1)) return false;
        // A TRAP pushes nothing, as the JIT models it, except where its result is
        // the method's: a trap right before the RTRN of a method that returns a
        // value (Deserializer->ReadInt is LOAD_INT_LIT id; TRAP args=1; RTRN, and
        // the trap pushes the Int). Such a method never compiles: the JIT finds
        // nothing to return. The census of the suite's traps (#1457) found every
        // value-pushing TRAP in this position and none elsewhere.
        if(ip + 1 < count && instrs[ip + 1].GetType() == RTRN) {
          const std::vector<SlotType>& rtrn = OwnReturnWords();
          while(stack.size() < rtrn.size()) {
            stack.push_back(NewValue(RK_UNKNOWN));
          }
        }
      }
        break;

      case TRAP_RTRN:
        if(verify) {
          if(!StepTrap(stack, ip, true, op1)) return false;
          break;
        }
        // one word back, typed by its uses (the JIT models it the same way)
        if(!PopN(stack, ip, op1)) return false;
        // except the one trap written TRAP_RTRN whose handler pushes nothing
        // (LOAD_CLS_BY_INST stores its result in the frame: trap_signatures.h, and
        // StepTrap above). A word pushed for it here left every height after it in
        // System.Base:GetClass one above the verifier's and the interpreter's.
        if(TrapRtrnPushes(ip)) {
          stack.push_back(NewValue(RK_UNKNOWN));
        }
        break;

      case SWAP_INT: {
        if(stack.size() < 2) return Fail(ip, L"the operand stack runs out");
        std::swap(stack[stack.size() - 1], stack[stack.size() - 2]);
      }
        break;

      case POP_INT:
        if(!Pop(stack, ip, v, false)) return false;
        break;

      case POP_FLOAT:
        if(!PopKind(stack, ip, RK_FLOAT)) return false;
        break;

      case THREAD_SLEEP:
        if(!PopKind(stack, ip, RK_INT)) return false;
        break;

      case CRITICAL_START:
      case CRITICAL_END:
        if(!PopObject(stack, ip)) return false;
        break;

      case JMP_TABLE: {
        if(!PopKind(stack, ip, RK_INT)) return false;
        const long range = op2;
        if(range < 0 || ip + range >= count) {
          return Fail(ip, L"a select table that runs past the method");
        }
        for(long i = 1; i <= range; ++i) {
          if(!Flow(ip, instrs[ip + i].JumpTargetIndex(), stack, andor)) return false;
        }
        if(!Flow(ip, instr->JumpDefaultTargetIndex(), stack, andor)) return false;
        falls_through = false;
      }
        break;

      default:
        return Fail(ip, L"an instruction the map does not model (type " + std::to_wstring(instr->GetType()) + L")");
      }

      // An instruction that collects does so with its inputs popped (an array's
      // dimensions, a call's receiver and arguments) or not yet popped (a new
      // object): the collector accepts any height from this one to the entry's
      map->pops[ip] = entry_height - static_cast<int>(min_height);

      // An error anywhere in a region resumes at its handler with the words that were
      // on the stack when it opened, and with whatever the and/or slot holds by then.
      for(int region = entry_try; region; region = tries[region].outer) {
        if(min_height < tries[region].height) {
          return Fail(ip, L"a try region that takes what was on the stack before it");
        }
        if(andor != entry_andor && andor >= 0 && andor_state[tries[region].handler] >= 0) {
          andor_joins.push_back({ tries[region].handler, andor_state[tries[region].handler], andor });
        }
      }

      if(falls_through) {
        return Flow(ip, ip + 1, stack, andor);
      }
      return true;
    }

    inline void Builder::ResolveLinks() {
      // field kinds come from the receiver's declarations, when the receiver is
      // known to be this frame's self or class memory
      for(size_t pass = 0; pass < 8; ++pass) {
        bool changed = false;
        for(size_t i = 0; i < field_links.size(); ++i) {
          const FieldLink& link = field_links[i];
          const int r = Find(link.receiver);
          const std::vector<SlotType>* fields = nullptr;
          if(origin[r] == ORIGIN_SELF && !method->IsLambda()) {
            fields = &self_fields;
          }
          else if(origin[r] == ORIGIN_CLS) {
            fields = &class_fields;
          }
          if(fields && link.index >= 0 && link.index < (long)fields->size()) {
            const int value = Find(link.value);
            const uint8_t before_kind = kind[value];
            const uint8_t before_use = use[value];
            const uint8_t before_elem = elem[value];
            if(link.load) {
              Produce(value, (*fields)[link.index].kind, (*fields)[link.index].elem);
              if(verify && fields == &self_fields) {
                Made(value, (*fields)[link.index].kind, (*fields)[link.index].shape);
                MadeArrayKind(value, (*fields)[link.index].ary);
              }
            }
            else {
              Constrain(value, (*fields)[link.index].kind, (*fields)[link.index].elem);
              if(fields == &self_fields) {
                UseArrayKind(value, (*fields)[link.index].ary);
              }
            }
            const int now = Find(value);
            changed |= kind[now] != before_kind || use[now] != before_use || elem[now] != before_elem;
          }
        }
        for(size_t i = 0; i < elem_links.size(); ++i) {
          const int array = Find(elem_links[i].array);
          const int value = Find(elem_links[i].value);
          const uint8_t ek = elem[array];
          const uint8_t vk = Effective(value);
          if((ek == RK_INT || ek == RK_FLOAT || ek == RK_REF) && vk != ek) {
            const uint8_t before = elem_links[i].load ? kind[value] : use[value];
            if(elem_links[i].load) {
              Produce(value, ek);
            }
            else {
              Constrain(value, ek);
            }
            changed |= (elem_links[i].load ? kind[Find(value)] : use[Find(value)]) != before;
          }
          else if(ek == RK_UNKNOWN && (vk == RK_INT || vk == RK_FLOAT || vk == RK_REF)) {
            elem[array] = vk;
            changed = true;
          }
        }
        if(!changed) {
          break;
        }
      }
    }

    // Load-time verification: each value's makers against its uses, once every path
    // has been walked and the values that meet have been joined. False refuses the
    // method.
    inline bool Builder::CheckFacts() {
      // what a lambda loads from its closure is what the capture was declared as
      if(method->IsLambda()) {
        for(size_t i = 0; i < field_links.size(); ++i) {
          const FieldLink& link = field_links[i];
          if(link.load && origin[Find(link.receiver)] == ORIGIN_SELF && link.index >= 0 && link.index < (long)closure_fields.size()) {
            Made(link.value, closure_fields[link.index].kind, closure_fields[link.index].shape);
            MadeArrayKind(link.value, closure_fields[link.index].ary);
          }
        }
      }

      for(size_t i = 0; i < parent.size(); ++i) {
        const int v = static_cast<int>(i);
        if(Find(v) != v) {
          continue;
        }
        const Facts& f = facts[v];
        // arithmetic, a comparison or a float is not an address
        if(deref[v] && (f.made & (F_INT | F_FLOAT | F_FUNC))) {
          return Fail(f.deref_ip, L"a number used as a reference");
        }
        if(f.func_ip >= 0 && (f.made & (F_INT | F_FLOAT | F_REF | F_CLS))) {
          return Fail(f.func_ip, L"a number or a reference used as a function value");
        }
        if((f.made & F_FLOAT) && (f.used & (F_INT | F_REF))) {
          return Fail(f.word_ip, L"a float used as an integer or a reference");
        }
        // (an integer literal may be: the zero an inlined 'try' leaves for a Float)
        if((f.made & (F_INT | F_REF | F_CLS | F_FUNC)) && (f.used & F_FLOAT)) {
          return Fail(f.float_ip, L"an integer or a reference used as a float");
        }
        if((f.shape_made & SHAPE_OBJECT) && (f.shape_used & SHAPE_ARRAY)) {
          return Fail(f.array_ip, L"an object used as an array");
        }
        if((f.shape_made & SHAPE_ARRAY) && (f.shape_used & SHAPE_OBJECT)) {
          return Fail(f.object_ip, L"an array used as an object");
        }
        if(f.ary_made & ~f.ary_used) {
          return Fail(f.ary_ip, L"an array of one element type used as an array of another");
        }
        if((f.made & F_CLS) && (f.shape_used || (f.used & F_REF))) {
          return Fail(f.array_ip >= 0 ? f.array_ip : (f.object_ip >= 0 ? f.object_ip : f.word_ip),
                      L"class memory used as an object or an array");
        }
      }

      // The caller goes on with the stack it had, less the arguments, plus the words
      // the method's return type names: nothing else tells it what the method left.
      // A return at another height shifts every word the caller reads afterwards.
      // (A body that is a lone RTRN is a compiler intrinsic's placeholder --
      // System.Base:Try -- which nothing calls: MTHD_CALL refuses a call to one,
      // and a virtual call cannot resolve to one, StackInterpreter::ResolveVirtualTarget.)
      if(count > 1) {
        const std::vector<SlotType>& rtrn = OwnReturnWords();
        for(size_t i = 0; i < returns.size(); ++i) {
          if(returns[i].height != (long)rtrn.size()) {
            return Fail(returns[i].ip, L"a return with " + std::to_wstring(returns[i].height) +
                        L" words on the operand stack where the method returns " + std::to_wstring(rtrn.size()));
          }
        }
      }

      if(!CheckFunctions()) {
        return false;
      }

      // What a new closure is given for a capture is what the lambda declares there, and
      // what is stored in a field of the method's own class what the class declares: the
      // collector reads both by those declarations. A number it takes for a reference, or
      // an array it walks as an object, crashed it (found by the mutation campaign: a
      // declared type changed, or the id of the lambda). A reference given for a number
      // is left alone: nothing may read through one that is loaded from there (above).
      for(size_t i = 0; i < field_links.size(); ++i) {
        const FieldLink& link = field_links[i];
        if(link.load) {
          continue;
        }
        const int r = Find(link.receiver);
        std::vector<SlotType> captures;
        const std::vector<SlotType>* layout = nullptr;
        const wchar_t* why = L"a field given another kind of value than the class declares";
        if(facts[r].cls_made == CLOSURE) {
          std::unordered_map<int, StackMethod*>::iterator made_for = closure_lambda.find(r);
          if(made_for == closure_lambda.end() || !made_for->second || !made_for->second->GetClass()) {
            continue;
          }
          const std::pair<int, StackDclr**> dclrs =
            made_for->second->GetClass()->GetClosureDeclarations(static_cast<int>(made_for->second->GetId()));
          DclrLayout(dclrs.second, dclrs.first, captures);
          layout = &captures;
          why = L"a captured variable given another kind of value than the lambda declares";
        }
        else if(origin[r] == ORIGIN_SELF && !method->IsLambda()) {
          layout = &self_fields;
        }
        else if(origin[r] == ORIGIN_CLS) {
          layout = &class_fields;
        }
        if(!layout || link.index < 0 || link.index >= (long)layout->size() || (*layout)[link.index].kind != RK_REF || (*layout)[link.index].part) {
          continue;
        }
        if(!GiveRef(link.value, link.ip, (*layout)[link.index], why)) {
          return false;
        }
      }

      // The class of what each local holds, where every store to it is of one class (Nil
      // aside), and a field read through an object of a known class: a word the class
      // declares a number is not read through. (A field's index is the same in every class
      // that inherits it.)
      slot_classes.clear();
      if(CLASS_RULES && context) {
        for(size_t i = 0; i < local_stores.size(); ++i) {
          const LocalUse& st = local_stores[i];
          if(st.id < 0 || st.id > 0xffff) {
            continue;
          }
          if(tag[st.value] == TAG_LIT && made_ip[st.value] >= 0 && instrs[made_ip[st.value]].GetInt64Operand() == 0) {
            continue;
          }
          if(st.id >= (long)slot_classes.size()) {
            slot_classes.resize(st.id + 1);
          }
          ClassSet known;
          ClassesOf(st.value, known);
          if(known.n == 1) {
            slot_classes[st.id].Add(known.ids[0]);
          }
          else {
            slot_classes[st.id].n = 0;
            slot_classes[st.id].mixed = true;
          }
        }
        for(size_t i = 0; i < field_links.size(); ++i) {
          const FieldLink& link = field_links[i];
          if(!link.load || !deref[Find(link.value)] || link.context == CLS) {
            continue;
          }
          const long cls = StaticClass(link.receiver);
          if(cls < 0 || IsInterface(cls)) {
            continue;
          }
          const std::vector<SlotType>& layout = LayoutOf(cls);
          if(link.index >= 0 && link.index < (long)layout.size() && !layout[link.index].part &&
             (layout[link.index].kind == RK_INT || layout[link.index].kind == RK_FLOAT)) {
            return Fail(link.ip, L"a field its class declares a number used as a reference");
          }
        }
      }

      // a field's receiver is what its context says: class memory for CLS (class
      // memory read as an instance was refused above: the loader bounded the id
      // by the context)
      for(size_t i = 0; i < receivers.size(); ++i) {
        const Facts& f = facts[Find(receivers[i].value)];
        if(receivers[i].context == CLS) {
          if(f.made != F_CLS) {
            return Fail(receivers[i].ip, L"a class variable read from something other than class memory");
          }
        }
        else {
          const int r = Find(receivers[i].value);
          // a lambda's own instance is its closure: the captures and no more
          if(f.cls_made == NO_CLASS && origin[r] == ORIGIN_SELF && method->IsLambda() &&
             receivers[i].end > (long)closure_fields.size()) {
            return Fail(receivers[i].ip, L"a captured variable beyond the lambda's closure");
          }
          // An object NEW_OBJ_INST just made, and the method's own instance, hold
          // their class's fields and no more (the loader bounded the id by the
          // largest object of any class), each of the kind the class declares: a
          // Float is not read from an Int's or a reference's word, nor a function
          // value from anything else. (Any other reference may be an instance of
          // a class below its static type: see ClassSet.)
          long cls = f.cls_made;
          if(cls == CLOSURE) {
            // a new closure: no word past the bytes it was made with, and each
            // capture as the lambda it was made for declares it
            const InstructionType access = instrs[receivers[i].ip].GetType();
            const bool as_float = access == LOAD_FLOAT_VAR || access == STOR_FLOAT_VAR || access == COPY_FLOAT_VAR;
            const bool as_func = access == LOAD_FUNC_VAR || access == STOR_FUNC_VAR;
            const long index = instrs[receivers[i].ip].GetOperand();
            int member = r;
            do {
              if(tag[member] == TAG_CLOSURE_NEW && receivers[i].end * (long)sizeof(size_t) > instrs[made_ip[member]].GetOperand()) {
                return Fail(receivers[i].ip, L"a captured variable beyond the closure");
              }
              member = ring[member];
            } while(member != r);
            std::unordered_map<int, StackMethod*>::iterator made_for = closure_lambda.find(r);
            if(made_for != closure_lambda.end() && made_for->second && made_for->second->GetClass()) {
              const std::pair<int, StackDclr**> captures =
                made_for->second->GetClass()->GetClosureDeclarations(static_cast<int>(made_for->second->GetId()));
              std::vector<SlotType> layout;
              DclrLayout(captures.second, captures.first, layout);
              if(index < 0 || receivers[i].end > (long)layout.size()) {
                return Fail(receivers[i].ip, L"a captured variable beyond the lambda's closure");
              }
              if(as_float != (layout[index].kind == RK_FLOAT) || (as_func && layout[index].part != 1)) {
                return Fail(receivers[i].ip, L"a captured variable stored as another kind than the lambda declares");
              }
            }
          }
          if(cls == NO_CLASS && origin[r] == ORIGIN_SELF && !method->IsLambda() && method->GetClass()) {
            cls = method->GetClass()->GetId();
          }
          StackClass* known = cls >= 0 ? prgm->GetClass(cls) : nullptr;
          if(known) {
            if(receivers[i].end * (long)sizeof(size_t) > known->GetInstanceMemorySize()) {
              return Fail(receivers[i].ip, L"an instance variable beyond the object's class");
            }
            const InstructionType access = instrs[receivers[i].ip].GetType();
            const bool as_float = access == LOAD_FLOAT_VAR || access == STOR_FLOAT_VAR || access == COPY_FLOAT_VAR;
            const bool as_func = access == LOAD_FUNC_VAR || access == STOR_FUNC_VAR;
            const long index = instrs[receivers[i].ip].GetOperand();
            if(CLASS_RULES) {
              const std::vector<SlotType>& layout = LayoutOf(cls);
              if(index >= 0 && index < (long)layout.size() &&
                 (as_float != (layout[index].kind == RK_FLOAT) || (as_func && layout[index].part != 1))) {
                return Fail(receivers[i].ip, L"an instance variable read as another kind than its class declares");
              }
            }
            // The word a generic instance holds its type arguments in is the VM's: no
            // program can name it, so no code the compiler writes reads or writes it.
            // (A class below the one that declares it has it at the same index.)
            const long types_slot = known->GetTypesSlot();
            if(types_slot > -1 && types_slot >= index && types_slot < receivers[i].end) {
              return Fail(receivers[i].ip, L"the word an instance holds its type arguments in read or written");
            }
          }
          else if(CLASS_RULES && context && cls != CLOSURE) {
            // any other reference whose static class is spelled: no field past the
            // largest object of that class's family
            const long claimed = StaticClass(receivers[i].value);
            if(claimed >= 0 && !IsInterface(claimed) && receivers[i].end * (INT64_VALUE)sizeof(size_t) > FamilySize(claimed)) {
              return Fail(receivers[i].ip, L"an instance variable beyond every class the object can be");
            }
            // nor the word that class's instances, and those of every class below it,
            // hold their type arguments in
            StackClass* spelled = claimed >= 0 && !IsInterface(claimed) ? prgm->GetClass(claimed) : nullptr;
            const long types_slot = spelled ? spelled->GetTypesSlot() : -1;
            if(types_slot > -1 && types_slot >= instrs[receivers[i].ip].GetOperand() && types_slot < receivers[i].end) {
              return Fail(receivers[i].ip, L"the word an instance holds its type arguments in read or written");
            }
          }
        }
      }

      // a new object is the receiver only of its own class's methods, or of those
      // of a class it inherits from or an interface it implements
      for(size_t i = 0; i < calls.size(); ++i) {
        const Facts& f = facts[Find(calls[i].receiver)];
        if(f.cls_made >= 0 && f.made == F_REF && !IsA(f.cls_made, calls[i].callee_cls)) {
          return Fail(calls[i].ip, L"a method called on a new object of another class");
        }
        if(f.cls_made == CLOSURE && f.made == F_REF) {
          return Fail(calls[i].ip, L"a method called on a closure");
        }
      }
      if(!CheckClasses()) {
        return false;
      }

      // A local is typed by its declaration, so a load starts a new value: what
      // was stored is met with what the loads are used as here. An enum is an Int
      // in a reference-typed local, so a number may be stored; it may not then be
      // read through.
      if(!local_loads.empty() && !local_stores.empty()) {
        struct LocalFacts { uint8_t made = 0; uint8_t shape_made = 0; long number_ip = -1; };
        size_t slots = locals.size();
        for(size_t i = 0; i < local_stores.size(); ++i) {
          if(local_stores[i].id >= (long)slots) {
            slots = (size_t)local_stores[i].id + 1;
          }
        }
        std::vector<LocalFacts> stored(slots);
        for(size_t i = 0; i < local_stores.size(); ++i) {
          const LocalUse& st = local_stores[i];
          if(st.id < 0 || st.id >= (long)stored.size()) {
            continue;
          }
          const int v = Find(st.value);
          LocalFacts& lf = stored[st.id];
          lf.made |= facts[v].made;
          lf.shape_made |= facts[v].shape_made;
          if(lf.number_ip < 0 && (lit_ip[v] >= 0 || (facts[v].made & (F_INT | F_FLOAT | F_CLS)))) {
            lf.number_ip = st.ip;
          }
        }
        // one local copied to another carries what it holds: 'b := a' where a number
        // was stored to a. A value is a load of the locals listed for it.
        std::vector<std::pair<int, long> > loaded;
        loaded.reserve(local_loads.size());
        for(size_t i = 0; i < local_loads.size(); ++i) {
          if(local_loads[i].id >= 0 && local_loads[i].id < (long)stored.size()) {
            loaded.push_back(std::make_pair(Find(local_loads[i].value), local_loads[i].id));
          }
        }
        std::sort(loaded.begin(), loaded.end());
        for(bool changed = true; changed; ) {
          changed = false;
          for(size_t i = 0; i < local_stores.size(); ++i) {
            const LocalUse& st = local_stores[i];
            if(st.id < 0 || st.id >= (long)stored.size()) {
              continue;
            }
            LocalFacts& to = stored[st.id];
            const int v = Find(st.value);
            for(std::vector<std::pair<int, long> >::const_iterator from = std::lower_bound(loaded.begin(), loaded.end(), std::make_pair(v, -1L));
                from != loaded.end() && from->first == v; ++from) {
              const LocalFacts& source = stored[from->second];
              if(to.number_ip < 0 && source.number_ip >= 0) {
                to.number_ip = st.ip;
                changed = true;
              }
              if((to.shape_made | source.shape_made) != to.shape_made) {
                to.shape_made |= source.shape_made;
                changed = true;
              }
            }
          }
        }
        // a local given for a declared reference (above): one that holds a number or is
        // declared one, or an array of another kind. Both declarations are the program's
        // own, and of one variable, so arrays are told apart here whatever
        // ARRAY_KIND_RULES says (a Byte[] captured as a Float[] is read eight times past
        // its end, and an Int[] taken for an array of objects has its numbers marked).
        for(size_t i = 0; i < given_refs.size(); ++i) {
          const GivenRef& given = given_refs[i];
          const int given_value = Find(given.value);
          for(std::vector<std::pair<int, long> >::const_iterator from =
                std::lower_bound(loaded.begin(), loaded.end(), std::make_pair(given_value, -1L));
              from != loaded.end() && from->first == given_value; ++from) {
            bool fits = stored[from->second].number_ip < 0;
            if(fits && from->second < (long)locals.size()) {
              const SlotType& local = locals[from->second];
              fits = local.kind != RK_INT && local.kind != RK_FLOAT && local.part == given.declared.part &&
                (!local.ary || !given.declared.ary || (local.ary == given.declared.ary && local.elem == given.declared.elem));
            }
            if(!fits) {
              return Fail(given.ip, given.why);
            }
          }
        }
        for(size_t i = 0; i < local_loads.size(); ++i) {
          const LocalUse& ld = local_loads[i];
          if(ld.id < 0 || ld.id >= (long)stored.size()) {
            continue;
          }
          const int v = Find(ld.value);
          const LocalFacts& lf = stored[ld.id];
          if(deref[v] && lf.number_ip >= 0) {
            return Fail(lf.number_ip, L"a number stored to a local that is used as a reference");
          }
          if((lf.shape_made & SHAPE_OBJECT) && (facts[v].shape_used & SHAPE_ARRAY)) {
            return Fail(facts[v].array_ip, L"an object used as an array");
          }
          if((lf.shape_made & SHAPE_ARRAY) && (facts[v].shape_used & SHAPE_OBJECT)) {
            return Fail(facts[v].object_ip, L"an array used as an object");
          }
        }
      }
      return true;
    }

    // Load-time verification: a method a function value names against the call or the
    // function type it is used with, word by word. The counts agree already; here a
    // number is not given for a parameter the method reads through, nor returned for a
    // result the caller does, nor an object of another class. (The id of one lambda put
    // in place of another's did all three, found by the mutation campaign.) A number
    // taken from a reference does no harm and is left alone.
    inline bool Builder::FitsFunctionType(const FuncUse& use, StackMethod* named) {
      if(!context) {
        return true;
      }
      const CalleeWords* words = WordsOf(named);
      if(!words || !words->sig) {
        return true;
      }
      const VerifyContext::Signature& sig = *words->sig;
      const std::wstring& rtrn = named->GetReturnName();
      const bool returns_number = rtrn.size() == 1 && rtrn[0] != L'n';
      if(use.args >= 0) {
        for(size_t i = 0; i < words->params.size() && (long)i < use.words; ++i) {
          const int value = dyn_args[use.args + i];
          if(i < sig.object_param.size() && sig.object_param[i]) {
            if(words->params[i].kind == RK_REF &&
               !GiveRef(value, use.ip, words->params[i], L"an argument of another kind than the function value's method takes")) {
              return false;
            }
            MarkRef(value);
          }
          if(words->params[i].part == 1 && i > 0 && i < sig.param_function.size() && !sig.param_function[i].empty()) {
            UseFunctionAs(value, dyn_args[use.args + i - 1], use.ip, sig.param_function[i]);
          }
          if(CLASS_RULES && i < sig.param_class.size() && sig.param_class[i] >= 0) {
            class_reqs.push_back({ value, sig.param_class[i], nullptr, use.ip, REQ_ARGUMENT });
          }
        }
        if(returns_number && use.result >= 0 && deref[Find(use.result)]) {
          return Fail(use.ip, L"a function value whose method returns a number the caller uses as a reference");
        }
        if(CLASS_RULES && use.result >= 0) {
          Claim(use.result, sig.return_class);
        }
      }
      if(use.type) {
        // "m.(i,o.System.String,)~i"
        const std::wstring& type = *use.type;
        long depth = 1;
        size_t start = 3;
        size_t word = 0;
        size_t at = 3;
        for(; at < type.size() && depth > 0; ++at) {
          const wchar_t c = type[at];
          if(c == L'(') {
            ++depth;
          }
          else if(c == L')') {
            --depth;
          }
          else if(c == L',' && depth == 1) {
            if(at - start > 1 && type[start] == L'm' && type[start + 1] == L'.') {
              word += 2;
            }
            else {
              const TypeFacts& given = FactsOfType(type.data() + start, at - start);
              if(word < sig.object_param.size() && sig.object_param[word] &&
                 (at - start == 1 || (CLASS_RULES && given.qualified_class >= 0 && sig.param_class[word] >= 0 &&
                                      !Related(given.qualified_class, sig.param_class[word])))) {
                return Fail(use.ip, L"a function value whose method takes another kind of argument than its type's");
              }
              ++word;
            }
            start = at + 1;
          }
        }
        if(at < type.size() && type[at] == L'~') {
          const TypeFacts& wanted = FactsOfType(type.data() + at + 1, type.size() - at - 1);
          if(wanted.names_object && !(type.size() > at + 2 && type[at + 1] == L'm' && type[at + 2] == L'.') &&
             (returns_number || (CLASS_RULES && wanted.qualified_class >= 0 && sig.return_class >= 0 &&
                                 !Related(wanted.qualified_class, sig.return_class)))) {
            return Fail(use.ip, L"a function value whose method returns another kind of value than its type's");
          }
        }
      }
      return true;
    }

    // the same for a call through a value whose function type is spelled
    inline bool Builder::FitsSpelledType(const FuncUse& use, const std::wstring& type) {
      long depth = 1;
      size_t start = 3;
      size_t word = 0;
      size_t at = 3;
      for(; at < type.size() && depth > 0; ++at) {
        const wchar_t c = type[at];
        if(c == L'(') {
          ++depth;
        }
        else if(c == L')') {
          --depth;
        }
        else if(c == L',' && depth == 1) {
          if(at - start > 1 && type[start] == L'm' && type[start + 1] == L'.') {
            word += 2;
          }
          else {
            const TypeFacts& taken = FactsOfType(type.data() + start, at - start);
            const long cls = taken.qualified_class;
            const int value = dyn_args[use.args + word];
            if(taken.names_object) {
              if(!GiveRef(value, use.ip, { RK_REF, RK_UNKNOWN }, L"an argument of another kind than the function value's method takes")) {
                return false;
              }
              MarkRef(value);
            }
            if(CLASS_RULES && cls >= 0) {
              class_reqs.push_back({ value, cls, nullptr, use.ip, REQ_ARGUMENT });
            }
            ++word;
          }
          start = at + 1;
        }
      }
      if(use.result >= 0 && at < type.size() && type[at] == L'~') {
        Claim(use.result, FactsOfType(type.data() + at + 1, type.size() - at - 1).qualified_class);
      }
      return true;
    }

    // a compiler intrinsic's placeholder: a body that is a lone RTRN, whatever its type
    inline bool Builder::ReturnsWithoutValue(StackMethod* m) {
      return m->GetReturnName() != L"n" && m->GetInstructionCount() == 1 && m->GetInstruction(0)->GetType() == RTRN;
    }

    // Load-time verification: every use of two words as a function value against
    // the methods its id may name. An id's sources are the literals it has met on
    // the stack, a spelled function type (a parameter, a call's result), and, for
    // a load of a local, what was stored to that local anywhere in the method (a
    // function-typed variable has one declared type, so every store fits it).
    inline bool Builder::CheckFunctions() {
      if(func_uses.empty()) {
        return true;
      }
      std::sort(func_stores.begin(), func_stores.end(),
                [](const FuncStore& a, const FuncStore& b) { return a.slot < b.slot; });
      std::vector<int> pending;
      std::vector<long> slots_seen;
      for(size_t u = 0; u < func_uses.size(); ++u) {
        // (a copy: a function value given to a function value's method is one more use)
        const FuncUse use = func_uses[u];
        // the lambda a new closure is paired with, where the id is one literal
        StackMethod* paired = nullptr;
        bool one_literal = true;
        pending.assign(1, Find(use.id));
        slots_seen.clear();
        bool direct = true;
        for(size_t next = 0; next < pending.size(); ++next) {
          const int root = pending[next];
          int member = root;
          do {
            if(tag[member] == TAG_LIT && made_ip[member] >= 0 && instrs[made_ip[member]].GetInt64Operand() != 0) {
              // (the literal zero is the Nil function value: a call through it is
              // the runtime's Nil error)
              StackMethod* named = FunctionOf(instrs[made_ip[member]].GetInt64Operand());
              if(!named) {
                return Fail(made_ip[member], L"a function value that names no method");
              }
              // (as a direct call of one is refused: MTHD_CALL)
              if(ReturnsWithoutValue(named)) {
                return Fail(made_ip[member], L"a function value whose method returns no value where its type names one");
              }
              if(use.words >= 0) {
                std::vector<SlotType> rtrn;
                ReturnWords(named->GetReturnName(), named->GetReturn(), rtrn);
                if(named->GetParamCount() != use.words || static_cast<int>(rtrn.size()) != use.rtrn_words ||
                   (rtrn.size() == 1 && (rtrn[0].kind == RK_FLOAT) != use.rtrn_float)) {
                  return Fail(use.ip, L"a function value used with other parameters or another return than its method's");
                }
                if(!FitsFunctionType(use, named)) {
                  return false;
                }
              }
              if(direct) {
                if(paired && paired != named) {
                  one_literal = false;
                }
                paired = named;
              }
            }
            else if(spelled[member] && use.words >= 0) {
              long words;
              int rtrn_words;
              bool rtrn_float;
              if(ParseFunctionType(*spelled[member], words, rtrn_words, rtrn_float) &&
                 (words != use.words || rtrn_words != use.rtrn_words || (rtrn_words == 1 && rtrn_float != use.rtrn_float))) {
                return Fail(use.ip, L"a function value used with other parameters or another return than its type's");
              }
              if(use.args >= 0 && !FitsSpelledType(use, *spelled[member])) {
                return false;
              }
            }
            const long slot = func_load_slot[member];
            if(slot >= 0 && std::find(slots_seen.begin(), slots_seen.end(), slot) == slots_seen.end()) {
              slots_seen.push_back(slot);
              FuncStore key = { slot, 0 };
              for(std::vector<FuncStore>::const_iterator st = std::lower_bound(func_stores.begin(), func_stores.end(), key,
                    [](const FuncStore& a, const FuncStore& b) { return a.slot < b.slot; });
                  st != func_stores.end() && st->slot == slot; ++st) {
                const int stored = Find(st->id);
                if(std::find(pending.begin(), pending.end(), stored) == pending.end()) {
                  pending.push_back(stored);
                }
              }
            }
            member = ring[member];
          } while(member != root);
          direct = false;
        }

        // A lambda reads its captures through the closure it is called with, and the
        // collector walks that closure by the lambda's declarations: the closure is
        // one made for exactly them (or one this method was handed whole).
        // A method that captures nothing is not given one.
        if(paired && one_literal && tag[Find(use.closure)] == TAG_CLOSURE_NEW &&
           (!paired->IsLambda() || !paired->GetClass() ||
            paired->GetClass()->GetClosureDeclarations(static_cast<int>(paired->GetId())).first < 1)) {
          return Fail(use.ip, L"a closure given to a method that captures nothing");
        }
        if(paired && paired->IsLambda() && paired->GetClass()) {
          const std::pair<int, StackDclr**> captures = paired->GetClass()->GetClosureDeclarations(static_cast<int>(paired->GetId()));
          long capture_words = 0;
          for(int i = 0; i < captures.first; ++i) {
            capture_words += captures.second[i]->type == FUNC_PARM ? 2 : 1;
          }
          const int closure = Find(use.closure);
          if(capture_words > 0) {
            bool fits = false;
            int member = closure;
            do {
              switch(tag[member]) {
              case TAG_CLOSURE_NEW:
                fits = fits || instrs[made_ip[member]].GetOperand() == capture_words * (long)sizeof(size_t);
                break;
              case TAG_FUNC_WORD:
              case TAG_NONE:
                fits = true;
                break;
              case TAG_SELF:
                fits = fits || method->IsLambda();
                break;
              default:
                break;
              }
              member = ring[member];
            } while(member != closure);
            if(!fits) {
              return Fail(use.ip, L"a lambda paired with a closure that was not made for its captures");
            }
          }
          if(facts[closure].cls_made == CLOSURE) {
            std::unordered_map<int, StackMethod*>::iterator known = closure_lambda.find(closure);
            if(known == closure_lambda.end()) {
              closure_lambda[closure] = one_literal ? paired : nullptr;
            }
            else if(known->second != paired || !one_literal) {
              known->second = nullptr;
            }
          }
        }
      }
      return true;
    }

    // Whether an object declared of one class fits where another is wanted. (Not said,
    // an interface and System.Base say too little of the object to refuse it; the
    // compiler lets a value be used as a class below them without writing a cast, as
    // it does the System.Error a handler is given.)
    inline Builder::Fit Builder::FitsClass(long have, long want) {
      if(have == want || want == instructions::DCLR_CLASS_UNSAID || have == instructions::DCLR_CLASS_ABSENT) {
        return FITS;
      }
      if(have == instructions::DCLR_CLASS_UNSAID) {
        return UNPROVEN;
      }
      if(want >= 0) {
        VerifyContext::RelatedEntry& entry = context->is_a_cache[((size_t)have * 37 + (size_t)want) & 255];
        if(entry.have != have || entry.want != want) {
          entry.have = have;
          entry.want = want;
          entry.related = IsA(have, want);
        }
        if(entry.related) {
          return FITS;
        }
      }
      if(have == BaseClass() || IsInterface(have)) {
        return UNPROVEN;
      }
      return have == ErrorClass() && want >= 0 && IsA(want, have) ? UNPROVEN : REFUSED;
    }

    inline int Builder::MakeTerm(uint8_t kind, long value, const std::vector<int>& args) {
      std::vector<long> key(args.begin(), args.end());
      key.push_back(value);
      key.push_back(kind);
      const std::pair<std::map<std::vector<long>, int>::iterator, bool> added = context->term_ids.insert(std::make_pair(key, (int)context->terms.size()));
      if(added.second) {
        Term term;
        term.kind = kind;
        term.value = value;
        term.args = args;
        context->terms.push_back(std::move(term));
      }
      return added.first->second;
    }

    // one of "i", "o.A.B<o.C,o.$0,>*", "o.?", "m.(o.$0,i,)~o.%T": 'at' is left after it
    inline int Builder::ParseTermAt(const std::wstring& text, size_t& at, int depth) {
      int term = 0;
      // (deeper than any program written, and than a stack holds)
      if(depth > 100) {
        at = text.size();
        return term;
      }
      if(at + 1 < text.size() && text[at] == L'o' && text[at + 1] == L'.') {
        const size_t end = std::min(text.find_first_of(L"<,>)*", at + 2), text.size());
        const std::wstring name = text.substr(at + 2, end - at - 2);
        at = end;
        if(!name.empty() && name[0] == L'&') {
          term = MakeTerm(VerifyContext::TK_VARIABLE, context->parameter_ids.insert(std::make_pair(name, (long)context->parameter_ids.size())).first->second);
        }
        else if(!name.empty() && (name[0] == L'$' || name[0] == L'%')) {
          term = MakeTerm(VerifyContext::TK_PARAMETER, name[0] == L'$' ? wcstol(name.c_str() + 1, nullptr, 10) :
                          -1 - context->parameter_ids.insert(std::make_pair(name, (long)context->parameter_ids.size())).first->second);
        }
        else if(!name.empty() && name != L"?") {
          std::vector<int> args;
          if(at < text.size() && text[at] == L'<') {
            for(++at; at < text.size() && text[at] != L'>';) {
              const size_t from = at;
              args.push_back(ParseTermAt(text, at, depth + 1));
              at += at < text.size() && text[at] == L',' ? 1 : 0;
              if(at == from) {
                break;
              }
            }
            at += at < text.size() ? 1 : 0;
          }
          StackClass* cls = prgm->GetClass(name);
          term = MakeTerm(VerifyContext::TK_CLASS, cls ? cls->GetId() : (long)instructions::DCLR_CLASS_ABSENT, args);
          if(cls && args.size() > (size_t)context->class_arity[cls->GetId()]) {
            context->class_arity[cls->GetId()] = (int)args.size();
          }
        }
      }
      else if(at + 2 < text.size() && text[at] == L'm' && text[at + 2] == L'(') {
        std::vector<int> args;
        for(at += 3; at < text.size() && text[at] != L')';) {
          const size_t from = at;
          args.push_back(ParseTermAt(text, at, depth + 1));
          at += at < text.size() && text[at] == L',' ? 1 : 0;
          if(at == from) {
            break;
          }
        }
        // ')~'
        at = std::min(at + 2, text.size());
        args.push_back(ParseTermAt(text, at, depth + 1));
        term = MakeTerm(VerifyContext::TK_FUNCTION, 0, args);
      }
      else if(at < text.size() && std::wstring(L"lbicfn").find(text[at]) != std::wstring::npos) {
        const wchar_t letter = text[at++];
        if(at < text.size() && text[at] == L'*') {
          ++at;
          term = MakeTerm(VerifyContext::TK_NUMBERS, ArrayKindOf(letter));
        }
        else {
          term = MakeTerm(VerifyContext::TK_WORD, letter);
        }
      }
      if(at < text.size() && text[at] == L'*') {
        term = MakeTerm(VerifyContext::TK_ARRAY, 0, std::vector<int>(1, term));
        while(at < text.size() && text[at] == L'*') {
          ++at;
        }
      }
      return term;
    }

    inline int Builder::ParseTerm(const std::wstring& text) {
      std::unordered_map<std::wstring, int>::const_iterator found = context->parsed_terms.find(text);
      if(found != context->parsed_terms.end()) {
        return found->second;
      }
      if(context->class_arity.empty()) {
        context->class_arity.assign(prgm->GetClassNumber(), 0);
        MakeTerm(VerifyContext::TK_UNSAID, 0);
      }
      size_t at = 0;
      const int term = ParseTermAt(text, at);
      context->parsed_terms[text] = term;
      return term;
    }

    inline int Builder::DeclaredTerm(int type_id) {
      if(!context->declared_types) {
        return 0;
      }
      if(context->declared_terms.empty()) {
        for(size_t i = 0; i < context->declared_types->size(); ++i) {
          context->declared_terms.push_back(ParseTerm((*context->declared_types)[i]));
        }
      }
      return type_id <= (int)context->declared_terms.size() ? context->declared_terms[type_id - 1] : 0;
    }

    inline int Builder::ArityOf(long cls) {
      if(context->declared_terms.empty() && context->declared_types && !context->declared_types->empty()) {
        DeclaredTerm(1);
      }
      return cls >= 0 && cls < (long)context->class_arity.size() ? context->class_arity[cls] : 0;
    }

    inline int Builder::TermOf(const DeclaredType& type) {
      if(type.kind == DK_FUNCTION) {
        return type.term ? type.term : (type.func ? ParseTerm(*type.func) : 0);
      }
      int term = type.term;
      if(context->terms.empty()) {
        ParseTerm(L"");
      }
      if(type.kind == DK_NUMBERS) {
        return MakeTerm(VerifyContext::TK_NUMBERS, type.cls);
      }
      if(type.kind != DK_OBJECT && type.kind != DK_OBJECTS) {
        return 0;
      }
      if(!term && type.cls >= 0) {
        term = MakeTerm(VerifyContext::TK_CLASS, type.cls);
      }
      return type.kind == DK_OBJECTS ? MakeTerm(VerifyContext::TK_ARRAY, 0, std::vector<int>(1, term)) : term;
    }

    inline Builder::DeclaredType Builder::TypeOfTerm(int id) {
      DeclaredType type;
      const Term& term = context->terms[id];
      switch(term.kind) {
      case VerifyContext::TK_CLASS:
        return ObjectOf(term.value, term.args.empty() ? 0 : id);
      case VerifyContext::TK_ARRAY:
        type = TypeOfTerm(term.args[0]);
        // (an array taken as an element)
        type.term = type.kind == DK_OBJECT ? type.term : 0;
        type.cls = type.kind == DK_OBJECT ? type.cls : (long)instructions::DCLR_CLASS_UNSAID;
        type.kind = DK_OBJECTS;
        return type;
      case VerifyContext::TK_NUMBERS:
        return NumbersOf(term.value);
      case VerifyContext::TK_WORD:
        type.kind = DK_NUMBER;
        return type;
      case VerifyContext::TK_FUNCTION:
        type.kind = DK_FUNCTION;
        type.term = id;
        return type;
      case VerifyContext::TK_PARAMETER:
      case VerifyContext::TK_VARIABLE:
        return ObjectOf(instructions::DCLR_CLASS_UNSAID, id);
      default:
        return ObjectOf(instructions::DCLR_CLASS_UNSAID);
      }
    }

    // a method as a function value is typed (a lambda's type parameters are those of the
    // method it is written in)
    inline int Builder::TermOfMethod(StackMethod* named, long ip) {
      std::vector<int> args;
      long left = named->GetParamCount();
      for(long i = 0; i < named->GetNumberDeclarations() && left > 0; ++i) {
        const DeclaredType type = TypeOf(named->GetDeclarations()[i]);
        left -= type.kind == DK_FUNCTION ? 2 : 1;
        args.push_back(type.kind == DK_NUMBER ? 0 : TermOf(type));
      }
      const std::wstring& rtrn = named->GetReturnName();
      if(!rtrn.empty() && rtrn[0] == L'm') {
        args.push_back(ParseTerm(named->GetReturnFunctionType()));
      }
      else if(rtrn == L"n") {
        args.push_back(MakeTerm(VerifyContext::TK_WORD, L'n'));
      }
      else {
        const DeclaredType type = ReturnTypeOf(named);
        args.push_back(type.kind == DK_NUMBER ? MakeTerm(VerifyContext::TK_WORD, rtrn.empty() || rtrn[0] == L'o' ? L'i' : rtrn[0]) : TermOf(type));
      }
      const int term = MakeTerm(VerifyContext::TK_FUNCTION, 0, args);
      return named->IsLambda() ? term : AtCall(term, ip);
    }

    inline int Builder::VariableAt(long ip, int parameter) {
      const std::pair<std::unordered_map<uint64_t, int>::iterator, bool> added =
        call_variables.insert(std::make_pair(((uint64_t)(uint32_t)ip << 32) | (uint32_t)parameter, 0));
      if(added.second) {
        // (a method's first is the next one's too: they are kept for the program)
        added.first->second = MakeTerm(VerifyContext::TK_VARIABLE, -(long)call_variables.size());
      }
      return added.first->second;
    }

    inline int Builder::AtCall(int id, long ip) {
      const Term term = context->terms[id];
      if(term.kind == VerifyContext::TK_PARAMETER) {
        return VariableAt(ip, id);
      }
      std::vector<int> args(term.args);
      for(size_t i = 0; i < args.size(); ++i) {
        args[i] = AtCall(args[i], ip);
      }
      return args == term.args ? id : MakeTerm(term.kind, term.value, args);
    }

    inline int Builder::InInstance(int id, int of) {
      const Term term = context->terms[id];
      if(term.kind == VerifyContext::TK_PARAMETER) {
        // (a method's own is only met where 'of' is 0, which says nothing)
        const Term& instance = context->terms[of];
        return term.value >= 0 && term.value < (long)instance.args.size() ? instance.args[term.value] : 0;
      }
      std::vector<int> args(term.args);
      for(size_t i = 0; i < args.size(); ++i) {
        args[i] = InInstance(args[i], of);
      }
      return args == term.args ? id : MakeTerm(term.kind, term.value, args);
    }

    // an instance of a class as its own methods have it (-1), or with a variable for each
    // type parameter
    inline Builder::DeclaredType Builder::InstanceOf(long cls, long ip) {
      const int arity = context ? ArityOf(cls) : 0;
      if(arity < 1) {
        return ObjectOf(cls);
      }
      std::vector<int> args;
      for(int i = 0; i < arity; ++i) {
        const int parameter = MakeTerm(VerifyContext::TK_PARAMETER, i);
        args.push_back(ip < 0 ? parameter : VariableAt(ip, parameter));
      }
      return ObjectOf(cls, MakeTerm(VerifyContext::TK_CLASS, cls, args));
    }

    inline int Builder::KnownTerm(int id) {
      if(!id || context->terms[id].kind != VerifyContext::TK_VARIABLE) {
        return id;
      }
      const std::unordered_map<int, TermBounds>::const_iterator bounds = term_bounds.find(id);
      if(bounds == term_bounds.end()) {
        return 0;
      }
      int known = 0;
      for(size_t i = 0; i < bounds->second.least.size(); ++i) {
        const int least = bounds->second.least[i];
        if(context->terms[least].kind == VerifyContext::TK_VARIABLE) {
          continue;
        }
        if(known && known != least) {
          return 0;
        }
        known = least;
      }
      return known;
    }

    inline Builder::Fit Builder::TermFits(int have, int want) {
      Fit fit = FITS;
      std::vector<std::pair<int, int>>& todo = term_pairs;
      todo.clear();
      todo.push_back(std::make_pair(have, want));
      while(!todo.empty()) {
        have = todo.back().first;
        want = todo.back().second;
        todo.pop_back();
        if(have == want || !want) {
          continue;
        }
        // (none is made here: a reference holds)
        const Term& a = context->terms[have];
        const Term& b = context->terms[want];
        const bool is_variable = a.kind == VerifyContext::TK_VARIABLE || b.kind == VerifyContext::TK_VARIABLE;
        if(!have && !is_variable) {
          fit = UNPROVEN;
          continue;
        }
        if((is_variable || !a.args.empty()) && !terms_met.insert(((uint64_t)(uint32_t)have << 32) | (uint32_t)want).second) {
          continue;
        }

        if(is_variable) {
          if(b.kind == VerifyContext::TK_VARIABLE) {
            TermBounds& bounds = term_bounds[want];
            bounds.least.push_back(have);
            for(size_t i = 0; i < bounds.most.size(); ++i) {
              todo.push_back(std::make_pair(have, bounds.most[i]));
            }
          }
          if(a.kind == VerifyContext::TK_VARIABLE) {
            TermBounds& bounds = term_bounds[have];
            bounds.most.push_back(want);
            for(size_t i = 0; i < bounds.least.size(); ++i) {
              todo.push_back(std::make_pair(bounds.least[i], want));
            }
          }
          continue;
        }

        Fit one = FITS;
        if(a.kind == VerifyContext::TK_PARAMETER || b.kind == VerifyContext::TK_PARAMETER) {
          one = UNPROVEN;
        }
        else if(a.kind != b.kind) {
          one = REFUSED;
        }
        else if(a.kind == VerifyContext::TK_CLASS && a.value != b.value) {
          one = FitsClass(a.value, b.value);
          // (a parent is named without type arguments)
          if(!b.args.empty()) {
            one = std::max(one, UNPROVEN);
          }
        }
        else if(a.kind == VerifyContext::TK_CLASS) {
          // a type argument stands for itself both ways: what is read from the one is
          // stored to the other
          for(size_t i = 0; i < b.args.size(); ++i) {
            const int argument = i < a.args.size() ? a.args[i] : 0;
            todo.push_back(std::make_pair(argument, b.args[i]));
            todo.push_back(std::make_pair(b.args[i], argument));
          }
        }
        else if(a.kind == VerifyContext::TK_ARRAY) {
          todo.push_back(std::make_pair(a.args[0], b.args[0]));
        }
        else if(a.kind == VerifyContext::TK_NUMBERS) {
          one = (a.value & b.value) ? FITS : REFUSED;
        }
        else if(a.kind == VerifyContext::TK_FUNCTION) {
          if(a.args.size() != b.args.size()) {
            one = REFUSED;
          }
          else {
            // (what it is called with is what its own parameters are given)
            todo.push_back(std::make_pair(a.args.back(), b.args.back()));
            for(size_t i = 0; i + 1 < a.args.size(); ++i) {
              todo.push_back(std::make_pair(b.args[i], a.args[i]));
            }
          }
        }
        else {
          one = a.value == b.value ? FITS : REFUSED;
        }
        fit = std::max(fit, one);
        if(fit == REFUSED) {
          return fit;
        }
      }
      return fit;
    }

    // a value of one function type's word where the other's is wanted
    inline Builder::Fit Builder::FitsWord(const std::wstring& have, const std::wstring& want) {
      if(have == want) {
        return FITS;
      }
      if(have.empty() || want.empty()) {
        return UNPROVEN;
      }
      if(have[0] != want[0]) {
        return REFUSED;
      }
      if(have[0] == L'm') {
        std::vector<std::wstring> have_words;
        std::vector<std::wstring> want_words;
        if(!FunctionWords(have, have_words) || !FunctionWords(want, want_words) || have_words.size() != want_words.size()) {
          return REFUSED;
        }
        // (what it is called with is what its own parameters are given)
        Fit fit = FitsWord(have_words.back(), want_words.back());
        for(size_t i = 0; i + 1 < have_words.size() && fit != REFUSED; ++i) {
          fit = std::max(fit, FitsWord(want_words[i], have_words[i]));
        }
        return fit;
      }
      if(have[0] != L'o' || (have.back() == L'*') != (want.back() == L'*')) {
        return REFUSED;
      }
      // (a function may return a class below the one wanted)
      return FitsClass(TypeOfWord(have).cls, TypeOfWord(want).cls);
    }

    // the method a function value names against the function type wanted
    inline Builder::Fit Builder::FitsFunction(StackMethod* named, const std::wstring& type) {
      std::vector<std::wstring> words;
      if(!FunctionWords(type, words)) {
        return UNPROVEN;
      }
      // (its parameters are given what the type's name; what it returns is given on)
      auto fits = [this](const DeclaredType& have, const DeclaredType& want) -> Fit {
        if(have.kind != want.kind) {
          return have.kind == DK_ANY || want.kind == DK_ANY ? UNPROVEN : REFUSED;
        }
        if(have.kind == DK_FUNCTION) {
          return have.func && want.func ? FitsWord(*have.func, *want.func) : UNPROVEN;
        }
        if(have.kind == DK_OBJECT || have.kind == DK_OBJECTS) {
          return FitsClass(have.cls, want.cls);
        }
        return have.cls == want.cls ? FITS : REFUSED;
      };
      Fit fit = FITS;
      size_t at = 0;
      long left = named->GetParamCount();
      for(long i = 0; i < named->GetNumberDeclarations() && left > 0; ++i, ++at) {
        const StackDclr* dclr = named->GetDeclarations()[i];
        left -= dclr->type == FUNC_PARM ? 2 : 1;
        if(at + 1 >= words.size()) {
          return REFUSED;
        }
        fit = std::max(fit, fits(TypeOfWord(words[at]), TypeOf(dclr)));
      }
      if(at + 1 != words.size()) {
        return REFUSED;
      }
      const std::wstring& rtrn = named->GetReturnName();
      if(words.back() == L"n" || rtrn == L"n") {
        return words.back() == rtrn ? fit : REFUSED;
      }
      if(!rtrn.empty() && rtrn[0] == L'm') {
        return std::max(fit, FitsWord(named->GetReturnFunctionType(), words.back()));
      }
      return std::max(fit, fits(ReturnTypeOf(named), TypeOfWord(words.back())));
    }

    inline Builder::Fit Builder::FitsType(int value, const DeclaredType& want) {
      const DeclaredType have = types[value];
      if(have.kind == DK_NIL || (tag[value] != TAG_LIT && have == want)) {
        return FITS;
      }
      if(have.kind == DK_ANY || have.kind == DK_PENDING) {
        return UNPROVEN;
      }
      // (a literal names the method a function value is, and nothing else)
      if((want.term || have.term) && (want.kind == DK_OBJECT || want.kind == DK_OBJECTS || want.kind == DK_FUNCTION) &&
         (have.kind == DK_OBJECT || have.kind == DK_OBJECTS || have.kind == DK_FUNCTION || (have.kind == DK_NUMBERS && want.kind == DK_OBJECT)) &&
         have.cls != instructions::DCLR_CLASS_ENUM && have.cls != instructions::DCLR_CLASS_ABSENT && tag[value] != TAG_LIT) {
        if(have.cls >= 0 && want.cls >= 0 && !want.term && have.kind == want.kind && have.term && context->terms[have.term].kind == VerifyContext::TK_PARAMETER) {
          return FitsClass(have.cls, want.cls);
        }
        const Fit fit = TermFits(TermOf(have), TermOf(want));
        // (a type parameter's bound)
        return want.cls >= 0 && have.cls >= 0 && have.kind == want.kind ? std::max(fit, FitsClass(have.cls, want.cls)) : fit;
      }
      // (what a generic's parameter stands for may be an array)
      const bool unsaid = have.kind == DK_OBJECT && have.cls == instructions::DCLR_CLASS_UNSAID;
      switch(want.kind) {
      case DK_OBJECT:
        if(have.kind == DK_OBJECT) {
          return FitsClass(have.cls, want.cls);
        }
        // (the inliner keeps the instance word it hands on in a local of no class)
        return want.cls == instructions::DCLR_CLASS_UNSAID &&
          (have.kind == DK_OBJECTS || have.kind == DK_NEW_OBJECTS || have.kind == DK_NUMBERS ||
           have.kind == DK_NO_INSTANCE || have.kind == DK_CLOSURE) ? FITS : REFUSED;

      case DK_OBJECTS:
        if(have.kind == DK_NEW_OBJECTS) {
          // one array is not made as two: every class it is taken for is one line
          std::pair<std::unordered_map<int, long>::iterator, bool> first = new_array_class.insert(std::make_pair(value, want.cls));
          return first.second ? FITS : std::min(FitsClass(first.first->second, want.cls), FitsClass(want.cls, first.first->second));
        }
        return have.kind == DK_OBJECTS ? FitsClass(have.cls, want.cls) : (unsaid ? UNPROVEN : REFUSED);

      case DK_NUMBERS:
        return have.kind == DK_NUMBERS ? ((have.cls & want.cls) ? FITS : REFUSED) : (unsaid ? UNPROVEN : REFUSED);

      case DK_FUNCTION:
        if(tag[value] == TAG_LIT) {
          StackMethod* named = FunctionOf(instrs[made_ip[value]].GetInt64Operand());
          if(named && want.term) {
            return TermFits(TermOfMethod(named, made_ip[value]), want.term);
          }
          return named && want.func ? FitsFunction(named, *want.func) : REFUSED;
        }
        return have.kind == DK_FUNCTION ? (have.func && want.func ? FitsWord(*have.func, *want.func) : UNPROVEN) : REFUSED;

      case DK_NUMBER:
        // a reference kept as a number is an address the program can print, and one the
        // collector does not see
        if(have.kind == DK_NUMBER || (have.kind == DK_OBJECT &&
           (have.cls == instructions::DCLR_CLASS_ENUM || have.cls == instructions::DCLR_CLASS_ABSENT))) {
          return FITS;
        }
        return unsaid ? UNPROVEN : REFUSED;

      default:
        return FITS;
      }
    }

    // the declaration of the word 'index' of what a value points at: an object, a
    // closure or class memory. REFUSED: there is no such variable
    inline Builder::Fit Builder::FieldOf(int value, long context_of, long index, DeclaredType& out) {
      const DeclaredType& of = types[value];
      StackDclr** dclrs = nullptr;
      long num = 0;
      int instance = -1;
      if(of.kind == DK_NIL) {
        return FITS;
      }
      if(of.kind == DK_CLASS_MEMORY && method->GetClass()) {
        dclrs = method->GetClass()->GetClassDeclarations();
        num = method->GetClass()->GetNumberClassDeclarations();
      }
      else if(of.kind == DK_CLOSURE) {
        // one being filled is the lambda's it was made for; a lambda's own is its instance
        StackMethod* lambda = nullptr;
        if(tag[value] == TAG_CLOSURE_NEW) {
          std::unordered_map<int, StackMethod*>::const_iterator made_for = closure_lambda.find(Find(value));
          if(made_for == closure_lambda.end() || !made_for->second) {
            return UNPROVEN;
          }
          lambda = made_for->second;
        }
        else if(tag[value] == TAG_SELF && method->IsLambda()) {
          lambda = method;
        }
        if(!lambda || !lambda->GetClass()) {
          return REFUSED;
        }
        const std::pair<int, StackDclr**> captures = lambda->GetClass()->GetClosureDeclarations(static_cast<int>(lambda->GetId()));
        dclrs = captures.second;
        num = captures.first;
      }
      else if(of.kind == DK_OBJECT) {
        if(of.cls == instructions::DCLR_CLASS_ABSENT) {
          return FITS;
        }
        instance = KnownTerm(of.term);
        const long of_cls = of.cls >= 0 || !instance || context->terms[instance].kind != VerifyContext::TK_CLASS ? of.cls : context->terms[instance].value;
        if(of_cls < 0 || IsInterface(of_cls)) {
          // no code reads a variable of a value of its own type parameter: nothing says
          // which class it is, and the compiler casts first
          return instance && context->terms[instance].kind == VerifyContext::TK_PARAMETER &&
            (instance == of.term || IsOwnParameter(context->terms[instance].value)) ? REFUSED : UNPROVEN;
        }
        StackClass* cls = prgm->GetClass(of_cls);
        dclrs = cls->GetInstanceDeclarations();
        num = cls->GetNumberInstanceDeclarations();
      }
      else if(of.kind == DK_ANY || of.kind == DK_PENDING) {
        return UNPROVEN;
      }

      long word = 0;
      for(long i = 0; i < num && word <= index; ++i) {
        if(word == index) {
          out = TypeOf(dclrs[i]);
          if(instance >= 0 && out.term) {
            out.term = InInstance(out.term, instance);
          }
          return FITS;
        }
        word += dclrs[i]->type == FUNC_PARM ? 2 : 1;
      }
      // (every class is below these two, and the compiler writes no cast)
      return of.kind == DK_OBJECT && (of.cls == BaseClass() || of.cls == ErrorClass()) ? UNPROVEN : REFUSED;
    }

    // Load-time verification: the classes a method's parameters and return are declared
    // of are those its name spells. Its callers are held to the one and its body to the
    // other, and calls are resolved by the name.
    inline bool Builder::CheckOwnDeclarations() {
      if(!context) {
        return true;
      }
      const VerifyContext::Signature& own = OwnSignature();
      const wchar_t* why = L"a method declared with other classes than its name says";
      size_t word = 0;
      for(long i = 0; i < method->GetNumberDeclarations() && word < own.param_class.size(); ++i) {
        const StackDclr* dclr = method->GetDeclarations()[i];
        const bool is_object = dclr->type == OBJ_PARM || dclr->type == OBJ_ARY_PARM;
        // (a type parameter's bound is spelled and not declared: ParamTypeOf)
        if(is_object && own.param_class[word] >= 0 && dclr->cls != own.param_class[word] &&
           dclr->cls != instructions::DCLR_CLASS_UNSAID && !Accept(REFUSED, 0, why)) {
          return false;
        }
        word += dclr->type == FUNC_PARM ? 2 : 1;
      }
      return own.return_class < 0 || method->GetReturnClass() == own.return_class ||
        method->GetReturnClass() == instructions::DCLR_CLASS_ENUM || method->GetReturnClass() == instructions::DCLR_CLASS_UNSAID || Accept(REFUSED, 0, why);
    }

    // Load-time verification: an instance of a class is used as one of each class above
    // it, so its variables begin with its parent's, and what a virtual method of a class
    // above it resolves to (StackInterpreter::ResolveVirtualTarget) takes what that is
    // given and returns what its caller was told.
    inline bool Builder::CheckClassDeclarations(StackClass* cls, std::wstring& why) {
      // a virtual call and a thread's start look a method up by its class's name
      const std::wstring& cls_name = cls->GetName();
      for(long i = 0; i < cls->GetMethodCount(); ++i) {
        const std::wstring& name = cls->GetMethods()[i]->GetName();
        if(name.size() <= cls_name.size() || name[cls_name.size()] != L':' || name.compare(0, cls_name.size(), cls_name)) {
          why = L"its method '" + name + L"' is named for another class";
          return false;
        }
      }

      StackClass* parent = cls->GetParent();
      if(parent) {
        StackDclr** own = cls->GetInstanceDeclarations();
        StackDclr** above = parent->GetInstanceDeclarations();
        bool same = cls->GetNumberInstanceDeclarations() >= parent->GetNumberInstanceDeclarations();
        for(long i = 0; same && i < parent->GetNumberInstanceDeclarations(); ++i) {
          // (a parent's type parameters say nothing in a class below it)
          same = own[i]->type == above[i]->type && own[i]->cls == above[i]->cls &&
            (own[i]->func_type == above[i]->func_type || above[i]->type_id > 0) &&
            InInstance(TermOf(TypeOf(own[i])), 0) == InInstance(TermOf(TypeOf(above[i])), 0);
        }
        if(!same) {
          why = L"its instance variables do not begin with those of its parent '" + parent->GetName() + L"'";
          return false;
        }
      }

      std::vector<long> above(1, cls->GetId());
      for(size_t at = 0; at < above.size(); ++at) {
        auto add = [&](long id) {
          if(id >= 0 && id < prgm->GetClassNumber() && std::find(above.begin(), above.end(), id) == above.end()) {
            above.push_back(id);
          }
        };
        const long* interfaces = prgm->GetInterfaces() ? prgm->GetInterfaces()[above[at]] : nullptr;
        for(; interfaces && *interfaces != INF_ENDING; ++interfaces) {
          add(*interfaces);
        }
        add(prgm->GetHierarchy()[above[at]]);

        StackClass* declares = prgm->GetClass(above[at]);
        for(long i = 0; i < declares->GetMethodCount(); ++i) {
          StackMethod* called = declares->GetMethod(i);
          if(!called || !called->IsVirtual()) {
            continue;
          }
          const std::wstring& name = called->GetName();
          const size_t ending = name.find(L':');
          if(ending == std::wstring::npos) {
            continue;
          }
          StackMethod* runs = nullptr;
          for(StackClass* from = cls; from && !runs; from = from->GetParent()) {
            runs = from->GetMethod(from->GetName() + name.substr(ending));
          }
          if(!runs || runs->GetInstructionCount() < 1 || runs == called) {
            continue;
          }
          // (a word that says nothing is left to what uses it)
          auto fits = [this](const DeclaredType& have, const DeclaredType& want) -> Fit {
            if(have.kind != want.kind) {
              return have.kind == DK_ANY || want.kind == DK_ANY ? UNPROVEN : REFUSED;
            }
            if(have.term || want.term) {
              term_bounds.clear();
              terms_met.clear();
              return TermFits(InInstance(TermOf(have), 0), InInstance(TermOf(want), 0));
            }
            if(have.kind == DK_FUNCTION) {
              return have.func && want.func ? FitsWord(*have.func, *want.func) : UNPROVEN;
            }
            return have.kind == DK_OBJECT || have.kind == DK_OBJECTS ? FitsClass(have.cls, want.cls) : FITS;
          };
          Fit fit = fits(ReturnTypeOf(runs), ReturnTypeOf(called));
          if(runs->GetReturnTypeId() < 1 && called->GetReturnTypeId() < 1) {
            fit = std::max(fit, FitsWord(runs->GetReturnFunctionType(), called->GetReturnFunctionType()));
          }
          else if(!runs->GetReturnFunctionType().empty() && !called->GetReturnFunctionType().empty()) {
            fit = std::max(fit, TermFits(InInstance(ParseTerm(runs->GetReturnFunctionType()), 0), InInstance(ParseTerm(called->GetReturnFunctionType()), 0)));
          }
          long left = called->GetParamCount();
          for(long k = 0; k < called->GetNumberDeclarations() && k < runs->GetNumberDeclarations() && left > 0; ++k) {
            const DeclaredType given = TypeOf(called->GetDeclarations()[k]);
            fit = std::max(fit, fits(given, TypeOf(runs->GetDeclarations()[k])));
            left -= given.kind == DK_FUNCTION ? 2 : 1;
          }
          method = called;
          if(!Accept(fit, 0, L"a virtual method's override of another type")) {
            why = L"'" + runs->GetName() + L"' takes or returns another type than the method it overrides";
            return false;
          }
        }
      }
      return true;
    }

    // Load-time verification: every reference against the declarations of what it is
    // stored to, passed as, returned as and read through. A value is what each of its
    // producers is declared, so what can be known of it holds on every path; a field
    // or an element is known once the object or array it is loaded from is.
    inline bool Builder::CheckDeclaredTypes() {
      if(!context) {
        return true;
      }
      std::vector<std::wstring> words;
      new_array_class.clear();

      // each use of a value once, when what it is is known ('last': or never will be)
      auto meet = [&](bool last) -> bool {
        for(size_t i = 0; i < type_uses.size(); ++i) {
          if(type_uses[i].met) {
            continue;
          }
          int member = type_uses[i].value;
          bool waits = false;
          do {
            waits = waits || types[member].kind == DK_PENDING;
            member = type_ring[member];
          } while(!last && !waits && member != type_uses[i].value);
          if(waits && !last) {
            continue;
          }
          type_uses[i].met = true;
          member = type_uses[i].value;
          do {
            if(!Accept(FitsType(member, type_uses[i].want), type_uses[i].ip, type_uses[i].what)) {
              return false;
            }
            member = type_ring[member];
          } while(member != type_uses[i].value);
        }
        return true;
      };

      // what is loaded, in the order it is; again while one waits for another. One read
      // through an object whose class is not known yet waits for the calls and the loads
      // that say it, until nothing else is left to learn from ('guess')
      bool stuck = false;
      bool guess = false;
      for(bool changed = true; changed || (stuck && !guess); ) {
        guess = !changed;
        changed = false;
        stuck = false;
        // (first what says which types a generic's instances and calls are of)
        if(!meet(false)) {
          return false;
        }
        // 'one' says what a producer gives, true when it is known; a load of several is
        // what they agree on
        auto settle = [&](int result, int source, int skip, const auto& gives) {
          DeclaredType found;
          bool any = false;
          bool waits = false;
          int member = source;
          do {
            DeclaredType one;
            if(types[member].kind == DK_PENDING) {
              waits = waits || member != skip;
            }
            else if(types[member].kind != DK_NIL && gives(member, one)) {
              waits = waits || one.kind == DK_PENDING;
              if(any && !(one == found)) {
                one = one.kind == found.kind && one.kind == DK_OBJECT ? ObjectOf(one.cls == found.cls ? one.cls : (long)instructions::DCLR_CLASS_UNSAID) : DeclaredType();
              }
              found = one;
              any = true;
            }
            member = type_ring[member];
          } while(member != source);
          if(!waits) {
            types[result] = found;
            changed = true;
          }
        };
        auto field_of = [&](int member, long context_of, long index, DeclaredType& one) {
          if(FieldOf(member, context_of, index, one) == UNPROVEN && !guess) {
            one.kind = DK_PENDING;
            stuck = true;
          }
          return true;
        };
        for(size_t i = 0; i < field_links.size(); ++i) {
          const FieldLink& link = field_links[i];
          if(link.load && types[link.value].kind == DK_PENDING) {
            settle(link.value, link.receiver, link.value, [&](int member, DeclaredType& one) {
              return field_of(member, link.context, link.index, one);
            });
          }
        }
        for(size_t i = 0; i < function_links.size(); ++i) {
          const FunctionLoad& link = function_links[i];
          if(link.load && types[link.id].kind == DK_PENDING) {
            settle(link.id, link.receiver, link.id, [&](int member, DeclaredType& one) {
              return field_of(member, INST, link.index, one);
            });
          }
        }
        for(size_t i = 0; i < function_calls.size(); ++i) {
          const FunctionCall& call = function_calls[i];
          if(call.result >= 0 && types[call.result].kind == DK_PENDING) {
            settle(call.result, call.id, call.result, [&](int member, DeclaredType& one) {
              if(tag[member] == TAG_LIT) {
                StackMethod* named = FunctionOf(instrs[made_ip[member]].GetInt64Operand());
                if(named) {
                  one = AtCall(ReturnTypeOf(named), call.ip);
                }
              }
              else if(types[member].kind == DK_FUNCTION && types[member].term) {
                const std::vector<int>& parts = context->terms[types[member].term].args;
                one = parts.empty() ? DeclaredType() : TypeOfTerm(parts.back());
              }
              else if(types[member].kind == DK_FUNCTION && types[member].func && FunctionWords(*types[member].func, words)) {
                one = TypeOfWord(words.back());
              }
              return true;
            });
          }
        }
        for(size_t i = 0; i < cast_links.size(); ++i) {
          const CastLink& link = cast_links[i];
          if(types[link.value].kind == DK_PENDING) {
            // a value of a type parameter is one still, and of its bound: the compiler
            // casts 'item : T' to 'Compare' before it stores it to a 'T'
            settle(link.value, link.of, link.value, [&](int member, DeclaredType& one) {
              one = ObjectOf(link.cls);
              const int parameter = types[member].kind == DK_OBJECT ? KnownTerm(types[member].term) : 0;
              if(parameter && context->terms[parameter].kind == VerifyContext::TK_PARAMETER) {
                one.term = parameter;
              }
              return true;
            });
          }
        }
        for(size_t i = 0; i < elem_links.size(); ++i) {
          const ElemLink& link = elem_links[i];
          if(link.load && types[link.value].kind == DK_PENDING) {
            settle(link.value, link.array, link.value, [&](int member, DeclaredType& one) {
              if(types[member].kind == DK_OBJECTS) {
                one = ObjectOf(types[member].cls, types[member].term);
              }
              else if(types[member].kind == DK_NUMBERS) {
                one.kind = DK_NUMBER;
              }
              return true;
            });
          }
        }
      }

      // (what was cast is Nil, or waits for itself)
      for(size_t i = 0; i < cast_links.size(); ++i) {
        DeclaredType& type = types[cast_links[i].value];
        if(type.kind != DK_OBJECT) {
          type = ObjectOf(cast_links[i].cls);
        }
      }

      // each variable read or written through a reference is one its class declares,
      // and of the kind the instruction takes
      for(size_t i = 0; i < receivers.size(); ++i) {
        const InstructionType access = instrs[receivers[i].ip].GetType();
        // (a superinstruction, its operands are not this one's: field_links has it)
        if(access == LOAD_CLS_INST_INT_VAR || access == STOR_CLS_INST_INT_VAR) {
          continue;
        }
        const bool as_float = access == LOAD_FLOAT_VAR || access == STOR_FLOAT_VAR || access == COPY_FLOAT_VAR;
        const bool as_func = access == LOAD_FUNC_VAR || access == STOR_FUNC_VAR;
        int member = receivers[i].value;
        do {
          DeclaredType field;
          Fit fit = FieldOf(member, receivers[i].context, instrs[receivers[i].ip].GetOperand(), field);
          if(!Accept(fit, receivers[i].ip, L"a variable the object's class does not declare")) {
            return false;
          }
          if(field.kind != DK_ANY && ((as_func != (field.kind == DK_FUNCTION)) || (as_float && field.kind != DK_NUMBER))) {
            return Accept(REFUSED, receivers[i].ip, L"a variable used as another kind than its class declares");
          }
          member = type_ring[member];
        } while(member != receivers[i].value);
      }

      // what is stored to a variable, an element and a function value's, and what is
      // given to a function value called
      for(size_t i = 0; i < field_links.size(); ++i) {
        const FieldLink& link = field_links[i];
        int member = link.receiver;
        do {
          DeclaredType field;
          const Fit fit = FieldOf(member, link.context, link.index, field);
          if(!Accept(fit, link.ip, L"a variable the object's class does not declare")) {
            return false;
          }
          if(!link.load && fit == FITS) {
            UseType(link.value, field, link.ip, L"a value stored to a variable declared of another type");
          }
          member = type_ring[member];
        } while(member != link.receiver);
      }
      for(size_t i = 0; i < function_links.size(); ++i) {
        const FunctionLoad& link = function_links[i];
        int member = link.receiver;
        do {
          DeclaredType field;
          if(!link.load && FieldOf(member, INST, link.index, field) == FITS) {
            UseType(link.id, field, link.ip, L"a function value stored to a variable of another function type");
          }
          member = type_ring[member];
        } while(!link.load && member != link.receiver);
      }
      for(size_t i = 0; i < elem_links.size(); ++i) {
        const ElemLink& link = elem_links[i];
        int member = link.array;
        do {
          if(!link.load && types[member].kind == DK_OBJECTS) {
            UseType(link.value, ObjectOf(types[member].cls, types[member].term), link.ip, L"an object stored to an array of another class");
          }
          member = type_ring[member];
        } while(!link.load && member != link.array);
      }
      for(size_t i = 0; i < function_calls.size(); ++i) {
        const FunctionCall& call = function_calls[i];
        int member = call.id;
        do {
          if(call.args >= 0 && types[member].kind == DK_FUNCTION && types[member].term) {
            const std::vector<int> parts = context->terms[types[member].term].args;
            long at = call.args;
            const long end = call.args + call.words;
            for(size_t j = 0; j + 1 < parts.size() && at < end; ++j) {
              const DeclaredType want = TypeOfTerm(parts[j]);
              at += want.kind == DK_FUNCTION ? 1 : 0;
              if(at < end) {
                UseType(dyn_args[at++], want, call.ip, L"an argument of another type than the function value takes");
              }
            }
          }
          else if(call.args >= 0 && types[member].kind == DK_FUNCTION && types[member].func && FunctionWords(*types[member].func, words)) {
            long at = call.args;
            const long end = call.args + call.words;
            for(size_t j = 0; j + 1 < words.size() && at < end; ++j) {
              const DeclaredType want = TypeOfWord(words[j]);
              at += want.kind == DK_FUNCTION ? 1 : 0;
              if(at < end) {
                UseType(dyn_args[at++], want, call.ip, L"an argument of another type than the function value takes");
              }
            }
          }
          member = type_ring[member];
        } while(member != call.id);
      }

      if(!meet(true)) {
        return false;
      }

      // an array is read, written and handed to a trap as the kind it is: a Byte[] read as
      // a Float[] is read eight times past its end
      for(size_t i = 0; i < array_uses.size(); ++i) {
        int member = array_uses[i].value;
        do {
          const DeclaredType& have = types[member];
          Fit fit = REFUSED;
          if(have.kind == DK_NIL) {
            fit = FITS;
          }
          else if(have.kind == DK_ANY || have.kind == DK_PENDING || (have.kind == DK_OBJECT && have.cls == instructions::DCLR_CLASS_UNSAID)) {
            fit = UNPROVEN;
          }
          else if(have.kind == DK_OBJECTS || have.kind == DK_NEW_OBJECTS) {
            fit = (array_uses[i].allowed & AK_WORD) ? FITS : REFUSED;
          }
          else if(have.kind == DK_NUMBERS) {
            fit = (array_uses[i].allowed & have.cls) ? FITS : REFUSED;
          }
          if(!Accept(fit, array_uses[i].ip, L"an array used as one of another kind")) {
            return false;
          }
          member = type_ring[member];
        } while(member != array_uses[i].value);
      }
      return true;
    }

    // Load-time verification: each reference whose class is known against the class
    // its use needs. A receiver's is settled once every method has been walked
    // (Loader::Verify): whether the callee reads its instance is the callee's fact.
    inline bool Builder::CheckClasses() {
      if(!CLASS_RULES) {
        return true;
      }
      for(size_t i = 0; i < class_reqs.size(); ++i) {
        const ClassReq& req = class_reqs[i];
        ClassSet known;
        ClassesOf(req.value, known);
        for(uint8_t k = 0; k < known.n; ++k) {
          bool fits = false;
          if(req.any_of) {
            // "A|B": the classes of the library methods the trap is written in
            const wchar_t* at = req.any_of;
            while(*at && !fits) {
              const wchar_t* end = at;
              while(*end && *end != L'|') {
                ++end;
              }
              StackClass* cls = prgm->GetClass(std::wstring(at, end));
              fits = cls && Related(known.ids[k], cls->GetId());
              at = *end ? end + 1 : end;
            }
          }
          else {
            fits = Related(known.ids[k], req.cls);
          }
          if(!fits) {
            switch(req.kind) {
            case REQ_STORE:
              return Fail(req.ip, L"an object stored to a parameter of another class");
            case REQ_ARGUMENT:
              return Fail(req.ip, L"an object passed where the parameter is of another class");
            case REQ_RETURN:
              return Fail(req.ip, L"an object returned where the method returns another class");
            default:
              return Fail(req.ip, L"a trap given an object of another class than it reads");
            }
          }
        }
      }

      if(context) {
        // The instance, and the loads of a local that holds nothing else. (The
        // inliner parks a function's caller's instance in a local to hand it on,
        // and may use that local again for an object it does read: a local with
        // any other store is not taken for the instance, which only means fewer
        // callers are held to the callee's class.)
        //
        // This runs for every method of every program loaded. A method that read
        // a field through its instance reads its instance, which is all its
        // callers ask: that is most methods, and nothing is worked out for them.
        // For the rest it works in the builder's own tables and visits only what
        // can be the instance: the values LOAD_INST_MEM made (self_values) and
        // the loads and stores of locals. It used to make three vectors per
        // method and walk every value of the method twice. (Counts and tables are
        // taken into locals: the tables of bytes are written through, and the
        // compiler must otherwise read every vector's bounds again after each
        // such store.)
        const bool settled = frame_trap || reads_self_seen;
        std::vector<int>& roots = self_roots;
        char* is_self = nullptr;
        bool reads_self = settled;
        if(!settled) {
          scratch_is_self.assign(parent.size(), 0);
          is_self = scratch_is_self.data();
          roots.clear();
          // (a value's root carries 'from_self' exactly when a LOAD_INST_MEM value
          // was joined into it: Union passes the flag on)
          const size_t num_self = self_values.size();
          for(size_t i = 0; i < num_self; ++i) {
            const int v = Find(self_values[i]);
            if(!is_self[v]) {
              is_self[v] = 1;
              roots.push_back(v);
            }
          }
          // A local with no store holds nothing, so without stores no load is the
          // instance and the rest is skipped.
          const size_t num_stores = local_stores.size();
          if(num_stores > 0) {
            const LocalUse* stores = local_stores.data();
            size_t slots = locals.size();
            for(size_t i = 0; i < num_stores; ++i) {
              if(stores[i].id >= (long)slots) {
                slots = (size_t)stores[i].id + 1;
              }
            }
            // What each store stores: STORES_SELF for the instance, the one local the
            // value is a load of, or STORES_OTHER (no load, loads of two locals, or
            // of a slot that is no local). A local with a store of STORES_OTHER does
            // not hold the instance, and in most methods that is every local (a
            // parameter's store is one), so this pass usually settles it.
            // holds_self is 0 for a local with no store, 1 while every store could
            // be the instance, 2 once one could not, 3 once one is known to be.
            static const long STORES_SELF = -3;
            static const long STORES_OTHER = -1;
            scratch_holds_self.assign(slots, 0);
            char* holds_self = scratch_holds_self.data();
            scratch_stored.resize(num_stores);
            long* stored = scratch_stored.data();
            const Facts* fact = facts.data();
            const int* next = ring.data();
            size_t candidates = 0;
            for(size_t i = 0; i < num_stores; ++i) {
              const LocalUse& st = stores[i];
              stored[i] = STORES_OTHER;
              if(st.id < 0 || holds_self[st.id] == 2) {
                continue;
              }
              const int v = Find(st.value);
              if(fact[v].from_self) {
                stored[i] = STORES_SELF;
              }
              else {
                // the one local the values that met here are loads of
                long from = -1;
                int member = v;
                do {
                  const long id = fact[member].load_id;
                  if(id != -1) {
                    from = (id < 0 || id >= (long)slots || (from != -1 && from != id)) ? -2 : id;
                  }
                  member = next[member];
                }
                while(member != v && from != -2);
                if(from >= 0) {
                  stored[i] = from;
                }
              }
              if(stored[i] == STORES_OTHER) {
                candidates -= holds_self[st.id] == 1 ? 1 : 0;
                holds_self[st.id] = 2;
              }
              else if(holds_self[st.id] == 0) {
                holds_self[st.id] = 1;
                ++candidates;
              }
            }
            // a local with a store of a load of a local that does not hold the
            // instance no longer holds it either, until nothing changes
            for(bool changed = candidates > 0; changed; ) {
              changed = false;
              for(size_t i = 0; i < num_stores; ++i) {
                const LocalUse& st = stores[i];
                if(st.id >= 0 && holds_self[st.id] == 1 && stored[i] != STORES_SELF &&
                   (stored[i] < 0 || holds_self[stored[i]] != 1)) {
                  holds_self[st.id] = 2;
                  --candidates;
                  changed = true;
                }
              }
            }
            // What is left has only stores of the instance and of loads of one another,
            // and holds the instance when one of those stores is of the instance, or of
            // a load of a local that holds it (3). The rest are locals stored only from
            // each other, which hold what they started with, Nil: 'found := F(x) ?? found'
            // in a function, where 'found' has no other store, stores a load of 'found'
            // to 'found' (the call's result and that load meet in the temporary of the
            // '??'). Taken for the instance, the function "read its instance" at the
            // first use of 'found', and every call of it from another class was refused.
            size_t holders = 0;
            for(bool changed = candidates > 0; changed; ) {
              changed = false;
              for(size_t i = 0; i < num_stores; ++i) {
                const LocalUse& st = stores[i];
                if(st.id >= 0 && holds_self[st.id] == 1 &&
                   (stored[i] == STORES_SELF || (stored[i] >= 0 && holds_self[stored[i]] == 3))) {
                  holds_self[st.id] = 3;
                  ++holders;
                  changed = true;
                }
              }
            }
            // (the loads are looked at only when a local does hold the instance)
            if(holders > 0) {
              const size_t num_loads = local_loads.size();
              const LocalUse* loads = local_loads.data();
              for(size_t i = 0; i < num_loads; ++i) {
                const LocalUse& ld = loads[i];
                if(ld.id >= 0 && ld.id < (long)slots && holds_self[ld.id] == 3) {
                  const int v = Find(ld.value);
                  if(!is_self[v]) {
                    is_self[v] = 1;
                    roots.push_back(v);
                  }
                }
              }
            }
          }
          // the method reads its instance when any value that met one is consumed
          const size_t num_roots = roots.size();
          for(size_t i = 0; i < num_roots && !reads_self; ++i) {
            int member = roots[i];
            do {
              reads_self = facts[member].consumed;
              member = ring[member];
            }
            while(member != roots[i] && !reads_self);
          }
        }
        const long row = context->MethodRow(prgm, method);
        const size_t hands_first = context->handed.size();
        // (what a method that reads its instance hands it to changes nothing)
        const bool hands = !reads_self && row >= 0;
        const size_t num_calls = calls.size();
        const CallUse* call = calls.data();
        for(size_t i = 0; i < num_calls; ++i) {
          StackMethod* callee = call[i].callee;
          if(!callee || callee->IsVirtual() || !callee->GetClass()) {
            continue;
          }
          if(hands && is_self[Find(call[i].receiver)]) {
            context->handed.push_back(context->MethodRow(prgm, callee));
          }
          const ClassSet& known = claims[ClassFind(call[i].receiver)];
          if(known.n == 1) {
            const long callee_class = callee->GetClass()->GetId();
            // (a method of the receiver's own class, the usual call, is settled by
            // one compare)
            if(known.ids[0] != callee_class && !Related(known.ids[0], callee_class)) {
              context->receiver_checks.push_back({ method, call[i].ip, callee, known.ids[0] });
            }
          }
        }
        if(row >= 0) {
          VerifyContext::MethodFacts& own = context->methods[row];
          own.reads_self = reads_self;
          own.hands_first = static_cast<uint32_t>(hands_first);
          own.hands_end = static_cast<uint32_t>(context->handed.size());
          if(!reads_self && own.hands_end > own.hands_first) {
            context->hands_on.push_back(row);
          }
        }
      }
      return true;
    }

    inline void Builder::Run() {
      map->ok = true;
      map->height.assign(count, -1);
      map->pops.assign(count, -1);
      map->offset.assign(count, 0);
      map->andor.assign(count, RK_UNKNOWN);
      arena.clear();
      state_at.assign(count, 0);
      state_size.assign(count, 0);
      andor_state.assign(count, -1);
      if(verify) {
        try_state.assign(count, 0);
        tries.assign(1, { 0, 0, 0 });
      }
      cur_try = 0;
      seen.assign(count, false);
      if(verify) {
        // about one value an instruction: grow the per-value tables once
        const size_t values = static_cast<size_t>(count) + 16;
        parent.reserve(values);
        kind.reserve(values);
        use.reserve(values);
        elem.reserve(values);
        origin.reserve(values);
        deref.reserve(values);
        lit_ip.reserve(values);
        facts.reserve(values);
        class_parent.reserve(values);
        claims.reserve(values);
        tag.reserve(values);
        made_ip.reserve(values);
        ring.reserve(values);
        spelled.reserve(values);
        func_load_slot.reserve(values);
        edges.reserve(values + values / 4);
      }

      // locals by id: the and/or slot first when the method has one
      StackDclr** dclrs = method->GetDeclarations();
      const long num_dclrs = method->GetNumberDeclarations();
      if(method->HasAndOr()) {
        locals.push_back({ RK_UNKNOWN, RK_UNKNOWN });
        local_is_andor.push_back(true);
        local_types.push_back(DeclaredType());
        local_types.back().kind = DK_NUMBER;
      }
      for(long i = 0; i < num_dclrs; ++i) {
        if(dclrs[i]->type == FUNC_PARM) {
          locals.push_back({ RK_INT, RK_UNKNOWN, SHAPE_NONE, 1 });
          locals.push_back({ RK_REF, RK_UNKNOWN, SHAPE_NONE, 2 });
          local_is_andor.push_back(false);
          local_is_andor.push_back(false);
          local_types.push_back(TypeOf(dclrs[i]));
          local_types.push_back(DeclaredType());
          local_types.back().kind = DK_CLOSURE;
        }
        else {
          locals.push_back(DclrType(dclrs[i]->type));
          local_is_andor.push_back(false);
          local_types.push_back(TypeOf(dclrs[i]));
        }
      }

      StackClass* cls = method->GetClass();
      if(cls) {
        DclrLayout(cls->GetInstanceDeclarations(), cls->GetNumberInstanceDeclarations(), self_fields);
        DclrLayout(cls->GetClassDeclarations(), cls->GetNumberClassDeclarations(), class_fields);
        if(verify && method->IsLambda()) {
          const std::pair<int, StackDclr**> captures = cls->GetClosureDeclarations(static_cast<int>(method->GetId()));
          DclrLayout(captures.second, captures.first, closure_fields);
        }
      }

      if(count < 1) {
        Fail(0, L"a method with no instructions");
        return;
      }

      // An interpreted call leaves the arguments on the operand stack, and the
      // method's first instructions store them (the receiver went to mem[0])
      std::vector<int>& entry = entry_stack;
      entry.clear();
      std::vector<SlotType>& params = scratch_params;
      ParamWords(method, params);
      // the method's own signature, looked up once for all its parameters
      const VerifyContext::Signature* own_signature = nullptr;
      if(verify && context && (!params.empty() || method->GetParamCount() > 0)) {
        own_signature = &OwnSignature();
        ReadParamSlotClasses(*own_signature);
        size_t slot = method->HasAndOr() ? 1 : 0;
        size_t word = 0;
        for(long i = 0; i < method->GetNumberDeclarations() && word < params.size() && slot < local_types.size(); ++i) {
          const StackDclr* dclr = method->GetDeclarations()[i];
          local_types[slot] = ParamTypeOf(dclr, own_signature, word);
          const size_t words = dclr->type == FUNC_PARM ? 2 : 1;
          slot += words;
          word += words;
        }
      }
      std::vector<DeclaredType> param_types;
      for(size_t i = method->HasAndOr() ? 1 : 0; i < local_types.size(); ++i) {
        if(local_types[i].kind == DK_FUNCTION) {
          // (on the stack the closure is below the id)
          param_types.push_back(DeclaredType());
          param_types.back().kind = DK_CLOSURE;
          param_types.push_back(local_types[i++]);
        }
        else {
          param_types.push_back(local_types[i]);
        }
      }
      for(size_t i = 0; i < params.size(); ++i) {
        entry.push_back(NewValue(RK_UNKNOWN));
        if(verify && i < param_types.size()) {
          types[entry.back()] = param_types[i];
        }
        // the callers were held to the declarations (MTHD_CALL)
        if(verify) {
          Made(entry.back(), params[i].kind, params[i].shape);
          MadeArrayKind(entry.back(), params[i].ary);
          if(params[i].part == 1) {
            facts[entry.back()].made = F_FUNC;
          }
          else if(params[i].part == 2) {
            tag[entry.back()] = TAG_FUNC_WORD;
          }
          if(own_signature) {
            const VerifyContext::Signature& own = *own_signature;
            if(i < own.param_class.size()) {
              Claim(entry.back(), own.param_class[i]);
            }
            if(params[i].part == 1 && i < own.param_function.size() && !own.param_function[i].empty()) {
              spelled[entry.back()] = &own.param_function[i];
            }
          }
        }
      }
      // The and/or slot holds what the frame was entered with, zero, until a path
      // stores to it. Starting it as that value keeps one value on every path, so
      // what two paths stored meets where they join. Without it, a join first
      // reached by a path that had stored nothing had no value there, and what a
      // later path stored never met it: Query.Structured.SqlRun:Plain's slot was
      // typed Int where it held an object.
      Flow(0, 0, entry, method->HasAndOr() ? NewValue(RK_LIT) : -1);

      while(!worklist.empty() && map->ok) {
        const long ip = worklist.back();
        worklist.pop_back();
        Step(ip);
      }
      if(!map->ok) {
        return;
      }

      if(verify) {
        MeetLiveAndOrJoins();
      }

      ResolveLinks();

      if(verify) {
        for(size_t v = 0; v < parent.size(); ++v) {
          if(Find(static_cast<int>(v)) == static_cast<int>(v) && deref[v] && lit_ip[v] >= 0) {
            Fail(lit_ip[v], L"an integer literal used as a reference");
            return;
          }
        }
        if(!CheckOwnDeclarations() || !CheckFacts() || !CheckDeclaredTypes()) {
          return;
        }
      }

      // The operand stack has OP_HEADROOM (1024) words of room above a call's
      // arguments, checked once at entry (call_stack.h), and nothing inside the
      // method checks again. Joins at one height keep a loop from growing the stack,
      // so the deepest entry height bounds the method; a body that pushes past the
      // room writes beyond the reserved stack. The compiler cannot get near it: it
      // refuses nesting far below the limit, and a String literal, the one construct
      // that put a word on the stack for each of its elements, is built an element at
      // a time past 6 of them (STRING_LITERAL_STACK_MAX; one of 999 strings used to
      // compile and be refused here, and one of 512 under 496 waiting arguments).
      // What was left was the arguments of nested calls waiting for the innermost
      // one, which nothing counted: thirty-three calls of 32 arguments each, nested,
      // compiled and were refused here. obc now makes this same count over the code
      // it writes and reports the expression at its line (compiler/stack_depth.h;
      // the two counts are held equal over every image by
      // tools/fuzz/adhoc/obe_corpus_gate.py), so this only refuses a crafted image.
      if(verify) {
        size_t deepest = 0;
        for(long ip = 0; ip < count; ++ip) {
          if(seen[ip] && state_size[ip] > deepest) {
            deepest = state_size[ip];
          }
        }
        if(deepest > entry.size() + MAX_OPERAND_GROWTH) {
          Fail(0, L"the operand stack grows to " + std::to_wstring(deepest - entry.size()) +
                  L" words past the arguments, more than a call's room");
          return;
        }
        map->growth = static_cast<long>(deepest - entry.size());
      }

      // CONTRACT: a verifying build stops here. It has checked the method; it does
      // NOT fill the per-instruction tables below ('height' stays -1 everywhere,
      // 'offset', 'kinds' and 'andor' stay empty), because the loader reads none of
      // them. A caller that needs a height or a kind must build without 'verify', as
      // the collector, the JITs and Debugger::GotoTarget do. GotoTarget once built
      // with 'verify' and compared heights: all -1, so every line looked like the
      // start of a statement (programs/regression/dap_goto_test.py holds it).
      if(verify) {
        return;
      }

      for(long ip = 0; ip < count; ++ip) {
        if(!seen[ip]) {
          continue;
        }
        map->height[ip] = static_cast<int>(state_size[ip]);
        map->offset[ip] = static_cast<uint32_t>(map->kinds.size());
        for(size_t i = 0; i < state_size[ip]; ++i) {
          map->kinds.push_back(Effective(arena[state_at[ip] + i]));
        }
        if(andor_state[ip] >= 0) {
          map->andor[ip] = Effective(andor_state[ip]);
        }
      }
    }
  }

  inline RefMap* RefMap::Build(StackProgram* prgm, StackMethod* method, bool verify, VerifyContext* context) {
    RefMap* map = new RefMap;
    ref_map_detail::Builder builder(prgm, method, map, verify, context);
    builder.Run();
    return map;
  }

  inline bool RefMap::Verify(StackProgram* prgm, StackMethod* method, VerifyContext* context, std::wstring& why, long& where) {
    if(!context->map) {
      context->map = new RefMap;
    }
    RefMap* map = context->map;
    map->ok = false;
    map->error.clear();
    map->error_ip = -1;
    map->growth = -1;
    map->kinds.clear();
    if(!context->builder) {
      context->builder = new ref_map_detail::Builder(prgm, method, map, true, context);
    }
    else {
      context->builder->Reset(method, map);
    }
    context->builder->Run();
    // A walk that did not finish has checked nothing after the place it stopped, so it
    // refuses the program whatever stopped it: a method was let through unchecked with
    // an instruction in it the walk does not model (a JMP_TABLE_SLOT that is no table's).
    if(!map->ok) {
      why = map->error;
      where = map->error_ip;
      return true;
    }
    return false;
  }

  inline bool RefMap::VerifyClass(StackClass* cls, VerifyContext* context, std::wstring& why) {
    return context->builder && !context->builder->CheckClassDeclarations(cls, why);
  }

  inline VerifyContext::~VerifyContext() {
    delete builder;
    delete map;
  }

#endif
