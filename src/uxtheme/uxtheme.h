// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef WINWRAP_UXTHEME_UXTHEME_H_
#define WINWRAP_UXTHEME_UXTHEME_H_

#include "../base/framework.h"

// The functions winwrap stands in for from uxtheme.dll, each named
// ww_<Win32Name> with the signature of the function it replaces.
extern "C" {

// --- Visual styles ---------------------------------------------------------
// uxtheme, Vista. XP has visual styles and DrawThemeText, which is what this
// is below Vista, with the caller's font and colour honoured by drawing the
// text directly. See uxtheme.cc, and INCOMPLETE_FUNCS.md for the options it
// leaves out.
//
// HANDLE for the HTHEME it is, and the options by tag: uxtheme.h is not
// included here.
struct _DTTOPTS;
HRESULT WINAPI ww_DrawThemeTextEx(HANDLE hTheme,
                                  HDC hdc,
                                  int iPartId,
                                  int iStateId,
                                  LPCWSTR pszText,
                                  int cchText,
                                  DWORD dwTextFlags,
                                  LPRECT pRect,
                                  const struct _DTTOPTS* pOptions);

// The buffered animation functions, also Vista. XP has nothing that fades a
// control between states, and these say so in the terms their callers handle:
// no animation is running and none starts, so the caller draws directly.
//
// HANDLE for HANIMATIONBUFFER and int for BP_BUFFERFORMAT, and the two
// structures by tag, for the reason given above.
struct _BP_PAINTPARAMS;
struct _BP_ANIMATIONPARAMS;
HRESULT WINAPI ww_GetThemeTransitionDuration(HANDLE hTheme,
                                             int iPartId,
                                             int iStateIdFrom,
                                             int iStateIdTo,
                                             int iPropId,
                                             DWORD* pdwDuration);
HANDLE WINAPI ww_BeginBufferedAnimation(HWND hwnd,
                                        HDC hdcTarget,
                                        const RECT* prcTarget,
                                        int dwFormat,
                                        struct _BP_PAINTPARAMS* pPaintParams,
                                        struct _BP_ANIMATIONPARAMS* pAnimationParams,
                                        HDC* phdcFrom,
                                        HDC* phdcTo);
HRESULT WINAPI ww_EndBufferedAnimation(HANDLE hbpAnimation, BOOL fUpdateTarget);
BOOL WINAPI ww_BufferedPaintRenderAnimation(HWND hwnd, HDC hdcTarget);
HRESULT WINAPI ww_BufferedPaintStopAllAnimations(HWND hwnd);

} // extern "C"

#endif // WINWRAP_UXTHEME_UXTHEME_H_
