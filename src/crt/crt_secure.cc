// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// The secure string functions of msvcrt.dll, for the Windows whose msvcrt.dll
// has none: XP and Server 2003. crt_secure.h says which build this is for.
//
// Each function hands over to msvcrt.dll's own where there is one, as every
// shim in winwrap does. The fallbacks are the algorithms of Microsoft's C
// runtime, loop for loop, because the corners are what callers depend on:
// what is left in the destination after a failure, which of EINVAL and
// ERANGE comes back, and that a count of _TRUNCATE turns "does not fit" from
// an error into a shortened copy and STRUNCATE.
//
// === The one difference: no invalid parameter handler ===
//
// Where the real functions find a null pointer or a destination that is too
// small, they call the invalid parameter handler before returning. A program
// that has not installed one of its own is ended there, on purpose. XP's
// msvcrt.dll has no handler to call: _set_invalid_parameter_handler arrived
// together with these functions.
//
// The fallbacks therefore do what the real ones do when a handler is
// installed and returns: empty the destination, set errno, and return the
// error code. Nothing is ever written past the destination either way. What
// differs is that a program with such a bug carries on with an empty string
// on XP where it would have stopped on Vista. See INCOMPLETE_FUNCS.md.

#include "crt_secure.h"

#if defined(WINWRAP_CRT_THUNKS)

 #include <stdio.h>
 #include <wchar.h>

 #include "../dispatch.h"

namespace {

  // msvcrt.dll's `name`, typed from the shim, or nullptr on a Windows whose
  // msvcrt.dll does not export it. WW_TRYFUNC with the module filled in.
 #define WW_TRYCRT(name) WW_TRYFUNC(::winwrap::Module::hMsvcrt, name)

  // What the runtime's _RESET_STRING does in a release build.
  template <typename Char>
  void ResetString(Char* dest, size_t dest_size) {
    if (dest != nullptr && dest_size > 0) {
      dest[0] = 0;
    }
  }

  // Stands where the real function calls the invalid parameter handler; see
  // the top of this file.
  errno_t Fail(errno_t code) {
    errno = code;
    return code;
  }

  // tcscpy_s.inl.
  template <typename Char>
  errno_t Copy(Char* dest, size_t dest_size, const Char* src) {
    if (dest == nullptr || dest_size == 0) {
      return Fail(EINVAL);
    }
    if (src == nullptr) {
      ResetString(dest, dest_size);
      return Fail(EINVAL);
    }
    Char* p          = dest;
    size_t available = dest_size;
    while ((*p++ = *src++) != 0 && --available > 0) {}
    if (available == 0) {
      ResetString(dest, dest_size);
      return Fail(ERANGE);
    }
    return 0;
  }

  // How strncpy_s and strncat_s end, once their loops have run with
  // `available` characters of the destination left: the terminator fitted,
  // or the copy is cut short for _TRUNCATE, or it is an error.
  template <typename Char>
  errno_t FinishCounted(Char* dest, size_t dest_size, size_t available, size_t count) {
    if (available == 0) {
      if (count == _TRUNCATE) {
        // As much as fits, terminated. Not an error, and errno is left alone.
        dest[dest_size - 1] = 0;
        return STRUNCATE;
      }
      ResetString(dest, dest_size);
      return Fail(ERANGE);
    }
    return 0;
  }

  // tcsncpy_s.inl.
  template <typename Char>
  errno_t CopyN(Char* dest, size_t dest_size, const Char* src, size_t count) {
    if (count == 0 && dest == nullptr && dest_size == 0) {
      // Nothing to copy and nowhere to put it is allowed.
      return 0;
    }
    if (dest == nullptr || dest_size == 0) {
      return Fail(EINVAL);
    }
    if (count == 0) {
      // src is not looked at, and may be null.
      dest[0] = 0;
      return 0;
    }
    if (src == nullptr) {
      ResetString(dest, dest_size);
      return Fail(EINVAL);
    }
    Char* p          = dest;
    size_t available = dest_size;
    size_t remaining = count;
    if (count == _TRUNCATE) {
      while ((*p++ = *src++) != 0 && --available > 0) {}
    } else {
      while ((*p++ = *src++) != 0 && --available > 0 && --remaining > 0) {}
      if (remaining == 0) {
        *p = 0;
      }
    }
    return FinishCounted(dest, dest_size, available, count);
  }

  // The end of the string already in `dest`, for the two that append. Null
  // if there is no terminator inside dest_size, which the real functions
  // treat as a bad destination: EINVAL, not ERANGE.
  template <typename Char>
  Char* FindEnd(Char* dest, size_t dest_size, size_t* available) {
    Char* p    = dest;
    *available = dest_size;
    while (*available > 0 && *p != 0) {
      p++;
      (*available)--;
    }
    return *available == 0 ? nullptr : p;
  }

