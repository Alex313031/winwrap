# winwrap <img src="assets/logo.png" height="40"/>

A Win32 support library for legacy Windows. It lets a program built with a
current compiler and SDK start and run on Windows XP and Vista, by supplying
the Win32 functions those systems do not have.

This is similar to [Supermium's](https://www.supermium.net/)
[`progwrp.dll`](https://github.com/win32ss/supermium/blob/bf7e71c95f9a5a9a3ae5206ef8274633255de50b/.github/README.md#this-supermium-component-receives-enhancements-and-improvements-from-time-to-time-primarily-for-operating-systems-prior-to-windows-vista).
It began as a component of
[Electron Legacy](https://github.com/Alex313031/electron-legacy#synopsis) and
has since become a general library for building and porting programs to old
Windows.

## About

A program that imports a function the running Windows lacks does not start at
all: the loader stops with "entry point not found" before any of the
program's code runs. winwrap takes over those imports when the program is
linked. Each replacement calls the real function wherever Windows has it and
does the work itself only where it does not, so **one binary runs on
everything from XP to 11**, using the system's own code on the newer ones.

- **No source changes in your program.** The redirection happens at link
  time. Nothing includes a winwrap header, and code you did not write (the C
  runtime, static libraries) is covered too.
- **About 100 Win32 functions**, most from `kernel32`, the rest from
  `advapi32`, `shell32`, `user32`, `comctl32`, `uxtheme`, `dwmapi`,
  `iphlpapi` and `dbghelp`. Among them are the SRW lock and condition
  variable family, one-time initialization, the Vista thread pool timers and
  waits, fiber-local storage, the file and locale functions, and
  `TaskDialogIndirect`.
- **The `_s` functions of `msvcrt.dll`** that XP's copy lacks, for MinGW
  programs.
- **Static library or DLL**, 32-bit and 64-bit.
- **MSVC, clang-cl and MinGW**, with five build systems supported: NMAKE,
  Visual Studio, GNU make, GN and GYP.
- **Minimum systems:** Windows XP SP3 for 32-bit, and Windows XP x64 Edition
  or Server 2003 x64 for 64-bit.

## How it Works

A call to a Win32 function does not jump to the function. It loads a pointer
from a slot named `__imp_<name>` and calls through it; normally the system
import library defines that slot and the loader fills it in. winwrap defines
the slot itself, pointing at its own replacement, and is linked ahead of the
system libraries. The linker is satisfied, the import disappears from the
program, and every call site in the binary goes through winwrap.

The replacement then looks the real function up once, when first called:

```
your code  ->  ww_GetTickCount64  ->  kernel32's GetTickCount64    (Vista and later)
                                  ->  winwrap's own implementation (XP)
```

[BUILDING.md](docs/BUILDING.md#about-function-overriding) has the full
account.

## Using Winwrap

To link winwrap into your own program, see [USAGE.md](docs/USAGE.md). To
build the library itself, see [BUILDING.md](docs/BUILDING.md).

## Documentation

| Document | What it covers |
|---|---|
| [USAGE.md](docs/USAGE.md) | Linking winwrap into your own program, checking the result, porting a new program, the extra functions winwrap offers |
| [BUILDING.md](docs/BUILDING.md) | Building the library with each build system, and how the redirection works |
| [FUNCTION_LIST.md](docs/FUNCTION_LIST.md) | Every function winwrap supplies, and the first Windows that has it natively |
| [INCOMPLETE_FUNCS.md](docs/INCOMPLETE_FUNCS.md) | The functions that cannot do everything the real one does, and what they do instead |
| [CONSUMERS.md](docs/CONSUMERS.md) | Programs ported with winwrap |

## Layout

| Path | Contents |
|---|---|
| `src/<dll>/` | The replacements, in a directory named after the DLL each function belongs to: `kernel32`, `advapi32`, `shell32`, `user32`, `comctl32`, `uxtheme`, `dwmapi`, `iphlpapi`, `dbghelp`, `msvcrt`. |
| `src/base/` | What they share: the run-time lookup of the real functions, the redirect table, the internal header. |
| `src/base/dll/` | What only the DLL form needs. See its [README](src/base/dll/README.md). |
| `src/asm/` | The redirect table for MSVC, generated. See its [README](src/asm/README.md). |
| `src/public/` | `winwrap.h`, the header for the few extra functions a program may call directly. |
| `test/` | The unit tests, which compare a function with the system's own where the system has it. |
| `tools/` | `check_imports.py`, and `gen_forwarders.py`, which generates the `.asm` and `.def` files. See the notes at the top of each `.py` file. |

## Projects Using Winwrap

Some projects of mine that use winwrap to restore legacy support:

[Electron Legacy](https://github.com/Alex313031/electron-legacy#readme),
[Node Legacy](https://github.com/Alex313031/node-legacy#readme),
[Notepad++ Legacy](https://github.com/Alex313031/notepad-plus-plus-legacy#readme)
and [Sawbuck-ng](https://github.com/Alex313031/sawbuck-ng#readme).
[CONSUMERS.md](docs/CONSUMERS.md) tells what each one takes from winwrap.

## Credits

[YY-Thunks](https://github.com/Chuyu-Team/YY-Thunks) (MIT) covers much of the
same ground and has had far longer to find the edge cases. It was consulted
while writing several of these functions, and is cited in the source comments
where it mattered: both where it had already been caught out by something,
and where winwrap deliberately went a different way.

No YY-Thunks code is used here, so this is an acknowledgement of a useful
reference rather than a license obligation.

## License

Licensed under the [BSD 3-Clause License](LICENSE).
