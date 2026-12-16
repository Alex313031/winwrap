// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// SymGetSearchPathW and SymSetSearchPathW. dbghelp, Vista -- or rather,
// dbghelp 6.3, which is the version Vista ships. XP's is 5.1, and has both
// functions in their ANSI form only.
//
// So each is its ANSI sibling with a conversion on either side. The path is a
// list of directories, which the ANSI code page of the machine can represent
// or the directories could not have been created through the ANSI API; a
// character it cannot represent becomes the default character and that one
// entry fails to match, which is the worst that happens.
//
// What makes these worth having is the caller. V8's symbol initialisation, in
// base/debug/stack_trace_win.cc, reads the search path and writes it back with
// the executable's directory appended, and treats a failure of either as a
// failure to initialise symbols at all -- so on XP every native stack trace
// went unsymbolised, or, where dbghelp is delay-loaded, faulted in the
// delay-load helper on the first of the two.
//
// Which dbghelp matters, and it is not winwrap's to choose. A symbol session
// belongs to the module instance SymInitialize was called in: a program that
// ships its own dbghelp.dll beside the executable and one that uses the
// system's have sessions in different DLLs, and a call made into the other
// one finds nothing. So this asks for dbghelp by bare name. If a module of
// that name is already in the process the loader hands that one back
// whatever directory it came from, and by the time a search path is being
// asked about that is the one the caller initialised; if there is none, the
// search goes exactly as it would have for the delay-load thunk this stands
// in for. That is why it does not use LoadedLibrary, which would insist
// on System32's.
//
// LoadLibraryW even when the module is already there, and not
// GetModuleHandleW, because the handle and the function addresses found in it
// are kept for the life of the process and so need a reference to match. A
// borrowed handle would go stale the moment the program unloaded its dbghelp,
// and the next call here would jump into memory that was no longer a DLL.
// Holding the reference also means a later load by name can only ever find
// this same copy.

#include "dbghelp.h"

#include "dispatch.h"

namespace {

  using winwrap::kAbsent;

  using SymGetSearchPathAFn = BOOL(WINAPI*)(HANDLE, PSTR, DWORD);
  using SymSetSearchPathAFn = BOOL(WINAPI*)(HANDLE, PCSTR);

  std::atomic<void*> g_dbghelp{nullptr};
  std::atomic<void*> g_get_wide{nullptr};
  std::atomic<void*> g_set_wide{nullptr};
  std::atomic<void*> g_get_ansi{nullptr};
  std::atomic<void*> g_set_ansi{nullptr};

  HMODULE Dbghelp() {
    void* cached = g_dbghelp.load(std::memory_order_relaxed);
    if (cached != nullptr) {
      return cached == kAbsent ? nullptr : static_cast<HMODULE>(cached);
    }
    const DWORD entry_error = ::GetLastError();
    // Two threads arriving together take a reference each, which costs one
    // surplus count on a library that is now never unloaded anyway.
    HMODULE module = ::LoadLibraryW(L"dbghelp.dll");
    g_dbghelp.store(module ? static_cast<void*>(module) : kAbsent, std::memory_order_relaxed);
    ::SetLastError(entry_error);
    return module;
  }

  // A buffer from the process heap, freed on the way out. Not the CRT's
  // allocator: a symbol path is being asked for because something has gone
  // wrong, and the less this leans on at that moment the better.
  class HeapBuffer {
   public:
    explicit HeapBuffer(size_t bytes)
        : memory_(::HeapAlloc(::GetProcessHeap(), HEAP_ZERO_MEMORY, bytes)) {}
    ~HeapBuffer() {
      if (memory_) {
        ::HeapFree(::GetProcessHeap(), 0, memory_);
      }
    }
    HeapBuffer(const HeapBuffer&)            = delete;
    HeapBuffer& operator=(const HeapBuffer&) = delete;

    template <typename T>
    T* As() const {
      return static_cast<T*>(memory_);
    }
    explicit operator bool() const { return memory_ != nullptr; }

   private:
    void* memory_;
  };

} // namespace

