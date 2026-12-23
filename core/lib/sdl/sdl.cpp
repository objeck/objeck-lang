/***************************************************************************
 * SDL support for Objeck
 *
 * Copyright (c) 2015-2019, Randy Hollines
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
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
 *  PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
 * LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
 * NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 ***************************************************************************/

#ifdef _OSX
#include <SDL.h>
#include <SDL_image.h>
#include <SDL_ttf.h>
#include <SDL_mixer.h>
#include "SDL2_gfxPrimitives.h"
#include "SDL2_rotozoom.h"
#else
#include <SDL.h>
#include <SDL_image.h>
#include <SDL_ttf.h>
#include <SDL_mixer.h>
#include "SDL2_gfxPrimitives.h"
#include "SDL2_rotozoom.h"
#endif
#include <stdio.h>
#include "../../vm/lib_api.h"
#include "../../shared/sys.h"

// OpenGL. Must come AFTER lib_api.h on Windows: lib_api.h pulls in
// core/vm/common.h, which includes <windows.h> and relies on it dragging in
// winsock for fd_set / FD_ISSET, while SDL_opengl.h defines WIN32_LEAN_AND_MEAN
// before including <windows.h> itself -- and that macro suppresses winsock, so
// putting this first breaks common.h with "FD_ISSET: identifier not found".
#include <SDL_opengl.h>
#include <SDL_opengl_glext.h>   // PFNGL*PROC typedefs for the GL 2.0+ loader
#include <map>
#include <string>
#include <vector>

#include "sdl_handles.h"

#define POLY_MAX 1024

static void free_event(size_t native) {
  delete (SDL_Event*)native;
}

static void free_chunk(size_t native) {
  Mix_FreeChunk((Mix_Chunk*)native);
}

