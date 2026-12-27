/***************************************************************************
 * Unit tests for the table of run-time type arguments (type_desc.h).
 *
 * Build and run:
 *   g++ -O2 -std=c++23 -Wall -Wextra -pthread -o type_desc_test type_desc_test.cpp && ./type_desc_test
 *
 * The table is what a cast of a generic instance will be decided by, so what it
 * must never do is refuse a cast that is right: every answer it cannot prove is
 * "fits". The tests pin that for what is not known at each level, and pin the
 * refusals for what is known.
 ***************************************************************************/

#include "type_desc.h"

#include <cstdio>
#include <thread>

static int failures = 0;

static void check(const char* what, bool cond) {
  if(cond) {
    std::printf("  [PASS] %s\n", what);
  }
  else {
    std::printf("  [FAIL] %s\n", what);
    ++failures;
  }
}

// The program the tests run against:
//   Animal, Dog from Animal, Cat from Animal, Speaker (an interface Dog implements)
//   Cell<T>, Pair<A, B>, Producer<out T>, Consumer<in T>, Kennel from Cell (no arguments)
enum { ANIMAL, DOG, CAT, SPEAKER, CELL, PAIR, PRODUCER, CONSUMER, KENNEL, CLASS_COUNT };

static const wchar_t* const NAMES[CLASS_COUNT] = {
  L"Animal", L"Dog", L"Cat", L"Speaker", L"Cell", L"Sample.Pair", L"Producer", L"Consumer", L"Kennel"
};

static TypeClasses Classes() {
  TypeClasses classes;
  classes.variance.resize(CLASS_COUNT);
  classes.variance[CELL].push_back(TYPE_INVARIANT);
  classes.variance[PAIR].push_back(TYPE_INVARIANT);
  classes.variance[PAIR].push_back(TYPE_INVARIANT);
  classes.variance[PRODUCER].push_back(TYPE_COVARIANT);
  classes.variance[CONSUMER].push_back(TYPE_CONTRAVARIANT);
  classes.class_id = [](const std::wstring& name) {
    for(long i = 0; i < CLASS_COUNT; ++i) {
      if(name == NAMES[i]) {
        return i;
      }
    }
    return -1L;
  };
  classes.is_a = [](long have, long want) {
    return have == want || ((have == DOG || have == CAT) && want == ANIMAL) || (have == DOG && want == SPEAKER) ||
           (have == KENNEL && want == CELL);
  };
  return classes;
}

static std::wstring Name(long cls) {
  return NAMES[cls];
}

// the id of a type with no type parameter in it
static uint32_t Id(TypeDescTable& table, const wchar_t* text) {
  return table.GroundId(table.ParseTemplate(text));
}