extern "C" {

BOOL WINAPI ww_SymGetSearchPathW(HANDLE hProcess, PWSTR SearchPath, DWORD SearchPathLength) {
  const HMODULE dbghelp = Dbghelp();

  // Hand straight over where this dbghelp has the function itself.
  if (const auto system_fn = reinterpret_cast<decltype(&ww_SymGetSearchPathW)>(
          ::winwrap::ResolveFrom(g_get_wide, dbghelp, "SymGetSearchPathW"))) {
    return system_fn(hProcess, SearchPath, SearchPathLength);
  }
  const auto get_ansi = reinterpret_cast<SymGetSearchPathAFn>(
      ::winwrap::ResolveFrom(g_get_ansi, dbghelp, "SymGetSearchPath"));
  if (!get_ansi) {
    ::SetLastError(ERROR_PROC_NOT_FOUND);
    return FALSE;
  }
  if (!SearchPath || SearchPathLength == 0) {
    ::SetLastError(ERROR_INVALID_PARAMETER);
    return FALSE;
  }

  // The length is in characters, and a wide character can take two bytes in a
  // double-byte code page, so the ANSI buffer has room for twice as many.
  // Asking for less would truncate a path that fits the caller's buffer.
  //
  // The buffer itself is larger than the length the ANSI function is told.
  // XP's dbghelp copies with strncat, which appends as many characters as it
  // was given room for and then a terminator after them: a path at least as
  // long as the buffer is written one byte past its end. With a buffer of
  // exactly the stated length that byte lands on the heap's own bookkeeping
  // for the next block, and the process dies somewhere unrelated, much
  // later, if at all. A few bytes spare and not one, since nothing is saved
  // by cutting it fine against a function already caught counting wrong.
  constexpr DWORD kSpare  = 8;
  const DWORD ansi_length = SearchPathLength > 0x3FFFFFFF ? 0x7FFFFFF0 : SearchPathLength * 2;
  HeapBuffer ansi(static_cast<size_t>(ansi_length) + kSpare);
  if (!ansi) {
    ::SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return FALSE;
  }
  if (!get_ansi(hProcess, ansi.As<char>(), ansi_length)) {
    return FALSE; // With dbghelp's own error: no such session, usually.
  }
  // Terminated here whatever was done there, in the spare room, so that a
  // path that filled the stated length keeps its last character.
  ansi.As<char>()[ansi_length] = '\0';

  if (ansi.As<char>()[0] == '\0') {
    SearchPath[0] = L'\0';
    return TRUE;
  }
  const int written = ::MultiByteToWideChar(CP_ACP, 0, ansi.As<char>(), -1, SearchPath,
                                            static_cast<int>(SearchPathLength));
  if (written == 0) {
    // Too long for the caller's buffer. What dbghelp's own wide function does
    // here is not what its documentation would lead anyone to expect, and
    // was found by asking it: on Vista, 7 and 8 it returns TRUE, sets no
    // error, and leaves the buffer holding an empty string. This does the
    // same. A shim that failed instead would be the more defensible function
    // and a different one -- and the difference would land on XP alone, where
    // a caller that treats failure as "no symbols at all", as V8 does, would
    // lose them over a short buffer that costs it nothing anywhere else.
    SearchPath[0] = L'\0';
    ::SetLastError(ERROR_SUCCESS);
    return TRUE;
  }
  return TRUE;
}

BOOL WINAPI ww_SymSetSearchPathW(HANDLE hProcess, PCWSTR SearchPath) {
  const HMODULE dbghelp = Dbghelp();

  if (const auto system_fn = reinterpret_cast<decltype(&ww_SymSetSearchPathW)>(
          ::winwrap::ResolveFrom(g_set_wide, dbghelp, "SymSetSearchPathW"))) {
    return system_fn(hProcess, SearchPath);
  }
  const auto set_ansi = reinterpret_cast<SymSetSearchPathAFn>(
      ::winwrap::ResolveFrom(g_set_ansi, dbghelp, "SymSetSearchPath"));
  if (!set_ansi) {
    ::SetLastError(ERROR_PROC_NOT_FOUND);
    return FALSE;
  }
  // Null is meaningful: it resets the path to dbghelp's default.
  if (!SearchPath) {
    return set_ansi(hProcess, nullptr);
  }

  const int bytes = ::WideCharToMultiByte(CP_ACP, 0, SearchPath, -1, nullptr, 0, nullptr, nullptr);
  if (bytes <= 0) {
    return FALSE; // With WideCharToMultiByte's error.
  }
  HeapBuffer ansi(static_cast<size_t>(bytes));
  if (!ansi) {
    ::SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return FALSE;
  }
  if (::WideCharToMultiByte(CP_ACP, 0, SearchPath, -1, ansi.As<char>(), bytes, nullptr, nullptr) ==
      0) {
    return FALSE;
  }
  return set_ansi(hProcess, ansi.As<char>());
}

} // extern "C"
