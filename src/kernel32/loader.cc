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
// What the flags name is a list of directories, in this order:
//
//   - the directory of the DLL itself, for LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR,
//     which is why that flag needs a full path;
//   - the application's, for LOAD_LIBRARY_SEARCH_APPLICATION_DIR;
//   - the one given to SetDllDirectory, if any, for
//     LOAD_LIBRARY_SEARCH_USER_DIRS. That flag also means the directories
//     given to AddDllDirectory, and a Windows that reaches here has no
//     AddDllDirectory, so there are none of those;
//   - the system's, for LOAD_LIBRARY_SEARCH_SYSTEM32.
//
// LOAD_LIBRARY_SEARCH_DEFAULT_DIRS is the last three together. The current
// directory and PATH are never in the list, which is what the flags are for.
//
// A library that is loaded to be run is then loaded by ntdll's LdrLoadDll
// with that list as its search path. It is the function LoadLibraryExW
// itself ends in, after working out a list of its own, and what the list
// governs there is everything the flags are meant to govern: where the DLL
// is looked for and where each DLL it depends on is looked for, all the way
// down. The loader's own rules stay in force around it, as they do for the
// real function -- a module of that name already in the process is the
// answer, a name the program's manifest redirects goes where the manifest
// says (comctl32 version 6), and a known DLL is the system's. A name given
// with a full path is that file; one given with a relative path is looked
// for under each directory in the list, as the documentation says of the
// real one.
//
// On the Windows that reach here, XP to 7, the first argument of LdrLoadDll
// is that search path. From Windows 8 it can be something else, and from
// Windows 8 this code is not reached.
//
// Two kinds of load do not go that way, and are made through the system's
// LoadLibraryExW instead, by full path from each directory of the list in
// turn:
//
//   - One that maps the file and runs nothing, LOAD_LIBRARY_AS_DATAFILE and
//     its relatives. Mapping is kernel32's work and not LdrLoadDll's, and
//     such a file has no dependencies for the list to matter to. A name with
//     a path in it is mapped as named.
//   - One with a flag that kernel32 turns into something for the loader in a
//     way this does not presume to copy: LOAD_IGNORE_CODE_AUTHZ_LEVEL,
//     LOAD_LIBRARY_REQUIRE_SIGNED_TARGET. Loaded by full path, the DLL is
//     the one asked for and its dependencies get the standard search, which
//     is wider than was asked. Before the directories, as above, come a
//     module already in the process and a name the manifest redirects.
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
#include "kernel32.h"

namespace {

  // The flags by number, since the headers have them only for a later
  // Windows than winwrap compiles for.
  constexpr DWORD kDontResolve          = 0x00000001; // DONT_RESOLVE_DLL_REFERENCES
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
  // ntdll's loader, as it is from XP to 7: a search path, the loader's own
  // flags, the name, and where the handle goes.
  using LdrLoadDllFn            = LONG(NTAPI*)(PCWSTR, PULONG, PUNICODE_STRING, HMODULE*);
  using RtlNtStatusToDosErrorFn = ULONG(NTAPI*)(LONG);
  using GetDllDirectoryFn       = DWORD(WINAPI*)(DWORD, LPWSTR);
  // Both from XP, and so looked for like anything else a Windows might not
  // have: imported by name they would keep winwrap from loading on one
  // without them.
  using GetModuleHandleExFn = BOOL(WINAPI*)(DWORD, LPCWSTR, HMODULE*);
  using FindActCtxStringFn =
      BOOL(WINAPI*)(DWORD, const GUID*, ULONG, LPCWSTR, ACTCTX_SECTION_KEYED_DATA*);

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
  // practice -- redirects this DLL name to a side-by-side assembly. Never,
  // on a Windows from before activation contexts.
  bool IsRedirectedByManifest(const wchar_t* name) {
    const auto find_string =
        WW_TRYFUNC_AS(FindActCtxStringFn, ::winwrap::Module::hKernel32, "FindActCtxSectionStringW");
    if (!find_string) {
      return false;
    }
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
    return find_string(0, nullptr, ACTIVATION_CONTEXT_SECTION_DLL_REDIRECTION, name, &found) !=
           FALSE;
  }

