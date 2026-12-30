/***************************************************************************
 * The type arguments of generic instances at run time.
 *
 * A 'Cell<Dog>' and a 'Cell<Cat>' are instances of one class, so the class an
 * object is of does not say which it is. Each generic instance keeps a small
 * number in one word of its own (StackClass::GetTypesSlot): the id of a
 * descriptor in this table. A cast or a type test that names type arguments
 * compares the two (docs/DESIGN_GENERIC_CAST_CHECK.md).
 *
 * A descriptor is {a class, the descriptors of its arguments}. Descriptors are
 * interned: two equal types have the same id, so the common comparison is one
 * of two numbers. Id 0 is "not known" and fits anything: an object made by
 * reflection, by native code or by the deserializer carries it, and so does
 * anything built from a method's own type parameter.
 *
 * What the code writes is a template, parsed once when the program loads
 * (ParseTemplate) from the text the compiler records beside the instruction:
 *
 *   o.Cell<o.Dog,>                  ground: an id, known at load
 *   o.Collection.Vector<o.$0,>      open: '$0' is the first type argument of the
 *                                   instance the method runs on, so the id is
 *                                   found when the instruction runs (Resolve)
 *   o.?   o.%T   o.&1$0   i   m.(..)~..   and any array      not known
 *
 * Threads. A descriptor is written once, in a chunk that is never moved or
 * freed while the table lives, and is published by the store of 'count'; a
 * reader takes no lock (Get checks the id against 'count', so an id it cannot
 * see yet reads as not known). Intern takes 'lock', a leaf: nothing is called
 * with it held that allocates from the managed heap, reaches a safepoint or
 * takes another lock, and the collector never takes it. The templates are
 * built while the program loads, before any thread runs its code; after that
 * only a template's one-entry cache changes, with a single atomic store.
 *
 * The table knows the program's classes through TypeClasses, which the loader
 * fills in, so it builds and is tested on its own (type_desc_test.cpp).
 ***************************************************************************/

#ifndef __TYPE_DESC_H__
#define __TYPE_DESC_H__

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

// How a type parameter is declared: the values the compiler writes in a class
// record (frontend::GenericVariance).
enum TypeVariance : unsigned char {
  TYPE_INVARIANT = 0,
  TYPE_COVARIANT = 1,      // 'out'
  TYPE_CONTRAVARIANT = 2   // 'in'
};

// What the table needs to know of the program's classes.
struct TypeClasses {
  // for each class id, the variance of each of its type parameters
  std::vector<std::vector<unsigned char> > variance;
  // a class's id by its full name, -1 for a class the program does not hold
  std::function<long(const std::wstring&)> class_id;
  // whether an instance of 'have' is one of 'want': the same class, a class below
  // it, or one that implements it
  std::function<bool(long, long)> is_a;
};

class TypeDescTable {
 public:
  // not known: fits anything
  static const uint32_t UNKNOWN = 0;
  // a type nested deeper than this, and a table larger than this, are not known
  static const int MAX_DEPTH = 16;
  static const uint32_t MAX_DESCRIPTORS = 1u << 20;
  // the most arguments a descriptor holds (instructions::MAX_TYPE_PARAMETERS)
  static const size_t MAX_ARGUMENTS = 64;

  struct Descriptor {
    long cls;               // the class's id, or -1 for a class the program does not hold
    uint32_t name;          // ... then which name it has (name_ids), else 0
    uint16_t argc;
    uint8_t has_unknown;    // an argument, at any depth, is not known
    uint8_t depth;          // 1 for a type with no arguments
    const uint32_t* args;   // argc ids
  };

 private:
  static const uint32_t CHUNK_BITS = 10;
  static const uint32_t CHUNK_SIZE = 1u << CHUNK_BITS;
  static const uint32_t MAX_CHUNKS = MAX_DESCRIPTORS >> CHUNK_BITS;
  static const size_t MATCH_CACHE_SIZE = 1024;

  // a template: what an instruction names, before the type parameters in it are known
  enum TemplateKind : unsigned char {
    TEMPLATE_UNKNOWN,
    TEMPLATE_GROUND,     // 'id'
    TEMPLATE_PARAMETER,  // '$n': the n-th argument of the instance's own type
    TEMPLATE_NODE        // a class given arguments, at least one of them open
  };

