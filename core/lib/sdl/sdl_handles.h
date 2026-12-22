/***************************************************************************
 * What an SDL object of a program holds: a handle, not the address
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

#ifndef __SDL_HANDLES_H__
#define __SDL_HANDLES_H__

#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

//
// A Window, Renderer, Texture... of a program holds a handle (shared/handle_table.h)
// and every function here looks it up. What makes SDL more than that:
//
//  - SDL returns the address of a thing the program has already (the renderer of a
//    window, the window of an id): that must be the same handle, so handles are also
//    found by address.
//  - SDL frees things of its own accord: the textures of a renderer, the renderer and
//    the surface of a window, everything in SDL_Quit. The program still has objects for
//    them, and is right to call Destroy() on them afterwards. Their handles stay open
//    and stand for nothing (nullptr) from then on, so that SDL reports an error for a
//    use of one, and closing one does nothing.
//  - SDL counts how often a joystick or controller was opened and gives one address.
//
static constexpr HandleTable::Kind WINDOW_KIND = HandleKind("sdl.window");
static constexpr HandleTable::Kind RENDERER_KIND = HandleKind("sdl.renderer");
static constexpr HandleTable::Kind TEXTURE_KIND = HandleKind("sdl.texture");
static constexpr HandleTable::Kind SURFACE_KIND = HandleKind("sdl.surface");
static constexpr HandleTable::Kind PALETTE_KIND = HandleKind("sdl.palette");
static constexpr HandleTable::Kind EVENT_KIND = HandleKind("sdl.event");
static constexpr HandleTable::Kind FONT_KIND = HandleKind("sdl.font");
static constexpr HandleTable::Kind CONTROLLER_KIND = HandleKind("sdl.gamecontroller");
static constexpr HandleTable::Kind JOYSTICK_KIND = HandleKind("sdl.joystick");
static constexpr HandleTable::Kind CHUNK_KIND = HandleKind("sdl.mix_chunk");
static constexpr HandleTable::Kind MUSIC_KIND = HandleKind("sdl.mix_music");
static constexpr HandleTable::Kind GL_CONTEXT_KIND = HandleKind("sdl.gl_context");
static constexpr HandleTable::Kind MESH_KIND = HandleKind("sdl.gl_mesh");
static constexpr HandleTable::Kind TARGET_KIND = HandleKind("sdl.gl_target");

class SdlHandles {
 public:
  // the pixels of a texture between Lock and Unlock
  struct Pixels {
    void* pixels;
    int pitch;
    int height;
  };

 private:
  struct Item {
    HandleTable::Kind kind;
    size_t handle;
    size_t parent;                 // what SDL frees it with, or 0
    int owners;                    // 0: SDL's own, the program only looks at it
    HandleTable::Release release;
  };

  std::mutex lock;
  std::unordered_map<size_t, Item> items;           // by address
  std::unordered_map<size_t, SDL_Surface*> drawn;   // what a software renderer draws on
  std::unordered_map<size_t, Pixels> locked;        // by texture

  static SdlHandles& Get() {
    // never destroyed: threads may still be running when the process exits
    static SdlHandles* handles = new SdlHandles;
    return *handles;
  }

  // Takes out what SDL frees with 'parent', the deepest first
  void TakeChildren(size_t parent, std::vector<std::pair<size_t, Item>>& taken) {
    std::vector<size_t> children;
    for(const auto& item : items) {
      if(item.second.parent == parent) {
        children.push_back(item.first);
      }
    }
    for(const size_t child : children) {
      TakeChildren(child, taken);
      taken.push_back(*items.find(child));
      items.erase(child);
      locked.erase(child);
    }
  }

  //
  // The handles stay open and stand for nothing. SDL frees the things, or, if 'release',
  // this does: that is for a window, whose renderer has to go first, as SDL releases
  // differ in what is left of it afterwards. False if a thread is still using one.
  //
  static bool Empty(const std::vector<std::pair<size_t, Item>>& taken, bool release) {
    bool unused = true;
    for(const auto& item : taken) {
      if(!HandleTable::Empty(item.second.kind, item.second.handle)) {
        unused = false;
      }
      else if(release && item.second.release && item.second.owners > 0 && unused) {
        item.second.release(item.first);
      }
    }
    return unused;
  }

  static size_t Handle(HandleTable::Kind kind, const void* native, const void* parent, int owners, HandleTable::Release release) {
    if(!native) {
      return 0;
    }
    SdlHandles& handles = Get();
    std::vector<std::pair<size_t, Item>> gone;
    size_t handle;
    {
      std::lock_guard<std::mutex> guard(handles.lock);
      auto found = handles.items.find((size_t)native);
      if(found != handles.items.end() && found->second.kind == kind && (!owners || !IsNew(kind))) {
        if(owners) {
          found->second.owners += owners;
          found->second.parent = (size_t)parent;
        }
        return found->second.handle;
      }
      if(found != handles.items.end()) {
        // SDL freed what was at this address
        handles.TakeChildren((size_t)native, gone);
        gone.push_back(*found);
        handles.items.erase(found);
        handles.locked.erase((size_t)native);
      }
      handle = HandleTable::Open(kind, (size_t)native, release);
      if(handle) {
        const Item item = { kind, handle, (size_t)parent, owners, release };
        handles.items.emplace((size_t)native, item);
      }
    }
    Empty(gone, false);
    if(!handle && owners && release) {
      release((size_t)native);
    }
    return handle;
  }

  // a create function gives a new thing each time, an open function may not
  static bool IsNew(HandleTable::Kind kind) {
    return kind != JOYSTICK_KIND && kind != CONTROLLER_KIND;
  }

  static void DestroyWindow(size_t native) {
    SDL_DestroyWindow((SDL_Window*)native);
  }

  static void DestroyRenderer(size_t native) {
    SDL_Surface* surface = nullptr;
    {
      SdlHandles& handles = Get();
      std::lock_guard<std::mutex> guard(handles.lock);
      const auto found = handles.drawn.find(native);
      if(found != handles.drawn.end()) {
        surface = found->second;
        handles.drawn.erase(found);
      }
    }
    SDL_DestroyRenderer((SDL_Renderer*)native);
    if(surface) {
      SDL_FreeSurface(surface);
    }
  }

  static void DestroyTexture(size_t native) {
    SDL_DestroyTexture((SDL_Texture*)native);
  }

  static void FreeSurface(size_t native) {
    SDL_FreeSurface((SDL_Surface*)native);
  }

  static void CloseController(size_t native) {
    SDL_GameControllerClose((SDL_GameController*)native);
  }

  static void CloseJoystick(size_t native) {
    SDL_JoystickClose((SDL_Joystick*)native);
  }

  static void DeleteContext(size_t native) {
    SDL_GL_DeleteContext((SDL_GLContext)native);
  }

  static void CloseFont(size_t native) {
    TTF_CloseFont((TTF_Font*)native);
  }

  static void FreeMusic(size_t native) {
    Mix_FreeMusic((Mix_Music*)native);
  }

  // Everything of the kind, except what 'keep' says, and what goes with it
  static void Forget(HandleTable::Kind kind, bool release, bool (*keep)(size_t native) = nullptr) {
    SdlHandles& handles = Get();
    std::vector<std::pair<size_t, Item>> gone;
    {
      std::lock_guard<std::mutex> guard(handles.lock);
      std::vector<size_t> natives;
      for(const auto& item : handles.items) {
        if(item.second.kind == kind && !(keep && keep(item.first))) {
          natives.push_back(item.first);
        }
      }
      for(const size_t native : natives) {
        handles.TakeChildren(native, gone);
        gone.push_back(*handles.items.find(native));
        handles.items.erase(native);
        handles.locked.erase(native);
      }
    }
    Empty(gone, release);
  }

 public:
  // a new thing of the program's
  static size_t Window(SDL_Window* window) {
    return Handle(WINDOW_KIND, window, nullptr, 1, DestroyWindow);
  }

  static size_t Renderer(SDL_Renderer* renderer, SDL_Window* window) {
    return Handle(RENDERER_KIND, renderer, window, 1, DestroyRenderer);
  }

  // The surface may be freed before the renderer is: SDL counts its users
  static size_t SoftwareRenderer(SDL_Renderer* renderer, SDL_Surface* surface) {
    if(!renderer) {
      return 0;
    }
    size_t parent = 0;
    {
      SdlHandles& handles = Get();
      std::lock_guard<std::mutex> guard(handles.lock);
      const auto found = handles.items.find((size_t)surface);
      if(found != handles.items.end() && !found->second.owners) {
        parent = found->second.parent;     // the surface of a window
      }
      else {
        ++surface->refcount;
        handles.drawn[(size_t)renderer] = surface;
      }
    }
    return Handle(RENDERER_KIND, renderer, (void*)parent, 1, DestroyRenderer);
  }

  static size_t Texture(SDL_Texture* texture, SDL_Renderer* renderer) {
    return Handle(TEXTURE_KIND, texture, renderer, 1, DestroyTexture);
  }

  static size_t Surface(SDL_Surface* surface) {
    return Handle(SURFACE_KIND, surface, nullptr, 1, FreeSurface);
  }

  static size_t Context(SDL_GLContext gl_context) {
    return Handle(GL_CONTEXT_KIND, gl_context, nullptr, 1, DeleteContext);
  }

  static size_t Font(TTF_Font* font) {
    return Handle(FONT_KIND, font, nullptr, 1, CloseFont);
  }

  static size_t Music(Mix_Music* music) {
    return Handle(MUSIC_KIND, music, nullptr, 1, FreeMusic);
  }

  // opened, perhaps again
  static size_t Controller(SDL_GameController* controller) {
    return Handle(CONTROLLER_KIND, controller, nullptr, 1, CloseController);
  }

  static size_t Joystick(SDL_Joystick* joystick) {
    return Handle(JOYSTICK_KIND, joystick, nullptr, 1, CloseJoystick);
  }

  // what SDL says is there: the handle the program has, or one to look at it with
  static size_t FoundWindow(SDL_Window* window) {
    return Handle(WINDOW_KIND, window, nullptr, 0, DestroyWindow);
  }

  static size_t FoundRenderer(SDL_Renderer* renderer, SDL_Window* window) {
    return Handle(RENDERER_KIND, renderer, window, 0, DestroyRenderer);
  }

  static size_t FoundTexture(SDL_Texture* texture, SDL_Renderer* renderer) {
    return Handle(TEXTURE_KIND, texture, renderer, 0, DestroyTexture);
  }

  static size_t FoundController(SDL_GameController* controller) {
    return Handle(CONTROLLER_KIND, controller, nullptr, 0, CloseController);
  }

  static size_t FoundJoystick(SDL_Joystick* joystick, SDL_GameController* controller) {
    return Handle(JOYSTICK_KIND, joystick, controller, 0, CloseJoystick);
  }

  // A window has one surface at a time: SDL frees the one it had when it makes another
  static size_t WindowSurface(SDL_Surface* surface, SDL_Window* window) {
    SdlHandles& handles = Get();
    std::vector<std::pair<size_t, Item>> gone;
    {
      std::lock_guard<std::mutex> guard(handles.lock);
      for(auto item = handles.items.begin(); item != handles.items.end(); ++item) {
        if(item->second.kind == SURFACE_KIND && item->second.parent == (size_t)window && item->first != (size_t)surface) {
          gone.push_back(*item);
          handles.items.erase(item);
          break;
        }
      }
    }
    Empty(gone, false);
    return Handle(SURFACE_KIND, surface, window, 0, nullptr);
  }

  //
  // Destroy(), Free() or Close() of an object that holds 'word'
  //
  static void Close(VMContext& context, HandleTable::Kind kind, size_t word) {
    if(HandleSlot::NotOpen(word)) {
      return;
    }

    SdlHandles& handles = Get();
    std::vector<std::pair<size_t, Item>> gone;
    size_t native = 0;
    HandleTable::Release again = nullptr;
    {
      std::lock_guard<std::mutex> guard(handles.lock);
      if(!HandleTable::Lookup(kind, word, native)) {
        APITools_InvalidHandle(context);
        return;
      }
      if(native) {
        const auto found = handles.items.find(native);
        if(found != handles.items.end() && found->second.handle == word) {
          Item& item = found->second;
          if(!item.owners && kind != WINDOW_KIND && kind != RENDERER_KIND && kind != TEXTURE_KIND) {
            return;            // not the program's to free
          }
          if(item.owners > 1) {
            --item.owners;
            again = item.release;
          }
          else {
            handles.TakeChildren(native, gone);
            handles.items.erase(native);
            handles.locked.erase(native);
          }
        }
      }
    }
    if(again) {
      again(native);
      return;
    }

    if(!Empty(gone, kind == WINDOW_KIND)) {
      // another thread is using a part of it and would lose it: better never freed
      HandleTable::Empty(kind, word);
    }
    HandleTable::Close(kind, word);
  }

  // as Close, for the kinds that are in the table only
  static void CloseAlone(VMContext& context, HandleTable::Kind kind, size_t word) {
    if(!HandleSlot::NotOpen(word) && !HandleTable::Close(kind, word)) {
      APITools_InvalidHandle(context);
    }
  }

  static size_t OpenAlone(HandleTable::Kind kind, const void* native, HandleTable::Release release) {
    if(!native) {
      return 0;
    }
    const size_t handle = HandleTable::Open(kind, (size_t)native, release);
    if(!handle) {
      release((size_t)native);
    }
    return handle;
  }

  // SDL_Quit, SDL_QuitSubSystem or SDL_VideoQuit was called: what is gone with it
  static void AfterQuit() {
    // not SDL_WasInit, which does not know of SDL_VideoInit
    if(!SDL_GetCurrentVideoDriver()) {
      Forget(WINDOW_KIND, false);
      Forget(GL_CONTEXT_KIND, false);
    }
    if(!SDL_WasInit(SDL_INIT_GAMECONTROLLER)) {
      Forget(CONTROLLER_KIND, false);
    }
    if(!SDL_WasInit(SDL_INIT_JOYSTICK)) {
      Forget(JOYSTICK_KIND, false);
    }
  }

  // TTF_Quit frees the library that open fonts belong to
  static void QuitFonts() {
    if(TTF_WasInit() == 1) {
      Forget(FONT_KIND, true);
    }
    TTF_Quit();
  }

  // Mix_Quit unloads the decoders that loaded music belongs to
  static void QuitMixer() {
    Forget(MUSIC_KIND, true, [](size_t native) {
      return Mix_GetMusicType((Mix_Music*)native) == MUS_WAV;
    });
    Mix_Quit();
  }

  static void Lock(SDL_Texture* texture, const Pixels& pixels) {
    SdlHandles& handles = Get();
    std::lock_guard<std::mutex> guard(handles.lock);
    handles.locked[(size_t)texture] = pixels;
  }

  static void Unlock(SDL_Texture* texture) {
    SdlHandles& handles = Get();
    std::lock_guard<std::mutex> guard(handles.lock);
    handles.locked.erase((size_t)texture);
  }

  static bool Locked(size_t texture, Pixels& pixels) {
    SdlHandles& handles = Get();
    std::lock_guard<std::mutex> guard(handles.lock);
    const auto found = handles.locked.find(texture);
    if(found == handles.locked.end()) {
      return false;
    }
    pixels = found->second;
    return true;
  }
};

//
// The pixels a PixelData object is about. It holds the handle of its surface or of its
// locked texture, not an address, and the size is asked of SDL: what the object says of
// it is the program's to change.
//
class SdlPixels {
  size_t handle;
  bool invalid;
  SdlHandles::Pixels data;

 public:
  SdlPixels(VMContext& context, const size_t* pixels_obj) : handle(0), invalid(false), data() {
    const size_t word = pixels_obj ? HandleSlot::Word(pixels_obj) : 0;
    if(HandleSlot::NotOpen(word)) {
      return;
    }

    size_t native = 0;
    if(HandleTable::Enter(SURFACE_KIND, word, native)) {
      handle = word;
      const SDL_Surface* surface = (SDL_Surface*)native;
      if(surface && surface->pixels) {
        data.pixels = surface->pixels;
        data.pitch = surface->pitch;
        data.height = surface->h;
      }
    }
    else if(HandleTable::Enter(TEXTURE_KIND, word, native)) {
      handle = word;
      invalid = native && !SdlHandles::Locked(native, data);
    }
    else {
      invalid = true;
    }

    if(invalid) {
      APITools_InvalidHandle(context);
    }
  }

  ~SdlPixels() {
    if(handle) {
      HandleTable::Leave(handle);
    }
  }

  SdlPixels(const SdlPixels&) = delete;
  SdlPixels& operator=(const SdlPixels&) = delete;

  bool Invalid() const { return invalid; }
  void* Bytes() const { return data.pixels; }
  size_t Size() const { return data.pixels && data.pitch > 0 && data.height > 0 ? (size_t)data.pitch * (size_t)data.height : 0; }

  // the pixel numbered 'index', or nullptr
  Uint32* At(size_t index) const {
    const size_t rows = (size_t)(data.pitch > 0 ? data.pitch : 0) / sizeof(Uint32) * (size_t)(data.height > 0 ? data.height : 0);
    return data.pixels && index < rows ? (Uint32*)data.pixels + index : nullptr;
  }
};

//
// What an argument stands for, as 'name', and in use until the function returns.
// For ARG 0 gives nullptr, which the SDL function called is known to check for; for
// ARG_REQUIRED 0 is as much of an error as any other word that is no handle.
//
#define OBJK_WORD(type, name, kind, word) \
  APITools_Handle<type> name##_handle(context, kind, word); \
  if(name##_handle.Invalid()) { \
    return; \
  } \
  type* const name = name##_handle.Get()

#define OBJK_ARG(type, name, kind, index) \
  OBJK_WORD(type, name, kind, APITools_GetIntValue(context, index))

#define OBJK_ARG_REQUIRED(type, name, kind, index) \
  OBJK_ARG(type, name, kind, index); \
  if(!name) { \
    APITools_InvalidHandle(context); \
    return; \
  }

// the same for the first field of an object that may be Nil
#define OBJK_FIELD(type, name, kind, object) \
  OBJK_WORD(type, name, kind, (object) ? HandleSlot::Word((const size_t*)(object)) : 0)

// SDL returns NULL for a name it does not have
inline std::string SdlText(const char* text) {
  return text ? text : "";
}

#endif
