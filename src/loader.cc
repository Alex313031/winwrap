// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// LoadLibraryExW, for the flags older Windows refuse.
//
// The function is in every Windows. What is not is half of its flags: the
// LOAD_LIBRARY_SEARCH_ family arrived with Windows 8 and came to Vista and 7
// in update KB2533623, and the two "as a file" flags below came with Vista.
// A Windows that does not know a flag does not ignore it. The call fails
// with ERROR_INVALID_PARAMETER, and a program that asked for comctl32 from
// the system directory, in the way it is now told to, gets nothing at all.
//
// So the system is asked first, exactly as the caller asked. Only when it
// refuses with that error, and one of these flags was set, is the call made
// again in a form the old Windows understands. Windows that know the flags
// never reach the second call, and nothing is decided from a version number:
// a Windows 7 with the update and one without are told apart by what they
// answer.
//
// === What each flag becomes ===
//
// LOAD_LIBRARY_SEARCH_SYSTEM32, the common one. Its purpose is that a system
// DLL named without a path cannot be answered by a file planted beside the
// program or in the current directory. The old way to get that is to name
// the file in full, so a bare name is loaded from the system directory by
// its whole path. This keeps what the flag is for.
//
// LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR with a full path means "find this DLL's
// own dependencies next to it first", which is what
// LOAD_WITH_ALTERED_SEARCH_PATH has always meant.
//
// The remaining search flags, alone or combined -- the application
// directory, the default directories, directories added with AddDllDirectory
// -- become the standard search. That is wider than what was asked for: it
// includes the current directory and PATH. It cannot be narrowed without
// reimplementing the search, and an old Windows without these flags has no
// AddDllDirectory either, so no caller there can have set up the directories
// the flags refer to.
//
// LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE and LOAD_LIBRARY_AS_IMAGE_RESOURCE become
// LOAD_LIBRARY_AS_DATAFILE: the file is mapped for its resources and no code
// runs, which is what both are for. What is lost is the first one's lock on
// the file and the second one's image layout. See INCOMPLETE_FUNCS.md.
//
// LOAD_LIBRARY_REQUIRE_SIGNED_TARGET is not retried. It asks for a check, and
// loading without the check is not a lesser form of it.

#include <string.h> // wcslen, wcschr

#include "dispatch.h"
#include "winwrap.h"

namespace {

  // The flags by number, since the headers have them only for a later
  // Windows than winwrap compiles for.
  constexpr DWORD kAsDatafile           = 0x00000002; // LOAD_LIBRARY_AS_DATAFILE
  constexpr DWORD kAlteredSearchPath    = 0x00000008; // LOAD_WITH_ALTERED_SEARCH_PATH
  constexpr DWORD kAsImageResource      = 0x00000020; // Vista
  constexpr DWORD kAsDatafileExclusive  = 0x00000040; // Vista
  constexpr DWORD kRequireSignedTarget  = 0x00000080; // Vista
  constexpr DWORD kSearchDllLoadDir     = 0x00000100; // Windows 8, KB2533623
  constexpr DWORD kSearchApplicationDir = 0x00000200;
  constexpr DWORD kSearchUserDirs       = 0x00000400;
  constexpr DWORD kSearchSystem32       = 0x00000800;
  constexpr DWORD kSearchDefaultDirs    = 0x00001000;
  constexpr DWORD kSafeCurrentDirs      = 0x00002000; // Windows 10
  constexpr DWORD kSearchSystem32NoFwd  = 0x00004000; // Windows 10

  constexpr DWORD kAsFileFlags = kAsImageResource | kAsDatafileExclusive;
  constexpr DWORD kSearchFlags = kSearchDllLoadDir | kSearchApplicationDir | kSearchUserDirs |
                                 kSearchSystem32 | kSearchDefaultDirs | kSafeCurrentDirs |
                                 kSearchSystem32NoFwd;

  // Whether a name carries any path at all. The loader searches for a name
  // only when it does not.
  bool IsBareName(const wchar_t* name) {
    return !wcschr(name, L'\\') && !wcschr(name, L'/') && !wcschr(name, L':');
  }

} // namespace

extern "C" {

HMODULE WINAPI ww_LoadLibraryExW(LPCWSTR lpLibFileName, HANDLE hFile, DWORD dwFlags) {
  // Unlike every other shim, the system always has this function, and it is
  // always asked first.
  const auto system_fn = WW_TRYFUNC(::winwrap::Module::hKernel32, LoadLibraryExW);
  if (!system_fn) {
    ::SetLastError(ERROR_PROC_NOT_FOUND);
    return nullptr;
  }
  const HMODULE loaded = system_fn(lpLibFileName, hFile, dwFlags);
  if (loaded) {
    return loaded;
  }

  // The one failure that means "I do not know that flag", and only if there
  // was a flag it might not have known. Anything else is the caller's answer,
  // with the last error as the system left it.
  if (::GetLastError() != ERROR_INVALID_PARAMETER || !lpLibFileName ||
      (dwFlags & (kAsFileFlags | kSearchFlags)) == 0 || (dwFlags & kRequireSignedTarget) != 0) {
    return nullptr;
  }

  DWORD flags = dwFlags & ~(kAsFileFlags | kSearchFlags);
  if (dwFlags & kAsFileFlags) {
    flags |= kAsDatafile;
  }

  const bool bare = IsBareName(lpLibFileName);

  // Asked for the system directory and nowhere that comes before it: by full
  // path. The other search flags that can accompany this one all put some
  // directory ahead of the system's, and then the standard search, which
  // does the same, is the nearer match.
  const bool system_only =
      (dwFlags & (kSearchSystem32 | kSearchSystem32NoFwd)) != 0 &&
      (dwFlags & (kSearchDllLoadDir | kSearchApplicationDir | kSearchDefaultDirs)) == 0;
  if (bare && system_only) {
    wchar_t path[MAX_PATH]   = {};
    const UINT length        = ::GetSystemDirectoryW(path, MAX_PATH);
    const size_t name_length = wcslen(lpLibFileName);
    if (length == 0 || length + 1 + name_length >= MAX_PATH) {
      ::SetLastError(ERROR_MOD_NOT_FOUND);
      return nullptr;
    }
    path[length] = L'\\';
    // Terminator included; the bound above has left room for it.
    memcpy(path + length + 1, lpLibFileName, (name_length + 1) * sizeof(wchar_t));
    return system_fn(path, hFile, flags);
  }

  // A full path whose own directory is to be searched for what it depends on.
  if (!bare && (dwFlags & kSearchDllLoadDir) != 0 && (flags & kAsDatafile) == 0) {
    flags |= kAlteredSearchPath;
  }
  return system_fn(lpLibFileName, hFile, flags);
}

} // extern "C"