  // tcscat_s.inl.
  template <typename Char>
  errno_t Append(Char* dest, size_t dest_size, const Char* src) {
    if (dest == nullptr || dest_size == 0) {
      return Fail(EINVAL);
    }
    if (src == nullptr) {
      ResetString(dest, dest_size);
      return Fail(EINVAL);
    }
    size_t available = 0;
    Char* p          = FindEnd(dest, dest_size, &available);
    if (p == nullptr) {
      ResetString(dest, dest_size);
      return Fail(EINVAL);
    }
    while ((*p++ = *src++) != 0 && --available > 0) {}
    if (available == 0) {
      ResetString(dest, dest_size);
      return Fail(ERANGE);
    }
    return 0;
  }

  // tcsncat_s.inl.
  template <typename Char>
  errno_t AppendN(Char* dest, size_t dest_size, const Char* src, size_t count) {
    if (count == 0 && dest == nullptr && dest_size == 0) {
      return 0;
    }
    if (dest == nullptr || dest_size == 0) {
      return Fail(EINVAL);
    }
    if (count != 0 && src == nullptr) {
      ResetString(dest, dest_size);
      return Fail(EINVAL);
    }
    size_t available = 0;
    Char* p          = FindEnd(dest, dest_size, &available);
    if (p == nullptr) {
      ResetString(dest, dest_size);
      return Fail(EINVAL);
    }
    size_t remaining = count;
    if (count == _TRUNCATE) {
      while ((*p++ = *src++) != 0 && --available > 0) {}
    } else {
      // With a count of zero this is never entered, and src, which may then
      // be null, is not read.
      while (remaining > 0 && (*p++ = *src++) != 0 && --available > 0) {
        remaining--;
      }
      if (remaining == 0) {
        *p = 0;
      }
    }
    return FinishCounted(dest, dest_size, available, count);
  }

  // One piece of a path into its buffer, for _wsplitpath_s. False if it does
  // not fit; a null buffer means the caller does not want the piece.
  bool CopyPiece(wchar_t* dest, size_t dest_size, const wchar_t* from, size_t length) {
    if (dest == nullptr) {
      return true;
    }
    if (dest_size <= length) {
      return false;
    }
    for (size_t i = 0; i < length; ++i) {
      dest[i] = from[i];
    }
    dest[length] = 0;
    return true;
  }

} // namespace

namespace winwrap {
  namespace crt_fallback {

    errno_t strcpy_s(char* dest, size_t dest_size, const char* src) {
      return Copy(dest, dest_size, src);
    }

    errno_t wcscpy_s(wchar_t* dest, size_t dest_size, const wchar_t* src) {
      return Copy(dest, dest_size, src);
    }

    errno_t strncpy_s(char* dest, size_t dest_size, const char* src, size_t count) {
      return CopyN(dest, dest_size, src, count);
    }

    errno_t wcsncpy_s(wchar_t* dest, size_t dest_size, const wchar_t* src, size_t count) {
      return CopyN(dest, dest_size, src, count);
    }

    errno_t strcat_s(char* dest, size_t dest_size, const char* src) {
      return Append(dest, dest_size, src);
    }

    errno_t wcscat_s(wchar_t* dest, size_t dest_size, const wchar_t* src) {
      return Append(dest, dest_size, src);
    }

    errno_t strncat_s(char* dest, size_t dest_size, const char* src, size_t count) {
      return AppendN(dest, dest_size, src, count);
    }

    errno_t wcsncat_s(wchar_t* dest, size_t dest_size, const wchar_t* src, size_t count) {
      return AppendN(dest, dest_size, src, count);
    }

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

    // tsplitpath_s.inl, the wide form. Every piece is optional, as a null buffer
    // with a size of zero; one without the other is EINVAL. A piece that does not
    // fit is ERANGE, and either failure leaves all four buffers empty.
    errno_t _wsplitpath_s(const wchar_t* path,
                          wchar_t* drive,
                          size_t drive_size,
                          wchar_t* dir,
                          size_t dir_size,
                          wchar_t* fname,
                          size_t fname_size,
                          wchar_t* ext,
                          size_t ext_size) {
      errno_t result = EINVAL;
      do {
        if (path == nullptr || (drive == nullptr) != (drive_size == 0) ||
            (dir == nullptr) != (dir_size == 0) || (fname == nullptr) != (fname_size == 0) ||
            (ext == nullptr) != (ext_size == 0)) {
          break;
        }
        result = ERANGE;

        // A drive is one character and a colon, and nothing longer: the colon is
        // looked for in the second position only.
        if (path[0] != 0 && path[1] == L':') {
          // Not "does it fit": the real function wants room for _MAX_DRIVE.
          if (drive != nullptr && drive_size < _MAX_DRIVE) {
            break;
          }
          CopyPiece(drive, drive_size, path, _MAX_DRIVE - 1);
          path += _MAX_DRIVE - 1;
        } else {
          ResetString(drive, drive_size);
        }

        // The directory ends at the last slash of either kind, and includes it.
        // The extension starts at the last dot, if that is after the last slash.
        const wchar_t* after_last_slash = nullptr;
        const wchar_t* last_dot         = nullptr;
        const wchar_t* end              = path;
        for (; *end != 0; ++end) {
          if (*end == L'/' || *end == L'\\') {
            after_last_slash = end + 1;
          } else if (*end == L'.') {
            last_dot = end;
          }
        }

        if (after_last_slash != nullptr) {
          if (!CopyPiece(dir, dir_size, path, static_cast<size_t>(after_last_slash - path))) {
            break;
          }
          path = after_last_slash;
        } else {
          ResetString(dir, dir_size);
        }

        if (last_dot != nullptr && last_dot >= path) {
          if (!CopyPiece(fname, fname_size, path, static_cast<size_t>(last_dot - path)) ||
              !CopyPiece(ext, ext_size, last_dot, static_cast<size_t>(end - last_dot))) {
            break;
          }
        } else {
          if (!CopyPiece(fname, fname_size, path, static_cast<size_t>(end - path))) {
            break;
          }
          ResetString(ext, ext_size);
        }
        return 0;
      } while (false);

      ResetString(drive, drive_size);
      ResetString(dir, dir_size);
      ResetString(fname, fname_size);
      ResetString(ext, ext_size);
      return Fail(result);
    }

  } // namespace crt_fallback
} // namespace winwrap

