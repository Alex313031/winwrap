#ifndef WINWRAP_BASE_FRAMEWORK_H_
#define WINWRAP_BASE_FRAMEWORK_H_

#ifndef __cplusplus
 #error This project requires a C++ compiler
#else
 #if __cplusplus < 201402L || !defined(__cpp_constexpr)
  #error This project requires C++14 at a minimum
 #endif
#endif

#ifndef UNICODE
 #define UNICODE
#endif

#ifndef _UNICODE
 #define _UNICODE
#endif

/* Including SDKDDKVer.h defines the highest available Windows platform.
   If you wish to build your application for a previous Windows platform, include WinSDKVer.h and
   set the _WIN32_WINNT macro to the platform you wish to support before including SDKDDKVer.h. */

// clang-format off
#include "winsdkver.h"

#ifndef _WIN32_WINNT
 #define _WIN32_WINNT 0x0501 // Windows XP
#endif

#ifndef WINVER
 #define WINVER 0x0501 // Same as _WIN32_WINNT above
#endif

#if _WIN32_WINNT < 0x0601 // If we are less than Windows 7, use old ATL for safety
 #ifndef _ATL_XP_TARGETING
  #define _ATL_XP_TARGETING // For using XP-compatible ATL/MFC functions
 #endif
 #ifndef _USING_V110_SDK71_
  #define _USING_V110_SDK71_
 #endif
#endif

#include "sdkddkver.h"

#ifdef _MSC_VER
 #define WIN32_NO_STATUS
#endif
#include <windows.h> // Main Windows header
#include <winnt.h>
#ifdef _MSC_VER
 #undef WIN32_NO_STATUS
#endif
#include <winternl.h>
#include <ntstatus.h> // Full NTSTATUS codes (e.g. STATUS_SUCCESS)
#ifdef WINWRAP_DLL
 #include <shlwapi.h> // DLLVERSIONINFO
#endif // WINWRAP_DLL
// clang-format on

#include <stddef.h> // offsetof, size_t
#include <stdlib.h> // wcstoul
#include <string.h> // memcpy, memcmp

#include <atomic>  // std::atomic, for the resolved-pointer slots
#include <cstdint> // uint32_t, uint64_t
#include <cwchar>  // wcslen, wcsncmp
// NOT <string>. It was here and unused -- nothing in winwrap names
// std::string or std::wstring outside a comment -- and MSVC's <string> drags
// in the locale machinery, which imports CompareStringEx, LCMapStringEx and
// GetLocaleInfoEx. Those are Vista+, so an unused include was adding
// load-time requirements to every consumer on the oldest target this library
// exists to support. winwrap shims all three now, but it should not be
// creating the need for its own shims. Use string.h above.

// STATUS_NO_MEMORY as RaiseException wants it.
//
// RaiseException takes a DWORD, and ntstatus.h types the STATUS_* codes as
// NTSTATUS -- a signed LONG, negative for every failure code, since they all
// carry severity in the top two bits. Passing one straight through is a
// signed/unsigned conversion, which MSVC reports as C4245 at every call site.
//
// A cast rather than a different code: the EXCEPTION_* family has no spelling
// of "out of memory", and this is the value the lazy-initialisation paths want
// when they cannot allocate a lock and have no way to report it. Named here,
// next to the include that decides the type, so the reason lives in one place
// rather than as four unexplained casts across three files.
//
// Worth knowing why it warns only in some configurations: winnt.h defines the
// same macro as a DWORD, and framework.h asks for WIN32_NO_STATUS above so
// that ntstatus.h's definitions are the ones in force.
constexpr DWORD kStatusNoMemory = static_cast<DWORD>(STATUS_NO_MEMORY);

// For comparison with GetRealNTVersion

// constexpr uint32_t kWindowsNT    = 0x0400; // NT 4.0 (NT 4.0) UNUSED
constexpr uint32_t kWindows2000  = 0x0500; // NT 5.0 (2000) UNUSED YET
constexpr uint32_t kWindowsXP    = 0x0501; // NT 5.1 (XP)
constexpr uint32_t kWindows2003  = 0x0502; // NT 5.2 (Server 2003/XP x64)
constexpr uint32_t kWindowsVista = 0x0600; // NT 6.0 (Vista/Server 2008)
constexpr uint32_t kWindows7     = 0x0601; // NT 6.1 (7/Server 2008 R2)
constexpr uint32_t kWindows8     = 0x0602; // NT 6.2 (8/Server 2012)
constexpr uint32_t kWindows8_1   = 0x0603; // NT 6.3 (8.1/Server 2012 R2)
constexpr uint32_t kWindows10    = 0x0A00; // NT 10.0 (10/Server 2016-2022)
// constexpr uint32_t kWindows11    = 0x0A00; // NT 10.0 (11/Server 2025) UNUSED

#endif // WINWRAP_BASE_FRAMEWORK_H_
