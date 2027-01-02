#pragma once

//
// What this library remembers about each session it opened: which provider, which
// device, and how many objects (device tensors, IO bindings) still depend on it.
//
// The Objeck side holds a handle for the Ort::Session (shared/handle_table.h), closed
// once no thread runs it. That is enough while a session stands alone. A device tensor or an IO binding is different:
// it carries memory that was allocated through the session's allocator and is freed
// through it again, so deleting the session first frees it into an allocator that is
// gone. close_session therefore asks this table, and a session that still has
// dependants is not deleted: it is marked, and the last dependant to go deletes it.
// Session->Close() on the Objeck side still takes effect at once (the handle is
// zeroed); only the native object lives on until nothing points into it.
//
// Plain C++11, no CUDA: it compiles and behaves the same where no GPU exists.
//

#include "prompt_runs.h"

#include <map>
#include <mutex>
#include <string>
#include <utility>

struct SessionRecord {
   std::string ep;          // "cpu", "cuda", "tensorrt", "dml", ...
   int device_id;
   int live;                // dependants: device tensors and IO bindings
   bool close_pending;
   int kv_share_buffer;     // tokens of a KV buffer written in place (session_options.h); 0 for none
   bool growing_cache_wrong;   // a generator must run the whole sequence each time
   int prompt_chunk;        // the prompt_chunk setting (session_options.h); -1 when unset
   PromptRule prompt_rule;  // what the model says of feeding a long prompt in pieces

   SessionRecord() : device_id(0), live(0), close_pending(false), kv_share_buffer(0), growing_cache_wrong(false),
      prompt_chunk(-1) {}
};

static std::mutex& registry_mutex() {
   static std::mutex m;
   return m;
}

static std::map<const void*, SessionRecord>& registry_map() {
   static std::map<const void*, SessionRecord> r;
   return r;
}

static void registry_add(const Ort::Session* session, const std::string& ep, int device_id, int kv_share_buffer = 0,
                         int prompt_chunk = -1) {
   std::lock_guard<std::mutex> guard(registry_mutex());
   SessionRecord record;
   record.ep = ep;
   record.device_id = device_id;
   record.kv_share_buffer = kv_share_buffer;
   record.prompt_chunk = prompt_chunk;
   registry_map()[session] = std::move(record);
}

// Copies the record; false for a session this table has never seen.
static bool registry_find(const Ort::Session* session, SessionRecord& out) {
   std::lock_guard<std::mutex> guard(registry_mutex());
   auto it = registry_map().find(session);
   if(it == registry_map().end()) {
      return false;
   }
   out = it->second;
   return true;
}

// Marks a session whose attention gives wrong results with a KV cache that grows
static void registry_set_growing_cache_wrong(const Ort::Session* session) {
   std::lock_guard<std::mutex> guard(registry_mutex());
   auto it = registry_map().find(session);
   if(it != registry_map().end()) {
      it->second.growing_cache_wrong = true;
   }
}

// Records how the session's model takes a long prompt (prompt_runs.h)
static void registry_set_prompt_rule(const Ort::Session* session, const PromptRule& rule) {
   std::lock_guard<std::mutex> guard(registry_mutex());
   auto it = registry_map().find(session);
   if(it != registry_map().end()) {
      it->second.prompt_rule = rule;
   }
}

// A dependant starts. False when the session is closing or unknown: nothing new may
// attach to a session whose Close has already been asked for.
static bool registry_retain(const Ort::Session* session) {
   std::lock_guard<std::mutex> guard(registry_mutex());
   auto it = registry_map().find(session);
   if(it == registry_map().end() || it->second.close_pending) {
      return false;
   }
   it->second.live++;
   return true;
}

// A dependant is gone. The last one out deletes a session whose Close was deferred.
static void registry_release(const Ort::Session* session) {
   Ort::Session* to_delete = nullptr;
   {
      std::lock_guard<std::mutex> guard(registry_mutex());
      auto it = registry_map().find(session);
      if(it == registry_map().end()) {
         return;
      }
      if(it->second.live > 0) {
         it->second.live--;
      }
      if(it->second.live == 0 && it->second.close_pending) {
         to_delete = const_cast<Ort::Session*>(session);
         registry_map().erase(it);
      }
   }
   delete to_delete;
}

// Close a session now, or defer it while device tensors and bindings still use it.
static void registry_close(Ort::Session* session) {
   {
      std::lock_guard<std::mutex> guard(registry_mutex());
      auto it = registry_map().find(session);
      if(it != registry_map().end()) {
         if(it->second.live > 0) {
            it->second.close_pending = true;
            return;
         }
         registry_map().erase(it);
      }
   }
   delete session;
}

// what a Session object holds: a handle, and what its close does
static constexpr HandleTable::Kind SESSION_KIND = HandleKind("onnx.session");

static void close_session_handle(size_t native) {
   registry_close((Ort::Session*)native);
}
