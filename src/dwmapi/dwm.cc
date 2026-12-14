// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// The Desktop Window Manager: dwmapi.dll, which arrived with Vista.
//
// XP has no compositor and no dwmapi.dll at all, so a program that imports
// one function from it does not start there. That is most of what these are
// for: the import is answered here, and the program runs.
//
// What each one then says is that the desktop is not composited, which is
// true, and is a state every caller already meets on Vista and 7 whenever
// composition is switched off there.
//
// === Finding the system's ===
//
// Loaded from the system directory and kept, as shell32.cc does for its own
// DLL and for the same reason: with the import redirected, nothing else
// brings dwmapi.dll into the process. On XP the load fails once and the
// answer is remembered.

#include "dispatch.h"
#include "winwrap_base.h"

namespace {

  // "Desktop composition is disabled". winerror.h has it only from the
  // Vista SDK on.
  constexpr HRESULT kCompositionDisabled = static_cast<HRESULT>(0x80263001L);

  std::atomic<void*> g_dwmapi{nullptr};
  std::atomic<void*> g_user32{nullptr};

  HMODULE DwmApi() {
    return ::winwrap::LoadSystemLibrary(g_dwmapi, L"dwmapi.dll");
  }

  // dwmapi.dll's own `name`, typed from the shim, or nullptr below Vista.
#define WW_DWM_SYSTEM(name)                                                                       \
  ([]() noexcept -> decltype(&ww_##name) {                                                        \
    static std::atomic<void*> slot{nullptr};                                                      \
    return reinterpret_cast<decltype(&ww_##name)>(::winwrap::ResolveFrom(slot, DwmApi(), #name)); \
  }())

} // namespace

extern "C" {

// The colour the compositor tints window frames with, as 0xAARRGGBB, and
// whether it is drawn opaque. dwmapi, Vista.
//
// Programs ask for this to find the user's accent colour: something to draw
// a highlight or a border in that matches the window frames. XP has no
// compositor to ask, but it has an answer to that question, which is the
// colour of the active title bar. That is what is returned, fully opaque.
//
// Best effort, and worth being exact about. It is one colour, where a
// visual style draws its title bar from a bitmap, often as a gradient; the
// system colour is the one the style's author chose to stand for it, and
// with the classic theme it is the title bar's own. It also follows the
// theme and not a setting of its own, since XP has none to follow.
HRESULT WINAPI ww_DwmGetColorizationColor(DWORD* pcrColorization, BOOL* pfOpaqueBlend) {
  // Hand straight over where Windows has this itself.
  if (const auto system_fn = WW_DWM_SYSTEM(DwmGetColorizationColor)) {
    return system_fn(pcrColorization, pfOpaqueBlend);
  }
  if (!pcrColorization) {
    return E_INVALIDARG;
  }

  // user32 resolved at run time, as everywhere in winwrap that needs it.
  using GetSysColorFn  = DWORD(WINAPI*)(int);
  const auto get_color = []() noexcept {
    static std::atomic<void*> slot{nullptr};
    return reinterpret_cast<GetSysColorFn>(::winwrap::ResolveFrom(
        slot, ::winwrap::LoadSystemLibrary(g_user32, L"user32.dll"), "GetSysColor"));
  }();
  if (!get_color) {
    return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
  }

  // A COLORREF is 0x00BBGGRR; this wants red on top, and an alpha above it.
  const DWORD caption = get_color(COLOR_ACTIVECAPTION);
  *pcrColorization    = 0xFF000000u | (static_cast<DWORD>(GetRValue(caption)) << 16) |
                        (static_cast<DWORD>(GetGValue(caption)) << 8) |
                        static_cast<DWORD>(GetBValue(caption));
  if (pfOpaqueBlend) {
    *pfOpaqueBlend = TRUE;
  }
  return S_OK;
}

// Sets one of the compositor's per-window attributes: the rendering policy
// of the frame, whether transitions are shown, the dark title bar of
// Windows 10 and so on. dwmapi, Vista.
//
// Every one of them is an instruction to a compositor, and there is none.
// The error is the one for exactly that, which a caller on Vista or 7 gets
// whenever composition is off. Nothing is validated first: with no
// compositor there is no attribute this could have set.
HRESULT WINAPI ww_DwmSetWindowAttribute(HWND hwnd,
                                        DWORD dwAttribute,
                                        LPCVOID pvAttribute,
                                        DWORD cbAttribute) {
  // Hand straight over where Windows has this itself.
  if (const auto system_fn = WW_DWM_SYSTEM(DwmSetWindowAttribute)) {
    return system_fn(hwnd, dwAttribute, pvAttribute, cbAttribute);
  }
  if (hwnd == nullptr) {
    return E_HANDLE;
  }
  UNREFERENCED_PARAMETER(dwAttribute);
  UNREFERENCED_PARAMETER(pvAttribute);
  UNREFERENCED_PARAMETER(cbAttribute);
  return kCompositionDisabled;
}

} // extern "C"