  struct Template {
    TemplateKind kind = TEMPLATE_UNKNOWN;
    uint32_t id = UNKNOWN;
    int parameter = -1;
    long cls = -1;
    uint32_t name = 0;
    std::vector<int> args;
    // the last instance type it was resolved for and what it came to: the instance's
    // id plus one in the high half, the result in the low; 0 for none
    std::atomic<uint64_t>* cache = nullptr;
  };

  TypeClasses classes;
  std::atomic<Descriptor*> chunks[MAX_CHUNKS];
  std::atomic<uint32_t> count;
  std::mutex lock;
  // under 'lock': the descriptors by what they hold, and the names of absent classes
  std::map<std::vector<long>, uint32_t> ids;
  std::map<std::wstring, uint32_t> name_ids;
  std::vector<uint32_t*> arg_blocks;
  // written at load only
  std::vector<Template*> templates;
  std::map<std::wstring, int> template_ids;
  std::map<std::pair<int, long>, int> owned_ids;
  // the texts that are not a type as the compiler writes one (IsMalformed)
  std::vector<int> malformed_ids;
  // while one text is parsed: it is not well formed; it nests too deep to be read
  bool parse_malformed = false;
  bool parse_too_deep = false;
  // (have, want) pairs already compared, each one word
  std::atomic<uint64_t> match_cache[MATCH_CACHE_SIZE];

  int Arity(long cls) const {
    return cls > -1 && (size_t)cls < classes.variance.size() ? (int)classes.variance[cls].size() : 0;
  }

  unsigned char Variance(long cls, size_t index) const {
    return cls > -1 && (size_t)cls < classes.variance.size() && index < classes.variance[cls].size() ?
      classes.variance[cls][index] : (unsigned char)TYPE_INVARIANT;
  }

  uint32_t NameId(const std::wstring& name) {
    std::lock_guard<std::mutex> guard(lock);
    return name_ids.insert(std::make_pair(name, (uint32_t)name_ids.size() + 1)).first->second;
  }

  int AddTemplate(Template* made) {
    templates.push_back(made);
    return (int)templates.size() - 1;
  }

  // one of "o.A.B<o.C,o.$0,>", "o.$0", "o.?", "i", "m.(o.$0,i,)~o.%T", each perhaps
  // followed by '*': 'at' is left after it. The index of its template.
  int ParseAt(const std::wstring& text, size_t& at, int depth) {
    Template* made = new Template;
    const int index = AddTemplate(made);
    if(depth > MAX_DEPTH) {
      at = text.size();
      parse_too_deep = true;
      return index;
    }

    if(at + 1 < text.size() && text[at] == L'o' && text[at + 1] == L'.') {
      const size_t end = (std::min)(text.find_first_of(L"<,>)*", at + 2), text.size());
      const std::wstring name = text.substr(at + 2, end - at - 2);
      at = end;
      if(!name.empty() && name[0] == L'$') {
        wchar_t* stop = nullptr;
        const long parameter = wcstol(name.c_str() + 1, &stop, 10);
        if(stop != name.c_str() + 1 && !*stop && parameter > -1 && (size_t)parameter < MAX_ARGUMENTS) {
          made->kind = TEMPLATE_PARAMETER;
          made->parameter = (int)parameter;
        }
        else {
          parse_malformed = true;
        }
      }
      else if(name.empty()) {
        parse_malformed = true;
      }
      // (a method's own type parameter '%T', a captured one '&1$0' and '?': not known)
      else if(!name.empty() && name[0] != L'%' && name[0] != L'&' && name != L"?") {
        std::vector<int> args;
        bool closed = true;
        if(at < text.size() && text[at] == L'<') {
          closed = false;
          for(++at; at < text.size() && text[at] != L'>';) {
            const size_t from = at;
            args.push_back(ParseAt(text, at, depth + 1));
            at += at < text.size() && text[at] == L',' ? 1 : 0;
            if(at == from) {
              break;
            }
          }
          if(at < text.size() && text[at] == L'>') {
            closed = true;
            ++at;
          }
        }
        const long cls = classes.class_id ? classes.class_id(name) : -1;
        // '<' with no '>', more arguments than a class can take, and a class the
        // program holds given a number of arguments it does not take
        if(!closed || args.size() > MAX_ARGUMENTS || (cls > -1 && !args.empty() && (int)args.size() != Arity(cls))) {
          parse_malformed = true;
        }
        if(closed && args.size() <= MAX_ARGUMENTS) {
          bool open = false;
          for(size_t i = 0; i < args.size(); ++i) {
            open = open || templates[args[i]]->kind == TEMPLATE_PARAMETER || templates[args[i]]->kind == TEMPLATE_NODE;
          }
          made->cls = cls;
          made->name = cls < 0 ? NameId(name) : 0;
          if(open) {
            made->kind = TEMPLATE_NODE;
            made->args = std::move(args);
            made->cache = new std::atomic<uint64_t>(0);
          }
          else {
            std::vector<uint32_t> arg_ids;
            for(size_t i = 0; i < args.size(); ++i) {
              arg_ids.push_back(templates[args[i]]->id);
            }
            made->id = Intern(made->cls, made->name, arg_ids);
            made->kind = made->id ? TEMPLATE_GROUND : TEMPLATE_UNKNOWN;
          }
        }
      }
    }
    else if(at + 2 < text.size() && text[at] == L'm' && text[at + 2] == L'(') {
      // a function type: not known, and skipped whole
      int nested = 0;
      for(at += 2; at < text.size(); ++at) {
        if(text[at] == L'(') {
          ++nested;
        }
        else if(text[at] == L')' && --nested == 0) {
          break;
        }
      }
      // ')~', then what it returns
      at = (std::min)(at + 2, text.size());
      ParseAt(text, at, depth + 1);
    }
    else if(at < text.size() && text[at] != L',' && text[at] != L'>' && text[at] != L')') {
      // a number, a character, a Bool, Nil
      ++at;
    }

    // an array of anything is not known
    if(at < text.size() && text[at] == L'*') {
      while(at < text.size() && text[at] == L'*') {
        ++at;
      }
      Template* array = new Template;
      return AddTemplate(array);
    }

    return index;
  }

