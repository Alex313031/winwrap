// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef WINWRAP_CRT_CRT_SECURE_H_
#define WINWRAP_CRT_CRT_SECURE_H_

// Thunks for msvcrt.dll, the "secure" _s suffixed variants of string and comparison functions.
//
// These are not Win32 functions, and they are only a problem for one kind of
// build. msvcrt.dll, the C runtime that is part of Windows, gained the _s
// functions in Vista; XP's and Server 2003's have none of them. A program
// built with MSVC never asks msvcrt.dll for anything, because its C runtime
// is its own. A program built with MinGW-w64 against msvcrt.dll does, and
// one call to wcscpy_s is an import XP's loader cannot find.
//
// So everything here exists only in that build, and WINWRAP_CRT_THUNKS says
// whether this is it: MinGW, and not its UCRT flavour, whose runtime is
// ucrtbase.dll and has all of these on every Windows it runs on. Nothing
// else compiles any of this, and the MSVC and GN builds do not list the
// source file.
//
// The functions are __cdecl, unlike everything else winwrap redirects, so
// their import slots carry no byte count: __imp__wcscpy_s on x86. See
// WINWRAP_REDIRECT_CRT in static_redirects.cc.

#include "../framework.h"

#if defined(__MINGW32__) && !defined(_UCRT)
 #define WINWRAP_CRT_THUNKS 1
#endif

#if defined(WINWRAP_CRT_THUNKS)

 #include <errno.h>  // errno_t, EINVAL, ERANGE, STRUNCATE
 #include <stdarg.h> // va_list
 #include <stddef.h> // size_t

extern "C" {

// Each is msvcrt.dll's own where it has one, which is Vista and later, and
// winwrap's below that. The fallbacks follow the algorithms of Microsoft's C
// runtime, with one difference that crt_secure.cc and INCOMPLETE_FUNCS.md
// describe: a call the real function would end the program over returns its
// error code instead.

// --- Copying and appending -------------------------------------------------
errno_t __cdecl ww_strcpy_s(char* dest, size_t dest_size, const char* src);
errno_t __cdecl ww_wcscpy_s(wchar_t* dest, size_t dest_size, const wchar_t* src);
errno_t __cdecl ww_strncpy_s(char* dest, size_t dest_size, const char* src, size_t count);
errno_t __cdecl ww_wcsncpy_s(wchar_t* dest, size_t dest_size, const wchar_t* src, size_t count);
errno_t __cdecl ww_strcat_s(char* dest, size_t dest_size, const char* src);
errno_t __cdecl ww_wcscat_s(wchar_t* dest, size_t dest_size, const wchar_t* src);
errno_t __cdecl ww_strncat_s(char* dest, size_t dest_size, const char* src, size_t count);
errno_t __cdecl ww_wcsncat_s(wchar_t* dest, size_t dest_size, const wchar_t* src, size_t count);

// --- Formatting ------------------------------------------------------------
int __cdecl ww_swprintf_s(wchar_t* dest, size_t dest_size, const wchar_t* format, ...);
int __cdecl ww_vswprintf_s(wchar_t* dest,
                           size_t dest_size,
                           const wchar_t* format,
                           va_list arguments);

// --- Paths -----------------------------------------------------------------
errno_t __cdecl ww__wsplitpath_s(const wchar_t* path,
                                 wchar_t* drive,
                                 size_t drive_size,
                                 wchar_t* dir,
                                 size_t dir_size,
                                 wchar_t* fname,
                                 size_t fname_size,
                                 wchar_t* ext,
                                 size_t ext_size);

} // extern "C"

// The fallbacks by themselves, without the hand-over to msvcrt.dll. Nothing
// reaches them but the functions above and winwrap's unit test, which has no
// other way to run them on a Windows that has the real functions -- and that
// is the only Windows where there is something to compare them against.
namespace winwrap {
  namespace crt_fallback {
    errno_t strcpy_s(char* dest, size_t dest_size, const char* src);
    errno_t wcscpy_s(wchar_t* dest, size_t dest_size, const wchar_t* src);
    errno_t strncpy_s(char* dest, size_t dest_size, const char* src, size_t count);
    errno_t wcsncpy_s(wchar_t* dest, size_t dest_size, const wchar_t* src, size_t count);
    errno_t strcat_s(char* dest, size_t dest_size, const char* src);
    errno_t wcscat_s(wchar_t* dest, size_t dest_size, const wchar_t* src);
    errno_t strncat_s(char* dest, size_t dest_size, const char* src, size_t count);
    errno_t wcsncat_s(wchar_t* dest, size_t dest_size, const wchar_t* src, size_t count);
    int vswprintf_s(wchar_t* dest, size_t dest_size, const wchar_t* format, va_list arguments);
    errno_t _wsplitpath_s(const wchar_t* path,
                          wchar_t* drive,
                          size_t drive_size,
                          wchar_t* dir,
                          size_t dir_size,
                          wchar_t* fname,
                          size_t fname_size,
                          wchar_t* ext,
                          size_t ext_size);
  } // namespace crt_fallback
} // namespace winwrap
#else
// _CRT_SECURE_CPP_OVERLOAD_STANDARD_NAMES
#endif // defined(WINWRAP_CRT_THUNKS)

#endif // WINWRAP_CRT_CRT_SECURE_H_