  // A module of this name that the process already has, with the reference
  // LoadLibrary would have taken on it, or null.
  //
  // GetModuleHandleExW does both at once. Where there is none, the handle is
  // found without a reference and the reference is taken by loading the file
  // the handle names, by its whole path: the loader answers that with the
  // module it already has. If the module went away in between, the file is
  // loaded afresh, which is still the module of that name.
  HMODULE AlreadyLoaded(LoadFn system_fn, const wchar_t* name) {
    if (const auto get_handle = WW_TRYFUNC_AS(GetModuleHandleExFn, ::winwrap::Module::hKernel32,
                                              "GetModuleHandleExW")) {
      HMODULE present = nullptr;
      return get_handle(0, name, &present) ? present : nullptr;
    }
    const HMODULE present = ::GetModuleHandleW(name);
    if (!present) {
      return nullptr;
    }
    wchar_t path[MAX_PATH] = {};
    const DWORD length     = ::GetModuleFileNameW(present, path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
      return nullptr;
    }
    return system_fn(path, nullptr, 0);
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
    // A directory may come with its separator, as the root of a drive must.
    if (!IsSeparator(path[directory_length - 1])) {
      path[directory_length++] = L'\\';
    }
    // Terminator included; the bound above has left room for it.
    memcpy(path + directory_length, name, (name_length + 1) * sizeof(wchar_t));
    return system_fn(path, file, flags);
  }

  // The three directories the flags can name besides the DLL's own. Each
  // writes into a buffer of MAX_PATH and returns the length, or zero when
  // there is no such directory to search.

  // The program's own path, cut back to its directory, separator kept.
  size_t ApplicationDirectory(wchar_t* directory) {
    DWORD length = ::GetModuleFileNameW(nullptr, directory, MAX_PATH);
    if (length >= MAX_PATH) {
      return 0; // Truncated, and so not a path to anything.
    }
    while (length != 0 && !IsSeparator(directory[length - 1])) {
      --length;
    }
    directory[length] = L'\0';
    return length;
  }

  size_t SystemDirectory(wchar_t* directory) {
    const UINT length = ::GetSystemDirectoryW(directory, MAX_PATH);
    return length < MAX_PATH ? length : 0;
  }

  // What the program gave SetDllDirectory, which is the one user directory a
  // Windows without AddDllDirectory can have. Nothing if it gave none, or
  // gave the empty string, which is a different request: that one takes the
  // current directory out of the standard search and adds no directory.
  // The function is from XP's first service pack, so it is looked for.
  size_t UserDirectory(wchar_t* directory) {
    const auto get_directory =
        WW_TRYFUNC_AS(GetDllDirectoryFn, ::winwrap::Module::hKernel32, "GetDllDirectoryW");
    if (!get_directory) {
      return 0;
    }
    const DWORD length = get_directory(MAX_PATH, directory);
    return length < MAX_PATH ? length : 0;
  }

  // The list of directories the flags name, as the loader takes it, with a
  // semicolon between one and the next. Room for the four there can be.
  //
  // None before the first and none after the last. An empty entry is not
  // nothing to the loader, and a list that is empty altogether least of
  // all: XP's takes that for no list and makes the standard search, current
  // directory included. So a list with nothing in it is never handed over;
  // see empty().
  class SearchList {
   public:
    void Add(const wchar_t* directory, size_t length) {
      if (length == 0) {
        return;
      }
      if (length_ + length + 2 > kCapacity) {
        fits_ = false;
        return;
      }
      if (length_ != 0) {
        text_[length_++] = L';';
      }
      memcpy(text_ + length_, directory, length * sizeof(wchar_t));
      length_ += length;
      text_[length_] = L'\0';
    }
    bool empty() const { return length_ == 0; }
    // False if a directory was left out for want of room, in which case the
    // list is not the one that was asked for and must not be used.
    bool fits() const { return fits_; }
    const wchar_t* text() const { return text_; }

