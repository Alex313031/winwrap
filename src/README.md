## Source Layout

| Path | Contents |
|------|----------|
| `./<dllname>/` | The replacements, in a directory named after the DLL each function belongs to: `kernel32`, `advapi32`, `shell32`, `user32`, `comctl32`, `uxtheme`, `dwmapi`, `iphlpapi`, `dbghelp`, `msvcrt`. Each has a header named after it, `<dllname>/<dllname>.h`, which declares every replacement in that directory. |
| `./winwrap_common.h` | All of those headers at once, for the redirect table, `winwrap.dll` and the unit tests. Not for consumers. |
| [`./base/`](base/) | What they share: `framework.h`, which sets the Windows version targeted and includes the system and standard headers; the run-time lookup of the real functions; the redirect table; the version number. |
| [`./base/dll/`](base/dll#readme) | What only the DLL form needs. See its [README](base/dll/README.md). |
| [`./asm/`](asm#readme) | The redirect table for MSVC, generated. See its [README](asm/README.md). |
| [`./public/`](public#readme) | `winwrap.h`, the header for the few extra functions a consumer program may call directly. |
