// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef WINWRAP_DBGHELP_DBGHELP_H_
#define WINWRAP_DBGHELP_DBGHELP_H_

#include "../base/framework.h"

// The functions winwrap stands in for from dbghelp.dll, each named
// ww_<Win32Name> with the signature of the function it replaces.
extern "C" {

// --- Symbol search path ----------------------------------------------------
// dbghelp 6.3, the one Vista ships; XP's dbghelp 5.1 has only the ANSI forms,
// which these convert to and from. V8 treats a failure of either as a failure
// to initialise symbols, so without them nothing is symbolised on XP. See
// dbghelp.cc, including for which dbghelp.dll they call into.
BOOL WINAPI ww_SymGetSearchPathW(HANDLE hProcess, PWSTR SearchPath, DWORD SearchPathLength);
BOOL WINAPI ww_SymSetSearchPathW(HANDLE hProcess, PCWSTR SearchPath);

} // extern "C"

#endif // WINWRAP_DBGHELP_DBGHELP_H_
