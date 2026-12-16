// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// The scanf functions among msvcrt.dll's secure ones. msvcrt.h says which
// build this is for.
//
// A secure scanf differs from a plain one in its arguments, not only in its
// checks: %s, %c and %[ each take a second argument after the buffer, the
// buffer's size in characters. So a format cannot simply be handed to the
// runtime's own sscanf, which would read that size as the next pointer.
//
// What the fallback does is walk the format itself and give the runtime's
// scanner one directive at a time, with the text before it and a %n after it
// to learn how far the input was read. Numbers and everything else the
// runtime converts as it always has, into the caller's own pointer. A string
// is read into a buffer of winwrap's, with a width that cannot overrun it,
// and copied out only if it fits the size the caller gave.
//
// A string that does not fit empties the caller's buffer and ends the scan
// there, with the count of what was assigned before it. A call the real
// function would end the program over returns EOF with errno set to EINVAL.
// See INCOMPLETE_FUNCS.md.

#include "msvcrt.h"

#if defined(WINWRAP_CRT_THUNKS)

 #include <stdio.h>
 #include <stdlib.h>
 #include <string.h>
 #include <wchar.h>

 #include "dispatch.h"

namespace {

  // The runtime's own scanners, by the names MinGW keeps for msvcrt.dll's:
  // the plain names can be MinGW's implementations. Two pointers, of which a
  // piece of format uses one or both.
  int ScanText(const char* text, const char* piece, void* first, void* second) {
    return ::__ms_sscanf(text, piece, first, second);
  }
  int ScanText(const wchar_t* text, const wchar_t* piece, void* first, void* second) {
    return ::__ms_swscanf(text, piece, first, second);
  }
  int ScanStream(FILE* stream, const char* piece, void* first, void* second) {
    return ::__ms_fscanf(stream, piece, first, second);
  }
  int ScanStream(FILE* stream, const wchar_t* piece, void* first, void* second) {
    return ::__ms_fwscanf(stream, piece, first, second);
  }

  // Where the input comes from: a stream, or a string that is stepped along
  // as it is read.
  template <typename Char>
  struct Input {
    const Char* text;
    FILE* stream;
  };

  // How a %n stores its count.
  enum class CountSize { kChar, kShort, kInt, kLongLong };