static void TestIntern() {
  std::printf("interning\n");
  TypeDescTable table;
  table.SetClasses(Classes());

  const uint32_t cell_dog = Id(table, L"o.Cell<o.Dog,>");
  check("a ground type has an id", cell_dog != TypeDescTable::UNKNOWN);
  check("the same text has the same id", cell_dog == Id(table, L"o.Cell<o.Dog,>"));
  check("another argument, another id", cell_dog != Id(table, L"o.Cell<o.Cat,>"));
  const uint32_t dog = Id(table, L"o.Dog");
  check("the same type built by hand has the same id", table.Intern(CELL, 0, std::vector<uint32_t>(1, dog)) == cell_dog);
  const TypeDescTable::Descriptor* held = table.Get(cell_dog);
  check("the descriptor holds its class and argument", held && held->cls == CELL && held->argc == 1 && held->args[0] == dog &&
        !held->has_unknown && held->depth == 2);
  check("nested arguments", table.Format(Id(table, L"o.Sample.Pair<o.Cell<o.Dog,>,o.Producer<o.Cat,>,>"), Name) ==
        L"Sample.Pair<Cell<Dog>,Producer<Cat>>");

  check("id 0 has no descriptor", table.Get(0) == nullptr);
  check("an id never given out has no descriptor", table.Get(table.Size()) == nullptr && table.Get(0xffffffffu) == nullptr);
  check("the wrong number of arguments is not known", Id(table, L"o.Cell<o.Dog,o.Cat,>") == TypeDescTable::UNKNOWN &&
        Id(table, L"o.Sample.Pair<o.Dog,>") == TypeDescTable::UNKNOWN);
  check("arguments for a class that takes none are not known", Id(table, L"o.Dog<o.Cat,>") == TypeDescTable::UNKNOWN);

  const uint32_t cell_some = Id(table, L"o.Cell<o.?,>");
  check("an argument that is not known still makes a type", cell_some != TypeDescTable::UNKNOWN && table.Get(cell_some)->has_unknown);
  check("a method's own type parameter is not known", Id(table, L"o.Cell<o.%T,>") == cell_some);
  check("a captured type parameter is not known", Id(table, L"o.Cell<o.&1$0,>") == cell_some);
  check("an array argument is not known", Id(table, L"o.Cell<o.Dog*,>") == cell_some && Id(table, L"o.Cell<i*,>") == cell_some);
  check("a function argument is not known", Id(table, L"o.Cell<m.(o.Dog,i,)~o.Cat,>") == cell_some);
  check("a number argument is not known", Id(table, L"o.Cell<i,>") == cell_some);
  check("an array of a generic is not known", Id(table, L"o.Cell<o.Dog,>*") == TypeDescTable::UNKNOWN);
  check("a generic class with no arguments says none of them", table.Get(Id(table, L"o.Cell"))->has_unknown);
  check("unknown inside is seen outside", table.Get(Id(table, L"o.Sample.Pair<o.Dog,o.Cell<o.?,>,>"))->has_unknown);

  const uint32_t cell_wolf = Id(table, L"o.Cell<o.Wolf,>");
  check("a class the program does not hold is held by name", cell_wolf != TypeDescTable::UNKNOWN && cell_wolf != cell_some &&
        cell_wolf == Id(table, L"o.Cell<o.Wolf,>") && cell_wolf != Id(table, L"o.Cell<o.Fox,>"));
  check("... and printed by it", table.Format(cell_wolf, Name) == L"Cell<Wolf>");

  check("text cut short is not known", Id(table, L"o.Cell<o.Dog,") == TypeDescTable::UNKNOWN && Id(table, L"o.Cell<") == TypeDescTable::UNKNOWN &&
        Id(table, L"o.") == TypeDescTable::UNKNOWN && Id(table, L"") == TypeDescTable::UNKNOWN && Id(table, L"o") == TypeDescTable::UNKNOWN);
  check("text with something after it is not known", Id(table, L"o.Cell<o.Dog,>x") == TypeDescTable::UNKNOWN);
  for(size_t cut = 0; cut < 40; ++cut) {
    // (every prefix parses to something, and nothing is read past the end)
    table.ParseTemplate(std::wstring(L"o.Sample.Pair<o.Cell<o.$0,>,m.(o.Dog,)~o.Cat*,>").substr(0, cut));
  }
  check("every prefix of a type parses", true);

  std::wstring deep = L"o.Dog";
  for(int i = 0; i < 40; ++i) {
    deep = L"o.Cell<" + deep + L",>";
  }
  check("a type nested too deep is not known", Id(table, deep.c_str()) == TypeDescTable::UNKNOWN);
  std::wstring shallow = L"o.Dog";
  for(int i = 0; i < 8; ++i) {
    shallow = L"o.Cell<" + shallow + L",>";
  }
  check("... and one that is not is", Id(table, shallow.c_str()) != TypeDescTable::UNKNOWN);
}

