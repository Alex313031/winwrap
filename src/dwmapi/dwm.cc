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
#include "dwmapi.h"

namespace {

  // "Desktop composition is disabled". winerror.h has it only from the
  // Vista SDK on.
  constexpr HRESULT kCompositionDisabled = static_cast<HRESULT>(0x80263001L);

  HMODULE DwmApi() {
    return ::winwrap::LoadedLibrary(::winwrap::Library::hDwmapi);
  }

  // dwmapi.dll's own `name`, typed from the shim, or nullptr below Vista.
#define WW_DWM_SYSTEM(name)                                                                       \
  ([]() noexcept -> decltype(&ww_##name) {                                                        \
    static std::atomic<void*> slot{nullptr};                                                      \
    return reinterpret_cast<decltype(&ww_##name)>(::winwrap::ResolveFrom(slot, DwmApi(), #name)); \
  }())

  // user32's `name`, resolved at run time as everywhere in winwrap that
  // needs it, and typed by the caller: the declaration in windows.h cannot be
  // named here without importing the function.
#define WW_DWM_USER32(type, name)                                             \
  ([]() noexcept -> type {                                                    \
    static std::atomic<void*> slot{nullptr};                                  \
    return reinterpret_cast<type>(::winwrap::ResolveFrom(                     \
        slot, ::winwrap::LoadedLibrary(::winwrap::Library::hUser32), #name)); \
  }())

  using GetSysColorFn   = DWORD(WINAPI*)(int);
  using GetWindowInfoFn = BOOL(WINAPI*)(HWND, WINDOWINFO*);

  // The window attributes answered below Vista, by the numbers dwmapi.h gives
  // them. The last three are from the Windows 11 SDK and the one before from
  // Windows 8's, so not every header this is built against has the names.
  constexpr DWORD kNcRenderingEnabled  = 1;  // DWMWA_NCRENDERING_ENABLED
  constexpr DWORD kExtendedFrameBounds = 9;  // DWMWA_EXTENDED_FRAME_BOUNDS
  constexpr DWORD kCloaked             = 14; // DWMWA_CLOAKED
  constexpr DWORD kBorderColor         = 34; // DWMWA_BORDER_COLOR
  constexpr DWORD kCaptionColor        = 35; // DWMWA_CAPTION_COLOR
  constexpr DWORD kTextColor           = 36; // DWMWA_TEXT_COLOR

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

  const auto get_color = WW_DWM_USER32(GetSysColorFn, GetSysColor);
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

// Whether the desktop is being composited. dwmapi, Vista.
//
// The one question here XP can answer exactly: it is not, and never is. That
// is a success, with the answer FALSE, as it is on Vista or 7 with
// composition switched off -- the state every caller of this already has a
// path for, since it is what the function exists to tell them about.
HRESULT WINAPI ww_DwmIsCompositionEnabled(BOOL* pfEnabled) {
  // Hand straight over where Windows has this itself.
  if (const auto system_fn = WW_DWM_SYSTEM(DwmIsCompositionEnabled)) {
    return system_fn(pfEnabled);
  }
  if (!pfEnabled) {
    return E_INVALIDARG;
  }
  *pfEnabled = FALSE;
  return S_OK;
}

// Reads one of the compositor's per-window attributes. dwmapi, Vista.
//
// Most of them describe what a compositor is doing to the window, and have
// no answer where there is none. Six do, because the question under them is
// about the window and XP knows it:
//
//   DWMWA_NCRENDERING_ENABLED    FALSE. The compositor is not drawing the
//                                frame; nothing is.
//   DWMWA_EXTENDED_FRAME_BOUNDS  The window rectangle. The two differ only by
//                                the invisible margins a compositor adds.
//   DWMWA_CLOAKED                Zero: not cloaked, a state XP does not have.
//   DWMWA_CAPTION_COLOR          The colour of the title bar,
//   DWMWA_TEXT_COLOR             of the text in it,
//   DWMWA_BORDER_COLOR           and of the sizing border, each as a
//                                COLORREF.
//
// The three colours are the system colours for those parts, the active set
// or the inactive one according to how the window's title bar is drawn at
// the moment of the call. Best effort in the way DwmGetColorizationColor's
// is, and for the same reason: a visual style paints the frame from bitmaps,
// and these are the single colours the style declares for it. With the
// classic theme they are exact.
//
// They are also answers Windows itself does not give. The colour attributes
// are from Windows 11 and documented there for setting; a program reads them
// here because here there is something to read. From Vista on the call goes
// to the system's function and gets whatever that says.
//
// Every other attribute fails with the error for composition being off.
HRESULT WINAPI ww_DwmGetWindowAttribute(HWND hwnd,
                                        DWORD dwAttribute,
                                        PVOID pvAttribute,
                                        DWORD cbAttribute) {
  // Hand straight over where Windows has this itself.
  if (const auto system_fn = WW_DWM_SYSTEM(DwmGetWindowAttribute)) {
    return system_fn(hwnd, dwAttribute, pvAttribute, cbAttribute);
  }
  if (!pvAttribute) {
    return E_INVALIDARG;
  }

  // Which attributes there are, and the size of each, before the window is
  // looked at: one that cannot be answered for any window fails the same way
  // whichever it was asked about.
  DWORD needed = 0;
  switch (dwAttribute) {
    case kNcRenderingEnabled:
      needed = sizeof(BOOL);
      break;
    case kExtendedFrameBounds:
      needed = sizeof(RECT);
      break;
    case kCloaked:
      needed = sizeof(DWORD);
      break;
    case kBorderColor:
    case kCaptionColor:
    case kTextColor:
      needed = sizeof(COLORREF);
      break;
    default:
      return kCompositionDisabled;
  }
  if (cbAttribute < needed) {
    return E_INVALIDARG;
  }

  const auto get_color = WW_DWM_USER32(GetSysColorFn, GetSysColor);
  const auto get_info  = WW_DWM_USER32(GetWindowInfoFn, GetWindowInfo);
  if (!get_color || !get_info) {
    return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
  }

  // One call for the rectangle and for whether the title bar is drawn
  // active, and the check that this is a window at all.
  const DWORD entry_error = ::GetLastError();
  WINDOWINFO info{};
  info.cbSize = sizeof(info);
  if (!hwnd || !get_info(hwnd, &info)) {
    ::SetLastError(entry_error);
    return E_HANDLE;
  }
  const bool active = (info.dwWindowStatus & WS_ACTIVECAPTION) != 0;

  switch (dwAttribute) {
    case kNcRenderingEnabled:
      *static_cast<BOOL*>(pvAttribute) = FALSE;
      break;
    case kExtendedFrameBounds:
      *static_cast<RECT*>(pvAttribute) = info.rcWindow;
      break;
    case kCloaked:
      *static_cast<DWORD*>(pvAttribute) = 0;
      break;
    case kBorderColor:
      *static_cast<COLORREF*>(pvAttribute) =
          get_color(active ? COLOR_ACTIVEBORDER : COLOR_INACTIVEBORDER);
      break;
    case kCaptionColor:
      *static_cast<COLORREF*>(pvAttribute) =
          get_color(active ? COLOR_ACTIVECAPTION : COLOR_INACTIVECAPTION);
      break;
    default: // kTextColor
      *static_cast<COLORREF*>(pvAttribute) =
          get_color(active ? COLOR_CAPTIONTEXT : COLOR_INACTIVECAPTIONTEXT);
      break;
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