  template <typename Char>
  int Scan(Input<Char> input, const Char* format, va_list arguments) {
    size_t length = 0;
    while (format[length] != 0) {
      ++length;
    }
    // One piece at a time: the text since the last directive, one directive,
    // which a rewritten width can lengthen by a few digits, and a %n.
    Char* const piece = static_cast<Char*>(malloc((length + 40) * sizeof(Char)));
    if (piece == nullptr) {
      errno = ENOMEM;
      return EOF;
    }
    size_t used      = 0;
    int assigned     = 0;
    long long read   = 0;
    bool input_ended = false;
    // A directive that stores nothing still counts as one that matched: the
    // runtime answers EOF only when the input ends before any did.
    bool any_matched = false;
    bool finished    = true;

    // Runs what is in `piece`. With a target, the piece holds a conversion
    // that stores through it; without, it only matches and skips. Returns
    // the scanner's result, and `matched` says whether the %n was reached.
    bool matched   = false;
    const auto run = [&](void* target) {
      piece[used++] = '%';
      piece[used++] = 'n';
      piece[used]   = 0;
      used          = 0;
      int count     = -1;
      const int result =
          input.stream != nullptr
              ? (target != nullptr ? ScanStream(input.stream, piece, target, &count)
                                   : ScanStream(input.stream, piece, &count, nullptr))
              : (target != nullptr ? ScanText(input.text, piece, target, &count)
                                   : ScanText(input.text, piece, &count, nullptr));
      matched = count >= 0;
      if (matched) {
        read += count;
        if (input.stream == nullptr) {
          input.text += count;
        }
      }
      return result;
    };

    const Char* at = format;
    while (*at != 0) {
      if (*at != '%') {
        piece[used++] = *at++;
        continue;
      }
      if (at[1] == '%') {
        piece[used++] = '%';
        piece[used++] = '%';
        at += 2;
        continue;
      }

      // --- One directive: %[*][width][size]type ---------------------------
      ++at;
      const bool suppressed = *at == '*';
      if (suppressed) {
        ++at;
      }
      size_t width = 0;
      while (*at >= '0' && *at <= '9') {
        if (width < 100000000) {
          width = width * 10 + static_cast<size_t>(*at - '0');
        }
        ++at;
      }
      const Char* const size_prefix = at;
      bool says_narrow = false, says_wide = false;
      CountSize count_size = CountSize::kInt;
      for (;;) {
        if (*at == 'h') {
          says_narrow = true;
          count_size  = count_size == CountSize::kShort ? CountSize::kChar : CountSize::kShort;
          ++at;
        } else if (*at == 'l') {
          says_wide = true;
          if (at[1] == 'l') {
            count_size = CountSize::kLongLong;
            ++at;
          }
          ++at;
        } else if (*at == 'w') {
          says_wide = true;
          ++at;
        } else if (*at == 'L') {
          ++at;
        } else if (*at == 'I' && at[1] == '6' && at[2] == '4') {
          count_size = CountSize::kLongLong;
          at += 3;
        } else if (*at == 'I' && at[1] == '3' && at[2] == '2') {
          at += 3;
        } else if (*at == 'I') {
          count_size = sizeof(void*) == 8 ? CountSize::kLongLong : CountSize::kInt;
          ++at;
        } else {
          break;
        }
      }
      const Char kind = *at;
      if (kind == 0) {
        finished = false;
        break;
      }
      ++at;
      if (kind == '[') {
        // The set runs to the next ], which a ] straight after the [ or the
        // ^ is not.
        if (*at == '^') {
          ++at;
        }
        if (*at == ']') {
          ++at;
        }
        while (*at != 0 && *at != ']') {
          ++at;
        }
        if (*at == 0) {
          finished = false;
          break;
        }
        ++at;
      }
      const Char* const type_end = at;

      // Writes the directive into the piece, with `new_width` in place of
      // the width it came with; zero is none.
      const auto emit = [&](size_t new_width) {
        piece[used++] = '%';
        if (suppressed) {
          piece[used++] = '*';
        }
        if (new_width != 0) {
          Char digits[24];
          int count = 0;
          for (size_t left = new_width; left != 0; left /= 10) {
            digits[count++] = static_cast<Char>('0' + left % 10);
          }
          while (count > 0) {
            piece[used++] = digits[--count];
          }
        }
        for (const Char* p = size_prefix; p != type_end; ++p) {
          piece[used++] = *p;
        }
      };

      // --- %n: nothing is read, the count so far is stored ----------------
      if (kind == 'n') {
        // Text before it goes to the scanner like any other, white space
        // included: at the end of the input the runtime stops there and
        // stores no count, and so does this.
        if (used != 0) {
          const int result = run(nullptr);
          if (!matched) {
            input_ended = result == EOF;
            finished    = false;
            break;
          }
        }
        if (!suppressed) {
          void* const target = va_arg(arguments, void*);
          if (target == nullptr) {
            errno    = EINVAL;
            finished = false;
            break;
          }
          switch (count_size) {
            case CountSize::kChar:
              *static_cast<signed char*>(target) = static_cast<signed char>(read);
              break;
            case CountSize::kShort:
              *static_cast<short*>(target) = static_cast<short>(read);
              break;
            case CountSize::kInt:
              *static_cast<int*>(target) = static_cast<int>(read);
              break;
            case CountSize::kLongLong:
              *static_cast<long long*>(target) = read;
              break;
          }
        }
        any_matched = true;
        continue;
      }

      // --- Nothing stored: the directive only has to match ----------------
      if (suppressed) {
        emit(width);
        const int result = run(nullptr);
        if (!matched) {
          input_ended = result == EOF;
          finished    = false;
          break;
        }
        any_matched = true;
        continue;
      }

      const bool characters = kind == 'c' || kind == 'C';
      const bool string     = kind == 's' || kind == 'S' || kind == '[';
      void* const target    = va_arg(arguments, void*);

      // --- Everything but text: the runtime stores it as it always has ----
      if (!characters && !string) {
        if (target == nullptr) {
          errno    = EINVAL;
          finished = false;
          break;
        }
        emit(width);
        const int result = run(target);
        if (result != 1) {
          input_ended = result == EOF;
          finished    = false;
          break;
        }
        ++assigned;
        continue;
      }

      // --- Text, which comes with the size of its buffer ------------------
      //
      // In characters of the buffer's own kind. That kind is the function's,
      // the other one for the capital letters, and whichever a size prefix
      // names over both.
      const size_t size = va_arg(arguments, unsigned int);
      bool wide         = (sizeof(Char) > 1) != (kind == 'S' || kind == 'C');
      if (says_narrow) {
        wide = false;
      } else if (says_wide) {
        wide = true;
      }
      const size_t unit = wide ? sizeof(wchar_t) : sizeof(char);
      if (target == nullptr || size == 0) {
        errno    = EINVAL;
        finished = false;
        break;
      }
      const auto empty_target = [&]() { memset(target, 0, unit); };

      if (characters) {
        // Exactly `width` of them, one if none is given, and no terminator.
        const size_t wanted = width != 0 ? width : 1;
        if (wanted > size) {
          empty_target();
          finished = false;
          break;
        }
        emit(width);
        const int result = run(target);
        if (result != 1) {
          input_ended = result == EOF;
          finished    = false;
          break;
        }
        ++assigned;
        continue;
      }

      // A string. Read with a width of at most `size` characters into a
      // buffer with room for those and a terminator: one that comes back
      // `size` long is one that the caller's buffer, which needs a
      // terminator too, cannot hold.
      const size_t limit = width != 0 && width < size ? width : size;
      void* const held   = malloc((limit + 1) * unit);
      if (held == nullptr) {
        errno    = ENOMEM;
        finished = false;
        break;
      }
      emit(limit);
      const int result = run(held);
      if (result != 1) {
        free(held);
        input_ended = result == EOF;
        finished    = false;
        break;
      }
      const size_t held_length =
          wide ? wcslen(static_cast<const wchar_t*>(held)) : strlen(static_cast<const char*>(held));
      if (held_length >= size) {
        free(held);
        empty_target();
        finished = false;
        break;
      }
      memcpy(target, held, (held_length + 1) * unit);
      free(held);
      ++assigned;
    }

    // Text after the last directive is still read from a stream, where it
    // decides what the next call finds.
    if (finished && used != 0 && input.stream != nullptr) {
      run(nullptr);
    }
    free(piece);
    return assigned == 0 && !any_matched && input_ended ? EOF : assigned;
  }