static void TestTemplates() {
  std::printf("templates\n");
  TypeDescTable table;
  table.SetClasses(Classes());

  const int ground = table.ParseTemplate(L"o.Cell<o.Dog,>");
  const int open = table.ParseTemplate(L"o.Cell<o.$0,>");
  const int swapped = table.ParseTemplate(L"o.Sample.Pair<o.$1,o.Cell<o.$0,>,>");
  const int bare = table.ParseTemplate(L"o.$1");
  check("a type with no parameter is not open", !table.IsOpen(ground) && table.GroundId(ground) != TypeDescTable::UNKNOWN);
  check("a type with a parameter is open", table.IsOpen(open) && table.IsOpen(swapped) && table.IsOpen(bare) &&
        table.GroundId(open) == TypeDescTable::UNKNOWN);
  check("a template names its class", table.TemplateClass(ground) == CELL && table.TemplateClass(open) == CELL &&
        table.TemplateClass(swapped) == PAIR && table.TemplateClass(bare) == -1);
  check("a method's own parameter does not make a type open", !table.IsOpen(table.ParseTemplate(L"o.Cell<o.%T,>")));

  const uint32_t pair_dog_cat = Id(table, L"o.Sample.Pair<o.Dog,o.Cat,>");
  const uint32_t cell_dog = Id(table, L"o.Cell<o.Dog,>");
  check("a ground template is the same wherever it runs", table.Resolve(ground, pair_dog_cat, PAIR) == cell_dog &&
        table.Resolve(ground, 0, PAIR) == cell_dog);
  check("'$0' is the instance's first argument", table.Resolve(open, pair_dog_cat, PAIR) == cell_dog);
  check("... again, from the cache", table.Resolve(open, pair_dog_cat, PAIR) == cell_dog);
  check("... and another instance's is another type", table.Resolve(open, Id(table, L"o.Sample.Pair<o.Cat,o.Dog,>"), PAIR) ==
        Id(table, L"o.Cell<o.Cat,>"));
  check("... then the first again", table.Resolve(open, pair_dog_cat, PAIR) == cell_dog);
  check("parameters in any place", table.Resolve(swapped, pair_dog_cat, PAIR) == Id(table, L"o.Sample.Pair<o.Cat,o.Cell<o.Dog,>,>"));
  check("a bare parameter is the argument itself", table.Resolve(bare, pair_dog_cat, PAIR) == Id(table, L"o.Cat"));

  const uint32_t cell_some = Id(table, L"o.Cell<o.?,>");
  check("an instance that is not known gives unknown arguments", table.Resolve(open, 0, PAIR) == cell_some);
  check("an instance of another class gives unknown arguments", table.Resolve(open, cell_dog, PAIR) == cell_some);
  check("... and the cache does not answer for the first", table.Resolve(open, pair_dog_cat, PAIR) == cell_dog);
  check("a parameter the instance has no argument for is not known", table.Resolve(table.ParseTemplate(L"o.Cell<o.$5,>"), pair_dog_cat, PAIR) == cell_some);
  check("an instance with an unknown argument passes it on", table.Resolve(open, Id(table, L"o.Sample.Pair<o.?,o.Cat,>"), PAIR) == cell_some);
  check("no template, no type", table.Resolve(-1, pair_dog_cat, PAIR) == TypeDescTable::UNKNOWN &&
        table.Resolve(1000000, pair_dog_cat, PAIR) == TypeDescTable::UNKNOWN);

  // The cache compiled code reads: {the instance's id + 1, the answer}. A class's
  // methods have a template of their own, so the word is only ever the answer for an
  // instance of that class.
  const int in_pair = table.OwnedTemplate(open, PAIR);
  const int in_cell = table.OwnedTemplate(open, CELL);
  check("a class's methods have their own template of a type", in_pair != open && in_cell != in_pair &&
        table.OwnedTemplate(open, PAIR) == in_pair && table.OwnedTemplate(ground, PAIR) == ground);
  check("... which is the same type", table.IsOpen(in_pair) && table.TemplateClass(in_pair) == CELL && table.MaxParameter(in_pair) == 0);
  const std::atomic<uint64_t>* cache = table.TemplateCache(in_pair);
  check("a ground template has no cache, an open one starts empty", !table.TemplateCache(ground) && !table.TemplateCache(-1) &&
        cache && cache->load() == 0 && cache != table.TemplateCache(in_cell));
  check("the cache holds the instance's id plus one, and the answer", table.Resolve(in_pair, pair_dog_cat, PAIR) == cell_dog &&
        cache->load() == ((((uint64_t)pair_dog_cat + 1) << 32) | cell_dog));
  check("an instance of another class is cached as one that is not known", table.Resolve(in_pair, cell_dog, PAIR) == cell_some &&
        cache->load() == ((1ULL << 32) | cell_some));
  check("... so the word an instance holds never matches an answer that is not its own",
        (cache->load() >> 32) != (uint64_t)cell_dog + 1 && table.TemplateCache(in_cell)->load() == 0);
}

