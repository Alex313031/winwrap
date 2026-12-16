// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Utility functions for winwrap's unit tests.

#include "winwrap_unittest_utils.h"

namespace {

  // Where std::wcout writes: straight to the console as UTF-16, or to
  // whatever else stdout is, a file, a pipe, the log of a CI run, as UTF-8.
  //
  // The C runtime is left out of it because no one way through it works in
  // every runtime this test is built against. Left alone, std::wcout converts
  // through the C locale, which is ASCII-only: a path or locale name with a
  // character outside ASCII does not merely print wrong, it fails the
  // conversion, sets badbit and silences every later line, so a non-English
  // user profile would hide most of the run. _setmode with _O_U16TEXT cures
  // that in the UCRT, is refused by msvcrt.dll before Vista, and from Vista
  // makes msvcrt.dll stop after the first write to a console. And redirected,
  // it is UTF-16 in a log that is read as UTF-8.
  //
  // Text goes out at each end of line and at each flush, so a line is on the
  // screen before the test it announces can hang or crash. A write never
  // fails as far as the stream is told: losing output is better than losing
  // all of it from there on.
  class WinOutput : public std::wstreambuf {
   public:
    WinOutput() : handle_(::GetStdHandle(STD_OUTPUT_HANDLE)) {
      DWORD mode  = 0;
      is_console_ = ::GetConsoleMode(handle_, &mode) != FALSE;
      ::InitializeCriticalSection(&lock_);
    }

   protected:
    int_type overflow(int_type ch) override {
      if (!traits_type::eq_int_type(ch, traits_type::eof())) {
        const wchar_t one = traits_type::to_char_type(ch);
        xsputn(&one, 1);
      }
      return traits_type::not_eof(ch);
    }

    std::streamsize xsputn(const wchar_t* text, std::streamsize count) override {
      ::EnterCriticalSection(&lock_);
      bool line_ended = false;
      for (std::streamsize i = 0; i < count; ++i) {
        if (text[i] == L'\n') {
          pending_ += L'\r';
          line_ended = true;
        }
        pending_ += text[i];
      }
      if (line_ended) {
        Write();
      }
      ::LeaveCriticalSection(&lock_);
      return count;
    }

    int sync() override {
      ::EnterCriticalSection(&lock_);
      Write();
      ::LeaveCriticalSection(&lock_);
      return 0;
    }

   private:
    // Called with the lock held.
    void Write() {
      if (is_console_) {
        // In pieces, since one call takes only so much.
        constexpr size_t kPiece = 4096;
        for (size_t at = 0; at < pending_.size(); at += kPiece) {
          const size_t left = pending_.size() - at;
          DWORD written     = 0;
          ::WriteConsoleW(handle_, pending_.data() + at,
                          static_cast<DWORD>(left < kPiece ? left : kPiece), &written, nullptr);
        }
      } else if (!pending_.empty()) {
        const int wide_length = static_cast<int>(pending_.size());
        const int length = ::WideCharToMultiByte(CP_UTF8, 0, pending_.data(), wide_length, nullptr,
                                                 0, nullptr, nullptr);
        std::string bytes(static_cast<size_t>(length > 0 ? length : 0), '\0');
        if (length > 0) {
          ::WideCharToMultiByte(CP_UTF8, 0, pending_.data(), wide_length, &bytes[0], length,
                                nullptr, nullptr);
        }
        for (size_t at = 0; at < bytes.size();) {
          DWORD written = 0;
          if (!::WriteFile(handle_, bytes.data() + at, static_cast<DWORD>(bytes.size() - at),
                           &written, nullptr) ||
              written == 0) {
            break;
          }
          at += written;
        }
      }
      pending_.clear();
    }

    HANDLE handle_;
    bool is_console_ = false;
    CRITICAL_SECTION lock_;
    std::wstring pending_;
  };

} // namespace

void InstallTestOutput() {
  // Never deleted: std::wcout is flushed after everything here is gone.
  std::wcout.rdbuf(new WinOutput);
}

namespace {

