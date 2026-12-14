// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Visual styles: the functions uxtheme.dll gained in Vista.
//
// XP has uxtheme.dll and visual styles, so unlike most of what winwrap
// supplies there is a system component to build on here: the theme a caller
// holds a handle to is a real one, and its fonts and colours can be asked
// for. What XP lacks is the later functions for drawing with them.
//
// === Finding the system's ===
//
// Loaded from the system directory and kept, as shell32.cc does for its own
// DLL and for the same reason: a redirect means no import of the function is
// left to bring uxtheme.dll in. A caller of anything here already has it,
// since a theme handle can only come from it, but a lookup that depended on
// that would be relying on the caller for its own correctness.
//
// user32 and gdi32 likewise, for the drawing itself: winwrap links against
// kernel32 and advapi32 alone.

#include "dispatch.h"
#include "winwrap_base.h"

// After the two above, whose <windows.h> it assumes. For the functions XP
// does have, which this file builds on and takes its pointer types from.
#include <uxtheme.h>

namespace {

  // DTTOPTS, as uxtheme.h declares it. A copy, because that declaration is
  // not there to use at the Windows version winwrap compiles for.
  using DrawTextCallback = int(WINAPI*)(HDC, LPWSTR, int, LPRECT, UINT, LPARAM);
  struct TextOptions {
    DWORD dwSize;
    DWORD dwFlags;
    COLORREF crText;
    COLORREF crBorder;
    COLORREF crShadow;
    int iTextShadowType;
    POINT ptShadowOffset;
    int iBorderSize;
    int iFontPropId;
    int iColorPropId;
    int iStateId;
    BOOL fApplyOverlay;
    int iGlowSize;
    DrawTextCallback pfnDrawTextCallback;
    LPARAM lParam;
  };

  // The DTT_ flags this file acts on. The rest are listed where they are
  // left out, in ww_DrawThemeTextEx.
  constexpr DWORD kTextColor = 1u << 0; // DTT_TEXTCOLOR
  constexpr DWORD kFontProp  = 1u << 6; // DTT_FONTPROP
  constexpr DWORD kColorProp = 1u << 7; // DTT_COLORPROP
  constexpr DWORD kCalcRect  = 1u << 9; // DTT_CALCRECT

  // The properties a part's text is drawn with when the caller names none.
  constexpr int kThemeFont      = 210;  // TMT_FONT
  constexpr int kThemeTextColor = 3803; // TMT_TEXTCOLOR

  std::atomic<void*> g_uxtheme{nullptr};
  std::atomic<void*> g_user32{nullptr};
  std::atomic<void*> g_gdi32{nullptr};

  HMODULE UxTheme() {
    return ::winwrap::LoadSystemLibrary(g_uxtheme, L"uxtheme.dll");
  }
  HMODULE User32() {
    return ::winwrap::LoadSystemLibrary(g_user32, L"user32.dll");
  }
  HMODULE Gdi32() {
    return ::winwrap::LoadSystemLibrary(g_gdi32, L"gdi32.dll");
  }