static void TestFits() {
  std::printf("fitting\n");
  TypeDescTable table;
  table.SetClasses(Classes());

  const uint32_t cell_dog = Id(table, L"o.Cell<o.Dog,>");
  const uint32_t cell_cat = Id(table, L"o.Cell<o.Cat,>");
  const uint32_t cell_animal = Id(table, L"o.Cell<o.Animal,>");
  const uint32_t cell_some = Id(table, L"o.Cell<o.?,>");
  check("a type fits itself", table.Fits(cell_dog, cell_dog));
  check("Cell<Dog> is no Cell<Cat>", !table.Fits(cell_dog, cell_cat));
  check("... asked twice", !table.Fits(cell_dog, cell_cat));
  check("Cell<Dog> is no Cell<Animal>: the parameter is invariant", !table.Fits(cell_dog, cell_animal) && !table.Fits(cell_animal, cell_dog));
  check("what is not known fits", table.Fits(0, cell_cat) && table.Fits(cell_dog, 0) && table.Fits(0, 0));
  check("an unknown argument fits", table.Fits(cell_some, cell_cat) && table.Fits(cell_dog, cell_some));
  check("an id never given out fits", table.Fits(0xfffffu, cell_cat) && table.Fits(cell_dog, 0x7fffffffu));
  check("a class with no arguments named fits", table.Fits(Id(table, L"o.Cell"), cell_cat) && table.Fits(cell_dog, Id(table, L"o.Cell")));

  check("nested: Cell<Cell<Dog>> is no Cell<Cell<Cat>>", !table.Fits(Id(table, L"o.Cell<o.Cell<o.Dog,>,>"), Id(table, L"o.Cell<o.Cell<o.Cat,>,>")));
  check("nested: an unknown argument inside fits", table.Fits(Id(table, L"o.Cell<o.Cell<o.?,>,>"), Id(table, L"o.Cell<o.Cell<o.Cat,>,>")));
  check("nested: the known argument beside an unknown one is still held", !table.Fits(Id(table, L"o.Sample.Pair<o.Dog,o.?,>"), Id(table, L"o.Sample.Pair<o.Cat,o.Dog,>")) &&
        table.Fits(Id(table, L"o.Sample.Pair<o.Dog,o.?,>"), Id(table, L"o.Sample.Pair<o.Dog,o.Cat,>")));
  check("nested: an unknown argument inside does not excuse another class", !table.Fits(Id(table, L"o.Cell<o.Cell<o.?,>,>"), Id(table, L"o.Cell<o.Producer<o.Cat,>,>")));

  const uint32_t producer_dog = Id(table, L"o.Producer<o.Dog,>");
  const uint32_t producer_animal = Id(table, L"o.Producer<o.Animal,>");
  check("'out': Producer<Dog> is a Producer<Animal>", table.Fits(producer_dog, producer_animal));
  check("'out': Producer<Animal> is no Producer<Dog>", !table.Fits(producer_animal, producer_dog));
  check("'out': Producer<Dog> is a Producer<Speaker>", table.Fits(producer_dog, Id(table, L"o.Producer<o.Speaker,>")));
  check("'out': Producer<Cat> is no Producer<Dog>", !table.Fits(Id(table, L"o.Producer<o.Cat,>"), producer_dog));
  check("'out', nested: Producer<Producer<Dog>> is a Producer<Producer<Animal>>", table.Fits(Id(table, L"o.Producer<o.Producer<o.Dog,>,>"),
        Id(table, L"o.Producer<o.Producer<o.Animal,>,>")));
  check("'out' over an invariant class: Producer<Cell<Dog>> is no Producer<Cell<Animal>>", !table.Fits(Id(table, L"o.Producer<o.Cell<o.Dog,>,>"),
        Id(table, L"o.Producer<o.Cell<o.Animal,>,>")));
  check("an invariant class over 'out': Cell<Producer<Dog>> is no Cell<Producer<Animal>>", !table.Fits(Id(table, L"o.Cell<o.Producer<o.Dog,>,>"),
        Id(table, L"o.Cell<o.Producer<o.Animal,>,>")));
  check("'out': a class below one given arguments fits", table.Fits(Id(table, L"o.Producer<o.Kennel,>"), Id(table, L"o.Producer<o.Cell<o.Dog,>,>")));

  const uint32_t consumer_dog = Id(table, L"o.Consumer<o.Dog,>");
  const uint32_t consumer_animal = Id(table, L"o.Consumer<o.Animal,>");
  check("'in': Consumer<Animal> is a Consumer<Dog>", table.Fits(consumer_animal, consumer_dog));
  check("'in': Consumer<Dog> is no Consumer<Animal>", !table.Fits(consumer_dog, consumer_animal));
  check("'in' inside 'out' turns round", table.Fits(Id(table, L"o.Producer<o.Consumer<o.Animal,>,>"), Id(table, L"o.Producer<o.Consumer<o.Dog,>,>")) &&
        !table.Fits(Id(table, L"o.Producer<o.Consumer<o.Dog,>,>"), Id(table, L"o.Producer<o.Consumer<o.Animal,>,>")));
  check("'in' inside 'in' turns back", table.Fits(Id(table, L"o.Consumer<o.Consumer<o.Dog,>,>"), Id(table, L"o.Consumer<o.Consumer<o.Animal,>,>")));

  check("a class the program does not hold: equal by name, unequal otherwise", table.Fits(Id(table, L"o.Cell<o.Wolf,>"), Id(table, L"o.Cell<o.Wolf,>")) &&
        !table.Fits(Id(table, L"o.Cell<o.Wolf,>"), Id(table, L"o.Cell<o.Fox,>")) && !table.Fits(Id(table, L"o.Cell<o.Wolf,>"), cell_dog));
  check("... and under 'out' it is not known to be below anything, so it fits", table.Fits(Id(table, L"o.Producer<o.Wolf,>"), producer_animal));

  // every pair, twice: the second answer comes from the cache and must be the first
  std::vector<uint32_t> all;
  for(uint32_t id = 0; id < table.Size(); ++id) {
    all.push_back(id);
  }
  bool stable = true;
  std::vector<bool> first;
  for(size_t i = 0; i < all.size(); ++i) {
    for(size_t j = 0; j < all.size(); ++j) {
      first.push_back(table.Fits(all[i], all[j]));
    }
  }
  for(size_t i = 0, k = 0; i < all.size(); ++i) {
    for(size_t j = 0; j < all.size(); ++j, ++k) {
      stable = stable && table.Fits(all[i], all[j]) == first[k];
    }
  }
  check("the cache gives the answer it was given, for every pair", stable);
}

