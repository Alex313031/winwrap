## Winwrap Public Header

A C++ header for the extra functions that winwrap exports, for if one wants
to make direct calls to them in consumer code. Of particular use to projects
that are restoring legacy support is the `GetRealNTVersion` function, which
will give the actual NT version number of the running system, unaffected
by the application manifest or the settings on the Compatibility tab. This is
useful for gating code that should only run on a given Windows version.

Requires a C++ compiler.

There are three functions here:

`GetWinWrapVersion()` - Returns winwrap's version as a `wchar_t` string, and optionally the major, minor and build numbers through three pointers.

`IsRunningOnWine()` - Whether the consumer is running on [WINE](https://www.winehq.org/). Optionally also gives Wine's version, as a `const char*` string.

`GetRealNTVersion()` - Returns the real Windows NT version from `ntdll.dll`, as a `uint32_t` (DWORD) in the same format that the Windows headers use,
                       i.e. `0x0501` for NT 5.1 (Windows XP). Returns 0 if the version cannot be determined, so compare with `>=`.
                       Optionally also gives the build number (e.g. `2600`) through a pointer.