   private:
    static constexpr size_t kCapacity = 4 * (MAX_PATH + 1) + 1;
    wchar_t text_[kCapacity]          = {};
    size_t length_                    = 0;
    bool fits_                        = true;
  };

  // `name` loaded by the loader itself, with `list` as everywhere it may
  // look, for the DLL and for what the DLL depends on. What kernel32 does
  // on the way to the same call is done here: a name loses its trailing
  // spaces, and DONT_RESOLVE_DLL_REFERENCES is the loader's flag for an
  // image that is not to be run.
  HMODULE LoadBySearchList(LdrLoadDllFn loader,
                           const wchar_t* list,
                           const wchar_t* name,
                           DWORD flags) {
    size_t length = wcslen(name);
    while (length != 0 && name[length - 1] == L' ') {
      --length;
    }
    // A counted string holds its length in bytes in sixteen bits.
    if (length == 0 || length > 0x7FFE) {
      ::SetLastError(length == 0 ? ERROR_MOD_NOT_FOUND : ERROR_FILENAME_EXCED_RANGE);
      return nullptr;
    }
    UNICODE_STRING counted = {};
    counted.Length         = static_cast<USHORT>(length * sizeof(wchar_t));
    counted.MaximumLength  = counted.Length;
    counted.Buffer         = const_cast<wchar_t*>(name);

    ULONG loader_flags = (flags & kDontResolve) != 0 ? IMAGE_FILE_EXECUTABLE_IMAGE : 0;
    HMODULE module     = nullptr;
    const LONG status  = loader(list, &loader_flags, &counted, &module);
    if (status < 0) {
      const auto to_error = WW_TRYFUNC_AS(RtlNtStatusToDosErrorFn, ::winwrap::Module::hNtDll,
                                          "RtlNtStatusToDosError");
      ::SetLastError(to_error ? to_error(status) : ERROR_MOD_NOT_FOUND);
      return nullptr;
    }
    return module;
  }

  // File redirection, switched back on for as long as one of these lives.
  //
  // A 32-bit program on a 64-bit Windows has its system directory redirected
  // to the 32-bit one, and a thread can switch that off for itself with
  // Wow64DisableWow64FsRedirection. On such a thread the system directory's
  // path leads to 64-bit DLLs, which a 32-bit process cannot load. A Windows
  // with the search flags is not caught by this: its loader works with
  // redirection on whatever the thread has set. The Windows that reach the
  // search below do not, so it is done for them here, and the thread's own
  // setting is put back afterwards.
  //
  // Only around the search made by hand. A load the system makes by itself
  // is left as that Windows makes it, with or without winwrap.
  //
  // ntdll has the function on a 64-bit Windows, and reports failure on a
  // 32-bit one where it has it at all. Either way nothing is changed, and
  // nothing is put back. A 64-bit build has no redirection to mind.
  class WithFsRedirection {
   public:
#if defined(_M_IX86) || defined(__i386__)
    WithFsRedirection() {
      if (const auto set = Function()) {
        // Null is "not disabled".
        changed_ = set(nullptr, &previous_) >= 0;
      }
    }
    ~WithFsRedirection() {
      if (changed_) {
        Function()(previous_, &previous_);
      }
    }
#else
    WithFsRedirection() {}
#endif
    WithFsRedirection(const WithFsRedirection&)            = delete;
    WithFsRedirection& operator=(const WithFsRedirection&) = delete;

#if defined(_M_IX86) || defined(__i386__)
   private:
    using SetFn = LONG(NTAPI*)(PVOID, PVOID*);
    static SetFn Function() {
      return WW_TRYFUNC_AS(SetFn, ::winwrap::Module::hNtDll, "RtlWow64EnableFsRedirectionEx");
    }
    PVOID previous_ = nullptr;
    bool changed_   = false;
#endif
  };