static void TestLimits() {
  std::printf("limits\n");
  TypeDescTable table;
  table.SetClasses(Classes());

  // fill the table with classes the program does not hold, each known by a number
  const uint32_t dog = Id(table, L"o.Dog");
  const uint32_t cell_dog = Id(table, L"o.Cell<o.Dog,>");
  uint32_t last = dog;
  uint32_t name = 1;
  while(table.Size() < TypeDescTable::MAX_DESCRIPTORS) {
    last = table.Intern(-1, name++, nullptr, 0);
    if(!last) {
      break;
    }
  }
  check("the table fills to its cap", table.Size() == TypeDescTable::MAX_DESCRIPTORS && last == TypeDescTable::MAX_DESCRIPTORS - 1);
  check("past the cap a new type is not known", table.Intern(-1, name, nullptr, 0) == TypeDescTable::UNKNOWN &&
        table.Intern(CELL, 0, std::vector<uint32_t>(1, last)) == TypeDescTable::UNKNOWN && table.Size() == TypeDescTable::MAX_DESCRIPTORS);
  check("... and a type made before it is still found", table.Intern(CELL, 0, std::vector<uint32_t>(1, dog)) == cell_dog &&
        table.Intern(-1, 1, nullptr, 0) != TypeDescTable::UNKNOWN);
  check("what was made before the cap still reads", table.Get(last) && table.Get(last)->name == name - 1 && table.Get(dog)->cls == DOG);
  check("... and what is not known still fits", table.Fits(cell_dog, table.Intern(CELL, 0, std::vector<uint32_t>(1, last))));
  check("a class with neither an id nor a name is not known", table.Intern(-1, 0, nullptr, 0) == TypeDescTable::UNKNOWN);

  // depth: Cell<Cell<..<Dog>..>> one level at a time
  TypeDescTable deep;
  deep.SetClasses(Classes());
  uint32_t nested = Id(deep, L"o.Dog");
  int levels = 1;
  for(;; ++levels) {
    const uint32_t next = deep.Intern(CELL, 0, &nested, 1);
    if(!next) {
      break;
    }
    nested = next;
  }
  check("a type nests as deep as the cap and no deeper", levels == TypeDescTable::MAX_DEPTH && deep.Get(nested)->depth == TypeDescTable::MAX_DEPTH);
}

