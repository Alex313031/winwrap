// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef WINWRAP_WINWRAP_COMMON_H_
#define WINWRAP_WINWRAP_COMMON_H_

// winwrap provides implementations of Win32 functions that do not exist on the
// older Windows versions this fork targets, so a binary compiled against a
// current SDK still loads there. A statically imported symbol the target OS
// does not export is fatal at load, before any of our code runs, which is why
// per-call-site workarounds cannot solve it.
//
// Nothing here calls the function it replaces, and nothing here uses an API
// newer than Windows XP -- winwrap has to run on the oldest target itself.
//
// Each implementation is named ww_<Win32Name> and keeps the exact
// signature of the function it stands in for, so the redirect in
// static_redirects.cc is a plain assignment with no casting.

// Deliberately not public/winwrap.h. This header is the shims, and the
// three functions in that one are winwrap's own API; nothing here calls them,
// so including it would only re-export a consumer header through a private one
// and give two paths to the same declarations. Not base/winwrap_version.h
// either, for the same reason: the three files that use the version include
// it themselves.

// The declarations themselves, one header for each system DLL winwrap stands
// in for, in the directory named after it. This file is all of them at once,
// for what needs every shim by name: static_redirects.cc, winwrap.dll and the
// unit tests. A source file in one of those directories includes its own
// directory's header and not this.
#include "advapi32/advapi32.h"
#include "comctl32/comctl32.h"
#include "dbghelp/dbghelp.h"
#include "dwmapi/dwmapi.h"
#include "iphlpapi/iphlpapi.h"
#include "kernel32/kernel32.h"
// The msvcrt.dll functions, which are not Win32 and have a header of their
// own. It declares nothing unless this is a MinGW build against msvcrt.dll.
#include "msvcrt/msvcrt.h"
#include "shell32/shell32.h"
#include "user32/user32.h"
#include "uxtheme/uxtheme.h"

extern "C" {

// winwrap.dll's own export, which belongs to no system DLL. See
// base/dll/winwrap_dll.cc.
#ifdef WINWRAP_DLL
HRESULT CALLBACK DllGetVersion(DLLVERSIONINFO* pDvi);
#endif // WINWRAP_DLL

} // extern "C"

#endif // WINWRAP_WINWRAP_COMMON_H_