  uint32_t ResolveAt(const Template* made, const Descriptor* self) {
    switch(made->kind) {
    case TEMPLATE_GROUND:
      return made->id;

    case TEMPLATE_PARAMETER:
      return self && made->parameter < (int)self->argc ? self->args[made->parameter] : UNKNOWN;

    case TEMPLATE_NODE: {
      uint32_t arg_ids[MAX_ARGUMENTS];
      const size_t argc = made->args.size();
      for(size_t i = 0; i < argc; ++i) {
        arg_ids[i] = ResolveAt(templates[made->args[i]], self);
      }
      return Intern(made->cls, made->name, arg_ids, argc);
    }

    default:
      return UNKNOWN;
    }
  }

  // 'have' is the same type as 'want', as far as both are known
  bool Same(uint32_t have, uint32_t want, int depth) const {
    if(have == want || !have || !want) {
      return true;
    }
    const Descriptor* left = Get(have);
    const Descriptor* right = Get(want);
    if(!left || !right) {
      return true;
    }
    // two different ids with nothing unknown in either are two different types
    if((!left->has_unknown && !right->has_unknown) || left->cls != right->cls || left->name != right->name) {
      return false;
    }
    // (a generic class named with no arguments says nothing of them)
    if(left->argc != right->argc || depth > MAX_DEPTH) {
      return true;
    }
    for(uint16_t i = 0; i < left->argc; ++i) {
      if(!Same(left->args[i], right->args[i], depth + 1)) {
        return false;
      }
    }
    return true;
  }

  // a value of type 'have' may be used as one of type 'want'
  bool Below(uint32_t have, uint32_t want, int depth) const {
    if(have == want || !have || !want) {
      return true;
    }
    const Descriptor* left = Get(have);
    const Descriptor* right = Get(want);
    if(!left || !right || depth > MAX_DEPTH) {
      return true;
    }

    if(left->cls != right->cls || left->name != right->name) {
      // A class the program does not hold has no place in the hierarchy the VM
      // knows. Otherwise the classes decide: 'from' and 'implements' name a class
      // without type arguments, so a class below another says nothing of the
      // arguments the other is given.
      if(left->cls < 0 || right->cls < 0 || !classes.is_a) {
        return true;
      }
      return classes.is_a(left->cls, right->cls);
    }

    if(left->argc != right->argc) {
      return true;
    }
    for(uint16_t i = 0; i < left->argc; ++i) {
      switch(Variance(left->cls, i)) {
      case TYPE_COVARIANT:
        if(!Below(left->args[i], right->args[i], depth + 1)) {
          return false;
        }
        break;

      case TYPE_CONTRAVARIANT:
        if(!Below(right->args[i], left->args[i], depth + 1)) {
          return false;
        }
        break;

      default:
        if(!Same(left->args[i], right->args[i], depth + 1)) {
          return false;
        }
        break;
      }
    }
    return true;
  }