// what the loader refuses (not well formed) against what is only not known
static void TestForm() {
  std::printf("form\n");
  TypeDescTable table;
  table.SetClasses(Classes());

  const wchar_t* const well_formed[] = {
    L"o.Cell<o.Dog,>", L"o.Cell<o.$0,>", L"o.Sample.Pair<o.Dog,o.$1,>", L"o.Cell<o.?,>", L"o.Cell<o.%T,>", L"o.Cell<o.&1$0,>",
    L"o.Cell<o.Dog*,>", L"o.Cell<i,>", L"o.Cell<m.(o.$0,i,)~o.%T,>", L"o.Cell", L"o.Cell<o.Absent<o.Dog,o.Dog,o.Dog,>,>",
    L"o.Cell<o.Cell<o.Cell<o.Dog,>,>,>"
  };
  bool none = true;
  for(size_t i = 0; i < sizeof(well_formed) / sizeof(well_formed[0]); ++i) {
    if(table.IsMalformed(table.ParseTemplate(well_formed[i]))) {
      std::printf("    taken for malformed: %ls\n", well_formed[i]);
      none = false;
    }
  }
  check("what the compiler writes is well formed, known or not", none);

  const wchar_t* const malformed[] = {
    L"o.Cell<o.Dog,", L"o.Cell<o.Dog,,", L"o.Cell<o.Dog,>x", L"o.Cell<o.Dog,o.Dog,>", L"o.Sample.Pair<o.Dog,>", L"o.Dog<o.Dog,>",
    L"o.Cell<o.$x,>", L"o.Cell<o.$,>", L"o.Cell<o.$99,>", L"o.Cell<o.,>", L"o.Cell<o.Cell<o.Dog,>", L"o.Cell<o.Sample.Pair<o.Dog,>,>"
  };
  bool all = true;
  for(size_t i = 0; i < sizeof(malformed) / sizeof(malformed[0]); ++i) {
    const int made = table.ParseTemplate(malformed[i]);
    if(!table.IsMalformed(made)) {
      std::printf("    taken for well formed: %ls\n", malformed[i]);
      all = false;
    }
  }
  check("an unclosed '<', text after the type, a wrong number of arguments and a bad parameter are not", all);

  // deeper than the cap: not read to its end, so nothing is said of its form
  std::wstring deep = L"o.Dog";
  for(int i = 0; i < TypeDescTable::MAX_DEPTH + 4; ++i) {
    deep = L"o.Cell<" + deep + L",>";
  }
  check("a type nested past the cap is not known and not malformed",
        !table.IsMalformed(table.ParseTemplate(deep)) && Id(table, deep.c_str()) == TypeDescTable::UNKNOWN);

  check("the highest type parameter a type names", table.MaxParameter(table.ParseTemplate(L"o.Sample.Pair<o.$0,o.Cell<o.$3,>,>")) == 3 &&
        table.MaxParameter(table.ParseTemplate(L"o.Cell<o.Dog,>")) == -1 && table.MaxParameter(table.ParseTemplate(L"o.$2")) == 2);
}