  template <typename Char>
  int ScanFromText(const Char* text, const Char* format, va_list arguments) {
    if (text == nullptr || format == nullptr) {
      errno = EINVAL;
      return EOF;
    }
    return Scan(Input<Char>{text, nullptr}, format, arguments);
  }

  template <typename Char>
  int ScanFromStream(FILE* stream, const Char* format, va_list arguments) {
    if (stream == nullptr || format == nullptr) {
      errno = EINVAL;
      return EOF;
    }
    return Scan(Input<Char>{nullptr, stream}, format, arguments);
  }

  // _snscanf_s: at most `count` characters of the text are input. The
  // runtime's scanner stops only at a terminator, so that much is copied
  // and given one.
  template <typename Char>
  int ScanFromCounted(const Char* text, size_t count, const Char* format, va_list arguments) {
    if (text == nullptr || format == nullptr) {
      errno = EINVAL;
      return EOF;
    }
    size_t length = 0;
    while (length < count && text[length] != 0) {
      ++length;
    }
    Char* const copy = static_cast<Char*>(malloc((length + 1) * sizeof(Char)));
    if (copy == nullptr) {
      errno = ENOMEM;
      return EOF;
    }
    memcpy(copy, text, length * sizeof(Char));
    copy[length]     = 0;
    const int result = Scan(Input<Char>{copy, nullptr}, format, arguments);
    free(copy);
    return result;
  }

} // namespace

// --- The fallbacks, each under the name of the function it stands in for ---

 #define WW_SCAN_WITH(call)     \
   va_list arguments;           \
   va_start(arguments, format); \
   const int result = call;     \
   va_end(arguments);           \
   return result

namespace winwrap {
  namespace crt_fallback {

    int sscanf_s(const char* text, const char* format, ...) {
      WW_SCAN_WITH(ScanFromText(text, format, arguments));
    }
    int swscanf_s(const wchar_t* text, const wchar_t* format, ...) {
      WW_SCAN_WITH(ScanFromText(text, format, arguments));
    }
    int _snscanf_s(const char* text, size_t count, const char* format, ...) {
      WW_SCAN_WITH(ScanFromCounted(text, count, format, arguments));
    }
    int _snwscanf_s(const wchar_t* text, size_t count, const wchar_t* format, ...) {
      WW_SCAN_WITH(ScanFromCounted(text, count, format, arguments));
    }
    int fscanf_s(FILE* stream, const char* format, ...) {
      WW_SCAN_WITH(ScanFromStream(stream, format, arguments));
    }
    int fwscanf_s(FILE* stream, const wchar_t* format, ...) {
      WW_SCAN_WITH(ScanFromStream(stream, format, arguments));
    }
    int scanf_s(const char* format, ...) {
      WW_SCAN_WITH(ScanFromStream(stdin, format, arguments));
    }
    int wscanf_s(const wchar_t* format, ...) {
      WW_SCAN_WITH(ScanFromStream(stdin, format, arguments));
    }

  } // namespace crt_fallback
} // namespace winwrap