 public:
  TypeDescTable() : count(1) {
    for(uint32_t i = 0; i < MAX_CHUNKS; ++i) {
      chunks[i].store(nullptr, std::memory_order_relaxed);
    }
    for(size_t i = 0; i < MATCH_CACHE_SIZE; ++i) {
      match_cache[i].store(0, std::memory_order_relaxed);
    }
  }

  ~TypeDescTable() {
    for(uint32_t i = 0; i < MAX_CHUNKS; ++i) {
      delete[] chunks[i].load(std::memory_order_relaxed);
    }
    for(size_t i = 0; i < arg_blocks.size(); ++i) {
      delete[] arg_blocks[i];
    }
    for(size_t i = 0; i < templates.size(); ++i) {
      delete templates[i]->cache;
      delete templates[i];
    }
  }

  TypeDescTable(const TypeDescTable&) = delete;
  TypeDescTable& operator=(const TypeDescTable&) = delete;

  // Before anything is parsed or interned.
  void SetClasses(const TypeClasses& c) {
    classes = c;
  }

  // the descriptors made so far, the one that is not known included
  uint32_t Size() const {
    return count.load(std::memory_order_acquire);
  }

  // The descriptor of an id, nullptr when the id is not known: 0, or a number the
  // table has not given out (a word a program or a native library wrote).
  const Descriptor* Get(uint32_t id) const {
    if(!id || id >= count.load(std::memory_order_acquire)) {
      return nullptr;
    }
    return chunks[id >> CHUNK_BITS].load(std::memory_order_acquire) + (id & (CHUNK_SIZE - 1));
  }

  // The id of a class given these arguments, made if there is none yet. Not known
  // when the arguments are not one for each of the class's type parameters, when
  // the type nests too deep, or when the table is full.
  uint32_t Intern(long cls, uint32_t name, const uint32_t* args, size_t argc) {
    if(argc > MAX_ARGUMENTS || (cls < 0 && !name)) {
      return UNKNOWN;
    }
    const int arity = Arity(cls);
    if(cls > -1 && argc && (int)argc != arity) {
      return UNKNOWN;
    }

    // a generic class named with no arguments: none of them is known
    bool has_unknown = cls > -1 && !argc && arity > 0;
    int depth = 1;
    for(size_t i = 0; i < argc; ++i) {
      const Descriptor* arg = Get(args[i]);
      if(!arg) {
        has_unknown = true;
      }
      else {
        has_unknown = has_unknown || arg->has_unknown;
        depth = (std::max)(depth, arg->depth + 1);
      }
    }
    if(depth > MAX_DEPTH) {
      return UNKNOWN;
    }

    std::vector<long> key;
    key.reserve(argc + 2);
    key.push_back(cls);
    key.push_back((long)name);
    for(size_t i = 0; i < argc; ++i) {
      // (an id the table never gave out is the same as none)
      key.push_back(Get(args[i]) ? (long)args[i] : 0);
    }

    std::lock_guard<std::mutex> guard(lock);
    const std::map<std::vector<long>, uint32_t>::const_iterator found = ids.find(key);
    if(found != ids.end()) {
      return found->second;
    }

    const uint32_t id = count.load(std::memory_order_relaxed);
    if(id >= MAX_DESCRIPTORS) {
      return UNKNOWN;
    }
    Descriptor* chunk = chunks[id >> CHUNK_BITS].load(std::memory_order_relaxed);
    if(!chunk) {
      chunk = new Descriptor[CHUNK_SIZE]();
      chunks[id >> CHUNK_BITS].store(chunk, std::memory_order_release);
    }
    uint32_t* held = nullptr;
    if(argc) {
      held = new uint32_t[argc];
      for(size_t i = 0; i < argc; ++i) {
        held[i] = (uint32_t)key[i + 2];
      }
      arg_blocks.push_back(held);
    }
    Descriptor& made = chunk[id & (CHUNK_SIZE - 1)];
    made.cls = cls;
    made.name = name;
    made.argc = (uint16_t)argc;
    made.has_unknown = has_unknown ? 1 : 0;
    made.depth = (uint8_t)depth;
    made.args = held;
    ids.insert(std::make_pair(key, id));
    // published: a reader that sees the new count sees the descriptor whole
    count.store(id + 1, std::memory_order_release);
    return id;
  }

