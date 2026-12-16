// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef WINWRAP_ADVAPI32_ADVAPI32_H_
#define WINWRAP_ADVAPI32_ADVAPI32_H_

#include "../base/framework.h"

// The functions winwrap stands in for from advapi32.dll, each named
// ww_<Win32Name> with the signature of the function it replaces.
extern "C" {

// --- Registry --------------------------------------------------------------
// Vista+. RegQueryValueEx plus a type filter, guaranteed string termination
// and environment expansion. See registry.cc.
LSTATUS APIENTRY ww_RegGetValueW(HKEY hkey,
                                 LPCWSTR lpSubKey,
                                 LPCWSTR lpValue,
                                 DWORD dwFlags,
                                 LPDWORD pdwType,
                                 PVOID pvData,
                                 LPDWORD pcbData);

// --- ETW manifest-based providers ------------------------------------------
// advapi32. Not emulable -- XP's ETW has no manifest-based half at all -- so
// all four of these always fail. See etw.cc for why, and for the one sibling,
// EventWrite, that is not here.
//
// EventWriteTransfer is Vista+; EventSetInformation did not arrive until
// Windows 8, so Vista and Windows 7 need the second and not the first.
//
// evntprov.h is gated in its entirety on WINVER >= 0x0600, so REGHANDLE comes
// from here. Repeating a typedef with the same type is legal, which matters
// because WINVER is not something winwrap controls in every build that
// consumes it -- so this is correct whether or not that gate happened to be
// open. The width is not cosmetic: REGHANDLE is 64 bits on both
// architectures, and that is what makes the x86 stdcall argument size 28
// rather than 24.
typedef ULONGLONG REGHANDLE;

// The two descriptor pointers are deliberately opaque. winwrap never reads
// either -- it forwards them or fails -- so transcribing EVENT_DESCRIPTOR and
// EVENT_DATA_DESCRIPTOR would be surface with no behaviour behind it, and a
// pointer is a pointer as far as the ABI is concerned.
ULONG WINAPI ww_EventWriteTransfer(REGHANDLE RegHandle,
                                   const void* EventDescriptor,
                                   LPCGUID ActivityId,
                                   LPCGUID RelatedActivityId,
                                   ULONG UserDataCount,
                                   const void* UserData);

// InformationClass is an int rather than EVENT_INFO_CLASS for the same reason
// the descriptors above are void*: winwrap never reads it. Declaring it as the
// enum would mean transcribing evntprov.h's definition here, and a second
// typedef of an enum is not the harmless repetition that REGHANDLE's is -- it
// would collide wherever the real header is visible. An enum is int-sized, so
// the ABI is identical either way, and the x86 stdcall size is 20: eight for
// REGHANDLE, four each for the rest.
ULONG WINAPI ww_EventSetInformation(REGHANDLE RegHandle,
                                    int InformationClass,
                                    void* EventInformation,
                                    ULONG InformationLength);

// EventRegister and EventUnregister: Vista+. Registration fails with
// ERROR_NOT_SUPPORTED and a zero handle, which the other three then refuse.
// EnableCallback is a PENABLECALLBACK, opaque here like the descriptors.
ULONG WINAPI ww_EventRegister(LPCGUID ProviderId,
                              PVOID EnableCallback,
                              PVOID CallbackContext,
                              REGHANDLE* RegHandle);
ULONG WINAPI ww_EventUnregister(REGHANDLE RegHandle);

} // extern "C"

#endif // WINWRAP_ADVAPI32_ADVAPI32_H_
