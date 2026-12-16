// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef WINWRAP_COMCTL32_COMCTL32_H_
#define WINWRAP_COMCTL32_COMCTL32_H_

#include "../base/framework.h"

// The functions winwrap stands in for from comctl32.dll, each named
// ww_<Win32Name> with the signature of the function it replaces.
extern "C" {

// --- Task dialogs ----------------------------------------------------------
// comctl32 version 6, Vista. Where the system has none, a modal dialog built
// from user32's own controls: the texts, the icon, common and custom buttons,
// radio buttons, the checkbox and the callback. See task_dialog.cc, and
// INCOMPLETE_FUNCS.md for what it leaves out.
//
// By tag, as above: commctrl.h is not included here and does not declare the
// structure below NTDDI_VISTA.
struct _TASKDIALOGCONFIG;
HRESULT WINAPI ww_TaskDialogIndirect(const struct _TASKDIALOGCONFIG* pTaskConfig,
                                     int* pnButton,
                                     int* pnRadioButton,
                                     BOOL* pfVerificationFlagChecked);

} // extern "C"

#endif // WINWRAP_COMCTL32_COMCTL32_H_
