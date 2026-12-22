/***************************************************************************
 * Native handles: what an Objeck object holds of a file, a socket, a lock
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

#ifndef __HANDLE_TABLE_H__
#define __HANDLE_TABLE_H__

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <random>
#include <thread>
#include <vector>
#ifdef _MSC_VER
#include <intrin.h>
#endif

// the runtime error for an object whose handle is not one
#define OBJECK_INVALID_HANDLE_MESSAGE L"Invalid native handle"

//
// A File object used to hold the address of its FILE, a mutex the address of its
// lock, a native library's object the address of the library's own. The words are
// Int fields to the program: nothing in the language stops an image, or a program
// that copies the field, from handing back a number that was never such an address
// or has stopped being one, and the VM read whatever was there.
//
// The word is now a handle: the number of an entry in this table and the
// generation of that entry. The address stays here. A handle is looked up before
// every use, and is found only if the entry is open, for the same kind of thing,
// in the same generation. A number that was made up, a handle that has been
// closed, whatever has been opened in its place since, and a socket's handle in a
// File are all simply not found.
//
//   bit 63      0, so a handle is a positive Int
//   bits 28-62  generation: random, never 0, another each time an entry is opened
//   bits 0-27   the entry
//
// So a handle is never 0 or -1, which the classes use for "not open".
//
// Looking up takes no lock: entries are never moved or freed, and one word holds
// an entry's generation, whether it is open and how many are using it.
//
// The header is shared by the VM and the native libraries (core/lib). Each has a
// table of its own; the generations being random, a handle of one is not found in
// another. It is C++14, as some of the libraries are.
//
class HandleTable {
 public:
  // What a handle is for: a number made from a name (HandleKind), so that a library
  // needs no list of kinds in common with the VM.
  typedef uint64_t Kind;

  // frees the native thing, never 0, when the last user of a closed handle is done with it
  typedef void (*Release)(size_t native);

 private:
  static constexpr int INDEX_BITS = 28;
  // Entries come in chunks, each twice the size of the one before, so a few
  // pointers reach all of them and a small program allocates few.
  static constexpr int FIRST_CHUNK_BITS = 8;
  static constexpr size_t FIRST_CHUNK = (size_t)1 << FIRST_CHUNK_BITS;
  static constexpr int CHUNK_COUNT = INDEX_BITS - FIRST_CHUNK_BITS + 1;
  static constexpr uint64_t INDEX_MASK = ((uint64_t)1 << INDEX_BITS) - 1;
  static constexpr uint64_t TAG_MASK = ((uint64_t)1 << 35) - 1;

  // an entry's state: generation, users, open
  static constexpr uint64_t OPEN = 1;
  static constexpr uint64_t ONE_USER = 2;
  static constexpr int TAG_SHIFT = 28;
  static constexpr uint64_t USERS_MASK = (((uint64_t)1 << TAG_SHIFT) - 1) & ~OPEN;

  struct Entry {
    std::atomic<uint64_t> state{0};
    std::atomic<uint64_t> kind{0};
    std::atomic<size_t> native{0};
    std::atomic<Release> release{nullptr};
  };

  std::atomic<Entry*> chunks[CHUNK_COUNT];
  std::mutex lock;               // opening, and the list of entries to use again
  std::vector<uint32_t> unused;
  size_t used;
  uint64_t seed;

  HandleTable() : used(0) {
    for(int i = 0; i < CHUNK_COUNT; ++i) {
      chunks[i].store(nullptr, std::memory_order_relaxed);
    }
    seed = (uint64_t)std::chrono::steady_clock::now().time_since_epoch().count() ^ (uint64_t)(size_t)this;
    try {
      std::random_device device;
      seed ^= ((uint64_t)device() << 32) | (uint64_t)device();
    }
    catch(...) {
      // no source of randomness: the clock and the table's address
    }
  }

  static HandleTable& Table() {
    // never destroyed: threads may still be running when the process exits
    static HandleTable* table = new HandleTable;
    return *table;
  }

  // splitmix64
  uint64_t NextTag() {
    seed += 0x9E3779B97F4A7C15ULL;
    uint64_t z = seed;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return (z ^ (z >> 31)) & TAG_MASK;
  }

  // the chunk of an entry, whose number becomes its place in the chunk
  static int ChunkOf(size_t& index) {
    index += FIRST_CHUNK;
#ifdef _MSC_VER
    unsigned long high;
    _BitScanReverse64(&high, index);
#else
    const int high = 63 - __builtin_clzll(index);
#endif
    index -= (size_t)1 << high;
    return (int)high - FIRST_CHUNK_BITS;
  }

  Entry* Find(uint64_t handle) const {
    size_t index = (size_t)(handle & INDEX_MASK);
    Entry* chunk = chunks[ChunkOf(index)].load(std::memory_order_acquire);
    return chunk ? chunk + index : nullptr;
  }

  static bool IsOpen(uint64_t state, uint64_t handle) {
    return (state & OPEN) && (state >> TAG_SHIFT) == (handle >> INDEX_BITS);
  }

  // The entry is closed and nobody uses it: whoever took the last user off it, or
  // closed it unused, comes here, once.
  void Finish(Entry* entry, uint64_t handle) {
    const Release release = entry->release.load(std::memory_order_relaxed);
    const size_t native = entry->native.load(std::memory_order_relaxed);
    {
      std::lock_guard<std::mutex> guard(lock);
      unused.push_back((uint32_t)(handle & INDEX_MASK));
    }
    if(release && native) {          // 0: see Empty
      release(native);
    }
  }

  static bool& Bad() {
    static thread_local bool bad = false;
    return bad;
  }

 public:
  //
  // A handle for 'native', whatever its value (a descriptor can be 0). Returns 0,
  // which is no handle, only when all 2^28 entries are open.
  //
  static size_t Open(Kind kind, size_t native, Release release = nullptr) {
    HandleTable& table = Table();
    std::lock_guard<std::mutex> guard(table.lock);
    size_t index;
    if(!table.unused.empty()) {
      index = table.unused.back();
      table.unused.pop_back();
    }
    else {
      index = table.used;
      if(index > INDEX_MASK) {
        return 0;
      }
      size_t place = index;
      const int chunk = ChunkOf(place);
      if(!place) {
        table.chunks[chunk].store(new Entry[FIRST_CHUNK << chunk], std::memory_order_release);
      }
      ++table.used;
    }

    Entry* entry = table.Find(index);
    const uint64_t last_tag = entry->state.load(std::memory_order_relaxed) >> TAG_SHIFT;
    uint64_t tag;
    do {
      tag = table.NextTag();
    }
    while(!tag || tag == last_tag);

    entry->kind.store(kind, std::memory_order_relaxed);
    entry->native.store(native, std::memory_order_relaxed);
    entry->release.store(release, std::memory_order_relaxed);
    entry->state.store((tag << TAG_SHIFT) | OPEN, std::memory_order_release);
    return (size_t)((tag << INDEX_BITS) | index);
  }

  //
  // What the handle stands for, for a thing that is not freed while it can be looked
  // up (a lock) or that its close is meant to end under its users (a descriptor).
  //
  static bool Lookup(Kind kind, size_t handle, size_t& native) {
    Entry* entry = Table().Find(handle);
    if(!entry) {
      return false;
    }
    const uint64_t state = entry->state.load(std::memory_order_acquire);
    if(!IsOpen(state, handle) || entry->kind.load(std::memory_order_relaxed) != kind) {
      return false;
    }
    const size_t value = entry->native.load(std::memory_order_relaxed);
    // still the same: the entry was not closed and opened for something else between
    std::atomic_thread_fence(std::memory_order_acquire);
    if(!IsOpen(entry->state.load(std::memory_order_relaxed), handle)) {
      return false;
    }
    native = value;
    return true;
  }

  // As Lookup, and what is found is not freed before Leave
  static bool Enter(Kind kind, size_t handle, size_t& native) {
    Entry* entry = Table().Find(handle);
    if(!entry) {
      return false;
    }
    uint64_t state = entry->state.load(std::memory_order_relaxed);
    do {
      if(!IsOpen(state, handle) || (state & USERS_MASK) == USERS_MASK) {
        return false;
      }
    }
    while(!entry->state.compare_exchange_weak(state, state + ONE_USER, std::memory_order_acquire, std::memory_order_relaxed));
    if(entry->kind.load(std::memory_order_relaxed) != kind) {
      Leave(handle);
      return false;
    }
    native = entry->native.load(std::memory_order_relaxed);
    return true;
  }

  static void Leave(size_t handle) {
    HandleTable& table = Table();
    Entry* entry = table.Find(handle);
    const uint64_t state = entry->state.fetch_sub(ONE_USER, std::memory_order_acq_rel) - ONE_USER;
    if(!(state & (OPEN | USERS_MASK))) {
      table.Finish(entry, handle);
    }
  }

  //
  // The handle is found by nobody from here on. The native thing is released now, or
  // by the last thread using it. True for one caller only, however many close it.
  //
  static bool Close(Kind kind, size_t handle, size_t* native = nullptr) {
    HandleTable& table = Table();
    Entry* entry = table.Find(handle);
    if(!entry) {
      return false;
    }
    uint64_t state = entry->state.load(std::memory_order_acquire);
    do {
      if(!IsOpen(state, handle) || entry->kind.load(std::memory_order_relaxed) != kind) {
        return false;
      }
      if(native) {
        *native = entry->native.load(std::memory_order_relaxed);
      }
    }
    while(!entry->state.compare_exchange_weak(state, state & ~OPEN, std::memory_order_acq_rel, std::memory_order_acquire));
    if(!(state & USERS_MASK)) {
      table.Finish(entry, handle);
    }
    return true;
  }

  //
  // The native thing is about to be freed by something other than its handle, which
  // stays open and stands for nothing (0) from here on. Returns true once nobody is
  // using what it stood for, false if somebody still is after a few seconds: then the
  // thing must not be freed. The caller may not be using it itself.
  //
  static bool Empty(Kind kind, size_t handle) {
    Entry* entry = Table().Find(handle);
    if(!entry || !IsOpen(entry->state.load(std::memory_order_acquire), handle) || entry->kind.load(std::memory_order_relaxed) != kind) {
      return true;
    }
    entry->native.store(0, std::memory_order_relaxed);
    // a write, though it changes nothing: whoever enters after it sees the 0, and
    // whoever entered before it is counted
    uint64_t state = entry->state.fetch_add(0, std::memory_order_acq_rel);
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while(IsOpen(state, handle) && (state & USERS_MASK)) {
      if(std::chrono::steady_clock::now() > limit) {
        return false;
      }
      std::this_thread::yield();
      state = entry->state.load(std::memory_order_acquire);
    }
    return true;
  }

  //
  // A word that is neither "not open" nor a handle was used. What uses it goes on as
  // if the thing were closed, and whoever ran the instruction asks for this
  // afterwards and reports the error.
  //
  static void SetBad() {
    Bad() = true;
  }

  static bool TakeBad() {
    bool& bad = Bad();
    if(!bad) {
      return false;
    }
    bad = false;
    return true;
  }
};

// The kind named 'name' (FNV-1a)
constexpr HandleTable::Kind HandleKind(const char* name, uint64_t hash = 0xCBF29CE484222325ULL)
{
  return *name ? HandleKind(name + 1, (hash ^ (uint64_t)(unsigned char)*name) * 0x100000001B3ULL) : hash;
}

//
// The field of an object that holds a handle. Another thread may close the thing at any
// moment, so the word is read and written as one, and a closed one is first taken out of
// the object and then out of the table. A word that is not found and is still in the
// object was therefore never a handle of that kind, or was put back after its close:
// that is an error (SetBad), and a thing that is merely closed is not.
//
class HandleSlot {
 public:
  static size_t Word(const size_t* slot) {
#if defined(_MSC_VER)
    return (size_t)ReadNoFence64((const volatile LONG64*)slot);
#else
    return __atomic_load_n(slot, __ATOMIC_RELAXED);
#endif
  }

  static void Store(size_t* slot, size_t word) {
#if defined(_MSC_VER)
    WriteNoFence64((volatile LONG64*)slot, (LONG64)word);
#else
    __atomic_store_n(slot, word, __ATOMIC_RELAXED);
#endif
  }

  static bool NotOpen(size_t word) {
    return word == 0 || word == (size_t)-1;
  }

  // 'word', read from 'slot', was not found
  static void Missed(const size_t* slot, size_t word) {
    if(!NotOpen(word) && Word(slot) == word) {
      HandleTable::SetBad();
    }
  }

  // HandleTable::Lookup of the handle in 'slot'
  static bool Find(HandleTable::Kind kind, const size_t* slot, size_t& native) {
    const size_t word = Word(slot);
    if(NotOpen(word)) {
      return false;
    }
    if(HandleTable::Lookup(kind, word, native)) {
      return true;
    }
    Missed(slot, word);
    return false;
  }

  // Leaves 'closed' (0, or a socket's -1) in the object and returns what was there:
  // of two threads that close one object, one gets it
  static size_t Take(size_t* slot, size_t closed = 0) {
#if defined(_MSC_VER)
    return (size_t)_InterlockedExchange64((volatile LONG64*)slot, (LONG64)closed);
#else
    return __atomic_exchange_n(slot, closed, __ATOMIC_ACQ_REL);
#endif
  }

  // HandleTable::Close of a word that Take returned
  static bool Close(HandleTable::Kind kind, size_t word, size_t* native = nullptr) {
    if(NotOpen(word)) {
      return false;
    }
    if(!HandleTable::Close(kind, word, native)) {
      HandleTable::SetBad();
      return false;
    }
    return true;
  }
};

// The handle in an object's field, in use for as long as this lives (HandleTable::Enter)
class HandleUse {
  size_t handle;
  size_t native;

 public:
  HandleUse(HandleTable::Kind kind, const size_t* slot) : handle(0), native(0) {
    const size_t word = slot ? HandleSlot::Word(slot) : 0;
    if(HandleSlot::NotOpen(word)) {
      return;
    }
    if(HandleTable::Enter(kind, word, native)) {
      handle = word;
    }
    else {
      HandleSlot::Missed(slot, word);
    }
  }

  ~HandleUse() {
    if(handle) {
      HandleTable::Leave(handle);
    }
  }

  HandleUse(const HandleUse&) = delete;
  HandleUse& operator=(const HandleUse&) = delete;

  bool Found() const { return handle != 0; }
  size_t Native() const { return native; }
};

#endif