extern "C" {
  void sdl_color_raw_read(SDL_Color* color, size_t* color_obj);
  void sdl_color_raw_write(SDL_Color* color, size_t* color_obj);

  void sdl_point_raw_read(SDL_Point* point, size_t* point_obj);
  void sdl_point_raw_write(SDL_Point* point, size_t* point_obj);

  void sdl_rect_raw_read(SDL_Rect* rect, size_t* rect_obj);
  void sdl_rect_raw_write(SDL_Rect* rect, size_t* rect_obj);

  void sdl_pixel_format_raw_read(SDL_PixelFormat* pixel_format, size_t* pixel_format_obj);
  void sdl_pixel_format_raw_write(SDL_PixelFormat* pixel_format, size_t* pixel_format_obj);

  void sdl_palette_raw_read(SDL_Palette* palette_format, size_t* palette_format_obj);
  void sdl_palette_raw_write(SDL_Palette* palette_format, size_t* palette_format_obj);

  void sdl_display_mode_raw_read(SDL_DisplayMode* mode, size_t* display_mode_obj);
  void sdl_display_mode_raw_write(SDL_DisplayMode* mode, size_t* display_mode_obj);

  void sdl_gamecontroller_button_bind_read(struct SDL_GameControllerButtonBind* button_bind, size_t* button_bind_obj);


  //
  // initialize library
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void load_lib(VMContext& context) {
  }

  //
  // release library
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void unload_lib() {
  }

  //
  // SDL Core
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_core_gl_get_swap_interval(VMContext& context) {
    APITools_SetIntValue(context, 0, SDL_GL_GetSwapInterval());
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_core_get_error(VMContext& context) {
    const  std::string return_value = SdlText(SDL_GetError());
    const std::wstring w_return_value = BytesToUnicode(return_value);
    APITools_SetStringValue(context, 0, w_return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_core_clear_error(VMContext& context) {
    SDL_ClearError();
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_core_gl_set_swap_interval(VMContext& context) {
    const int interval = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_GL_SetSwapInterval(interval));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_core_gl_get_current(VMContext& context) {
    SDL_Window* window = SDL_GL_GetCurrentWindow();
    APITools_SetIntValue(context, 0, SdlHandles::FoundWindow(window));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_core_gl_get_attribute(VMContext& context) {
    const int attr = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    
    int value;
    const int return_value = SDL_GL_GetAttribute((SDL_GLattr)attr, &value);

    APITools_SetIntValue(context, 2, value);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_core_gl_set_attribute(VMContext& context) {
    const int attr = (int)APITools_GetIntValue(context, 1);
    const int value = (int)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_GL_SetAttribute((SDL_GLattr)attr, value));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_core_gl_reset_attributes(VMContext& context) {
    SDL_GL_ResetAttributes();
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_core_gl_extension_supported(VMContext& context) {
    const std::wstring w_extension = APITools_GetText(context, 1);
    const  std::string extension = UnicodeToBytes(w_extension);
    APITOOLS_ARGS_OK;
    const int return_value = SDL_GL_ExtensionSupported(extension.c_str());
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_core_gl_load_library(VMContext& context) {
    const wchar_t* w_path = APITools_GetStringValue(context, 1);
    APITOOLS_ARGS_OK;
    if(w_path) {
      const  std::string path = UnicodeToBytes(w_path);
      APITools_SetIntValue(context, 0, SDL_GL_LoadLibrary(path.c_str()));
    }
    else {
      APITools_SetIntValue(context, 0, SDL_GL_LoadLibrary(nullptr ));
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_core_gl_unload_library(VMContext& context) {
    SDL_GL_UnloadLibrary();
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_core_init(VMContext& context) {
    const int flags = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_Init(flags));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_core_init_sub_system(VMContext& context) {
    const int flags = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    const int return_value = (int)SDL_InitSubSystem(flags);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_core_quit_sub_system(VMContext& context) {
    const int flags = (int)APITools_GetIntValue(context, 0);
    APITOOLS_ARGS_OK;
    SDL_QuitSubSystem(flags);
    SdlHandles::AfterQuit();
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_core_was_init(VMContext& context) {
    const int flags = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    const int return_value = SDL_WasInit(flags);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_core_quit(VMContext& context) {
    SDL_Quit();
    SdlHandles::AfterQuit();
  }

  //
  // Hints
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_hints_set_hint_with_priority(VMContext& context) {
    const std::wstring w_name = APITools_GetText(context, 1);
    const  std::string name = UnicodeToBytes(w_name);

    const std::wstring w_value = APITools_GetText(context, 2);
    const  std::string value = UnicodeToBytes(w_value);

    const int priority = (int)APITools_GetIntValue(context, 3);
    APITOOLS_ARGS_OK;

    const int return_value = SDL_SetHintWithPriority(name.c_str(), value.c_str(), (SDL_HintPriority)priority);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_hints_set_hint(VMContext& context) {
    const std::wstring w_name = APITools_GetText(context, 1);
    const  std::string name = UnicodeToBytes(w_name);

    const std::wstring w_value = APITools_GetText(context, 2);
    const  std::string value = UnicodeToBytes(w_value);
    APITOOLS_ARGS_OK;

    const int return_value = SDL_SetHint(name.c_str(), value.c_str());
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_hints_get_hint(VMContext& context) {
    const std::wstring w_name = APITools_GetText(context, 1);
    const  std::string name = UnicodeToBytes(w_name);
    APITOOLS_ARGS_OK;
    const  std::string return_value = SdlText(SDL_GetHint(name.c_str()));

    const std::wstring w_return_value(return_value.begin(), return_value.end());
    APITools_SetStringValue(context, 0, w_return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_hints_get_hint_boolean(VMContext& context) {
    const std::wstring w_name = APITools_GetText(context, 1);
    const  std::string name = UnicodeToBytes(w_name);

    const SDL_bool value = (SDL_bool)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;

    APITools_SetIntValue(context, 0, SDL_GetHintBoolean(name.c_str(), value));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_hints_clear(VMContext& context) {
    SDL_ClearHints();
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_creatergb(VMContext& context) {
    const Uint32 flags = (int)APITools_GetIntValue(context, 1);
    const int width = (int)APITools_GetIntValue(context, 2);
    const int height = (int)APITools_GetIntValue(context, 3);
    const int depth = (int)APITools_GetIntValue(context, 4);
    const Uint32 Rmask = (int)APITools_GetIntValue(context, 5);
    const Uint32 Gmask = (int)APITools_GetIntValue(context, 6);
    const Uint32 Bmask = (int)APITools_GetIntValue(context, 7);
    const Uint32 Amask = (int)APITools_GetIntValue(context, 8);
    APITOOLS_ARGS_OK;

    SDL_Surface* surface = SDL_CreateRGBSurface(flags, width, height, depth, Rmask, Gmask, Bmask, Amask);
    APITools_SetIntValue(context, 0, SdlHandles::Surface(surface));
  }
  
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_free(VMContext& context) {
    SdlHandles::Close(context, SURFACE_KIND, APITools_GetIntValue(context, 0));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_get_pixel_format(VMContext& context) {
    APITOOLS_ARG_REQUIRED(SDL_Surface, surface, SURFACE_KIND, 1);
	  APITOOLS_OBJECT(pixel_format_obj, 0, L"Game.SDL2.PixelFormat");
	  sdl_pixel_format_raw_read(surface->format, pixel_format_obj);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_duplicate(VMContext& context) {
    APITOOLS_ARG_REQUIRED(SDL_Surface, surface, SURFACE_KIND, 1);
    APITools_SetIntValue(context, 0, SdlHandles::Surface(SDL_ConvertSurface(surface, surface->format, 0)));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_get_w(VMContext& context) {
    APITOOLS_ARG_REQUIRED(SDL_Surface, surface, SURFACE_KIND, 1);
    APITools_SetIntValue(context, 0, (size_t)surface->w);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_get_h(VMContext& context) {
    APITOOLS_ARG_REQUIRED(SDL_Surface, surface, SURFACE_KIND, 1);
    APITools_SetIntValue(context, 0, (size_t)surface->h);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_get_pitch(VMContext& context) {
    APITOOLS_ARG_REQUIRED(SDL_Surface, surface, SURFACE_KIND, 1);
    APITools_SetIntValue(context, 0, (size_t)surface->pitch);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_create_texture(VMContext& context) {
    APITOOLS_ARG(SDL_Surface, surface, SURFACE_KIND, 1);
    APITOOLS_OBJECT(renderer_obj, 2, L"Game.SDL2.Renderer");
    APITOOLS_FIELD(SDL_Renderer, renderer, RENDERER_KIND, renderer_obj);
    APITools_SetIntValue(context, 0, SdlHandles::Texture(SDL_CreateTextureFromSurface(renderer, surface), renderer));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_set_palette(VMContext& context) {
    APITOOLS_ARG(SDL_Surface, surface, SURFACE_KIND, 1);

    APITOOLS_OBJECT(palette_obj, 2, L"Game.SDL2.Palette");
    APITOOLS_FIELD(SDL_Palette, palette, PALETTE_KIND, palette_obj);

    APITools_SetIntValue(context, 0, SDL_SetSurfacePalette(surface, palette));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_lock(VMContext& context) {
    APITOOLS_ARG_REQUIRED(SDL_Surface, surface, SURFACE_KIND, 1);
    const int return_value = SDL_LockSurface(surface);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_unlock(VMContext& context) {
    APITOOLS_ARG_REQUIRED(SDL_Surface, surface, SURFACE_KIND, 0);
    SDL_UnlockSurface(surface);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_pixels(VMContext& context) {
    APITOOLS_ARG_REQUIRED(SDL_Surface, surface, SURFACE_KIND, 1);
    
    size_t* pixel_obj= APITools_CreateObject(context, L"Game.SDL2.PixelData");
    pixel_obj[0] = surface->pixels ? APITools_GetIntValue(context, 1) : 0;
    pixel_obj[1] = (size_t)surface->pitch;
    pixel_obj[2] = (size_t)surface->h;
    APITools_SetObjectValue(context, 0, pixel_obj);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_loadbmp(VMContext& context) {
    const std::wstring w_file = APITools_GetText(context, 1);
    const  std::string file = UnicodeToBytes(w_file);
    APITOOLS_ARGS_OK;

    SDL_Surface* surface = SDL_LoadBMP(file.c_str());
    APITools_SetIntValue(context, 0, SdlHandles::Surface(surface));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_savebmp(VMContext& context) {
    APITOOLS_OBJECT(surface_obj, 1, L"Game.SDL2.Surface");
    APITOOLS_FIELD(SDL_Surface, surface, SURFACE_KIND, surface_obj);
    const std::wstring w_file = APITools_GetText(context, 2);
    const  std::string file = UnicodeToBytes(w_file);
    APITOOLS_ARGS_OK;

    APITools_SetIntValue(context, 0, SDL_SaveBMP(surface, file.c_str()));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_setrle(VMContext& context) {
    APITOOLS_ARG(SDL_Surface, surface, SURFACE_KIND, 1);
    const int flag = (int)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_SetSurfaceRLE(surface, flag));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_set_color_key(VMContext& context) {
    APITOOLS_ARG(SDL_Surface, surface, SURFACE_KIND, 1);
    const int flag = (int)APITools_GetIntValue(context, 2);
    const int key = (int)APITools_GetIntValue(context, 3);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_SetColorKey(surface, flag, key));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_get_color_key(VMContext& context) {
    APITOOLS_ARG(SDL_Surface, surface, SURFACE_KIND, 1);
    
    Uint32 key;
    const int return_value = SDL_GetColorKey(surface, &key);

    APITools_SetIntValue(context, 2, key);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_set_color_mod(VMContext& context) {
    APITOOLS_ARG(SDL_Surface, surface, SURFACE_KIND, 1);
    const int r = (int)APITools_GetIntValue(context, 2);
    const int g = (int)APITools_GetIntValue(context, 3);
    const int b = (int)APITools_GetIntValue(context, 4);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_SetSurfaceColorMod(surface, r, g, b));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_get_color_mod(VMContext& context) {
    Uint8 r, g, b;
    APITOOLS_ARG(SDL_Surface, surface, SURFACE_KIND, 1);
    APITools_SetIntValue(context, 0, SDL_GetSurfaceColorMod(surface, &r, &g, &b));
    APITools_SetIntValue(context, 2, r);
    APITools_SetIntValue(context, 3, g);
    APITools_SetIntValue(context, 4, b);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_set_alpha_mod(VMContext& context) {
    APITOOLS_ARG(SDL_Surface, surface, SURFACE_KIND, 1);
    const int alpha = (int)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_SetSurfaceAlphaMod(surface, alpha));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_get_alpha_mod(VMContext& context) {
    APITOOLS_ARG(SDL_Surface, surface, SURFACE_KIND, 1);
    
    Uint8 alpha;
    const int return_value = SDL_GetSurfaceAlphaMod(surface, &alpha);

    APITools_SetIntValue(context, 2, alpha);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_set_blend_mode(VMContext& context) {
    APITOOLS_ARG(SDL_Surface, surface, SURFACE_KIND, 1);
    const SDL_BlendMode blendMode = (SDL_BlendMode)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_SetSurfaceBlendMode(surface, blendMode));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_get_blend_mode(VMContext& context) {
    
    APITOOLS_ARG(SDL_Surface, surface, SURFACE_KIND, 1);

    SDL_BlendMode blendMode;
    const int return_value = SDL_GetSurfaceBlendMode(surface, &blendMode);

    APITools_SetIntValue(context, 2, blendMode);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_get_clip_rect(VMContext& context) {
    APITOOLS_ARG(SDL_Surface, surface, SURFACE_KIND, 0);
    APITOOLS_OBJECT(rect_obj, 1, L"Game.SDL2.Rect");
    
    SDL_Rect rect;
    SDL_GetClipRect(surface, &rect);
    sdl_rect_raw_read(&rect, rect_obj);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_set_clip_rect(VMContext& context) {
    APITOOLS_ARG(SDL_Surface, surface, SURFACE_KIND, 1);
    APITOOLS_OBJECT(rect_obj, 2, L"Game.SDL2.Rect");
    
    SDL_Rect rect;
    sdl_rect_raw_write(&rect, rect_obj);

    APITools_SetIntValue(context, 0, SDL_SetClipRect(surface, rect_obj ? &rect : nullptr ));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_convert(VMContext& context) {
    APITOOLS_ARG(SDL_Surface, surface, SURFACE_KIND, 1);
    APITOOLS_OBJECT(fmt_obj, 2, L"Game.SDL2.PixelFormat");
    const int flags = (int)APITools_GetIntValue(context, 3);
    APITOOLS_ARGS_OK;

    SDL_PixelFormat fmt = {};
    sdl_pixel_format_raw_write(&fmt, fmt_obj);

    APITools_SetIntValue(context, 0, SdlHandles::Surface(SDL_ConvertSurface(surface, fmt_obj ? &fmt : nullptr , flags)));
  }
  
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_convert_format(VMContext& context) {
    APITOOLS_ARG(SDL_Surface, surface, SURFACE_KIND, 1);
    const int pixel_format = (int)APITools_GetIntValue(context, 2);
    const int flags = (int)APITools_GetIntValue(context, 3);
    APITOOLS_ARGS_OK;

    APITools_SetIntValue(context, 0, SdlHandles::Surface(SDL_ConvertSurfaceFormat(surface, pixel_format, flags)));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_rotozoom(VMContext& context) {
    APITOOLS_ARG(SDL_Surface, surface, SURFACE_KIND, 1);
    const double angle = APITools_GetFloatValue(context, 2);
    const double zoom = APITools_GetFloatValue(context, 3);
    const int flags = (int)APITools_GetIntValue(context, 4);
    APITOOLS_ARGS_OK;

    const size_t return_value = SdlHandles::Surface(rotozoomSurface(surface, angle, zoom, flags));
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_rotozoom_size(VMContext& context) {
    const int width = (int)APITools_GetIntValue(context, 0);
    const int height = (int)APITools_GetIntValue(context, 1);
    const double angle = APITools_GetFloatValue(context, 2);
    const double zoom = APITools_GetFloatValue(context, 3);
    APITOOLS_ARGS_OK;

    int dstwidth; int dstheight;
    rotozoomSurfaceSize(width, height, angle, zoom, &dstwidth, &dstheight);

    APITools_SetIntValue(context, 4, dstwidth);
    APITools_SetIntValue(context, 5, dstheight);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_rotozoom_size_xy(VMContext& context) {
    const int width = (int)APITools_GetIntValue(context, 0);
    const int height = (int)APITools_GetIntValue(context, 1);
    const double angle = APITools_GetFloatValue(context, 2);
    const double zoomx = APITools_GetFloatValue(context, 3);
    const double zoomy = APITools_GetFloatValue(context, 4);
    APITOOLS_ARGS_OK;

    int dstwidth; int dstheight;
    rotozoomSurfaceSizeXY(width, height, angle, zoomx, zoomy, &dstwidth, &dstheight);

    APITools_SetIntValue(context, 5, dstwidth);
    APITools_SetIntValue(context, 6, dstheight);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_zoom_size(VMContext& context) {
    const int width = (int)APITools_GetIntValue(context, 0);
    const int height = (int)APITools_GetIntValue(context, 1);
    const double zoomx = APITools_GetFloatValue(context, 2);
    const double zoomy = APITools_GetFloatValue(context, 3);
    APITOOLS_ARGS_OK;

    int dstwidth; int dstheight;
    zoomSurfaceSize(width, height, zoomx, zoomy, &dstwidth, &dstheight);

    APITools_SetIntValue(context, 4, dstwidth);
    APITools_SetIntValue(context, 5, dstheight);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_zoom(VMContext& context) {
    APITOOLS_ARG(SDL_Surface, surface, SURFACE_KIND, 1);
    const double zoomx = APITools_GetFloatValue(context, 2);
    const double zoomy = APITools_GetFloatValue(context, 3);
    const int flags = (int)APITools_GetIntValue(context, 4);
    APITOOLS_ARGS_OK;

    const size_t return_value = SdlHandles::Surface(zoomSurface(surface, zoomx, zoomy, flags));
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_shrink(VMContext& context) {
    APITOOLS_ARG(SDL_Surface, surface, SURFACE_KIND, 1);
    const int factorx = (int)APITools_GetIntValue(context, 2);
    const int factory = (int)APITools_GetIntValue(context, 3);
    APITOOLS_ARGS_OK;

    const size_t return_value = SdlHandles::Surface(shrinkSurface(surface, factorx, factory));
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_rotate_90degrees(VMContext& context) {
    APITOOLS_ARG(SDL_Surface, surface, SURFACE_KIND, 1);
    const int numClockwiseTurns = (int)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;

    const size_t return_value = SdlHandles::Surface(rotateSurface90Degrees(surface, numClockwiseTurns));
    APITools_SetIntValue(context, 0, return_value);
  }
  
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_rotozoom_xy(VMContext& context) {
    APITOOLS_ARG(SDL_Surface, surface, SURFACE_KIND, 1);
    const double angle = APITools_GetFloatValue(context, 2);
    const double zoomx = APITools_GetFloatValue(context, 3);
    const double zoomy = APITools_GetFloatValue(context, 4);
    const int flags = (int)APITools_GetIntValue(context, 5);
    APITOOLS_ARGS_OK;

    const size_t return_value = SdlHandles::Surface(rotozoomSurfaceXY(surface, angle, zoomx, zoomy, flags));
    APITools_SetIntValue(context, 0, return_value);
  }



  

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_pixelformat_maprgb(VMContext& context) {
    APITOOLS_OBJECT(pixel_format_obj, 1, L"Game.SDL2.PixelFormat");

    SDL_PixelFormat pixel_format = {};
    sdl_pixel_format_raw_write(&pixel_format, pixel_format_obj);

    const int r = (int)APITools_GetIntValue(context, 2);
    const int g = (int)APITools_GetIntValue(context, 3);
    const int b = (int)APITools_GetIntValue(context, 4);
    APITOOLS_ARGS_OK;

    // SDL reads the format without looking: none is no color
    APITools_SetIntValue(context, 0, pixel_format_obj ? SDL_MapRGB(&pixel_format, r, g, b) : 0);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_pixelformat_maprgba(VMContext& context) {
    APITOOLS_OBJECT(pixel_format_obj, 1, L"Game.SDL2.PixelFormat");

    SDL_PixelFormat pixel_format = {};
    sdl_pixel_format_raw_write(&pixel_format, pixel_format_obj);

    const int r = (int)APITools_GetIntValue(context, 2);
    const int g = (int)APITools_GetIntValue(context, 3);
    const int b = (int)APITools_GetIntValue(context, 4);
    const int a = (int)APITools_GetIntValue(context, 5);
    APITOOLS_ARGS_OK;

    // SDL reads the format without looking: none is no color
    APITools_SetIntValue(context, 0, pixel_format_obj ? SDL_MapRGBA(&pixel_format, r, g, b, a) : 0);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_pixelformat_alloc(VMContext& context) {
    APITOOLS_OBJECT(pixel_format_obj, 0, L"Game.SDL2.PixelFormat");
    const int format = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;

    SDL_PixelFormat* pixel_format = SDL_AllocFormat(format);
    sdl_pixel_format_raw_read(pixel_format, pixel_format_obj);
    SDL_FreeFormat(pixel_format);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_fill_rect(VMContext& context) {
    APITOOLS_ARG(SDL_Surface, surface, SURFACE_KIND, 1);
    APITOOLS_OBJECT(rect_obj, 2, L"Game.SDL2.Rect");
    const int color = (int)APITools_GetIntValue(context, 3);
    APITOOLS_ARGS_OK;

    SDL_Rect rect;
    sdl_rect_raw_write(&rect, rect_obj);

    APITools_SetIntValue(context, 0, SDL_FillRect(surface, rect_obj ? &rect : nullptr , color));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_upper_blit(VMContext& context) {
    APITOOLS_ARG(SDL_Surface, surface, SURFACE_KIND, 1);

    APITOOLS_OBJECT(srcrect_obj, 2, L"Game.SDL2.Rect");
    SDL_Rect srcrect;
    sdl_rect_raw_write(&srcrect, srcrect_obj);

    APITOOLS_OBJECT(dst_obj, 3, L"Game.SDL2.Surface");
    APITOOLS_FIELD(SDL_Surface, dst, SURFACE_KIND, dst_obj);

    APITOOLS_OBJECT(dstrect_obj, 4, L"Game.SDL2.Rect");
    SDL_Rect dstrect;
    sdl_rect_raw_write(&dstrect, dstrect_obj);

    APITools_SetIntValue(context, 0, SDL_BlitSurface(surface,
      srcrect_obj ? &srcrect : nullptr , dst, dstrect_obj ? &dstrect : nullptr ));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_lower_blit(VMContext& context) {
    APITOOLS_ARG_REQUIRED(SDL_Surface, surface, SURFACE_KIND, 1);

    APITOOLS_OBJECT(srcrect_obj, 2, L"Game.SDL2.Rect");
    SDL_Rect srcrect;
    sdl_rect_raw_write(&srcrect, srcrect_obj);

    APITOOLS_OBJECT(dst_obj, 3, L"Game.SDL2.Surface");
    APITOOLS_FIELD(SDL_Surface, dst, SURFACE_KIND, dst_obj);

    APITOOLS_OBJECT(dstrect_obj, 4, L"Game.SDL2.Rect");
    SDL_Rect dstrect;
    sdl_rect_raw_write(&dstrect, dstrect_obj);

    APITools_SetIntValue(context, 0, SDL_LowerBlit(surface, srcrect_obj ? &srcrect : nullptr , 
      dst, dstrect_obj ? &dstrect : nullptr ));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_blit_scaled(VMContext& context) {
    APITOOLS_ARG(SDL_Surface, surface, SURFACE_KIND, 1);

    APITOOLS_OBJECT(srcrect_obj, 2, L"Game.SDL2.Rect");
    SDL_Rect srcrect;
    sdl_rect_raw_write(&srcrect, srcrect_obj);

    APITOOLS_OBJECT(dst_obj, 3, L"Game.SDL2.Surface");
    APITOOLS_FIELD(SDL_Surface, dst, SURFACE_KIND, dst_obj);

    APITOOLS_OBJECT(dstrect_obj, 4, L"Game.SDL2.Rect");
    SDL_Rect dstrect;
    sdl_rect_raw_write(&dstrect, dstrect_obj);

    APITools_SetIntValue(context, 0, SDL_BlitScaled(surface,
      srcrect_obj ? &srcrect : nullptr , dst, dstrect_obj ? &dstrect : nullptr ));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_lower_blit_scaled(VMContext& context) {
    APITOOLS_ARG_REQUIRED(SDL_Surface, surface, SURFACE_KIND, 1);

    APITOOLS_OBJECT(srcrect_obj, 2, L"Game.SDL2.Rect");
    SDL_Rect srcrect;
    sdl_rect_raw_write(&srcrect, srcrect_obj);

    APITOOLS_OBJECT(dst_obj, 3, L"Game.SDL2.Surface");
    APITOOLS_FIELD(SDL_Surface, dst, SURFACE_KIND, dst_obj);

    APITOOLS_OBJECT(dstrect_obj, 4, L"Game.SDL2.Rect");
    SDL_Rect dstrect;
    sdl_rect_raw_write(&dstrect, dstrect_obj);

    APITools_SetIntValue(context, 0, SDL_LowerBlitScaled(surface, srcrect_obj ? &srcrect : nullptr , dst, dstrect_obj ? &dstrect : nullptr ));
  }

  //
  // SDL_PixelFormat
  //
  void sdl_pixel_format_raw_read(SDL_PixelFormat* pixel_format, size_t* pixel_format_obj) {
    if(pixel_format_obj) {
      pixel_format_obj[0] = pixel_format->format;
      if(pixel_format->palette) {
        size_t* palette_obj = (size_t*)pixel_format_obj[1];
        sdl_palette_raw_read(pixel_format->palette, palette_obj);
      }
      else {
        pixel_format_obj[1] = 0;
      }
      pixel_format_obj[2] = pixel_format->BitsPerPixel;
      pixel_format_obj[3] = pixel_format->BytesPerPixel;
      pixel_format_obj[4] = pixel_format->Rmask;
      pixel_format_obj[5] = pixel_format->Gmask;
      pixel_format_obj[6] = pixel_format->Bmask;
      pixel_format_obj[7] = pixel_format->Amask;
      pixel_format_obj[8] = pixel_format->Rloss;
      pixel_format_obj[9] = pixel_format->Gloss;
      pixel_format_obj[10] = pixel_format->Bloss;
      pixel_format_obj[11] = pixel_format->Aloss;
      pixel_format_obj[12] = pixel_format->Rshift;
      pixel_format_obj[13] = pixel_format->Gshift;
      pixel_format_obj[14] = pixel_format->Bshift;
      pixel_format_obj[15] = pixel_format->Ashift;
    }
  }

  void sdl_pixel_format_raw_write(SDL_PixelFormat* pixel_format, size_t* pixel_format_obj) {
    if(pixel_format_obj) {
      pixel_format->format = (Uint32)pixel_format_obj[0];
      // there is no palette of its own to write to
      pixel_format->palette = nullptr;
      pixel_format->BitsPerPixel = (Uint8)pixel_format_obj[2];
      pixel_format->BytesPerPixel = (Uint8)pixel_format_obj[3];
      pixel_format->Rmask = (Uint32)pixel_format_obj[4];
      pixel_format->Gmask = (Uint32)pixel_format_obj[5];
      pixel_format->Bmask = (Uint32)pixel_format_obj[6];
      pixel_format->Amask = (Uint32)pixel_format_obj[7];
      pixel_format->Rloss = (Uint8)pixel_format_obj[8];
      pixel_format->Gloss = (Uint8)pixel_format_obj[9];
      pixel_format->Bloss = (Uint8)pixel_format_obj[10];
      pixel_format->Aloss = (Uint8)pixel_format_obj[11];
      pixel_format->Rshift = (Uint8)pixel_format_obj[12];
      pixel_format->Gshift = (Uint8)pixel_format_obj[13];
      pixel_format->Bshift = (Uint8)pixel_format_obj[14];
      pixel_format->Ashift = (Uint8)pixel_format_obj[15];
    }
  }

  //
  // Color
  //
  void sdl_color_raw_read(SDL_Color* color, size_t* color_obj) {
    if(color && color_obj) {
      color_obj[0] = color->r;
      color_obj[1] = color->g;
      color_obj[2] = color->b;
      color_obj[3] = color->a;
    }
  }
  
  void sdl_color_raw_write(SDL_Color* color, size_t* color_obj) {
    if(color_obj) {
      color->r = (Uint8)color_obj[0];
      color->g = (Uint8)color_obj[1];
      color->b = (Uint8)color_obj[2];
      color->a = (Uint8)color_obj[3];
    }
  }

  //
  // SDL_Point
  //
  void sdl_point_raw_read(SDL_Point* point, size_t* point_obj) {
    if(point && point_obj) {
      point_obj[0] = point->x;
      point_obj[1] = point->y;
    }
  }

  void sdl_point_raw_write(SDL_Point* point, size_t* point_obj) {
    if(point_obj) {
      point->x = (int)point_obj[0];
      point->y = (int)point_obj[1];
    }
  }

  //
  // SDL_Rect
  //
  void sdl_rect_raw_read(SDL_Rect* rect, size_t* rect_obj) {
    if(rect && rect_obj) {
      rect_obj[0] = rect->x;
      rect_obj[1] = rect->y;
      rect_obj[2] = rect->w;
      rect_obj[3] = rect->h;
    }
  }

  void sdl_rect_raw_write(SDL_Rect* rect, size_t* rect_obj) {
    if(rect && rect_obj) {
      rect->x = (int)rect_obj[0];
      rect->y = (int)rect_obj[1];
      rect->w = (int)rect_obj[2];
      rect->h = (int)rect_obj[3];
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_rect_has_intersection(VMContext& context) {
    APITOOLS_OBJECT(rect_obj, 1, L"Game.SDL2.Rect");
    SDL_Rect rect;
    sdl_rect_raw_write(&rect, rect_obj);

    APITOOLS_OBJECT(B_obj, 2, L"Game.SDL2.Rect");
    SDL_Rect B;
    sdl_rect_raw_write(&B, B_obj);

    APITools_SetIntValue(context, 0, SDL_HasIntersection(rect_obj ? &rect : nullptr , B_obj ? &B : nullptr ));
  }
  
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_rect_intersect(VMContext& context) {
    APITOOLS_OBJECT(rect_obj, 1, L"Game.SDL2.Rect");
    SDL_Rect rect;
    sdl_rect_raw_write(&rect, rect_obj);

    APITOOLS_OBJECT(B_obj, 2, L"Game.SDL2.Rect");
    SDL_Rect B;
    sdl_rect_raw_write(&B, B_obj);

    APITOOLS_OBJECT(C_obj, 3, L"Game.SDL2.Rect");
    SDL_Rect C;
    const int return_value = SDL_IntersectRect(rect_obj ? &rect : nullptr , B_obj ? &B : nullptr , C_obj ? &C : nullptr );
    sdl_rect_raw_read(&C, C_obj);

    APITools_SetIntValue(context, 0, return_value);
  }
  
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_rect_union(VMContext& context) {
    APITOOLS_OBJECT(rect_obj, 0, L"Game.SDL2.Rect");
    SDL_Rect rect;
    sdl_rect_raw_write(&rect, rect_obj);

    APITOOLS_OBJECT(B_obj, 1, L"Game.SDL2.Rect");
    SDL_Rect B;
    sdl_rect_raw_write(&B, B_obj);

    APITOOLS_OBJECT(C_obj, 2, L"Game.SDL2.Rect");
    
    SDL_Rect C;
    SDL_UnionRect(rect_obj ? &rect : nullptr , B_obj ? &B : nullptr , &C);
    sdl_rect_raw_read(&C, C_obj);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_rect_intersect_and_line(VMContext& context) {
    APITOOLS_OBJECT(rect_obj, 1, L"Game.SDL2.Rect");
    SDL_Rect rect;
    sdl_rect_raw_write(&rect, rect_obj);

    int X1 = (int)APITools_GetIntValue(context, 2);
    int Y1 = (int)APITools_GetIntValue(context, 3);
    int X2 = (int)APITools_GetIntValue(context, 4);
    int Y2 = (int)APITools_GetIntValue(context, 5);
    APITOOLS_ARGS_OK;

    APITools_SetIntValue(context, 0, SDL_IntersectRectAndLine(rect_obj ? &rect : nullptr , &X1, &Y1, &X2, &Y2));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_rect_point_in_rect(VMContext& context) {
    SDL_Rect rect;
    APITOOLS_OBJECT(rect_obj, 1, L"Game.SDL2.Rect");
    sdl_rect_raw_write(&rect, rect_obj);

    SDL_Point point;
    APITOOLS_OBJECT(point_obj, 2, L"Game.SDL2.Point");
    sdl_point_raw_write(&point, point_obj);

    APITools_SetIntValue(context, 0, point_obj && rect_obj && SDL_PointInRect(&point, &rect) ? 1 : 0);
  }

  //
  // Display
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_display_get_num_video_drivers(VMContext& context) {
    APITools_SetIntValue(context, 0, SDL_GetNumVideoDrivers());
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_display_get_video_driver(VMContext& context) {
    const int index = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    const  std::string value = SdlText(SDL_GetVideoDriver(index));
    const std::wstring w_value(value.begin(), value.end());
    APITools_SetStringValue(context, 0, w_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_display_video_init(VMContext& context) {
    const std::wstring w_driver_name = APITools_GetText(context, 1);
    const  std::string driver_name = UnicodeToBytes(w_driver_name);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_VideoInit(driver_name.c_str()));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_display_video_quit(VMContext& context) {
    SDL_VideoQuit();
    SdlHandles::AfterQuit();
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_display_get_current_video_driver(VMContext& context) {
    const  std::string value = SdlText(SDL_GetCurrentVideoDriver());
    const std::wstring w_value(value.begin(), value.end());
    APITools_SetStringValue(context, 0, w_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_display_get_num_video_displays(VMContext& context) {
    APITools_SetIntValue(context, 0, SDL_GetNumVideoDisplays());
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_display_get_display_name(VMContext& context) {
    const int displayIndex = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    const  std::string value = SdlText(SDL_GetDisplayName(displayIndex));
    const std::wstring w_value = BytesToUnicode(value);
    APITools_SetStringValue(context, 0, w_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_display_get_display_bounds(VMContext& context) {
    const int displayIndex = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITOOLS_OBJECT(rect_obj, 2, L"Game.SDL2.Rect");

    SDL_Rect rect;
    const int return_value = SDL_GetDisplayBounds(displayIndex, &rect);
    sdl_rect_raw_read(&rect, rect_obj);

    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_display_get_num_display_modes(VMContext& context) {
    const int displayIndex = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_GetNumDisplayModes(displayIndex));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_display_get_display_mode(VMContext& context) {
    const int displayIndex = (int)APITools_GetIntValue(context, 1);
    const int modeIndex = (int)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;
    APITOOLS_OBJECT(mode_obj, 3, L"Game.SDL2.DisplayMode");
    
    SDL_DisplayMode mode;
    const int return_value = SDL_GetDisplayMode(displayIndex, modeIndex, &mode);
    sdl_display_mode_raw_read(&mode, mode_obj);

    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_display_get_current_display_mode(VMContext& context) {
    const int displayIndex = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITOOLS_OBJECT(mode_obj, 2, L"Game.SDL2.DisplayMode");

    SDL_DisplayMode mode;
    const int return_value = SDL_GetCurrentDisplayMode(displayIndex, &mode);
    sdl_display_mode_raw_read(&mode, mode_obj);
    
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_display_get_closest_display_mode(VMContext& context) {
    const int displayIndex = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITOOLS_OBJECT(mode_obj, 2, L"Game.SDL2.DisplayMode");
    APITOOLS_OBJECT(closest_obj, 3, L"Game.SDL2.DisplayMode");

    SDL_DisplayMode mode;
    sdl_display_mode_raw_write(&mode, mode_obj);

    SDL_DisplayMode closest;
    SDL_DisplayMode* return_value = SDL_GetClosestDisplayMode(displayIndex, mode_obj ? &mode : nullptr , &closest);
    sdl_display_mode_raw_read(&closest, closest_obj);

    APITools_SetIntValue(context, 0, return_value == nullptr );
  }

  void sdl_display_mode_raw_read(SDL_DisplayMode* mode, size_t* display_mode_obj) {
    if(mode && display_mode_obj) {
      display_mode_obj[0] = mode->format;
      display_mode_obj[1] = mode->w;
      display_mode_obj[2] = mode->h;
      display_mode_obj[3] = mode->refresh_rate;
    }
  }

  void sdl_display_mode_raw_write(SDL_DisplayMode* mode, size_t* display_mode_obj) {
    if(mode && display_mode_obj) {
      mode->format = (int)display_mode_obj[0];
      mode->w = (int)display_mode_obj[1];
      mode->h = (int)display_mode_obj[2];
      mode->refresh_rate = (int)display_mode_obj[3];
    }
  }

  void sdl_gamecontroller_button_bind_read(struct SDL_GameControllerButtonBind* button_bind, size_t* button_bind_obj) {
    if(button_bind) {
      button_bind_obj[0] = button_bind->bindType;
      button_bind_obj[1] = button_bind->value.button;
      button_bind_obj[2] = button_bind->value.axis;
      button_bind_obj[3] = button_bind->value.hat.hat;
      button_bind_obj[4] = button_bind->value.hat.hat_mask;
    }
  }

  //
  // Window
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_create(VMContext& context) {
    const std::wstring w_title = APITools_GetText(context, 1);
    const  std::string title = UnicodeToBytes(w_title);
    const int x = (int)APITools_GetIntValue(context, 2);
    const int y = (int)APITools_GetIntValue(context, 3);
    const int w = (int)APITools_GetIntValue(context, 4);
    const int h = (int)APITools_GetIntValue(context, 5);
    const Uint32 flags = (int)APITools_GetIntValue(context, 6);
    APITOOLS_ARGS_OK;
    SDL_Window* window = SDL_CreateWindow(title.c_str(), x, y, w, h, flags);
    APITools_SetIntValue(context, 0, SdlHandles::Window(window));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_get_grabbed_window(VMContext& context) {
    // (SDL reads its video device here without looking whether there is one)
    APITools_SetIntValue(context, 0, SDL_WasInit(SDL_INIT_VIDEO) ? SdlHandles::FoundWindow(SDL_GetGrabbedWindow()) : 0);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_gl_swap(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 0);
    SDL_GL_SwapWindow(window);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_gl_get_drawable_size(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 0);

    int w, h;
    SDL_GL_GetDrawableSize(window, &w, &h);
    APITools_SetIntValue(context, 1, w);
    APITools_SetIntValue(context, 2, h);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_get_display_index(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 1);
    APITools_SetIntValue(context, 0, SDL_GetWindowDisplayIndex(window));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_set_display_mode(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 1);
    APITOOLS_OBJECT(mode_obj, 2, L"Game.SDL2.DisplayMode");

    SDL_DisplayMode mode;
    sdl_display_mode_raw_write(&mode, mode_obj);

    APITools_SetIntValue(context, 0, SDL_SetWindowDisplayMode(window, mode_obj ? &mode : nullptr ));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_get_pixel_format(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 1);
    APITools_SetIntValue(context, 0, SDL_GetWindowPixelFormat(window));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_getid(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 1);
    APITools_SetIntValue(context, 0, SDL_GetWindowID(window));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_get_fromid(VMContext& context) {
    const Uint32 id = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    SDL_Window* window = SDL_GetWindowFromID(id);
    APITools_SetIntValue(context, 0, SdlHandles::FoundWindow(window));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_get_flags(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 1);
    APITools_SetIntValue(context, 0, SDL_GetWindowFlags(window));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_set_title(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 0);
    const std::wstring w_title = APITools_GetText(context, 1);
    const  std::string title = UnicodeToBytes(w_title);
    APITOOLS_ARGS_OK;
    SDL_SetWindowTitle(window, title.c_str());
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_set_icon(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 0);

    APITOOLS_OBJECT(icon_obj, 1, L"Game.SDL2.Surface");
    APITOOLS_FIELD(SDL_Surface, icon, SURFACE_KIND, icon_obj);
    
    SDL_SetWindowIcon(window, icon);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_set_modal_for(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 1);

    APITOOLS_OBJECT(parent_window_obj, 2, L"Game.SDL2.Window");
    APITOOLS_FIELD(SDL_Window, parent_window, WINDOW_KIND, parent_window_obj);

    APITools_SetIntValue(context, 0, SDL_SetWindowModalFor(window, parent_window));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_set_opacity(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 1);
    const float opacity = (float)APITools_GetFloatValue(context, 2);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_SetWindowOpacity(window, opacity));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_set_resizable(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 0);
    const SDL_bool resizable = (SDL_bool)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    SDL_SetWindowResizable(window, resizable);
  }


#ifdef _WIN32
  __declspec(dllexport)
#endif
    void sdl_window_get_borders_size(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 1);

    int top; int left; int bottom; int right;
    const int result = SDL_GetWindowBordersSize(window, &top, &left, &bottom, &right);

    APITools_SetIntValue(context, 2, top);
    APITools_SetIntValue(context, 3, left);
    APITools_SetIntValue(context, 4, bottom);
    APITools_SetIntValue(context, 5, right);

    APITools_SetIntValue(context, 0, result);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_display_get_display_usable_bounds(VMContext& context) {
    const int displayIndex = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITOOLS_OBJECT(rect_obj, 2, L"Game.SDL2.Rect");

    SDL_Rect rect;
    const int return_value = SDL_GetDisplayUsableBounds(displayIndex, &rect);
    sdl_rect_raw_read(&rect, rect_obj);

    APITools_SetIntValue(context, 0, return_value);
  }
  
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_surface_creatergb_with_format(VMContext& context) {
    const Uint32 flags = (int)APITools_GetIntValue(context, 1);
    const int width = (int)APITools_GetIntValue(context, 2);
    const int height = (int)APITools_GetIntValue(context, 3);
    const int depth = (int)APITools_GetIntValue(context, 4);
    const  SDL_PixelFormatEnum format = (SDL_PixelFormatEnum)APITools_GetIntValue(context, 5);
    APITOOLS_ARGS_OK;

    SDL_Surface* surface = SDL_CreateRGBSurfaceWithFormat(flags, width, height, depth, format);
    APITools_SetIntValue(context, 0, SdlHandles::Surface(surface));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_set_position(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 0);
    const int x = (int)APITools_GetIntValue(context, 1);
    const int y = (int)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;
    SDL_SetWindowPosition(window, x, y);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_get_position(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 0);

    int x, y;
    SDL_GetWindowPosition(window, &x, &y);
    APITools_SetIntValue(context, 1, x);
    APITools_SetIntValue(context, 2, y);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_set_size(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 0);
    const int w = (int)APITools_GetIntValue(context, 1);
    const int h = (int)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;
    SDL_SetWindowSize(window, w, h);
  }


#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_get_size(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 0);

    int w, h;
    SDL_GetWindowSize(window, &w, &h);
    APITools_SetIntValue(context, 1, w);
    APITools_SetIntValue(context, 2, h);
  }

  //
  // The window's size in PIXELS, which on a high-DPI display is larger than
  // GetSize's size in screen coordinates. SDL_GetWindowSizeInPixels arrived in
  // SDL 2.26; an older system SDL (a source build on an older distribution)
  // falls back to the GL drawable size, which is the same quantity for a GL
  // window and the window size otherwise.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_get_size_in_pixels(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 0);

    int w = 0, h = 0;
    if(window) {
#if SDL_VERSION_ATLEAST(2, 26, 0)
      SDL_GetWindowSizeInPixels(window, &w, &h);
#else
      SDL_GL_GetDrawableSize(window, &w, &h);
#endif
    }
    APITools_SetIntValue(context, 1, w);
    APITools_SetIntValue(context, 2, h);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_set_minimum_size(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 0);
    const int min_w = (int)APITools_GetIntValue(context, 1);
    const int min_h = (int)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;
    SDL_SetWindowMinimumSize(window, min_w, min_h);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_get_minimum_size(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 0);

    int w, h;
    SDL_GetWindowMinimumSize(window, &w, &h);
    APITools_SetIntValue(context, 1, w);
    APITools_SetIntValue(context, 2, h);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_set_maximum_size(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 0);
    const int max_w = (int)APITools_GetIntValue(context, 1);
    const int max_h = (int)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;
    SDL_SetWindowMaximumSize(window, max_w, max_h);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_get_maximum_size(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 0);

    int w, h;
    SDL_GetWindowMaximumSize(window, &w, &h);
    APITools_SetIntValue(context, 1, w);
    APITools_SetIntValue(context, 2, h);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_set_bordered(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 0);
    const SDL_bool bordered = (SDL_bool)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    SDL_SetWindowBordered(window, bordered);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_show(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 0);
    SDL_ShowWindow(window);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_hide(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 0);
    SDL_HideWindow(window);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_raise(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 0);
    SDL_RaiseWindow(window);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_maximize(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 0);
    SDL_MaximizeWindow(window);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_minimize(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 0);
    SDL_MinimizeWindow(window);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_restore(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 0);
    SDL_RestoreWindow(window);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_set_fullscreen(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 1);
    const int flags = (int)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_SetWindowFullscreen(window, flags));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_get_surface(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 1);
    SDL_Surface* surface = SDL_GetWindowSurface(window);
    APITools_SetIntValue(context, 0, SdlHandles::WindowSurface(surface, window));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_update_surface(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 1);
    APITools_SetIntValue(context, 0, SDL_UpdateWindowSurface(window));
  }
  
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_set_grab(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 0);
    const SDL_bool grabbed = (SDL_bool)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    SDL_SetWindowGrab(window, grabbed);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_get_grab(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 1);
    APITools_SetIntValue(context, 0, SDL_GetWindowGrab(window));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_set_brightness(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 1);
    const float brightness = (float)APITools_GetFloatValue(context, 2);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_SetWindowBrightness(window, brightness));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_get_brightness(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 1);
    APITools_SetFloatValue(context, 0, SDL_GetWindowBrightness(window));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_set_gamma_ramp(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 1);
    Uint16 red = (Uint16)APITools_GetIntValue(context, 2);
    Uint16 green = (Uint16)APITools_GetIntValue(context, 3);
    Uint16 blue = (Uint16)APITools_GetIntValue(context, 4);
    APITOOLS_ARGS_OK;

    APITools_SetIntValue(context, 0, SDL_SetWindowGammaRamp(window, &red, &green, &blue));
    APITools_SetIntValue(context, 2, red);
    APITools_SetIntValue(context, 3, green);
    APITools_SetIntValue(context, 4, blue);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_get_gamma_ramp(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 1);

    Uint16 red, green, blue;
    APITools_SetIntValue(context, 0, SDL_GetWindowGammaRamp(window, &red, &green, &blue));
    APITools_SetIntValue(context, 2, red);
    APITools_SetIntValue(context, 3, green);
    APITools_SetIntValue(context, 4, blue);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_destroy(VMContext& context) {
    SdlHandles::Close(context, WINDOW_KIND, APITools_GetIntValue(context, 0));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_is_screen_saver_enabled(VMContext& context) {
    APITools_SetIntValue(context, 0, SDL_IsScreenSaverEnabled());
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_enable_screen_saver(VMContext& context) {
    SDL_EnableScreenSaver();
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_disable_screen_saver(VMContext& context) {
    SDL_DisableScreenSaver();
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_show_simple_messagebox(VMContext& context) {
    APITOOLS_OBJECT(window_obj, 3, L"Game.SDL2.Window");
    APITOOLS_FIELD(SDL_Window, window, WINDOW_KIND, window_obj);

    const Uint32 flags = (Uint32)APITools_GetIntValue(context, 0);

    const std::wstring w_title = APITools_GetText(context, 1);
    const  std::string title = UnicodeToBytes(w_title);

    const std::wstring w_message = APITools_GetText(context, 2);
    const  std::string message = UnicodeToBytes(w_message);
    APITOOLS_ARGS_OK;
    
    APITools_SetIntValue(context, 0, SDL_ShowSimpleMessageBox(flags, title.c_str(), message.c_str(), window));
  }

  //
  // Event
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_event_new(VMContext& context) {
    APITools_SetIntValue(context, 0, APITools_OpenHandle(EVENT_KIND, new SDL_Event(), free_event));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_event_free(VMContext& context) {
    APITools_CloseHandle(context, EVENT_KIND, APITools_GetIntValue(context, 0));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_event_type(VMContext& context) {
    APITOOLS_ARG_REQUIRED(SDL_Event, event, EVENT_KIND, 1);
    APITools_SetIntValue(context, 0, event->type);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_event_key(VMContext& context) {
    APITOOLS_ARG_REQUIRED(SDL_Event, event, EVENT_KIND, 1);
    if(event->type == SDL_KEYDOWN || event->type == SDL_KEYUP) {
      APITOOLS_OBJECT_REQUIRED(key_obj, 2, L"Game.SDL2.KeyboardEvent");
      key_obj[0] = event->key.type;
      key_obj[1] = event->key.timestamp;
      key_obj[2] = event->key.windowID;
      key_obj[3] = event->key.state;
      key_obj[4] = event->key.repeat;
      
      size_t* key_sym_obj = (size_t*)key_obj[5];
      key_sym_obj[0] = event->key.keysym.scancode;
      key_sym_obj[1] = event->key.keysym.sym;
      key_sym_obj[2] = event->key.keysym.mod;

      APITools_SetIntValue(context, 0, 0);
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_axis_key(VMContext& context) {
    APITOOLS_ARG_REQUIRED(SDL_Event, event, EVENT_KIND, 1);
    if(event->type == SDL_JOYAXISMOTION) {
      APITOOLS_OBJECT_REQUIRED(axis_obj, 2, L"Game.SDL2.JoyAxisEvent");
      axis_obj[0] = event->jaxis.type;
      axis_obj[1] = event->jaxis.timestamp;
      axis_obj[2] = event->jaxis.which;
      axis_obj[3] = event->jaxis.axis;
      axis_obj[4] = event->jaxis.value;

      APITools_SetIntValue(context, 0, 0);
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_text_key(VMContext& context) {
    APITOOLS_ARG_REQUIRED(SDL_Event, event, EVENT_KIND, 1);
    if(event->type == SDL_TEXTINPUT) {
      APITOOLS_OBJECT_REQUIRED(text_obj, 2, L"Game.SDL2.TextInputEvent");
      text_obj[0] = event->text.type;
      text_obj[1] = event->text.timestamp;
      text_obj[2] = event->text.windowID;

      const std::wstring w_text = BytesToUnicode(event->text.text);
      text_obj[3] = (size_t)APITools_CreateStringObject(context, w_text);

      APITools_SetIntValue(context, 0, 0);
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mouse_motion(VMContext& context) {
    APITOOLS_ARG_REQUIRED(SDL_Event, event, EVENT_KIND, 1);
    if(event->type == SDL_MOUSEMOTION) {
      APITOOLS_OBJECT_REQUIRED(motion_obj, 2, L"Game.SDL2.MouseMotionEvent");
      motion_obj[0] = event->motion.type;
      motion_obj[1] = event->motion.timestamp;
      motion_obj[2] = event->motion.windowID;
      motion_obj[3] = event->motion.which;
      motion_obj[4] = event->motion.state;
      motion_obj[5] = event->motion.x;
      motion_obj[6] = event->motion.y;
      motion_obj[7] = event->motion.xrel;
      motion_obj[8] = event->motion.yrel;

      APITools_SetIntValue(context, 0, 0);
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mouse_button(VMContext& context) {
    APITOOLS_ARG_REQUIRED(SDL_Event, event, EVENT_KIND, 1);
    if(event->type == SDL_MOUSEBUTTONDOWN || event->type == SDL_MOUSEBUTTONUP) {
      APITOOLS_OBJECT_REQUIRED(button_obj, 2, L"Game.SDL2.MouseButtonEvent");
      button_obj[0] = event->button.type;
      button_obj[1] = event->button.timestamp;
      button_obj[2] = event->button.windowID;
      button_obj[3] = event->button.which;
      button_obj[4] = event->button.button;
      button_obj[5] = event->button.state;
      button_obj[6] = event->button.clicks;
      button_obj[7] = event->button.x;
      button_obj[8] = event->button.y;

      APITools_SetIntValue(context, 0, 0);
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mouse_wheel(VMContext& context) {
    APITOOLS_ARG_REQUIRED(SDL_Event, event, EVENT_KIND, 1);
    if(event->type == SDL_MOUSEWHEEL) {
      APITOOLS_OBJECT_REQUIRED(wheel_obj, 2, L"Game.SDL2.MouseWheelEvent");
      wheel_obj[0] = event->wheel.type;
      wheel_obj[1] = event->wheel.timestamp;
      wheel_obj[2] = event->wheel.windowID;
      wheel_obj[3] = event->wheel.which;
      wheel_obj[4] = event->wheel.x;
      wheel_obj[5] = event->wheel.y;
      wheel_obj[6] = event->wheel.direction;

      APITools_SetIntValue(context, 0, 0);
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }
  
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_jbutton_key(VMContext& context) {
    APITOOLS_ARG_REQUIRED(SDL_Event, event, EVENT_KIND, 1);
    if(event->type == SDL_JOYBUTTONDOWN || event->type == SDL_JOYBUTTONUP) {
      APITOOLS_OBJECT_REQUIRED(button_obj, 2, L"Game.SDL2.JoyButtonEvent");
      button_obj[0] = event->cbutton.type;
      button_obj[1] = event->cbutton.timestamp;
      button_obj[2] = event->cbutton.which;
      button_obj[3] = event->cbutton.button;
      button_obj[4] = event->cbutton.state;

      APITools_SetIntValue(context, 0, 0);
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mbutton_key(VMContext& context) {
    APITOOLS_ARG_REQUIRED(SDL_Event, event, EVENT_KIND, 1);
    if(event->type == SDL_MOUSEBUTTONDOWN || event->type == SDL_MOUSEBUTTONUP) {
      APITOOLS_OBJECT_REQUIRED(button_obj, 2, L"Game.SDL2.MouseButtonEvent");
      button_obj[0] = event->button.type;
      button_obj[1] = event->button.timestamp;
      button_obj[2] = event->button.windowID;
      button_obj[3] = event->button.which;
      button_obj[4] = event->button.button;
      button_obj[5] = event->button.state;
      button_obj[6] = event->button.clicks;
      button_obj[7] = event->button.x;
      button_obj[8] = event->button.y;

      APITools_SetIntValue(context, 0, 0);
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
    void sdl_hat_key(VMContext& context) {
    APITOOLS_ARG_REQUIRED(SDL_Event, event, EVENT_KIND, 1);
    if(event->type == SDL_JOYHATMOTION) {
      APITOOLS_OBJECT_REQUIRED(button_obj, 2, L"Game.SDL2.JoyHatEvent");
      button_obj[0] = event->jhat.type;
      button_obj[1] = event->jhat.timestamp;
      button_obj[2] = event->jhat.which;
      button_obj[3] = event->jhat.hat;
      button_obj[4] = event->jhat.value;

      APITools_SetIntValue(context, 0, 0);
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

  //
  // Event fields beyond input devices. Each accessor follows the pattern above:
  // the Objeck class's instance variables are written in declaration order,
  // and the call returns -1 when the event is not of the accessor's type.
  // A Float field is a double in its slot.
  //
  static void sdl_event_set_float_field(size_t* obj, int index, double value) {
    *((double*)&obj[index]) = value;
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_event_window(VMContext& context) {
    APITOOLS_ARG(SDL_Event, event, EVENT_KIND, 1);
    APITOOLS_OBJECT_REQUIRED(window_obj, 2, L"Game.SDL2.WindowEvent");
    if(event && window_obj && event->type == SDL_WINDOWEVENT) {
      window_obj[0] = event->window.type;
      window_obj[1] = event->window.timestamp;
      window_obj[2] = event->window.windowID;
      window_obj[3] = event->window.event;
      window_obj[4] = event->window.data1;
      window_obj[5] = event->window.data2;

      APITools_SetIntValue(context, 0, 0);
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_event_caxis(VMContext& context) {
    APITOOLS_ARG(SDL_Event, event, EVENT_KIND, 1);
    APITOOLS_OBJECT_REQUIRED(axis_obj, 2, L"Game.SDL2.ControllerAxisEvent");
    if(event && axis_obj && event->type == SDL_CONTROLLERAXISMOTION) {
      axis_obj[0] = event->caxis.type;
      axis_obj[1] = event->caxis.timestamp;
      axis_obj[2] = event->caxis.which;
      axis_obj[3] = event->caxis.axis;
      axis_obj[4] = event->caxis.value;

      APITools_SetIntValue(context, 0, 0);
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_event_cbutton(VMContext& context) {
    APITOOLS_ARG(SDL_Event, event, EVENT_KIND, 1);
    APITOOLS_OBJECT_REQUIRED(button_obj, 2, L"Game.SDL2.ControllerButtonEvent");
    if(event && button_obj && (event->type == SDL_CONTROLLERBUTTONDOWN || event->type == SDL_CONTROLLERBUTTONUP)) {
      button_obj[0] = event->cbutton.type;
      button_obj[1] = event->cbutton.timestamp;
      button_obj[2] = event->cbutton.which;
      button_obj[3] = event->cbutton.button;
      button_obj[4] = event->cbutton.state;

      APITools_SetIntValue(context, 0, 0);
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_event_cdevice(VMContext& context) {
    APITOOLS_ARG(SDL_Event, event, EVENT_KIND, 1);
    APITOOLS_OBJECT_REQUIRED(device_obj, 2, L"Game.SDL2.ControllerDeviceEvent");
    if(event && device_obj && (event->type == SDL_CONTROLLERDEVICEADDED || event->type == SDL_CONTROLLERDEVICEREMOVED ||
                               event->type == SDL_CONTROLLERDEVICEREMAPPED)) {
      device_obj[0] = event->cdevice.type;
      device_obj[1] = event->cdevice.timestamp;
      // a joystick device index for ADDED, an instance id otherwise
      device_obj[2] = event->cdevice.which;

      APITools_SetIntValue(context, 0, 0);
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

  //
  // SDL hands the application ownership of drop.file, which must be released
  // with SDL_free. It is converted and released on the FIRST read, and the
  // pointer cleared so a second read of the same event cannot free it twice; the
  // cached Objeck DropEvent keeps the string, so a second read still sees it.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_event_drop(VMContext& context) {
    APITOOLS_ARG(SDL_Event, event, EVENT_KIND, 1);
    APITOOLS_OBJECT_REQUIRED(drop_obj, 2, L"Game.SDL2.DropEvent");
    if(event && drop_obj && (event->type == SDL_DROPFILE || event->type == SDL_DROPTEXT ||
                             event->type == SDL_DROPBEGIN || event->type == SDL_DROPCOMPLETE)) {
      drop_obj[0] = event->drop.type;
      drop_obj[1] = event->drop.timestamp;
      if(event->drop.file) {
        const std::wstring w_file = BytesToUnicode(event->drop.file);
        SDL_free(event->drop.file);
        event->drop.file = nullptr;
        drop_obj[2] = (size_t)APITools_CreateStringObject(context, w_file);
        APITools_WriteBarrier(context, drop_obj);
      }
      else if(event->type == SDL_DROPBEGIN || event->type == SDL_DROPCOMPLETE) {
        drop_obj[2] = 0;
      }
      drop_obj[3] = event->drop.windowID;

      APITools_SetIntValue(context, 0, 0);
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_event_tfinger(VMContext& context) {
    APITOOLS_ARG(SDL_Event, event, EVENT_KIND, 1);
    APITOOLS_OBJECT_REQUIRED(finger_obj, 2, L"Game.SDL2.TouchFingerEvent");
    if(event && finger_obj && (event->type == SDL_FINGERDOWN || event->type == SDL_FINGERUP || event->type == SDL_FINGERMOTION)) {
      finger_obj[0] = event->tfinger.type;
      finger_obj[1] = event->tfinger.timestamp;
      finger_obj[2] = (size_t)event->tfinger.touchId;
      finger_obj[3] = (size_t)event->tfinger.fingerId;
      sdl_event_set_float_field(finger_obj, 4, event->tfinger.x);
      sdl_event_set_float_field(finger_obj, 5, event->tfinger.y);
      sdl_event_set_float_field(finger_obj, 6, event->tfinger.dx);
      sdl_event_set_float_field(finger_obj, 7, event->tfinger.dy);
      sdl_event_set_float_field(finger_obj, 8, event->tfinger.pressure);
      finger_obj[9] = event->tfinger.windowID;

      APITools_SetIntValue(context, 0, 0);
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_event_edit(VMContext& context) {
    APITOOLS_ARG(SDL_Event, event, EVENT_KIND, 1);
    APITOOLS_OBJECT_REQUIRED(edit_obj, 2, L"Game.SDL2.TextEditingEvent");
    if(event && edit_obj && event->type == SDL_TEXTEDITING) {
      edit_obj[0] = event->edit.type;
      edit_obj[1] = event->edit.timestamp;
      edit_obj[2] = event->edit.windowID;

      const std::wstring w_text = BytesToUnicode(event->edit.text);
      edit_obj[3] = (size_t)APITools_CreateStringObject(context, w_text);
      APITools_WriteBarrier(context, edit_obj);

      edit_obj[4] = event->edit.start;
      edit_obj[5] = event->edit.length;

      APITools_SetIntValue(context, 0, 0);
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_event_user(VMContext& context) {
    APITOOLS_ARG(SDL_Event, event, EVENT_KIND, 1);
    APITOOLS_OBJECT_REQUIRED(user_obj, 2, L"Game.SDL2.UserEvent");
    if(event && user_obj && event->type >= SDL_USEREVENT && event->type < SDL_LASTEVENT) {
      user_obj[0] = event->user.type;
      user_obj[1] = event->user.timestamp;
      user_obj[2] = event->user.windowID;
      user_obj[3] = event->user.code;

      APITools_SetIntValue(context, 0, 0);
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

  // fills the event in as a user event, ready to Push
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_event_set_user(VMContext& context) {
    APITOOLS_ARG(SDL_Event, event, EVENT_KIND, 1);
    const Uint32 type = (Uint32)APITools_GetIntValue(context, 2);
    const Sint32 code = (Sint32)APITools_GetIntValue(context, 3);
    const Uint32 window_id = (Uint32)APITools_GetIntValue(context, 4);
    APITOOLS_ARGS_OK;

    if(event && type >= SDL_USEREVENT && type < SDL_LASTEVENT) {
      SDL_zerop(event);
      event->user.type = type;
      event->user.timestamp = SDL_GetTicks();
      event->user.windowID = window_id;
      event->user.code = code;

      APITools_SetIntValue(context, 0, 0);
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_event_peeps(VMContext& context) {
    APITOOLS_ARG(SDL_Event, event, EVENT_KIND, 1);
    const int numevents = (int)APITools_GetIntValue(context, 2);
    const SDL_eventaction action = (SDL_eventaction)APITools_GetIntValue(context, 3);
    const int minType = (int)APITools_GetIntValue(context, 4);
    const int maxType = (int)APITools_GetIntValue(context, 5);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_PeepEvents(event, numevents, action, minType, maxType));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_event_has(VMContext& context) {
    const int type = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_HasEvent(type));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_event_flush(VMContext& context) {
    SDL_FlushEvent((int)APITools_GetIntValue(context, 0));
  }

  #ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_event_pump(VMContext& context) {
    SDL_PumpEvents();
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_event_poll(VMContext& context) {
    APITOOLS_ARG(SDL_Event, event, EVENT_KIND, 1);
    APITools_SetIntValue(context, 0, SDL_PollEvent(event));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_event_wait(VMContext& context) {
    APITOOLS_ARG(SDL_Event, event, EVENT_KIND, 1);
    // waits, possibly forever, for the next event; park meanwhile (event is
    // C memory)
    int result;
    {
      APITools_Parked parked(context);
      result = SDL_WaitEvent(event);
    }
    APITools_SetIntValue(context, 0, result);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_event_wait_timeout(VMContext& context) {
    APITOOLS_ARG(SDL_Event, event, EVENT_KIND, 1);
    const int timeout = (int)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;
    int result;
    {
      APITools_Parked parked(context);
      result = SDL_WaitEventTimeout(event, timeout);
    }
    APITools_SetIntValue(context, 0, result);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_event_push(VMContext& context) {
    APITOOLS_ARG_REQUIRED(SDL_Event, event, EVENT_KIND, 1);
    APITools_SetIntValue(context, 0, SDL_PushEvent(event));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_event_state(VMContext& context) {
    const int type = (int)APITools_GetIntValue(context, 1);
    const int state = (int)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_EventState(type, state));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_event_registers(VMContext& context) {
    const int numevents = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_RegisterEvents(numevents));
  }

  //
  // Palette
  //
  void sdl_palette_raw_read(SDL_Palette* palette, size_t* palette_obj) {
    if(palette_obj) {
      palette_obj[0] = palette->ncolors;
//       palette_obj[1] = palette->format;
      palette_obj[2] = palette->version;
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_palette_read(VMContext& context) {
    APITOOLS_ARG_REQUIRED(SDL_Palette, palette, PALETTE_KIND, 0);
    APITOOLS_OBJECT(palette_obj, 1, L"Game.SDL2.Palette");
    sdl_palette_raw_read(palette, palette_obj);
  }
  
  void sdl_palette_raw_write(SDL_Palette* palette, size_t* palette_obj) {
    if(palette_obj) {
      palette->ncolors = (int)palette_obj[0];
//      palette->format = palette_obj[1];
      palette->version = (Uint8)palette_obj[2];
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_palette_write(VMContext& context) {
    APITOOLS_ARG_REQUIRED(SDL_Palette, palette, PALETTE_KIND, 0);
    APITOOLS_OBJECT(palette_obj, 1, L"Game.SDL2.Palette");
    sdl_palette_raw_write(palette, palette_obj);
  }

  //
  // Image library
  // 
  // 
  #ifdef _WIN32
  __declspec(dllexport)
  #endif
  void sdl_image_init(VMContext& context) {
    const int flags = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, IMG_Init(flags));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_image_quit(VMContext& context) {
    IMG_Quit();
  }

  #ifdef _WIN32
  __declspec(dllexport)
  #endif
  void sdl_image_load(VMContext& context) {
    const std::wstring wfile = APITools_GetText(context, 1);
    const  std::string file = UnicodeToBytes(wfile);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SdlHandles::Surface(IMG_Load(file.c_str())));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_image_save_png(VMContext& context) {
    APITOOLS_ARG(SDL_Surface, surface, SURFACE_KIND, 1);
    const wchar_t* w_file = APITools_GetStringValue(context, 2);
    APITOOLS_ARGS_OK;
    if(surface && w_file) {
      const std::string file = UnicodeToBytes(w_file);
      APITools_SetIntValue(context, 0, IMG_SavePNG(surface, file.c_str()));
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

  //
  // Reads the rendering target's pixels (all of it, or the rect) back into a
  // new 32-bit ARGB surface, which the caller owns. This is the screenshot and
  // figure-export path; it is slow by design and not for every frame.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_read_pixels(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    APITOOLS_OBJECT(rect_obj, 2, L"Game.SDL2.Rect");

    SDL_Rect rect;
    sdl_rect_raw_write(&rect, rect_obj);

    int w = 0, h = 0;
    if(!renderer || SDL_GetRendererOutputSize(renderer, &w, &h) != 0) {
      APITools_SetIntValue(context, 0, 0);
      return;
    }

    if(rect_obj) {
      w = rect.w;
      h = rect.h;
    }

    if(w <= 0 || h <= 0) {
      APITools_SetIntValue(context, 0, 0);
      return;
    }

    SDL_Surface* surface = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
    if(!surface) {
      APITools_SetIntValue(context, 0, 0);
      return;
    }

    if(SDL_RenderReadPixels(renderer, rect_obj ? &rect : nullptr, SDL_PIXELFORMAT_ARGB8888, surface->pixels, surface->pitch) != 0) {
      SDL_FreeSurface(surface);
      APITools_SetIntValue(context, 0, 0);
      return;
    }

    APITools_SetIntValue(context, 0, SdlHandles::Surface(surface));
  }

  //
  // Renderer
  //
  #ifdef _WIN32
  __declspec(dllexport)
  #endif
  void sdl_renderer_create(VMContext& context) {
    APITOOLS_OBJECT(window_obj, 1, L"Game.SDL2.Window");
    APITOOLS_FIELD(SDL_Window, window, WINDOW_KIND, window_obj);

    const int index = (int)APITools_GetIntValue(context, 2);
    const Uint32 flags = (int)APITools_GetIntValue(context, 3);
    APITOOLS_ARGS_OK;

    APITools_SetIntValue(context, 0, SdlHandles::Renderer(SDL_CreateRenderer(window, index, flags), window));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_destroy(VMContext& context) {
    SdlHandles::Close(context, RENDERER_KIND, APITools_GetIntValue(context, 0));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_create_texture(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int format = (int)APITools_GetIntValue(context, 2);
    const int access = (int)APITools_GetIntValue(context, 3);
    const int w = (int)APITools_GetIntValue(context, 4);
    const int h = (int)APITools_GetIntValue(context, 5);
    APITOOLS_ARGS_OK;

    APITools_SetIntValue(context, 0, SdlHandles::Texture(SDL_CreateTexture(renderer, format, access, w, h), renderer));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
   void sdl_renderer_get_num_render_drivers(VMContext& context) {
    APITools_SetIntValue(context, 0, SDL_GetNumRenderDrivers());
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_set_target(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);

    APITOOLS_OBJECT(texture_obj, 2, L"Game.SDL2.Texture");
    APITOOLS_FIELD(SDL_Texture, texture, TEXTURE_KIND, texture_obj);

    APITools_SetIntValue(context, 0, SDL_SetRenderTarget(renderer, texture));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_set_integer_scale(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const SDL_bool  enable = (SDL_bool)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_RenderSetIntegerScale(renderer, enable));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_get_target(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    // SDL_GetRenderTarget reads the renderer without looking
    APITools_SetIntValue(context, 0, renderer ? SdlHandles::FoundTexture(SDL_GetRenderTarget(renderer), renderer) : 0);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_render_fill_rect(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);

    APITOOLS_OBJECT(rect_obj, 2, L"Game.SDL2.Rect");
    SDL_Rect rect;
    sdl_rect_raw_write(&rect, rect_obj);

    APITools_SetIntValue(context, 0, SDL_RenderFillRect(renderer, rect_obj ? &rect : nullptr ));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_render_draw_line(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);

    const int x1 = (int)APITools_GetIntValue(context, 2);
    const int y1 = (int)APITools_GetIntValue(context, 3);
    const int x2 = (int)APITools_GetIntValue(context, 4);
    const int y2 = (int)APITools_GetIntValue(context, 5);
    APITOOLS_ARGS_OK;

    APITools_SetIntValue(context, 0, SDL_RenderDrawLine(renderer, x1, y1, x2, y2));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_render_draw_rect(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);

    APITOOLS_OBJECT(rect_obj, 2, L"Game.SDL2.Rect");
    SDL_Rect rect;
    sdl_rect_raw_write(&rect, rect_obj);

    APITools_SetIntValue(context, 0, SDL_RenderDrawRect(renderer, rect_obj ? &rect : nullptr ));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_render_set_viewport(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    APITOOLS_OBJECT(rect_obj, 2, L"Game.SDL2.Rect");
    
    SDL_Rect rect;
    sdl_rect_raw_write(&rect, rect_obj);

    APITools_SetIntValue(context, 0, SDL_RenderSetViewport(renderer, rect_obj ? &rect : nullptr ));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_render_get_viewport(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 0);
    APITOOLS_OBJECT(rect_obj, 1, L"Game.SDL2.Rect");

    SDL_Rect rect;
    SDL_RenderGetViewport(renderer, &rect);
    sdl_rect_raw_read(&rect, rect_obj);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_render_draw_point(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    
    const int x = (int)APITools_GetIntValue(context, 2);
    const int y = (int)APITools_GetIntValue(context, 3);
    APITOOLS_ARGS_OK;

    APITools_SetIntValue(context, 0, SDL_RenderDrawPoint(renderer, x, y));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_get_render_driver_info(VMContext& context) {
    const int index = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITOOLS_OBJECT(info_obj, 2, L"Game.SDL2.RendererInfo");

    if(info_obj) {
      SDL_RendererInfo info = {};
      const int return_value = SDL_GetRenderDriverInfo(index, &info);

       const std::string name = SdlText(info.name);
      std::wstring wname(name.begin(), name.end());

      info_obj[0] = (size_t)APITools_CreateStringObject(context, wname);
      info_obj[1] = info.flags;
      info_obj[2] = info.num_texture_formats;

      size_t* dest_formats = (size_t*)info_obj[3];
      Uint32* src_formats = info.texture_formats;
      for(int i = 0; i < 16; ++i) {
        dest_formats[i] = src_formats[i];
      }

      info_obj[4] = info.max_texture_width;
      info_obj[5] = info.max_texture_height;

      APITools_SetIntValue(context, 0, return_value);
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_create_software(VMContext& context) {
    APITOOLS_OBJECT(surface_obj, 1, L"Game.SDL2.Surface");
    APITOOLS_FIELD(SDL_Surface, surface, SURFACE_KIND, surface_obj);
    APITools_SetIntValue(context, 0, SdlHandles::SoftwareRenderer(SDL_CreateSoftwareRenderer(surface), surface));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_get(VMContext& context) {
    APITOOLS_OBJECT(window_obj, 1, L"Game.SDL2.Window");
    APITOOLS_FIELD(SDL_Window, window, WINDOW_KIND, window_obj);
    APITools_SetIntValue(context, 0, SdlHandles::FoundRenderer(SDL_GetRenderer(window), window));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
    void sdl_renderer_get_info(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    APITOOLS_OBJECT(info_obj, 2, L"Game.SDL2.RendererInfo");

    if(info_obj) {
      SDL_RendererInfo info = {};
      const int return_value = SDL_GetRendererInfo(renderer, &info);

      const std::string name = SdlText(info.name);
      std::wstring wname(name.begin(), name.end());

      info_obj[0] = (size_t)APITools_CreateStringObject(context, wname);
      info_obj[1] = info.flags;
      info_obj[2] = info.num_texture_formats;

      size_t* dest_formats = (size_t*)info_obj[3];
      Uint32* src_formats = info.texture_formats;
      for(int i = 0; i < 16; ++i) {
        dest_formats[i] = src_formats[i];
      }

      info_obj[4] = info.max_texture_width;
      info_obj[5] = info.max_texture_height;

      APITools_SetIntValue(context, 0, return_value);
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_render_clear(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    APITools_SetIntValue(context, 0, SDL_RenderClear(renderer));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_render_copy(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    
    APITOOLS_OBJECT(texture_obj, 2, L"Game.SDL2.Texture");
    APITOOLS_FIELD(SDL_Texture, texture, TEXTURE_KIND, texture_obj);

    APITOOLS_OBJECT(srcrect_obj, 3, L"Game.SDL2.Rect");
    SDL_Rect srcrect;
    sdl_rect_raw_write(&srcrect, srcrect_obj);

    APITOOLS_OBJECT(dstrect_obj, 4, L"Game.SDL2.Rect");
    SDL_Rect dstrect;
    sdl_rect_raw_write(&dstrect, dstrect_obj);

    APITools_SetIntValue(context, 0, SDL_RenderCopy(renderer, texture, 
      srcrect_obj ? &srcrect : nullptr , dstrect_obj ? &dstrect : nullptr ));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_render_copy_ex(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);

    APITOOLS_OBJECT(texture_obj, 2, L"Game.SDL2.Texture");
    APITOOLS_FIELD(SDL_Texture, texture, TEXTURE_KIND, texture_obj);

    APITOOLS_OBJECT(srcrect_obj, 3, L"Game.SDL2.Rect");
    SDL_Rect srcrect;
    sdl_rect_raw_write(&srcrect, srcrect_obj);

    APITOOLS_OBJECT(dstrect_obj, 4, L"Game.SDL2.Rect");
    SDL_Rect dstrect;
    sdl_rect_raw_write(&dstrect, dstrect_obj);

    const double angle = APITools_GetFloatValue(context, 5);

    SDL_Point center;
    APITOOLS_OBJECT(center_obj, 6, L"Game.SDL2.Point");
    sdl_point_raw_write(&center, center_obj);

    const SDL_RendererFlip flip = (SDL_RendererFlip)APITools_GetIntValue(context, 7);
    APITOOLS_ARGS_OK;

    APITools_SetIntValue(context, 0, SDL_RenderCopyEx(renderer, texture, 
      srcrect_obj ? &srcrect : nullptr , dstrect_obj ? &dstrect : nullptr , angle, center_obj ? &center : nullptr , flip));
}

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_render_present(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 0);
    SDL_RenderPresent(renderer);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_set_render_draw_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int r = (int)APITools_GetIntValue(context, 2);
    const int g = (int)APITools_GetIntValue(context, 3);
    const int b = (int)APITools_GetIntValue(context, 4);
    const int a = (int)APITools_GetIntValue(context, 5);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_SetRenderDrawColor(renderer, r, g, b, a));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_get_render_draw_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);

    Uint8 r, g, b, a;
    const int return_value = SDL_GetRenderDrawColor(renderer, &r, &g, &b, &a);
    
    APITools_SetIntValue(context, 2, r);
    APITools_SetIntValue(context, 3, g);
    APITools_SetIntValue(context, 4, b);
    APITools_SetIntValue(context, 5, a);

    APITools_SetIntValue(context, 0, return_value);
  }

  //
  // Resolution independence: a logical size or scale lets a program draw in
  // its own coordinates whatever the window's pixel size.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_set_logical_size(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int w = (int)APITools_GetIntValue(context, 2);
    const int h = (int)APITools_GetIntValue(context, 3);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, renderer ? SDL_RenderSetLogicalSize(renderer, w, h) : -1);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_get_logical_size(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 0);
    int w = 0, h = 0;
    if(renderer) {
      SDL_RenderGetLogicalSize(renderer, &w, &h);
    }
    APITools_SetIntValue(context, 1, w);
    APITools_SetIntValue(context, 2, h);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_set_scale(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const float scale_x = (float)APITools_GetFloatValue(context, 2);
    const float scale_y = (float)APITools_GetFloatValue(context, 3);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, renderer ? SDL_RenderSetScale(renderer, scale_x, scale_y) : -1);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_get_scale(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 0);
    float scale_x = 1.0f, scale_y = 1.0f;
    if(renderer) {
      SDL_RenderGetScale(renderer, &scale_x, &scale_y);
    }
    APITools_SetFloatValue(context, 1, scale_x);
    APITools_SetFloatValue(context, 2, scale_y);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_get_output_size(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    int w = 0, h = 0;
    APITools_SetIntValue(context, 0, renderer ? SDL_GetRendererOutputSize(renderer, &w, &h) : -1);
    APITools_SetIntValue(context, 2, w);
    APITools_SetIntValue(context, 3, h);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_set_draw_blend_mode(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const SDL_BlendMode blend_mode = (SDL_BlendMode)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_SetRenderDrawBlendMode(renderer, blend_mode));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_get_draw_blend_mode(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);

    SDL_BlendMode blend_mode = SDL_BLENDMODE_NONE;
    const int return_value = SDL_GetRenderDrawBlendMode(renderer, &blend_mode);
    APITools_SetIntValue(context, 2, blend_mode);

    APITools_SetIntValue(context, 0, return_value);
  }

  //
  // Batch drawing. The coordinates cross as one flat Int[] held by an
  // IntArrayRef: x,y pairs for points and lines, x,y,w,h quadruples for rects.
  // An array that is Nil, empty or not a whole number of tuples is an error
  // (-1) rather than a partial draw.
  //
  static size_t* sdl_array_from_holder(size_t* holder, size_t& count) {
    count = 0;
    if(!holder || !holder[0]) {
      return nullptr;
    }
    size_t* array = (size_t*)holder[0];
    count = array[0];
    return array + ARRAY_HEADER_OFFSET;
  }

  static bool sdl_points_from_holder(size_t* holder, std::vector<SDL_Point>& points) {
    size_t count;
    const size_t* values = sdl_array_from_holder(holder, count);
    if(!values || count == 0 || count % 2 != 0) {
      return false;
    }

    points.resize(count / 2);
    for(size_t i = 0; i < points.size(); ++i) {
      points[i].x = (int)(long long)values[i * 2];
      points[i].y = (int)(long long)values[i * 2 + 1];
    }

    return true;
  }

  static bool sdl_rects_from_holder(size_t* holder, std::vector<SDL_Rect>& rects) {
    size_t count;
    const size_t* values = sdl_array_from_holder(holder, count);
    if(!values || count == 0 || count % 4 != 0) {
      return false;
    }

    rects.resize(count / 4);
    for(size_t i = 0; i < rects.size(); ++i) {
      rects[i].x = (int)(long long)values[i * 4];
      rects[i].y = (int)(long long)values[i * 4 + 1];
      rects[i].w = (int)(long long)values[i * 4 + 2];
      rects[i].h = (int)(long long)values[i * 4 + 3];
    }

    return true;
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_render_draw_points(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    std::vector<SDL_Point> points;
    if(sdl_points_from_holder(APITools_GetArrayRef(context, 2, APITOOLS_INT_ARRAY), points)) {
      APITools_SetIntValue(context, 0, SDL_RenderDrawPoints(renderer, points.data(), (int)points.size()));
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_render_draw_lines(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    std::vector<SDL_Point> points;
    if(sdl_points_from_holder(APITools_GetArrayRef(context, 2, APITOOLS_INT_ARRAY), points)) {
      APITools_SetIntValue(context, 0, SDL_RenderDrawLines(renderer, points.data(), (int)points.size()));
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_render_draw_rects(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    std::vector<SDL_Rect> rects;
    if(sdl_rects_from_holder(APITools_GetArrayRef(context, 2, APITOOLS_INT_ARRAY), rects)) {
      APITools_SetIntValue(context, 0, SDL_RenderDrawRects(renderer, rects.data(), (int)rects.size()));
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_render_fill_rects(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    std::vector<SDL_Rect> rects;
    if(sdl_rects_from_holder(APITools_GetArrayRef(context, 2, APITOOLS_INT_ARRAY), rects)) {
      APITools_SetIntValue(context, 0, SDL_RenderFillRects(renderer, rects.data(), (int)rects.size()));
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

  //
  // Floating point (sub-pixel) variants
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_render_draw_point_f(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const float x = (float)APITools_GetFloatValue(context, 2);
    const float y = (float)APITools_GetFloatValue(context, 3);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_RenderDrawPointF(renderer, x, y));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_render_draw_line_f(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const float x1 = (float)APITools_GetFloatValue(context, 2);
    const float y1 = (float)APITools_GetFloatValue(context, 3);
    const float x2 = (float)APITools_GetFloatValue(context, 4);
    const float y2 = (float)APITools_GetFloatValue(context, 5);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_RenderDrawLineF(renderer, x1, y1, x2, y2));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_render_draw_rect_f(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    SDL_FRect rect;
    rect.x = (float)APITools_GetFloatValue(context, 2);
    rect.y = (float)APITools_GetFloatValue(context, 3);
    rect.w = (float)APITools_GetFloatValue(context, 4);
    rect.h = (float)APITools_GetFloatValue(context, 5);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_RenderDrawRectF(renderer, &rect));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_render_fill_rect_f(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    SDL_FRect rect;
    rect.x = (float)APITools_GetFloatValue(context, 2);
    rect.y = (float)APITools_GetFloatValue(context, 3);
    rect.w = (float)APITools_GetFloatValue(context, 4);
    rect.h = (float)APITools_GetFloatValue(context, 5);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_RenderFillRectF(renderer, &rect));
  }

  //
  // pixeldata
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_pixeldata_get(VMContext& context) {
    APITOOLS_OBJECT(pixels_obj, 1, L"Game.SDL2.PixelData");
    const SdlPixels pixels(context, pixels_obj);
    const Uint32* pixel = pixels.At(APITools_GetIntValue(context, 2));
    APITools_SetIntValue(context, 0, pixel ? *pixel : -1);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_pixeldata_set(VMContext& context) {
    APITOOLS_OBJECT(pixels_obj, 1, L"Game.SDL2.PixelData");
    const SdlPixels pixels(context, pixels_obj);
    Uint32* pixel = pixels.At(APITools_GetIntValue(context, 2));
    if(pixel) {
      *pixel = (Uint32)APITools_GetIntValue(context, 3);
      APITools_SetIntValue(context, 0, 1);
    }
    else {
      APITools_SetIntValue(context, 0, 0);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_pixeldata_copy(VMContext& context) {
    APITOOLS_OBJECT(to_obj, 1, L"Game.SDL2.PixelData");
    APITOOLS_OBJECT(from_obj, 2, L"Game.SDL2.PixelData");
    const SdlPixels to(context, to_obj);
    const SdlPixels from(context, from_obj);

    
    if(to.Bytes() && from.Bytes() && to.Size() >= from.Size()) {
      memmove(to.Bytes(), from.Bytes(), from.Size());
      APITools_SetIntValue(context, 0, 1);
    }
    else {
      APITools_SetIntValue(context, 0, 0);
    }
  }

  //
  // texture
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_texture_create(VMContext& context) {
    APITOOLS_OBJECT(renderer_obj, 1, L"Game.SDL2.Renderer");
    APITOOLS_FIELD(SDL_Renderer, renderer, RENDERER_KIND, renderer_obj);
    const int format = (int)APITools_GetIntValue(context, 2);
    const int access = (int)APITools_GetIntValue(context, 3);
    const int w = (int)APITools_GetIntValue(context, 4);
    const int h = (int)APITools_GetIntValue(context, 5);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SdlHandles::Texture(SDL_CreateTexture(renderer, format, access, w, h), renderer));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_texture_destroy(VMContext& context) {
    SdlHandles::Close(context, TEXTURE_KIND, APITools_GetIntValue(context, 0));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_texture_query(VMContext& context) {
    APITOOLS_ARG(SDL_Texture, texture, TEXTURE_KIND, 1);

    APITOOLS_OBJECT(format_obj, 2, L"System.IntRef");
    APITOOLS_OBJECT(access_obj, 3, L"System.IntRef");

    Uint32 format; int access, w, h;
    APITools_SetIntValue(context, 0, SDL_QueryTexture(texture, format_obj ? &format : nullptr , access_obj ? &access : nullptr , &w, &h));

    if(format_obj) {
      APITools_SetIntValue(context, 2, format);
    }

    if(access_obj) {
      APITools_SetIntValue(context, 3, access);
    }

    APITools_SetIntValue(context, 4, w);
    APITools_SetIntValue(context, 5, h);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_texture_lock(VMContext& context) {
    APITOOLS_ARG(SDL_Texture, texture, TEXTURE_KIND, 1);

    APITOOLS_OBJECT(rect_obj, 2, L"Game.SDL2.Rect");
    SDL_Rect rect;
    sdl_rect_raw_write(&rect, rect_obj);
    
    // create PixelData
    void* pixels; int pitch;
    if(!SDL_LockTexture(texture, rect_obj ? &rect : nullptr , &pixels, &pitch)) {
      int width, height;
      SDL_QueryTexture(texture, nullptr , nullptr , &width, &height);
#ifdef _DEBUG
      assert(width == pitch / sizeof(Uint32));
#endif

      size_t* pixel_obj= APITools_CreateObject(context, L"Game.SDL2.PixelData");
      const SdlHandles::Pixels locked = { pixels, pitch, rect_obj ? rect.h : height };
      SdlHandles::Lock(texture, locked);
      pixel_obj[0] = APITools_GetIntValue(context, 1);
      pixel_obj[1] = (size_t)pitch;
      pixel_obj[2] = (size_t)locked.height;
      APITools_SetObjectValue(context, 0, pixel_obj);
    }
  }

  //
  // Replaces a texture's pixels (all of it, or the rect) from a Byte[] laid out in
  // the texture's own format, pitch bytes per row. The array must hold at least
  // pitch * rows bytes, or nothing is read and the call fails with -1.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_texture_update(VMContext& context) {
    APITOOLS_ARG(SDL_Texture, texture, TEXTURE_KIND, 1);

    APITOOLS_OBJECT(rect_obj, 2, L"Game.SDL2.Rect");
    SDL_Rect rect;
    sdl_rect_raw_write(&rect, rect_obj);

    APITOOLS_ARRAY_REF(bytes_holder, 3, APITOOLS_BYTE_ARRAY);
    size_t* byte_array = bytes_holder ? (size_t*)bytes_holder[0] : nullptr;
    const int pitch = (int)APITools_GetIntValue(context, 4);
    APITOOLS_ARGS_OK;

    int width = 0, height = 0;
    if(!texture || !byte_array || pitch <= 0 || SDL_QueryTexture(texture, nullptr, nullptr, &width, &height) != 0) {
      APITools_SetIntValue(context, 0, -1);
      return;
    }

    const int rows = rect_obj ? rect.h : height;
    const size_t byte_count = APITools_GetArraySize(byte_array);
    if(rows <= 0 || byte_count < (size_t)pitch * (size_t)rows) {
      APITools_SetIntValue(context, 0, -1);
      return;
    }

    const void* pixels = (const void*)APITools_GetArray(byte_array);
    APITools_SetIntValue(context, 0, SDL_UpdateTexture(texture, rect_obj ? &rect : nullptr, pixels, pitch));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_texture_unlock(VMContext& context) {
    APITOOLS_ARG(SDL_Texture, texture, TEXTURE_KIND, 0);
    SDL_UnlockTexture(texture);
    SdlHandles::Unlock(texture);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_texture_set_color_mod(VMContext& context) {
    APITOOLS_ARG(SDL_Texture, texture, TEXTURE_KIND, 1);
    const int r = (int)APITools_GetIntValue(context, 2);
    const int g = (int)APITools_GetIntValue(context, 3);
    const int b = (int)APITools_GetIntValue(context, 4);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_SetTextureColorMod(texture, r, g, b));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_texture_get_color_mod(VMContext& context) {
    APITOOLS_ARG(SDL_Texture, texture, TEXTURE_KIND, 1);

    Uint8 r, g, b;
    const int return_value = SDL_GetTextureColorMod(texture, &r, &g, &b);

    APITools_SetIntValue(context, 2, r);
    APITools_SetIntValue(context, 3, g);
    APITools_SetIntValue(context, 4, b);

    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_texture_set_alpha_mod(VMContext& context) {
    APITOOLS_ARG(SDL_Texture, texture, TEXTURE_KIND, 1);
    const int alpha = (int)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_SetTextureAlphaMod(texture, alpha));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_texture_get_alpha_mod(VMContext& context) {
    APITOOLS_ARG(SDL_Texture, texture, TEXTURE_KIND, 1);
    
    Uint8 alpha;
    const int return_value = SDL_GetTextureAlphaMod(texture, &alpha);
    APITools_SetIntValue(context, 2, alpha);

    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_texture_set_blend_mode(VMContext& context) {
    APITOOLS_ARG(SDL_Texture, texture, TEXTURE_KIND, 1);
    const SDL_BlendMode blendMode = (SDL_BlendMode)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_SetTextureBlendMode(texture, blendMode));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_texture_get_blend_mode(VMContext& context) {
    APITOOLS_ARG(SDL_Texture, texture, TEXTURE_KIND, 1);
    
    SDL_BlendMode blendMode;
    const int return_value = SDL_GetTextureBlendMode(texture, &blendMode);
    APITools_SetIntValue(context, 2, blendMode);

    APITools_SetIntValue(context, 0, return_value);
  }

  //
  // Timer
  //

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_timer_get_ticks(VMContext& context) {
    APITools_SetIntValue(context, 0, SDL_GetTicks());
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_timer_delay(VMContext& context) {
    const Uint32 delay = (Uint32)APITools_GetIntValue(context, 0);
    APITOOLS_ARGS_OK;
    // a sleep, like Thread->Sleep, which parks too
    APITools_Parked parked(context);
    SDL_Delay(delay);
  }

  // milliseconds as 64 bits: SDL_GetTicks wraps after about 49 days
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_timer_get_ticks64(VMContext& context) {
    APITools_SetIntValue(context, 0, (size_t)SDL_GetTicks64());
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_timer_get_performance_counter(VMContext& context) {
    APITools_SetIntValue(context, 0, (size_t)SDL_GetPerformanceCounter());
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_timer_get_performance_frequency(VMContext& context) {
    APITools_SetIntValue(context, 0, (size_t)SDL_GetPerformanceFrequency());
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_ticks_passed(VMContext& context) {
    const Uint32 a = (Uint32)APITools_GetIntValue(context, 1);
    const Uint32 b = (Uint32)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_TICKS_PASSED(a, b));
  }

  //
  // Font
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_font_init(VMContext& context) {
    APITools_SetIntValue(context, 0, TTF_Init());
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_font_quit(VMContext& context) {
    SdlHandles::QuitFonts();
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_font_close(VMContext& context) {
    SdlHandles::Close(context, FONT_KIND, APITools_GetIntValue(context, 0));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_font_open(VMContext& context) {
    const std::wstring wfile = APITools_GetText(context, 1);
    const  std::string file = UnicodeToBytes(wfile);
    const int ptsize = (int)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;

    TTF_Font* return_value = TTF_OpenFont(file.c_str(), ptsize);
    APITools_SetIntValue(context, 0, SdlHandles::Font(return_value));
  }

  #ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_font_open_index(VMContext& context) {
    const std::wstring wfile = APITools_GetText(context, 1);
    const  std::string file = UnicodeToBytes(wfile);
    const int ptsize = (int)APITools_GetIntValue(context, 2);
    const int index = (int)APITools_GetIntValue(context, 3);
    APITOOLS_ARGS_OK;

    TTF_Font* return_value = TTF_OpenFontIndex(file.c_str(), ptsize, index);
    APITools_SetIntValue(context, 0, SdlHandles::Font(return_value));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_font_render_text_solid(VMContext& context) {
    APITOOLS_ARG_REQUIRED(TTF_Font, font, FONT_KIND, 1);
    
    const std::wstring wtext = APITools_GetText(context, 2);
    const  std::string text = UnicodeToBytes(wtext);
    APITOOLS_ARGS_OK;

    SDL_Color fg;
    APITOOLS_OBJECT(fg_obj, 3, L"Game.SDL2.Color");
    sdl_color_raw_write(&fg, fg_obj);

    APITools_SetIntValue(context, 0, SdlHandles::Surface(TTF_RenderText_Solid(font, text.c_str(), fg)));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_font_render_utf8_solid(VMContext& context) {
    APITOOLS_ARG_REQUIRED(TTF_Font, font, FONT_KIND, 1);

    const std::wstring wtext = APITools_GetText(context, 2);
    const  std::string text = UnicodeToBytes(wtext);
    APITOOLS_ARGS_OK;

    SDL_Color fg;
    APITOOLS_OBJECT(fg_obj, 3, L"Game.SDL2.Color");
    sdl_color_raw_write(&fg, fg_obj);

    APITools_SetIntValue(context, 0, SdlHandles::Surface(TTF_RenderUTF8_Solid(font, text.c_str(), fg)));
  }
   
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_font_render_text_blended(VMContext& context) {
    APITOOLS_ARG_REQUIRED(TTF_Font, font, FONT_KIND, 1);

    const std::wstring wtext = APITools_GetText(context, 2);
    const  std::string text = UnicodeToBytes(wtext);
    APITOOLS_ARGS_OK;

    SDL_Color fg;
    APITOOLS_OBJECT(fg_obj, 3, L"Game.SDL2.Color");
    sdl_color_raw_write(&fg, fg_obj);

    APITools_SetIntValue(context, 0, SdlHandles::Surface(TTF_RenderText_Blended(font, text.c_str(), fg)));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_font_render_utf8_blended(VMContext& context) {
    APITOOLS_ARG_REQUIRED(TTF_Font, font, FONT_KIND, 1);

    const std::wstring wtext = APITools_GetText(context, 2);
    const  std::string text = UnicodeToBytes(wtext);
    APITOOLS_ARGS_OK;

    SDL_Color fg;
    APITOOLS_OBJECT(fg_obj, 3, L"Game.SDL2.Color");
    sdl_color_raw_write(&fg, fg_obj);

    APITools_SetIntValue(context, 0, SdlHandles::Surface(TTF_RenderUTF8_Blended(font, text.c_str(), fg)));
  }
  
#ifdef _WIN32
  __declspec(dllexport)
#endif
    void sdl_font_render_text_shaded(VMContext& context) {
    APITOOLS_ARG_REQUIRED(TTF_Font, font, FONT_KIND, 1);

    const std::wstring wtext = APITools_GetText(context, 2);
    const  std::string text = UnicodeToBytes(wtext);
    APITOOLS_ARGS_OK;

    SDL_Color fg;
    APITOOLS_OBJECT(fg_obj, 3, L"Game.SDL2.Color");
    sdl_color_raw_write(&fg, fg_obj);

    SDL_Color bg;
    APITOOLS_OBJECT(bg_obj, 4, L"Game.SDL2.Color");
    sdl_color_raw_write(&bg, bg_obj);

    APITools_SetIntValue(context, 0, SdlHandles::Surface(TTF_RenderText_Shaded(font, text.c_str(), fg, bg)));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
    void sdl_font_render_utf8_shaded(VMContext& context) {
    APITOOLS_ARG_REQUIRED(TTF_Font, font, FONT_KIND, 1);

    const std::wstring wtext = APITools_GetText(context, 2);
    const  std::string text = UnicodeToBytes(wtext);
    APITOOLS_ARGS_OK;

    SDL_Color fg;
    APITOOLS_OBJECT(fg_obj, 3, L"Game.SDL2.Color");
    sdl_color_raw_write(&fg, fg_obj);

    SDL_Color bg;
    APITOOLS_OBJECT(bg_obj, 4, L"Game.SDL2.Color");
    sdl_color_raw_write(&bg, bg_obj);

    APITools_SetIntValue(context, 0, SdlHandles::Surface(TTF_RenderUTF8_Shaded(font, text.c_str(), fg, bg)));
  }

  //
  // Text measurement and font metrics. SDL_ttf dereferences a NULL font, so
  // each of these checks for one and reports failure instead.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_font_size_utf8(VMContext& context) {
    APITOOLS_ARG(TTF_Font, font, FONT_KIND, 1);
    const wchar_t* w_text = APITools_GetStringValue(context, 2);
    APITOOLS_ARGS_OK;

    int w = 0, h = 0;
    if(font && w_text) {
      const std::string text = UnicodeToBytes(w_text);
      APITools_SetIntValue(context, 0, TTF_SizeUTF8(font, text.c_str(), &w, &h));
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }

    APITools_SetIntValue(context, 3, w);
    APITools_SetIntValue(context, 4, h);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_font_height(VMContext& context) {
    APITOOLS_ARG(TTF_Font, font, FONT_KIND, 1);
    APITools_SetIntValue(context, 0, font ? TTF_FontHeight(font) : -1);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_font_ascent(VMContext& context) {
    APITOOLS_ARG(TTF_Font, font, FONT_KIND, 1);
    APITools_SetIntValue(context, 0, font ? TTF_FontAscent(font) : -1);
  }

  // descent is negative (below the baseline), so a NULL font reports 0
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_font_descent(VMContext& context) {
    APITOOLS_ARG(TTF_Font, font, FONT_KIND, 1);
    APITools_SetIntValue(context, 0, font ? TTF_FontDescent(font) : 0);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_font_line_skip(VMContext& context) {
    APITOOLS_ARG(TTF_Font, font, FONT_KIND, 1);
    APITools_SetIntValue(context, 0, font ? TTF_FontLineSkip(font) : -1);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_font_set_style(VMContext& context) {
    APITOOLS_ARG(TTF_Font, font, FONT_KIND, 0);
    const int style = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    if(font) {
      TTF_SetFontStyle(font, style);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_font_get_style(VMContext& context) {
    APITOOLS_ARG(TTF_Font, font, FONT_KIND, 1);
    APITools_SetIntValue(context, 0, font ? TTF_GetFontStyle(font) : -1);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_font_set_outline(VMContext& context) {
    APITOOLS_ARG(TTF_Font, font, FONT_KIND, 0);
    const int outline = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    if(font) {
      TTF_SetFontOutline(font, outline);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_font_get_outline(VMContext& context) {
    APITOOLS_ARG(TTF_Font, font, FONT_KIND, 1);
    APITools_SetIntValue(context, 0, font ? TTF_GetFontOutline(font) : -1);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_font_render_utf8_blended_wrapped(VMContext& context) {
    APITOOLS_ARG(TTF_Font, font, FONT_KIND, 1);
    const wchar_t* w_text = APITools_GetStringValue(context, 2);
    APITOOLS_ARGS_OK;

    SDL_Color fg = { 0, 0, 0, 255 };
    APITOOLS_OBJECT(fg_obj, 3, L"Game.SDL2.Color");
    sdl_color_raw_write(&fg, fg_obj);

    const Uint32 wrap_length = (Uint32)APITools_GetIntValue(context, 4);
    APITOOLS_ARGS_OK;

    if(font && w_text) {
      const std::string text = UnicodeToBytes(w_text);
      APITools_SetIntValue(context, 0, SdlHandles::Surface(TTF_RenderUTF8_Blended_Wrapped(font, text.c_str(), fg, wrap_length)));
    }
    else {
      APITools_SetIntValue(context, 0, 0);
    }
  }

  //
  // Cursor
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_cursor_get_global_mouse_state(VMContext& context) {
    int x, y;
    APITools_SetIntValue(context, 0, SDL_GetGlobalMouseState(&x, &y));
    APITools_SetIntValue(context, 1, x);
    APITools_SetIntValue(context, 2, y);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_cursor_get_global_mouse_state_pt(VMContext& context) {
    APITOOLS_OBJECT(pt_obj, 1, L"Game.SDL2.Point");

    int x, y;
    APITools_SetIntValue(context, 0, SDL_GetGlobalMouseState(&x, &y));

    if(pt_obj) {
      pt_obj[0] = x;
      pt_obj[1] = y;
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_cursor_get_mouse_state(VMContext& context) {
    int x, y;
    APITools_SetIntValue(context, 0, SDL_GetMouseState(&x, &y));
    APITools_SetIntValue(context, 1, x);
    APITools_SetIntValue(context, 2, y);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_cursor_get_mouse_state_pt(VMContext& context) {
    APITOOLS_OBJECT_REQUIRED(pt_obj, 1, L"Game.SDL2.Point");

    int x, y;
    APITools_SetIntValue(context, 0, SDL_GetMouseState(&x, &y));
    
    pt_obj[0] = x;
    pt_obj[1] = y;
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_cursor_warp_mouse_global(VMContext& context) {
    const int x = (int)APITools_GetIntValue(context, 1);
    const int y = (int)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;

    APITools_SetIntValue(context, 0, SDL_WarpMouseGlobal(x, y));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_cursor_capture_mouse(VMContext& context) {
    const SDL_bool enabled = (SDL_bool)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_CaptureMouse(enabled));
  }

  //
  // Relative mouse mode: hides the cursor, locks it to the window, and reports
  // motion as unbounded deltas. This is what mouse-look needs -- without it the
  // pointer stops at the screen edge and the view stops turning with it.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_cursor_set_relative_mouse_mode(VMContext& context) {
    const SDL_bool enabled = (SDL_bool)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_SetRelativeMouseMode(enabled));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_cursor_get_relative_mouse_mode(VMContext& context) {
    APITools_SetIntValue(context, 0, SDL_GetRelativeMouseMode() == SDL_TRUE ? 1 : 0);
  }

  //
  // Clipboard
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_power_set_clipboard_text(VMContext& context) {
    const std::wstring w_text = APITools_GetText(context, 1);
    const  std::string text = UnicodeToBytes(w_text);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_SetClipboardText(text.c_str()));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_power_get_clipboard_text(VMContext& context) {
    char* text_ptr = SDL_GetClipboardText();
    const std::wstring w_text = BytesToUnicode(text_ptr);
    APITools_SetStringValue(context, 0, w_text);
    SDL_free(text_ptr);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_power_has_clipboard_text(VMContext& context) {
    APITools_SetIntValue(context, 0, SDL_HasClipboardText());
  }

  //
  // Keyboard
  //

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_keyboard_start_text_input(VMContext& context) {
    SDL_StartTextInput();
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_keyboard_stop_text_input(VMContext& context) {
    SDL_StopTextInput();
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_keyboard_set_text_input_rect(VMContext& context) {
    APITOOLS_OBJECT(rect_obj, 0, L"Game.SDL2.Rect");

    SDL_Rect rect;
    sdl_rect_raw_write(&rect, rect_obj);
    SDL_SetTextInputRect(&rect);
  }

#ifdef _WIN32
__declspec(dllexport)
#endif
  void sdl_keyboard_get_state(VMContext& context) {
    int numkeys;
    const Uint8* states = SDL_GetKeyboardState(&numkeys);

    size_t* array = APITools_MakeByteArray(context, numkeys);
    Uint8* byte_array = (Uint8*)(array + 3);
    memcpy(byte_array, states, numkeys);

    // 'ByteArrayRef', not 'ByteArrayHolder'. The class was renamed in 8131ebb7f1
    // ("changing 'Holder' names to 'Ref'") and this string was missed, so
    // APITools_CreateObject returned null and the next line dereferenced it --
    // Keyboard->GetState() segfaulted on every platform from that commit until
    // now. Nothing caught it: no SDL test runs in CI and no shipped example
    // called GetState.
    size_t* byte_obj = APITools_CreateObject(context, L"System.ByteArrayRef");
    if(!byte_obj) {
      // fail loudly rather than crash if this name ever drifts again
      std::wcerr << L"Objeck SDL: cannot create System.ByteArrayRef" << std::endl;
      return;
    }
    byte_obj[0] = (size_t)array;

    APITools_SetObjectValue(context, 0, byte_obj);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_keyboard_get_mod_state(VMContext& context) {
    APITools_SetIntValue(context, 0, SDL_GetModState());
  }

  //
  // Game Controller
  //

  // NULL (0) when the index names no device or the device is not a controller;
  // SDL_GetError() says why
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_open(VMContext& context) {
    const int joystick_index = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SdlHandles::Controller(SDL_GameControllerOpen(joystick_index)));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_add_mapping(VMContext& context) {
    const std::wstring w_mappingString = APITools_GetText(context, 1);
    const  std::string mappingString = UnicodeToBytes(w_mappingString);
    APITOOLS_ARGS_OK;

    APITools_SetIntValue(context, 0, SDL_GameControllerAddMapping(mappingString.c_str()));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_num_mappings(VMContext& context) {
    APITools_SetIntValue(context, 0, SDL_GameControllerNumMappings());
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_mapping_for_index(VMContext& context) {
    const int mapping_index = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    const  std::string return_value = SdlText(SDL_GameControllerMappingForIndex(mapping_index));

    const std::wstring w_return_value = BytesToUnicode(return_value);
    APITools_SetStringValue(context, 0, w_return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_mapping(VMContext& context) {
    APITOOLS_ARG(SDL_GameController, gamecontroller, CONTROLLER_KIND, 1);
    const  std::string return_value = SdlText(SDL_GameControllerMapping(gamecontroller));

    const std::wstring w_return_value = BytesToUnicode(return_value);
    APITools_SetStringValue(context, 0, w_return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_sdl_is_game_controller(VMContext& context) {
    const int joystick_index = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_IsGameController(joystick_index));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
    void sdl_gamecontroller_name_for_index(VMContext& context) {
    const int joystick_index = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    const  std::string return_value = SdlText(SDL_GameControllerNameForIndex(joystick_index));

    const std::wstring w_return_value = BytesToUnicode(return_value);
    APITools_SetStringValue(context, 0, w_return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_mapping_for_device_index(VMContext& context) {
    const int joystick_index = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    const  std::string return_value = SdlText(SDL_GameControllerMappingForDeviceIndex(joystick_index));

    const std::wstring w_return_value = BytesToUnicode(return_value);
    APITools_SetStringValue(context, 0, w_return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
    void sdl_gamecontroller_from_instanceid(VMContext& context) {
    const SDL_JoystickID joyid = (SDL_JoystickID)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SdlHandles::FoundController(SDL_GameControllerFromInstanceID(joyid)));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_name(VMContext& context) {
    APITOOLS_ARG(SDL_GameController, gamecontroller, CONTROLLER_KIND, 1);
    const  std::string return_value = SdlText(SDL_GameControllerName(gamecontroller));

    const std::wstring w_return_value = BytesToUnicode(return_value);
    APITools_SetStringValue(context, 0, w_return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_get_player_index(VMContext& context) {
    APITOOLS_ARG(SDL_GameController, gamecontroller, CONTROLLER_KIND, 1);
    APITools_SetIntValue(context, 0, SDL_GameControllerGetPlayerIndex(gamecontroller));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_get_vendor(VMContext& context) {
    APITOOLS_ARG(SDL_GameController, gamecontroller, CONTROLLER_KIND, 1);
    APITools_SetIntValue(context, 0, SDL_GameControllerGetVendor(gamecontroller));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_get_product(VMContext& context) {
    APITOOLS_ARG(SDL_GameController, gamecontroller, CONTROLLER_KIND, 1);
    APITools_SetIntValue(context, 0, SDL_GameControllerGetProduct(gamecontroller));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_get_product_version(VMContext& context) {
    APITOOLS_ARG(SDL_GameController, gamecontroller, CONTROLLER_KIND, 1);
    APITools_SetIntValue(context, 0, SDL_GameControllerGetProductVersion(gamecontroller));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_get_attached(VMContext& context) {
    APITOOLS_ARG(SDL_GameController, gamecontroller, CONTROLLER_KIND, 1);
    APITools_SetIntValue(context, 0, SDL_GameControllerGetAttached(gamecontroller));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
    void sdl_gamecontroller_get_joystick(VMContext& context) {
    APITOOLS_ARG(SDL_GameController, gamecontroller, CONTROLLER_KIND, 1);
    APITools_SetIntValue(context, 0, SdlHandles::FoundJoystick(SDL_GameControllerGetJoystick(gamecontroller), gamecontroller));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_event_state(VMContext& context) {
    const int state = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_GameControllerEventState(state));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_update(VMContext& context) {
    SDL_GameControllerUpdate();
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontorller_get_axis_from_string(VMContext& context) {
    const std::wstring w_str = APITools_GetText(context, 1);
    const  std::string str = UnicodeToBytes(w_str);
    APITOOLS_ARGS_OK;

    APITools_SetIntValue(context, 0, SDL_GameControllerGetAxisFromString(str.c_str()));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_get_string_for_axis(VMContext& context) {
    const SDL_GameControllerAxis axis = (SDL_GameControllerAxis)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    const  std::string return_value = SdlText(SDL_GameControllerGetStringForAxis(axis));

    const std::wstring w_return_value = BytesToUnicode(return_value);
    APITools_SetStringValue(context, 0, w_return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_get_bind_for_axis(VMContext& context) {
    APITOOLS_ARG(SDL_GameController, gamecontroller, CONTROLLER_KIND, 1);
    APITOOLS_OBJECT_REQUIRED(button_bind_obj, 0, L"Game.SDL2.GameControllerButtonBind");
    const SDL_GameControllerAxis axis = (SDL_GameControllerAxis)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;
    
    SDL_GameControllerButtonBind return_value = SDL_GameControllerGetBindForAxis(gamecontroller, axis);
    sdl_gamecontroller_button_bind_read(&return_value, button_bind_obj);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_get_axis(VMContext& context) {
    APITOOLS_ARG(SDL_GameController, gamecontroller, CONTROLLER_KIND, 1);
    const SDL_GameControllerAxis axis = (SDL_GameControllerAxis)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_GameControllerGetAxis(gamecontroller, axis));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_get_button_from_string(VMContext& context) {
    const std::wstring w_str = APITools_GetText(context, 1);
    const  std::string str = UnicodeToBytes(w_str);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_GameControllerGetButtonFromString(str.c_str()));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_get_string_for_button(VMContext& context) {
    const SDL_GameControllerButton button = (SDL_GameControllerButton)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetStringValue(context, 0, BytesToUnicode(SDL_GameControllerGetStringForButton(button)));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_get_bind_for_button(VMContext& context) {
    APITOOLS_ARG(SDL_GameController, gamecontroller, CONTROLLER_KIND, 1);
    APITOOLS_OBJECT_REQUIRED(button_bind_obj, 0, L"Game.SDL2.GameControllerButtonBind");
    const SDL_GameControllerButton button = (SDL_GameControllerButton)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;
    SDL_GameControllerButtonBind return_value = SDL_GameControllerGetBindForButton(gamecontroller, button);
    sdl_gamecontroller_button_bind_read(&return_value, button_bind_obj);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_get_button(VMContext& context) {
    APITOOLS_ARG(SDL_GameController, gamecontroller, CONTROLLER_KIND, 1);
    const SDL_GameControllerButton button = (SDL_GameControllerButton)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_GameControllerGetButton(gamecontroller, button));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_get_num_touchpads(VMContext& context) {
    APITOOLS_ARG(SDL_GameController, gamecontroller, CONTROLLER_KIND, 1);
    APITools_SetIntValue(context, 0, SDL_GameControllerGetNumTouchpads(gamecontroller));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_rumble(VMContext& context) {
    APITOOLS_ARG(SDL_GameController, gamecontroller, CONTROLLER_KIND, 1);
    const int low_frequency_rumble = (int)APITools_GetIntValue(context, 2);
    const int high_frequency_rumble = (int)APITools_GetIntValue(context, 3);
    const int duration_ms = (int)APITools_GetIntValue(context, 4);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_GameControllerRumble(gamecontroller, low_frequency_rumble, high_frequency_rumble, duration_ms));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gamecontroller_close(VMContext& context) {
    SdlHandles::Close(context, CONTROLLER_KIND, APITools_GetIntValue(context, 0));
  }

  //
  // Joystick
  // 
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_joystick_open(VMContext& context) {
    const int device_index = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SdlHandles::Joystick(SDL_JoystickOpen(device_index)));

  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_joystick_sdl_joystick_get_type(VMContext& context) {
    APITOOLS_ARG(SDL_Joystick, joystick, JOYSTICK_KIND, 1);
    APITools_SetIntValue(context, 0, SDL_JoystickGetType(joystick));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_joystick_sdl_joystick_get_device_type(VMContext& context) {
    const int device_index = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_JoystickGetDeviceType(device_index));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_joystick_sdl_joystick_get_device_product_version(VMContext& context) {
    const int device_index = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_JoystickGetDeviceProductVersion(device_index));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_joystick_sdl_joystick_get_device_product(VMContext& context) {
    const int device_index = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_JoystickGetDeviceProduct(device_index));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_joystick_sdl_joystick_get_product_version(VMContext& context) {
    APITOOLS_ARG(SDL_Joystick, joystick, JOYSTICK_KIND, 1);
    APITools_SetIntValue(context, 0, joystick ? SDL_JoystickGetProductVersion(joystick) : 0);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
    void sdl_joystick_sdl_joystick_get_device_instanceid(VMContext& context) {
    const int device_index = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_JoystickGetDeviceInstanceID(device_index));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_joystick_sdl_joystick_get_device_vendor(VMContext& context) {
    const int device_index = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SDL_JoystickGetDeviceVendor(device_index));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_joystick_sdl_joystick_get_product(VMContext& context) {
    APITOOLS_ARG(SDL_Joystick, joystick, JOYSTICK_KIND, 1);
    APITools_SetIntValue(context, 0, joystick ? SDL_JoystickGetProduct(joystick) : 0);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_joystick_sdl_joystick_get_vendor(VMContext& context) {
    APITOOLS_ARG(SDL_Joystick, joystick, JOYSTICK_KIND, 1);
    APITools_SetIntValue(context, 0, joystick ? SDL_JoystickGetVendor(joystick) : 0);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_joystick_sdl_joystick_get_axis_initial_state(VMContext& context) {
    APITOOLS_ARG(SDL_Joystick, joystick, JOYSTICK_KIND, 1);
    const int axis = (int)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;

    Sint16 state;
    APITools_SetIntValue(context, 0, SDL_JoystickGetAxisInitialState(joystick, axis, &state));
    APITools_SetIntValue(context, 3, state);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_joystick_current_power_level(VMContext& context) {
    APITOOLS_ARG(SDL_Joystick, joystick, JOYSTICK_KIND, 1);
    APITools_SetIntValue(context, 0, (size_t)SDL_JoystickCurrentPowerLevel(joystick));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_joystick_from_instance_id(VMContext& context) {
    const int instance_id = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, SdlHandles::FoundJoystick(SDL_JoystickFromInstanceID(instance_id), nullptr));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_display_get_display_dpi(VMContext& context) {
    const int displayIndex = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;

    float ddpi; float hdpi; float vdpi;
    APITools_SetIntValue(context, 0, (size_t)SDL_GetDisplayDPI(displayIndex, &ddpi, &hdpi, &vdpi));

    APITools_SetFloatValue(context, 2, ddpi);
    APITools_SetFloatValue(context, 3, hdpi);
    APITools_SetFloatValue(context, 4, vdpi);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_joystick_close(VMContext& context) {
    SdlHandles::Close(context, JOYSTICK_KIND, APITools_GetIntValue(context, 0));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_joystick_nums(VMContext& context) {
    APITools_SetIntValue(context, 0, SDL_NumJoysticks());
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_joystick_name(VMContext& context) {
    APITOOLS_ARG(SDL_Joystick, joystick, JOYSTICK_KIND, 1);
    const  std::string return_value = SdlText(SDL_JoystickName(joystick));
    
    const std::wstring w_return_value(return_value.begin(), return_value.end());
    APITools_SetStringValue(context, 0, w_return_value);
  }

  //
  // Mixer
  //
  static Uint8* audio_buffer_pos; static int audio_buffer_len;

  static void audio_callback(void* userdata, Uint8* stream, int len) {
    if(!audio_buffer_len) {
      return;
    }

    len = (len > audio_buffer_len) ? audio_buffer_len : len;
    SDL_memcpy(stream, audio_buffer_pos, len);

    audio_buffer_pos += len;
    audio_buffer_len -= len;
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_record_id_pcm(VMContext& context) {
    const int dev_id = (int)APITools_GetIntValue(context, 1);
    const int sample_rate = (int)APITools_GetIntValue(context, 2);
    const int audio_format = (int)APITools_GetIntValue(context, 3);
    const int channels = (int)APITools_GetIntValue(context, 4);
    const int time_secs = (int)APITools_GetIntValue(context, 5);
    APITOOLS_ARGS_OK;
    APITOOLS_ARRAY_HOLDER(output_holder, 0, APITOOLS_BYTE_ARRAY);

    if(SDL_Init(SDL_INIT_AUDIO) < 0) {
      output_holder[0] = 0;
      SDL_CloseAudio();
      return;
    }

    const int BUFFER_SIZE = 4096;
    SDL_AudioSpec desiredSpec;
    SDL_zero(desiredSpec);
    desiredSpec.freq = sample_rate;
    desiredSpec.format = audio_format;
    desiredSpec.channels = channels;
    desiredSpec.samples = BUFFER_SIZE;
    desiredSpec.callback = nullptr;

    SDL_AudioSpec obtainedSpec;
    SDL_zero(obtainedSpec);

    SDL_AudioDeviceID dev = SDL_OpenAudioDevice(SDL_GetAudioDeviceName(dev_id, SDL_TRUE), SDL_TRUE, &desiredSpec, &obtainedSpec, 0);
    if(!dev) {
      output_holder[0] = 0;
      SDL_CloseAudio();
      return;
    }

    SDL_PauseAudioDevice(dev, 0);

    const Uint32 total_bytes = sample_rate * channels * (obtainedSpec.format == AUDIO_S16LSB ? 2 : 1) * time_secs;

    Uint8 buffer[BUFFER_SIZE] = { 0 };
    std::vector<Uint8> audio_buffer;
    Uint32 captured = 0;
    {
      // recording takes the whole requested time; park for it. Only C
      // memory is touched until the result is copied out below.
      APITools_Parked parked(context);
      while(captured < total_bytes) {
        Uint32 available = SDL_GetQueuedAudioSize(dev);
        if(available >= BUFFER_SIZE) {
          SDL_DequeueAudio(dev, buffer, BUFFER_SIZE);
          audio_buffer.insert(audio_buffer.end(), buffer, buffer + BUFFER_SIZE);
          captured += BUFFER_SIZE;
        }
        else {
          SDL_Delay(10);
        }
      }

      SDL_CloseAudioDevice(dev);
      SDL_CloseAudio();
      SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }

    // re-read: the holder is an object, and a collection while parked may
    // have moved it
    output_holder = APITools_GetArray(context, 0);

    // copy output
    size_t* output_byte_array = APITools_MakeByteArray(context, audio_buffer.size());
    unsigned char* output_byte_array_buffer = reinterpret_cast<unsigned char*>(output_byte_array + 3);
    memcpy(output_byte_array_buffer, audio_buffer.data(), audio_buffer.size() * sizeof(Uint8));
    output_holder[0] = (size_t)output_byte_array;
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_record_pcm(VMContext& context) {
    const int sample_rate = (int)APITools_GetIntValue(context, 1);
    const int audio_format = (int)APITools_GetIntValue(context, 2);
    const int channels = (int)APITools_GetIntValue(context, 3);
    const int time_secs = (int)APITools_GetIntValue(context, 4);
    APITOOLS_ARGS_OK;
    APITOOLS_ARRAY_HOLDER(output_holder, 0, APITOOLS_BYTE_ARRAY);

    if(SDL_Init(SDL_INIT_AUDIO) < 0) {
      output_holder[0] = 0;
      SDL_CloseAudio();
      return;
    }

    const int BUFFER_SIZE = 4096;
    SDL_AudioSpec desiredSpec;
    SDL_zero(desiredSpec);
    desiredSpec.freq = sample_rate;
    desiredSpec.format = audio_format;
    desiredSpec.channels = channels;
    desiredSpec.samples = BUFFER_SIZE;
    desiredSpec.callback = nullptr;

    SDL_AudioSpec obtainedSpec;
    SDL_zero(obtainedSpec);

    SDL_AudioDeviceID dev = SDL_OpenAudioDevice(nullptr, SDL_TRUE, &desiredSpec, &obtainedSpec, 0);
    if(!dev) {
      output_holder[0] = 0;
      SDL_CloseAudio();
      return;
    }

    SDL_PauseAudioDevice(dev, 0);

    const Uint32 total_bytes = sample_rate * channels * (obtainedSpec.format == AUDIO_S16LSB ? 2 : 1) * time_secs;

    Uint8 buffer[BUFFER_SIZE] = { 0 };
    std::vector<Uint8> audio_buffer;
    Uint32 captured = 0;
    {
      // recording takes the whole requested time; park for it. Only C
      // memory is touched until the result is copied out below.
      APITools_Parked parked(context);
      while(captured < total_bytes) {
        Uint32 available = SDL_GetQueuedAudioSize(dev);
        if(available >= BUFFER_SIZE) {
          SDL_DequeueAudio(dev, buffer, BUFFER_SIZE);        
          audio_buffer.insert(audio_buffer.end(), buffer, buffer + BUFFER_SIZE);
          captured += BUFFER_SIZE;
        }
        else {
          SDL_Delay(10);
        }
      }

      SDL_CloseAudioDevice(dev);
      SDL_CloseAudio();
      SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }

    // re-read: the holder is an object, and a collection while parked may
    // have moved it
    output_holder = APITools_GetArray(context, 0);

    // copy output
    size_t* output_byte_array = APITools_MakeByteArray(context, audio_buffer.size());
    unsigned char* output_byte_array_buffer = reinterpret_cast<unsigned char*>(output_byte_array + 3);
    memcpy(output_byte_array_buffer, audio_buffer.data(), audio_buffer.size() * sizeof(Uint8));
    output_holder[0] = (size_t)output_byte_array;
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_play_pcm(VMContext& context) {
    APITOOLS_ARRAY(byte_array, 1, APITOOLS_BYTE_ARRAY);
    audio_buffer_len = ((long)APITools_GetArraySize(byte_array));
    audio_buffer_pos = (Uint8*)APITools_GetArray(byte_array);

    const int sample_rate = (int)APITools_GetIntValue(context, 2);
    const int audio_format = (int)APITools_GetIntValue(context, 3);
    const int channels = (int)APITools_GetIntValue(context, 4);
    APITOOLS_ARGS_OK;
        
    if(SDL_Init(SDL_INIT_AUDIO) < 0) {
      APITools_SetIntValue(context, 0, 0);
      SDL_CloseAudio();
      return;
    }

    SDL_AudioSpec spec;
    SDL_zero(spec);
    spec.freq = sample_rate;
    spec.format = audio_format;
    spec.channels = channels;
    spec.samples = 4096;
    spec.callback = audio_callback;

    if(SDL_OpenAudio(&spec, nullptr ) < 0) {
      APITools_SetIntValue(context, 0, 0);
      SDL_CloseAudio();
      return;
    }

    SDL_PauseAudio(0);
    {
      // playback takes as long as the sound; park for it. The audio callback
      // reads the argument Byte[] meanwhile, which is safe: arrays live in the
      // old generation and never move, and the caller still holds it.
      APITools_Parked parked(context);
      while(audio_buffer_len > 0) {
        SDL_Delay(100);
      }
    }

    SDL_CloseAudio();
        
    APITools_SetIntValue(context, 0, 1);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_record_devs(VMContext& context) {
    if(SDL_Init(SDL_INIT_AUDIO) < 0) {
      if(size_t* const none = APITools_GetArrayRef(context, 0, APITOOLS_STRING_ARRAY)) {
        none[0] = 0;
      }
      SDL_CloseAudio();
      return;
    }

    APITOOLS_ARRAY_HOLDER(output_holder, 0, APITOOLS_STRING_ARRAY);

    const int dev_count = SDL_GetNumAudioDevices(SDL_TRUE);
    if(dev_count < 1) {
      output_holder[0] = 0;
      SDL_CloseAudio();
      return;
    }

    size_t* str_obj_array = APITools_MakeIntArray(context, dev_count);
    size_t* str_obj_array_ptr = str_obj_array + 3;

    for(int i = 0; i < dev_count; ++i) {
      const char* dev_name = SDL_GetAudioDeviceName(i, SDL_TRUE);
      const std::wstring wdevice_name = L"id=" + std::to_wstring(i) + L", name='" + BytesToUnicode(dev_name) + L'\'';
      str_obj_array_ptr[i] = (size_t)APITools_CreateStringObject(context, wdevice_name);
    }

    SDL_CloseAudio();

    output_holder[0] = (size_t)str_obj_array;
  }
  
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_open_audio(VMContext& context) {
    const int frequency = (int)APITools_GetIntValue(context, 1);
    const int format = (int)APITools_GetIntValue(context, 2);
    const int channels = (int)APITools_GetIntValue(context, 3);
    const int chunksize = (int)APITools_GetIntValue(context, 4);
    APITOOLS_ARGS_OK;
    
    APITools_SetIntValue(context, 0, Mix_OpenAudio(frequency, format, channels, chunksize));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_init(VMContext& context) {
    const int flags = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, Mix_Init(flags));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_quit(VMContext& context) {
    SdlHandles::QuitMixer();
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_close(VMContext& context) {
    Mix_CloseAudio();
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_audio_close(VMContext& context) {
    SDL_CloseAudio();
  }
  
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_load_wav(VMContext& context) {
    const std::wstring w_file = APITools_GetText(context, 1);
    const  std::string extension = UnicodeToBytes(w_file);
    APITOOLS_ARGS_OK;

    APITools_SetIntValue(context, 0, APITools_OpenHandle(CHUNK_KIND, Mix_LoadWAV(extension.c_str()), free_chunk));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_play_channel_timed(VMContext& context) {
    const int channel = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARG(Mix_Chunk, chunk, CHUNK_KIND, 2);
    const int loops = (int)APITools_GetIntValue(context, 3);
    const int ticks = (int)APITools_GetIntValue(context, 4);
    APITOOLS_ARGS_OK;

    APITools_SetIntValue(context, 0, Mix_PlayChannelTimed(channel, chunk, loops, ticks));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_fade_in_channel_timed(VMContext& context) {
    const int channel = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARG(Mix_Chunk, chunk, CHUNK_KIND, 2);
    const int loops = (int)APITools_GetIntValue(context, 3);
    const int ms = (int)APITools_GetIntValue(context, 4);
    const int ticks = (int)APITools_GetIntValue(context, 5);
    APITOOLS_ARGS_OK;

    APITools_SetIntValue(context, 0, Mix_FadeInChannelTimed(channel, chunk, loops, ms, ticks));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_fade_out_channel(VMContext& context) {
    const int which = (int)APITools_GetIntValue(context, 1);
    const int ms = (int)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;

    APITools_SetIntValue(context, 0, Mix_FadeOutChannel(which, ms));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_playing(VMContext& context) {
    const int channel = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, Mix_Playing(channel));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_free_wav(VMContext& context) {
    APITools_CloseHandle(context, CHUNK_KIND, APITools_GetIntValue(context, 0));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_load_mus(VMContext& context) {
    const std::wstring w_file = APITools_GetText(context, 1);
    const  std::string file = UnicodeToBytes(w_file);
    APITOOLS_ARGS_OK;

    Mix_Music* music = Mix_LoadMUS(file.c_str());
    APITools_SetIntValue(context, 0, SdlHandles::Music(music));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_play_music(VMContext& context) {
    APITOOLS_ARG(Mix_Music, music, MUSIC_KIND, 1);
    const int loops = (int)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;

    APITools_SetIntValue(context, 0, Mix_PlayMusic(music, loops));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_volume(VMContext& context) {
    const int channel = (int)APITools_GetIntValue(context, 1);
    const int volume = (int)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;

    APITools_SetIntValue(context, 0, Mix_Volume(channel, volume));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_set_panning(VMContext& context) {
    const int channel = (int)APITools_GetIntValue(context, 1);
    const int left = (int)APITools_GetIntValue(context, 2);
    const int right = (int)APITools_GetIntValue(context, 3);
    APITOOLS_ARGS_OK;

    if(left < 0 || left > 255 || right < 0 || right > 255) {
      APITools_SetIntValue(context, 0, 0);
      return;
    }

    APITools_SetIntValue(context, 0, Mix_SetPanning(channel, (Uint8)left, (Uint8)right));
  }

  //
  // Queued (push) audio: open a playback device with no callback, then queue
  // generated samples onto it. The device opens PAUSED, as SDL opens every
  // device; nothing plays until Pause(false).
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_audio_device_open(VMContext& context) {
    SDL_AudioSpec desired;
    SDL_zero(desired);
    desired.freq = (int)APITools_GetIntValue(context, 1);
    desired.format = (SDL_AudioFormat)APITools_GetIntValue(context, 2);
    desired.channels = (Uint8)APITools_GetIntValue(context, 3);
    desired.samples = (Uint16)APITools_GetIntValue(context, 4);
    APITOOLS_ARGS_OK;
    desired.callback = nullptr;

    // no allowed changes: SDL converts, so the queued bytes are always in the
    // format the caller asked for
    SDL_AudioSpec obtained;
    const SDL_AudioDeviceID device = SDL_OpenAudioDevice(nullptr, 0, &desired, &obtained, 0);
    APITools_SetIntValue(context, 0, device);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_audio_device_close(VMContext& context) {
    const SDL_AudioDeviceID device = (SDL_AudioDeviceID)APITools_GetIntValue(context, 0);
    APITOOLS_ARGS_OK;
    if(device) {
      SDL_CloseAudioDevice(device);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_audio_device_pause(VMContext& context) {
    const SDL_AudioDeviceID device = (SDL_AudioDeviceID)APITools_GetIntValue(context, 0);
    const int pause_on = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    if(device) {
      SDL_PauseAudioDevice(device, pause_on);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_audio_device_queue(VMContext& context) {
    const SDL_AudioDeviceID device = (SDL_AudioDeviceID)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITOOLS_ARRAY_REF(bytes_holder, 2, APITOOLS_BYTE_ARRAY);
    size_t* byte_array = bytes_holder ? (size_t*)bytes_holder[0] : nullptr;

    if(!device || !byte_array) {
      APITools_SetIntValue(context, 0, -1);
      return;
    }

    const size_t byte_count = APITools_GetArraySize(byte_array);
    const void* bytes = (const void*)APITools_GetArray(byte_array);
    APITools_SetIntValue(context, 0, SDL_QueueAudio(device, bytes, (Uint32)byte_count));
  }

  // Float[] samples (doubles) queued as 32-bit floats, for a device opened with
  // a 32-bit float format
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_audio_device_queue_floats(VMContext& context) {
    const SDL_AudioDeviceID device = (SDL_AudioDeviceID)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITOOLS_ARRAY_REF(floats_holder, 2, APITOOLS_FLOAT_ARRAY);
    size_t* float_array = floats_holder ? (size_t*)floats_holder[0] : nullptr;

    if(!device || !float_array) {
      APITools_SetIntValue(context, 0, -1);
      return;
    }

    const size_t count = APITools_GetArraySize(float_array);
    const double* source = (const double*)APITools_GetArray(float_array);

    std::vector<float> samples(count);
    for(size_t i = 0; i < count; ++i) {
      samples[i] = (float)source[i];
    }

    APITools_SetIntValue(context, 0, SDL_QueueAudio(device, samples.data(), (Uint32)(count * sizeof(float))));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_audio_device_get_queued_size(VMContext& context) {
    const SDL_AudioDeviceID device = (SDL_AudioDeviceID)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, device ? SDL_GetQueuedAudioSize(device) : 0);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_audio_device_clear(VMContext& context) {
    const SDL_AudioDeviceID device = (SDL_AudioDeviceID)APITools_GetIntValue(context, 0);
    APITOOLS_ARGS_OK;
    if(device) {
      SDL_ClearQueuedAudio(device);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_volume_music(VMContext& context) {
    const int volume = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, Mix_VolumeMusic(volume));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_halt_channel(VMContext& context) {
    const int channel = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, Mix_HaltChannel(channel));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_fade_in_music(VMContext& context) {
    APITOOLS_ARG(Mix_Music, music, MUSIC_KIND, 1);
    const int loops = (int)APITools_GetIntValue(context, 2);
    const int ms = (int)APITools_GetIntValue(context, 3);
    APITOOLS_ARGS_OK;

    APITools_SetIntValue(context, 0, Mix_FadeInMusic(music, loops, ms));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_fade_out_music(VMContext& context) {
    const int ms = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, Mix_FadeOutMusic(ms));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_playing_music(VMContext& context) {
    APITools_SetIntValue(context, 0, Mix_PlayingMusic());
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_paused_music(VMContext& context) {
    APITools_SetIntValue(context, 0, Mix_PausedMusic());
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_halt_music(VMContext& context) {
    Mix_HaltMusic();
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_resume_music(VMContext& context) {
    Mix_ResumeMusic();
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_pause_music(VMContext& context) {
    Mix_PauseMusic();
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_mixer_free_mus(VMContext& context) {
    SdlHandles::Close(context, MUSIC_KIND, APITools_GetIntValue(context, 0));
  }

  // platform
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_platform_get(VMContext& context) {
    const  std::string value = SdlText(SDL_GetPlatform());
    const std::wstring return_value(value.begin(), value.end());
    APITools_SetStringValue(context, 0, return_value);
  }

  // cpu
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_cpu_get_count(VMContext& context) {
    APITools_SetIntValue(context, 0, SDL_GetCPUCount());
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_cpu_get_cache_line_size(VMContext& context) {
    APITools_SetIntValue(context, 0, SDL_GetCPUCacheLineSize());
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_cpu_hasrdtsc(VMContext& context) {
    const int return_value = SDL_HasRDTSC();
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_cpu_has_alti_vec(VMContext& context) {
    const int return_value = SDL_HasAltiVec();
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_cpu_hasmmx(VMContext& context) {
    const int return_value = SDL_HasMMX();
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_cpu_has3d_now(VMContext& context) {
    const int return_value = SDL_Has3DNow();
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_cpu_hassse(VMContext& context) {
    const int return_value = SDL_HasSSE();
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_cpu_hassse2(VMContext& context) {
    const int return_value = SDL_HasSSE2();
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_cpu_hassse3(VMContext& context) {
    const int return_value = SDL_HasSSE3();
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_cpu_hassse41(VMContext& context) {
    const int return_value = SDL_HasSSE41();
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_cpu_hassse42(VMContext& context) {
    const int return_value = SDL_HasSSE42();
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_cpu_hasavx(VMContext& context) {
    const int return_value = SDL_HasAVX();
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_cpu_hasavx2(VMContext& context) {
    const int return_value = SDL_HasAVX2();
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_cpu_get_systemram(VMContext& context) {
    const int return_value = SDL_GetSystemRAM();
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_filesystem_get_base_path(VMContext& context) {
    const  std::string value = SdlText(SDL_GetBasePath());
    const std::wstring return_value = BytesToUnicode(value);
    APITools_SetStringValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_filesystem_get_pref_path(VMContext& context) {
    const std::wstring w_org = APITools_GetText(context, 1);
    const  std::string org = UnicodeToBytes(w_org);

    const std::wstring w_app = APITools_GetText(context, 2);
    const  std::string app = UnicodeToBytes(w_app);
    APITOOLS_ARGS_OK;

    const  std::string value = SdlText(SDL_GetPrefPath(org.c_str(), app.c_str()));

    const std::wstring return_value = BytesToUnicode(value);
    APITools_SetStringValue(context, 0, return_value);
  }

  // power
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_power_get_info(VMContext& context) {
    int secs, pct;
    const SDL_PowerState return_value = SDL_GetPowerInfo(&secs, &pct);

    APITools_SetIntValue(context, 0, return_value);
    APITools_SetIntValue(context, 1, secs);
    APITools_SetIntValue(context, 2, pct);
  }

  //////////////////// SDL2_gfx routines ////////////////////

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_pixel_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int x = (int)APITools_GetIntValue(context, 2);
    const int y = (int)APITools_GetIntValue(context, 3);
    APITOOLS_ARGS_OK;

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 4, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    const int return_value = pixelRGBA(renderer, x, y, color.r, color.g, color.b, color.a);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
    void sdl_renderer_is_clip_enabled(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    APITools_SetIntValue(context, 0, SDL_RenderIsClipEnabled(renderer));
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_hline_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int x1 = (int)APITools_GetIntValue(context, 2);
    const int x2 = (int)APITools_GetIntValue(context, 3);
    const int y = (int)APITools_GetIntValue(context, 4);
    APITOOLS_ARGS_OK;

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 5, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    const int return_value = hlineRGBA(renderer, x1, x2, y, color.r, color.g, color.b, color.a);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_vline_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int x = (int)APITools_GetIntValue(context, 2);
    const int y1 = (int)APITools_GetIntValue(context, 3);
    const int y2 = (int)APITools_GetIntValue(context, 4);
    APITOOLS_ARGS_OK;

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 5, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    const int return_value = vlineRGBA(renderer, x, y1, y2, color.r, color.g, color.b, color.a);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_rectangle_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int x1 = (int)APITools_GetIntValue(context, 2);
    const int y1 = (int)APITools_GetIntValue(context, 3);
    const int x2 = (int)APITools_GetIntValue(context, 4);
    const int y2 = (int)APITools_GetIntValue(context, 5);
    APITOOLS_ARGS_OK;

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 6, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    const int return_value = rectangleRGBA(renderer, x1, y1, x2, y2, color.r, color.g, color.b, color.a);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_rounded_rectangle_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int x1 = (int)APITools_GetIntValue(context, 2);
    const int y1 = (int)APITools_GetIntValue(context, 3);
    const int x2 = (int)APITools_GetIntValue(context, 4);
    const int y2 = (int)APITools_GetIntValue(context, 5);
    const int rad = (int)APITools_GetIntValue(context, 6);
    APITOOLS_ARGS_OK;

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 7, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    const int return_value = roundedRectangleRGBA(renderer, x1, y1, x2, y2, rad, color.r, color.g, color.b, color.a);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
    void sdl_renderer_box_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int x1 = (int)APITools_GetIntValue(context, 2);
    const int y1 = (int)APITools_GetIntValue(context, 3);
    const int x2 = (int)APITools_GetIntValue(context, 4);
    const int y2 = (int)APITools_GetIntValue(context, 5);
    APITOOLS_ARGS_OK;

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 6, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    const int return_value = boxRGBA(renderer, x1, y1, x2, y2, color.r, color.g, color.b, color.a);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_rounded_box_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int x1 = (int)APITools_GetIntValue(context, 2);
    const int y1 = (int)APITools_GetIntValue(context, 3);
    const int x2 = (int)APITools_GetIntValue(context, 4);
    const int y2 = (int)APITools_GetIntValue(context, 5);
    const int rad = (int)APITools_GetIntValue(context, 6);
    APITOOLS_ARGS_OK;

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 7, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    const int return_value = roundedBoxRGBA(renderer, x1, y1, x2, y2, rad, color.r, color.g, color.b, color.a);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_line_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int x1 = (int)APITools_GetIntValue(context, 2);
    const int y1 = (int)APITools_GetIntValue(context, 3);
    const int x2 = (int)APITools_GetIntValue(context, 4);
    const int y2 = (int)APITools_GetIntValue(context, 5);
    APITOOLS_ARGS_OK;

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 6, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    const int return_value = lineRGBA(renderer, x1, y1, x2, y2, color.r, color.g, color.b, color.a);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_aaline_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int x1 = (int)APITools_GetIntValue(context, 2);
    const int y1 = (int)APITools_GetIntValue(context, 3);
    const int x2 = (int)APITools_GetIntValue(context, 4);
    const int y2 = (int)APITools_GetIntValue(context, 5);
    APITOOLS_ARGS_OK;

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 6, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    const int return_value = aalineRGBA(renderer, x1, y1, x2, y2, color.r, color.g, color.b, color.a);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_thick_line_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int x1 = (int)APITools_GetIntValue(context, 2);
    const int y1 = (int)APITools_GetIntValue(context, 3);
    const int x2 = (int)APITools_GetIntValue(context, 4);
    const int y2 = (int)APITools_GetIntValue(context, 5);
    const int width = (int)APITools_GetIntValue(context, 6);
    APITOOLS_ARGS_OK;

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 7, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    const int return_value = thickLineRGBA(renderer, x1, y1, x2, y2, width, color.r, color.g, color.b, color.a);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_circle_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int x = (int)APITools_GetIntValue(context, 2);
    const int y = (int)APITools_GetIntValue(context, 3);
    const int rad = (int)APITools_GetIntValue(context, 4);
    APITOOLS_ARGS_OK;

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 5, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    const int return_value = circleRGBA(renderer, x, y, rad, color.r, color.g, color.b, color.a);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_arc_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int x = (int)APITools_GetIntValue(context, 2);
    const int y = (int)APITools_GetIntValue(context, 3);
    const int rad = (int)APITools_GetIntValue(context, 4);
    const int start = (int)APITools_GetIntValue(context, 5);
    const int end = (int)APITools_GetIntValue(context, 6);
    APITOOLS_ARGS_OK;

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 7, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    const int return_value = arcRGBA(renderer, x, y, rad, start, end, color.r, color.g, color.b, color.a);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_aacircle_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int x = (int)APITools_GetIntValue(context, 2);
    const int y = (int)APITools_GetIntValue(context, 3);
    const int rad = (int)APITools_GetIntValue(context, 4);
    APITOOLS_ARGS_OK;

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 5, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    const int return_value = aacircleRGBA(renderer, x, y, rad, color.r, color.g, color.b, color.a);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_filled_circle_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int x = (int)APITools_GetIntValue(context, 2);
    const int y = (int)APITools_GetIntValue(context, 3);
    const int r = (int)APITools_GetIntValue(context, 4);
    APITOOLS_ARGS_OK;

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 5, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    const int return_value = filledCircleRGBA(renderer, x, y, r, color.r, color.g, color.b, color.a);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_ellipse_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int x = (int)APITools_GetIntValue(context, 2);
    const int y = (int)APITools_GetIntValue(context, 3);
    const int rx = (int)APITools_GetIntValue(context, 4);
    const int ry = (int)APITools_GetIntValue(context, 5);
    APITOOLS_ARGS_OK;

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 6, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    const int return_value = ellipseRGBA(renderer, x, y, rx, ry, color.r, color.g, color.b, color.a);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_aaellipse_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int x = (int)APITools_GetIntValue(context, 2);
    const int y = (int)APITools_GetIntValue(context, 3);
    const int rx = (int)APITools_GetIntValue(context, 4);
    const int ry = (int)APITools_GetIntValue(context, 5);
    APITOOLS_ARGS_OK;

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 6, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    const int return_value = aaellipseRGBA(renderer, x, y, rx, ry, color.r, color.g, color.b, color.a);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_filled_ellipse_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int x = (int)APITools_GetIntValue(context, 2);
    const int y = (int)APITools_GetIntValue(context, 3);
    const int rx = (int)APITools_GetIntValue(context, 4);
    const int ry = (int)APITools_GetIntValue(context, 5);
    APITOOLS_ARGS_OK;

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 6, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    const int return_value = filledEllipseRGBA(renderer, x, y, rx, ry, color.r, color.g, color.b, color.a);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_pie_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int x = (int)APITools_GetIntValue(context, 2);
    const int y = (int)APITools_GetIntValue(context, 3);
    const int rad = (int)APITools_GetIntValue(context, 4);
    const int start = (int)APITools_GetIntValue(context, 5);
    const int end = (int)APITools_GetIntValue(context, 6);
    APITOOLS_ARGS_OK;

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 7, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    const int return_value = pieRGBA(renderer, x, y, rad, start, end, color.r, color.g, color.b, color.a);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_filled_pie_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int x = (int)APITools_GetIntValue(context, 2);
    const int y = (int)APITools_GetIntValue(context, 3);
    const int rad = (int)APITools_GetIntValue(context, 4);
    const int start = (int)APITools_GetIntValue(context, 5);
    const int end = (int)APITools_GetIntValue(context, 6);
    APITOOLS_ARGS_OK;

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 7, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    const int return_value = filledPieRGBA(renderer, x, y, rad, start, end, color.r, color.g, color.b, color.a);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_trigon_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int x1 = (int)APITools_GetIntValue(context, 2);
    const int y1 = (int)APITools_GetIntValue(context, 3);
    const int x2 = (int)APITools_GetIntValue(context, 4);
    const int y2 = (int)APITools_GetIntValue(context, 5);
    const int x3 = (int)APITools_GetIntValue(context, 6);
    const int y3 = (int)APITools_GetIntValue(context, 7);
    APITOOLS_ARGS_OK;

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 8, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    const int return_value = trigonRGBA(renderer, x1, y1, x2, y2, x3, y3, color.r, color.g, color.b, color.a);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_aatrigon_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int x1 = (int)APITools_GetIntValue(context, 2);
    const int y1 = (int)APITools_GetIntValue(context, 3);
    const int x2 = (int)APITools_GetIntValue(context, 4);
    const int y2 = (int)APITools_GetIntValue(context, 5);
    const int x3 = (int)APITools_GetIntValue(context, 6);
    const int y3 = (int)APITools_GetIntValue(context, 7);
    APITOOLS_ARGS_OK;

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 8, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    const int return_value = aatrigonRGBA(renderer, x1, y1, x2, y2, x3, y3, color.r, color.g, color.b, color.a);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_filled_trigon_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int x1 = (int)APITools_GetIntValue(context, 2);
    const int y1 = (int)APITools_GetIntValue(context, 3);
    const int x2 = (int)APITools_GetIntValue(context, 4);
    const int y2 = (int)APITools_GetIntValue(context, 5);
    const int x3 = (int)APITools_GetIntValue(context, 6);
    const int y3 = (int)APITools_GetIntValue(context, 7);
    APITOOLS_ARGS_OK;

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 8, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    const int return_value = filledTrigonRGBA(renderer, x1, y1, x2, y2, x3, y3, color.r, color.g, color.b, color.a);
    APITools_SetIntValue(context, 0, return_value);
  }
  
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_polygon_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);

    size_t* vx_ary = nullptr;
    APITOOLS_ARRAY_REF(vx_obj, 2, APITOOLS_INT_ARRAY);
    if(vx_obj && vx_obj[0]) {
      vx_ary = (size_t*)vx_obj[0];
    }
    
    size_t* vy_ary = nullptr;
    APITOOLS_ARRAY_REF(vy_obj, 3, APITOOLS_INT_ARRAY);
    if(vy_obj && vy_obj[0]) {
      vy_ary = (size_t*)vy_obj[0];
    }

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 4, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    if(vx_ary && vy_ary && vx_ary[0] == vy_ary[0] && vx_ary[0] < POLY_MAX) {
      const int n = (int)vx_ary[0];

      vx_ary = vx_ary + ARRAY_HEADER_OFFSET;
      vy_ary = vy_ary + ARRAY_HEADER_OFFSET;

      Sint16 x_values[POLY_MAX];
      Sint16 y_values[POLY_MAX];

      for(int i = 0; i < n; ++i) {
        x_values[i] = (Sint16)vx_ary[i];
        y_values[i] = (Sint16)vy_ary[i];
      }

      const int return_value = polygonRGBA(renderer, x_values, y_values, n, color.r, color.g, color.b, color.a);

      APITools_SetIntValue(context, 0, return_value);
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_filled_polygon_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);

    size_t* vx_ary = nullptr;
    APITOOLS_ARRAY_REF(vx_obj, 2, APITOOLS_INT_ARRAY);
    if(vx_obj && vx_obj[0]) {
      vx_ary = (size_t*)vx_obj[0];
    }

    size_t* vy_ary = nullptr;
    APITOOLS_ARRAY_REF(vy_obj, 3, APITOOLS_INT_ARRAY);
    if(vy_obj && vy_obj[0]) {
      vy_ary = (size_t*)vy_obj[0];
    }

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 4, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    if(vx_ary && vy_ary && vx_ary[0] == vy_ary[0] && vx_ary[0] < POLY_MAX) {
      const int n = (int)vx_ary[0];

      vx_ary = vx_ary + ARRAY_HEADER_OFFSET;
      vy_ary = vy_ary + ARRAY_HEADER_OFFSET;

      Sint16 x_values[POLY_MAX];
      Sint16 y_values[POLY_MAX];

      for(int i = 0; i < n; ++i) {
        x_values[i] = (Sint16)vx_ary[i];
        y_values[i] = (Sint16)vy_ary[i];
      }

      const int return_value = filledPolygonRGBA(renderer, x_values, y_values, n, color.r, color.g, color.b, color.a);

      APITools_SetIntValue(context, 0, return_value);
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_aapolygon_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);

    size_t* vx_ary = nullptr;
    APITOOLS_ARRAY_REF(vx_obj, 2, APITOOLS_INT_ARRAY);
    if(vx_obj && vx_obj[0]) {
      vx_ary = (size_t*)vx_obj[0];
    }

    size_t* vy_ary = nullptr;
    APITOOLS_ARRAY_REF(vy_obj, 3, APITOOLS_INT_ARRAY);
    if(vy_obj && vy_obj[0]) {
      vy_ary = (size_t*)vy_obj[0];
    }

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 4, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    if(vx_ary && vy_ary && vx_ary[0] == vy_ary[0] && vx_ary[0] < POLY_MAX) {
      const int n = (int)vx_ary[0];

      vx_ary = vx_ary + ARRAY_HEADER_OFFSET;
      vy_ary = vy_ary + ARRAY_HEADER_OFFSET;

      Sint16 x_values[POLY_MAX];
      Sint16 y_values[POLY_MAX];

      for(int i = 0; i < n; ++i) {
        x_values[i] = (Sint16)vx_ary[i];
        y_values[i] = (Sint16)vy_ary[i];
      }

      const int return_value = aapolygonRGBA(renderer, x_values, y_values, n, color.r, color.g, color.b, color.a);

      APITools_SetIntValue(context, 0, return_value);
    }
    else {
      APITools_SetIntValue(context, 0, -1);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_character_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int x = (int)APITools_GetIntValue(context, 2);
    const int y = (int)APITools_GetIntValue(context, 3);
    const char c = (char)APITools_GetIntValue(context, 4);
    APITOOLS_ARGS_OK;

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 5, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    const int return_value = characterRGBA(renderer, x, y, c, color.r, color.g, color.b, color.a);
    APITools_SetIntValue(context, 0, return_value);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_renderer_string_color(VMContext& context) {
    APITOOLS_ARG(SDL_Renderer, renderer, RENDERER_KIND, 1);
    const int x = (int)APITools_GetIntValue(context, 2);
    const int y = (int)APITools_GetIntValue(context, 3);
    const std::wstring ws = APITools_GetText(context, 4);
    const  std::string s = UnicodeToBytes(ws);
    APITOOLS_ARGS_OK;

    SDL_Color color;
    APITOOLS_OBJECT(color_obj, 5, L"Game.SDL2.Color");
    sdl_color_raw_write(&color, color_obj);

    const int return_value = stringRGBA(renderer, x, y, s.c_str(), color.r, color.g, color.b, color.a);
    APITools_SetIntValue(context, 0, return_value);
  }

  // A GL call needs a context current on the calling thread. Without one most drivers do
  // nothing and macOS's ends the process, so every path that reaches GL asks first. Being
  // loaded is not enough: the pointers stay after the context is gone.
  static bool objk_gl_current() {
    return SDL_GL_GetCurrentContext() != nullptr;
  }

  // ==========================================================================
  // OpenGL ("Game.OpenGL", core/compiler/lib_src/sdl_gl.obs)
  // ==========================================================================
  //
  // This lives in sdl.cpp rather than its own gl_sdl.cpp because lib_api.h
  // defines its helpers as NON-INLINE free functions in the header, so a second
  // translation unit that includes it fails to link with LNK2005 on every
  // APITools_* symbol. That is why all eight native libraries in this repo are
  // exactly one .cpp file each. Splitting the GL layer out would mean either
  // making lib_api.h inline (it is shared by all eight) or shipping a separate
  // libobjk_gl with its own seven per-platform build definitions.
  //
  // --------------------------------------------------------------------------
  // ADDING A GL CALL -- the whole recipe
  // --------------------------------------------------------------------------
  // 1. Add one `void name(VMContext&)` below, with the #ifdef _WIN32
  //    __declspec(dllexport) prologue every function in this file has.
  // 2. Add one method in sdl_gl.obs that calls it by that exact string through
  //    Proxy->GetDllProxy()->CallFunction.
  //
  // Two rules, both load-bearing:
  //
  // SLOT INDICES ARE POSITIONAL. Slot 0 is the return value ONLY if the Objeck
  // method returns something; otherwise the first argument sits at slot 0. Both
  // conventions already exist above -- sdl_window_gl_swap reads its window from
  // slot 0, sdl_window_get_display_index reads its window from slot 1 -- so
  // match the two sides deliberately rather than by habit.
  //
  // MAKE EACH CALL DO REAL WORK. StackInterpreter::SharedLibraryCall resolves
  // the symbol by string on EVERY call (GetProcAddress/dlsym, see
  // core/vm/interpreter.cpp:2981) and each call allocates a Base[] plus a boxed
  // holder per argument. A 1:1 wrapper over GL would be thousands of dlsym
  // calls per frame. So "compile a program from two shader sources" is ONE
  // function here, not the five GL calls it decomposes into.
  //
  // Only GL 1.1 entry points are linked directly (opengl32.lib / -lGL /
  // -framework OpenGL). Everything from GL 2.0 on is resolved through
  // SDL_GL_GetProcAddress into a function table, which is why this needs no
  // GLEW/GLAD dependency: SDL_opengl.h embeds a verbatim copy of Mesa's gl.h
  // and never includes <OpenGL/gl.h> or any other system GL header.
  //
  // The vendored SDL headers DO constrain us, though, and not equally on every
  // platform. This file includes <SDL_opengl_glext.h> above, so the enum and
  // PFNGL*PROC set available at compile time is whatever registry snapshot that
  // copy of SDL carries -- and they are far apart: Windows vendors SDL 2.31
  // (GL_GLEXT_VERSION 20220530, blocks up to GL 4.6), while the macOS tree is
  // SDL 2.0.20 with a 2014 snapshot that stops at GL 4.4. Linux uses whatever
  // the distro ships.
  //
  // Nothing here needs a token newer than 2014, so this costs nothing today.
  // It is a trap for the next capability added: anything from GL 4.5 or 4.6 --
  // direct state access, glClipControl, or the unsuffixed
  // GL_TEXTURE_MAX_ANISOTROPY (use the _EXT spelling, which IS in the old
  // snapshot) -- compiles on four legs and fails on macos-arm64 alone, with an
  // undeclared-identifier error that says nothing about a stale vendored header.
  //

  //
  // Reports the GL version string of the CURRENT context, or "" when there is
  // no current context. glGetString is GL 1.1, so it is linked rather than
  // loaded -- which makes this double as the proof that each platform's build
  // definition really does link a GL library.
  //
  // Until a context exists this correctly returns "". Once one does, this is
  // the assertion macOS needs: macOS hands back a legacy 2.1 context unless a
  // core + forward-compatible profile was requested, and offers no 3.3
  // compatibility profile at all, so silently getting 2.1 is the failure mode
  // to catch here rather than at first shader compile.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_version_string(VMContext& context) {
    const GLubyte* version = objk_gl_current() ? glGetString(GL_VERSION) : nullptr;
    const std::string return_value = version ? reinterpret_cast<const char*>(version) : "";
    const std::wstring w_return_value = BytesToUnicode(return_value);
    APITools_SetStringValue(context, 0, w_return_value);
  }

  //
  // Creates a GL context for a window and makes it current. SDL_GLContext is a
  // typedef for void*, so it crosses as an Int exactly like every other SDL
  // handle here -- invisible to the collector, freed explicitly.
  //
  // Returns 0 on failure; the caller reads Core->GetError() for the reason.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_gl_create_context(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 1);
    SDL_GLContext gl_context = window ? SDL_GL_CreateContext(window) : nullptr;
    APITools_SetIntValue(context, 0, SdlHandles::Context(gl_context));
  }

  //
  // Binds a context to a window on the calling thread. A GL context is current
  // per-thread, so this must be called on whichever thread issues the GL calls.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_window_gl_make_current(VMContext& context) {
    APITOOLS_ARG(SDL_Window, window, WINDOW_KIND, 1);
    APITOOLS_ARG(void, gl_context, GL_CONTEXT_KIND, 2);
    APITools_SetIntValue(context, 0, SDL_GL_MakeCurrent(window, gl_context));
  }

  //
  // Destroys a context. Returns Nil, so the handle is at slot 0 rather than 1.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_delete_context(VMContext& context) {
    SdlHandles::Close(context, GL_CONTEXT_KIND, APITools_GetIntValue(context, 0));
  }

  //
  // Framebuffer state. glClearColor/glClear/glViewport are all GL 1.1, so they
  // link directly and need no proc-address lookup. Colors are GLclampf (32-bit)
  // while Objeck Float is a 64-bit double, hence the narrowing casts -- the same
  // conversion every buffer upload will need.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_clear_color(VMContext& context) {
    const GLclampf r = (GLclampf)APITools_GetFloatValue(context, 0);
    const GLclampf g = (GLclampf)APITools_GetFloatValue(context, 1);
    const GLclampf b = (GLclampf)APITools_GetFloatValue(context, 2);
    const GLclampf a = (GLclampf)APITools_GetFloatValue(context, 3);
    APITOOLS_ARGS_OK;
    if(!objk_gl_current()) {
      return;
    }
    glClearColor(r, g, b, a);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_clear(VMContext& context) {
    const GLbitfield mask = (GLbitfield)APITools_GetIntValue(context, 0);
    APITOOLS_ARGS_OK;
    if(objk_gl_current()) {
      glClear(mask);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_viewport(VMContext& context) {
    const GLint x = (GLint)APITools_GetIntValue(context, 0);
    const GLint y = (GLint)APITools_GetIntValue(context, 1);
    const GLsizei w = (GLsizei)APITools_GetIntValue(context, 2);
    const GLsizei h = (GLsizei)APITools_GetIntValue(context, 3);
    APITOOLS_ARGS_OK;
    if(!objk_gl_current()) {
      return;
    }
    glViewport(x, y, w, h);
  }

  //
  // How a fragment's colour is combined with what is already there. GL 1.1, so
  // linked rather than loaded.
  //
  // GL_BLEND on its own does nothing useful: the default factors are ONE and
  // ZERO, which is exactly "replace", so enabling blending without setting these
  // looks like it worked and changes nothing. That was the state of this
  // binding -- GL_BLEND was in the Capability list with no way to configure it.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_blend_func(VMContext& context) {
    const GLenum source = (GLenum)APITools_GetIntValue(context, 0);
    const GLenum destination = (GLenum)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    if(objk_gl_current()) {
      glBlendFunc(source, destination);
    }
  }

  //
  // Which faces to cull, for a pass that wants the opposite of the usual.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_cull_face(VMContext& context) {
    const GLenum mode = (GLenum)APITools_GetIntValue(context, 0);
    APITOOLS_ARGS_OK;
    if(objk_gl_current()) {
      glCullFace(mode);
    }
  }

  //
  // Whether depth is written. Turning it off while leaving the test on is how
  // transparent geometry is drawn without occluding the transparent things
  // behind it.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_depth_mask(VMContext& context) {
    const GLboolean write = APITools_GetIntValue(context, 0) != 0 ? GL_TRUE : GL_FALSE;
    APITOOLS_ARGS_OK;
    if(objk_gl_current()) {
      glDepthMask(write);
    }
  }

  //
  // glGetError, drained in a loop by the Objeck side. GL accumulates errors in a
  // queue and only clears one per call, so a single check can hide others.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_get_error(VMContext& context) {
    APITools_SetIntValue(context, 0, objk_gl_current() ? glGetError() : 0);
  }
}

// ==========================================================================
// GL 2.0+ entry points
// ==========================================================================
//
// Resolved once through SDL_GL_GetProcAddress and cached here. Objeck never
// sees a proc address, so there is no GLEW/GLAD dependency and no reliance on
// the platform shipping a modern GL header -- SDL_opengl.h carries its own
// embedded copy of Mesa's gl.h and has no per-platform conditionals, so every
// platform compiles against exactly the typedefs below.
//
// Which is why macOS capping OpenGL at 4.1 is a RUNTIME limit here and not a
// compile-time one: the declaration is always present, and an entry point Apple
// does not implement simply comes back null from SDL_GL_GetProcAddress.
//
// Deliberately NOT inside extern "C": these are C++ statics, not exports.

#define GL_FN(name) static PFNGL##name##PROC objk_gl##name = nullptr;
GL_FN(CREATESHADER) GL_FN(SHADERSOURCE) GL_FN(COMPILESHADER)
GL_FN(GETSHADERIV) GL_FN(GETSHADERINFOLOG) GL_FN(DELETESHADER)
GL_FN(CREATEPROGRAM) GL_FN(ATTACHSHADER) GL_FN(LINKPROGRAM)
GL_FN(GETPROGRAMIV) GL_FN(GETPROGRAMINFOLOG) GL_FN(USEPROGRAM)
GL_FN(DELETEPROGRAM) GL_FN(GETUNIFORMLOCATION) GL_FN(UNIFORMMATRIX4FV)
GL_FN(UNIFORM1I) GL_FN(GENVERTEXARRAYS) GL_FN(BINDVERTEXARRAY)
GL_FN(DELETEVERTEXARRAYS) GL_FN(GENBUFFERS) GL_FN(BINDBUFFER)
GL_FN(BUFFERDATA) GL_FN(DELETEBUFFERS) GL_FN(VERTEXATTRIBPOINTER)
GL_FN(ENABLEVERTEXATTRIBARRAY) GL_FN(ACTIVETEXTURE)
GL_FN(GENERATEMIPMAP) GL_FN(UNIFORM1F) GL_FN(UNIFORM3FV) GL_FN(UNIFORM4FV)
GL_FN(GENFRAMEBUFFERS) GL_FN(BINDFRAMEBUFFER) GL_FN(DELETEFRAMEBUFFERS)
GL_FN(FRAMEBUFFERTEXTURE2D) GL_FN(CHECKFRAMEBUFFERSTATUS)
GL_FN(GENRENDERBUFFERS) GL_FN(BINDRENDERBUFFER) GL_FN(DELETERENDERBUFFERS)
GL_FN(RENDERBUFFERSTORAGE) GL_FN(FRAMEBUFFERRENDERBUFFER)
GL_FN(GETSTRINGI)
GL_FN(DRAWELEMENTSINSTANCED) GL_FN(VERTEXATTRIBDIVISOR)
GL_FN(DRAWARRAYSINSTANCED)
// OpenGL 4.0: absent from a 3.3 context, so it loads in the optional tier below
GL_FN(PATCHPARAMETERI)
#undef GL_FN

static bool objk_gl_loaded = false;

// Entry points that were asked for and not found, but that nothing depends on.
//
// The loader used to be all-or-nothing: one unresolved function set
// objk_gl_loaded to false and EVERY GL call in this file then did nothing --
// Shader->New returning 0, Mesh->New returning 0, the whole layer dark. That is
// correct for the GL 3.3 core set, which a 3.3 core context guarantees: if
// glCreateShader is missing, nothing here can work and saying so once is right.
//
// It is badly wrong for anything optional. An extension that some drivers have
// and some do not must not be able to take the renderer down with it, so those
// load into this list instead and callers ask before using them.
static std::string objk_gl_optional_missing;

// Why the last GL call did nothing.
//
// Most functions below can only fail by doing nothing: the entry points are not
// loaded, a handle is null, a uniform name does not exist in the program. None
// of those raise a GL error, so glGetError stays clean and the program renders a
// black window while exiting 0. That is the single most confusing failure this
// binding has, so every silent bail records its reason here and GL->GetLastError
// reports it.
//
// One shared slot rather than a return value per function: it needs no signature
// changes, it works for the failures that have nowhere to return to (Bind, Draw),
// and a black screen is diagnosed by one question rather than six.
static std::string objk_gl_last_error;

// Records why a call bailed. Keeps the FIRST reason until it is read: the first
// one is the cause and the rest are usually its consequences.
static void objk_gl_fail(const std::string& reason) {
  if(objk_gl_last_error.empty()) {
    objk_gl_last_error = reason;
  }
}

// The reason every function below gives when nothing is loaded. Named once so
// the six call sites cannot drift apart.
static const char OBJK_GL_NOT_LOADED[] =
  "GL functions are not loaded or no context is current -- call GL->LoadFunctions() after the context is current";

// Every entry point is resolved and checked up front, so a driver missing one
// is reported once by name instead of crashing on first use.
static std::string objk_gl_load_functions() {
  std::string missing;

#define OBJK_GL_LOAD(lower, NAME)                                                   \
  objk_gl##NAME = (PFNGL##NAME##PROC)SDL_GL_GetProcAddress(lower);             \
  if(!objk_gl##NAME) { missing += missing.empty() ? "" : ", "; missing += lower; }

  OBJK_GL_LOAD("glCreateShader", CREATESHADER)
  OBJK_GL_LOAD("glShaderSource", SHADERSOURCE)
  OBJK_GL_LOAD("glCompileShader", COMPILESHADER)
  OBJK_GL_LOAD("glGetShaderiv", GETSHADERIV)
  OBJK_GL_LOAD("glGetShaderInfoLog", GETSHADERINFOLOG)
  OBJK_GL_LOAD("glDeleteShader", DELETESHADER)
  OBJK_GL_LOAD("glCreateProgram", CREATEPROGRAM)
  OBJK_GL_LOAD("glAttachShader", ATTACHSHADER)
  OBJK_GL_LOAD("glLinkProgram", LINKPROGRAM)
  OBJK_GL_LOAD("glGetProgramiv", GETPROGRAMIV)
  OBJK_GL_LOAD("glGetProgramInfoLog", GETPROGRAMINFOLOG)
  OBJK_GL_LOAD("glUseProgram", USEPROGRAM)
  OBJK_GL_LOAD("glDeleteProgram", DELETEPROGRAM)
  OBJK_GL_LOAD("glGetUniformLocation", GETUNIFORMLOCATION)
  OBJK_GL_LOAD("glUniformMatrix4fv", UNIFORMMATRIX4FV)
  OBJK_GL_LOAD("glUniform1i", UNIFORM1I)
  OBJK_GL_LOAD("glGenVertexArrays", GENVERTEXARRAYS)
  OBJK_GL_LOAD("glBindVertexArray", BINDVERTEXARRAY)
  OBJK_GL_LOAD("glDeleteVertexArrays", DELETEVERTEXARRAYS)
  OBJK_GL_LOAD("glGenBuffers", GENBUFFERS)
  OBJK_GL_LOAD("glBindBuffer", BINDBUFFER)
  OBJK_GL_LOAD("glBufferData", BUFFERDATA)
  OBJK_GL_LOAD("glDeleteBuffers", DELETEBUFFERS)
  OBJK_GL_LOAD("glVertexAttribPointer", VERTEXATTRIBPOINTER)
  OBJK_GL_LOAD("glEnableVertexAttribArray", ENABLEVERTEXATTRIBARRAY)
  OBJK_GL_LOAD("glActiveTexture", ACTIVETEXTURE)
  // GL 3.0. Required, not optional: a 3.3 core context that cannot resolve this
  // is broken in a way worth failing loudly on rather than silently declining
  // mipmaps.
  OBJK_GL_LOAD("glGenerateMipmap", GENERATEMIPMAP)
  // GL 2.0, like every other uniform setter here
  OBJK_GL_LOAD("glUniform1f", UNIFORM1F)
  OBJK_GL_LOAD("glUniform3fv", UNIFORM3FV)
  OBJK_GL_LOAD("glUniform4fv", UNIFORM4FV)

  // Framebuffer objects, all GL 3.0 -- so guaranteed by any 3.3 core context,
  // including macOS's, which is why they are required rather than optional.
  OBJK_GL_LOAD("glGenFramebuffers", GENFRAMEBUFFERS)
  OBJK_GL_LOAD("glBindFramebuffer", BINDFRAMEBUFFER)
  OBJK_GL_LOAD("glDeleteFramebuffers", DELETEFRAMEBUFFERS)
  OBJK_GL_LOAD("glFramebufferTexture2D", FRAMEBUFFERTEXTURE2D)
  OBJK_GL_LOAD("glCheckFramebufferStatus", CHECKFRAMEBUFFERSTATUS)
  OBJK_GL_LOAD("glGenRenderbuffers", GENRENDERBUFFERS)
  OBJK_GL_LOAD("glBindRenderbuffer", BINDRENDERBUFFER)
  OBJK_GL_LOAD("glDeleteRenderbuffers", DELETERENDERBUFFERS)
  OBJK_GL_LOAD("glRenderbufferStorage", RENDERBUFFERSTORAGE)
  OBJK_GL_LOAD("glFramebufferRenderbuffer", FRAMEBUFFERRENDERBUFFER)

  // GL 3.0, and the ONLY way to enumerate extensions in a core profile:
  // glGetString(GL_EXTENSIONS) returns null with GL_INVALID_ENUM there, so the
  // indexed form plus GL_NUM_EXTENSIONS is not a convenience.
  OBJK_GL_LOAD("glGetStringi", GETSTRINGI)

  // Instancing: glDrawElementsInstanced is GL 3.1 and glVertexAttribDivisor is
  // 3.3, so both are guaranteed by the context this bundle requires -- required
  // rather than optional, same reasoning as the framebuffer calls.
  OBJK_GL_LOAD("glDrawElementsInstanced", DRAWELEMENTSINSTANCED)
  OBJK_GL_LOAD("glDrawArraysInstanced", DRAWARRAYSINSTANCED)
  OBJK_GL_LOAD("glVertexAttribDivisor", VERTEXATTRIBDIVISOR)
#undef OBJK_GL_LOAD

  // Anything that lands here is asked for, allowed to be absent, and reported
  // separately. Nothing uses this tier yet -- it exists so that the first
  // optional entry point cannot repeat the all-or-nothing mistake.
  objk_gl_optional_missing.clear();
#define OBJK_GL_LOAD_OPTIONAL(lower, NAME)                                     \
  objk_gl##NAME = (PFNGL##NAME##PROC)SDL_GL_GetProcAddress(lower);             \
  if(!objk_gl##NAME) {                                                         \
    objk_gl_optional_missing += objk_gl_optional_missing.empty() ? "" : ", ";   \
    objk_gl_optional_missing += lower;                                         \
  }
  // GL 4.0 tessellation. A 3.3 context does not have it, and that is not an
  // error: the tessellation Shader->New and GL->SetPatchVertices say so when asked.
  OBJK_GL_LOAD_OPTIONAL("glPatchParameteri", PATCHPARAMETERI)
#undef OBJK_GL_LOAD_OPTIONAL

  objk_gl_loaded = missing.empty();
  return missing;
}

// A mesh is four values (VAO, VBO, EBO, index count), so the native side owns a
// small record and hands back its pointer -- the same convention every SDL
// handle in this file uses.
struct ObjkMesh {
  GLuint vao;
  GLuint vbo;
  // Zero when the mesh has no index buffer, which is what selects glDrawArrays
  // over glDrawElements at draw time.
  GLuint ebo;
  GLsizei index_count;
  // How many VERTICES the buffer holds, as opposed to how many floats. Only
  // consulted on the non-indexed path, but recorded either way.
  GLsizei vertex_count;
  // A second vertex buffer whose attributes advance once per INSTANCE rather
  // than once per vertex. Zero until SetInstances is called; a mesh without one
  // draws normally.
  GLuint instance_vbo;
  // How many attribute slots the instance data occupies, so the divisor can be
  // set on each of them.
  GLint instance_attributes;
};

// A render target is a framebuffer plus the colour texture it draws into and a
// depth renderbuffer, so it travels as one record like ObjkMesh does.
//
// Colour goes to a TEXTURE because the whole point is to sample the result
// afterwards. Depth goes to a RENDERBUFFER because nothing here reads it back --
// a renderbuffer is the cheaper choice when a buffer is written and never
// sampled. A shadow map, when it arrives, will want the opposite.
struct ObjkRenderTarget {
  GLuint framebuffer;
  GLuint texture;
  GLuint depth;
  GLsizei width;
  GLsizei height;
  // Depth-only: 'texture' is the DEPTH texture and there is no colour attachment
  // at all. A shadow map wants exactly the reverse of the usual arrangement --
  // depth sampled, colour never read -- so it gets the texture and the colour
  // buffer is not created.
  bool depth_only;
  // A CUBE depth map: six square faces sharing one texture name, which is what a
  // point light needs. A point light shines in every direction, so one flat map
  // cannot hold its shadows -- the scene has to be rendered six times, once down
  // each axis, and sampled by DIRECTION rather than by a projected coordinate.
  bool cube;
};

// Objeck arrays arrive as a holder object whose field 0 is the array; the
// elements start ARRAY_HEADER_OFFSET words in. Returns nullptr when absent.
static size_t* objk_array_from_holder(size_t* holder, size_t& count) {
  count = 0;
  if(!holder || !holder[0]) {
    return nullptr;
  }
  size_t* array = (size_t*)holder[0];
  count = array[0];
  return array + ARRAY_HEADER_OFFSET;
}

// Uniform locations, cached per program.
//
// glGetUniformLocation is a driver call that takes a STRING, and every uniform
// set was making one -- plus a UnicodeToBytes conversion of the Objeck string --
// on every single call, in the per-frame path. Scene->Draw sets one matrix per
// box per frame, so a scene of two hundred boxes was two hundred string lookups
// a frame for a value that cannot change: a program's uniform locations are
// fixed once it is linked.
//
// The name still crosses the boundary as a string, because that is the readable
// API and the conversion is not the expensive half. What this removes is the
// driver call.
static std::map<GLuint, std::map<std::string, GLint> > objk_gl_uniforms;

// -1 when the program has no such uniform, exactly as glGetUniformLocation
// reports it -- including that a name GLSL optimised out as unused is
// indistinguishable from a misspelling.
static GLint objk_gl_uniform_location(GLuint program, const std::string& name) {
  std::map<std::string, GLint>& cache = objk_gl_uniforms[program];
  std::map<std::string, GLint>::const_iterator found = cache.find(name);
  if(found != cache.end()) {
    return found->second;
  }

  const GLint location = objk_glGETUNIFORMLOCATION(program, name.c_str());
  cache[name] = location;
  return location;
}

// Compiles one stage and returns 0 plus a log on failure.
static GLuint objk_gl_compile_stage(GLenum type, const std::string& source, std::string& log) {
  const GLuint shader = objk_glCREATESHADER(type);
  if(!shader) {
    log = "glCreateShader returned 0";
    return 0;
  }

  const char* text = source.c_str();
  objk_glSHADERSOURCE(shader, 1, &text, nullptr);
  objk_glCOMPILESHADER(shader);

  GLint ok = GL_FALSE;
  objk_glGETSHADERIV(shader, GL_COMPILE_STATUS, &ok);
  if(ok != GL_TRUE) {
    GLint length = 0;
    objk_glGETSHADERIV(shader, GL_INFO_LOG_LENGTH, &length);
    if(length > 0) {
      std::string buffer((size_t)length, '\0');
      objk_glGETSHADERINFOLOG(shader, length, nullptr, &buffer[0]);
      log = std::move(buffer);
    }
    else {
      log = "shader compilation failed with no log";
    }
    objk_glDELETESHADER(shader);
    return 0;
  }

  return shader;
}

// One stage of a program: its GL type, the name a failure is reported under, and
// its source.
struct ObjkStage {
  GLenum type;
  const char* label;
  std::string source;
};

#ifndef GL_MAX_PATCH_VERTICES
#define GL_MAX_PATCH_VERTICES 0x8E7D
#endif

// The context's GL_VERSION text, for the messages that say what a context lacks.
static std::string objk_gl_version_string() {
  const GLubyte* text = glGetString(GL_VERSION);
  return text ? std::string((const char*)text) : std::string("unknown");
}

// Whether THIS CONTEXT has OpenGL 4.0 tessellation. Not the same question as
// whether glPatchParameteri resolved: Mesa, and some Windows drivers, return a
// non-null address for an entry point the current context does not support, so a
// 3.3 context would pass a pointer check and then fail inside the driver. The
// context's own version is what decides.
static bool objk_gl_has_tessellation() {
  if(!objk_glPATCHPARAMETERI) {
    return false;
  }

  // Read from the version text, which raises no GL error. Asking for
  // GL_MAJOR_VERSION needs a glGetError() after it on an old context, and that
  // would take the program's own pending error.
  return atoi(objk_gl_version_string().c_str()) >= 4;
}

// Compiles each stage in order, links them, and returns the program, or 0 with the
// reason in 'log'. The program and shader_create paths both end here, so the
// cleanup after a failed stage or a failed link is written once.
static GLuint objk_gl_build_program(const ObjkStage* stages, size_t count, std::string& log) {
  GLuint compiled[4] = { 0, 0, 0, 0 };
  for(size_t i = 0; i < count; ++i) {
    std::string stage_log;
    compiled[i] = objk_gl_compile_stage(stages[i].type, stages[i].source, stage_log);
    if(!compiled[i]) {
      for(size_t j = 0; j < i; ++j) {
        objk_glDELETESHADER(compiled[j]);
      }
      log = std::string(stages[i].label) + ": " + stage_log;
      return 0;
    }
  }

  const GLuint program = objk_glCREATEPROGRAM();
  for(size_t i = 0; i < count; ++i) {
    objk_glATTACHSHADER(program, compiled[i]);
  }
  objk_glLINKPROGRAM(program);

  // the stages are linked into the program now; the objects themselves are no
  // longer needed whether or not the link succeeded
  for(size_t i = 0; i < count; ++i) {
    objk_glDELETESHADER(compiled[i]);
  }

  GLint linked = GL_FALSE;
  objk_glGETPROGRAMIV(program, GL_LINK_STATUS, &linked);
  if(linked != GL_TRUE) {
    GLint length = 0;
    objk_glGETPROGRAMIV(program, GL_INFO_LOG_LENGTH, &length);
    std::string buffer;
    if(length > 0) {
      buffer.assign((size_t)length, '\0');
      objk_glGETPROGRAMINFOLOG(program, length, nullptr, &buffer[0]);
    }
    else {
      buffer = "program link failed with no log";
    }
    objk_glDELETEPROGRAM(program);
    log = "link: " + buffer;
    return 0;
  }

  log.clear();
  return program;
}

extern "C" {
  //
  // Resolves the GL 2.0+ entry points. Call once after the context is current.
  // Returns "" on success, or a comma-separated list of the functions that could
  // not be resolved -- which is what a too-old context looks like.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_load_functions(VMContext& context) {
    const std::string missing = objk_gl_load_functions();
    APITools_SetStringValue(context, 0, BytesToUnicode(missing));
  }

  //
  // Reports and clears the reason the last GL call silently did nothing. See the
  // objk_gl_last_error comment: these are the failures that raise no GL error, so
  // glGetError cannot find them and only this can.
  //
  // Reading CLEARS it, so a caller can check a sequence of calls and know the
  // report belongs to the one it just made rather than to something earlier.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_last_error(VMContext& context) {
    APITools_SetStringValue(context, 0, BytesToUnicode(objk_gl_last_error));
    objk_gl_last_error.clear();
  }

  //
  // Compiles a vertex + fragment shader and links them into a program: five GL
  // calls per stage plus the link, collapsed into ONE native call, because the
  // VM resolves the symbol by string on every call.
  //
  // slot 0 = program id (0 on failure), 1 = vertex source, 2 = fragment source,
  // slot 3 receives the compile/link log.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_program_create(VMContext& context) {
    if(!objk_gl_loaded || !objk_gl_current()) {
      objk_gl_fail(std::string("Shader->New: ") + OBJK_GL_NOT_LOADED);
      APITools_SetIntValue(context, 0, 0);
      APITools_SetStringValue(context, 3, BytesToUnicode(OBJK_GL_NOT_LOADED));
      return;
    }

    const ObjkStage stages[] = {
      { GL_VERTEX_SHADER, "vertex shader", UnicodeToBytes(APITools_GetText(context, 1)) },
      { GL_FRAGMENT_SHADER, "fragment shader", UnicodeToBytes(APITools_GetText(context, 2)) }
    };
    APITOOLS_ARGS_OK;

    std::string log;
    const GLuint program = objk_gl_build_program(stages, 2, log);
    APITools_SetIntValue(context, 0, program);
    APITools_SetStringValue(context, 3, BytesToUnicode(log));
  }

  //
  // The same, with the two OpenGL 4.0 tessellation stages between the vertex
  // and the fragment shader.
  //
  // slot 0 = program id (0 on failure), 1 = vertex, 2 = tessellation control,
  // 3 = tessellation evaluation, 4 = fragment, slot 5 receives the log.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_program_create_tess(VMContext& context) {
    if(!objk_gl_loaded || !objk_gl_current()) {
      objk_gl_fail(std::string("Shader->New (tessellation): ") + OBJK_GL_NOT_LOADED);
      APITools_SetIntValue(context, 0, 0);
      APITools_SetStringValue(context, 5, BytesToUnicode(OBJK_GL_NOT_LOADED));
      return;
    }

    // A 3.3 context has no glPatchParameteri and no tessellation stages. Say so
    // here, rather than letting glCreateShader fail with a bare GL error.
    if(!objk_gl_has_tessellation()) {
      const std::string reason = "tessellation needs OpenGL 4.0 or better; this context is " + objk_gl_version_string();
      objk_gl_fail("Shader->New (tessellation): " + reason);
      APITools_SetIntValue(context, 0, 0);
      APITools_SetStringValue(context, 5, BytesToUnicode(reason));
      return;
    }

    const ObjkStage stages[] = {
      { GL_VERTEX_SHADER, "vertex shader", UnicodeToBytes(APITools_GetText(context, 1)) },
      { GL_TESS_CONTROL_SHADER, "tessellation control shader", UnicodeToBytes(APITools_GetText(context, 2)) },
      { GL_TESS_EVALUATION_SHADER, "tessellation evaluation shader", UnicodeToBytes(APITools_GetText(context, 3)) },
      { GL_FRAGMENT_SHADER, "fragment shader", UnicodeToBytes(APITools_GetText(context, 4)) }
    };
    APITOOLS_ARGS_OK;

    std::string log;
    const GLuint program = objk_gl_build_program(stages, 4, log);
    APITools_SetIntValue(context, 0, program);
    APITools_SetStringValue(context, 5, BytesToUnicode(log));
  }

  //
  // How many vertices make one patch for a GL_PATCHES draw (OpenGL 4.0). Slot 0
  // is the count; slot 1 receives 1 when it was set and 0 when this context has
  // no tessellation.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_patch_vertices(VMContext& context) {
    // the count as the program passed it: narrowed first, 2^32 + 3 would read as 3
    const int64_t count = (int64_t)APITools_GetIntValue(context, 0);
    APITOOLS_ARGS_OK;
    if(!objk_gl_loaded || !objk_gl_current() || count < 1 || !objk_gl_has_tessellation()) {
      objk_gl_fail(!objk_gl_loaded || !objk_gl_current() ? std::string("GL->SetPatchVertices: ") + OBJK_GL_NOT_LOADED :
        count < 1 ? std::string("GL->SetPatchVertices: a patch needs at least one vertex") :
        "GL->SetPatchVertices: tessellation needs OpenGL 4.0 or better; this context is " + objk_gl_version_string());
      APITools_SetIntValue(context, 1, 0);
      return;
    }

    // GL refuses a count past its limit and keeps the old one
    GLint limit = 0;
    glGetIntegerv(GL_MAX_PATCH_VERTICES, &limit);
    if(count > limit) {
      objk_gl_fail("GL->SetPatchVertices: a patch holds at most " + std::to_string(limit) + " vertices here");
      APITools_SetIntValue(context, 1, 0);
      return;
    }

    objk_glPATCHPARAMETERI(GL_PATCH_VERTICES, (GLint)count);
    APITools_SetIntValue(context, 1, 1);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_program_use(VMContext& context) {
    if(objk_gl_loaded && objk_gl_current()) {
      objk_glUSEPROGRAM((GLuint)APITools_GetIntValue(context, 0));
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_program_delete(VMContext& context) {
    if(objk_gl_loaded && objk_gl_current()) {
      const GLuint program = (GLuint)APITools_GetIntValue(context, 0);
      if(program) {
        objk_glDELETEPROGRAM(program);
        // Drop the cached locations with it. GL reuses names, so a later program
        // handed this same id would otherwise inherit locations belonging to a
        // program that no longer exists -- uniforms silently written to the wrong
        // slot, which is about the worst failure mode available here.
        objk_gl_uniforms.erase(program);
      }
    }
  }

  //
  // Uploads a 4x4 matrix. Objeck Float is a 64-bit double and GL wants 32-bit
  // floats, so the 16 elements are narrowed here -- the conversion every buffer
  // upload in this file has to do.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_uniform_matrix4(VMContext& context) {
    if(!objk_gl_loaded || !objk_gl_current()) {
      objk_gl_fail(std::string("Shader->SetMatrix4: ") + OBJK_GL_NOT_LOADED);
      return;
    }

    const GLuint program = (GLuint)APITools_GetIntValue(context, 0);
    const std::string name = UnicodeToBytes(APITools_GetText(context, 1));

    size_t count = 0;
    size_t* values = objk_array_from_holder(APITools_GetArrayRef(context, 2, APITOOLS_FLOAT_ARRAY), count);
    APITOOLS_ARGS_OK;
    if(!values || count < 16) {
      objk_gl_fail("Shader->SetMatrix4(\"" + name + "\"): a mat4 needs 16 floats, got " +
                   std::to_string(count));
      return;
    }

    const double* source = (double*)values;
    GLfloat matrix[16];
    for(int i = 0; i < 16; ++i) {
      matrix[i] = (GLfloat)source[i];
    }

    // glUniform* writes to whatever program is CURRENT, not to the one whose
    // location was just looked up. Nothing used to make this program current, so
    // a second shader in the same program silently received the first one's
    // uniforms -- the demos got away with it only because none of them ever
    // called Use twice. Binding here makes each setter correct on its own.
    objk_glUSEPROGRAM(program);

    const GLint location = objk_gl_uniform_location(program, name);
    if(location >= 0) {
      objk_glUNIFORMMATRIX4FV(location, 1, GL_FALSE, matrix);
    }
    else {
      // A name the linked program has no location for. GL raises no error for
      // this, so without the report it is a black screen from correct-looking
      // code. Note GLSL strips uniforms it can prove are unused, so a spelling
      // mistake and a genuinely-unused uniform look identical from here.
      objk_gl_fail("Shader->SetMatrix4: no uniform named \"" + name +
                   "\" in this program (misspelled, or optimised out as unused)");
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_uniform_int(VMContext& context) {
    if(!objk_gl_loaded || !objk_gl_current()) {
      objk_gl_fail(std::string("Shader->SetInt: ") + OBJK_GL_NOT_LOADED);
      return;
    }

    const GLuint program = (GLuint)APITools_GetIntValue(context, 0);
    const std::string name = UnicodeToBytes(APITools_GetText(context, 1));
    const GLint value = (GLint)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;

    objk_glUSEPROGRAM(program);

    const GLint location = objk_gl_uniform_location(program, name);
    if(location >= 0) {
      objk_glUNIFORM1I(location, value);
    }
    else {
      objk_gl_fail("Shader->SetInt: no uniform named \"" + name +
                   "\" in this program (misspelled, or optimised out as unused)");
    }
  }

  //
  // Whether a linked program has a uniform of this name, without recording a
  // failure when it does not.
  //
  // Scene sets a "model" matrix for lit shaders and must not set it for unlit
  // ones -- and since a missing uniform is now REPORTED, blindly setting it
  // would file a diagnostic every frame for every object. So this is the
  // question to ask first. It reads the same cache the setters use, so asking is
  // free after the first time.
  //
  // slot 0 = 1 or 0, 1 = program, 2 = name.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_uniform_exists(VMContext& context) {
    APITools_SetIntValue(context, 0, 0);
    if(!objk_gl_loaded || !objk_gl_current()) {
      return;
    }

    const GLuint program = (GLuint)APITools_GetIntValue(context, 1);
    const std::string name = UnicodeToBytes(APITools_GetText(context, 2));
    APITOOLS_ARGS_OK;

    APITools_SetIntValue(context, 0, objk_gl_uniform_location(program, name) >= 0 ? 1 : 0);
  }

  //
  // A single float uniform. slot 0 = program, 1 = name, 2 = value.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_uniform_float(VMContext& context) {
    if(!objk_gl_loaded || !objk_gl_current()) {
      objk_gl_fail(std::string("Shader->SetFloat: ") + OBJK_GL_NOT_LOADED);
      return;
    }

    const GLuint program = (GLuint)APITools_GetIntValue(context, 0);
    const std::string name = UnicodeToBytes(APITools_GetText(context, 1));
    const GLfloat value = (GLfloat)APITools_GetFloatValue(context, 2);
    APITOOLS_ARGS_OK;

    objk_glUSEPROGRAM(program);

    const GLint location = objk_gl_uniform_location(program, name);
    if(location >= 0) {
      objk_glUNIFORM1F(location, value);
    }
    else {
      objk_gl_fail("Shader->SetFloat: no uniform named \"" + name +
                   "\" in this program (misspelled, or optimised out as unused)");
    }
  }

  //
  // A vec4 uniform. Used to pack a light's kind and cone into one value rather
  // than spending three more uniform arrays on them.
  //
  // slot 0 = program, 1 = name, 2..5 = x, y, z, w.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_uniform_vec4(VMContext& context) {
    if(!objk_gl_loaded || !objk_gl_current()) {
      objk_gl_fail(std::string("Shader->SetVec4: ") + OBJK_GL_NOT_LOADED);
      return;
    }

    const GLuint program = (GLuint)APITools_GetIntValue(context, 0);
    const std::string name = UnicodeToBytes(APITools_GetText(context, 1));

    GLfloat value[4];
    value[0] = (GLfloat)APITools_GetFloatValue(context, 2);
    value[1] = (GLfloat)APITools_GetFloatValue(context, 3);
    value[2] = (GLfloat)APITools_GetFloatValue(context, 4);
    value[3] = (GLfloat)APITools_GetFloatValue(context, 5);
    APITOOLS_ARGS_OK;

    objk_glUSEPROGRAM(program);

    const GLint location = objk_gl_uniform_location(program, name);
    if(location >= 0) {
      objk_glUNIFORM4FV(location, 1, value);
    }
    else {
      objk_gl_fail("Shader->SetVec4: no uniform named \"" + name +
                   "\" in this program (misspelled, or optimised out as unused)");
    }
  }

  //
  // A vec3 uniform: light directions, colours, positions. Three separate floats
  // rather than an array, because at this size boxing three doubles beats boxing
  // an array holder, and every caller has three named quantities anyway.
  //
  // slot 0 = program, 1 = name, 2..4 = x, y, z.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_uniform_vec3(VMContext& context) {
    if(!objk_gl_loaded || !objk_gl_current()) {
      objk_gl_fail(std::string("Shader->SetVec3: ") + OBJK_GL_NOT_LOADED);
      return;
    }

    const GLuint program = (GLuint)APITools_GetIntValue(context, 0);
    const std::string name = UnicodeToBytes(APITools_GetText(context, 1));

    GLfloat value[3];
    value[0] = (GLfloat)APITools_GetFloatValue(context, 2);
    value[1] = (GLfloat)APITools_GetFloatValue(context, 3);
    value[2] = (GLfloat)APITools_GetFloatValue(context, 4);
    APITOOLS_ARGS_OK;

    objk_glUSEPROGRAM(program);

    const GLint location = objk_gl_uniform_location(program, name);
    if(location >= 0) {
      objk_glUNIFORM3FV(location, 1, value);
    }
    else {
      objk_gl_fail("Shader->SetVec3: no uniform named \"" + name +
                   "\" in this program (misspelled, or optimised out as unused)");
    }
  }

  // the last user of a closed handle is done with it
  static void objk_gl_free_mesh(size_t native) {
    ObjkMesh* mesh = (ObjkMesh*)native;
    if(mesh) {
      if(objk_gl_loaded && objk_gl_current()) {
        if(mesh->ebo) { objk_glDELETEBUFFERS(1, &mesh->ebo); }
        // Its own guard: nesting this inside the ebo one leaked the instance
        // buffer of any mesh that had no index buffer. Harmless today because
        // every mesh here has an EBO, which is exactly why the misplaced brace
        // survived.
        if(mesh->instance_vbo) {
          objk_glDELETEBUFFERS(1, &mesh->instance_vbo);
        }
        if(mesh->vbo) { objk_glDELETEBUFFERS(1, &mesh->vbo); }
        if(mesh->vao) { objk_glDELETEVERTEXARRAYS(1, &mesh->vao); }
      }
      delete mesh;
    }
  }

  //
  // Uploads geometry once into a VAO/VBO/EBO and returns a handle to draw it
  // many times. This is the shape that keeps the native boundary cheap: the
  // per-frame cost is one draw call, not one call per vertex.
  //
  // slot 0 = mesh handle (0 on failure), 1 = Float[] interleaved vertices,
  // 2 = Int[] indices, 3 = Int[] attribute component counts (e.g. [3,2] for
  // position + texcoord).
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_mesh_create(VMContext& context) {
    APITools_SetIntValue(context, 0, 0);
    if(!objk_gl_loaded || !objk_gl_current()) {
      objk_gl_fail(std::string("Mesh->New: ") + OBJK_GL_NOT_LOADED);
      return;
    }

    size_t vertex_count = 0, index_count = 0, layout_count = 0;
    size_t* vertices = objk_array_from_holder(APITools_GetArrayRef(context, 1, APITOOLS_FLOAT_ARRAY), vertex_count);
    size_t* indices = objk_array_from_holder(APITools_GetArrayRef(context, 2, APITOOLS_INT_ARRAY), index_count);
    size_t* layout = objk_array_from_holder(APITools_GetArrayRef(context, 3, APITOOLS_INT_ARRAY), layout_count);
    APITOOLS_ARGS_OK;

    // Indices are OPTIONAL now. An empty index array means "draw the vertices in
    // the order they are given", which is what a point cloud, a particle buffer,
    // a debug line list and anything generated procedurally actually wants --
    // building 0,1,2,3,... by hand just to satisfy glDrawElements is a buffer's
    // worth of memory and a loop, to express the default.
    if(!vertices || !layout || !vertex_count || !layout_count) {
      objk_gl_fail("Mesh->New: vertices and layout must both be non-empty");
      return;
    }

    // Validation, because none of what follows fails loudly on its own.
    //
    // glVertexAttribPointer takes a component count of 1, 2, 3 or 4 and nothing
    // else. The natural thing to want next is a mat4 per-instance attribute,
    // which is conventionally written as 16 -- that produces GL_INVALID_VALUE,
    // draws nothing, and (before this) still handed back a non-zero handle, so
    // Mesh->IsOk answered true for a mesh that could never render. A mat4 has to
    // be declared as four consecutive slots, and nothing said so.
    GLint max_attributes = 0;
    glGetIntegerv(GL_MAX_VERTEX_ATTRIBS, &max_attributes);
    if(max_attributes > 0 && (GLint)layout_count > max_attributes) {
      objk_gl_fail("Mesh->New: " + std::to_string(layout_count) +
                   " attributes, but this driver allows " + std::to_string(max_attributes));
      return;
    }

    for(size_t i = 0; i < layout_count; ++i) {
      const size_t components = layout[i];
      if(components < 1 || components > 4) {
        objk_gl_fail("Mesh->New: attribute " + std::to_string(i) + " asks for " +
                     std::to_string(components) + " components; GL allows 1 to 4 " +
                     "(a mat4 is four separate slots of 4, not one of 16)");
        return;
      }
    }

    // double -> GLfloat, and Objeck's 64-bit Int -> GLuint
    const double* vertex_source = (double*)vertices;
    std::vector<GLfloat> vertex_data(vertex_count);
    for(size_t i = 0; i < vertex_count; ++i) {
      vertex_data[i] = (GLfloat)vertex_source[i];
    }

    std::vector<GLuint> index_data(index_count);
    for(size_t i = 0; i < index_count; ++i) {
      index_data[i] = (GLuint)indices[i];
    }

    GLsizei stride = 0;
    for(size_t i = 0; i < layout_count; ++i) {
      stride += (GLsizei)layout[i];
    }
    if(stride <= 0) {
      objk_gl_fail("Mesh->New: the layout describes a zero-length vertex");
      return;
    }

    // A vertex array that is not a whole number of vertices means the last one is
    // short, and the driver reads past the end of the buffer for it. Silent, and
    // the kind of silent that reads uninitialised memory.
    if(vertex_count % (size_t)stride != 0) {
      objk_gl_fail("Mesh->New: " + std::to_string(vertex_count) +
                   " floats is not a whole number of " + std::to_string(stride) +
                   "-float vertices");
      return;
    }

    // Drain anything already queued, so the check after creation is about THIS
    // mesh rather than about whatever happened before it.
    while(glGetError() != GL_NO_ERROR) {
    }

    ObjkMesh* mesh = new ObjkMesh();
    mesh->vao = mesh->vbo = mesh->ebo = mesh->instance_vbo = 0;
    mesh->instance_attributes = 0;
    mesh->index_count = (GLsizei)index_count;
    mesh->vertex_count = (GLsizei)(vertex_count / (size_t)stride);

    objk_glGENVERTEXARRAYS(1, &mesh->vao);
    objk_glBINDVERTEXARRAY(mesh->vao);

    objk_glGENBUFFERS(1, &mesh->vbo);
    objk_glBINDBUFFER(GL_ARRAY_BUFFER, mesh->vbo);
    objk_glBUFFERDATA(GL_ARRAY_BUFFER,
                      (GLsizeiptr)(vertex_data.size() * sizeof(GLfloat)),
                      vertex_data.data(), GL_STATIC_DRAW);

    // No element buffer at all when there are no indices. Creating an empty one
    // would also work and would leave ebo non-zero, which is exactly the signal
    // the draw path reads -- so it has to be skipped rather than emptied.
    if(index_count > 0) {
      objk_glGENBUFFERS(1, &mesh->ebo);
      objk_glBINDBUFFER(GL_ELEMENT_ARRAY_BUFFER, mesh->ebo);
      objk_glBUFFERDATA(GL_ELEMENT_ARRAY_BUFFER,
                        (GLsizeiptr)(index_data.size() * sizeof(GLuint)),
                        index_data.data(), GL_STATIC_DRAW);
    }

    size_t offset = 0;
    for(size_t i = 0; i < layout_count; ++i) {
      const GLint components = (GLint)layout[i];
      objk_glVERTEXATTRIBPOINTER((GLuint)i, components, GL_FLOAT, GL_FALSE,
                                 stride * (GLsizei)sizeof(GLfloat),
                                 (const void*)(offset * sizeof(GLfloat)));
      objk_glENABLEVERTEXATTRIBARRAY((GLuint)i);
      offset += (size_t)components;
    }

    // unbind the VAO so later state changes cannot accidentally mutate it
    objk_glBINDVERTEXARRAY(0);

        // Whether GL accepted any of that. Without this the handle comes back
    // non-zero regardless, IsOk answers true, and the first symptom is an object
    // that never appears.
    const GLenum error = glGetError();
    if(error != GL_NO_ERROR) {
      objk_gl_fail("Mesh->New: GL rejected the mesh (error 0x" + std::to_string(error) + ")");
      objk_glDELETEVERTEXARRAYS(1, &mesh->vao);
      objk_glDELETEBUFFERS(1, &mesh->vbo);
      objk_glDELETEBUFFERS(1, &mesh->ebo);
      delete mesh;
      return;
    }

    APITools_SetIntValue(context, 0, APITools_OpenHandle(MESH_KIND, mesh, objk_gl_free_mesh));
  }

  //
  // Uploads per-instance data into a second buffer whose attributes advance once
  // per instance instead of once per vertex.
  //
  // The point of instancing is one draw call for many objects. Without it, a
  // thousand boxes are a thousand draw calls plus a thousand uniform uploads --
  // and since every native call here resolves its symbol by string, that cost
  // lands twice.
  //
  // The layout describes ONE instance and is bound at attribute locations
  // starting from base_location, which must clear the per-vertex attributes: the
  // primitives here use 0, 1 and 2, so 3 is the first free slot. A mat4 has to be
  // declared as FOUR slots of 4 rather than one of 16, which is the same
  // constraint Mesh->New now reports, and the reason the layout is a list.
  //
  // slot 0 = 1 on success, 1 = mesh handle, 2 = Float[] instance data,
  // 3 = Int[] component counts per attribute, 4 = base attribute location.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_mesh_instances(VMContext& context) {
    APITools_SetIntValue(context, 0, 0);
    APITOOLS_ARG(ObjkMesh, mesh, MESH_KIND, 1);
    if(!objk_gl_loaded || !objk_gl_current()) {
      objk_gl_fail(std::string("Mesh->SetInstances: ") + OBJK_GL_NOT_LOADED);
      return;
    }

    if(!mesh || !mesh->vao) {
      objk_gl_fail("Mesh->SetInstances: the mesh is not usable");
      return;
    }

    size_t data_count = 0, layout_count = 0;
    size_t* data = objk_array_from_holder(APITools_GetArrayRef(context, 2, APITOOLS_FLOAT_ARRAY), data_count);
    size_t* layout = objk_array_from_holder(APITools_GetArrayRef(context, 3, APITOOLS_INT_ARRAY), layout_count);
    const GLuint base = (GLuint)APITools_GetIntValue(context, 4);
    APITOOLS_ARGS_OK;

    if(!data || !layout || !data_count || !layout_count) {
      objk_gl_fail("Mesh->SetInstances: the data and layout must both be non-empty");
      return;
    }

    GLsizei stride = 0;
    for(size_t i = 0; i < layout_count; ++i) {
      const size_t components = layout[i];
      if(components < 1 || components > 4) {
        objk_gl_fail("Mesh->SetInstances: attribute " + std::to_string(i) + " asks for " +
                     std::to_string(components) + " components; GL allows 1 to 4 " +
                     "(a mat4 is four separate slots of 4, not one of 16)");
        return;
      }
      stride += (GLsizei)components;
    }

    GLint max_attributes = 0;
    glGetIntegerv(GL_MAX_VERTEX_ATTRIBS, &max_attributes);
    if(max_attributes > 0 && (GLint)(base + layout_count) > max_attributes) {
      objk_gl_fail("Mesh->SetInstances: attributes " + std::to_string(base) + ".." +
                   std::to_string(base + layout_count - 1) + " exceed this driver's limit of " +
                   std::to_string(max_attributes));
      return;
    }

    if(data_count % (size_t)stride != 0) {
      objk_gl_fail("Mesh->SetInstances: " + std::to_string(data_count) +
                   " floats is not a whole number of " + std::to_string(stride) +
                   "-float instances");
      return;
    }

    const double* source = (double*)data;
    std::vector<GLfloat> values(data_count);
    for(size_t i = 0; i < data_count; ++i) {
      values[i] = (GLfloat)source[i];
    }

    while(glGetError() != GL_NO_ERROR) {
    }

    objk_glBINDVERTEXARRAY(mesh->vao);
    if(!mesh->instance_vbo) {
      objk_glGENBUFFERS(1, &mesh->instance_vbo);
    }
    objk_glBINDBUFFER(GL_ARRAY_BUFFER, mesh->instance_vbo);
    objk_glBUFFERDATA(GL_ARRAY_BUFFER, (GLsizeiptr)(values.size() * sizeof(GLfloat)),
                      values.data(), GL_DYNAMIC_DRAW);

    size_t offset = 0;
    for(size_t i = 0; i < layout_count; ++i) {
      const GLuint location = base + (GLuint)i;
      const GLint components = (GLint)layout[i];
      objk_glVERTEXATTRIBPOINTER(location, components, GL_FLOAT, GL_FALSE,
                                 stride * (GLsizei)sizeof(GLfloat),
                                 (const void*)(offset * sizeof(GLfloat)));
      objk_glENABLEVERTEXATTRIBARRAY(location);
      // 1 means "advance once per instance". This single call is the whole
      // difference between an instance attribute and a vertex attribute, and
      // forgetting it gives every instance the first one's data.
      objk_glVERTEXATTRIBDIVISOR(location, 1);
      offset += (size_t)components;
    }
    objk_glBINDVERTEXARRAY(0);

    const GLenum error = glGetError();
    if(error != GL_NO_ERROR) {
      objk_gl_fail("Mesh->SetInstances: GL rejected the instance data (error 0x" +
                   std::to_string(error) + ")");
      return;
    }

    mesh->instance_attributes = (GLint)layout_count;
    APITools_SetIntValue(context, 0, 1);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_mesh_draw(VMContext& context) {
    APITOOLS_ARG(ObjkMesh, mesh, MESH_KIND, 0);
    if(!objk_gl_loaded || !objk_gl_current()) {
      objk_gl_fail(std::string("Mesh->Draw: ") + OBJK_GL_NOT_LOADED);
      return;
    }

    // The topology was hardcoded to GL_TRIANGLES, which made lines, points and
    // strips unreachable -- so a wireframe, a debug ray or a grid needed a
    // separate path that did not exist. Slot 1 carries it.
    //
    // No sentinel here. This used to read `if(mode == 0) mode = GL_TRIANGLES;`
    // to protect a caller that passed nothing -- but GL_POINTS *is* 0x0000, so
    // that quietly turned every point-cloud draw into triangles, and no caller
    // ever needed the protection: Mesh->Draw() and DrawInstanced(count) both
    // forward DrawMode->GL_TRIANGLES explicitly.
    GLenum mode = (GLenum)APITools_GetIntValue(context, 1);

    // Slot 2 is the instance count: 0 or 1 means an ordinary draw.
    const GLsizei instances = (GLsizei)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;

    if(mesh && mesh->vao) {
      objk_glBINDVERTEXARRAY(mesh->vao);

      // No element buffer means the vertices are drawn in order. Note this is
      // decided by the MESH, not by the caller: a mesh built with indices always
      // draws through them and one built without never does, so there is no way
      // to ask for the wrong one.
      if(mesh->ebo == 0) {
        if(instances > 1 && objk_glDRAWARRAYSINSTANCED) {
          objk_glDRAWARRAYSINSTANCED(mode, 0, mesh->vertex_count, instances);
        }
        else {
          glDrawArrays(mode, 0, mesh->vertex_count);
        }
      }
      else if(instances > 1) {
        objk_glDRAWELEMENTSINSTANCED(mode, mesh->index_count, GL_UNSIGNED_INT, nullptr, instances);
      }
      else {
        glDrawElements(mode, mesh->index_count, GL_UNSIGNED_INT, nullptr);
      }

      objk_glBINDVERTEXARRAY(0);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_mesh_delete(VMContext& context) {
    APITools_CloseHandle(context, MESH_KIND, APITools_GetIntValue(context, 0));
  }

  //
  // Builds a GL texture from an SDL_Surface, so image loading stays SDL's job
  // (Image->Load already handles PNG/JPEG) and this adds no decoding
  // dependency. The surface is converted to a known 32-bit RGBA layout first
  // rather than trusting whatever format the file happened to produce.
  //
  // slot 0 = texture handle (0 on failure), 1 = SDL_Surface*, 2 = magnification
  // filter, 3 = wrap mode for both S and T, 4 = non-zero to build mipmaps.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_texture_from_surface(VMContext& context) {
    APITools_SetIntValue(context, 0, 0);
    APITOOLS_ARG(SDL_Surface, source, SURFACE_KIND, 1);
    if(!objk_gl_loaded || !objk_gl_current()) {
      objk_gl_fail(std::string("Texture2D->New: ") + OBJK_GL_NOT_LOADED);
      return;
    }

    if(!source) {
      objk_gl_fail("Texture2D->New: the surface is null");
      return;
    }

    // Filter, wrap and mipmapping arrive from Objeck rather than being fixed
    // here. GL_REPEAT in particular was unreachable, which is what a wall or a
    // floor with a tiled texture actually needs.
    const GLint mag_filter = (GLint)APITools_GetIntValue(context, 2);
    const GLint wrap = (GLint)APITools_GetIntValue(context, 3);
    const bool mipmap = APITools_GetIntValue(context, 4) != 0;

    SDL_Surface* rgba = SDL_ConvertSurfaceFormat(source, SDL_PIXELFORMAT_ABGR8888, 0);
    if(!rgba) {
      return;
    }

    // FLIP THE ROWS. An SDL surface stores row 0 at the TOP of the image, while
    // GL treats t=0 as the BOTTOM of the texture -- upload as-is and every image
    // renders upside down. A symmetric test pattern hides this completely, which
    // is exactly how it survived until someone loaded a real picture.
    //
    // Flipping here rather than asking callers to invert their texture
    // coordinates: an image should look like the file, and a caller mixing
    // hand-written geometry with loaded images should not have to remember which
    // convention each one follows.
    const int row_bytes = rgba->w * 4;
    std::vector<unsigned char> flipped((size_t)row_bytes * (size_t)rgba->h);
    const unsigned char* src = (const unsigned char*)rgba->pixels;
    for(int y = 0; y < rgba->h; ++y) {
      // rgba->pitch may exceed w*4 (row padding), so step by pitch, copy w*4
      const unsigned char* src_row = src + (size_t)y * (size_t)rgba->pitch;
      unsigned char* dest_row = flipped.data() + (size_t)(rgba->h - 1 - y) * (size_t)row_bytes;
      memcpy(dest_row, src_row, (size_t)row_bytes);
    }

    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, rgba->w, rgba->h, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, flipped.data());

    // The MINIFICATION filter is the one that has to change for mipmapping:
    // GL_LINEAR samples the base level only, so a mipmapped texture asked to
    // minify with it would build the chain and then never read it. Magnification
    // has no mip levels to choose between, so it takes the caller's filter as-is.
    GLint min_filter = mag_filter;
    if(mipmap) {
      objk_glGENERATEMIPMAP(GL_TEXTURE_2D);
      min_filter = (mag_filter == GL_NEAREST) ? GL_NEAREST_MIPMAP_NEAREST
                                              : GL_LINEAR_MIPMAP_LINEAR;
    }

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, min_filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, mag_filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);

    // Anisotropic filtering, if it was asked for and the driver has it. Only
    // meaningful alongside mipmaps: it is a better choice of mip SAMPLES for a
    // surface seen at a steep angle, so without a chain to choose from there is
    // nothing for it to do -- which is why a floor is the case that shows it and
    // a HUD quad is not.
    const double anisotropy = APITools_GetFloatValue(context, 5);
    APITOOLS_ARGS_OK;
    if(mipmap && anisotropy > 1.0 &&
       SDL_GL_ExtensionSupported("GL_EXT_texture_filter_anisotropic")) {
      GLfloat largest = 0.0f;
      glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &largest);

      GLfloat want = (GLfloat)anisotropy;
      if(want > largest) {
        want = largest;
      }
      if(want >= 1.0f) {
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, want);
      }
    }

    glBindTexture(GL_TEXTURE_2D, 0);

    SDL_FreeSurface(rgba);
    APITools_SetIntValue(context, 0, texture);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_max_anisotropy(VMContext& context) {
    // 0 means the driver does not offer it. Queried rather than assumed: the
    // cap is 16 on most desktop hardware but the spec does not promise it.
    GLfloat largest = 0.0f;
    if(objk_gl_current() && SDL_GL_ExtensionSupported("GL_EXT_texture_filter_anisotropic")) {
      glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &largest);
    }

    APITools_SetFloatValue(context, 0, (double)largest);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_texture_bind(VMContext& context) {
    if(!objk_gl_loaded || !objk_gl_current()) {
      objk_gl_fail(std::string("Texture2D->Bind: ") + OBJK_GL_NOT_LOADED);
      return;
    }

    const GLuint texture = (GLuint)APITools_GetIntValue(context, 0);
    const GLint unit = (GLint)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    objk_glACTIVETEXTURE(GL_TEXTURE0 + unit);
    glBindTexture(GL_TEXTURE_2D, texture);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_texture_delete(VMContext& context) {
    const GLuint texture = (GLuint)APITools_GetIntValue(context, 0);
    APITOOLS_ARGS_OK;
    if(texture && objk_gl_current()) {
      glDeleteTextures(1, &texture);
    }
  }

  //
  // Every extension this context reports, newline-separated.
  //
  // One call returning the whole list rather than one per index: the coarse-call
  // rule, and there are typically two to three hundred of them.
  //
  // glGetString(GL_EXTENSIONS) is not an option in a core profile -- it returns
  // null and raises GL_INVALID_ENUM -- so this is the indexed form, which is why
  // glGetStringi had to be loaded.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_extensions(VMContext& context) {
    APITools_SetStringValue(context, 0, L"");
    if(!objk_gl_loaded || !objk_gl_current()) {
      objk_gl_fail(std::string("GL->GetExtensions: ") + OBJK_GL_NOT_LOADED);
      return;
    }

    GLint count = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &count);

    std::string all;
    for(GLint i = 0; i < count; ++i) {
      const GLubyte* name = objk_glGETSTRINGI(GL_EXTENSIONS, (GLuint)i);
      if(name) {
        if(!all.empty()) {
          all += "\n";
        }
        all += reinterpret_cast<const char*>(name);
      }
    }

    APITools_SetStringValue(context, 0, BytesToUnicode(all));
  }

  //
  // Optional entry points that could not be resolved. Empty is the normal answer.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_optional_missing(VMContext& context) {
    APITools_SetStringValue(context, 0, BytesToUnicode(objk_gl_optional_missing));
  }

  // the last user of a closed handle is done with it
  static void objk_gl_free_target(size_t native) {
    ObjkRenderTarget* target = (ObjkRenderTarget*)native;
    if(target) {
      if(objk_gl_loaded && objk_gl_current()) {
        objk_glDELETEFRAMEBUFFERS(1, &target->framebuffer);
        if(target->depth) {
          objk_glDELETERENDERBUFFERS(1, &target->depth);
        }
        glDeleteTextures(1, &target->texture);
      }
      delete target;
    }
  }

  //
  // Creates a framebuffer with a colour texture and a depth buffer, and reports
  // whether GL considers it complete.
  //
  // One call for six GL calls, following the same rule as mesh creation. A
  // framebuffer that is INCOMPLETE is worse than one that failed to allocate:
  // drawing into it silently does nothing, so the completeness check is not
  // optional and its result comes back rather than being assumed.
  //
  // slot 0 = handle (0 on failure), 1 = width, 2 = height, 3 = filter,
  // 4 receives a message when it failed, 5 = non-zero for depth-only.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_target_create(VMContext& context) {
    APITools_SetIntValue(context, 0, 0);
    APITools_SetStringValue(context, 4, L"");
    if(!objk_gl_loaded || !objk_gl_current()) {
      objk_gl_fail(std::string("RenderTarget->New: ") + OBJK_GL_NOT_LOADED);
      APITools_SetStringValue(context, 4, BytesToUnicode(OBJK_GL_NOT_LOADED));
      return;
    }

    const GLsizei width = (GLsizei)APITools_GetIntValue(context, 1);
    const GLsizei height = (GLsizei)APITools_GetIntValue(context, 2);
    const GLint filter = (GLint)APITools_GetIntValue(context, 3);
    const bool depth_only = APITools_GetIntValue(context, 5) != 0;
    APITOOLS_ARGS_OK;

    if(width <= 0 || height <= 0) {
      APITools_SetStringValue(context, 4, BytesToUnicode("a render target needs a positive width and height"));
      return;
    }

    // Bigger than the driver allows fails at glTexImage2D with an unhelpful
    // error, so ask first.
    GLint max_size = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_size);
    if(max_size > 0 && (width > max_size || height > max_size)) {
      APITools_SetStringValue(context, 4, BytesToUnicode(
        std::to_string(width) + "x" + std::to_string(height) +
        " exceeds this driver's maximum texture size of " + std::to_string(max_size)));
      return;
    }

    ObjkRenderTarget* target = new ObjkRenderTarget();
    target->framebuffer = 0;
    target->texture = 0;
    target->depth = 0;
    target->width = width;
    target->height = height;
    target->depth_only = depth_only;
    target->cube = false;

    glGenTextures(1, &target->texture);
    glBindTexture(GL_TEXTURE_2D, target->texture);
    if(depth_only) {
      glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, width, height, 0,
                   GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    }
    else {
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    // CLAMP_TO_EDGE, not REPEAT: a post-process sampling slightly outside the
    // target would otherwise wrap and pull in the opposite edge. For a shadow
    // map it matters more -- wrapping would shadow one side of the scene with
    // depths from the other.
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    objk_glGENFRAMEBUFFERS(1, &target->framebuffer);
    objk_glBINDFRAMEBUFFER(GL_FRAMEBUFFER, target->framebuffer);

    if(depth_only) {
      objk_glFRAMEBUFFERTEXTURE2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, target->texture, 0);
      // A framebuffer with no colour attachment is only complete once it is told
      // it has no colour buffer to draw to. Without this it comes back
      // GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT on some drivers and works by
      // luck on others, which is the worst of both.
      glDrawBuffer(GL_NONE);
      glReadBuffer(GL_NONE);
    }
    else {
      objk_glGENRENDERBUFFERS(1, &target->depth);
      objk_glBINDRENDERBUFFER(GL_RENDERBUFFER, target->depth);
      objk_glRENDERBUFFERSTORAGE(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
      objk_glBINDRENDERBUFFER(GL_RENDERBUFFER, 0);

      objk_glFRAMEBUFFERTEXTURE2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target->texture, 0);
      objk_glFRAMEBUFFERRENDERBUFFER(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, target->depth);
    }

    const GLenum status = objk_glCHECKFRAMEBUFFERSTATUS(GL_FRAMEBUFFER);
    objk_glBINDFRAMEBUFFER(GL_FRAMEBUFFER, 0);
    if(depth_only) {
      // Put the default framebuffer's draw buffer back, or every subsequent draw
      // to the window goes nowhere. Binding framebuffer 0 does NOT restore this:
      // glDrawBuffer state belongs to whichever framebuffer was bound when it was
      // set, and for the depth-only path that was ours -- but the default
      // framebuffer's own state is separate and untouched, so this is about
      // leaving nothing surprising behind rather than repairing damage.
      glDrawBuffer(GL_BACK);
      glReadBuffer(GL_BACK);
    }

    if(status != GL_FRAMEBUFFER_COMPLETE) {
      objk_glDELETEFRAMEBUFFERS(1, &target->framebuffer);
      if(target->depth) {
        objk_glDELETERENDERBUFFERS(1, &target->depth);
      }
      glDeleteTextures(1, &target->texture);
      delete target;
      APITools_SetStringValue(context, 4, BytesToUnicode(
        "the framebuffer is incomplete (status 0x" + std::to_string(status) + ")"));
      return;
    }

    APITools_SetIntValue(context, 0, APITools_OpenHandle(TARGET_KIND, target, objk_gl_free_target));
  }

  //
  // Creates a CUBE depth target: six square depth faces under one texture name.
  //
  // No new entry points -- glTexImage2D takes a cube face as its target and
  // glFramebufferTexture2D takes one as its attachment, and both are already
  // here. What it does need is the face enums, and GL_TEXTURE_WRAP_R, since a
  // cube map is addressed in three dimensions.
  //
  // slot 0 = handle (0 on failure), 1 = face size, 2 receives a message on
  // failure.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_target_create_cube(VMContext& context) {
    APITools_SetIntValue(context, 0, 0);
    APITools_SetStringValue(context, 2, L"");
    if(!objk_gl_loaded || !objk_gl_current()) {
      objk_gl_fail(std::string("PointShadow: ") + OBJK_GL_NOT_LOADED);
      APITools_SetStringValue(context, 2, BytesToUnicode(OBJK_GL_NOT_LOADED));
      return;
    }

    const GLsizei size = (GLsizei)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    if(size <= 0) {
      APITools_SetStringValue(context, 2, BytesToUnicode("a cube shadow map needs a positive size"));
      return;
    }

    GLint max_cube = 0;
    glGetIntegerv(GL_MAX_CUBE_MAP_TEXTURE_SIZE, &max_cube);
    if(max_cube > 0 && size > max_cube) {
      APITools_SetStringValue(context, 2, BytesToUnicode(
        std::to_string(size) + " exceeds this driver's maximum cube map size of " +
        std::to_string(max_cube)));
      return;
    }

    while(glGetError() != GL_NO_ERROR) {
    }

    ObjkRenderTarget* target = new ObjkRenderTarget();
    target->framebuffer = 0;
    target->texture = 0;
    target->depth = 0;
    target->width = size;
    target->height = size;
    target->depth_only = true;
    target->cube = true;

    glGenTextures(1, &target->texture);
    glBindTexture(GL_TEXTURE_CUBE_MAP, target->texture);
    for(int face = 0; face < 6; ++face) {
      glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, 0, GL_DEPTH_COMPONENT24,
                   size, size, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    }
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    // All three axes clamp. R as well as S and T, because a cube map is sampled
    // with a direction and a lookup can land fractionally past a face edge --
    // wrapping there samples the wrong face and puts a seam of wrong shadow along
    // every cube edge.
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);

    objk_glGENFRAMEBUFFERS(1, &target->framebuffer);
    objk_glBINDFRAMEBUFFER(GL_FRAMEBUFFER, target->framebuffer);
    // Attach face 0 just to check completeness; each pass reattaches its own.
    objk_glFRAMEBUFFERTEXTURE2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                                GL_TEXTURE_CUBE_MAP_POSITIVE_X, target->texture, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);

    const GLenum status = objk_glCHECKFRAMEBUFFERSTATUS(GL_FRAMEBUFFER);
    objk_glBINDFRAMEBUFFER(GL_FRAMEBUFFER, 0);
    glDrawBuffer(GL_BACK);
    glReadBuffer(GL_BACK);

    if(status != GL_FRAMEBUFFER_COMPLETE) {
      objk_glDELETEFRAMEBUFFERS(1, &target->framebuffer);
      glDeleteTextures(1, &target->texture);
      delete target;
      APITools_SetStringValue(context, 2, BytesToUnicode(
        "the cube framebuffer is incomplete (status 0x" + std::to_string(status) + ")"));
      return;
    }

    const GLenum error = glGetError();
    if(error != GL_NO_ERROR) {
      objk_glDELETEFRAMEBUFFERS(1, &target->framebuffer);
      glDeleteTextures(1, &target->texture);
      delete target;
      APITools_SetStringValue(context, 2, BytesToUnicode(
        "GL rejected the cube shadow map (error 0x" + std::to_string(error) + ")"));
      return;
    }

    APITools_SetIntValue(context, 0, APITools_OpenHandle(TARGET_KIND, target, objk_gl_free_target));
  }

  //
  // Points drawing at ONE face of a cube target. slot 0 = handle, 1 = face 0..5
  // in GL's order: +X, -X, +Y, -Y, +Z, -Z.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_target_bind_face(VMContext& context) {
    APITOOLS_ARG(ObjkRenderTarget, target, TARGET_KIND, 0);
    if(!objk_gl_loaded || !objk_gl_current()) {
      objk_gl_fail(std::string("PointShadow->BeginFace: ") + OBJK_GL_NOT_LOADED);
      return;
    }

    const int face = (int)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    if(!target || !target->cube || face < 0 || face > 5) {
      objk_gl_fail("PointShadow->BeginFace: not a cube target, or the face is out of range");
      return;
    }

    objk_glBINDFRAMEBUFFER(GL_FRAMEBUFFER, target->framebuffer);
    objk_glFRAMEBUFFERTEXTURE2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                                GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, target->texture, 0);
    glViewport(0, 0, target->width, target->height);
  }

  //
  // Binds a cube target's texture for sampling. Separate from the 2D bind because
  // the target enum differs and binding a cube map as GL_TEXTURE_2D leaves the
  // sampler reading nothing.
  //
  // slot 0 = handle, 1 = texture unit.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_target_bind_cube(VMContext& context) {
    APITOOLS_ARG(ObjkRenderTarget, target, TARGET_KIND, 0);
    if(!objk_gl_loaded || !objk_gl_current()) {
      return;
    }

    const GLint unit = (GLint)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    if(!target || !target->cube) {
      objk_gl_fail("PointShadow: not a cube target");
      return;
    }

    objk_glACTIVETEXTURE(GL_TEXTURE0 + unit);
    glBindTexture(GL_TEXTURE_CUBE_MAP, target->texture);
  }

  //
  // Directs drawing at a target, or at the window when the handle is 0.
  //
  // The viewport goes with it. Forgetting that is the classic render-to-texture
  // bug: a 512x512 target still rendering through the window's 1280x720 viewport
  // draws a quarter of the scene into a corner, with no error anywhere.
  //
  // slot 0 = target handle, or 0 for the window; 1, 2 = the window's width and
  // height, used only when unbinding.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_target_bind(VMContext& context) {
    APITOOLS_ARG(ObjkRenderTarget, target, TARGET_KIND, 0);
    if(!objk_gl_loaded || !objk_gl_current()) {
      objk_gl_fail(std::string("RenderTarget->Bind: ") + OBJK_GL_NOT_LOADED);
      return;
    }

    if(target) {
      objk_glBINDFRAMEBUFFER(GL_FRAMEBUFFER, target->framebuffer);
      glViewport(0, 0, target->width, target->height);
    }
    else {
      objk_glBINDFRAMEBUFFER(GL_FRAMEBUFFER, 0);
      glViewport(0, 0, (GLsizei)APITools_GetIntValue(context, 1), (GLsizei)APITools_GetIntValue(context, 2));
    }
  }

  //
  // The colour texture, so it can be bound and sampled like any other.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_target_texture(VMContext& context) {
    APITOOLS_ARG(ObjkRenderTarget, target, TARGET_KIND, 1);
    APITools_SetIntValue(context, 0, target ? target->texture : 0);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_target_delete(VMContext& context) {
    APITools_CloseHandle(context, TARGET_KIND, APITools_GetIntValue(context, 0));
  }

  //
  // glEnable/glDisable are GL 1.1, so they need no loaded pointer.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_enable(VMContext& context) {
    const GLenum capability = (GLenum)APITools_GetIntValue(context, 0);
    APITOOLS_ARGS_OK;
    if(objk_gl_current()) {
      glEnable(capability);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_polygon_offset(VMContext& context) {
    const GLfloat factor = (GLfloat)APITools_GetFloatValue(context, 0);
    const GLfloat units = (GLfloat)APITools_GetFloatValue(context, 1);
    APITOOLS_ARGS_OK;
    if(objk_gl_current()) {
      glPolygonOffset(factor, units);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_point_size(VMContext& context) {
    const GLfloat size = (GLfloat)APITools_GetFloatValue(context, 0);
    APITOOLS_ARGS_OK;
    if(objk_gl_current()) {
      glPointSize(size);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_line_width(VMContext& context) {
    const GLfloat width = (GLfloat)APITools_GetFloatValue(context, 0);
    APITOOLS_ARGS_OK;
    if(!objk_gl_current()) {
      return;
    }
    glLineWidth(width);

    // A CORE profile is allowed to reject anything but 1.0 outright with
    // GL_INVALID_VALUE, and Mesa does exactly that while desktop NVIDIA quietly
    // accepts 3.0 -- so this is a portability trap that only shows up on the
    // other renderer.
    //
    // The error is consumed here rather than left standing. GL errors persist
    // until something reads them, so one wide-line request at startup would
    // otherwise be reported by the NEXT unrelated GetError call, anywhere in the
    // program. Reported through the bundle's own channel, which is where every
    // other silent GL failure here goes.
    const GLenum error = glGetError();
    if(error == GL_INVALID_VALUE) {
      objk_gl_fail("GL->SetLineWidth: this context accepts only 1.0 (a core "
                   "profile may refuse wider lines); asked for " +
                   std::to_string((double)width));
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_stencil_func(VMContext& context) {
    const GLenum function = (GLenum)APITools_GetIntValue(context, 0);
    const GLint reference = (GLint)APITools_GetIntValue(context, 1);
    const GLuint mask = (GLuint)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;
    if(objk_gl_current()) {
      glStencilFunc(function, reference, mask);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_stencil_op(VMContext& context) {
    const GLenum stencil_fail = (GLenum)APITools_GetIntValue(context, 0);
    const GLenum depth_fail = (GLenum)APITools_GetIntValue(context, 1);
    const GLenum pass = (GLenum)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;
    if(objk_gl_current()) {
      glStencilOp(stencil_fail, depth_fail, pass);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_stencil_mask(VMContext& context) {
    const GLuint mask = (GLuint)APITools_GetIntValue(context, 0);
    APITOOLS_ARGS_OK;
    if(objk_gl_current()) {
      glStencilMask(mask);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_depth_func(VMContext& context) {
    const GLenum function = (GLenum)APITools_GetIntValue(context, 0);
    APITOOLS_ARGS_OK;
    if(objk_gl_current()) {
      glDepthFunc(function);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_scissor(VMContext& context) {
    const GLint x = (GLint)APITools_GetIntValue(context, 0);
    const GLint y = (GLint)APITools_GetIntValue(context, 1);
    const GLsizei width = (GLsizei)APITools_GetIntValue(context, 2);
    const GLsizei height = (GLsizei)APITools_GetIntValue(context, 3);
    APITOOLS_ARGS_OK;
    if(objk_gl_current()) {
      glScissor(x, y, width, height);
    }
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_is_enabled(VMContext& context) {
    // glIsEnabled is GL 1.1 as well, so no loaded pointer.
    const GLenum capability = (GLenum)APITools_GetIntValue(context, 1);
    APITOOLS_ARGS_OK;
    APITools_SetIntValue(context, 0, objk_gl_current() && glIsEnabled(capability) ? 1 : 0);
  }

#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_disable(VMContext& context) {
    const GLenum capability = (GLenum)APITools_GetIntValue(context, 0);
    APITOOLS_ARGS_OK;
    if(objk_gl_current()) {
      glDisable(capability);
    }
  }

  //
  // Reads one pixel out of the current framebuffer as packed 0xAARRGGBB.
  //
  // This is what lets a test assert that something was actually DRAWN rather
  // than merely that the program ran without crashing -- the distinction that
  // matters for a headless CI check. glReadPixels is GL 1.1.
  //
  // Note GL's origin is bottom-left, so y counts up from the bottom.
  //
#ifdef _WIN32
  __declspec(dllexport)
#endif
  void sdl_gl_read_pixel(VMContext& context) {
    const GLint x = (GLint)APITools_GetIntValue(context, 1);
    const GLint y = (GLint)APITools_GetIntValue(context, 2);
    APITOOLS_ARGS_OK;

    GLubyte rgba[4] = {0, 0, 0, 0};
    if(objk_gl_current()) {
      glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    }

    const size_t packed = ((size_t)rgba[3] << 24) | ((size_t)rgba[0] << 16) |
                          ((size_t)rgba[1] << 8) | (size_t)rgba[2];
    APITools_SetIntValue(context, 0, packed);
  }
}