  uint32_t Intern(long cls, uint32_t name, const std::vector<uint32_t>& args) {
    return Intern(cls, name, args.empty() ? nullptr : &args[0], args.size());
  }

  // The template of a type as the compiler records it ('o.Cell<o.Dog,>'), parsed
  // once for each text. While the program loads only.
  int ParseTemplate(const std::wstring& text) {
    const std::map<std::wstring, int>::const_iterator found = template_ids.find(text);
    if(found != template_ids.end()) {
      return found->second;
    }
    size_t at = 0;
    parse_malformed = parse_too_deep = false;
    int index = ParseAt(text, at, 1);
    // (text left over: not a type the compiler writes)
    if(at != text.size()) {
      index = AddTemplate(new Template);
      parse_malformed = true;
    }
    // (a type nested too deep is not read to its end: nothing is said of its form)
    if(parse_malformed && !parse_too_deep) {
      malformed_ids.push_back(index);
    }
    template_ids[text] = index;
    return index;
  }

  // Whether the text a template was parsed from is not a type as the compiler writes
  // one: a '<' that is not closed, text after the type, a class given a number of
  // arguments it does not take, a type parameter that is no number. Such a template
  // stands for a type that is not known, as does one that is well formed and says
  // nothing ('o.?', a method's own 'o.%T', an array, a class the program does not
  // hold): the loader tells the two apart with this and refuses the first.
  bool IsMalformed(int index) const {
    for(size_t i = 0; i < malformed_ids.size(); ++i) {
      if(malformed_ids[i] == index) {
        return true;
      }
    }
    return false;
  }

  bool IsTemplate(int index) const {
    return index > -1 && (size_t)index < templates.size();
  }

  // A template that names a type parameter, for the methods of one class: the same
  // type with a cache of its own. What Resolve leaves in a cache is then always the
  // answer for an instance of that class, which is what lets compiled code read the
  // cache itself (TemplateCache). While the program loads only.
  int OwnedTemplate(int index, long owner) {
    if(!IsOpen(index) || !templates[index]->cache) {
      return index;
    }
    const std::pair<int, long> key(index, owner);
    const std::map<std::pair<int, long>, int>::const_iterator found = owned_ids.find(key);
    if(found != owned_ids.end()) {
      return found->second;
    }
    Template* owned = new Template;
    owned->kind = templates[index]->kind;
    owned->id = templates[index]->id;
    owned->parameter = templates[index]->parameter;
    owned->cls = templates[index]->cls;
    owned->name = templates[index]->name;
    owned->args = templates[index]->args;
    owned->cache = new std::atomic<uint64_t>(0);
    const int made = AddTemplate(owned);
    owned_ids[key] = made;
    return made;
  }

  // Where Resolve keeps the last answer of a template that names a type parameter,
  // nullptr for any other: one word, the id of the instance's own type plus one in
  // the high half and the id the template came to in the low, 0 while there is none.
  // Compiled code compares the high half with the word of the instance it runs on
  // and, when they are the same, has the id without a call (JitAmd64::EmitNewObjectInline).
  // The address holds for as long as the table does.
  const std::atomic<uint64_t>* TemplateCache(int index) const {
    return IsTemplate(index) ? templates[index]->cache : nullptr;
  }

  // whether the template names a type parameter of the instance's class ('$0'), so
  // that what it stands for is only known where an instance of that class runs it
  bool IsOpen(int index) const {
    return IsTemplate(index) && (templates[index]->kind == TEMPLATE_PARAMETER || templates[index]->kind == TEMPLATE_NODE);
  }

