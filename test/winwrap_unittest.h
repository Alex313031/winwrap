#ifndef WINWRAP_TEST_WINWRAP_UNITTEST_H_
#define WINWRAP_TEST_WINWRAP_UNITTEST_H_

// clang-format off
#ifndef UNICODE
 #define UNICODE
#endif

#ifndef _UNICODE
 #define _UNICODE
#endif

// WIN32_NO_STATUS around <windows.h>, as framework.h does it. winwrap_common.h below
// reaches framework.h, which includes <ntstatus.h> for the full STATUS_* set;
// if winnt.h has already defined its own subset of those, ntstatus.h redefines
// every one -- twenty C4005 warnings per build. framework.h cannot prevent
// that from where it sits, because by then <windows.h> is behind its include
// guard. So the first include of it, which is this one, has to ask.
//
// <windows.h> still comes first rather than leaving it to winwrap_common.h: this
// file builds against the current SDK, and framework.h would otherwise set
// _WIN32_WINNT to XP before the SDK headers were read.
#ifdef _MSC_VER
 #define WIN32_NO_STATUS
#endif
#include <windows.h> // Main Windows header, comes first
#ifdef _MSC_VER
 #undef WIN32_NO_STATUS
#endif

// _getch, for holding the window open when this was double-clicked. A CRT
// function rather than ReadConsoleInput so there is no console mode to save
// and restore, and no risk of leaving the console in a different state than it
// was found in.
#include <conio.h>
// SymGetSearchPathW and SymSetSearchPathW. Only the declarations are wanted:
// the rest of dbghelp is reached through GetProcAddress in
// TestSymbolSearchPath, so no build needs dbghelp.lib for this.
// TASKDIALOGCONFIG and the TDN_ and TDM_ constants. Declarations only: the
// function resolves to winwrap, and no build links comctl32 for it.
#include <commctrl.h>
#include <dbghelp.h>
// EventWriteTransfer and EVENT_DESCRIPTOR, likewise not in windows.h. Gated on
// WINVER >= 0x0600, which this file is built at -- it deliberately does not
// take winwrap's own lowered target, since it has to be able to call the Win32
// names to test them.
#include <evntprov.h>
// NET_LUID, for the iphlpapi pair.
#include <ifdef.h>
// The AppUserModelID pair lives in shlobj.h, and CoTaskMemFree in objbase.h;
// neither arrives with windows.h.
#include <objbase.h>
// ConvertStringSecurityDescriptorToSecurityDescriptorW, for the wait-only
// event in TestSyncObjects. advapi32, which the registry tests already link.
#include <sddl.h>
// Shell objects
#include <shlobj.h>

// DwmGetColorizationColor, DwmGetWindowAttribute, DwmIsCompositionEnabled
// and DwmSetWindowAttribute. Declarations only: all four resolve to
// winwrap, and no build links dwmapi for them.
#include <dwmapi.h>
// OpenThemeData, HTHEME and DTTOPTS. Declarations only: the functions XP
// has are found with GetProcAddress in TestDrawThemeTextEx.
#include <uxtheme.h>
// clang-format on

// C Std Libs
#include <fcntl.h>
#include <io.h>
#include <stdlib.h>

#include <cstdint>
#include <cwchar>
// memcmp, for comparing the two RegGetValueW results byte for byte.
#include <string.h>

// C++ Std Libs
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

// clang-format off
// winwrap's headers, comes last.
#include <winwrap_common.h>
#include <winwrap.h>
#include <winwrap_version.h>
// clang-format on

// A view, not a std::wstring. libc++ uses the allocated representation during
// constant evaluation -- the short-string buffer is a union, which constexpr
// cannot read -- so a constexpr std::wstring is rejected however short it is,
// and a non-constexpr one at namespace scope needs an exit-time destructor.
inline constexpr std::wstring_view kWinWrapVer = WINWRAP_VERSION_STRING;

// inline, not an anonymous-namespace global: a second test file would
// otherwise get its own counter and main() would report success while another
// translation unit printed failures.
inline int g_failures = 0;

#endif // WINWRAP_TEST_WINWRAP_UNITTEST_H_
