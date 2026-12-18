// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// The tests of winwrap's msvcrt.dll functions, src/msvcrt: the _s functions
// that XP's and Server 2003's msvcrt.dll does not have.
//
// winwrap has those only in a MinGW build against msvcrt.dll, which is what
// WINWRAP_CRT_THUNKS says, so in every other build this file is RunCrtTests
// doing nothing. See src/msvcrt/msvcrt.h for why.

#include "winwrap_crt_tests.h"

#include "winwrap_unittest_utils.h"

#if defined(WINWRAP_CRT_THUNKS)

 #include <fcntl.h> // _O_TEXT
 #include <io.h>    // _setmode

// Older mingw-w64 headers declare qsort_s and leave bsearch_s out. Said again
// here exactly as the newer ones say it, which is allowed where they do and
// is the only declaration where they do not.
extern "C" _CRTIMP void* __cdecl bsearch_s(const void* key,
                                           const void* base,
                                           size_t count,
                                           size_t width,
                                           int(__cdecl* compare)(void*, const void*, const void*),
                                           void* context);

namespace {

  void TestCrtSecure() {
    std::wcout << L"  msvcrt.dll secure string functions" << std::endl;
    // --- The names a program writes, on arguments that are in order --------
    //
    // These go through the import slots, which the static library fills
    // itself and winwrap.dll fills by exporting the names, so to msvcrt.dll's
    // own functions where it has them. Nothing here is an error case: the real functions
    // end the program over one.
    {
      wchar_t wide[8] = L"#######";
      CHECK(::wcscpy_s(wide, 8, L"abc") == 0 && wcscmp(wide, L"abc") == 0,
            L"wcscpy_s gave \"" << Printable(wide) << L"\"");
      CHECK(::wcscat_s(wide, 8, L"def") == 0 && wcscmp(wide, L"abcdef") == 0,
            L"wcscat_s gave \"" << Printable(wide) << L"\"");
      CHECK(::wcsncpy_s(wide, 8, L"0123456789", _TRUNCATE) == STRUNCATE &&
                wcscmp(wide, L"0123456") == 0,
            L"wcsncpy_s with _TRUNCATE gave \"" << Printable(wide) << L"\"");
      CHECK(::wcsncpy_s(wide, 8, L"0123456789", 3) == 0 && wcscmp(wide, L"012") == 0,
            L"wcsncpy_s of 3 gave \"" << Printable(wide) << L"\"");
      CHECK(::wcsncat_s(wide, 8, L"xyz", 2) == 0 && wcscmp(wide, L"012xy") == 0,
            L"wcsncat_s of 2 gave \"" << Printable(wide) << L"\"");

      char narrow[8] = "#######";
      CHECK(::strcpy_s(narrow, 8, "abc") == 0 && strcmp(narrow, "abc") == 0, L"strcpy_s");
      CHECK(::strcat_s(narrow, 8, "def") == 0 && strcmp(narrow, "abcdef") == 0, L"strcat_s");
      CHECK(::strncpy_s(narrow, 8, "0123456789", _TRUNCATE) == STRUNCATE &&
                strcmp(narrow, "0123456") == 0,
            L"strncpy_s with _TRUNCATE");
      CHECK(::strncpy_s(narrow, 8, "0123456789", 3) == 0 && strcmp(narrow, "012") == 0,
            L"strncpy_s of 3");
      CHECK(::strncat_s(narrow, 8, "xyz", _TRUNCATE) == 0 && strcmp(narrow, "012xyz") == 0,
            L"strncat_s with _TRUNCATE");

      wchar_t text[16]  = {};
      const int written = ::swprintf_s(text, 16, L"%d-%s", 42, L"ok");
      CHECK(written == 5 && wcscmp(text, L"42-ok") == 0,
            L"swprintf_s returned " << written << L" and gave \"" << Printable(text) << L"\"");
      // Exactly full: seven characters and the terminator.
      const int full = ::swprintf_s(text, 8, L"%s", L"1234567");
      CHECK(full == 7 && wcscmp(text, L"1234567") == 0,
            L"swprintf_s into an exactly large enough buffer returned " << full);

      wchar_t drive[_MAX_DRIVE], dir[_MAX_DIR], fname[_MAX_FNAME], ext[_MAX_EXT];
      const errno_t split = ::_wsplitpath_s(L"C:\\dir\\sub/file.tar.gz", drive, _MAX_DRIVE, dir,
                                            _MAX_DIR, fname, _MAX_FNAME, ext, _MAX_EXT);
      CHECK(split == 0 && wcscmp(drive, L"C:") == 0 && wcscmp(dir, L"\\dir\\sub/") == 0 &&
                wcscmp(fname, L"file.tar") == 0 && wcscmp(ext, L".gz") == 0,
            L"_wsplitpath_s returned " << split << L": \"" << drive << L"\" \"" << dir << L"\" \""
                                       << fname << L"\" \"" << ext << L"\"");
      // Only the pieces asked for.
      const errno_t only_ext =
          ::_wsplitpath_s(L"name.txt", nullptr, 0, nullptr, 0, nullptr, 0, ext, _MAX_EXT);
      CHECK(only_ext == 0 && wcscmp(ext, L".txt") == 0,
            L"_wsplitpath_s for the extension alone returned " << only_ext);
    }
  }

  // The second batch, the same way: by the names a program writes, on
  // arguments that are in order.
  void TestCrtSecureMore() {
    std::wcout << L"  msvcrt.dll secure functions: paths, numbers, formatting, files" << std::endl;
    {
      char drive[_MAX_DRIVE], dir[_MAX_DIR], fname[_MAX_FNAME], ext[_MAX_EXT];
      CHECK(::_splitpath_s("C:\\dir\\sub/file.tar.gz", drive, _MAX_DRIVE, dir, _MAX_DIR, fname,
                           _MAX_FNAME, ext, _MAX_EXT) == 0 &&
                strcmp(drive, "C:") == 0 && strcmp(dir, "\\dir\\sub/") == 0 &&
                strcmp(fname, "file.tar") == 0 && strcmp(ext, ".gz") == 0,
            L"_splitpath_s");
      char path[_MAX_PATH];
      CHECK(::_makepath_s(path, _MAX_PATH, "c", "\\dir", "file", "txt") == 0 &&
                strcmp(path, "c:\\dir\\file.txt") == 0,
            L"_makepath_s gave \"" << path << L"\"");
      wchar_t wide_path[_MAX_PATH];
      CHECK(::_wmakepath_s(wide_path, _MAX_PATH, L"c:", L"dir/", L"file", L".txt") == 0 &&
                wcscmp(wide_path, L"c:dir/file.txt") == 0,
            L"_wmakepath_s gave \"" << Printable(wide_path) << L"\"");
    }
    {
      char text[]   = " one, two,,three ";
      char* context = nullptr;
      const char* a = ::strtok_s(text, " ,", &context);
      const char* b = ::strtok_s(nullptr, " ,", &context);
      const char* c = ::strtok_s(nullptr, " ,", &context);
      const char* d = ::strtok_s(nullptr, " ,", &context);
      CHECK(a && b && c && !d && strcmp(a, "one") == 0 && strcmp(b, "two") == 0 &&
                strcmp(c, "three") == 0,
            L"strtok_s");
    }
    {
      char narrow[8]  = "MiXed1";
      wchar_t wide[8] = L"MiXed1";
      CHECK(::_strlwr_s(narrow, 8) == 0 && strcmp(narrow, "mixed1") == 0, L"_strlwr_s");
      CHECK(::_strupr_s(narrow, 8) == 0 && strcmp(narrow, "MIXED1") == 0, L"_strupr_s");
      CHECK(::_wcslwr_s(wide, 8) == 0 && wcscmp(wide, L"mixed1") == 0, L"_wcslwr_s");
      CHECK(::_wcsupr_s(wide, 8) == 0 && wcscmp(wide, L"MIXED1") == 0, L"_wcsupr_s");
    }
    {
      char narrow[72];
      wchar_t wide[72];
      CHECK(::_itoa_s(-1234, narrow, 72, 10) == 0 && strcmp(narrow, "-1234") == 0, L"_itoa_s");
      CHECK(::_itoa_s(-1, narrow, 72, 16) == 0 && strcmp(narrow, "ffffffff") == 0,
            L"_itoa_s in base 16 gave \"" << narrow << L"\"");
      CHECK(::_ltoa_s(-2147483647L - 1, narrow, 72, 10) == 0 && strcmp(narrow, "-2147483648") == 0,
            L"_ltoa_s of the smallest long");
      CHECK(::_ultoa_s(4294967295UL, narrow, 72, 36) == 0 && strcmp(narrow, "1z141z3") == 0,
            L"_ultoa_s in base 36 gave \"" << narrow << L"\"");
      CHECK(::_i64toa_s(-9223372036854775807LL - 1, narrow, 72, 10) == 0 &&
                strcmp(narrow, "-9223372036854775808") == 0,
            L"_i64toa_s of the smallest value");
      CHECK(::_ui64toa_s(18446744073709551615ULL, narrow, 72, 2) == 0 && strlen(narrow) == 64,
            L"_ui64toa_s in base 2");
      CHECK(::_itow_s(-1234, wide, 72, 10) == 0 && wcscmp(wide, L"-1234") == 0, L"_itow_s");
      CHECK(::_ltow_s(255, wide, 72, 16) == 0 && wcscmp(wide, L"ff") == 0, L"_ltow_s");
      CHECK(::_ultow_s(0, wide, 72, 10) == 0 && wcscmp(wide, L"0") == 0, L"_ultow_s of zero");
      CHECK(::_i64tow_s(-5, wide, 72, 10) == 0 && wcscmp(wide, L"-5") == 0, L"_i64tow_s");
      CHECK(::_ui64tow_s(18446744073709551615ULL, wide, 72, 16) == 0 &&
                wcscmp(wide, L"ffffffffffffffff") == 0,
            L"_ui64tow_s");
    }
    {
      char narrow[8]   = "#######";
      wchar_t wide[8]  = L"#######";
      const int fitted = ::_snprintf_s(narrow, 8, _TRUNCATE, "%d-%s", 42, "ok");
      CHECK(fitted == 5 && strcmp(narrow, "42-ok") == 0, L"_snprintf_s returned " << fitted);
      // Cut to what fits, which is not an error when it was asked for.
      const int cut = ::_snprintf_s(narrow, 8, _TRUNCATE, "%s", "0123456789");
      CHECK(cut == -1 && strcmp(narrow, "0123456") == 0,
            L"_snprintf_s with _TRUNCATE returned " << cut << L" and gave \"" << narrow << L"\"");
      // A count smaller than the buffer cuts there.
      const int counted = ::_snprintf_s(narrow, 8, 3, "%s", "0123456789");
      CHECK(counted == -1 && strcmp(narrow, "012") == 0, L"_snprintf_s with a count of 3 returned "
                                                             << counted << L" and gave \"" << narrow
                                                             << L"\"");
      const int wide_fitted = ::_snwprintf_s(wide, 8, _TRUNCATE, L"%d-%s", 42, L"ok");
      CHECK(wide_fitted == 5 && wcscmp(wide, L"42-ok") == 0,
            L"_snwprintf_s returned " << wide_fitted);
      const int wide_cut = ::_snwprintf_s(wide, 8, _TRUNCATE, L"%s", L"0123456789");
      CHECK(wide_cut == -1 && wcscmp(wide, L"0123456") == 0,
            L"_snwprintf_s with _TRUNCATE returned " << wide_cut);
    }
    {
      wchar_t path[MAX_PATH] = {};
      HANDLE made            = MakeTempFile(path, 0, 0);
      if (made != INVALID_HANDLE_VALUE) {
        ::CloseHandle(made);
        FILE* file = nullptr;
        CHECK(::_wfopen_s(&file, path, L"w") == 0 && file != nullptr, L"_wfopen_s for writing");
        if (file) {
          // Open for writing is open for nobody else. Wine's msvcrt.dll lets
          // the second one in.
          if (!IsRunningOnWine()) {
            FILE* second = nullptr;
            CHECK(::_wfopen_s(&second, path, L"r") != 0 && second == nullptr,
                  L"_wfopen_s opened a file that is open for writing");
            if (second) {
              fclose(second);
            }
          }
          fputs("x", file);
          fclose(file);
        }
        char narrow_path[MAX_PATH] = {};
        size_t converted           = 0;
        CHECK(::wcstombs_s(&converted, narrow_path, MAX_PATH, path, _TRUNCATE) == 0 &&
                  converted == strlen(narrow_path) + 1,
              L"wcstombs_s reported " << converted << L" characters");
        file = nullptr;
        CHECK(::fopen_s(&file, narrow_path, "r") == 0 && file != nullptr, L"fopen_s for reading");
        if (file) {
          // Open for reading may be read by others.
          FILE* second = nullptr;
          CHECK(::fopen_s(&second, narrow_path, "r") == 0 && second != nullptr,
                L"fopen_s could not open for reading a file that is open for reading");
          if (second) {
            fclose(second);
          }
          fclose(file);
        }
        file = nullptr;
        CHECK(::fopen_s(&file, "ww-no-such-dir\\ww-no-such-file", "r") == ENOENT && file == nullptr,
              L"fopen_s of a file that is not there");
        ::DeleteFileW(path);
      }
    }
    {
      wchar_t wide[8]  = L"#######";
      char narrow[8]   = "#######";
      size_t converted = 0;
      CHECK(::mbstowcs_s(&converted, wide, 8, "abc", _TRUNCATE) == 0 && converted == 4 &&
                wcscmp(wide, L"abc") == 0,
            L"mbstowcs_s reported " << converted);
      CHECK(::mbstowcs_s(&converted, wide, 4, "abcdef", _TRUNCATE) == STRUNCATE && converted == 4 &&
                wcscmp(wide, L"abc") == 0,
            L"mbstowcs_s with _TRUNCATE reported " << converted);
      CHECK(::mbstowcs_s(&converted, nullptr, 0, "abcdef", 0) == 0 && converted == 7,
            L"mbstowcs_s asked for the size reported " << converted);
      CHECK(::wcstombs_s(&converted, narrow, 8, L"abc", _TRUNCATE) == 0 && converted == 4 &&
                strcmp(narrow, "abc") == 0,
            L"wcstombs_s reported " << converted);
    }
  }

