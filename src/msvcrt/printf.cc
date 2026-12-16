// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// The printf functions among msvcrt.dll's secure ones: the ones that format
// into a buffer and the ones that format to a stream. crt_secure.h says
// which build this is for, and crt_secure.cc what the fallbacks do in place
// of calling an invalid parameter handler.
//
// All of them format with the runtime's own printf code, which every
// msvcrt.dll has, so a format means here what it means to the real
// functions. What that older code does not do is refuse %n, which writes
// through a pointer taken from the arguments, or stop at a conversion it
// does not know. See INCOMPLETE_FUNCS.md.

#include "crt_secure.h"

#if defined(WINWRAP_CRT_THUNKS)

 #include <stdio.h>
 #include <wchar.h>

 #include "dispatch.h"

namespace {

 #define WW_TRYCRT(name) WW_TRYFUNC(::winwrap::Module::hMsvcrt, name)

  // The body of _vsnprintf_s and _vsnwprintf_s, over the runtime's own
  // _vsnprintf or _vsnwprintf. `count` is the most characters to write, not
  // counting the terminator, and the rules are these:
  //
  //   - count smaller than the buffer: output longer than count is cut to
  //     count characters and terminated, and the result is -1.
  //   - otherwise the buffer is the limit, and output that does not fit is
  //     an error that empties it, ERANGE, unless count is _TRUNCATE, which
  //     keeps what fits. The result is -1 for both.
  //
  // Like vswprintf_s here, %n is not refused.
  template <typename Char, typename Formatter>
  int FormatCounted(Char* dest,
                    size_t dest_size,
                    size_t count,
                    const Char* format,
                    va_list arguments,
                    Formatter formatter) {
    if (format == nullptr) {
      errno = EINVAL;
      return -1;
    }
    if (dest == nullptr && dest_size == 0 && count == 0) {
      return 0;
    }
    if (dest == nullptr || dest_size == 0) {
      errno = EINVAL;
      return -1;
    }
    const bool counted    = dest_size > count;
    const size_t limit    = counted ? count : dest_size - 1;
    const int saved_errno = errno;
    const int written     = formatter(dest, limit, format, arguments);
    if (written >= 0 && static_cast<size_t>(written) <= limit) {
      dest[written] = 0;
      return written;
    }
    errno = saved_errno;
    if (counted) {
      dest[count] = 0;
    } else if (count == _TRUNCATE) {
      dest[dest_size - 1] = 0;
    } else {
      dest[0] = 0;
      errno   = ERANGE;
    }
    return -1;
  }

  // The body of the ones that write to a stream. The real functions check
  // the stream and the format, and so does this; the formatting is the
  // runtime's.
  template <typename Char, typename Formatter>
  int FormatToStream(FILE* stream, const Char* format, va_list arguments, Formatter formatter) {
    if (stream == nullptr || format == nullptr) {
      errno = EINVAL;
      return -1;
    }
    return formatter(stream, format, arguments);
  }

} // namespace

namespace winwrap {
  namespace crt_fallback {

    // The count of characters written, without the terminator, or -1.
    //
    // The fallback is _vsnwprintf, which every msvcrt.dll has and which formats
    // exactly as the real function does, since it is the same runtime. What
    // _vsnwprintf does not do is terminate when the output fills the buffer, or
    // say why it failed, so both are settled here: anything that does not leave
    // room for the terminator empties the buffer and is ERANGE.
    //
    // One check of the real function is not made. It refuses %n, which writes
    // through a pointer taken from the arguments; _vsnwprintf honours it. See
    // INCOMPLETE_FUNCS.md.
    int vswprintf_s(wchar_t* dest, size_t dest_size, const wchar_t* format, va_list arguments) {
      if (format == nullptr || dest == nullptr || dest_size == 0) {
        errno = EINVAL;
        return -1;
      }
      const int written = ::_vsnwprintf(dest, dest_size, format, arguments);
      if (written < 0 || static_cast<size_t>(written) >= dest_size) {
        dest[0] = 0;
        errno   = ERANGE;
        return -1;
      }
      return written;
    }

    int _vsnprintf_s(char* dest,
                     size_t dest_size,
                     size_t count,
                     const char* format,
                     va_list arguments) {
      // Called from a lambda, here and below, and not handed over by name:
      // the headers of some MinGW declare these in ways a function pointer
      // cannot be deduced from, and GCC has crashed trying.
      return FormatCounted(dest, dest_size, count, format, arguments,
                           [](char* to, size_t limit, const char* text, va_list values) {
                             return ::_vsnprintf(to, limit, text, values);
                           });
    }
    int _vsnwprintf_s(wchar_t* dest,
                      size_t dest_size,
                      size_t count,
                      const wchar_t* format,
                      va_list arguments) {
      return FormatCounted(dest, dest_size, count, format, arguments,
                           [](wchar_t* to, size_t limit, const wchar_t* text, va_list values) {
                             return ::_vsnwprintf(to, limit, text, values);
                           });
    }

