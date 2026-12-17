// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef WINWRAP_MSVCRT_MSVCRT_H_
#define WINWRAP_MSVCRT_MSVCRT_H_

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

#include "../base/framework.h"

#if defined(__MINGW32__) && !defined(_UCRT)
 #define WINWRAP_CRT_THUNKS 1
#endif

#if defined(WINWRAP_CRT_THUNKS)

 #include <errno.h>  // errno_t, EINVAL, ERANGE, STRUNCATE
 #include <stdarg.h> // va_list
 #include <stdio.h>  // FILE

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

// --- The rest: paths, tokens, case, numbers, counted formatting, files and
// --- conversion between narrow and wide ------------------------------------
errno_t __cdecl ww__splitpath_s(const char* path,
                                char* drive,
                                size_t drive_size,
                                char* dir,
                                size_t dir_size,
                                char* fname,
                                size_t fname_size,
                                char* ext,
                                size_t ext_size);
errno_t __cdecl ww__makepath_s(char* path,
                               size_t path_size,
                               const char* drive,
                               const char* dir,
                               const char* fname,
                               const char* ext);
errno_t __cdecl ww__wmakepath_s(wchar_t* path,
                                size_t path_size,
                                const wchar_t* drive,
                                const wchar_t* dir,
                                const wchar_t* fname,
                                const wchar_t* ext);
char* __cdecl ww_strtok_s(char* text, const char* delimiters, char** context);
errno_t __cdecl ww__strlwr_s(char* text, size_t size);
errno_t __cdecl ww__strupr_s(char* text, size_t size);
errno_t __cdecl ww__wcslwr_s(wchar_t* text, size_t size);
errno_t __cdecl ww__wcsupr_s(wchar_t* text, size_t size);
errno_t __cdecl ww__itoa_s(int value, char* dest, size_t dest_size, int radix);
errno_t __cdecl ww__itow_s(int value, wchar_t* dest, size_t dest_size, int radix);
errno_t __cdecl ww__ltoa_s(long value, char* dest, size_t dest_size, int radix);
errno_t __cdecl ww__ltow_s(long value, wchar_t* dest, size_t dest_size, int radix);
errno_t __cdecl ww__ultoa_s(unsigned long value, char* dest, size_t dest_size, int radix);
errno_t __cdecl ww__ultow_s(unsigned long value, wchar_t* dest, size_t dest_size, int radix);
errno_t __cdecl ww__i64toa_s(long long value, char* dest, size_t dest_size, int radix);
errno_t __cdecl ww__i64tow_s(long long value, wchar_t* dest, size_t dest_size, int radix);
errno_t __cdecl ww__ui64toa_s(unsigned long long value, char* dest, size_t dest_size, int radix);
errno_t __cdecl ww__ui64tow_s(unsigned long long value, wchar_t* dest, size_t dest_size, int radix);
int __cdecl ww__vsnprintf_s(char* dest,
                            size_t dest_size,
                            size_t count,
                            const char* format,
                            va_list arguments);
int __cdecl ww__vsnwprintf_s(wchar_t* dest,
                             size_t dest_size,
                             size_t count,
                             const wchar_t* format,
                             va_list arguments);
errno_t __cdecl ww_fopen_s(FILE** file, const char* name, const char* mode);
errno_t __cdecl ww__wfopen_s(FILE** file, const wchar_t* name, const wchar_t* mode);
errno_t __cdecl ww_mbstowcs_s(size_t* converted,
                              wchar_t* dest,
                              size_t dest_size,
                              const char* src,
                              size_t count);
errno_t __cdecl ww_wcstombs_s(size_t* converted,
                              char* dest,
                              size_t dest_size,
                              const wchar_t* src,
                              size_t count);
int __cdecl ww__snprintf_s(char* dest, size_t dest_size, size_t count, const char* format, ...);
int __cdecl ww__snwprintf_s(wchar_t* dest,
                            size_t dest_size,
                            size_t count,
                            const wchar_t* format,
                            ...);

// --- Formatting to a stream, in printf.cc with the rest of the formatting --
int __cdecl ww_vfprintf_s(FILE* stream, const char* format, va_list arguments);
int __cdecl ww_vfwprintf_s(FILE* stream, const wchar_t* format, va_list arguments);
int __cdecl ww_vprintf_s(const char* format, va_list arguments);
int __cdecl ww_vwprintf_s(const wchar_t* format, va_list arguments);
int __cdecl ww_fprintf_s(FILE* stream, const char* format, ...);
int __cdecl ww_printf_s(const char* format, ...);
int __cdecl ww_fwprintf_s(FILE* stream, const wchar_t* format, ...);
int __cdecl ww_wprintf_s(const wchar_t* format, ...);

// --- Scanning, in scanf.cc -------------------------------------------------
// Written in assembly there, since a variable argument list can only be
// handed on by leaving it where it is.
int __cdecl ww_sscanf_s(const char* text, const char* format, ...);
int __cdecl ww_swscanf_s(const wchar_t* text, const wchar_t* format, ...);
int __cdecl ww__snscanf_s(const char* text, size_t count, const char* format, ...);
int __cdecl ww__snwscanf_s(const wchar_t* text, size_t count, const wchar_t* format, ...);
int __cdecl ww_fscanf_s(FILE* stream, const char* format, ...);
int __cdecl ww_fwscanf_s(FILE* stream, const wchar_t* format, ...);
int __cdecl ww_scanf_s(const char* format, ...);
int __cdecl ww_wscanf_s(const wchar_t* format, ...);
int __cdecl ww_vsnprintf_s(char* dest,
                           size_t dest_size,
                           size_t count,
                           const char* format,
                           va_list arguments);

