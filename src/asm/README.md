# Winwrap Assembly

Four generated MASM files. They are the redirect table for builds that use
Microsoft's compiler, which cannot compile the C++ form of it.

| File | Is the MASM form of | Assembled by |
|---|---|---|
| `forwarders_x86.asm` | `src/base/static_redirects.cc` | `ml`, 32-bit builds |
| `forwarders_x64.asm` | `src/base/static_redirects.cc` | `ml64`, 64-bit builds |
| `plain_names_x86.asm` | `src/base/plain_names.cc` | `ml`, 32-bit builds |
| `plain_names_x64.asm` | `src/base/plain_names.cc` | `ml64`, 64-bit builds |

**Do not edit them.** They are written by `tools/gen_forwarders.py` from the
table in `src/base/static_redirects.cc`. To add or change a redirect, change
the `WINWRAP_REDIRECT` line there and run the generator; see
[Regenerating](#regenerating).

## Which builds use them

A build takes the `.asm` files or the two `.cc` files, never both. Both forms
define the same symbols, so linking both is a duplicate symbol error.

| Build | Uses |
|---|---|
| `Makefile` (NMAKE, `cl`) | the `.asm` files |
| `src/winwrap.vcxproj` (Visual Studio) | the `.asm` files |
| `winwrap.gyp` (node-gyp, `cl`) | the `.asm` files |
| `GNUmakefile` (MinGW, GCC) | `static_redirects.cc` and `plain_names.cc` |
| `src/BUILD.gn` (GN, clang-cl) | `static_redirects.cc` and `plain_names.cc` |

The reason is one language feature. The `.cc` files give a C++ object an
exact symbol name with an asm label, `__asm__("__imp__GetTickCount64@0")`.
GCC and Clang have asm labels; MSVC does not. Assembly can name a symbol
anything, so the MSVC builds get the same table in MASM.

## What the forwarders do

A program calls a Win32 function through its import slot: a pointer named
`__imp__GetTickCount64@0` on x86, `__imp_GetTickCount64` on x64. The compiler
emits `call [slot]`, and normally the system import library defines the slot
and the loader fills it in from `kernel32.dll`. On Windows XP there is no
`GetTickCount64` to fill it with, and the program does not start.

`forwarders_<arch>.asm` defines the slot itself, already holding the address
of winwrap's replacement:

```asm
EXTERN _ww_GetTickCount64@0 : PROC

PUBLIC __imp__GetTickCount64@0
__imp__GetTickCount64@0 dd _ww_GetTickCount64@0
```

The linker finds the slot in winwrap, is satisfied, and never asks the system
import library for it. The program has no import of `GetTickCount64` left, so
it loads on XP, and every call lands in `ww_GetTickCount64`, which calls the
real function where Windows has it and does the work itself where it does not.

There is one such pair of lines per redirected function. The two
architectures differ in the ways the calling conventions do:

| | x86 | x64 |
|---|---|---|
| Slot name | `__imp__Name@bytes` | `__imp_Name` |
| Shim name | `_ww_Name@bytes` | `ww_Name` |
| Slot size | 4 bytes, `dd` | 8 bytes, `dq` |

`bytes` is the size of the `__stdcall` arguments, and it comes from the
`WINWRAP_REDIRECT(Name, bytes)` line. On x86 a wrong number cannot go
unnoticed here: `EXTERN _ww_Name@wrong` matches no function and the link
fails with `LNK2019`. The `.cc` form has no such check, which is why a change
to a count should be followed by a build of the MSVC side.

### The anchor

Each forwarders file ends with one more symbol:

```asm
PUBLIC _winwrap_static_redirects
_winwrap_static_redirects dd 0
```

A linker only takes an object out of a static library when something refers
to a symbol in it, and it looks for import slots in the order the libraries
are given. Nothing guarantees it meets winwrap's slots first. The consumer
therefore names the anchor on its link line, which forces this object in
before any library is searched:

- x86: `/INCLUDE:_winwrap_static_redirects`
- x64: `/INCLUDE:winwrap_static_redirects`

`static_redirects.cc` defines the same symbol, so the consumer's link line is
the same whichever form the library was built from.

## What the plain names do

Some code refers to a function by its own name and not through the slot: a
declaration without `__declspec(dllimport)`, the address of a function in a
C constant initializer, or a caller that declares the function itself.
`src/base/static_redirects.cc` has the full account and the cases that led to
it.

`plain_names_<arch>.asm` gives each redirected function a body under its own
name, which is a single jump to the shim:

```asm
PUBLIC _GetTickCount64@0
_GetTickCount64@0 PROC
    jmp _ww_GetTickCount64@0
_GetTickCount64@0 ENDP
```

A jump and not a call, so the arguments and the return address are left
exactly as the caller set them up, and one line works for every signature.

This is a separate object from the forwarders on purpose. The forwarders are
forced into every link by the anchor. The plain names are an ordinary library
member, taken only when something references one of them, so a consumer that
defines one of these functions for itself and references none never meets
winwrap's.

## The architecture guard

Each file's body is wrapped in `IFDEF WINWRAP_X86` or `IFDEF WINWRAP_X64`,
and the build passes the matching define to the assembler.

The guard exists because a Visual Studio or GYP project holds all its
configurations at once and cannot list a different source per architecture.
All four files are in the source list of every build, and the two that do not
apply assemble to an empty object. Leaving the guard out would not merely be
untidy: `ml64` rejects `.model` outright, and `ml` would accept the x64 file
and define slots under names nothing references.

If neither define is set, the files stop with an `.err` message. Without that
check all four would assemble empty, winwrap would build cleanly, and it would
redirect nothing.

Two more things an MSVC build has to get right, both set up already in
`Makefile`, `winwrap_common.props` and `winwrap.gyp`:

- **`/safeseh` on x86.** `link.exe` defaults to `/SAFESEH:YES` there, and a
  MASM object without the metadata fails with `LNK2026`.
- **The define reaches the assembler.** It is an assembler option, separate
  from the compiler's preprocessor definitions.

## Regenerating

```
python3 tools/gen_forwarders.py           # rewrite the generated files
python3 tools/gen_forwarders.py --check   # write nothing; fail if any is stale
```

The generator writes these four files and the two `src/base/dll/winwrap_gnu_*.def`.
All six are checked in, so no build needs Python. `--check` is what the CI
workflows and `make check-forwarders` run, so a redirect added to
`static_redirects.cc` without regenerating fails there.

The functions of `msvcrt.dll` in `static_redirects.cc`
(`WINWRAP_REDIRECT_CRT`) are not in these files. They are for MinGW builds
only, which compile the `.cc` form.
