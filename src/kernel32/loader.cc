// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// LoadLibraryExW, for the flags older Windows refuse.
//
// The function is in every Windows. What is not is half of its flags: the
// LOAD_LIBRARY_SEARCH_ family arrived with Windows 8 and came to Vista and 7
// in update KB2533623, and the two "as a file" flags below came with Vista.
// What a Windows does with a flag it does not know depends on the Windows.
// Server 2003 fails the call with ERROR_INVALID_PARAMETER, and so do Vista
// and 7 for the search flags. XP ignores the flag and loads by the standard
// search, so a program that asked for a DLL from the system directory only
// is given the one in the current directory and told nothing. Neither is an
// answer, and the second cannot even be seen from the result. So what the
// system knows is settled before it is asked, and it is never handed a flag
// it does not know:
//
//   - The search flags, by whether kernel32 exports AddDllDirectory. That
//     export arrived together with them and is how Microsoft says to test
//     for them. Where it is there the call goes to the system as it was
//     made, and a refusal is the caller's: the flags were combined wrongly,
//     or LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR was given a relative name. The one
//     exception is the two Windows 10 flags, which Windows 8, and Vista and 7
//     with the update, refuse. Those two come off and the system is asked
//     once more, with the rest left on.
//   - Where it is not, the Windows 10 flags come off unasked and the search
//     flags are carried out by hand, as below.
//   - The "as a file" flags, by trying one on a file of the system's own,
//     once. A Windows that knows the flag gives back a handle marked as an
//     image mapping, one that ignores it a handle marked as a data file, and
//     one that refuses it gives back nothing. Only the first is handed those
//     flags.
//
// Nothing is decided from a version number: a Windows 7 with the update and
// one without are told apart by what they export and what they answer.
//
// === What the search flags become ===
//
// The misuse a current Windows refuses is refused here, with the same error,
// so that a program meets it on the machine it is written on and not only on
// an old one: LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR without a full path.
//
// LOAD_WITH_ALTERED_SEARCH_PATH together with a search flag is documented as
// a misuse too, but a current Windows was seen to accept it for a full path,
// so it is not refused here: the search flags come off and the other stays.
//
// A name with a path in it is loaded as named. The flags then only say where
// its dependencies are looked for, and LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR with
// a full path means "next to it first", which is what
// LOAD_WITH_ALTERED_SEARCH_PATH has always meant. For the other flags the
// dependencies get the standard search, which is wider than was asked for.
//
// A bare name is found the way the flags say, in this order:
//
//   - A module of that name already in the process is the answer, as it is
//     for the real function, whatever directory it came from.
//   - A name the program's manifest redirects is loaded by name, so that the
//     redirect applies. This is comctl32 version 6: asked for by its full
//     path in the system directory, it would be version 5. The redirect is
//     resolved before any directory is searched, so nothing can be planted
//     in front of it.
//   - Otherwise by full path, from each directory the flags name: the
//     application's for LOAD_LIBRARY_SEARCH_APPLICATION_DIR, the system's
//     for LOAD_LIBRARY_SEARCH_SYSTEM32, both in that order for
//     LOAD_LIBRARY_SEARCH_DEFAULT_DIRS. The current directory and PATH are
//     never tried, which is what the flags are for.
//
// LOAD_LIBRARY_SEARCH_USER_DIRS names the directories given to
// AddDllDirectory. A Windows that reaches here has no AddDllDirectory, so
// there are none, and the flag adds nothing to the list.
//
// === What the "as a file" flags become ===
//
// LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE and LOAD_LIBRARY_AS_IMAGE_RESOURCE become
// LOAD_LIBRARY_AS_DATAFILE: the file is mapped for its resources and no code
// runs, which is what both are for. What is lost is the first one's lock on
// the file and the second one's image layout. See INCOMPLETE_FUNCS.md.
//
// LOAD_LIBRARY_REQUIRE_SIGNED_TARGET is never taken off. It asks for a check,
// and loading without the check is not a lesser form of it. A Windows that
// would ignore it is not asked: the call fails with ERROR_INVALID_PARAMETER,
// which is what one that does not know it and says so answers.