static void TestThreads() {
  std::printf("threads\n");
  TypeDescTable table;
  table.SetClasses(Classes());
  const int open = table.ParseTemplate(L"o.Sample.Pair<o.Cell<o.$0,>,o.$1,>");
  const uint32_t leaves[3] = { Id(table, L"o.Dog"), Id(table, L"o.Cat"), Id(table, L"o.Animal") };

  // each thread builds the same 3 x 3 x 40 types in its own order, and reads them back as it goes
  const int THREADS = 8;
  std::vector<std::vector<uint32_t> > results(THREADS);
  std::atomic<bool> bad(false);
  std::vector<std::thread> threads;
  for(int t = 0; t < THREADS; ++t) {
    threads.emplace_back([&, t]() {
      std::vector<uint32_t>& mine = results[t];
      mine.assign(3 * 3 * 40, 0);
      for(int round = 0; round < 200; ++round) {
        for(int n = 0; n < 3 * 3 * 40; ++n) {
          const int k = (n * 7 + t * 13 + round) % (3 * 3 * 40);
          uint32_t self_args[2] = { leaves[k % 3], leaves[(k / 3) % 3] };
          // (wrap the first argument k / 9 % 8 times, so there are many distinct instance types)
          for(int w = 0; w < (k / 9) % 8; ++w) {
            self_args[0] = table.Intern(CELL, 0, &self_args[0], 1);
          }
          uint32_t self = table.Intern(PAIR, 0, self_args, 2);
          for(int w = 0; w < (k / 72) % 5; ++w) {
            uint32_t again[2] = { self, self_args[1] };
            self = table.Intern(PAIR, 0, again, 2);
          }
          const uint32_t id = table.Resolve(open, self, PAIR);
          const TypeDescTable::Descriptor* held = table.Get(id);
          if(!held || held->cls != PAIR || held->argc != 2 || !table.Get(held->args[0]) || table.Get(held->args[0])->cls != CELL ||
             table.Get(held->args[0])->args[0] != table.Get(self)->args[0] || held->args[1] != table.Get(self)->args[1] ||
             !table.Fits(id, id)) {
            bad.store(true);
          }
          if(mine[k] && mine[k] != id) {
            bad.store(true);
          }
          mine[k] = id;
        }
      }
    });
  }
  for(std::thread& thread : threads) {
    thread.join();
  }
  bool agree = true;
  for(int t = 1; t < THREADS; ++t) {
    agree = agree && results[t] == results[0];
  }
  check("every thread read back whole descriptors", !bad.load());
  check("every thread got the same id for the same type", agree);
}

int main() {
  TestIntern();
  TestTemplates();
  TestFits();
  TestLimits();
  TestForm();
  TestThreads();
  if(failures) {
    std::printf("%d FAILED\n", failures);
    return 1;
  }
  std::printf("all passed\n");
  return 0;
}