// --- What the import slots point at ----------------------------------------
//
// Not written in C++, unlike every other shim. The printf ones hand their
// arguments on as a va_list to the system's v function; msvcrt.dll has no
// vsscanf_s to hand one to, and a variable argument list cannot be passed on
// to another variadic function any other way.
//
// So each shim asks which function to use, the system's or the fallback
// above, and jumps to it with the arguments exactly as they arrived: on the
// stack on x86, where the question disturbs nothing, and with the four
// register arguments kept in their home slots across it on x64.

 #if defined(_M_IX86) || defined(__i386__)
  #define WW_SCAN_C_SYMBOL(name) "_" #name
  #define WW_SCAN_STUB(name) \
    __asm__(".text\n"                                                \
            ".globl " WW_SCAN_C_SYMBOL(ww_##name) "\n"               \
            ".def " WW_SCAN_C_SYMBOL(ww_##name)                      \
            "; .scl 2; .type 32; .endef\n"                           \
            WW_SCAN_C_SYMBOL(ww_##name) ":\n"                        \
            "\tcall " WW_SCAN_C_SYMBOL(winwrap_resolve_##name) "\n"  \
            "\tjmp *%eax\n")
 #else
  #define WW_SCAN_C_SYMBOL(name) #name
  #define WW_SCAN_STUB(name) \
    __asm__(".text\n"                                                \
            ".globl " WW_SCAN_C_SYMBOL(ww_##name) "\n"               \
            ".def " WW_SCAN_C_SYMBOL(ww_##name)                      \
            "; .scl 2; .type 32; .endef\n"                           \
            ".seh_proc " WW_SCAN_C_SYMBOL(ww_##name) "\n"            \
            WW_SCAN_C_SYMBOL(ww_##name) ":\n"                        \
            "\tmovq %rcx, 8(%rsp)\n"                                 \
            "\tmovq %rdx, 16(%rsp)\n"                                \
            "\tmovq %r8, 24(%rsp)\n"                                 \
            "\tmovq %r9, 32(%rsp)\n"                                 \
            "\tsubq $40, %rsp\n"                                     \
            "\t.seh_stackalloc 40\n"                                 \
            "\t.seh_endprologue\n"                                   \
            "\tcall " WW_SCAN_C_SYMBOL(winwrap_resolve_##name) "\n"  \
            "\taddq $40, %rsp\n"                                     \
            "\tmovq 8(%rsp), %rcx\n"                                 \
            "\tmovq 16(%rsp), %rdx\n"                                \
            "\tmovq 24(%rsp), %r8\n"                                 \
            "\tmovq 32(%rsp), %r9\n"                                 \
            "\tjmp *%rax\n"                                          \
            "\t.seh_endproc\n")
 #endif

// The function a shim jumps to: msvcrt.dll's own where it has one, which is
// Vista and later, and the fallback below that. `type` picks the fallback
// out by its signature and checks it against the shim's declaration.
 #define WW_SCAN_SHIM(name)                                                                 \
   extern "C" void* __cdecl winwrap_resolve_##name() {                                      \
     if (void* const system_fn = WW_TRYFUNC_AS(void*, ::winwrap::Module::hMsvcrt, #name)) { \
       return system_fn;                                                                    \
     }                                                                                      \
     decltype(&ww_##name) const fallback = &::winwrap::crt_fallback::name;                  \
     return reinterpret_cast<void*>(fallback);                                              \
   }                                                                                        \
   WW_SCAN_STUB(name)

WW_SCAN_SHIM(sscanf_s);
WW_SCAN_SHIM(swscanf_s);
WW_SCAN_SHIM(_snscanf_s);
WW_SCAN_SHIM(_snwscanf_s);
WW_SCAN_SHIM(fscanf_s);
WW_SCAN_SHIM(fwscanf_s);
WW_SCAN_SHIM(scanf_s);
WW_SCAN_SHIM(wscanf_s);

#endif // defined(WINWRAP_CRT_THUNKS)