    // __ms_vfprintf and __ms_vfwprintf are msvcrt.dll's vfprintf and
    // vfwprintf by the names MinGW keeps for them. The plain names can be
    // MinGW's own implementations, which read some formats differently.
    int vfprintf_s(FILE* stream, const char* format, va_list arguments) {
      return FormatToStream(stream, format, arguments,
                            [](FILE* to, const char* text, va_list values) {
                              return ::__ms_vfprintf(to, text, values);
                            });
    }
    int vfwprintf_s(FILE* stream, const wchar_t* format, va_list arguments) {
      return FormatToStream(stream, format, arguments,
                            [](FILE* to, const wchar_t* text, va_list values) {
                              return ::__ms_vfwprintf(to, text, values);
                            });
    }

  } // namespace crt_fallback
} // namespace winwrap

// --- What the import slots point at ----------------------------------------

extern "C" {

int __cdecl ww_vswprintf_s(wchar_t* dest,
                           size_t dest_size,
                           const wchar_t* format,
                           va_list arguments) {
  if (const auto system_fn = WW_TRYCRT(vswprintf_s)) {
    return system_fn(dest, dest_size, format, arguments);
  }
  return ::winwrap::crt_fallback::vswprintf_s(dest, dest_size, format, arguments);
}

// Through ww_vswprintf_s on every Windows, which is the system's vswprintf_s
// where there is one: a variable argument list cannot be handed on to another
// variadic function, only to its va_list form.
int __cdecl ww_swprintf_s(wchar_t* dest, size_t dest_size, const wchar_t* format, ...) {
  va_list arguments;
  va_start(arguments, format);
  const int written = ww_vswprintf_s(dest, dest_size, format, arguments);
  va_end(arguments);
  return written;
}

int __cdecl ww__vsnprintf_s(char* dest,
                            size_t dest_size,
                            size_t count,
                            const char* format,
                            va_list arguments) {
  if (const auto system_fn = WW_TRYCRT(_vsnprintf_s)) {
    return system_fn(dest, dest_size, count, format, arguments);
  }
  return ::winwrap::crt_fallback::_vsnprintf_s(dest, dest_size, count, format, arguments);
}

int __cdecl ww__vsnwprintf_s(wchar_t* dest,
                             size_t dest_size,
                             size_t count,
                             const wchar_t* format,
                             va_list arguments) {
  if (const auto system_fn = WW_TRYCRT(_vsnwprintf_s)) {
    return system_fn(dest, dest_size, count, format, arguments);
  }
  return ::winwrap::crt_fallback::_vsnwprintf_s(dest, dest_size, count, format, arguments);
}

// The same function under the name without the underscore.
int __cdecl ww_vsnprintf_s(char* dest,
                           size_t dest_size,
                           size_t count,
                           const char* format,
                           va_list arguments) {
  return ww__vsnprintf_s(dest, dest_size, count, format, arguments);
}

// Through the va_list forms, for the reason given at ww_swprintf_s.
int __cdecl ww__snprintf_s(char* dest, size_t dest_size, size_t count, const char* format, ...) {
  va_list arguments;
  va_start(arguments, format);
  const int written = ww__vsnprintf_s(dest, dest_size, count, format, arguments);
  va_end(arguments);
  return written;
}

int __cdecl ww__snwprintf_s(wchar_t* dest,
                            size_t dest_size,
                            size_t count,
                            const wchar_t* format,
                            ...) {
  va_list arguments;
  va_start(arguments, format);
  const int written = ww__vsnwprintf_s(dest, dest_size, count, format, arguments);
  va_end(arguments);
  return written;
}

int __cdecl ww_vfprintf_s(FILE* stream, const char* format, va_list arguments) {
  if (const auto system_fn = WW_TRYCRT(vfprintf_s)) {
    return system_fn(stream, format, arguments);
  }
  return ::winwrap::crt_fallback::vfprintf_s(stream, format, arguments);
}

int __cdecl ww_vfwprintf_s(FILE* stream, const wchar_t* format, va_list arguments) {
  if (const auto system_fn = WW_TRYCRT(vfwprintf_s)) {
    return system_fn(stream, format, arguments);
  }
  return ::winwrap::crt_fallback::vfwprintf_s(stream, format, arguments);
}

// The rest are those two with stdout filled in, or a variable argument list
// turned into a va_list, or both.
int __cdecl ww_vprintf_s(const char* format, va_list arguments) {
  return ww_vfprintf_s(stdout, format, arguments);
}

int __cdecl ww_vwprintf_s(const wchar_t* format, va_list arguments) {
  return ww_vfwprintf_s(stdout, format, arguments);
}

int __cdecl ww_fprintf_s(FILE* stream, const char* format, ...) {
  va_list arguments;
  va_start(arguments, format);
  const int written = ww_vfprintf_s(stream, format, arguments);
  va_end(arguments);
  return written;
}

int __cdecl ww_printf_s(const char* format, ...) {
  va_list arguments;
  va_start(arguments, format);
  const int written = ww_vfprintf_s(stdout, format, arguments);
  va_end(arguments);
  return written;
}

int __cdecl ww_fwprintf_s(FILE* stream, const wchar_t* format, ...) {
  va_list arguments;
  va_start(arguments, format);
  const int written = ww_vfwprintf_s(stream, format, arguments);
  va_end(arguments);
  return written;
}

int __cdecl ww_wprintf_s(const wchar_t* format, ...) {
  va_list arguments;
  va_start(arguments, format);
  const int written = ww_vfwprintf_s(stdout, format, arguments);
  va_end(arguments);
  return written;
}

} // extern "C"

#endif // defined(WINWRAP_CRT_THUNKS)