  // `name` from `module`, typed from its own declaration and looked up once.
#define WW_THEME_FUNCTION(module, name)                                                        \
  ([]() noexcept -> decltype(& ::name) {                                                       \
    static std::atomic<void*> slot{nullptr};                                                   \
    return reinterpret_cast<decltype(&::name)>(::winwrap::ResolveFrom(slot, module(), #name)); \
  }())

  // uxtheme.dll's own `name`, typed from the shim, or nullptr below Vista.
#define WW_UXTHEME_SYSTEM(name)                                                                    \
  ([]() noexcept -> decltype(&ww_##name) {                                                         \
    static std::atomic<void*> slot{nullptr};                                                       \
    return reinterpret_cast<decltype(&ww_##name)>(::winwrap::ResolveFrom(slot, UxTheme(), #name)); \
  }())

} // namespace

extern "C" {

// Draws text in a theme's font, with options DrawThemeText has no room for.
// uxtheme, Vista.
//
// Two paths below Vista, chosen by what the caller asked for.
//
// With no option that changes the font, the colour or what is returned, this
// is DrawThemeText: the same text, drawn by the theme itself, shadows and
// all. That is the closest thing to the real function XP can do, and it is
// what a caller gets for an options structure it left empty.
//
// DrawThemeText takes its colour from the theme and nothing else, so a
// caller's own colour needs the other path: the theme is asked for the font,
// and for the colour unless the caller gave one, and the text is drawn with
// DrawTextW. Measuring goes the same way, so that what is measured is what
// would be drawn. On this path the theme's shadow for the part, if it has
// one, is not drawn.
//
// Not acted on, on either path: the border, shadow and glow options, which
// draw effects XP's themes have no equivalent call for; DTT_COMPOSITED, which
// is for drawing on glass; DTT_APPLYOVERLAY; and DTT_CALLBACK. The text is
// still drawn. DTT_STATEID is accepted and ignored, as the real function
// documents it to be. See INCOMPLETE_FUNCS.md.
HRESULT WINAPI ww_DrawThemeTextEx(HANDLE hTheme,
                                  HDC hdc,
                                  int iPartId,
                                  int iStateId,
                                  LPCWSTR pszText,
                                  int cchText,
                                  DWORD dwTextFlags,
                                  LPRECT pRect,
                                  const struct _DTTOPTS* pOptions) {
  // Hand straight over where Windows has this itself.
  if (const auto system_fn = WW_UXTHEME_SYSTEM(DrawThemeTextEx)) {
    return system_fn(hTheme, hdc, iPartId, iStateId, pszText, cchText, dwTextFlags, pRect,
                     pOptions);
  }

  if (!hTheme) {
    return E_HANDLE;
  }
  if (!hdc || !pszText || !pRect) {
    return E_INVALIDARG;
  }

  // Only as many flags as the structure is large enough to have.
  const auto* options = reinterpret_cast<const TextOptions*>(pOptions);
  DWORD flags         = 0;
  if (options && options->dwSize >= offsetof(TextOptions, crText)) {
    flags = options->dwFlags;
  }
  const bool has_color = (flags & kTextColor) && options->dwSize >= offsetof(TextOptions, crBorder);
  const bool has_font_prop =
      (flags & kFontProp) && options->dwSize >= offsetof(TextOptions, iColorPropId);
  const bool has_color_prop =
      (flags & kColorProp) && options->dwSize >= offsetof(TextOptions, iStateId);
  const bool measure = (flags & kCalcRect) != 0;

  if (!has_color && !has_font_prop && !has_color_prop && !measure) {
    const auto draw_theme_text = WW_THEME_FUNCTION(UxTheme, DrawThemeText);
    if (!draw_theme_text) {
      return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
    }
    return draw_theme_text(hTheme, hdc, iPartId, iStateId, pszText, cchText, dwTextFlags, 0, pRect);
  }

  const auto get_theme_font  = WW_THEME_FUNCTION(UxTheme, GetThemeFont);
  const auto get_theme_color = WW_THEME_FUNCTION(UxTheme, GetThemeColor);
  const auto draw_text       = WW_THEME_FUNCTION(User32, DrawTextW);
  const auto create_font     = WW_THEME_FUNCTION(Gdi32, CreateFontIndirectW);
  const auto select_object   = WW_THEME_FUNCTION(Gdi32, SelectObject);
  const auto delete_object   = WW_THEME_FUNCTION(Gdi32, DeleteObject);
  const auto set_text_color  = WW_THEME_FUNCTION(Gdi32, SetTextColor);
  const auto set_bk_mode     = WW_THEME_FUNCTION(Gdi32, SetBkMode);
  if (!get_theme_font || !get_theme_color || !draw_text || !create_font || !select_object ||
      !delete_object || !set_text_color || !set_bk_mode) {
    return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
  }

  // The theme's font for the part. Many parts define none, and then the font
  // already selected into the DC is the one, as it is for DrawThemeText.
  HFONT font     = nullptr;
  HGDIOBJ before = nullptr;
  LOGFONTW description;
  if (SUCCEEDED(get_theme_font(hTheme, hdc, iPartId, iStateId,
                               has_font_prop ? options->iFontPropId : kThemeFont, &description))) {
    font = create_font(&description);
    if (font) {
      before = select_object(hdc, font);
    }
  }

  HRESULT result = S_OK;
  RECT rect      = *pRect;
  if (measure) {
    if (draw_text(hdc, pszText, cchText, &rect, dwTextFlags | DT_CALCRECT) == 0 && cchText != 0 &&
        pszText[0] != 0) {
      result = E_FAIL;
    } else {
      *pRect = rect;
    }
  } else {
    // The caller's colour, or the one it named, or the part's own. With none
    // of those the DC's colour stands.
    COLORREF color = 0;
    bool set_color = false;
    if (has_color) {
      color     = options->crText;
      set_color = true;
    } else {
      set_color = SUCCEEDED(
          get_theme_color(hTheme, iPartId, iStateId,
                          has_color_prop ? options->iColorPropId : kThemeTextColor, &color));
    }
    const COLORREF color_before = set_color ? set_text_color(hdc, color) : CLR_INVALID;
    const int mode_before       = set_bk_mode(hdc, TRANSPARENT);

    // Without DT_CALCRECT, which would turn a request to draw into a
    // measurement the caller did not ask for.
    if (draw_text(hdc, pszText, cchText, &rect, dwTextFlags & ~static_cast<DWORD>(DT_CALCRECT)) ==
            0 &&
        cchText != 0 && pszText[0] != 0) {
      result = E_FAIL;
    }

    if (mode_before != 0) {
      set_bk_mode(hdc, mode_before);
    }
    if (set_color && color_before != CLR_INVALID) {
      set_text_color(hdc, color_before);
    }
  }

  if (font) {
    if (before) {
      select_object(hdc, before);
    }
    delete_object(font);
  }
  return result;
}

// === Buffered animations ===
//
// Vista's way of fading a control from one state to another: the caller
// draws the old state and the new one into two buffers, and uxtheme blends
// between them on a timer of its own, repainting the window as it goes. XP
// has no such engine, and none is built here. A control that changes state
// at once is what XP's own controls do.
//
// So the five functions below say, each in the terms its callers already
// handle, that nothing is animating and nothing will. The pattern they are
// written for, in Microsoft's own sample and in every caller found, is:
//
//     if (BufferedPaintRenderAnimation(hwnd, hdc)) return;   // mid-fade
//     ... GetThemeTransitionDuration(..., &params.dwDuration);
//     buffer = BeginBufferedAnimation(hwnd, hdc, ..., &from, &to);
//     if (buffer) { paint into from and to; EndBufferedAnimation(buffer, TRUE); }
//     else        { paint straight to hdc; }
//
// With these answers that takes its last line every time, and the control is
// drawn directly in its new state.

// How long a theme wants a change between two states of a part to take.
// uxtheme, Vista.
//
// XP's themes have no such property, which is the error returned: the one
// uxtheme gives for a property a theme does not define. The duration is set
// to zero as well, which means "no transition", for the callers that read it
// without looking at the result.
HRESULT WINAPI ww_GetThemeTransitionDuration(HANDLE hTheme,
                                             int iPartId,
                                             int iStateIdFrom,
                                             int iStateIdTo,
                                             int iPropId,
                                             DWORD* pdwDuration) {
  // Hand straight over where Windows has this itself.
  if (const auto system_fn = WW_UXTHEME_SYSTEM(GetThemeTransitionDuration)) {
    return system_fn(hTheme, iPartId, iStateIdFrom, iStateIdTo, iPropId, pdwDuration);
  }
  UNREFERENCED_PARAMETER(iPartId);
  UNREFERENCED_PARAMETER(iStateIdFrom);
  UNREFERENCED_PARAMETER(iStateIdTo);
  UNREFERENCED_PARAMETER(iPropId);
  if (!pdwDuration) {
    return E_INVALIDARG;
  }
  *pdwDuration = 0;
  if (!hTheme) {
    return E_HANDLE;
  }
  return HRESULT_FROM_WIN32(ERROR_NOT_FOUND); // E_PROP_ID_UNSUPPORTED
}

// Starts a fade and hands back the two DCs to draw its ends into. uxtheme,
// Vista.
//
// Null, which is this function's failure and the caller's cue to draw
// directly. Both DCs are cleared, so that a caller which tests those and not
// the return value draws into neither.
HANDLE WINAPI ww_BeginBufferedAnimation(HWND hwnd,
                                        HDC hdcTarget,
                                        const RECT* prcTarget,
                                        int dwFormat,
                                        struct _BP_PAINTPARAMS* pPaintParams,
                                        struct _BP_ANIMATIONPARAMS* pAnimationParams,
                                        HDC* phdcFrom,
                                        HDC* phdcTo) {
  // Hand straight over where Windows has this itself.
  if (const auto system_fn = WW_UXTHEME_SYSTEM(BeginBufferedAnimation)) {
    return system_fn(hwnd, hdcTarget, prcTarget, dwFormat, pPaintParams, pAnimationParams, phdcFrom,
                     phdcTo);
  }
  UNREFERENCED_PARAMETER(hwnd);
  UNREFERENCED_PARAMETER(hdcTarget);
  UNREFERENCED_PARAMETER(prcTarget);
  UNREFERENCED_PARAMETER(dwFormat);
  UNREFERENCED_PARAMETER(pPaintParams);
  UNREFERENCED_PARAMETER(pAnimationParams);
  if (phdcFrom) {
    *phdcFrom = nullptr;
  }
  if (phdcTo) {
    *phdcTo = nullptr;
  }
  ::SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
  return nullptr;
}

// Finishes what BeginBufferedAnimation started. uxtheme, Vista.
//
// There is no handle this could be given that BeginBufferedAnimation issued,
// since it issues none.
HRESULT WINAPI ww_EndBufferedAnimation(HANDLE hbpAnimation, BOOL fUpdateTarget) {
  // Hand straight over where Windows has this itself.
  if (const auto system_fn = WW_UXTHEME_SYSTEM(EndBufferedAnimation)) {
    return system_fn(hbpAnimation, fUpdateTarget);
  }
  UNREFERENCED_PARAMETER(hbpAnimation);
  UNREFERENCED_PARAMETER(fUpdateTarget);
  return E_HANDLE;
}

// Paints the next frame of a fade in progress, and says whether there was
// one. uxtheme, Vista.
//
// FALSE: no fade is in progress, so nothing was painted and the caller
// paints. That is the real function's answer for a window with no animation,
// and here it is true of every window.
BOOL WINAPI ww_BufferedPaintRenderAnimation(HWND hwnd, HDC hdcTarget) {
  // Hand straight over where Windows has this itself.
  if (const auto system_fn = WW_UXTHEME_SYSTEM(BufferedPaintRenderAnimation)) {
    return system_fn(hwnd, hdcTarget);
  }
  UNREFERENCED_PARAMETER(hwnd);
  UNREFERENCED_PARAMETER(hdcTarget);
  return FALSE;
}

// Stops every fade in a window, as a control does when it is destroyed or
// its theme changes. uxtheme, Vista.
//
// S_OK, because the state it asks for already holds: nothing in the window
// is animating. Not E_NOTIMPL, which would send a caller down an error path
// on its way out of a window for something that needed no doing.
HRESULT WINAPI ww_BufferedPaintStopAllAnimations(HWND hwnd) {
  // Hand straight over where Windows has this itself.
  if (const auto system_fn = WW_UXTHEME_SYSTEM(BufferedPaintStopAllAnimations)) {
    return system_fn(hwnd);
  }
  UNREFERENCED_PARAMETER(hwnd);
  return S_OK;
}

} // extern "C"
