# winwrap.dll

What only the shared form of winwrap, `winwrap.dll`, is built from. The
static library uses none of it.

| File | What it is |
|---|---|
| `winwrap.def` | The export table. Written by hand. |
| `winwrap_gnu_x86.def` | The same table for the 32-bit MinGW build. Generated. |
| `winwrap_gnu_x64.def` | The same table for the 64-bit MinGW build. Generated. |
| `winwrap_dll.cc` | `DllMain` and `DllGetVersion`. |
| `winwrap.rc` | The version resource. |

The rest of this file is about the `.def` files.

## What the export table does

The static form of winwrap redirects a program's calls by defining the import
slots itself; `src/asm/README.md` describes that. The shared form does it
with exports instead. `winwrap.dll` exports each replacement under the Win32
function's own name:

```
EXPORTS
    GetTickCount64 = ww_GetTickCount64
```

The left side is the name the DLL exports, the right side the function inside
it. The import library made from this table therefore defines
`__imp_GetTickCount64`, and a program that links it before the system import
libraries binds `GetTickCount64` to `winwrap.dll` and not to `kernel32.dll`.
On Windows XP that is the difference between starting and not.

Six exports have no `=`. They are winwrap's own functions and not stand-ins
for a Win32 one, so there is nothing to alias:

| Export | For |
|---|---|
| `DllGetVersion` | The usual shell convention for asking a DLL its version. |
| `GetRealNTVersion`, `GetRealServicePack`, `GetWinWrapVersion`, `IsRunningOnWine` | The public API in `src/public/winwrap.h`. |
| `winwrap_RegGetValueFallbackW`, `winwrap_TaskDialogIndirectFallback` | The unit test. Each shim hands over to the system's function wherever it exists, so the fallback is otherwise unreachable on any Windows it can be compared on. |

The table is sorted by exported name, which is why those six sit among the
aliases.

The `msvcrt.dll` functions winwrap also redirects (`src/msvcrt`) are
exported the same way, `strcpy_s = ww_strcpy_s`, but only from a MinGW build
of the DLL, since no other build compiles them. They are therefore not in
`winwrap.def`. The generator adds them to both `winwrap_gnu_*.def` files from
the `WINWRAP_REDIRECT_CRT` lines in `src/base/static_redirects.cc`.

## Adding a function

Add one line to `winwrap.def`, in its sorted place:

```
    NewFunction = ww_NewFunction
```

Then run `python3 tools/gen_forwarders.py`, which rewrites
the two `winwrap_gnu_*.def` files to match. A function of winwrap's own, without an
alias, also needs an entry in `OWN_EXPORTS` in that script, giving its
argument size; the script stops and says so if it is missing.

## Why there are three files

`winwrap.def` names every function without decoration, and for most builds
that is enough:

| Build | File | Why it works |
|---|---|---|
| `Makefile`, `winwrap.vcxproj` (`link.exe`) | `winwrap.def` | See below. |
| `src/BUILD.gn` (`lld-link`) | `winwrap.def` | See below. |
| `GNUmakefile`, x64 | `winwrap_gnu_x64.def` | `winwrap.def` and the `msvcrt.dll` functions. x64 has one calling convention and no decoration. |
| `GNUmakefile`, x86 | `winwrap_gnu_x86.def` | The same, and GNU ld needs the decoration written out. |

On 32-bit x86 a `__stdcall` function's real symbol is decorated:
`ww_GetTickCount64` is `_ww_GetTickCount64@0`, the number being the size of
its arguments in bytes. A call site refers to the import slot with the same
decoration, `__imp__GetTickCount64@0`. A `.def` line that says only
`GetTickCount64 = ww_GetTickCount64` leaves two things to the linker:

1. finding `_ww_GetTickCount64@0` from the undecorated `ww_GetTickCount64`;
2. giving the import library a symbol decorated the way call sites write it,
   while the DLL itself exports the plain name, as Windows' own DLLs do.

`link.exe` and `lld-link` do both. GNU ld does neither: it wants the
decorated name spelled out, and the import library it writes beside a DLL
names its symbols exactly as the exports are named. With `winwrap.def` it
would either fail to find the functions or produce an import library no call
site matches.

So for that one build the table is generated with the decoration in place:

```
EXPORTS
    GetTickCount64@0 = ww_GetTickCount64@0
```

and `GNUmakefile` uses it in two steps:

1. **Link the DLL with `--kill-at`.** The linker finds each function by its
   decorated name, and `--kill-at` strips the `@bytes` from the exported
   names, so `winwrap.dll` exports `GetTickCount64`.
2. **Build the import library with `dlltool -k`.** `dlltool` reads the same
   file and keeps the decoration on the symbols it defines, so the library
   has `__imp__GetTickCount64@0` for call sites, each pointing at the plain
   export name in the DLL.

The byte counts come from the `WINWRAP_REDIRECT(Name, bytes)` lines in
`src/base/static_redirects.cc`, and for the seven own exports from
`OWN_EXPORTS` in the generator. A `__cdecl` function carries no suffix, which
is why `GetRealNTVersion`, `GetRealServicePack`, `GetWinWrapVersion`
and `IsRunningOnWine` appear
bare in both files.

Both generated files are checked in, so the build needs no Python.
`python3 tools/gen_forwarders.py --check` fails if either no longer matches
`winwrap.def`, and the CI workflows run that.