// --- Reopening, the environment, sorting and searching ---------------------
errno_t __cdecl ww_freopen_s(FILE** file, const char* name, const char* mode, FILE* stream);
errno_t __cdecl ww__wfreopen_s(FILE** file, const wchar_t* name, const wchar_t* mode, FILE* stream);
errno_t __cdecl ww__putenv_s(const char* name, const char* value);
errno_t __cdecl ww__wputenv_s(const wchar_t* name, const wchar_t* value);
errno_t __cdecl ww__wgetenv_s(size_t* needed, wchar_t* dest, size_t dest_size, const wchar_t* name);
void __cdecl ww_qsort_s(void* base,
                        size_t count,
                        size_t width,
                        int(__cdecl* compare)(void*, const void*, const void*),
                        void* context);
void* __cdecl ww_bsearch_s(const void* key,
                           const void* base,
                           size_t count,
                           size_t width,
                           int(__cdecl* compare)(void*, const void*, const void*),
                           void* context);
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
    errno_t _splitpath_s(const char* path,
                         char* drive,
                         size_t drive_size,
                         char* dir,
                         size_t dir_size,
                         char* fname,
                         size_t fname_size,
                         char* ext,
                         size_t ext_size);
    errno_t _makepath_s(char* path,
                        size_t path_size,
                        const char* drive,
                        const char* dir,
                        const char* fname,
                        const char* ext);
    errno_t _wmakepath_s(wchar_t* path,
                         size_t path_size,
                         const wchar_t* drive,
                         const wchar_t* dir,
                         const wchar_t* fname,
                         const wchar_t* ext);
    char* strtok_s(char* text, const char* delimiters, char** context);
    errno_t _strlwr_s(char* text, size_t size);
    errno_t _strupr_s(char* text, size_t size);
    errno_t _wcslwr_s(wchar_t* text, size_t size);
    errno_t _wcsupr_s(wchar_t* text, size_t size);
    errno_t _itoa_s(int value, char* dest, size_t dest_size, int radix);
    errno_t _itow_s(int value, wchar_t* dest, size_t dest_size, int radix);
    errno_t _ltoa_s(long value, char* dest, size_t dest_size, int radix);
    errno_t _ltow_s(long value, wchar_t* dest, size_t dest_size, int radix);
    errno_t _ultoa_s(unsigned long value, char* dest, size_t dest_size, int radix);
    errno_t _ultow_s(unsigned long value, wchar_t* dest, size_t dest_size, int radix);
    errno_t _i64toa_s(long long value, char* dest, size_t dest_size, int radix);
    errno_t _i64tow_s(long long value, wchar_t* dest, size_t dest_size, int radix);
    errno_t _ui64toa_s(unsigned long long value, char* dest, size_t dest_size, int radix);
    errno_t _ui64tow_s(unsigned long long value, wchar_t* dest, size_t dest_size, int radix);
    int _vsnprintf_s(char* dest,
                     size_t dest_size,
                     size_t count,
                     const char* format,
                     va_list arguments);
    int _vsnwprintf_s(wchar_t* dest,
                      size_t dest_size,
                      size_t count,
                      const wchar_t* format,
                      va_list arguments);
    errno_t fopen_s(FILE** file, const char* name, const char* mode);
    errno_t _wfopen_s(FILE** file, const wchar_t* name, const wchar_t* mode);
    errno_t mbstowcs_s(size_t* converted,
                       wchar_t* dest,
                       size_t dest_size,
                       const char* src,
                       size_t count);
    errno_t wcstombs_s(size_t* converted,
                       char* dest,
                       size_t dest_size,
                       const wchar_t* src,
                       size_t count);
    int vfprintf_s(FILE* stream, const char* format, va_list arguments);
    int vfwprintf_s(FILE* stream, const wchar_t* format, va_list arguments);
    int sscanf_s(const char* text, const char* format, ...);
    int swscanf_s(const wchar_t* text, const wchar_t* format, ...);
    int _snscanf_s(const char* text, size_t count, const char* format, ...);
    int _snwscanf_s(const wchar_t* text, size_t count, const wchar_t* format, ...);
    int fscanf_s(FILE* stream, const char* format, ...);
    int fwscanf_s(FILE* stream, const wchar_t* format, ...);
    int scanf_s(const char* format, ...);
    int wscanf_s(const wchar_t* format, ...);
    errno_t freopen_s(FILE** file, const char* name, const char* mode, FILE* stream);
    errno_t _wfreopen_s(FILE** file, const wchar_t* name, const wchar_t* mode, FILE* stream);
    errno_t _putenv_s(const char* name, const char* value);
    errno_t _wputenv_s(const wchar_t* name, const wchar_t* value);
    errno_t _wgetenv_s(size_t* needed, wchar_t* dest, size_t dest_size, const wchar_t* name);
    void qsort_s(void* base,
                 size_t count,
                 size_t width,
                 int(__cdecl* compare)(void*, const void*, const void*),
                 void* context);
    void* bsearch_s(const void* key,
                    const void* base,
                    size_t count,
                    size_t width,
                    int(__cdecl* compare)(void*, const void*, const void*),
                    void* context);
  } // namespace crt_fallback
} // namespace winwrap
#else
 // define _CRT_SECURE_CPP_OVERLOAD_STANDARD_NAMES to make windows headers automatically
 // use the "safe" variants of functions.
#endif // defined(WINWRAP_CRT_THUNKS)

#endif // WINWRAP_MSVCRT_MSVCRT_H_