  // Straight to the output handle, with nothing from the C++ library or the
  // heap: the crash may have happened inside either. WriteFile reaches a
  // console as well as a file.
  LONG WINAPI ReportCrash(EXCEPTION_POINTERS* info) {
    const EXCEPTION_RECORD* const record = info->ExceptionRecord;
    // Which module the address is in, and how far into it, which is what
    // can be looked up in a map file or a disassembly whatever address the
    // module was loaded at.
    char path[MAX_PATH]             = "?";
    const char* leaf                = path;
    ULONG_PTR offset                = reinterpret_cast<ULONG_PTR>(record->ExceptionAddress);
    MEMORY_BASIC_INFORMATION region = {};
    if (::VirtualQuery(record->ExceptionAddress, &region, sizeof(region)) != 0 &&
        region.AllocationBase != nullptr) {
      if (::GetModuleFileNameA(static_cast<HMODULE>(region.AllocationBase), path, MAX_PATH) == 0) {
        path[0] = '?';
        path[1] = 0;
      }
      offset -= reinterpret_cast<ULONG_PTR>(region.AllocationBase);
      for (const char* p = path; *p != 0; ++p) {
        if (*p == '\\' || *p == '/') {
          leaf = p + 1;
        }
      }
    }
    char text[512];
    int length = ::wsprintfA(text, "\r\n    CRASH: exception 0x%08lX in %s at offset %p\r\n",
                             record->ExceptionCode, leaf, reinterpret_cast<void*>(offset));
    if (record->ExceptionCode == static_cast<DWORD>(EXCEPTION_ACCESS_VIOLATION) &&
        record->NumberParameters >= 2) {
      const ULONG_PTR kind = record->ExceptionInformation[0];
      length += ::wsprintfA(text + length, "    %s address %p\r\n",
                            kind == 0   ? "reading"
                            : kind == 1 ? "writing"
                                        : "executing",
                            reinterpret_cast<void*>(record->ExceptionInformation[1]));
    }
    length += ::wsprintfA(text + length,
                          "    The last test named above is the one that was running.\r\n");
    DWORD written = 0;
    ::WriteFile(::GetStdHandle(STD_OUTPUT_HANDLE), text, static_cast<DWORD>(length), &written,
                nullptr);
    // Ended here and now, with the exception as the exit code: no dialog,
    // and nothing more run in a process that is in an unknown state.
    ::TerminateProcess(::GetCurrentProcess(), record->ExceptionCode);
    return EXCEPTION_EXECUTE_HANDLER;
  }

} // namespace

void InstallCrashReport() {
  ::SetUnhandledExceptionFilter(ReportCrash);
}

bool OwnsItsConsole() {
  // No console at all: launched by a GUI parent with no handles, or with
  // output redirected and no console allocated. Nothing to hold open.
  if (::GetConsoleWindow() == nullptr) {
    return false;
  }

  // Resolved rather than imported, which is winwrap's own habit and here for
  // winwrap's own reason: this binary has to load on XP, and a statically
  // imported function the OS does not export is fatal before any of this
  // runs. check_imports.py would not catch that either -- it only knows the
  // names winwrap covers, and this is not one of them. Treat an absent
  // function as "not ours", which keeps the old behaviour rather than
  // risking a wait nobody is there to satisfy.
  using GetConsoleProcessListFn = DWORD(WINAPI*)(LPDWORD, DWORD);
  // Through void*, which is the one function-pointer conversion GCC's
  // -Wcast-function-type does not question; the other two lookups in this
  // file do the same.
  auto* process_list = reinterpret_cast<GetConsoleProcessListFn>(reinterpret_cast<void*>(
      ::GetProcAddress(::GetModuleHandleW(L"kernel32.dll"), "GetConsoleProcessList")));
  if (process_list == nullptr) {
    return false;
  }

  // One attached process is this one, so the console came with it. Two or
  // more means a shell is attached and owns the window's lifetime.
  //
  // The count is what the return value carries whether or not the buffer was
  // big enough -- too small and it reports the number required and stores
  // nothing -- so a two-element array answers the question for any number of
  // processes.
  DWORD pids[2] = {};
  return process_list(pids, ARRAYSIZE(pids)) == 1;
}

void RunThreads(LPTHREAD_START_ROUTINE body, DWORD count) {
  HANDLE threads[kThreads] = {};
  for (DWORD i = 0; i < count; ++i) {
    threads[i] = ::CreateThread(nullptr, 0, body,
                                reinterpret_cast<LPVOID>(static_cast<ULONG_PTR>(i)), 0, nullptr);
    if (!threads[i]) {
      ++g_failures;
      std::wcout << L"    FAIL could not create thread " << i << std::endl;
      count = i;
      break;
    }
  }
  if (count) {
    ::WaitForMultipleObjects(count, threads, TRUE, INFINITE);
  }
  for (DWORD i = 0; i < count; ++i) {
    ::CloseHandle(threads[i]);
  }
}

bool Signalled(HANDLE handle, DWORD timeout_ms) {
  return ::WaitForSingleObject(handle, timeout_ms) == WAIT_OBJECT_0;
}