#include "dispatch.h"
#include "winwrap_base.h"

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

  constexpr DWORD kAsFileFlags     = kAsImageResource | kAsDatafileExclusive;
  constexpr DWORD kWin8SearchFlags = kSearchDllLoadDir | kSearchApplicationDir | kSearchUserDirs |
                                     kSearchSystem32 | kSearchDefaultDirs;
  constexpr DWORD kWin10Flags      = kSafeCurrentDirs | kSearchSystem32NoFwd;
  // The loads that map a file and run nothing in it.
  constexpr DWORD kNoCodeFlags = kAsDatafile | kAsFileFlags;

  using LoadFn = HMODULE(WINAPI*)(LPCWSTR, HANDLE, DWORD);

  // Whether a name carries any path at all. The loader searches for a name
  // only when it does not.
  bool IsBareName(const wchar_t* name) {
    return !wcschr(name, L'\\') && !wcschr(name, L'/') && !wcschr(name, L':');
  }

  bool IsSeparator(wchar_t c) {
    return c == L'\\' || c == L'/';
  }

  // A drive and a root, or a UNC name: a path that means the same file
  // whatever the current directory is.
  bool IsFullPath(const wchar_t* name) {
    if (IsSeparator(name[0]) && IsSeparator(name[1])) {
      return true;
    }
    return name[0] != L'\0' && name[1] == L':' && IsSeparator(name[2]);
  }

  // The errors that mean "no such file here", after which the next directory
  // is worth trying. Any other failure is about a file that was found.
  bool IsNotFound(DWORD error) {
    return error == ERROR_MOD_NOT_FOUND || error == ERROR_FILE_NOT_FOUND ||
           error == ERROR_PATH_NOT_FOUND;
  }

  // Whether the activation context in force -- the program's manifest, in
  // practice -- redirects this DLL name to a side-by-side assembly.
  bool IsRedirectedByManifest(const wchar_t* name) {
    // The loader looks a name up with its default extension on, so the same
    // is done here.
    wchar_t with_extension[MAX_PATH] = {};
    const size_t length              = wcslen(name);
    if (!wcschr(name, L'.')) {
      if (length + 4 >= MAX_PATH) {
        return false;
      }
      memcpy(with_extension, name, length * sizeof(wchar_t));
      memcpy(with_extension + length, L".dll", 5 * sizeof(wchar_t));
      name = with_extension;
    }
    ACTCTX_SECTION_KEYED_DATA found = {};
    found.cbSize                    = sizeof(found);
    return ::FindActCtxSectionStringW(0, nullptr, ACTIVATION_CONTEXT_SECTION_DLL_REDIRECTION, name,
                                      &found) != FALSE;
  }

  // `name` from `directory`, by its whole path.
  HMODULE LoadFromDirectory(LoadFn system_fn,
                            const wchar_t* directory,
                            size_t directory_length,
                            const wchar_t* name,
                            HANDLE file,
                            DWORD flags) {
    wchar_t path[MAX_PATH]   = {};
    const size_t name_length = wcslen(name);
    if (directory_length == 0 || directory_length + 1 + name_length >= MAX_PATH) {
      ::SetLastError(ERROR_MOD_NOT_FOUND);
      return nullptr;
    }
    memcpy(path, directory, directory_length * sizeof(wchar_t));
    path[directory_length] = L'\\';
    // Terminator included; the bound above has left room for it.
    memcpy(path + directory_length + 1, name, (name_length + 1) * sizeof(wchar_t));
    return system_fn(path, file, flags);
  }

  // The load a Windows without the search flags can make in their place.
  // `flags` has none of them left in it; `search` is the ones that were
  // asked for. See the top of the file for each step.
  HMODULE LoadWithoutSearchFlags(LoadFn system_fn,
                                 const wchar_t* name,
                                 HANDLE file,
                                 DWORD flags,
                                 DWORD search) {
    if (!IsBareName(name)) {
      // A full path whose own directory is to be searched for what it
      // depends on. A file that is only mapped has no dependencies to find.
      if ((search & kSearchDllLoadDir) != 0 && (flags & kNoCodeFlags) == 0) {
        flags |= kAlteredSearchPath;
      }
      return system_fn(name, file, flags);
    }
    if (search == 0) {
      return system_fn(name, file, flags);
    }

    // Already here. This takes the reference LoadLibrary would have.
    if ((flags & kNoCodeFlags) == 0) {
      HMODULE present = nullptr;
      if (::GetModuleHandleExW(0, name, &present) && present) {
        return present;
      }
    }
    if (IsRedirectedByManifest(name)) {
      return system_fn(name, file, flags);
    }

    wchar_t directory[MAX_PATH] = {};
    if ((search & (kSearchApplicationDir | kSearchDefaultDirs)) != 0) {
      // The program's own path, cut back to its directory.
      DWORD length = ::GetModuleFileNameW(nullptr, directory, MAX_PATH);
      if (length >= MAX_PATH) {
        length = 0; // Truncated, and so not a path to anything.
      }
      while (length != 0 && !IsSeparator(directory[length - 1])) {
        --length;
      }
      if (length > 1) {
        const HMODULE loaded =
            LoadFromDirectory(system_fn, directory, length - 1, name, file, flags);
        if (loaded || !IsNotFound(::GetLastError())) {
          return loaded;
        }
      }
    }
    if ((search & (kSearchSystem32 | kSearchDefaultDirs)) != 0) {
      const UINT length = ::GetSystemDirectoryW(directory, MAX_PATH);
      if (length != 0 && length < MAX_PATH) {
        const HMODULE loaded = LoadFromDirectory(system_fn, directory, length, name, file, flags);
        if (loaded || !IsNotFound(::GetLastError())) {
          return loaded;
        }
      }
    }
    ::SetLastError(ERROR_MOD_NOT_FOUND);
    return nullptr;
  }

  // What this Windows does with the "as a file" flags, found by trying one.
  enum AsFileFlags : LONG {
    kAsFileUntried = 0,
    kAsFileKnown,   // Vista and later: the file is mapped as asked.
    kAsFileRefused, // Server 2003: ERROR_INVALID_PARAMETER.
    kAsFileIgnored, // XP: loaded as if the flag were not there.
  };

  // Tried on cmd.exe in the system directory: a file every Windows has and
  // no process has loaded, which matters because a module that is already
  // loaded is given back as it is, whatever was asked. The flag is tried
  // together with LOAD_LIBRARY_AS_DATAFILE, so that a Windows which ignores
  // it still only maps the file and runs nothing. The last error is left as
  // it was. Two threads here at once both find the same answer.
  AsFileFlags HowAsFileFlagsAreTaken(LoadFn system_fn) {
    static volatile LONG cached = kAsFileUntried;
    LONG answer                 = cached;
    if (answer != kAsFileUntried) {
      return static_cast<AsFileFlags>(answer);
    }
    const DWORD saved_error   = ::GetLastError();
    answer                    = kAsFileRefused;
    wchar_t path[MAX_PATH]    = {};
    const UINT length         = ::GetSystemDirectoryW(path, MAX_PATH);
    constexpr wchar_t kFile[] = L"\\cmd.exe";
    if (length != 0 && length + sizeof(kFile) / sizeof(wchar_t) <= MAX_PATH) {
      memcpy(path + length, kFile, sizeof(kFile));
      if (const HMODULE module = system_fn(path, nullptr, kAsDatafile | kAsImageResource)) {
        // The low bits of a handle are how the loader marks a mapping: the
        // first for a data file, the second for an image's resources.
        answer = (reinterpret_cast<ULONG_PTR>(module) & 2) != 0 ? kAsFileKnown : kAsFileIgnored;
        ::FreeLibrary(module);
      }
    }
    ::SetLastError(saved_error);
    ::InterlockedExchange(&cached, answer);
    return static_cast<AsFileFlags>(answer);
  }

} // namespace

