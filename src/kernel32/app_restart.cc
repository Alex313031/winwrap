// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Application restart registration: RegisterApplicationRestart,
// UnregisterApplicationRestart and GetApplicationRestartSettings. kernel32,
// Vista.

#include "dispatch.h"
#include "winwrap_base.h"

extern "C" {

// Register for automatic restart after a crash or an update. kernel32, Vista.
//
// Part of Application Recovery and Restart, which XP does not have in any
// form: there is no Restart Manager, and Windows Error Reporting on XP has no
// mechanism for relaunching an application it terminated. Nothing to call and
// nothing to approximate.
//
// E_NOTIMPL rather than a Win32-derived HRESULT, because that is the plainest
// statement of the situation and callers test only for failure. The sole
// caller in Chromium resolves this through GetProcAddress and simply does not
// register when it is absent (chrome/browser/chrome_browser_main_win.cc).
HRESULT WINAPI ww_RegisterApplicationRestart(PCWSTR pwzCommandline, DWORD dwFlags) {
  // Hand straight over where Windows has this itself.
  if (const auto system_fn = WW_TRYFUNC(::winwrap::Module::hKernel32, RegisterApplicationRestart)) {
    return system_fn(pwzCommandline, dwFlags);
  }
  UNREFERENCED_PARAMETER(pwzCommandline);
  UNREFERENCED_PARAMETER(dwFlags);
  return E_NOTIMPL;
}

// The other half of the pair, and the same answer.
//
// S_OK would be defensible -- nothing can be registered, so the state this
// asks for already holds, and returning success would spare a caller a
// pointless error path. It is rejected because the two halves should not
// disagree about whether the facility exists: a caller told E_NOTIMPL by
// RegisterApplicationRestart learns the same thing here, instead of being told
// that an unregistration it never made has been undone.
//
// Nothing in Electron imports this. It is here because a library that
// implements one half of a pair and not the other is a worse library, and this
// half costs a line.
HRESULT WINAPI ww_UnregisterApplicationRestart(void) {
  // Hand straight over where Windows has this itself.
  if (const auto system_fn =
          WW_TRYFUNC(::winwrap::Module::hKernel32, UnregisterApplicationRestart)) {
    return system_fn();
  }
  return E_NOTIMPL;
}

// What RegisterApplicationRestart last registered for a process: the command
// line and the flags. kernel32, Vista.
//
// The same answer as the two above, for the reason given on the second. The
// real function has an error for a process that never registered, which is
// HRESULT_FROM_WIN32(ERROR_NOT_FOUND) and would be true of every process on
// XP. It is not used, because it says the facility exists and this process
// has not used it, where the other two say there is no facility. A caller
// that tests for exactly that code, to tell "not registered" from "could not
// ask", takes its error path here.
//
// Nothing is written through the three pointers.
HRESULT WINAPI ww_GetApplicationRestartSettings(HANDLE hProcess,
                                                PWSTR pwzCommandline,
                                                PDWORD pcchSize,
                                                PDWORD pdwFlags) {
  // Hand straight over where Windows has this itself.
  if (const auto system_fn =
          WW_TRYFUNC(::winwrap::Module::hKernel32, GetApplicationRestartSettings)) {
    return system_fn(hProcess, pwzCommandline, pcchSize, pdwFlags);
  }
  UNREFERENCED_PARAMETER(hProcess);
  UNREFERENCED_PARAMETER(pwzCommandline);
  UNREFERENCED_PARAMETER(pcchSize);
  UNREFERENCED_PARAMETER(pdwFlags);
  return E_NOTIMPL;
}

} // extern "C"
