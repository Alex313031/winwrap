// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef WINWRAP_DWMAPI_DWMAPI_H_
#define WINWRAP_DWMAPI_DWMAPI_H_

#include "../base/framework.h"

// The functions winwrap stands in for from dwmapi.dll, each named
// ww_<Win32Name> with the signature of the function it replaces.
extern "C" {

// --- Desktop Window Manager ------------------------------------------------
// dwmapi, Vista. XP has no dwmapi.dll, so these are first of all what lets a
// program that imports them start. See dwm.cc.
//
// The colorization colour is the active title bar's below Vista: the
// nearest thing XP has to an accent colour.
HRESULT WINAPI ww_DwmGetColorizationColor(DWORD* pcrColorization, BOOL* pfOpaqueBlend);
// Below Vista, answers the six attributes XP can: that the frame is not
// rendered by a compositor, the frame bounds, that the window is not cloaked,
// and the caption, caption text and border colours. The rest fail as they do
// wherever composition is off.
HRESULT WINAPI ww_DwmGetWindowAttribute(HWND hwnd,
                                        DWORD dwAttribute,
                                        PVOID pvAttribute,
                                        DWORD cbAttribute);
// Succeeds below Vista with the answer FALSE, which is the truth there.
HRESULT WINAPI ww_DwmIsCompositionEnabled(BOOL* pfEnabled);
// Always fails below Vista, as it does wherever composition is off.
HRESULT WINAPI ww_DwmSetWindowAttribute(HWND hwnd,
                                        DWORD dwAttribute,
                                        LPCVOID pvAttribute,
                                        DWORD cbAttribute);

} // extern "C"

#endif // WINWRAP_DWMAPI_DWMAPI_H_