  // For qsort_s and bsearch_s: ints in order, counting through the context
  // pointer how often it was asked, which shows the pointer arrived.
  int __cdecl CompareIntsCounting(void* context, const void* a, const void* b) {
    ++*static_cast<int*>(context);
    const int left = *static_cast<const int*>(a), right = *static_cast<const int*>(b);
    return left < right ? -1 : left > right ? 1 : 0;
  }

  // The third batch, by the names a program writes. printf_s and wprintf_s
  // themselves are left alone: they are fprintf_s and fwprintf_s to stdout,
  // which this test does not write to.
  void TestCrtSecureStreams() {
    std::wcout << L"  msvcrt.dll secure functions: streams, the environment, sorting" << std::endl;
    {
      wchar_t path[MAX_PATH] = {};
      HANDLE made            = MakeTempFile(path, 0, 0);
      if (made != INVALID_HANDLE_VALUE) {
        ::CloseHandle(made);
        if (FILE* file = _wfopen(path, L"w")) {
          const int written = ::fprintf_s(file, "%d-%s\n", 42, "ok");
          fclose(file);
          CHECK(written == 6 && FirstLineOf(path) == "42-ok", L"fprintf_s returned " << written);
        }
        if (FILE* file = _wfopen(path, L"w")) {
          const int written = ::fwprintf_s(file, L"%d-%s\n", 43, L"ok");
          fclose(file);
          CHECK(written == 6 && FirstLineOf(path) == "43-ok", L"fwprintf_s returned " << written);
        }

        // A stream moved from one file to another.
        wchar_t other[MAX_PATH] = {};
        HANDLE second           = MakeTempFile(other, 0, 0);
        if (second != INVALID_HANDLE_VALUE) {
          ::CloseHandle(second);
          if (FILE* file = _wfopen(path, L"w")) {
            FILE* moved = nullptr;
            CHECK(::_wfreopen_s(&moved, other, L"w", file) == 0 && moved != nullptr,
                  L"_wfreopen_s");
            if (moved) {
              fputs("moved\n", moved);
              fclose(moved);
            } else {
              fclose(file);
            }
            CHECK(FirstLineOf(other) == "moved", L"_wfreopen_s did not move the stream");
          }
          ::DeleteFileW(other);
        }
        ::DeleteFileW(path);
      }
    }
    {
      const auto format = [](char* dest, size_t size, size_t count, const char* text, ...) {
        va_list arguments;
        va_start(arguments, text);
        const int result = ::vsnprintf_s(dest, size, count, text, arguments);
        va_end(arguments);
        return result;
      };
      char text[8] = "#######";
      CHECK(format(text, 8, _TRUNCATE, "%s", "0123456789") == -1 && strcmp(text, "0123456") == 0,
            L"vsnprintf_s with _TRUNCATE gave \"" << text << L"\"");
    }
    {
      const auto format = [](wchar_t* dest, size_t size, size_t count, const wchar_t* text, ...) {
        va_list arguments;
        va_start(arguments, text);
        const int result = ::_vsnwprintf_s(dest, size, count, text, arguments);
        va_end(arguments);
        return result;
      };
      wchar_t text[8] = L"#######";
      CHECK(format(text, 8, _TRUNCATE, L"%d-%s", 42, L"ok") == 5 && wcscmp(text, L"42-ok") == 0,
            L"_vsnwprintf_s gave \"" << Printable(text) << L"\"");
      CHECK(format(text, 8, _TRUNCATE, L"%s", L"0123456789") == -1 && wcscmp(text, L"0123456") == 0,
            L"_vsnwprintf_s with _TRUNCATE gave \"" << Printable(text) << L"\"");
      CHECK(format(text, 8, 3, L"%s", L"0123456789") == -1 && wcscmp(text, L"012") == 0,
            L"_vsnwprintf_s with a count of 3 gave \"" << Printable(text) << L"\"");
    }
    {
      // The two that write to standard output, which is where this test's own
      // report goes. So what they are given comes to no characters at all:
      // that the call is answered, and answers that it wrote nothing, is what
      // there is to check without putting anything among the report.
      const auto wide_print = [](const wchar_t* text, ...) {
        va_list arguments;
        va_start(arguments, text);
        const int result = ::vwprintf_s(text, arguments);
        va_end(arguments);
        return result;
      };
      const auto narrow_print = [](const char* text, ...) {
        va_list arguments;
        va_start(arguments, text);
        const int result = ::vprintf_s(text, arguments);
        va_end(arguments);
        return result;
      };
      std::wcout.flush();
      fflush(stdout);
      const int wide_written = wide_print(L"%s", L"");
      CHECK(wide_written == 0, L"vwprintf_s of nothing returned " << wide_written);
      // The report is written as Unicode, and the runtime refuses narrow
      // output to a stream in that mode. Text mode for the one call.
      const int descriptor = _fileno(stdout);
      const int mode       = _setmode(descriptor, _O_TEXT);
      const int written    = narrow_print("%s", "");
      fflush(stdout);
      if (mode != -1) {
        _setmode(descriptor, mode);
      }
      CHECK(written == 0, L"vprintf_s of nothing returned " << written);
    }
    {
      CHECK(::_putenv_s("WW_TEST_VARIABLE", "value one") == 0, L"_putenv_s");
      wchar_t value[32] = L"###";
      size_t needed     = 0;
      CHECK(::_wgetenv_s(&needed, value, 32, L"WW_TEST_VARIABLE") == 0 && needed == 10 &&
                wcscmp(value, L"value one") == 0,
            L"_wgetenv_s reported " << needed << L" and gave \"" << Printable(value) << L"\"");
      // The size alone. What comes back with it has differed between
      // runtimes, zero or ERANGE, so only the size is held to.
      needed = 0;
      ::_wgetenv_s(&needed, nullptr, 0, L"WW_TEST_VARIABLE");
      CHECK(needed == 10, L"_wgetenv_s asked for the size reported " << needed);
      CHECK(::_wputenv_s(L"WW_TEST_VARIABLE", L"") == 0, L"_wputenv_s");
      needed = 99;
      CHECK(::_wgetenv_s(&needed, value, 32, L"WW_TEST_VARIABLE") == 0 && needed == 0 &&
                value[0] == 0,
            L"_wgetenv_s of a variable that was removed reported " << needed);
    }
    {
      int values[]        = {9, 3, 7, 3, 1, 8, 2, 6, 5, 4, 0};
      const size_t kCount = sizeof(values) / sizeof(values[0]);
      int asked           = 0;
      ::qsort_s(values, kCount, sizeof(int), CompareIntsCounting, &asked);
      bool sorted = asked > 0;
      for (size_t i = 1; i < kCount; ++i) {
        sorted = sorted && values[i - 1] <= values[i];
      }
      CHECK(sorted, L"qsort_s left the array out of order, or never used the context");
      asked           = 0;
      const int seven = 7, absent = 10;
      const void* found =
          ::bsearch_s(&seven, values, kCount, sizeof(int), CompareIntsCounting, &asked);
      CHECK(found != nullptr && *static_cast<const int*>(found) == 7 && asked > 0, L"bsearch_s");
      CHECK(
          ::bsearch_s(&absent, values, kCount, sizeof(int), CompareIntsCounting, &asked) == nullptr,
          L"bsearch_s found a value that is not there");
    }
  }

  // The scanning functions, by the names a program writes. scanf_s and
  // wscanf_s themselves are left alone: they are fscanf_s and fwscanf_s on
  // stdin, which a test run has nothing to put into.
  void TestCrtSecureScan() {
    std::wcout << L"  msvcrt.dll secure functions: scanning" << std::endl;
    {
      int number       = 0;
      char word[8]     = "#######";
      char letter      = 0;
      unsigned int hex = 0;
      const int got =
          ::sscanf_s("42 hello x ff", "%d %s %c %x", &number, word, 8u, &letter, 1u, &hex);
      CHECK(got == 4 && number == 42 && strcmp(word, "hello") == 0 && letter == 'x' && hex == 0xff,
            L"sscanf_s assigned " << got << L" and read " << number << L", \"" << word << L"\", "
                                  << static_cast<int>(letter) << L", " << hex);
    }
    {
      int number      = 0;
      wchar_t word[8] = L"#######";
      const int got   = ::swscanf_s(L"-7 wide", L"%d %s", &number, word, 8u);
      CHECK(got == 2 && number == -7 && wcscmp(word, L"wide") == 0,
            L"swscanf_s assigned " << got << L" and read " << number);
    }
    {
      // A word that does not fit ends the scan and leaves the buffer empty.
      char word[4]  = "###";
      int number    = -1;
      const int got = ::sscanf_s("toolongword 5", "%s %d", word, 4u, &number);
      CHECK(got == 0 && word[0] == 0 && number == -1,
            L"sscanf_s with a word too long for its buffer assigned " << got);
    }
    {
      int number = 0;
      CHECK(::_snscanf_s("123456", 3, "%d", &number) == 1 && number == 123,
            L"_snscanf_s over three characters read " << number);
      number = 0;
      CHECK(::_snwscanf_s(L"123456", 2, L"%d", &number) == 1 && number == 12,
            L"_snwscanf_s over two characters read " << number);
    }
    {
      wchar_t path[MAX_PATH] = {};
      HANDLE made            = MakeTempFile(path, 0, 0);
      if (made != INVALID_HANDLE_VALUE) {
        const char kText[] = "17 file\r\n";
        DWORD written      = 0;
        ::WriteFile(made, kText, sizeof(kText) - 1, &written, nullptr);
        ::CloseHandle(made);
        if (FILE* file = _wfopen(path, L"r")) {
          int number    = 0;
          char word[8]  = "#######";
          const int got = ::fscanf_s(file, "%d %s", &number, word, 8u);
          CHECK(got == 2 && number == 17 && strcmp(word, "file") == 0,
                L"fscanf_s assigned " << got << L" and read " << number);
          fclose(file);
        }
        if (FILE* file = _wfopen(path, L"r")) {
          int number      = 0;
          wchar_t word[8] = L"#######";
          const int got   = ::fwscanf_s(file, L"%d %s", &number, word, 8u);
          CHECK(got == 2 && number == 17 && wcscmp(word, L"file") == 0,
                L"fwscanf_s assigned " << got << L" and read " << number);
          fclose(file);
        }
        ::DeleteFileW(path);
      }
    }
  }

 #if defined(WINWRAP_STATIC)

  // The real functions end the program over a bad argument unless a handler
  // is installed, and this one returns, which makes them return their error.
  void __cdecl IgnoreInvalidParameter(const wchar_t*,
                                      const wchar_t*,
                                      const wchar_t*,
                                      unsigned int,
                                      uintptr_t) {
  }

  // Runs one string function's fallback and the real one over every
  // combination below, and counts where they differ.
  //
  // `dest_length` is the string already in the destination, which only the
  // two that append read; 99 is a destination with no terminator in it. The
  // cases the fallback says are errors are only given to the real function
  // if `errors_are_safe`, since without a handler it would end the test.
  template <typename Char, typename Fallback, typename Real>
  void CompareStringFunction(const wchar_t* name,
                             Fallback fallback,
                             Real real,
                             bool takes_count,
                             bool errors_are_safe) {
    if (real == nullptr) {
      std::wcout << L"    " << name << L": not in this msvcrt.dll, nothing to compare with"
                 << std::endl;
      return;
    }
    constexpr size_t kBuffer      = 16;
    const size_t kSourceLengths[] = {0, 1, 2, 3, 4, 5, 7, 8, 9};
    const size_t kSizes[]         = {0, 1, 2, 3, 4, 5, 6, 8, 9, 10, 12};
    const size_t kDestLengths[]   = {0, 1, 3, 5, 99};
    // One pass with a count nothing reads, for the functions that take none.
    const std::vector<size_t> counts =
        takes_count ? std::vector<size_t>{0, 1, 2, 3, 4, 5, 7, 8, 9, 20, _TRUNCATE}
                    : std::vector<size_t>{0};
    int compared = 0, skipped = 0, different = 0;

    for (int null_source = 0; null_source < 2; ++null_source) {
      for (size_t source_length : kSourceLengths) {
        for (size_t size : kSizes) {
          for (int null_dest = 0; null_dest < 2; ++null_dest) {
            for (size_t dest_length : kDestLengths) {
              for (size_t count : counts) {
                Char source[kBuffer] = {};
                for (size_t i = 0; i < source_length; ++i) {
                  source[i] = static_cast<Char>('a' + i);
                }
                Char ours[kBuffer], theirs[kBuffer];
                for (size_t i = 0; i < kBuffer; ++i) {
                  const bool filler = dest_length == 99 || i > dest_length;
                  ours[i] = theirs[i] = filler             ? static_cast<Char>('#')
                                        : i == dest_length ? 0
                                                           : static_cast<Char>('A' + i);
                }
                const Char* src = null_source ? nullptr : source;

                errno                  = 0;
                const errno_t our_code = fallback(null_dest ? nullptr : ours, size, src, count);
                const int our_errno    = errno;
                if (our_code != 0 && our_code != STRUNCATE && !errors_are_safe) {
                  ++skipped;
                  continue;
                }
                errno                    = 0;
                const errno_t their_code = real(null_dest ? nullptr : theirs, size, src, count);
                const int their_errno    = errno;
                ++compared;

                if (our_code != their_code || our_errno != their_errno ||
                    !SameString(ours, theirs, kBuffer)) {
                  if (++different <= 5) {
                    CHECK(false, name << L": source " << (null_source ? L"null" : L"of ")
                                      << source_length << L", size " << size
                                      << (null_dest ? L" (null)" : L"") << L", destination holding "
                                      << dest_length << L", count " << static_cast<long long>(count)
                                      << L": msvcrt.dll gave " << their_code << L" (errno "
                                      << their_errno << L"), the fallback " << our_code
                                      << L" (errno " << our_errno << L")");
                  } else {
                    ++g_failures;
                  }
                }
              }
            }
          }
        }
      }
    }
    std::wcout << L"    " << name << L": " << compared << L" cases compared with msvcrt.dll, "
               << different << L" different";
    if (skipped != 0) {
      std::wcout << L" (" << skipped << L" error cases not tried: no handler to install)";
    }
    std::wcout << std::endl;
  }

  // The three- and four-argument functions through one signature, so that
  // CompareStringFunction is written once.
  template <typename Char>
  using Counted = errno_t(__cdecl*)(Char*, size_t, const Char*, size_t);
  template <typename Char>
  using Uncounted = errno_t(__cdecl*)(Char*, size_t, const Char*);