extern "C" {

HMODULE WINAPI ww_LoadLibraryExW(LPCWSTR lpLibFileName, HANDLE hFile, DWORD dwFlags) {
  // Unlike every other shim, the system always has this function.
  const LoadFn system_fn = WW_TRYFUNC(::winwrap::Module::hKernel32, LoadLibraryExW);
  if (!system_fn) {
    ::SetLastError(ERROR_PROC_NOT_FOUND);
    return nullptr;
  }

  // Nothing newer than XP was asked for, or there is no name to work on:
  // the answer is the system's.
  constexpr DWORD kNewerFlags =
      kAsFileFlags | kRequireSignedTarget | kWin8SearchFlags | kWin10Flags;
  if (!lpLibFileName || (dwFlags & kNewerFlags) == 0) {
    return system_fn(lpLibFileName, hFile, dwFlags);
  }

  DWORD flags = dwFlags;

  // A Windows that has the search flags. It refuses what it does not know,
  // so it is asked, and only the Windows 10 flags can be why it refused. The
  // no-forwarder one is still a request for the system directory, and stays
  // one. The lookup leaves the last error alone.
  if (WW_TRYFUNC_AS(void*, ::winwrap::Module::hKernel32, "AddDllDirectory")) {
    const HMODULE loaded = system_fn(lpLibFileName, hFile, flags);
    if (loaded || ::GetLastError() != ERROR_INVALID_PARAMETER || (flags & kWin10Flags) == 0) {
      return loaded;
    }
    if ((flags & kSearchSystem32NoFwd) != 0) {
      flags |= kSearchSystem32;
    }
    flags &= ~kWin10Flags;
    return system_fn(lpLibFileName, hFile, flags);
  }

  // One that does not, and may not even say so. From here it is handed only
  // what it is known to understand.
  if ((flags & kSearchSystem32NoFwd) != 0) {
    flags |= kSearchSystem32;
  }
  flags &= ~kWin10Flags;
  const DWORD search = flags & kWin8SearchFlags;
  flags &= ~kWin8SearchFlags;

  if ((flags & (kAsFileFlags | kRequireSignedTarget)) != 0) {
    const AsFileFlags taken = HowAsFileFlagsAreTaken(system_fn);
    // The check cannot be made by hand, and a Windows that ignores flags
    // would load the file unchecked. One that refuses them, or knows them,
    // gives its own answer below.
    if ((flags & kRequireSignedTarget) != 0 && taken == kAsFileIgnored) {
      ::SetLastError(ERROR_INVALID_PARAMETER);
      return nullptr;
    }
    if ((flags & kAsFileFlags) != 0 && taken != kAsFileKnown) {
      flags = (flags & ~kAsFileFlags) | kAsDatafile;
    }
  }

  if (search == 0) {
    return system_fn(lpLibFileName, hFile, flags);
  }

  // The search flags by hand. First what a Windows that knows them would
  // have refused, so that this one refuses it too.
  if ((search & kSearchDllLoadDir) != 0 && !IsFullPath(lpLibFileName)) {
    ::SetLastError(ERROR_INVALID_PARAMETER);
    return nullptr;
  }
  return LoadWithoutSearchFlags(system_fn, lpLibFileName, hFile, flags, search);
}

} // extern "C"