  // the highest type parameter a template names ('$2': 2), -1 when it names none
  int MaxParameter(int index) const {
    if(!IsTemplate(index)) {
      return -1;
    }
    const Template* made = templates[index];
    int highest = made->kind == TEMPLATE_PARAMETER ? made->parameter : -1;
    if(made->kind == TEMPLATE_NODE) {
      for(size_t i = 0; i < made->args.size(); ++i) {
        highest = (std::max)(highest, MaxParameter(made->args[i]));
      }
    }
    return highest;
  }

  // the id a template with no type parameter in it stands for, wherever it runs
  uint32_t GroundId(int index) const {
    return IsTemplate(index) && templates[index]->kind == TEMPLATE_GROUND ? templates[index]->id : UNKNOWN;
  }

  // the class a template names at its top, -1 when it names none the program holds
  long TemplateClass(int index) const {
    if(!IsTemplate(index)) {
      return -1;
    }
    const Template* made = templates[index];
    if(made->kind == TEMPLATE_GROUND) {
      const Descriptor* named = Get(made->id);
      return named ? named->cls : -1;
    }
    return made->kind == TEMPLATE_NODE ? made->cls : -1;
  }

  // The id a template stands for in a method of class 'owner' run on an instance
  // whose own id is 'self'. The instance's type arguments are those of 'owner' only
  // when it is an instance of exactly that class; otherwise each '$n' is not known.
  uint32_t Resolve(int index, uint32_t self, long owner) {
    if(!IsTemplate(index)) {
      return UNKNOWN;
    }
    const Template* made = templates[index];
    if(made->kind == TEMPLATE_GROUND) {
      return made->id;
    }
    if(made->kind == TEMPLATE_UNKNOWN) {
      return UNKNOWN;
    }

    const Descriptor* instance = Get(self);
    if(!instance || instance->cls != owner || owner < 0) {
      instance = nullptr;
      self = UNKNOWN;
    }
    const uint64_t tag = ((uint64_t)self + 1) << 32;
    if(made->cache) {
      const uint64_t cached = made->cache->load(std::memory_order_relaxed);
      if((cached & 0xffffffff00000000ULL) == tag) {
        return (uint32_t)cached;
      }
    }
    const uint32_t id = ResolveAt(made, instance);
    if(made->cache) {
      made->cache->store(tag | id, std::memory_order_relaxed);
    }
    return id;
  }

  // Whether an instance whose own id is 'have' may be used as the type 'want' a
  // cast or a type test names. Both are of the same class when this is asked (a
  // class below the one named was given no type arguments by name), and each type
  // parameter is held to its variance: equal, a type below for 'out', one above for
  // 'in'. What is not known fits.
  bool Fits(uint32_t have, uint32_t want) {
    if(have == want || !have || !want) {
      return true;
    }
    const uint64_t pair = ((uint64_t)have << 32) | want;
    std::atomic<uint64_t>& cached = match_cache[(have * 0x9e3779b1u ^ want) & (MATCH_CACHE_SIZE - 1)];
    // an id is below 2^20, so the top bits of the pair are free for the answer
    const uint64_t seen = cached.load(std::memory_order_relaxed);
    if((seen & 0x3fffffffffffffffULL) == pair && (seen >> 62)) {
      return (seen >> 62) == 1;
    }
    const bool fits = Below(have, want, 1);
    cached.store(pair | ((uint64_t)(fits ? 1 : 2) << 62), std::memory_order_relaxed);
    return fits;
  }

  // 'Cell<Dog>', for a message; '?' for what is not known
  std::wstring Format(uint32_t id, const std::function<std::wstring(long)>& class_name) {
    const Descriptor* named = Get(id);
    if(!named) {
      return L"?";
    }
    std::wstring text;
    if(named->cls > -1) {
      text = class_name ? class_name(named->cls) : std::to_wstring(named->cls);
    }
    else {
      std::lock_guard<std::mutex> guard(lock);
      for(std::map<std::wstring, uint32_t>::const_iterator each = name_ids.begin(); each != name_ids.end(); ++each) {
        if(each->second == named->name) {
          text = each->first;
          break;
        }
      }
    }
    if(named->argc) {
      text += L'<';
      for(uint16_t i = 0; i < named->argc; ++i) {
        text += (i ? L"," : L"") + Format(named->args[i], class_name);
      }
      text += L'>';
    }
    return text;
  }
};

#endif
