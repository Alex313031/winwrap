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

 #include <mbctype.h> // _ismbblead
 #include <share.h>   // _SH_DENYWR, _SH_DENYRW
 #include <stdio.h>
 #include <stdlib.h>
 #include <string.h>
 #include <wchar.h>

 #include "dispatch.h"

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

  // Whether a byte is the first of a two-byte character, in the code page
  // the runtime's multibyte functions are using. The narrow path functions
  // step over such a pair, so that a second byte which happens to be 0x5C
  // is not taken for a backslash. A wide character is never one.
  bool IsLeadByte(char c) {
    return ::_ismbblead(static_cast<unsigned char>(c)) != 0;
  }
  bool IsLeadByte(wchar_t) {
    return false;
  }

  // tsplitpath_s.inl. Every piece is optional, as a null buffer with a size
  // of zero; one without the other is EINVAL. A piece that does not fit is
  // ERANGE, and either failure leaves all four buffers empty.
  template <typename Char>
  bool CopyPieceOf(Char* dest, size_t dest_size, const Char* from, size_t length) {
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

  template <typename Char>
  errno_t SplitPath(const Char* path,
                    Char* drive,
                    size_t drive_size,
                    Char* dir,
                    size_t dir_size,
                    Char* fname,
                    size_t fname_size,
                    Char* ext,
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
      if (path[0] != 0 && path[1] == ':') {
        // Not "does it fit": the real function wants room for _MAX_DRIVE.
        if (drive != nullptr && drive_size < _MAX_DRIVE) {
          break;
        }
        CopyPieceOf(drive, drive_size, path, _MAX_DRIVE - 1);
        path += _MAX_DRIVE - 1;
      } else {
        ResetString(drive, drive_size);
      }

      // The directory ends at the last slash of either kind, and includes it.
      // The extension starts at the last dot, if that is after the last slash.
      const Char* after_last_slash = nullptr;
      const Char* last_dot         = nullptr;
      const Char* end              = path;
      for (; *end != 0; ++end) {
        if (IsLeadByte(*end)) {
          if (end[1] != 0) {
            ++end;
          }
        } else if (*end == '/' || *end == '\\') {
          after_last_slash = end + 1;
        } else if (*end == '.') {
          last_dot = end;
        }
      }

      if (after_last_slash != nullptr) {
        if (!CopyPieceOf(dir, dir_size, path, static_cast<size_t>(after_last_slash - path))) {
          break;
        }
        path = after_last_slash;
      } else {
        ResetString(dir, dir_size);
      }

      if (last_dot != nullptr && last_dot >= path) {
        if (!CopyPieceOf(fname, fname_size, path, static_cast<size_t>(last_dot - path)) ||
            !CopyPieceOf(ext, ext_size, last_dot, static_cast<size_t>(end - last_dot))) {
          break;
        }
      } else {
        if (!CopyPieceOf(fname, fname_size, path, static_cast<size_t>(end - path))) {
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

  // tmakepath_s.inl. Any piece may be null or empty. The drive gives its
  // first character and gets a colon; the directory gets a backslash if it
  // does not end in a slash of either kind; the extension gets a dot if it
  // does not start with one. A path that does not fit is ERANGE and leaves
  // the buffer empty.
  template <typename Char>
  errno_t MakePath(Char* path,
                   size_t path_size,
                   const Char* drive,
                   const Char* dir,
                   const Char* fname,
                   const Char* ext) {
    if (path == nullptr || path_size == 0) {
      return Fail(EINVAL);
    }
    size_t written = 0;
    Char* out      = path;
    do {
      if (drive != nullptr && *drive != 0) {
        written += 2;
        if (written >= path_size) {
          break;
        }
        *out++ = *drive;
        *out++ = ':';
      }

      bool overflowed = false;
      if (dir != nullptr && *dir != 0) {
        // Whether the last character, and not merely the last byte, is a
        // slash.
        bool ends_in_slash = false;
        for (const Char* p = dir; *p != 0 && !overflowed; ++p) {
          const bool pair = IsLeadByte(*p) && p[1] != 0;
          for (int i = 0; i < (pair ? 2 : 1); ++i) {
            if (++written >= path_size) {
              overflowed = true;
              break;
            }
            *out++ = p[i];
          }
          ends_in_slash = !pair && (*p == '/' || *p == '\\');
          if (pair) {
            ++p;
          }
        }
        if (!overflowed && !ends_in_slash) {
          if (++written >= path_size) {
            overflowed = true;
          } else {
            *out++ = '\\';
          }
        }
      }

      for (const Char* p = fname; !overflowed && p != nullptr && *p != 0; ++p) {
        if (++written >= path_size) {
          overflowed = true;
        } else {
          *out++ = *p;
        }
      }

      if (!overflowed && ext != nullptr) {
        if (*ext != 0 && *ext != '.') {
          if (++written >= path_size) {
            overflowed = true;
          } else {
            *out++ = '.';
          }
        }
        for (const Char* p = ext; !overflowed && *p != 0; ++p) {
          if (++written >= path_size) {
            overflowed = true;
          } else {
            *out++ = *p;
          }
        }
      }

      if (overflowed || ++written > path_size) {
        break;
      }
      *out = 0;
      return 0;
    } while (false);

    ResetString(path, path_size);
    return Fail(ERANGE);
  }

  // xtoa.c. `magnitude` is the value as the digits are to show it, and
  // `negative` whether a minus sign goes in front, which only a signed
  // function asks for and only in base ten: in any other base a negative
  // number is written as the unsigned number with the same bits.
  template <typename Char>
  errno_t ToString(unsigned long long magnitude,
                   bool negative,
                   Char* dest,
                   size_t dest_size,
                   int radix) {
    if (dest == nullptr || dest_size == 0) {
      return Fail(EINVAL);
    }
    dest[0] = 0;
    if (dest_size <= static_cast<size_t>(negative ? 2 : 1)) {
      return Fail(ERANGE);
    }
    if (radix < 2 || radix > 36) {
      return Fail(EINVAL);
    }
    Char* p       = dest;
    size_t length = 0;
    if (negative) {
      *p++ = '-';
      ++length;
    }
    Char* first = p;
    do {
      const unsigned digit = static_cast<unsigned>(magnitude % static_cast<unsigned>(radix));
      magnitude /= static_cast<unsigned>(radix);
      *p++ = static_cast<Char>(digit > 9 ? 'a' + (digit - 10) : '0' + digit);
      ++length;
    } while (magnitude > 0 && length < dest_size);
    if (length >= dest_size) {
      dest[0] = 0;
      return Fail(ERANGE);
    }
    // The digits came out last first.
    *p-- = 0;
    while (first < p) {
      const Char swapped = *p;
      *p--               = *first;
      *first++           = swapped;
    }
    return 0;
  }

  // The two halves of what the signed functions hand ToString.
  template <typename Signed, typename Unsigned>
  unsigned long long Magnitude(Signed value, bool negative) {
    const Unsigned bits = static_cast<Unsigned>(value);
    return negative ? static_cast<Unsigned>(0 - bits) : bits;
  }

  // strlwr.c and its three relations. The string has to end inside the size
  // given, or it is EINVAL and emptied. The conversion itself is the
  // runtime's own, which every msvcrt.dll has, so the locale is honoured as
  // the real function honours it.
  template <typename Char>
  errno_t ChangeCase(Char* text, size_t size, Char*(__cdecl* convert)(Char*)) {
    if (text == nullptr) {
      return Fail(EINVAL);
    }
    size_t length = 0;
    while (length < size && text[length] != 0) {
      ++length;
    }
    if (length >= size) {
      ResetString(text, size);
      return Fail(EINVAL);
    }
    convert(text);
    return 0;
  }

  // fopen_s.c. The real function opens through _fsopen with _SH_SECURE,
  // which XP's _fsopen does not know. What it means is spelled out instead:
  // a file opened only for reading may be read by others at the same time,
  // and one opened for writing is shared with nobody.
  template <typename Char, typename Opener>
  errno_t OpenFile(FILE** file, const Char* name, const Char* mode, Opener opener) {
    if (file == nullptr) {
      return Fail(EINVAL);
    }
    *file = nullptr;
    if (name == nullptr || mode == nullptr || *mode == 0 || *name == 0) {
      return Fail(EINVAL);
    }
    bool read_only = mode[0] == 'r';
    for (const Char* p = mode; *p != 0; ++p) {
      if (*p == '+') {
        read_only = false;
      }
    }
    *file = opener(name, mode, read_only ? _SH_DENYWR : _SH_DENYRW);
    return *file != nullptr ? 0 : errno;
  }

  // putenv_s. The runtime's _putenv takes "name=value" as one string and
  // keeps a copy of its own, so the two are joined, handed over and let go
  // of. An empty value removes the variable, as it does for the real
  // function.
  template <typename Char, typename Setter>
  errno_t PutEnvironment(const Char* name, const Char* value, Setter setter) {
    if (name == nullptr || value == nullptr) {
      return Fail(EINVAL);
    }
    size_t name_length = 0, value_length = 0;
    while (name[name_length] != 0) {
      ++name_length;
    }
    while (value[value_length] != 0) {
      ++value_length;
    }
    Char* const joined =
        static_cast<Char*>(malloc((name_length + value_length + 2) * sizeof(Char)));
    if (joined == nullptr) {
      return Fail(ENOMEM);
    }
    memcpy(joined, name, name_length * sizeof(Char));
    joined[name_length] = '=';
    memcpy(joined + name_length + 1, value, (value_length + 1) * sizeof(Char));
    const int result = setter(joined);
    free(joined);
    // A name that is empty or has an equals sign in it.
    return result == 0 ? 0 : Fail(EINVAL);
  }

  // mbstowcs_s and wcstombs_s, which are one function with the types
  // exchanged, over the runtime's own mbstowcs or wcstombs. `count` is the
  // most characters to convert, and `converted` receives how many were
  // stored, terminator included. The destination may be null with a size of
  // zero, which asks only for that number.
  template <typename To, typename From, typename Converter>
  errno_t ConvertString(size_t* converted,
                        To* dest,
                        size_t dest_size,
                        const From* src,
                        size_t count,
                        Converter converter) {
    if ((dest == nullptr) != (dest_size == 0)) {
      return Fail(EINVAL);
    }
    ResetString(dest, dest_size);
    if (converted != nullptr) {
      *converted = 0;
    }
    if (src == nullptr) {
      return Fail(EINVAL);
    }
    const size_t limit = count > dest_size ? dest_size : count;
    if (limit > INT_MAX) {
      return Fail(EINVAL);
    }
    size_t stored = converter(dest, src, limit);
    if (stored == static_cast<size_t>(-1)) {
      // A character with no counterpart. The runtime has set errno, EILSEQ.
      ResetString(dest, dest_size);
      return errno;
    }
    ++stored; // The terminator.
    errno_t result = 0;
    if (dest != nullptr) {
      if (stored > dest_size) {
        if (count != _TRUNCATE) {
          ResetString(dest, dest_size);
          return Fail(ERANGE);
        }
        stored = dest_size;
        result = STRUNCATE;
      }
      dest[stored - 1] = 0;
    }
    if (converted != nullptr) {
      *converted = stored;
    }
    return result;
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

    errno_t _wsplitpath_s(const wchar_t* path,
                          wchar_t* drive,
                          size_t drive_size,
                          wchar_t* dir,
                          size_t dir_size,
                          wchar_t* fname,
                          size_t fname_size,
                          wchar_t* ext,
                          size_t ext_size) {
      return SplitPath(path, drive, drive_size, dir, dir_size, fname, fname_size, ext, ext_size);
    }

    errno_t _splitpath_s(const char* path,
                         char* drive,
                         size_t drive_size,
                         char* dir,
                         size_t dir_size,
                         char* fname,
                         size_t fname_size,
                         char* ext,
                         size_t ext_size) {
      return SplitPath(path, drive, drive_size, dir, dir_size, fname, fname_size, ext, ext_size);
    }

    errno_t _makepath_s(char* path,
                        size_t path_size,
                        const char* drive,
                        const char* dir,
                        const char* fname,
                        const char* ext) {
      return MakePath(path, path_size, drive, dir, fname, ext);
    }

    errno_t _wmakepath_s(wchar_t* path,
                         size_t path_size,
                         const wchar_t* drive,
                         const wchar_t* dir,
                         const wchar_t* fname,
                         const wchar_t* ext) {
      return MakePath(path, path_size, drive, dir, fname, ext);
    }

    // strtok_s.inl. Where strtok keeps its place in a hidden variable, this
    // keeps it in `*context`, which is all the difference there is. Bytes
    // are compared as bytes, as the real function compares them.
    char* strtok_s(char* text, const char* delimiters, char** context) {
      if (context == nullptr || delimiters == nullptr || (text == nullptr && *context == nullptr)) {
        errno = EINVAL;
        return nullptr;
      }
      if (text == nullptr) {
        text = *context;
      }
      const auto is_delimiter = [delimiters](char c) {
        for (const char* d = delimiters; *d != 0; ++d) {
          if (*d == c) {
            return true;
          }
        }
        return false;
      };
      while (*text != 0 && is_delimiter(*text)) {
        ++text;
      }
      char* const token = text;
      for (; *text != 0; ++text) {
        if (is_delimiter(*text)) {
          *text++ = 0;
          break;
        }
      }
      *context = text;
      return token == text ? nullptr : token;
    }

    errno_t _strlwr_s(char* text, size_t size) {
      return ChangeCase<char>(text, size, ::_strlwr);
    }
    errno_t _strupr_s(char* text, size_t size) {
      return ChangeCase<char>(text, size, ::_strupr);
    }
    errno_t _wcslwr_s(wchar_t* text, size_t size) {
      return ChangeCase<wchar_t>(text, size, ::_wcslwr);
    }
    errno_t _wcsupr_s(wchar_t* text, size_t size) {
      return ChangeCase<wchar_t>(text, size, ::_wcsupr);
    }

    errno_t _itoa_s(int value, char* dest, size_t dest_size, int radix) {
      const bool negative = radix == 10 && value < 0;
      return ToString(Magnitude<long, unsigned long>(value, negative), negative, dest, dest_size,
                      radix);
    }
    errno_t _itow_s(int value, wchar_t* dest, size_t dest_size, int radix) {
      const bool negative = radix == 10 && value < 0;
      return ToString(Magnitude<long, unsigned long>(value, negative), negative, dest, dest_size,
                      radix);
    }
    errno_t _ltoa_s(long value, char* dest, size_t dest_size, int radix) {
      const bool negative = radix == 10 && value < 0;
      return ToString(Magnitude<long, unsigned long>(value, negative), negative, dest, dest_size,
                      radix);
    }
    errno_t _ltow_s(long value, wchar_t* dest, size_t dest_size, int radix) {
      const bool negative = radix == 10 && value < 0;
      return ToString(Magnitude<long, unsigned long>(value, negative), negative, dest, dest_size,
                      radix);
    }
    errno_t _ultoa_s(unsigned long value, char* dest, size_t dest_size, int radix) {
      return ToString(value, false, dest, dest_size, radix);
    }
    errno_t _ultow_s(unsigned long value, wchar_t* dest, size_t dest_size, int radix) {
      return ToString(value, false, dest, dest_size, radix);
    }
    errno_t _i64toa_s(long long value, char* dest, size_t dest_size, int radix) {
      const bool negative = radix == 10 && value < 0;
      return ToString(Magnitude<long long, unsigned long long>(value, negative), negative, dest,
                      dest_size, radix);
    }
    errno_t _i64tow_s(long long value, wchar_t* dest, size_t dest_size, int radix) {
      const bool negative = radix == 10 && value < 0;
      return ToString(Magnitude<long long, unsigned long long>(value, negative), negative, dest,
                      dest_size, radix);
    }
    errno_t _ui64toa_s(unsigned long long value, char* dest, size_t dest_size, int radix) {
      return ToString(value, false, dest, dest_size, radix);
    }
    errno_t _ui64tow_s(unsigned long long value, wchar_t* dest, size_t dest_size, int radix) {
      return ToString(value, false, dest, dest_size, radix);
    }

    // freopen_s. XP's runtime has freopen and nothing that takes a sharing
    // mode with it, so the file is reopened shared, where the real function
    // would have opened it as fopen_s does.
    errno_t freopen_s(FILE** file, const char* name, const char* mode, FILE* stream) {
      if (file == nullptr) {
        return Fail(EINVAL);
      }
      *file = nullptr;
      if (name == nullptr || mode == nullptr || stream == nullptr || *name == 0) {
        return Fail(EINVAL);
      }
      *file = ::freopen(name, mode, stream);
      return *file != nullptr ? 0 : errno;
    }
    errno_t _wfreopen_s(FILE** file, const wchar_t* name, const wchar_t* mode, FILE* stream) {
      if (file == nullptr) {
        return Fail(EINVAL);
      }
      *file = nullptr;
      if (name == nullptr || mode == nullptr || stream == nullptr || *name == 0) {
        return Fail(EINVAL);
      }
      *file = ::_wfreopen(name, mode, stream);
      return *file != nullptr ? 0 : errno;
    }

    errno_t _putenv_s(const char* name, const char* value) {
      return PutEnvironment(name, value, ::_putenv);
    }
    errno_t _wputenv_s(const wchar_t* name, const wchar_t* value) {
      return PutEnvironment(name, value, ::_wputenv);
    }

    // getenv_s.c, the wide form. `needed` receives the size the value takes
    // with its terminator, or zero if there is no such variable, which is
    // not an error. A buffer too small for it is ERANGE, with the size still
    // reported, so that a caller can ask and then allocate.
    errno_t _wgetenv_s(size_t* needed, wchar_t* dest, size_t dest_size, const wchar_t* name) {
      if (needed == nullptr) {
        return Fail(EINVAL);
      }
      *needed = 0;
      if ((dest == nullptr) != (dest_size == 0)) {
        return Fail(EINVAL);
      }
      ResetString(dest, dest_size);
      if (name == nullptr) {
        return Fail(EINVAL);
      }
      const wchar_t* const value = ::_wgetenv(name);
      if (value == nullptr) {
        return 0;
      }
      *needed = wcslen(value) + 1;
      if (dest_size == 0) {
        // Asked only for the size.
        return 0;
      }
      if (*needed > dest_size) {
        return ERANGE;
      }
      return Copy(dest, dest_size, value);
    }

    // qsort_s: qsort with a pointer of the caller's handed to every
    // comparison. The runtime's qsort has no room for one, so this sorts by
    // itself, as a heap sort: in place, no recursion, and the same order of
    // work whatever the input. Elements that compare equal may change places,
    // as they may with the real function.
    void qsort_s(void* base,
                 size_t count,
                 size_t width,
                 int(__cdecl* compare)(void*, const void*, const void*),
                 void* context) {
      if ((base == nullptr && count != 0) || width == 0 || compare == nullptr) {
        errno = EINVAL;
        return;
      }
      if (count < 2) {
        return;
      }
      char* const first = static_cast<char*>(base);
      const auto at     = [first, width](size_t index) { return first + index * width; };
      const auto swap   = [width](char* a, char* b) {
        for (size_t i = 0; i < width; ++i) {
          const char held = a[i];
          a[i]            = b[i];
          b[i]            = held;
        }
      };
      // Moves the element at `root` down until neither child is larger.
      const auto sift = [&](size_t root, size_t end) {
        for (;;) {
          size_t child = 2 * root + 1;
          if (child >= end) {
            return;
          }
          if (child + 1 < end && compare(context, at(child), at(child + 1)) < 0) {
            ++child;
          }
          if (compare(context, at(root), at(child)) >= 0) {
            return;
          }
          swap(at(root), at(child));
          root = child;
        }
      };
      for (size_t start = count / 2; start-- > 0;) {
        sift(start, count);
      }
      for (size_t end = count - 1; end > 0; --end) {
        swap(at(0), at(end));
        sift(0, end);
      }
    }

    // bsearch_s, by the runtime's own loop, so that among elements that
    // compare equal to the key the same one is found.
    void* bsearch_s(const void* key,
                    const void* base,
                    size_t count,
                    size_t width,
                    int(__cdecl* compare)(void*, const void*, const void*),
                    void* context) {
      if ((base == nullptr && count != 0) || width == 0 || compare == nullptr) {
        errno = EINVAL;
        return nullptr;
      }
      if (count == 0) {
        return nullptr;
      }
      const char* low  = static_cast<const char*>(base);
      const char* high = low + (count - 1) * width;
      while (low <= high) {
        const size_t half = count / 2;
        if (half != 0) {
          const char* const middle = low + ((count & 1) != 0 ? half : half - 1) * width;
          const int order          = compare(context, key, middle);
          if (order == 0) {
            return const_cast<char*>(middle);
          }
          if (order < 0) {
            high  = middle - width;
            count = (count & 1) != 0 ? half : half - 1;
          } else {
            low   = middle + width;
            count = half;
          }
        } else if (count != 0) {
          return compare(context, key, low) != 0 ? nullptr : const_cast<char*>(low);
        } else {
          break;
        }
      }
      return nullptr;
    }

    errno_t fopen_s(FILE** file, const char* name, const char* mode) {
      return OpenFile(file, name, mode, ::_fsopen);
    }
    errno_t _wfopen_s(FILE** file, const wchar_t* name, const wchar_t* mode) {
      return OpenFile(file, name, mode, ::_wfsopen);
    }

    errno_t mbstowcs_s(size_t* converted,
                       wchar_t* dest,
                       size_t dest_size,
                       const char* src,
                       size_t count) {
      return ConvertString(converted, dest, dest_size, src, count, ::mbstowcs);
    }
    errno_t wcstombs_s(size_t* converted,
                       char* dest,
                       size_t dest_size,
                       const wchar_t* src,
                       size_t count) {
      return ConvertString(converted, dest, dest_size, src, count, ::wcstombs);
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

errno_t __cdecl ww__splitpath_s(const char* path,
                                char* drive,
                                size_t drive_size,
                                char* dir,
                                size_t dir_size,
                                char* fname,
                                size_t fname_size,
                                char* ext,
                                size_t ext_size) {
  if (const auto system_fn = WW_TRYCRT(_splitpath_s)) {
    return system_fn(path, drive, drive_size, dir, dir_size, fname, fname_size, ext, ext_size);
  }
  return ::winwrap::crt_fallback::_splitpath_s(path, drive, drive_size, dir, dir_size, fname,
                                               fname_size, ext, ext_size);
}

errno_t __cdecl ww__makepath_s(char* path,
                               size_t path_size,
                               const char* drive,
                               const char* dir,
                               const char* fname,
                               const char* ext) {
  if (const auto system_fn = WW_TRYCRT(_makepath_s)) {
    return system_fn(path, path_size, drive, dir, fname, ext);
  }
  return ::winwrap::crt_fallback::_makepath_s(path, path_size, drive, dir, fname, ext);
}

errno_t __cdecl ww__wmakepath_s(wchar_t* path,
                                size_t path_size,
                                const wchar_t* drive,
                                const wchar_t* dir,
                                const wchar_t* fname,
                                const wchar_t* ext) {
  if (const auto system_fn = WW_TRYCRT(_wmakepath_s)) {
    return system_fn(path, path_size, drive, dir, fname, ext);
  }
  return ::winwrap::crt_fallback::_wmakepath_s(path, path_size, drive, dir, fname, ext);
}

char* __cdecl ww_strtok_s(char* text, const char* delimiters, char** context) {
  if (const auto system_fn = WW_TRYCRT(strtok_s)) {
    return system_fn(text, delimiters, context);
  }
  return ::winwrap::crt_fallback::strtok_s(text, delimiters, context);
}

errno_t __cdecl ww__strlwr_s(char* text, size_t size) {
  if (const auto system_fn = WW_TRYCRT(_strlwr_s)) {
    return system_fn(text, size);
  }
  return ::winwrap::crt_fallback::_strlwr_s(text, size);
}

errno_t __cdecl ww__strupr_s(char* text, size_t size) {
  if (const auto system_fn = WW_TRYCRT(_strupr_s)) {
    return system_fn(text, size);
  }
  return ::winwrap::crt_fallback::_strupr_s(text, size);
}

errno_t __cdecl ww__wcslwr_s(wchar_t* text, size_t size) {
  if (const auto system_fn = WW_TRYCRT(_wcslwr_s)) {
    return system_fn(text, size);
  }
  return ::winwrap::crt_fallback::_wcslwr_s(text, size);
}

errno_t __cdecl ww__wcsupr_s(wchar_t* text, size_t size) {
  if (const auto system_fn = WW_TRYCRT(_wcsupr_s)) {
    return system_fn(text, size);
  }
  return ::winwrap::crt_fallback::_wcsupr_s(text, size);
}

errno_t __cdecl ww__itoa_s(int value, char* dest, size_t dest_size, int radix) {
  if (const auto system_fn = WW_TRYCRT(_itoa_s)) {
    return system_fn(value, dest, dest_size, radix);
  }
  return ::winwrap::crt_fallback::_itoa_s(value, dest, dest_size, radix);
}

errno_t __cdecl ww__itow_s(int value, wchar_t* dest, size_t dest_size, int radix) {
  if (const auto system_fn = WW_TRYCRT(_itow_s)) {
    return system_fn(value, dest, dest_size, radix);
  }
  return ::winwrap::crt_fallback::_itow_s(value, dest, dest_size, radix);
}

errno_t __cdecl ww__ltoa_s(long value, char* dest, size_t dest_size, int radix) {
  if (const auto system_fn = WW_TRYCRT(_ltoa_s)) {
    return system_fn(value, dest, dest_size, radix);
  }
  return ::winwrap::crt_fallback::_ltoa_s(value, dest, dest_size, radix);
}

errno_t __cdecl ww__ltow_s(long value, wchar_t* dest, size_t dest_size, int radix) {
  if (const auto system_fn = WW_TRYCRT(_ltow_s)) {
    return system_fn(value, dest, dest_size, radix);
  }
  return ::winwrap::crt_fallback::_ltow_s(value, dest, dest_size, radix);
}

errno_t __cdecl ww__ultoa_s(unsigned long value, char* dest, size_t dest_size, int radix) {
  if (const auto system_fn = WW_TRYCRT(_ultoa_s)) {
    return system_fn(value, dest, dest_size, radix);
  }
  return ::winwrap::crt_fallback::_ultoa_s(value, dest, dest_size, radix);
}

errno_t __cdecl ww__ultow_s(unsigned long value, wchar_t* dest, size_t dest_size, int radix) {
  if (const auto system_fn = WW_TRYCRT(_ultow_s)) {
    return system_fn(value, dest, dest_size, radix);
  }
  return ::winwrap::crt_fallback::_ultow_s(value, dest, dest_size, radix);
}

errno_t __cdecl ww__i64toa_s(long long value, char* dest, size_t dest_size, int radix) {
  if (const auto system_fn = WW_TRYCRT(_i64toa_s)) {
    return system_fn(value, dest, dest_size, radix);
  }
  return ::winwrap::crt_fallback::_i64toa_s(value, dest, dest_size, radix);
}

errno_t __cdecl ww__i64tow_s(long long value, wchar_t* dest, size_t dest_size, int radix) {
  if (const auto system_fn = WW_TRYCRT(_i64tow_s)) {
    return system_fn(value, dest, dest_size, radix);
  }
  return ::winwrap::crt_fallback::_i64tow_s(value, dest, dest_size, radix);
}

errno_t __cdecl ww__ui64toa_s(unsigned long long value, char* dest, size_t dest_size, int radix) {
  if (const auto system_fn = WW_TRYCRT(_ui64toa_s)) {
    return system_fn(value, dest, dest_size, radix);
  }
  return ::winwrap::crt_fallback::_ui64toa_s(value, dest, dest_size, radix);
}

errno_t __cdecl ww__ui64tow_s(unsigned long long value,
                              wchar_t* dest,
                              size_t dest_size,
                              int radix) {
  if (const auto system_fn = WW_TRYCRT(_ui64tow_s)) {
    return system_fn(value, dest, dest_size, radix);
  }
  return ::winwrap::crt_fallback::_ui64tow_s(value, dest, dest_size, radix);
}

errno_t __cdecl ww_fopen_s(FILE** file, const char* name, const char* mode) {
  if (const auto system_fn = WW_TRYCRT(fopen_s)) {
    return system_fn(file, name, mode);
  }
  return ::winwrap::crt_fallback::fopen_s(file, name, mode);
}

errno_t __cdecl ww__wfopen_s(FILE** file, const wchar_t* name, const wchar_t* mode) {
  if (const auto system_fn = WW_TRYCRT(_wfopen_s)) {
    return system_fn(file, name, mode);
  }
  return ::winwrap::crt_fallback::_wfopen_s(file, name, mode);
}

errno_t __cdecl ww_mbstowcs_s(size_t* converted,
                              wchar_t* dest,
                              size_t dest_size,
                              const char* src,
                              size_t count) {
  if (const auto system_fn = WW_TRYCRT(mbstowcs_s)) {
    return system_fn(converted, dest, dest_size, src, count);
  }
  return ::winwrap::crt_fallback::mbstowcs_s(converted, dest, dest_size, src, count);
}

errno_t __cdecl ww_wcstombs_s(size_t* converted,
                              char* dest,
                              size_t dest_size,
                              const wchar_t* src,
                              size_t count) {
  if (const auto system_fn = WW_TRYCRT(wcstombs_s)) {
    return system_fn(converted, dest, dest_size, src, count);
  }
  return ::winwrap::crt_fallback::wcstombs_s(converted, dest, dest_size, src, count);
}

errno_t __cdecl ww_freopen_s(FILE** file, const char* name, const char* mode, FILE* stream) {
  if (const auto system_fn = WW_TRYCRT(freopen_s)) {
    return system_fn(file, name, mode, stream);
  }
  return ::winwrap::crt_fallback::freopen_s(file, name, mode, stream);
}

errno_t __cdecl ww__wfreopen_s(FILE** file,
                               const wchar_t* name,
                               const wchar_t* mode,
                               FILE* stream) {
  if (const auto system_fn = WW_TRYCRT(_wfreopen_s)) {
    return system_fn(file, name, mode, stream);
  }
  return ::winwrap::crt_fallback::_wfreopen_s(file, name, mode, stream);
}

errno_t __cdecl ww__putenv_s(const char* name, const char* value) {
  if (const auto system_fn = WW_TRYCRT(_putenv_s)) {
    return system_fn(name, value);
  }
  return ::winwrap::crt_fallback::_putenv_s(name, value);
}

errno_t __cdecl ww__wputenv_s(const wchar_t* name, const wchar_t* value) {
  if (const auto system_fn = WW_TRYCRT(_wputenv_s)) {
    return system_fn(name, value);
  }
  return ::winwrap::crt_fallback::_wputenv_s(name, value);
}

errno_t __cdecl ww__wgetenv_s(size_t* needed,
                              wchar_t* dest,
                              size_t dest_size,
                              const wchar_t* name) {
  if (const auto system_fn = WW_TRYCRT(_wgetenv_s)) {
    return system_fn(needed, dest, dest_size, name);
  }
  return ::winwrap::crt_fallback::_wgetenv_s(needed, dest, dest_size, name);
}

void __cdecl ww_qsort_s(void* base,
                        size_t count,
                        size_t width,
                        int(__cdecl* compare)(void*, const void*, const void*),
                        void* context) {
  if (const auto system_fn = WW_TRYCRT(qsort_s)) {
    system_fn(base, count, width, compare, context);
    return;
  }
  ::winwrap::crt_fallback::qsort_s(base, count, width, compare, context);
}

void* __cdecl ww_bsearch_s(const void* key,
                           const void* base,
                           size_t count,
                           size_t width,
                           int(__cdecl* compare)(void*, const void*, const void*),
                           void* context) {
  if (const auto system_fn = WW_TRYCRT(bsearch_s)) {
    return system_fn(key, base, count, width, compare, context);
  }
  return ::winwrap::crt_fallback::bsearch_s(key, base, count, width, compare, context);
}

} // extern "C"

#endif // defined(WINWRAP_CRT_THUNKS)