  template <typename Char>
  struct DropCount {
    Uncounted<Char> function;
    explicit operator bool() const { return function != nullptr; }
    bool operator==(std::nullptr_t) const { return function == nullptr; }
    errno_t operator()(Char* dest, size_t size, const Char* src, size_t) const {
      return function(dest, size, src);
    }
  };

  struct SplitResult {
    errno_t code;
    wchar_t drive[40], dir[40], fname[40], ext[40];
  };

  template <typename Fn>
  SplitResult Split(Fn function,
                    const wchar_t* path,
                    size_t drive,
                    size_t dir,
                    size_t fname,
                    size_t ext) {
    SplitResult result;
    for (wchar_t* buffer : {result.drive, result.dir, result.fname, result.ext}) {
      for (int i = 0; i < 40; ++i) {
        buffer[i] = L'#';
      }
    }
    result.code =
        function(path, drive ? result.drive : nullptr, drive, dir ? result.dir : nullptr, dir,
                 fname ? result.fname : nullptr, fname, ext ? result.ext : nullptr, ext);
    return result;
  }

  int CallVswprintf(int(__cdecl* function)(wchar_t*, size_t, const wchar_t*, va_list),
                    wchar_t* dest,
                    size_t size,
                    const wchar_t* format,
                    ...) {
    va_list arguments;
    va_start(arguments, format);
    const int written = function(dest, size, format, arguments);
    va_end(arguments);
    return written;
  }

  // The fallbacks by themselves. Static form only: winwrap.dll does not
  // export them, having no caller for them but this.
  void TestCrtSecureFallbacks() {
    std::wcout << L"  msvcrt.dll secure string functions, the fallbacks" << std::endl;
    namespace fallback = ::winwrap::crt_fallback;

    // --- The fallbacks, on the cases the real functions are documented by --
    //
    // On every Windows, the ones that have the real functions included,
    // since the fallbacks are reached directly. Errors too: a fallback
    // returns where the real function would call the handler.
    {
      wchar_t buffer[4] = L"###";
      errno             = 0;
      CHECK(fallback::wcscpy_s(buffer, 4, L"abcd") == ERANGE && buffer[0] == 0 && errno == ERANGE,
            L"wcscpy_s fallback: a source that does not fit should be ERANGE and empty the "
            L"destination");
      CHECK(fallback::wcscpy_s(buffer, 4, L"abc") == 0 && wcscmp(buffer, L"abc") == 0,
            L"wcscpy_s fallback: a source that exactly fits");
      CHECK(fallback::wcscpy_s(nullptr, 4, L"a") == EINVAL, L"wcscpy_s fallback: null destination");
      CHECK(fallback::wcscpy_s(buffer, 0, L"a") == EINVAL, L"wcscpy_s fallback: size of zero");
      wcscpy(buffer, L"abc");
      CHECK(fallback::wcscpy_s(buffer, 4, nullptr) == EINVAL && buffer[0] == 0,
            L"wcscpy_s fallback: null source should be EINVAL and empty the destination");

      // Three characters and no room for the terminator: an error unless
      // truncation was asked for.
      CHECK(fallback::wcsncpy_s(buffer, 3, L"abcdef", 3) == ERANGE && buffer[0] == 0,
            L"wcsncpy_s fallback: count that leaves no room for the terminator");
      CHECK(fallback::wcsncpy_s(buffer, 4, L"abcdef", 3) == 0 && wcscmp(buffer, L"abc") == 0,
            L"wcsncpy_s fallback: count that exactly fits");
      CHECK(fallback::wcsncpy_s(buffer, 4, L"abcdef", _TRUNCATE) == STRUNCATE &&
                wcscmp(buffer, L"abc") == 0,
            L"wcsncpy_s fallback: _TRUNCATE");
      CHECK(fallback::wcsncpy_s(buffer, 4, nullptr, 0) == 0 && buffer[0] == 0,
            L"wcsncpy_s fallback: a count of zero empties the destination and ignores the source");
      CHECK(fallback::wcsncpy_s(nullptr, 0, nullptr, 0) == 0,
            L"wcsncpy_s fallback: nothing to nowhere is allowed");

      wchar_t unterminated[4] = {L'a', L'b', L'c', L'd'};
      CHECK(fallback::wcscat_s(unterminated, 4, L"x") == EINVAL && unterminated[0] == 0,
            L"wcscat_s fallback: an unterminated destination should be EINVAL, not ERANGE");
      wcscpy(buffer, L"ab");
      CHECK(fallback::wcscat_s(buffer, 4, L"cd") == ERANGE && buffer[0] == 0,
            L"wcscat_s fallback: an append that does not fit");
      wcscpy(buffer, L"ab");
      CHECK(fallback::wcsncat_s(buffer, 4, L"cdef", _TRUNCATE) == STRUNCATE &&
                wcscmp(buffer, L"abc") == 0,
            L"wcsncat_s fallback: _TRUNCATE");
      wcscpy(buffer, L"ab");
      CHECK(fallback::wcsncat_s(buffer, 4, nullptr, 0) == 0 && wcscmp(buffer, L"ab") == 0,
            L"wcsncat_s fallback: a count of zero leaves the destination and ignores the source");

      char narrow[4] = "###";
      CHECK(fallback::strcpy_s(narrow, 4, "abcd") == ERANGE && narrow[0] == 0,
            L"strcpy_s fallback");
      CHECK(fallback::strncpy_s(narrow, 4, "abcdef", _TRUNCATE) == STRUNCATE &&
                strcmp(narrow, "abc") == 0,
            L"strncpy_s fallback");
      strcpy(narrow, "ab");
      CHECK(fallback::strcat_s(narrow, 4, "c") == 0 && strcmp(narrow, "abc") == 0,
            L"strcat_s fallback");
      strcpy(narrow, "ab");
      CHECK(fallback::strncat_s(narrow, 4, "cdef", 1) == 0 && strcmp(narrow, "abc") == 0,
            L"strncat_s fallback");

      wchar_t text[8] = L"#######";
      errno           = 0;
      CHECK(CallVswprintf(fallback::vswprintf_s, text, 8, L"%s", L"12345678") == -1 &&
                text[0] == 0 && errno == ERANGE,
            L"vswprintf_s fallback: output that does not fit should be -1, ERANGE and an empty "
            L"buffer");
      // Seven characters fill the buffer with no room for a terminator,
      // which the function underneath reports as success.
      CHECK(CallVswprintf(fallback::vswprintf_s, text, 7, L"%s", L"1234567") == -1 && text[0] == 0,
            L"vswprintf_s fallback: output that leaves no room for the terminator");
      CHECK(CallVswprintf(fallback::vswprintf_s, text, 8, L"%s", L"1234567") == 7 &&
                wcscmp(text, L"1234567") == 0,
            L"vswprintf_s fallback: output that exactly fits");
      CHECK(CallVswprintf(fallback::vswprintf_s, text, 8, nullptr) == -1,
            L"vswprintf_s fallback: null format");

      const SplitResult whole =
          Split(fallback::_wsplitpath_s, L"C:\\dir\\file.txt", 40, 40, 40, 40);
      CHECK(whole.code == 0 && wcscmp(whole.drive, L"C:") == 0 &&
                wcscmp(whole.dir, L"\\dir\\") == 0 && wcscmp(whole.fname, L"file") == 0 &&
                wcscmp(whole.ext, L".txt") == 0,
            L"_wsplitpath_s fallback returned " << whole.code << L": \"" << whole.drive << L"\" \""
                                                << whole.dir << L"\" \"" << whole.fname << L"\" \""
                                                << whole.ext << L"\"");
      // A dot in a directory name is not an extension.
      const SplitResult dotted = Split(fallback::_wsplitpath_s, L"dir.d\\file", 40, 40, 40, 40);
      CHECK(dotted.code == 0 && wcscmp(dotted.dir, L"dir.d\\") == 0 &&
                wcscmp(dotted.fname, L"file") == 0 && dotted.ext[0] == 0,
            L"_wsplitpath_s fallback: a dot before the last slash");
      // One piece too small empties all four.
      const SplitResult small = Split(fallback::_wsplitpath_s, L"C:\\dir\\file.txt", 40, 40, 4, 40);
      CHECK(small.code == ERANGE && small.drive[0] == 0 && small.dir[0] == 0 &&
                small.fname[0] == 0 && small.ext[0] == 0,
            L"_wsplitpath_s fallback: a name that does not fit should be ERANGE and empty every "
            L"buffer, returned "
                << small.code);
      wchar_t stray[4] = L"###";
      CHECK(fallback::_wsplitpath_s(L"a", stray, 0, nullptr, 0, nullptr, 0, nullptr, 0) == EINVAL,
            L"_wsplitpath_s fallback: a buffer with a size of zero");
    }

    // --- The fallbacks against the real functions --------------------------
    //
    // The only check of the fallbacks that does not rest on a reading of the
    // documentation, and only possible where msvcrt.dll has the real ones:
    // Vista and later. On XP there is nothing to compare with, and on Wine
    // the comparison would be with Wine's own reimplementation, which
    // differs from Microsoft's in corners of its own.
    if (IsRunningOnWine()) {
      std::wcout << L"    Not compared with msvcrt.dll: this one is Wine's" << std::endl;
      return;
    }
    using Handler =
        void(__cdecl*)(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, uintptr_t);
    const auto set_handler =
        MsvcrtExport<Handler(__cdecl*)(Handler)>("_set_invalid_parameter_handler");
    Handler previous = nullptr;
    if (set_handler != nullptr) {
      previous = set_handler(IgnoreInvalidParameter);
    }
    const bool errors_are_safe = set_handler != nullptr;

    CompareStringFunction<char>(L"strcpy_s", DropCount<char>{fallback::strcpy_s},
                                DropCount<char>{MsvcrtExport<Uncounted<char>>("strcpy_s")}, false,
                                errors_are_safe);
    CompareStringFunction<wchar_t>(L"wcscpy_s", DropCount<wchar_t>{fallback::wcscpy_s},
                                   DropCount<wchar_t>{MsvcrtExport<Uncounted<wchar_t>>("wcscpy_s")},
                                   false, errors_are_safe);
    CompareStringFunction<char>(L"strcat_s", DropCount<char>{fallback::strcat_s},
                                DropCount<char>{MsvcrtExport<Uncounted<char>>("strcat_s")}, false,
                                errors_are_safe);
    CompareStringFunction<wchar_t>(L"wcscat_s", DropCount<wchar_t>{fallback::wcscat_s},
                                   DropCount<wchar_t>{MsvcrtExport<Uncounted<wchar_t>>("wcscat_s")},
                                   false, errors_are_safe);
    CompareStringFunction<char>(L"strncpy_s", fallback::strncpy_s,
                                MsvcrtExport<Counted<char>>("strncpy_s"), true, errors_are_safe);
    CompareStringFunction<wchar_t>(L"wcsncpy_s", fallback::wcsncpy_s,
                                   MsvcrtExport<Counted<wchar_t>>("wcsncpy_s"), true,
                                   errors_are_safe);
    CompareStringFunction<char>(L"strncat_s", fallback::strncat_s,
                                MsvcrtExport<Counted<char>>("strncat_s"), true, errors_are_safe);
    CompareStringFunction<wchar_t>(L"wcsncat_s", fallback::wcsncat_s,
                                   MsvcrtExport<Counted<wchar_t>>("wcsncat_s"), true,
                                   errors_are_safe);

    using SplitFn = errno_t(__cdecl*)(const wchar_t*, wchar_t*, size_t, wchar_t*, size_t, wchar_t*,
                                      size_t, wchar_t*, size_t);
    if (const auto real_split = MsvcrtExport<SplitFn>("_wsplitpath_s")) {
      const wchar_t* const kPaths[] = {L"",
                                       L"C:",
                                       L"C:\\",
                                       L"C:\\dir\\file.txt",
                                       L"C:/dir/sub/file.tar.gz",
                                       L"file",
                                       L"file.",
                                       L".hidden",
                                       L"dir\\",
                                       L"dir.d\\file",
                                       L"C:file",
                                       L"CD:\\x",
                                       L":",
                                       L"..",
                                       L"C:\\a.b\\",
                                       L"x:y:z.q",
                                       L"/",
                                       L".",
                                       L"\\\\server\\share\\f.x",
                                       L"\\\\?\\C:\\dir\\f.txt"};
      const size_t kSizes[]         = {0, 1, 2, 3, 4, 5, 8, 40};
      int compared = 0, skipped = 0, different = 0, prefix_skipped = 0;
      for (const wchar_t* path : kPaths) {
        // The runtime has not always agreed with itself about a path that
        // starts with \\?\. Vista's msvcrt.dll steps over the prefix and
        // splits what follows it; Windows 10's splits the path as it stands,
        // which is what the fallback does. Either is the real function.
        const bool has_prefix = wcsncmp(path, L"\\\\?\\", 4) == 0;
        for (size_t drive : kSizes) {
          for (size_t dir : kSizes) {
            for (size_t fname : kSizes) {
              for (size_t ext : kSizes) {
                const SplitResult ours =
                    Split(fallback::_wsplitpath_s, path, drive, dir, fname, ext);
                if (ours.code != 0 && !errors_are_safe) {
                  ++skipped;
                  continue;
                }
                const SplitResult theirs = Split(real_split, path, drive, dir, fname, ext);
                ++compared;
                const auto same = [&](const SplitResult& a, const SplitResult& b) {
                  return a.code == b.code && (!drive || SameString(a.drive, b.drive, 40)) &&
                         (!dir || SameString(a.dir, b.dir, 40)) &&
                         (!fname || SameString(a.fname, b.fname, 40)) &&
                         (!ext || SameString(a.ext, b.ext, 40));
                };
                if (same(ours, theirs)) {
                  continue;
                }
                if (has_prefix &&
                    same(Split(fallback::_wsplitpath_s, path + 4, drive, dir, fname, ext),
                         theirs)) {
                  ++prefix_skipped;
                  continue;
                }
                {
                  if (++different <= 5) {
                    CHECK(false, L"_wsplitpath_s: \""
                                     << path << L"\" into buffers of " << drive << L", " << dir
                                     << L", " << fname << L", " << ext << L": msvcrt.dll gave "
                                     << theirs.code << L" \"" << (drive ? theirs.drive : L"")
                                     << L"\" \"" << (dir ? theirs.dir : L"") << L"\", the fallback "
                                     << ours.code << L" \"" << (drive ? ours.drive : L"")
                                     << L"\" \"" << (dir ? ours.dir : L"") << L"\"");
                  } else {
                    ++g_failures;
                  }
                }
              }
            }
          }
        }
      }
      std::wcout << L"    _wsplitpath_s: " << compared << L" cases compared with msvcrt.dll, "
                 << different << L" different";
      if (skipped != 0) {
        std::wcout << L" (" << skipped << L" error cases not tried: no handler to install)";
      }
      std::wcout << std::endl;
      if (prefix_skipped != 0) {
        std::wcout << L"    this msvcrt.dll steps over a \\\\?\\ prefix, which the fallback keeps ("
                   << prefix_skipped << L" cases)" << std::endl;
      }
    }

    using VswprintfFn = int(__cdecl*)(wchar_t*, size_t, const wchar_t*, va_list);
    if (const auto real_vswprintf = MsvcrtExport<VswprintfFn>("vswprintf_s")) {
      const wchar_t* const kFormats[] = {L"", L"x", L"%d", L"ab%dcd", L"%5d", L"%s|%d", L"%ls!"};
      const size_t kSizes[]           = {1, 2, 5, 6, 7, 8, 9, 20};
      const int kValues[]             = {0, 7, 123456, -5};
      int compared = 0, skipped = 0, different = 0;
      for (const wchar_t* format : kFormats) {
        for (size_t size : kSizes) {
          for (int value : kValues) {
            const bool has_string = wcschr(format, L's') != nullptr;
            wchar_t ours[24], theirs[24];
            for (int i = 0; i < 24; ++i) {
              ours[i] = theirs[i] = L'#';
            }
            errno = 0;
            const int our_result =
                has_string ? CallVswprintf(fallback::vswprintf_s, ours, size, format, L"hey", value)
                           : CallVswprintf(fallback::vswprintf_s, ours, size, format, value);
            const int our_errno = errno;
            if (our_result < 0 && !errors_are_safe) {
              ++skipped;
              continue;
            }
            errno = 0;
            const int their_result =
                has_string ? CallVswprintf(real_vswprintf, theirs, size, format, L"hey", value)
                           : CallVswprintf(real_vswprintf, theirs, size, format, value);
            const int their_errno = errno;
            ++compared;
            if (our_result != their_result || !SameString(ours, theirs, 24) ||
                (our_result < 0 && our_errno != their_errno)) {
              if (++different <= 5) {
                CHECK(false, L"vswprintf_s: \"" << format << L"\" with " << value << L" into "
                                                << size << L": msvcrt.dll gave " << their_result
                                                << L" (errno " << their_errno << L"), the fallback "
                                                << our_result << L" (errno " << our_errno << L")");
              } else {
                ++g_failures;
              }
            }
          }
        }
      }
      std::wcout << L"    vswprintf_s: " << compared << L" cases compared with msvcrt.dll, "
                 << different << L" different";
      if (skipped != 0) {
        std::wcout << L" (" << skipped << L" error cases not tried: no handler to install)";
      }
      std::wcout << std::endl;
    }

    if (set_handler != nullptr) {
      set_handler(previous);
    }
  }

