// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef WINWRAP_SHELL32_SHELL32_H_
#define WINWRAP_SHELL32_SHELL32_H_

#include "../base/framework.h"

// The functions winwrap stands in for from shell32.dll, each named
// ww_<Win32Name> with the signature of the function it replaces.
extern "C" {

// --- Explicit Application User Model IDs -----------------------------------
// shell32, Windows 7+, and the one part of winwrap's surface that is reached
// through a delay import rather than a static one -- so the symptom is a crash
// on first call rather than a failure to load. Electron calls both
// unconditionally from shell/common/application_info_win.cc.
//
// These are declared here rather than taken from shobjidl.h because winwrap's
// own sources compile at _WIN32_WINNT=0x0501, where the SDK hides them.
HRESULT WINAPI ww_SetCurrentProcessExplicitAppUserModelID(PCWSTR AppID);
HRESULT WINAPI ww_GetCurrentProcessExplicitAppUserModelID(PWSTR* AppID);

// --- Known folders ---------------------------------------------------------
// SHGetKnownFolderPath: shell32, Vista+. Maps the folder IDs XP has a CSIDL
// for onto SHGetFolderPathW; see shell32.cc, including for why this is
// the one shim that loads a library.
//
// `rfid` is REFKNOWNFOLDERID, spelled out because the typedef lives in
// shtypes.h, which nothing else here needs. A KNOWNFOLDERID is a GUID.
HRESULT WINAPI ww_SHGetKnownFolderPath(const GUID& rfid,
                                       DWORD dwFlags,
                                       HANDLE hToken,
                                       PWSTR* ppszPath);

// --- Notification area icons -----------------------------------------------
// Shell_NotifyIconW exists everywhere; XP's rejects the NOTIFYICONDATAW size
// Vista introduced, which is the size a current SDK gives every caller.
// Shell_NotifyIconGetRect is Windows 7's and answers with the notification
// area's rectangle where the system cannot say. See shell32.cc.
//
// Both structures by tag: shellapi.h is not included here, and the second is
// not declared at all below _WIN32_WINNT 0x0601.
struct _NOTIFYICONDATAW;
struct _NOTIFYICONIDENTIFIER;
BOOL WINAPI ww_Shell_NotifyIconW(DWORD dwMessage, struct _NOTIFYICONDATAW* lpData);
HRESULT WINAPI ww_Shell_NotifyIconGetRect(const struct _NOTIFYICONIDENTIFIER* identifier,
                                          RECT* iconLocation);

} // extern "C"

#endif // WINWRAP_SHELL32_SHELL32_H_
