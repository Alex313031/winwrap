// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Everything winwrap substitutes from user32.
//
//   - SetProcessDPIAware. Vista.
//
// Other files call into user32 to do their own work -- the task dialog, the
// theme text, the tray icon rectangle -- and that is not what belongs here:
// this file is for the functions a program imports from user32 itself.

#include "dispatch.h"
#include "winwrap_base.h"

extern "C" {

// Declare the process DPI aware. user32, Vista.
//
// Returns success, and that is not a polite fiction: XP has no DPI
// virtualisation to opt out of. From Vista onward a process that has not said
// this gets lied to -- GetSystemMetrics and the rest report scaled values and
// the window is stretched by the compositor -- and SetProcessDPIAware turns
// that off. XP never does any of it. Every process already sees real pixels
// and real metrics, so the state the caller is asking for is the state it is
// already in, and TRUE is the accurate answer rather than a convenient one.
//
// This is the opposite judgement to CreateSymbolicLinkW or the named pipe
// process IDs, where success would have been a lie about something that had
// not happened. The distinction is whether the postcondition holds, not
// whether any work was done.
BOOL WINAPI ww_SetProcessDPIAware(void) {
  // Hand straight over where Windows has this itself.
  if (const auto system_fn = WW_TRYFUNC(::winwrap::Module::hUser32, SetProcessDPIAware)) {
    return system_fn();
  }
  return TRUE;
}

} // extern "C"