  // The second batch of fallbacks: first on the corners, which a fallback
  // returns from where the real function would call the handler, and then
  // beside msvcrt.dll's own on a Windows that has them.
  void TestCrtSecureMoreFallbacks() {
    std::wcout << L"  msvcrt.dll secure functions: paths, numbers, formatting, files, the "
               << L"fallbacks" << std::endl;
    namespace fallback = ::winwrap::crt_fallback;

    {
      char text[8] = "#######";
      CHECK(fallback::_itoa_s(12345, text, 5, 10) == ERANGE && text[0] == 0,
            L"_itoa_s fallback: digits that leave no room for the terminator");
      CHECK(fallback::_itoa_s(1234, text, 5, 10) == 0 && strcmp(text, "1234") == 0,
            L"_itoa_s fallback: digits that exactly fit");
      CHECK(fallback::_itoa_s(-1, text, 2, 10) == ERANGE, L"_itoa_s fallback: no room for a sign");
      CHECK(
          fallback::_itoa_s(1, text, 8, 1) == EINVAL && fallback::_itoa_s(1, text, 8, 37) == EINVAL,
          L"_itoa_s fallback: a base outside 2 to 36");
      CHECK(fallback::_itoa_s(1, nullptr, 8, 10) == EINVAL &&
                fallback::_itoa_s(1, text, 0, 10) == EINVAL,
            L"_itoa_s fallback: no buffer");
      CHECK(fallback::_itoa_s(-255, text, 8, 10) == 0 && strcmp(text, "-255") == 0,
            L"_itoa_s fallback: a negative number in base ten");
      char wide_enough[40];
      CHECK(
          fallback::_itoa_s(-255, wide_enough, 40, 16) == 0 && strcmp(wide_enough, "ffffff01") == 0,
          L"_itoa_s fallback: a negative number in base 16 gave \"" << wide_enough << L"\"");
      CHECK(fallback::_i64toa_s(-255, wide_enough, 40, 16) == 0 &&
                strcmp(wide_enough, "ffffffffffffff01") == 0,
            L"_i64toa_s fallback: a negative number in base 16 gave \"" << wide_enough << L"\"");
    }
    {
      char path[16];
      CHECK(fallback::_makepath_s(path, 16, "cd", "dir", "name", "e") == 0 &&
                strcmp(path, "c:dir\\name.e") == 0,
            L"_makepath_s fallback gave \"" << path << L"\"");
      CHECK(
          fallback::_makepath_s(path, 16, nullptr, nullptr, nullptr, nullptr) == 0 && path[0] == 0,
          L"_makepath_s fallback: no pieces at all");
      CHECK(fallback::_makepath_s(path, 16, "", "dir\\", "", ".e") == 0 &&
                strcmp(path, "dir\\.e") == 0,
            L"_makepath_s fallback: a slash and a dot already there gave \"" << path << L"\"");
      strcpy(path, "###");
      CHECK(fallback::_makepath_s(path, 8, "c", "dir", "name", "e") == ERANGE && path[0] == 0,
            L"_makepath_s fallback: a path that does not fit");
      CHECK(fallback::_makepath_s(path, 13, "c", "dir", "name", "e") == 0,
            L"_makepath_s fallback: a path that exactly fits");
      CHECK(fallback::_makepath_s(path, 12, "c", "dir", "name", "e") == ERANGE,
            L"_makepath_s fallback: a path one character too long");
    }
    {
      char drive[4], dir[16], fname[16], ext[8];
      CHECK(fallback::_splitpath_s("C:\\a.b\\c.d.e", drive, 4, dir, 16, fname, 16, ext, 8) == 0 &&
                strcmp(drive, "C:") == 0 && strcmp(dir, "\\a.b\\") == 0 &&
                strcmp(fname, "c.d") == 0 && strcmp(ext, ".e") == 0,
            L"_splitpath_s fallback");
      CHECK(fallback::_splitpath_s("C:\\dir\\file.txt", drive, 4, dir, 4, fname, 16, ext, 8) ==
                    ERANGE &&
                drive[0] == 0 && fname[0] == 0,
            L"_splitpath_s fallback: a directory that does not fit empties every piece");
    }
    {
      char* context = nullptr;
      errno         = 0;
      CHECK(fallback::strtok_s(nullptr, ",", &context) == nullptr && errno == EINVAL,
            L"strtok_s fallback: nothing to continue from");
      char text[] = ",,,";
      CHECK(fallback::strtok_s(text, ",", &context) == nullptr,
            L"strtok_s fallback: only delimiters");
      char whole[]      = "abc";
      const char* token = fallback::strtok_s(whole, ",", &context);
      CHECK(token && strcmp(token, "abc") == 0 &&
                fallback::strtok_s(nullptr, ",", &context) == nullptr,
            L"strtok_s fallback: no delimiter in the string");
    }
    {
      char unterminated[4] = {'A', 'B', 'C', 'D'};
      CHECK(fallback::_strlwr_s(unterminated, 4) == EINVAL && unterminated[0] == 0,
            L"_strlwr_s fallback: a string that does not end inside its size");
      CHECK(fallback::_strupr_s(nullptr, 4) == EINVAL, L"_strupr_s fallback: null");
    }
    {
      const auto format = [](char* dest, size_t size, size_t count, const char* text, ...) {
        va_list arguments;
        va_start(arguments, text);
        const int result =
            ::winwrap::crt_fallback::_vsnprintf_s(dest, size, count, text, arguments);
        va_end(arguments);
        return result;
      };
      char text[8] = "#######";
      errno        = 0;
      CHECK(format(text, 8, 8, "%s", "0123456789") == -1 && text[0] == 0 && errno == ERANGE,
            L"_vsnprintf_s fallback: output that does not fit should be -1, ERANGE and an empty "
            L"buffer");
      CHECK(format(text, 8, 7, "%s", "0123456789") == -1 && strcmp(text, "0123456") == 0,
            L"_vsnprintf_s fallback: a count of one less than the buffer cuts there");
      CHECK(format(text, 8, 8, "%s", "0123456") == 7 && strcmp(text, "0123456") == 0,
            L"_vsnprintf_s fallback: output that exactly fits");
      CHECK(format(text, 8, 3, "%s", "012") == 3 && strcmp(text, "012") == 0,
            L"_vsnprintf_s fallback: output of exactly the count");
      CHECK(format(nullptr, 0, 0, "%s", "x") == 0, L"_vsnprintf_s fallback: nothing to nowhere");
      CHECK(format(text, 8, 8, nullptr) == -1, L"_vsnprintf_s fallback: null format");
    }
    {
      const auto format = [](wchar_t* dest, size_t size, size_t count, const wchar_t* text, ...) {
        va_list arguments;
        va_start(arguments, text);
        const int result =
            ::winwrap::crt_fallback::_vsnwprintf_s(dest, size, count, text, arguments);
        va_end(arguments);
        return result;
      };
      wchar_t text[8] = L"#######";
      errno           = 0;
      CHECK(format(text, 8, 8, L"%s", L"0123456789") == -1 && text[0] == 0 && errno == ERANGE,
            L"_vsnwprintf_s fallback: output that does not fit should be -1, ERANGE and an empty "
            L"buffer");
      CHECK(format(text, 8, 7, L"%s", L"0123456789") == -1 && wcscmp(text, L"0123456") == 0,
            L"_vsnwprintf_s fallback: a count of one less than the buffer cuts there");
      CHECK(format(text, 8, _TRUNCATE, L"%s", L"0123456789") == -1 && wcscmp(text, L"0123456") == 0,
            L"_vsnwprintf_s fallback: _TRUNCATE cuts at the buffer");
      CHECK(format(text, 8, 8, L"%s", L"0123456") == 7 && wcscmp(text, L"0123456") == 0,
            L"_vsnwprintf_s fallback: output that exactly fits");
      CHECK(format(text, 8, 3, L"%s", L"012") == 3 && wcscmp(text, L"012") == 0,
            L"_vsnwprintf_s fallback: output of exactly the count");
      CHECK(format(nullptr, 0, 0, L"%s", L"x") == 0, L"_vsnwprintf_s fallback: nothing to nowhere");
      CHECK(format(text, 8, 8, nullptr) == -1, L"_vsnwprintf_s fallback: null format");
    }
    {
      FILE* file = reinterpret_cast<FILE*>(1);
      CHECK(fallback::fopen_s(&file, nullptr, "r") == EINVAL && file == nullptr,
            L"fopen_s fallback: null name");
      CHECK(fallback::fopen_s(nullptr, "x", "r") == EINVAL, L"fopen_s fallback: nowhere to put it");
    }
    {
      wchar_t wide[4]  = L"###";
      size_t converted = 99;
      CHECK(fallback::mbstowcs_s(&converted, wide, 4, "abcdef", 6) == ERANGE && wide[0] == 0 &&
                converted == 0,
            L"mbstowcs_s fallback: a string that does not fit");
      CHECK(fallback::mbstowcs_s(&converted, wide, 4, "abcdef", 3) == 0 && converted == 4 &&
                wcscmp(wide, L"abc") == 0,
            L"mbstowcs_s fallback: a count that exactly fits reported " << converted);
      CHECK(fallback::mbstowcs_s(&converted, wide, 0, "a", 1) == EINVAL &&
                fallback::mbstowcs_s(&converted, nullptr, 4, "a", 1) == EINVAL,
            L"mbstowcs_s fallback: a buffer without a size, and a size without a buffer");
      char narrow[4] = "###";
      CHECK(fallback::wcstombs_s(&converted, narrow, 4, L"abcdef", _TRUNCATE) == STRUNCATE &&
                converted == 4 && strcmp(narrow, "abc") == 0,
            L"wcstombs_s fallback: _TRUNCATE reported " << converted);
    }

    // The sharing the fallback asks for itself, which the system's function
    // is not there to show on XP.
    {
      wchar_t path[MAX_PATH] = {};
      HANDLE made            = MakeTempFile(path, 0, 0);
      if (made != INVALID_HANDLE_VALUE) {
        ::CloseHandle(made);
        FILE* writer = nullptr;
        FILE* second = nullptr;
        CHECK(fallback::_wfopen_s(&writer, path, L"r+") == 0 && writer != nullptr,
              L"_wfopen_s fallback: could not open for update");
        CHECK(fallback::_wfopen_s(&second, path, L"r") != 0 && second == nullptr,
              L"_wfopen_s fallback: opened a file that is open for update");
        if (second) {
          fclose(second);
        }
        if (writer) {
          fclose(writer);
        }
        FILE* reader = nullptr;
        second       = nullptr;
        CHECK(fallback::_wfopen_s(&reader, path, L"r") == 0 &&
                  fallback::_wfopen_s(&second, path, L"rb") == 0,
              L"_wfopen_s fallback: two readers of one file");
        writer = nullptr;
        CHECK(fallback::_wfopen_s(&writer, path, L"a") != 0 && writer == nullptr,
              L"_wfopen_s fallback: opened for writing a file that is being read");
        for (FILE* file : {reader, second, writer}) {
          if (file) {
            fclose(file);
          }
        }
        ::DeleteFileW(path);
      }
    }

    // --- Beside msvcrt.dll's own -------------------------------------------
    //
    // Only calls the real function returns from by itself: an error case
    // would end the test, there being no handler to install in msvcrt.dll.
    // Not on Wine, as for the first batch.
    if (IsRunningOnWine()) {
      std::wcout << L"    Not compared with msvcrt.dll: this one is Wine's" << std::endl;
      return;
    }
    {
      using ToNarrow         = errno_t(__cdecl*)(long long, char*, size_t, int);
      using IntToNarrow      = errno_t(__cdecl*)(int, char*, size_t, int);
      const auto real_itoa   = MsvcrtExport<IntToNarrow>("_itoa_s");
      const auto real_i64toa = MsvcrtExport<ToNarrow>("_i64toa_s");
      if (real_itoa && real_i64toa) {
        const long long kValues[] = {0,
                                     1,
                                     -1,
                                     9,
                                     10,
                                     35,
                                     36,
                                     255,
                                     -255,
                                     2147483647LL,
                                     -2147483647LL - 1,
                                     9223372036854775807LL,
                                     -9223372036854775807LL - 1};
        int compared = 0, different = 0;
        for (const long long value : kValues) {
          for (int radix = 2; radix <= 36; ++radix) {
            for (const size_t size : {size_t{2}, size_t{9}, size_t{12}, size_t{34}, size_t{70}}) {
              char ours[72] = {}, theirs[72] = {};
              if (fallback::_i64toa_s(value, ours, size, radix) == 0) {
                ++compared;
                if (real_i64toa(value, theirs, size, radix) != 0 || strcmp(ours, theirs) != 0) {
                  ++different;
                }
              }
              const int small = static_cast<int>(value);
              if (fallback::_itoa_s(small, ours, size, radix) == 0) {
                ++compared;
                if (real_itoa(small, theirs, size, radix) != 0 || strcmp(ours, theirs) != 0) {
                  ++different;
                }
              }
            }
          }
        }
        CHECK(different == 0, L"_itoa_s and _i64toa_s differ from msvcrt.dll's");
        std::wcout << L"    _itoa_s, _i64toa_s: " << compared
                   << L" cases compared with msvcrt.dll, " << different << L" different"
                   << std::endl;
      } else {
        std::wcout << L"    _itoa_s: not in this msvcrt.dll, nothing to compare with" << std::endl;
      }
    }
    {
      using MakeFn =
          errno_t(__cdecl*)(char*, size_t, const char*, const char*, const char*, const char*);
      if (const auto real_make = MsvcrtExport<MakeFn>("_makepath_s")) {
        const char* const kDrives[] = {nullptr, "", "c", "c:", "cd"};
        const char* const kDirs[]   = {nullptr, "", "dir", "dir\\", "dir/", "\\a\\b"};
        const char* const kNames[]  = {nullptr, "", "name", "na.me"};
        const char* const kExts[]   = {nullptr, "", "e", ".e", ".tar.gz"};
        int compared = 0, different = 0;
        for (const char* drive : kDrives) {
          for (const char* dir : kDirs) {
            for (const char* name : kNames) {
              for (const char* ext : kExts) {
                for (const size_t size :
                     {size_t{1}, size_t{4}, size_t{9}, size_t{14}, size_t{40}}) {
                  char ours[40] = {}, theirs[40] = {};
                  if (fallback::_makepath_s(ours, size, drive, dir, name, ext) != 0) {
                    continue;
                  }
                  ++compared;
                  if (real_make(theirs, size, drive, dir, name, ext) != 0 ||
                      strcmp(ours, theirs) != 0) {
                    if (++different <= 3) {
                      CHECK(false, L"_makepath_s into " << size << L": msvcrt.dll gave \"" << theirs
                                                        << L"\", the fallback \"" << ours << L"\"");
                    } else {
                      ++g_failures;
                    }
                  }
                }
              }
            }
          }
        }
        std::wcout << L"    _makepath_s: " << compared << L" cases compared with msvcrt.dll, "
                   << different << L" different" << std::endl;
      } else {
        std::wcout << L"    _makepath_s: not in this msvcrt.dll, nothing to compare with"
                   << std::endl;
      }
    }
    {
      using FormatFn = int(__cdecl*)(char*, size_t, size_t, const char*, ...);
      if (const auto real_format = MsvcrtExport<FormatFn>("_snprintf_s")) {
        const auto ours_format = [](char* dest, size_t size, size_t count, const char* text, ...) {
          va_list arguments;
          va_start(arguments, text);
          const int result =
              ::winwrap::crt_fallback::_vsnprintf_s(dest, size, count, text, arguments);
          va_end(arguments);
          return result;
        };
        const size_t kCounts[] = {0, 1, 3, 4, 5, 7, 8, 40, _TRUNCATE};
        int compared = 0, skipped = 0, different = 0;
        for (const char* text : {"", "a", "abc", "abcd", "abcdefg", "abcdefgh", "abcdefghijkl"}) {
          for (const size_t size : {size_t{1}, size_t{4}, size_t{5}, size_t{8}, size_t{16}}) {
            for (const size_t count : kCounts) {
              char ours[16], theirs[16];
              memset(ours, '#', sizeof(ours));
              memset(theirs, '#', sizeof(theirs));
              errno          = 0;
              const int mine = ours_format(ours, size, count, "%s", text);
              if (mine == -1 && errno == ERANGE) {
                ++skipped;
                continue;
              }
              ++compared;
              const int real = real_format(theirs, size, count, "%s", text);
              if (mine != real || !SameString(ours, theirs, 16)) {
                if (++different <= 3) {
                  CHECK(false, L"_snprintf_s of \""
                                   << text << L"\" into " << size << L" with a count of " << count
                                   << L": msvcrt.dll gave " << real << L", the fallback " << mine);
                } else {
                  ++g_failures;
                }
              }
            }
          }
        }
        std::wcout << L"    _snprintf_s: " << compared << L" cases compared with msvcrt.dll, "
                   << different << L" different (" << skipped << L" error cases not tried)"
                   << std::endl;
      } else {
        std::wcout << L"    _snprintf_s: not in this msvcrt.dll, nothing to compare with"
                   << std::endl;
      }
    }
    {
      using ConvertFn = errno_t(__cdecl*)(size_t*, wchar_t*, size_t, const char*, size_t);
      if (const auto real_convert = MsvcrtExport<ConvertFn>("mbstowcs_s")) {
        const size_t kCounts[] = {0, 1, 3, 4, 7, 40, _TRUNCATE};
        int compared = 0, skipped = 0, different = 0;
        for (const char* text : {"", "a", "abc", "abcd", "abcdefgh"}) {
          for (const size_t size : {size_t{0}, size_t{1}, size_t{4}, size_t{5}, size_t{16}}) {
            for (const size_t count : kCounts) {
              wchar_t ours[16], theirs[16];
              for (int i = 0; i < 16; ++i) {
                ours[i] = theirs[i] = L'#';
              }
              size_t ours_count = 99, their_count = 99;
              const errno_t mine =
                  fallback::mbstowcs_s(&ours_count, size ? ours : nullptr, size, text, count);
              if (mine != 0 && mine != STRUNCATE) {
                ++skipped;
                continue;
              }
              ++compared;
              const errno_t real =
                  real_convert(&their_count, size ? theirs : nullptr, size, text, count);
              if (mine != real || ours_count != their_count ||
                  (size && !SameString(ours, theirs, 16))) {
                if (++different <= 3) {
                  CHECK(false, L"mbstowcs_s of \""
                                   << text << L"\" into " << size << L" with a count of " << count
                                   << L": msvcrt.dll gave " << real << L" and " << their_count
                                   << L", the fallback " << mine << L" and " << ours_count);
                } else {
                  ++g_failures;
                }
              }
            }
          }
        }
        std::wcout << L"    mbstowcs_s: " << compared << L" cases compared with msvcrt.dll, "
                   << different << L" different (" << skipped << L" error cases not tried)"
                   << std::endl;
      } else {
        std::wcout << L"    mbstowcs_s: not in this msvcrt.dll, nothing to compare with"
                   << std::endl;
      }
    }
  }