ULONGLONG ThreadProcessorTime() {
  FILETIME creation, exit, kernel, user;
  if (!::GetThreadTimes(::GetCurrentThread(), &creation, &exit, &kernel, &user)) {
    return 0;
  }
  return ((static_cast<ULONGLONG>(kernel.dwHighDateTime) << 32) | kernel.dwLowDateTime) +
         ((static_cast<ULONGLONG>(user.dwHighDateTime) << 32) | user.dwLowDateTime);
}

void BurnProcessorTime(DWORD milliseconds) {
  const ULONGLONG target = static_cast<ULONGLONG>(milliseconds) * 10000;
  const ULONGLONG start  = ThreadProcessorTime();
  const DWORD deadline   = ::GetTickCount() + 30000; // In case the accounting never moves.
  volatile unsigned sink = 0;
  while (ThreadProcessorTime() - start < target &&
         static_cast<LONG>(deadline - ::GetTickCount()) > 0) {
    for (unsigned i = 0; i < 1000000; ++i) {
      sink = sink + i;
    }
  }
}

ULONGLONG AsTicks(const FILETIME& time) {
  return (static_cast<ULONGLONG>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

bool SystemHas(const wchar_t* module, const char* name) {
  HMODULE loaded = ::GetModuleHandleW(module);
  return loaded != nullptr && ::GetProcAddress(loaded, name) != nullptr;
}

HANDLE MakeTempFile(wchar_t* path_out, DWORD bytes, DWORD flags) {
  wchar_t directory[MAX_PATH] = {};
  if (::GetTempPathW(ARRAYSIZE(directory), directory) == 0) {
    return INVALID_HANDLE_VALUE;
  }
  if (::GetTempFileNameW(directory, L"wwt", 0, path_out) == 0) {
    return INVALID_HANDLE_VALUE;
  }

  HANDLE file = ::CreateFileW(path_out, GENERIC_READ | GENERIC_WRITE | DELETE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, flags, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    return file;
  }
  if (bytes != 0) {
    auto* payload = static_cast<BYTE*>(::HeapAlloc(::GetProcessHeap(), HEAP_ZERO_MEMORY, bytes));
    DWORD written = 0;
    ::WriteFile(file, payload, bytes, &written, nullptr);
    ::FlushFileBuffers(file);
    ::HeapFree(::GetProcessHeap(), 0, payload);
  }
  return file;
}

bool SameFile(const wchar_t* left, const wchar_t* right) {
  if (::lstrcmpiW(left, right) == 0) {
    return true;
  }
  const DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
  HANDLE a          = ::CreateFileW(left, 0, share, nullptr, OPEN_EXISTING, 0, nullptr);
  HANDLE b          = ::CreateFileW(right, 0, share, nullptr, OPEN_EXISTING, 0, nullptr);
  bool same         = false;
  BY_HANDLE_FILE_INFORMATION ia = {}, ib = {};
  if (a != INVALID_HANDLE_VALUE && b != INVALID_HANDLE_VALUE &&
      ::GetFileInformationByHandle(a, &ia) && ::GetFileInformationByHandle(b, &ib)) {
    const bool indexed =
        (ia.nFileIndexHigh | ia.nFileIndexLow) != 0 && (ib.nFileIndexHigh | ib.nFileIndexLow) != 0;
    if (indexed) {
      same = ia.dwVolumeSerialNumber == ib.dwVolumeSerialNumber &&
             ia.nFileIndexHigh == ib.nFileIndexHigh && ia.nFileIndexLow == ib.nFileIndexLow;
    } else {
      const wchar_t* leaf_a = wcsrchr(left, L'\\');
      const wchar_t* leaf_b = wcsrchr(right, L'\\');
      same = leaf_a && leaf_b && ::lstrcmpiW(leaf_a, leaf_b) == 0 &&
             ia.nFileSizeHigh == ib.nFileSizeHigh && ia.nFileSizeLow == ib.nFileSizeLow &&
             ::CompareFileTime(&ia.ftLastWriteTime, &ib.ftLastWriteTime) == 0;
    }
  }
  if (a != INVALID_HANDLE_VALUE) {
    ::CloseHandle(a);
  }
  if (b != INVALID_HANDLE_VALUE) {
    ::CloseHandle(b);
  }
  return same;
}

std::string FirstLineOf(const wchar_t* path) {
  // By the system's own calls and not fopen, which MSVC warns about and
  // which, in the tests that use this, is part of what is being tested.
  char line[64] = {};
  const HANDLE file =
      ::CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file != INVALID_HANDLE_VALUE) {
    DWORD read = 0;
    if (!::ReadFile(file, line, sizeof(line) - 1, &read, nullptr)) {
      read = 0;
    }
    line[read] = 0;
    ::CloseHandle(file);
  }
  std::string first(line);
  return first.substr(0, first.find_first_of("\r\n"));
}