// --- What the import slots point at ----------------------------------------

extern "C" {

errno_t __cdecl ww_strcpy_s(char* dest, size_t dest_size, const char* src) {
  if (const auto system_fn = WW_TRYCRT(strcpy_s)) {
    return system_fn(dest, dest_size, src);
  }
  return ::winwrap::crt_fallback::strcpy_s(dest, dest_size, src);
}

errno_t __cdecl ww_wcscpy_s(wchar_t* dest, size_t dest_size, const wchar_t* src) {
  if (const auto system_fn = WW_TRYCRT(wcscpy_s)) {
    return system_fn(dest, dest_size, src);
  }
  return ::winwrap::crt_fallback::wcscpy_s(dest, dest_size, src);
}

errno_t __cdecl ww_strncpy_s(char* dest, size_t dest_size, const char* src, size_t count) {
  if (const auto system_fn = WW_TRYCRT(strncpy_s)) {
    return system_fn(dest, dest_size, src, count);
  }
  return ::winwrap::crt_fallback::strncpy_s(dest, dest_size, src, count);
}

errno_t __cdecl ww_wcsncpy_s(wchar_t* dest, size_t dest_size, const wchar_t* src, size_t count) {
  if (const auto system_fn = WW_TRYCRT(wcsncpy_s)) {
    return system_fn(dest, dest_size, src, count);
  }
  return ::winwrap::crt_fallback::wcsncpy_s(dest, dest_size, src, count);
}

errno_t __cdecl ww_strcat_s(char* dest, size_t dest_size, const char* src) {
  if (const auto system_fn = WW_TRYCRT(strcat_s)) {
    return system_fn(dest, dest_size, src);
  }
  return ::winwrap::crt_fallback::strcat_s(dest, dest_size, src);
}

errno_t __cdecl ww_wcscat_s(wchar_t* dest, size_t dest_size, const wchar_t* src) {
  if (const auto system_fn = WW_TRYCRT(wcscat_s)) {
    return system_fn(dest, dest_size, src);
  }
  return ::winwrap::crt_fallback::wcscat_s(dest, dest_size, src);
}

errno_t __cdecl ww_strncat_s(char* dest, size_t dest_size, const char* src, size_t count) {
  if (const auto system_fn = WW_TRYCRT(strncat_s)) {
    return system_fn(dest, dest_size, src, count);
  }
  return ::winwrap::crt_fallback::strncat_s(dest, dest_size, src, count);
}

errno_t __cdecl ww_wcsncat_s(wchar_t* dest, size_t dest_size, const wchar_t* src, size_t count) {
  if (const auto system_fn = WW_TRYCRT(wcsncat_s)) {
    return system_fn(dest, dest_size, src, count);
  }
  return ::winwrap::crt_fallback::wcsncat_s(dest, dest_size, src, count);
}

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

errno_t __cdecl ww__wsplitpath_s(const wchar_t* path,
                                 wchar_t* drive,
                                 size_t drive_size,
                                 wchar_t* dir,
                                 size_t dir_size,
                                 wchar_t* fname,
                                 size_t fname_size,
                                 wchar_t* ext,
                                 size_t ext_size) {
  if (const auto system_fn = WW_TRYCRT(_wsplitpath_s)) {
    return system_fn(path, drive, drive_size, dir, dir_size, fname, fname_size, ext, ext_size);
  }
  return ::winwrap::crt_fallback::_wsplitpath_s(path, drive, drive_size, dir, dir_size, fname,
                                                fname_size, ext, ext_size);
}

} // extern "C"

#endif // defined(WINWRAP_CRT_THUNKS)