  // The third batch of fallbacks.
  void TestCrtSecureStreamsFallbacks() {
    std::wcout << L"  msvcrt.dll secure functions: streams, the environment, sorting, the "
               << L"fallbacks" << std::endl;
    namespace fallback = ::winwrap::crt_fallback;
    {
      const auto print = [](FILE* stream, const char* text, ...) {
        va_list arguments;
        va_start(arguments, text);
        const int result = ::winwrap::crt_fallback::vfprintf_s(stream, text, arguments);
        va_end(arguments);
        return result;
      };
      const auto wide_print = [](FILE* stream, const wchar_t* text, ...) {
        va_list arguments;
        va_start(arguments, text);
        const int result = ::winwrap::crt_fallback::vfwprintf_s(stream, text, arguments);
        va_end(arguments);
        return result;
      };
      errno = 0;
      CHECK(print(nullptr, "x") == -1 && errno == EINVAL, L"vfprintf_s fallback: no stream");
      wchar_t path[MAX_PATH] = {};
      HANDLE made            = MakeTempFile(path, 0, 0);
      if (made != INVALID_HANDLE_VALUE) {
        ::CloseHandle(made);
        if (FILE* file = _wfopen(path, L"w")) {
          CHECK(print(file, nullptr) == -1, L"vfprintf_s fallback: no format");
          // The runtime's own reading of a format: %I64d is its, and %s in a
          // wide format is a wide string.
          const int narrow = print(file, "%I64d-%s\n", 5000000000LL, "ok");
          fclose(file);
          CHECK(narrow == 14 && FirstLineOf(path) == "5000000000-ok",
                L"vfprintf_s fallback returned " << narrow);
        }
        if (FILE* file = _wfopen(path, L"w")) {
          const int wide = wide_print(file, L"%s-%d\n", L"wide", 7);
          fclose(file);
          CHECK(wide == 7 && FirstLineOf(path) == "wide-7",
                L"vfwprintf_s fallback returned " << wide);
        }
        FILE* moved = reinterpret_cast<FILE*>(1);
        CHECK(fallback::freopen_s(&moved, "x", "w", nullptr) == EINVAL && moved == nullptr,
              L"freopen_s fallback: no stream to reopen");
        ::DeleteFileW(path);
      }
    }
    {
      CHECK(fallback::_putenv_s("WW_TEST_FALLBACK", "abc") == 0, L"_putenv_s fallback");
      wchar_t value[8] = L"###";
      size_t needed    = 0;
      CHECK(fallback::_wgetenv_s(&needed, value, 8, L"WW_TEST_FALLBACK") == 0 && needed == 4 &&
                wcscmp(value, L"abc") == 0,
            L"_wgetenv_s fallback reported " << needed);
      CHECK(fallback::_wgetenv_s(&needed, value, 3, L"WW_TEST_FALLBACK") == ERANGE && needed == 4 &&
                value[0] == 0,
            L"_wgetenv_s fallback: a buffer too small should be ERANGE and say what it takes");
      needed = 0;
      CHECK(fallback::_wgetenv_s(&needed, nullptr, 0, L"WW_TEST_FALLBACK") == 0 && needed == 4,
            L"_wgetenv_s fallback: asked for the size alone reported " << needed);
      CHECK(
          fallback::_wgetenv_s(&needed, value, 8, L"WW_TEST_NO_SUCH_VARIABLE") == 0 && needed == 0,
          L"_wgetenv_s fallback: a variable that is not there is not an error");
      CHECK(fallback::_wgetenv_s(nullptr, value, 8, L"x") == EINVAL &&
                fallback::_wgetenv_s(&needed, value, 0, L"x") == EINVAL,
            L"_wgetenv_s fallback: nowhere to report to, and a buffer without a size");
      CHECK(fallback::_wputenv_s(L"WW_TEST_FALLBACK", L"") == 0 &&
                fallback::_wgetenv_s(&needed, value, 8, L"WW_TEST_FALLBACK") == 0 && needed == 0,
            L"_wputenv_s fallback: an empty value removes the variable");
      CHECK(fallback::_putenv_s(nullptr, "x") == EINVAL &&
                fallback::_putenv_s("x", nullptr) == EINVAL &&
                fallback::_putenv_s("", "x") == EINVAL,
            L"_putenv_s fallback: no name, no value, an empty name");
    }
    {
      // Every length from none to a few dozen, in a scrambled order with
      // repeats, sorted and then searched for every value in and out of it.
      int out_of_order = 0, not_found = 0, wrongly_found = 0;
      for (int count = 0; count <= 40; ++count) {
        int values[40];
        for (int i = 0; i < count; ++i) {
          values[i] = (i * 37 + 11) % 23 * 2;
        }
        int asked = 0;
        fallback::qsort_s(values, static_cast<size_t>(count), sizeof(int), CompareIntsCounting,
                          &asked);
        for (int i = 1; i < count; ++i) {
          if (values[i - 1] > values[i]) {
            ++out_of_order;
          }
        }
        for (int key = -1; key <= 47; ++key) {
          bool present = false;
          for (int i = 0; i < count; ++i) {
            present = present || values[i] == key;
          }
          const void* found = fallback::bsearch_s(&key, values, static_cast<size_t>(count),
                                                  sizeof(int), CompareIntsCounting, &asked);
          if (present && (found == nullptr || *static_cast<const int*>(found) != key)) {
            ++not_found;
          }
          if (!present && found != nullptr) {
            ++wrongly_found;
          }
        }
      }
      CHECK(out_of_order == 0, L"qsort_s fallback left " << out_of_order << L" pairs out of order");
      CHECK(not_found == 0 && wrongly_found == 0, L"bsearch_s fallback missed "
                                                      << not_found << L" values and found "
                                                      << wrongly_found << L" that were not there");
      int value = 1, asked = 0;
      errno = 0;
      fallback::qsort_s(&value, 1, 0, CompareIntsCounting, &asked);
      CHECK(errno == EINVAL, L"qsort_s fallback: elements of no size");
      CHECK(fallback::bsearch_s(&value, &value, 1, sizeof(int), nullptr, &asked) == nullptr,
            L"bsearch_s fallback: no comparison");
    }

    // --- Beside msvcrt.dll's own -------------------------------------------
    //
    // As for the first batch: where msvcrt.dll has the real functions, and
    // not on Wine. The calls the real functions refuse are only made where a
    // handler can be installed for them to return from.
    if (IsRunningOnWine()) {
      std::wcout << L"    Not compared with msvcrt.dll: this one is Wine's" << std::endl;
      return;
    }
    using Handler =
        void(__cdecl*)(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, uintptr_t);
    const auto set_handler =
        MsvcrtExport<Handler(__cdecl*)(Handler)>("_set_invalid_parameter_handler");
    Handler previous = nullptr;
    if (set_handler != nullptr) {
      previous = set_handler(IgnoreInvalidParameter);
    }
    const bool errors_are_safe = set_handler != nullptr;
    {
      using GetFn = errno_t(__cdecl*)(size_t*, wchar_t*, size_t, const wchar_t*);
      if (const auto real_get = MsvcrtExport<GetFn>("_wgetenv_s")) {
        fallback::_putenv_s("WW_TEST_COMPARE", "abcdef");
        int compared       = 0;
        const auto compare = [&](const wchar_t* what, bool with_needed, bool with_dest, size_t size,
                                 const wchar_t* name) {
          wchar_t ours[16], theirs[16];
          for (int i = 0; i < 16; ++i) {
            ours[i] = theirs[i] = L'#';
          }
          size_t ours_needed = 99, their_needed = 99;
          const errno_t mine = fallback::_wgetenv_s(with_needed ? &ours_needed : nullptr,
                                                    with_dest ? ours : nullptr, size, name);
          const errno_t real = real_get(with_needed ? &their_needed : nullptr,
                                        with_dest ? theirs : nullptr, size, name);
          ++compared;
          CHECK(mine == real && ours_needed == their_needed && SameString(ours, theirs, 16),
                L"_wgetenv_s, " << what << L": msvcrt.dll gave " << real << L" and " << their_needed
                                << L" and left '" << theirs[0] << L"' first, the fallback " << mine
                                << L" and " << ours_needed << L" and '" << ours[0] << L"'");
        };
        const wchar_t* const kName = L"WW_TEST_COMPARE";
        compare(L"room to spare", true, true, 16, kName);
        compare(L"exactly enough room", true, true, 7, kName);
        compare(L"one short", true, true, 6, kName);
        compare(L"a buffer of 3", true, true, 3, kName);
        compare(L"a buffer of 1", true, true, 1, kName);
        compare(L"asked for the size alone", true, false, 0, kName);
        compare(L"no such variable", true, true, 16, L"WW_TEST_NO_SUCH_VARIABLE");
        compare(L"no such variable, size alone", true, false, 0, L"WW_TEST_NO_SUCH_VARIABLE");
        if (errors_are_safe) {
          compare(L"nowhere to report the size", false, true, 16, kName);
          compare(L"a size without a buffer", true, false, 4, kName);
          compare(L"a buffer without a size", true, true, 0, kName);
          compare(L"no name", true, true, 16, nullptr);
        }
        fallback::_putenv_s("WW_TEST_COMPARE", "");
        std::wcout << L"    _wgetenv_s: " << compared << L" cases compared with msvcrt.dll"
                   << (errors_are_safe ? L"" : L" (error cases not tried)") << std::endl;
      } else {
        std::wcout << L"    _wgetenv_s: not in this msvcrt.dll, nothing to compare with"
                   << std::endl;
      }
    }
    {
      // Each sets a variable of its own, and the two are then read back: the
      // return values and what became of the environment should both agree.
      using PutFn              = errno_t(__cdecl*)(const char*, const char*);
      using WidePutFn          = errno_t(__cdecl*)(const wchar_t*, const wchar_t*);
      const auto real_put      = MsvcrtExport<PutFn>("_putenv_s");
      const auto real_wide_put = MsvcrtExport<WidePutFn>("_wputenv_s");
      if (real_put && real_wide_put) {
        int compared       = 0;
        const auto compare = [&](const wchar_t* what, auto ours_put, auto their_put, auto read,
                                 const auto& ours_base, const auto& their_base, const auto& suffix,
                                 const auto& value) {
          const auto ours_name         = ours_base + suffix;
          const auto their_name        = their_base + suffix;
          const errno_t mine           = ours_put(ours_name.c_str(), value.c_str());
          const errno_t real           = their_put(their_name.c_str(), value.c_str());
          const auto* const ours_now   = read(ours_base.c_str());
          const auto* const theirs_now = read(their_base.c_str());
          const bool same_state =
              (ours_now == nullptr) == (theirs_now == nullptr) &&
              (ours_now == nullptr || std::decay_t<decltype(ours_base)>(ours_now) == theirs_now);
          ++compared;
          CHECK(mine == real && same_state,
                what << L": msvcrt.dll gave " << real << L", the fallback " << mine
                     << (same_state ? L"" : L", and the variables were left different"));
        };
        using S = std::string;
        using W = std::wstring;
        const S narrow_ours("WW_CMP_O"), narrow_theirs("WW_CMP_T");
        const W wide_ours(L"WW_CMP_WO"), wide_theirs(L"WW_CMP_WT");
        const auto narrow = [&](const wchar_t* what, const char* suffix, const char* value) {
          compare(what, fallback::_putenv_s, real_put, ::getenv, narrow_ours, narrow_theirs,
                  S(suffix), S(value));
        };
        const auto wide = [&](const wchar_t* what, const wchar_t* suffix, const wchar_t* value) {
          compare(what, fallback::_wputenv_s, real_wide_put, ::_wgetenv, wide_ours, wide_theirs,
                  W(suffix), W(value));
        };
        narrow(L"_putenv_s, a new variable", "", "abc");
        narrow(L"_putenv_s, a new value", "", "defgh");
        narrow(L"_putenv_s, a value with an equals sign", "", "a=b");
        narrow(L"_putenv_s, an empty value", "", "");
        narrow(L"_putenv_s, an empty value for a variable that is not there", "", "");
        narrow(L"_putenv_s, a name with an equals sign", "=Q", "x");
        narrow(L"_putenv_s, removing it again", "", "");
        wide(L"_wputenv_s, a new variable", L"", L"abc");
        wide(L"_wputenv_s, a new value", L"", L"defgh");
        wide(L"_wputenv_s, an empty value", L"", L"");
        wide(L"_wputenv_s, a name with an equals sign", L"=Q", L"x");
        wide(L"_wputenv_s, removing it again", L"", L"");
        if (errors_are_safe) {
          const auto codes = [&](const wchar_t* what, const char* name, const char* value) {
            const errno_t mine = fallback::_putenv_s(name, value);
            const errno_t real = real_put(name, value);
            ++compared;
            CHECK(mine == real, L"_putenv_s, " << what << L": msvcrt.dll gave " << real
                                               << L", the fallback " << mine);
          };
          codes(L"no name", nullptr, "x");
          codes(L"no value", "WW_CMP_O", nullptr);
          codes(L"an empty name", "", "x");
          codes(L"an empty name and value", "", "");
        }
        std::wcout << L"    _putenv_s, _wputenv_s: " << compared
                   << L" cases compared with msvcrt.dll"
                   << (errors_are_safe ? L"" : L" (error cases not tried)") << std::endl;
      } else {
        std::wcout << L"    _putenv_s: not in this msvcrt.dll, nothing to compare with"
                   << std::endl;
      }
    }
    {
      using CompareFn = int(__cdecl*)(void*, const void*, const void*);
      using SortFn    = void(__cdecl*)(void*, size_t, size_t, CompareFn, void*);
      using SearchFn  = void*(__cdecl*)(const void*, const void*, size_t, size_t, CompareFn, void*);
      const auto real_sort   = MsvcrtExport<SortFn>("qsort_s");
      const auto real_search = MsvcrtExport<SearchFn>("bsearch_s");
      if (real_sort && real_search) {
        // Whole numbers: two that compare equal are the same bytes, so the
        // sorted arrays must be identical whatever order equals were left in.
        // The search is over runs of equal values, where which of them is
        // found is the thing compared.
        int sorted = 0, sorted_differently = 0, searched = 0, found_differently = 0;
        for (int count = 0; count <= 40; ++count) {
          for (const int modulus : {41, 23, 5, 1}) {
            int ours[40], theirs[40];
            for (int i = 0; i < count; ++i) {
              ours[i] = theirs[i] = (i * 37 + 11) % modulus;
            }
            int asked = 0;
            fallback::qsort_s(ours, static_cast<size_t>(count), sizeof(int), CompareIntsCounting,
                              &asked);
            real_sort(theirs, static_cast<size_t>(count), sizeof(int), CompareIntsCounting, &asked);
            ++sorted;
            if (count != 0 && memcmp(ours, theirs, static_cast<size_t>(count) * sizeof(int)) != 0) {
              ++sorted_differently;
              continue;
            }
            for (int key = -1; key <= modulus; ++key) {
              const void* const mine = fallback::bsearch_s(
                  &key, ours, static_cast<size_t>(count), sizeof(int), CompareIntsCounting, &asked);
              const void* const real = real_search(&key, ours, static_cast<size_t>(count),
                                                   sizeof(int), CompareIntsCounting, &asked);
              ++searched;
              if (mine != real) {
                ++found_differently;
              }
            }
          }
        }
        CHECK(sorted_differently == 0,
              L"qsort_s: " << sorted_differently << L" arrays sorted differently by msvcrt.dll");
        CHECK(found_differently == 0,
              L"bsearch_s: " << found_differently
                             << L" searches found a different element than msvcrt.dll's");
        int key = 1, asked = 0;
        CHECK(fallback::bsearch_s(&key, nullptr, 0, sizeof(int), CompareIntsCounting, &asked) ==
                  real_search(&key, nullptr, 0, sizeof(int), CompareIntsCounting, &asked),
              L"bsearch_s of no array differs from msvcrt.dll's");
        if (errors_are_safe) {
          int value             = 1;
          const auto sort_errno = [&](bool real, void* base, size_t count, size_t width,
                                      CompareFn compare) {
            errno = 0;
            if (real) {
              real_sort(base, count, width, compare, &asked);
            } else {
              fallback::qsort_s(base, count, width, compare, &asked);
            }
            return errno;
          };
          const auto search_same = [&](const void* base, size_t count, size_t width,
                                       CompareFn compare) {
            errno              = 0;
            const void* mine   = fallback::bsearch_s(&key, base, count, width, compare, &asked);
            const int my_errno = errno;
            errno              = 0;
            const void* real   = real_search(&key, base, count, width, compare, &asked);
            return mine == real && my_errno == errno;
          };
          CHECK(sort_errno(false, &value, 1, 0, CompareIntsCounting) ==
                    sort_errno(true, &value, 1, 0, CompareIntsCounting),
                L"qsort_s, elements of no size: errno differs from msvcrt.dll's");
          CHECK(sort_errno(false, &value, 1, sizeof(int), nullptr) ==
                    sort_errno(true, &value, 1, sizeof(int), nullptr),
                L"qsort_s, no comparison: errno differs from msvcrt.dll's");
          CHECK(sort_errno(false, nullptr, 1, sizeof(int), CompareIntsCounting) ==
                    sort_errno(true, nullptr, 1, sizeof(int), CompareIntsCounting),
                L"qsort_s, no array: errno differs from msvcrt.dll's");
          CHECK(sort_errno(false, nullptr, 0, sizeof(int), CompareIntsCounting) ==
                    sort_errno(true, nullptr, 0, sizeof(int), CompareIntsCounting),
                L"qsort_s, no array and no elements: errno differs from msvcrt.dll's");
          CHECK(search_same(&value, 1, 0, CompareIntsCounting),
                L"bsearch_s, elements of no size: differs from msvcrt.dll's");
          CHECK(search_same(&value, 1, sizeof(int), nullptr),
                L"bsearch_s, no comparison: differs from msvcrt.dll's");
          CHECK(search_same(nullptr, 1, sizeof(int), CompareIntsCounting),
                L"bsearch_s, no array: differs from msvcrt.dll's");
        }
        std::wcout << L"    qsort_s: " << sorted << L" arrays compared with msvcrt.dll, "
                   << sorted_differently << L" different; bsearch_s: " << searched << L" searches, "
                   << found_differently << L" different"
                   << (errors_are_safe ? L"" : L" (error cases not tried)") << std::endl;
      } else {
        std::wcout << L"    qsort_s: not in this msvcrt.dll, nothing to compare with" << std::endl;
      }
    }
    {
      // The return value, and what the caller's pointer holds afterwards. A
      // stream is opened afresh for every call, a reopening that fails having
      // closed the one it was given.
      using ReopenFn         = errno_t(__cdecl*)(FILE**, const char*, const char*, FILE*);
      using WideReopenFn     = errno_t(__cdecl*)(FILE**, const wchar_t*, const wchar_t*, FILE*);
      const auto real_reopen = MsvcrtExport<ReopenFn>("freopen_s");
      const auto real_wide_reopen = MsvcrtExport<WideReopenFn>("_wfreopen_s");
      wchar_t path[MAX_PATH] = {}, other[MAX_PATH] = {};
      HANDLE made =
          real_reopen && real_wide_reopen ? MakeTempFile(path, 0, 0) : INVALID_HANDLE_VALUE;
      HANDLE second =
          made != INVALID_HANDLE_VALUE ? MakeTempFile(other, 0, 0) : INVALID_HANDLE_VALUE;
      if (made != INVALID_HANDLE_VALUE) {
        ::CloseHandle(made);
      }
      if (second != INVALID_HANDLE_VALUE) {
        ::CloseHandle(second);
        int compared = 0;
        // `closes` says whether the call is one that takes the stream away,
        // whether or not it then opens anything.
        const auto compare = [&](const wchar_t* what, bool with_out, const wchar_t* name,
                                 const wchar_t* mode, bool with_stream, bool closes) {
          errno_t results[2]  = {};
          bool same_stream[2] = {}, null_out[2] = {};
          for (int real = 0; real < 2; ++real) {
            FILE* const stream = with_stream ? _wfopen(path, L"r") : nullptr;
            FILE* out          = reinterpret_cast<FILE*>(1);
            results[real] =
                real ? real_wide_reopen(with_out ? &out : nullptr, name, mode, stream)
                     : fallback::_wfreopen_s(with_out ? &out : nullptr, name, mode, stream);
            same_stream[real] = out == stream;
            null_out[real]    = out == nullptr;
            // Closed before the other is asked: the real one opens unshared.
            if (out != nullptr && out != reinterpret_cast<FILE*>(1)) {
              fclose(out);
            } else if (stream != nullptr && !closes) {
              fclose(stream);
            }
          }
          ++compared;
          CHECK(results[0] == results[1] && same_stream[0] == same_stream[1] &&
                    null_out[0] == null_out[1],
                L"_wfreopen_s, " << what << L": msvcrt.dll gave " << results[1]
                                 << (null_out[1] ? L" and a null stream" : L" and a stream")
                                 << L", the fallback " << results[0]
                                 << (null_out[0] ? L" and a null stream" : L" and a stream"));
        };
        const std::wstring missing = std::wstring(path) + L"\\f.txt";
        compare(L"onto another file", true, other, L"w", true, true);
        compare(L"onto another file to read", true, other, L"r", true, true);
        compare(L"onto a path that is not there", true, missing.c_str(), L"r", true, true);
        if (errors_are_safe) {
          compare(L"no stream", true, other, L"w", false, false);
          compare(L"nowhere to put the stream", false, other, L"w", true, false);
          compare(L"no name", true, nullptr, L"w", true, false);
          compare(L"no mode", true, other, nullptr, true, false);
          compare(L"an empty name", true, L"", L"w", true, false);
          FILE* ours_out     = reinterpret_cast<FILE*>(1);
          FILE* theirs_out   = reinterpret_cast<FILE*>(1);
          const errno_t mine = fallback::freopen_s(&ours_out, "x", "w", nullptr);
          const errno_t real = real_reopen(&theirs_out, "x", "w", nullptr);
          ++compared;
          CHECK(mine == real && ours_out == theirs_out,
                L"freopen_s, no stream: msvcrt.dll gave " << real << L", the fallback " << mine);
        }
        ::DeleteFileW(other);
        std::wcout << L"    freopen_s, _wfreopen_s: " << compared
                   << L" cases compared with msvcrt.dll"
                   << (errors_are_safe ? L"" : L" (error cases not tried)") << std::endl;
      } else if (!real_reopen || !real_wide_reopen) {
        std::wcout << L"    freopen_s: not in this msvcrt.dll, nothing to compare with"
                   << std::endl;
      }
      if (path[0] != 0) {
        ::DeleteFileW(path);
      }
    }
    if (set_handler != nullptr) {
      set_handler(previous);
    }
  }