  // The load a Windows without the search flags can make in their place.
  // `flags` has none of them left in it; `search` is the ones that were
  // asked for, and is not zero. See the top of the file for each step.
  HMODULE LoadWithoutSearchFlags(LoadFn system_fn,
                                 const wchar_t* name,
                                 HANDLE file,
                                 DWORD flags,
                                 DWORD search) {
    // For everything below, and for the DLL's own start-up code with it, as
    // on a Windows that does this itself.
    const WithFsRedirection redirected;

    const bool app_dir    = (search & (kSearchApplicationDir | kSearchDefaultDirs)) != 0;
    const bool user_dir   = (search & (kSearchUserDirs | kSearchDefaultDirs)) != 0;
    const bool system_dir = (search & (kSearchSystem32 | kSearchDefaultDirs)) != 0;
    // The DLL's own directory, which only a full path has. Asked for by the
    // search flag, which the caller has checked came with a full path, or by
    // the older flag that means the same and was left on.
    const bool own_dir = IsFullPath(name) &&
                         ((search & kSearchDllLoadDir) != 0 || (flags & kAlteredSearchPath) != 0);

    wchar_t directory[MAX_PATH] = {};

    // A library to be run, with no flag on it but the ones accounted for:
    // the loader, with the list.
    if ((flags & ~(kDontResolve | kAlteredSearchPath)) == 0) {
      const auto loader = WW_TRYFUNC_AS(LdrLoadDllFn, ::winwrap::Module::hNtDll, "LdrLoadDll");
      SearchList list;
      if (own_dir) {
        size_t length = wcslen(name);
        while (length != 0 && !IsSeparator(name[length - 1])) {
          --length;
        }
        list.Add(name, length);
      }
      if (app_dir) {
        list.Add(directory, ApplicationDirectory(directory));
      }
      if (user_dir) {
        list.Add(directory, UserDirectory(directory));
      }
      if (system_dir) {
        list.Add(directory, SystemDirectory(directory));
      }
      if (loader && list.fits() && !list.empty()) {
        return LoadBySearchList(loader, list.text(), name, flags);
      }
      // No loader to be found, a directory too long for the list, or no
      // directory at all -- LOAD_LIBRARY_SEARCH_USER_DIRS in a program that
      // has given none. By hand, below, which is short of the above only in
      // where dependencies are looked for, and which with no directory finds
      // what needs none: a module already here, or one the manifest names.
    }

    if (!IsBareName(name)) {
      // A full path whose own directory is to be searched for what it
      // depends on. A file that is only mapped has no dependencies to find.
      if (own_dir && (flags & kNoCodeFlags) == 0) {
        flags |= kAlteredSearchPath;
      }
      return system_fn(name, file, flags);
    }

    // Already here. This takes the reference LoadLibrary would have.
    if ((flags & kNoCodeFlags) == 0) {
      if (const HMODULE present = AlreadyLoaded(system_fn, name)) {
        return present;
      }
    }
    if (IsRedirectedByManifest(name)) {
      return system_fn(name, file, flags);
    }

    // From each directory in turn, by full path.
    using DirectoryFn = size_t (*)(wchar_t*);
    const struct {
      bool wanted;
      DirectoryFn find;
    } kDirectories[] = {
        {app_dir, &ApplicationDirectory},
        {user_dir, &UserDirectory},
        {system_dir, &SystemDirectory},
    };
    for (const auto& entry : kDirectories) {
      if (!entry.wanted) {
        continue;
      }
      const size_t length = entry.find(directory);
      if (length == 0) {
        continue;
      }
      const HMODULE loaded = LoadFromDirectory(system_fn, directory, length, name, file, flags);
      if (loaded || !IsNotFound(::GetLastError())) {
        return loaded;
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
