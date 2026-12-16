// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef WINWRAP_IPHLPAPI_IPHLPAPI_H_
#define WINWRAP_IPHLPAPI_IPHLPAPI_H_

#include "../base/framework.h"

// NET_LUID, for the two iphlpapi shims. After framework.h, whose <windows.h>
// it assumes; small, not version-gated, and present in MinGW's headers too.
#include <ifdef.h>

// The functions winwrap stands in for from iphlpapi.dll, each named
// ww_<Win32Name> with the signature of the function it replaces.
extern "C" {

// --- Network interfaces ----------------------------------------------------
// iphlpapi, Vista+. An index to a NET_LUID and a NET_LUID to its name, which
// together are libuv's uv_if_indextoname(). XP has no LUIDs; one is made from
// the interface's type and index. See interfaces.cc.
//
// NET_LUID comes from ifdef.h, included at the top of this file. Naming the
// union by its tag instead would have spared the include, and did until this
// was built with MinGW, whose ifdef.h gives the same typedef a different tag.
DWORD WINAPI ww_ConvertInterfaceIndexToLuid(ULONG InterfaceIndex, NET_LUID* InterfaceLuid);
DWORD WINAPI ww_ConvertInterfaceLuidToNameW(const NET_LUID* InterfaceLuid,
                                            PWSTR InterfaceName,
                                            SIZE_T Length);

} // extern "C"

#endif // WINWRAP_IPHLPAPI_IPHLPAPI_H_