  // The scanning fallbacks.
  void TestCrtSecureScanFallbacks() {
    std::wcout << L"  msvcrt.dll secure functions: scanning, the fallbacks" << std::endl;
    namespace fallback = ::winwrap::crt_fallback;
    {
      int number       = 0;
      char word[8]     = "#######";
      char letter      = 0;
      unsigned int hex = 0;
      const int got =
          fallback::sscanf_s("42 hello x ff", "%d %s %c %x", &number, word, 8u, &letter, 1u, &hex);
      CHECK(got == 4 && number == 42 && strcmp(word, "hello") == 0 && letter == 'x' && hex == 0xff,
            L"sscanf_s fallback assigned " << got << L" and read " << number << L", \"" << word
                                           << L"\", " << static_cast<int>(letter) << L", " << hex);
    }
    {
      // Sets, a count in the middle, a directive that stores nothing, and
      // text that has to match.
      char letters[8] = "#######";
      int number = 0, count = -1;
      CHECK(fallback::sscanf_s("abc123", "%[a-z]%d", letters, 8u, &number) == 2 &&
                strcmp(letters, "abc") == 0 && number == 123,
            L"sscanf_s fallback: a set, then a number");
      CHECK(fallback::sscanf_s("a,b", "%[^,],%n", letters, 8u, &count) == 1 &&
                strcmp(letters, "a") == 0 && count == 2,
            L"sscanf_s fallback: a negated set and %n gave " << count);
      CHECK(fallback::sscanf_s("12 ab", "%d %n%s", &number, &count, letters, 8u) == 2 &&
                number == 12 && count == 3 && strcmp(letters, "ab") == 0,
            L"sscanf_s fallback: %n in the middle gave " << count);
      CHECK(fallback::sscanf_s("1 2", "%*d %d", &number) == 1 && number == 2,
            L"sscanf_s fallback: a suppressed directive");
      CHECK(
          fallback::sscanf_s("x=5%", "x=%d%%%n", &number, &count) == 1 && number == 5 && count == 4,
          L"sscanf_s fallback: text to match, and a percent sign");
      number = -1;
      CHECK(fallback::sscanf_s("x=5", "y=%d", &number) == 0 && number == -1,
            L"sscanf_s fallback: text that does not match");
      CHECK(fallback::sscanf_s("", "%d", &number) == EOF,
            L"sscanf_s fallback: input that ends before anything is read is EOF");
      CHECK(fallback::sscanf_s("42", "%*d%d", &number) == 0,
            L"sscanf_s fallback: input that ends after a directive matched is not EOF");
      // A count is stored straight after the last thing read, and not once
      // white space lies between it and the end of the input, which is what
      // msvcrt.dll's own does.
      count = -1;
      CHECK(fallback::sscanf_s("42", "%d%n", &number, &count) == 1 && count == 2,
            L"sscanf_s fallback: %n straight after the end of the input gave " << count);
      count = -1;
      CHECK(fallback::sscanf_s("42", "%d %n", &number, &count) == 1 && count == -1,
            L"sscanf_s fallback: %n after white space at the end of the input gave " << count);
      count = -1;
      CHECK(fallback::sscanf_s("42  ", "%d %n", &number, &count) == 1 && count == 4,
            L"sscanf_s fallback: %n after white space that is there gave " << count);
      // A number that took its whole width read nothing past it, so the end
      // of the input was not reached and the count is stored.
      if (!IsRunningOnWine()) {
        // Wine's scanner, given only white space and a %n at the end of its
        // input, stores nothing; msvcrt.dll's own stores the count.
        count = -1;
        CHECK(fallback::sscanf_s(" 42", "%2d %n", &number, &count) == 1 && count == 3,
              L"sscanf_s fallback: %n after a number that filled its width gave " << count);
      }
      count = -1;
      CHECK(fallback::sscanf_s("42", "%3d %n", &number, &count) == 1 && count == -1,
            L"sscanf_s fallback: %n after a number short of its width gave " << count);
      CHECK(fallback::sscanf_s("", "%2d", &number) == EOF &&
                fallback::sscanf_s("x", "%2d", &number) == 0 &&
                fallback::sscanf_s("-", "%2d", &number) == fallback::sscanf_s("-", "%d", &number),
            L"sscanf_s fallback: a number with a width, on no input and on input that is not one");
      CHECK(fallback::sscanf_s("7 x", "%d %d", &number, &count) == 1 && number == 7,
            L"sscanf_s fallback: a second number that is not one");
    }
    {
      // The size is the whole buffer: three letters fit four, four do not.
      char word[8] = "#######";
      CHECK(fallback::sscanf_s("abc", "%s", word, 4u) == 1 && strcmp(word, "abc") == 0,
            L"sscanf_s fallback: a word that exactly fits");
      memcpy(word, "#######", 8);
      int number = -1;
      CHECK(fallback::sscanf_s("abcd 5", "%s %d", word, 4u, &number) == 0 && word[0] == 0 &&
                number == -1,
            L"sscanf_s fallback: a word one too long ends the scan and empties the buffer");
      char rest[8] = "#######";
      CHECK(fallback::sscanf_s("abcdef", "%3s%s", word, 4u, rest, 8u) == 2 &&
                strcmp(word, "abc") == 0 && strcmp(rest, "def") == 0,
            L"sscanf_s fallback: a width");
      // %c takes exactly its width and writes no terminator.
      char letters[8];
      memset(letters, '#', sizeof(letters));
      CHECK(fallback::sscanf_s("xyz", "%3c", letters, 3u) == 1 && memcmp(letters, "xyz#", 4) == 0,
            L"sscanf_s fallback: %3c into three");
      CHECK(fallback::sscanf_s("xyz", "%3c", letters, 2u) == 0, L"sscanf_s fallback: %3c into two");
      errno = 0;
      CHECK(fallback::sscanf_s("x", "%s", word, 0u) == 0 && errno == EINVAL,
            L"sscanf_s fallback: a buffer of no size");
    }
    {
      // A size that says nothing about the buffer: a caller that does not
      // know it. The word is read all the same, and what follows it too.
      char word[16] = "###############";
      int number = -1, count = -1;
      CHECK(fallback::sscanf_s("hello 5", "%s %d%n", word, 0xFFFFFFFFu, &number, &count) == 2 &&
                strcmp(word, "hello") == 0 && number == 5 && count == 7,
            L"sscanf_s fallback: a size of 0xFFFFFFFF read \"" << word << L"\" and " << number);
      memcpy(word, "###############", 16);
      count = -1;
      CHECK(fallback::sscanf_s("hello", "%s%n", word, 0x7FFFFFFFu, &count) == 1 &&
                strcmp(word, "hello") == 0 && count == 5,
            L"sscanf_s fallback: a size of 0x7FFFFFFF, and the count after it gave " << count);
      memcpy(word, "###############", 16);
      CHECK(fallback::sscanf_s("abc,def", "%[^,],%s", word, 0xFFFFFFFFu, word + 8, 8u) == 2 &&
                strcmp(word, "abc") == 0 && strcmp(word + 8, "def") == 0,
            L"sscanf_s fallback: a set with a size of 0xFFFFFFFF");
      wchar_t wide[16];
      for (wchar_t& c : wide) {
        c = L'#';
      }
      CHECK(fallback::swscanf_s(L"wide 6", L"%s %d", wide, 0xFFFFFFFFu, &number) == 2 &&
                wcscmp(wide, L"wide") == 0 && number == 6,
            L"swscanf_s fallback: a size of 0xFFFFFFFF");
      char narrow[16] = "###############";
      CHECK(fallback::swscanf_s(L"narrow", L"%hs", narrow, 0xFFFFFFFFu) == 1 &&
                strcmp(narrow, "narrow") == 0,
            L"swscanf_s fallback: a narrow word with a size of 0xFFFFFFFF");
    }
    {
      // The same from a stream, which cannot be measured first: a word of
      // any length is read, a part at a time, and what follows it is where
      // it should be. The lengths are either side of a part's.
      wchar_t path[MAX_PATH] = {};
      HANDLE made            = MakeTempFile(path, 0, 0);
      if (made != INVALID_HANDLE_VALUE) {
        ::CloseHandle(made);
        constexpr size_t kLongest = 3000;
        static char expected[kLongest + 1], word[kLongest + 8], second[kLongest + 8];
        static wchar_t wide_word[kLongest + 8];
        const auto write_file = [&](const char* before, size_t length, const char* after) {
          for (size_t i = 0; i < length; ++i) {
            expected[i] = static_cast<char>('a' + i % 26);
          }
          expected[length] = 0;
          if (FILE* file = _wfopen(path, L"wb")) {
            fputs(before, file);
            fputs(expected, file);
            fputs(after, file);
            fclose(file);
          }
        };
        for (const size_t length :
             {size_t{5}, size_t{1023}, size_t{1024}, size_t{1025}, size_t{2048}, kLongest}) {
          write_file("  ", length, " 5\n");
          if (FILE* file = _wfopen(path, L"rb")) {
            int number = -1;
            memset(word, '#', sizeof(word));
            const int got = fallback::fscanf_s(file, "%s %d", word, 0xFFFFFFFFu, &number);
            CHECK(got == 2 && memcmp(word, expected, length + 1) == 0 && number == 5,
                  L"fscanf_s fallback: a word of " << length << L" with a size of 0xFFFFFFFF gave "
                                                   << got << L" and " << number);
            fclose(file);
          }
          if (FILE* file = _wfopen(path, L"rb")) {
            int number = -1;
            memset(word, '#', sizeof(word));
            const int got = fallback::fscanf_s(file, " %[a-z] %d", word, 0xFFFFFFFFu, &number);
            CHECK(got == 2 && memcmp(word, expected, length + 1) == 0 && number == 5,
                  L"fscanf_s fallback: a set of " << length << L" with a size of 0xFFFFFFFF gave "
                                                  << got << L" and " << number);
            fclose(file);
          }
          if (FILE* file = _wfopen(path, L"r")) {
            // In text mode: a wide read of a binary stream takes the bytes in
            // pairs.
            int number = -1;
            for (wchar_t& c : wide_word) {
              c = L'#';
            }
            const int got = fallback::fwscanf_s(file, L"%s %d", wide_word, 0x7FFFFFFFu, &number);
            bool same     = got == 2 && wide_word[length] == 0;
            for (size_t i = 0; same && i < length; ++i) {
              same = wide_word[i] == static_cast<wchar_t>(expected[i]);
            }
            CHECK(same && number == 5, L"fwscanf_s fallback: a word of "
                                           << length << L" with a size of 0x7FFFFFFF gave " << got
                                           << L" and " << number);
            fclose(file);
          }
          if (FILE* file = _wfopen(path, L"r")) {
            memset(word, '#', sizeof(word));
            const int got = fallback::fwscanf_s(file, L"%hs", word, 0xFFFFFFFFu);
            CHECK(got == 1 && memcmp(word, expected, length + 1) == 0,
                  L"fwscanf_s fallback: a narrow word of " << length << L" gave " << got);
            fclose(file);
          }
          // The word is the last thing in the file.
          write_file("", length, "");
          if (FILE* file = _wfopen(path, L"rb")) {
            int number = -1;
            memset(word, '#', sizeof(word));
            const int got = fallback::fscanf_s(file, "%s %d", word, 0xFFFFFFFFu, &number);
            CHECK(
                got == 1 && memcmp(word, expected, length + 1) == 0 && number == -1,
                L"fscanf_s fallback: a word of " << length << L" that ends the file gave " << got);
            fclose(file);
          }
        }
        // Two words with white space between are still two.
        write_file("", 1024, " next\n");
        if (FILE* file = _wfopen(path, L"rb")) {
          memset(word, '#', sizeof(word));
          memset(second, '#', sizeof(second));
          const int got = fallback::fscanf_s(file, "%s%s", word, 0xFFFFFFFFu, second, 0xFFFFFFFFu);
          CHECK(got == 2 && memcmp(word, expected, 1025) == 0 && strcmp(second, "next") == 0,
                L"fscanf_s fallback: a word of a part's length ran into the next one, " << got);
          fclose(file);
        }
        // A width larger than a part, and the rest left for the next read.
        write_file("", kLongest, "");
        if (FILE* file = _wfopen(path, L"rb")) {
          memset(word, '#', sizeof(word));
          memset(second, '#', sizeof(second));
          const int got =
              fallback::fscanf_s(file, "%1500s%s", word, 0xFFFFFFFFu, second, 0xFFFFFFFFu);
          CHECK(got == 2 && strlen(word) == 1500 && memcmp(word, expected, 1500) == 0 &&
                    strcmp(second, expected + 1500) == 0,
                L"fscanf_s fallback: a width of 1500 stored " << strlen(word) << L" and gave "
                                                              << got);
          fclose(file);
        }
        // A size that is large and still too small.
        if (FILE* file = _wfopen(path, L"rb")) {
          memset(word, '#', sizeof(word));
          const int got = fallback::fscanf_s(file, "%s", word, 2000u);
          CHECK(got == 0 && word[0] == 0,
                L"fscanf_s fallback: a word of 3000 into a size of 2000 gave " << got);
          fclose(file);
        }
        ::DeleteFileW(path);
      }
    }
    {
      // The other kind of character, in both directions, and the sizes of
      // numbers the runtime knows.
      wchar_t wide[8] = L"#######";
      char narrow[8]  = "#######";
      CHECK(fallback::sscanf_s("wide other", "%ls %S", wide, 8u, wide + 5, 3u) == 1 &&
                wcscmp(wide, L"wide") == 0,
            L"sscanf_s fallback: %ls, and a %S that does not fit");
      int number = 0;
      CHECK(fallback::swscanf_s(L"7 w n", L"%d %s %hs", &number, wide, 8u, narrow, 8u) == 3 &&
                number == 7 && wcscmp(wide, L"w") == 0 && strcmp(narrow, "n") == 0,
            L"swscanf_s fallback: a wide and a narrow word");
      wchar_t small[3] = L"##";
      CHECK(fallback::swscanf_s(L"abc", L"%s", small, 3u) == 0 && small[0] == 0,
            L"swscanf_s fallback: a word one too long");
      long long big = 0;
      short little  = 0;
      double real   = 0;
      float single  = 0;
      CHECK(fallback::sscanf_s("5000000000 -3 2.5 0.25", "%I64d %hd %lf %f", &big, &little, &real,
                               &single) == 4 &&
                big == 5000000000LL && little == -3 && real == 2.5 && single == 0.25f,
            L"sscanf_s fallback: %I64d, %hd, %lf and %f");
    }
    {
      int number = 0;
      errno      = 0;
      CHECK(fallback::sscanf_s(nullptr, "%d", &number) == EOF && errno == EINVAL,
            L"sscanf_s fallback: no text");
      errno = 0;
      CHECK(fallback::sscanf_s("1", nullptr) == EOF && errno == EINVAL,
            L"sscanf_s fallback: no format");
      errno = 0;
      CHECK(fallback::fscanf_s(nullptr, "%d", &number) == EOF && errno == EINVAL,
            L"fscanf_s fallback: no stream");
      CHECK(fallback::_snscanf_s("123456", 3, "%d", &number) == 1 && number == 123,
            L"_snscanf_s fallback over three characters read " << number);
      CHECK(fallback::_snwscanf_s(L"123456", 2, L"%d", &number) == 1 && number == 12,
            L"_snwscanf_s fallback over two characters read " << number);
      CHECK(fallback::_snscanf_s("12", 9, "%d", &number) == 1 && number == 12,
            L"_snscanf_s fallback: a count past the end of the text");
    }
    {
      // A stream is read on from where the call before left it.
      wchar_t path[MAX_PATH] = {};
      HANDLE made            = MakeTempFile(path, 0, 0);
      if (made != INVALID_HANDLE_VALUE) {
        const char kText[] = "5 six\r\n7,8";
        DWORD written      = 0;
        ::WriteFile(made, kText, sizeof(kText) - 1, &written, nullptr);
        ::CloseHandle(made);
        if (FILE* file = _wfopen(path, L"r")) {
          int number = 0, other = 0;
          char word[8] = "#######";
          CHECK(fallback::fscanf_s(file, "%d %s", &number, word, 8u) == 2 && number == 5 &&
                    strcmp(word, "six") == 0,
                L"fscanf_s fallback: a number and a word");
          CHECK(fallback::fscanf_s(file, "%d,", &number) == 1 && number == 7,
                L"fscanf_s fallback: the next line read " << number);
          CHECK(fallback::fscanf_s(file, "%d", &other) == 1 && other == 8,
                L"fscanf_s fallback: text after the last directive was not read past");
          CHECK(fallback::fscanf_s(file, "%d", &other) == EOF,
                L"fscanf_s fallback: the end of the file is EOF");
          fclose(file);
        }
        if (FILE* file = _wfopen(path, L"r")) {
          int number      = 0;
          wchar_t word[8] = L"#######";
          CHECK(fallback::fwscanf_s(file, L"%d %s", &number, word, 8u) == 2 && number == 5 &&
                    wcscmp(word, L"six") == 0,
                L"fwscanf_s fallback: a number and a word");
          fclose(file);
        }
        if (FILE* file = _wfopen(path, L"r")) {
          // A word too long for its buffer, from a stream.
          int number   = 0;
          char word[3] = "##";
          CHECK(fallback::fscanf_s(file, "%d %s", &number, word, 3u) == 1 && word[0] == 0,
                L"fscanf_s fallback: a word one too long");
          fclose(file);
        }
        ::DeleteFileW(path);
      }
    }

    // --- Beside msvcrt.dll's own -------------------------------------------
    //
    // As for the others: where msvcrt.dll has the real functions, and not on
    // Wine. A word too long for its buffer is only given to the real
    // function where a handler can be installed, in case it calls one.
    if (IsRunningOnWine()) {
      std::wcout << L"    Not compared with msvcrt.dll: this one is Wine's" << std::endl;
      return;
    }
    using Handler =
        void(__cdecl*)(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, uintptr_t);
    const auto set_handler =
        MsvcrtExport<Handler(__cdecl*)(Handler)>("_set_invalid_parameter_handler");
    Handler previous = nullptr;
    if (set_handler != nullptr) {
      previous = set_handler(IgnoreInvalidParameter);
    }
    const bool errors_are_safe = set_handler != nullptr;
    using ScanFn               = int(__cdecl*)(const char*, const char*, ...);
    using WideScanFn           = int(__cdecl*)(const wchar_t*, const wchar_t*, ...);
    const auto real_scan       = MsvcrtExport<ScanFn>("sscanf_s");
    const auto real_wide_scan  = MsvcrtExport<WideScanFn>("swscanf_s");
    if (real_scan == nullptr || real_wide_scan == nullptr) {
      std::wcout << L"    sscanf_s: not in this msvcrt.dll, nothing to compare with" << std::endl;
    } else {
      const char* const kInputs[] = {"hello world", "abc",  "abcdefghij", "",   " lead",
                                     "a,b",         "12ab", "x",          "  ", "abc def"};
      int compared = 0, skipped = 0, different = 0;
      // One piece of text and its size.
      for (const char* format :
           {"%s", "%5s", "%2s", "%[a-z]", "%[^,]", "%[^ ]", " %s", "%c", "%3c", " %c", "%1s"}) {
        for (const char* input : kInputs) {
          for (const unsigned int size : {1u, 2u, 4u, 6u, 16u}) {
            char ours[16], theirs[16], roomy[16];
            memset(ours, '#', sizeof(ours));
            memset(theirs, '#', sizeof(theirs));
            memset(roomy, '#', sizeof(roomy));
            const int mine     = fallback::sscanf_s(input, format, ours, size);
            const int unbound  = fallback::sscanf_s(input, format, roomy, 16u);
            const bool too_big = mine != unbound;
            if (too_big && !errors_are_safe) {
              ++skipped;
              continue;
            }
            ++compared;
            const int real = real_scan(input, format, theirs, size);
            if (mine != real || memcmp(ours, theirs, sizeof(ours)) != 0) {
              if (++different <= 5) {
                CHECK(false, L"sscanf_s of \""
                                 << input << L"\" by \"" << format << L"\" into " << size
                                 << L": msvcrt.dll gave " << real << L" and left "
                                 << Printable(std::wstring(theirs, theirs + 6).c_str())
                                 << L", the fallback " << mine << L" and "
                                 << Printable(std::wstring(ours, ours + 6).c_str()));
              } else {
                ++g_failures;
              }
            }
          }
        }
      }
      // A number and how far the input was read.
      for (const char* format :
           {"%d%n", " %d %n", "%x%n", "%i%n", "%3d%n", "x%d%n", "%*d%d%n", "%d,%n", "%u%n", "%o %n",
            "%d\n%n", "%2d %n", "%d x%n", "%5d %n", " %1d %n", "%*2d%d %n", "x%2d %n"}) {
        for (const char* input : {"42", "  -17 rest", "0x1F", "077", "12345", "x9", "1 2", "",
                                  "abc", "8,", "+5", "-", "   ", "42  "}) {
          int ours[2] = {-99, -99}, theirs[2] = {-99, -99};
          const int mine = fallback::sscanf_s(input, format, &ours[0], &ours[1]);
          const int real = real_scan(input, format, &theirs[0], &theirs[1]);
          ++compared;
          if (mine != real || ours[0] != theirs[0] || ours[1] != theirs[1]) {
            if (++different <= 5) {
              CHECK(false, L"sscanf_s of \""
                               << input << L"\" by \"" << format << L"\": msvcrt.dll gave " << real
                               << L", " << theirs[0] << L", " << theirs[1] << L", the fallback "
                               << mine << L", " << ours[0] << L", " << ours[1]);
            } else {
              ++g_failures;
            }
          }
        }
      }
      // A word and how far the input was read: the end of the input straight
      // after the word, after white space, and not reached at all.
      for (const char* format :
           {"%s%n", "%s %n", "%3s%n", "%3s %n", "%[a-z]%n", "%[a-z] %n", " %s %n", "%c %n"}) {
        for (const char* input : {"abc", "abc ", "abc  x", "abcdef", " abc", "", " ", "a"}) {
          char ours[16], theirs[16];
          memset(ours, '#', sizeof(ours));
          memset(theirs, '#', sizeof(theirs));
          int our_count = -99, their_count = -99;
          const int mine = fallback::sscanf_s(input, format, ours, 16u, &our_count);
          const int real = real_scan(input, format, theirs, 16u, &their_count);
          ++compared;
          if (mine != real || our_count != their_count || memcmp(ours, theirs, sizeof(ours)) != 0) {
            if (++different <= 5) {
              CHECK(false, L"sscanf_s of \""
                               << input << L"\" by \"" << format << L"\": msvcrt.dll gave " << real
                               << L" and a count of " << their_count << L", the fallback " << mine
                               << L" and " << our_count);
            } else {
              ++g_failures;
            }
          }
        }
      }
      // A number, a word and a number.
      for (const char* input : {"1 two 3", "1 toolongtoken 3", "1", "x", "1 two", "1 two x", ""}) {
        for (const unsigned int size : {4u, 16u}) {
          char ours[16], theirs[16], roomy[16];
          memset(ours, '#', sizeof(ours));
          memset(theirs, '#', sizeof(theirs));
          int our_numbers[2] = {-99, -99}, their_numbers[2] = {-99, -99}, spare[2] = {};
          const int mine =
              fallback::sscanf_s(input, "%d %s %d", &our_numbers[0], ours, size, &our_numbers[1]);
          const int unbound =
              fallback::sscanf_s(input, "%d %s %d", &spare[0], roomy, 16u, &spare[1]);
          if (mine != unbound && !errors_are_safe) {
            ++skipped;
            continue;
          }
          ++compared;
          const int real =
              real_scan(input, "%d %s %d", &their_numbers[0], theirs, size, &their_numbers[1]);
          if (mine != real || memcmp(ours, theirs, sizeof(ours)) != 0 ||
              our_numbers[0] != their_numbers[0] || our_numbers[1] != their_numbers[1]) {
            if (++different <= 5) {
              CHECK(false, L"sscanf_s of \"" << input << L"\" by \"%d %s %d\" into " << size
                                             << L": msvcrt.dll gave " << real << L", the fallback "
                                             << mine);
            } else {
              ++g_failures;
            }
          }
        }
      }
      // The wide function, on one word.
      for (const wchar_t* format : {L"%s", L"%3s", L"%[a-z]", L"%c", L"%hs"}) {
        for (const wchar_t* input : {L"hello world", L"abc", L"", L" lead", L"x"}) {
          for (const unsigned int size : {1u, 2u, 4u, 8u}) {
            wchar_t ours[8], theirs[8], roomy[8];
            for (int i = 0; i < 8; ++i) {
              ours[i] = theirs[i] = roomy[i] = L'#';
            }
            const int mine    = fallback::swscanf_s(input, format, ours, size);
            const int unbound = fallback::swscanf_s(input, format, roomy, 8u);
            if (mine != unbound && !errors_are_safe) {
              ++skipped;
              continue;
            }
            ++compared;
            const int real = real_wide_scan(input, format, theirs, size);
            if (mine != real || memcmp(ours, theirs, sizeof(ours)) != 0) {
              if (++different <= 5) {
                CHECK(false, L"swscanf_s of \"" << input << L"\" by \"" << format << L"\" into "
                                                << size << L": msvcrt.dll gave " << real
                                                << L", the fallback " << mine);
              } else {
                ++g_failures;
              }
            }
          }
        }
      }
      std::wcout << L"    sscanf_s, swscanf_s: " << compared << L" cases compared with msvcrt.dll, "
                 << different << L" different (" << skipped << L" not tried)" << std::endl;
    }
    if (set_handler != nullptr) {
      set_handler(previous);
    }
  }

 #endif // defined(WINWRAP_STATIC)

} // namespace

#endif // defined(WINWRAP_CRT_THUNKS)

void RunCrtTests() {
#if defined(WINWRAP_CRT_THUNKS)
  // By the names a program writes, in both forms of winwrap.
  TestCrtSecure();
  TestCrtSecureMore();
  TestCrtSecureStreams();
  TestCrtSecureScan();
 #if defined(WINWRAP_STATIC)
  // The fallbacks themselves, which only the static form can name.
  TestCrtSecureFallbacks();
  TestCrtSecureMoreFallbacks();
  TestCrtSecureStreamsFallbacks();
  TestCrtSecureScanFallbacks();
 #endif
#endif
}
