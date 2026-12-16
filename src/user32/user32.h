// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef WINWRAP_USER32_USER32_H_
#define WINWRAP_USER32_USER32_H_

#include "../base/framework.h"

// The functions winwrap stands in for from user32.dll, each named
// ww_<Win32Name> with the signature of the function it replaces.
extern "C" {

// --- Process-wide state -----------------------------------------------------
// SetProcessDPIAware: Vista+. Reports success, because XP has no DPI
// virtualisation to opt out of. See user32.cc.
BOOL WINAPI ww_SetProcessDPIAware(void);

} // extern "C"

#endif // WINWRAP_USER32_USER32_H_
