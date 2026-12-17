# Function list

Every Win32 function winwrap substitutes, and the oldest Windows that exports
it natively. winwrap is only needed below that version; on anything newer the
system's implementation is the better one, and the point of the table is to say
exactly where the line falls.

Since 0.3.0 the library acts on this column itself: each function asks for the
real one and only runs its own code if the answer is no, so the same binary is
correct from XP to 11 and no build flag selects between them. Two groups resolve
all-or-nothing rather than one function at a time, because their arguments mean
different things to each implementation: the SRWLOCK and CONDITION_VARIABLE
functions together, which therefore only defer from Windows 7 (Vista has no
`TryAcquireSRWLock*`, and no `RtlTryAcquireSRWLock*` under it either), and the
`Fls*` four.

## Implemented

| Function | DLL | Native since | Notes |
|---|---|---|---|
| `CreateSymbolicLinkW` | kernel32 | Vista | Always fails with `ERROR_NOT_SUPPORTED`; XP has no symbolic links to create |
| `FindFirstFileExW` | kernel32 | Windows 7 (two arguments) | The function is in every Windows; `FindExInfoBasic` and `FIND_FIRST_EX_LARGE_FETCH` are not, and XP and Vista reject them. Retried without them, which costs nothing but speed. MSVC's `std::filesystem` directory iteration, and so Node's `fs.rmSync`, needs this |
| `LoadLibraryExW` | kernel32 | Windows 8, or Vista and 7 with KB2533623 (the search flags); Vista (two flags) | The function is in every Windows; the `LOAD_LIBRARY_SEARCH_*` flags, `LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE` and `LOAD_LIBRARY_AS_IMAGE_RESOURCE` are not, and an older one fails the call over them or, on XP, silently ignores them. Only where kernel32 lacks them, the search is done by hand: the directories the flags name -- the DLL's own, the application's, the one given to `SetDllDirectory`, the system's -- are handed to the loader as its search path, for the DLL and its dependencies, never the current directory or `PATH`. See INCOMPLETE_FUNCS.md. The two file flags become a plain data file on XP and Server 2003 |
| `NeedCurrentDirectoryForExePathW` | kernel32 | Server 2003 | Implemented in full; the rule is `NoDefaultCurrentDirectoryInExePath` plus a backslash test |
| `GetFileInformationByHandleEx` | kernel32 | Vista | `NtQueryInformationFile`, plus `NtQueryDirectoryFile` for the enumeration classes and a synthesised `FileIdInfo` |
| `SetFileInformationByHandle` | kernel32 | Vista | `NtSetInformationFile`; the rename class translates its DOS path to an NT one |
| `GetFinalPathNameByHandleW` | kernel32 | Vista | `NtQueryObject` plus a device-to-drive map. `VOLUME_NAME_DOS` and `VOLUME_NAME_NT` only |
| `ReOpenFile` | kernel32 | Server 2003 | `NtCreateFile` relative to the original handle |
| `GetNamedPipeClientProcessId` | kernel32 | Vista | Asks npfs through the control code the real function uses; fails where the kernel has no answer |
| `GetNamedPipeServerProcessId` | kernel32 | Vista | Always fails on XP: npfs records neither party and no inference is safe |
| `GetCurrentProcessorNumber` | kernel32 | Server 2003 | From the CPUID initial APIC ID; a hint, as the real one is too |
| `GetThreadId` | kernel32 | Server 2003 | `NtQueryInformationThread`, which is what the real one calls; the handle needs `THREAD_QUERY_INFORMATION`, XP having no limited-query right |
| `GetLogicalProcessorInformation` | kernel32 | XP SP3 | Hands over to the system where it exists. Where it does not, builds the result from `GetSystemInfo`: the processor count is exact, every processor is reported as its own core with no SMT, and no caches are reported. The only entry here whose floor is a service pack rather than a Windows version -- it is what stops a binary loading on SP2 |
| `SetProcessDPIAware` | user32 | Vista | Reports success: XP has no DPI virtualisation to opt out of, so the state already holds |
| `RegGetValueW` | advapi32 | Vista | Built on `RegQueryValueExW`: type filter, guaranteed termination, environment expansion |
| `EventRegister` | advapi32 | Vista | Always `ERROR_NOT_SUPPORTED`, with the handle zeroed so that the rest of the family refuses it. Lets a TraceLogging provider link for XP; it simply never registers |
| `EventUnregister` | advapi32 | Vista | Always `ERROR_INVALID_HANDLE`: no handle was ever issued |
| `EventSetInformation` | advapi32 | 8 | Always `ERROR_NOT_SUPPORTED`; XP has no manifest-based provider to describe, and Vista and 7 have the rest of the family but not this |
| `EventWriteTransfer` | advapi32 | Vista | Always `ERROR_INVALID_HANDLE`; XP's ETW has no manifest-based provider model to write into |
| `GetErrorMode` | kernel32 | Vista | Read from the process information NT already keeps, with the low bit inverted |
| `RegisterApplicationRestart` | kernel32 | Vista | Always `E_NOTIMPL`; XP has no Restart Manager |
| `UnregisterApplicationRestart` | kernel32 | Vista | Always `E_NOTIMPL`, to agree with its other half |
| `GetApplicationRestartSettings` | kernel32 | Vista | Always `E_NOTIMPL`, as the two above; not the real function's "never registered" error |
| `ConvertThreadToFiberEx` | kernel32 | Vista | Defers to the real one where it exists; otherwise `ConvertThreadToFiber`, dropping `FIBER_FLAG_FLOAT_SWITCH` |
| `CreateFiberEx` | kernel32 | XP (flag: Vista) | Present on XP but refuses `FIBER_FLAG_FLOAT_SWITCH`; retried without it rather than failing |
| `IsThreadAFiber` | kernel32 | Vista | Tests the TEB field `GetCurrentFiber()` reads against the 0x1E00 non-fiber sentinel |
| `InitializeConditionVariable` | kernel32 | Vista | No state: the variable's address is the parking-lot key, so the word stays zero |
| `SleepConditionVariableCS` | kernel32 | Vista | Queues before releasing the lock, which is what makes the wake-up unlosable |
| `SleepConditionVariableSRW` | kernel32 | Vista | Honours `CONDITION_VARIABLE_LOCKMODE_SHARED`; re-acquires in the same mode |
| `WakeConditionVariable` | kernel32 | Vista | |
| `WakeAllConditionVariable` | kernel32 | Vista | |
| `CompareStringOrdinal` | kernel32 | Vista | Written out; binary comparison is not something `CompareStringW` can be asked for |
| `GetLocaleInfoEx` | kernel32 | Vista | Resolves the locale name to an LCID by enumeration, then `GetLocaleInfoW` |
| `LCMapStringEx` | kernel32 | Vista | The same name-to-LCID resolution, then `LCMapStringW`. Refuses a sort handle or a sort version, which XP has neither of |
| `CompareStringEx` | kernel32 | Vista | The same name-to-LCID resolution, then `CompareStringW`. MSVC's own standard library imports this, so any C++ consumer needs it |
| `LocaleNameToLCID` | kernel32 | Vista | The name-to-LCID half of this family, which is the `LcidForName` the three above already needed. Language and country only -- not the script- or sort-suffixed names, see INCOMPLETE_FUNCS.md |
| `LCIDToLocaleName` | kernel32 | Vista | The other half, rebuilt from `LOCALE_SISO639LANGNAME` plus `LOCALE_SISO3166CTRYNAME`, with the same limit. Accepts `LOCALE_ALLOW_NEUTRAL_NAMES`, which it satisfies by construction; on Vista, whose own function rejects the flag, the call is retried without it, and `LocaleNameToLCID` does the same |
| `ResolveLocaleName` | kernel32 | **7** | The two above composed, so it normalises a name the system has. It does not walk up a tag it does not have -- see INCOMPLETE_FUNCS.md |
| `GetDateFormatEx` | kernel32 | Vista | The same name-to-LCID resolution, then `GetDateFormatW`. Requires a null `lpCalendar`, which is all the real function accepts -- it is documented as reserved. `DATE_USE_ALT_CALENDAR` is what actually selects a calendar, and XP has it |
| `GetTimeFormatEx` | kernel32 | Vista | The same resolution, then `GetTimeFormatW`; every other parameter means the same to both |
| `GetNumberFormatEx` | kernel32 | Vista | The same resolution, then `GetNumberFormatW` |
| `GetCurrencyFormatEx` | kernel32 | Vista | The same resolution, then `GetCurrencyFormatW`. ICU reaches for this pair through winnmfmt.cpp |
| `CancelIoEx` | kernel32 | Vista | Best effort via `CancelIo`: same-thread only, and cannot target one request |
| `CancelSynchronousIo` | kernel32 | Vista | Always fails with `ERROR_NOT_FOUND`; cross-thread by definition, impossible on XP |
| `GetQueuedCompletionStatusEx` | kernel32 | Vista | `GetQueuedCompletionStatus` in a loop; `fAlertable` ignored, no alertable form exists |
| `SetFileCompletionNotificationModes` | kernel32 | Vista | `FILE_SKIP_SET_EVENT_ON_HANDLE` alone is accepted and does nothing; anything else fails with `ERROR_INVALID_FUNCTION`. No XP equivalent. See the libuv note below |
| `GetTickCount64` | kernel32 | Vista | Built on the 32-bit counter plus a wrap extension |
| `GetSystemTimePreciseAsFileTime` | kernel32 | 8 | `GetSystemTimeAsFileTime`: the same clock at tick resolution, there being no interpolated one before Windows 8. Live on 7 as well as Vista and XP |
| `QueryFullProcessImageNameW` | kernel32 | Vista | psapi's `GetProcessImageFileNameW`, with the device translated to its drive letter unless `PROCESS_NAME_NATIVE` asks for it as is. Needs `PROCESS_QUERY_INFORMATION` -- see INCOMPLETE_FUNCS.md |
| `InitializeCriticalSectionEx` | kernel32 | Vista | Forwards to `InitializeCriticalSectionAndSpinCount`, flag folded into the spin count |
| `CreateEventExW` | kernel32 | Vista | `CreateEventW` with the two flags translated, then the handle duplicated down to the requested access mask. An existing named object that refuses full access is opened with the requested mask instead |
| `CreateSemaphoreExW` | kernel32 | Vista | `CreateSemaphoreW`, same access-mask treatment. The reserved flags word must be zero |
| `CreateWaitableTimerExW` | kernel32 | Vista | `CreateWaitableTimerW`, same access-mask treatment. `CREATE_WAITABLE_TIMER_HIGH_RESOLUTION` is refused with `ERROR_INVALID_PARAMETER`, as on every Windows before 10 1803 -- see INCOMPLETE_FUNCS.md |
| `FlushProcessWriteBuffers` | kernel32 | Vista | Provokes the interprocessor interrupt by revoking write access to a page it has just written to. The MSVC Concurrency Runtime is the caller |
| `QueryThreadCycleTime` | kernel32 | Vista | `GetThreadTimes`, kernel plus user, scaled to cycles at the processor's nominal rate. Clock-tick resolution -- see INCOMPLETE_FUNCS.md |
| `GetDynamicTimeZoneInformation` | kernel32 | Vista | `GetTimeZoneInformation`, plus the zone's registry key name found by search and the automatic-DST setting read from where XP keeps it. ICU derives the default time zone from the key name |
| `Shell_NotifyIconW` | shell32 | Vista (the structure size) | In every shell32, but XP's refuses the `NOTIFYICONDATAW` size Vista introduced, which is what a current SDK compiles in. Cut down to the size XP knows, with Vista's flags dropped. Without it no tray icon appears at all |
| `Shell_NotifyIconGetRect` | shell32 | Windows 7 | The notification area's rectangle, not the icon's own -- see INCOMPLETE_FUNCS.md |
| `TaskDialogIndirect` | comctl32 (version 6) | Vista | A modal dialog built from user32's own controls: caption, icon, heading and body text, common and custom buttons, command links, radio buttons, the checkbox, the callback. Without it every Electron message box is a delay-load failure on XP. No progress bar, expander or hyperlinks -- see INCOMPLETE_FUNCS.md |
| `DrawThemeTextEx` | uxtheme | Vista | `DrawThemeText` when no option needs more; otherwise the theme's font and the caller's or the theme's colour, drawn with `DrawTextW`. Measuring too. The effect options are not drawn |
| `GetThemeTransitionDuration` | uxtheme | Vista | Fails as for a property the theme does not define, and sets the duration to zero; XP's themes have no transitions |
| `BeginBufferedAnimation` | uxtheme | Vista | Always null, with both DCs cleared, which is the caller's cue to draw directly; nothing animates on XP |
| `EndBufferedAnimation` | uxtheme | Vista | Always `E_HANDLE`; no buffer was ever issued |
| `BufferedPaintRenderAnimation` | uxtheme | Vista | Always `FALSE`: no animation is in progress |
| `BufferedPaintStopAllAnimations` | uxtheme | Vista | `S_OK`; nothing is animating |
| `DwmGetColorizationColor` | dwmapi | Vista | The colour of the active title bar, opaque: XP's nearest thing to an accent colour. XP has no `dwmapi.dll` at all |
| `DwmGetWindowAttribute` | dwmapi | Vista | Six attributes: not composited, the window rectangle for the frame bounds, not cloaked, and the caption, caption text and border colours from the system colours. The rest fail with `DWM_E_COMPOSITIONDISABLED` -- see INCOMPLETE_FUNCS.md |
| `DwmIsCompositionEnabled` | dwmapi | Vista | `S_OK` with `FALSE`: XP's desktop is never composited |
| `DwmSetWindowAttribute` | dwmapi | Vista | Always `DWM_E_COMPOSITIONDISABLED`; there is no compositor to instruct |
| `SHGetKnownFolderPath` | shell32 | Vista | The 44 folder IDs that have a CSIDL (46 on x64), through `SHGetFolderPathW`. Folders Vista introduced fail with `ERROR_FILE_NOT_FOUND`. Loads shell32 and ole32 -- see INCOMPLETE_FUNCS.md |
| `ConvertInterfaceIndexToLuid` | iphlpapi | Vista | `GetIfEntry` for the interface's type; the index stands in for the LUID's own number, XP having no LUIDs. Loads iphlpapi -- see INCOMPLETE_FUNCS.md |
| `ConvertInterfaceLuidToNameW` | iphlpapi | Vista | Formats `<type>_<number>` the way Windows does, `iftype<N>_<number>` for a type without a name. With the one above, this is libuv's `uv_if_indextoname()` |
| `SymGetSearchPathW` | dbghelp | Vista (dbghelp 6.3) | XP's dbghelp 5.1 has only the ANSI form; calls it and converts. Uses whichever `dbghelp.dll` is already in the process -- see INCOMPLETE_FUNCS.md |
| `SymSetSearchPathW` | dbghelp | Vista (dbghelp 6.3) | The same in the other direction. V8 treats a failure of either as a failure to initialise symbols, so these are what let a native stack trace be symbolised on XP |
| `InitOnceExecuteOnce` | kernel32 | Vista | Tagged-pointer state machine with ntdll's state numbering; the callback's context is stored and handed to later callers. Waiters sleep in the parking lot. libuv's `uv_once()` is built directly on this |
| `InitOnceBeginInitialize` | kernel32 | Vista | The same state word, so it mixes freely with the other two. Synchronous, `INIT_ONCE_ASYNC` and `INIT_ONCE_CHECK_ONLY` are all supported |
| `InitOnceComplete` | kernel32 | Vista | Stores the context and wakes the waiters; `INIT_ONCE_INIT_FAILED` hands the `INIT_ONCE` back for another attempt. The losing asynchronous completion fails, as on Windows |
| `CreateThreadpoolTimer` | kernel32 | Vista | Allocates winwrap's own `TP_TIMER`; the callback pool is `CreateTimerQueueTimer`'s. Handles do not cross modules -- see INCOMPLETE_FUNCS.md |
| `SetThreadpoolTimer` | kernel32 | Vista | `CreateTimerQueueTimer` or `ChangeTimerQueueTimer`. A null due time cancels, and does so synchronously so no queued callback slips through |
| `WaitForThreadpoolTimerCallbacks` | kernel32 | Vista | Waits on an idle event the trampoline maintains, since the legacy API has no wait of its own short of deleting the timer |
| `CloseThreadpoolTimer` | kernel32 | Vista | Waits for a running callback rather than racing it. Called from inside one, it hands the teardown to a work item, which is the only context able to wait for the dispatcher |
| `CreateThreadpoolWait` | kernel32 | Vista | Allocates winwrap's own `TP_WAIT`; same module caveat as the timer |
| `SetThreadpoolWait` | kernel32 | Vista | `RegisterWaitForSingleObject` with `WT_EXECUTEONLYONCE`, which is the Vista object's one-shot contract rather than a simplification |
| `WaitForThreadpoolWaitCallbacks` | kernel32 | Vista | The wait's counterpart to the timer's, on the same idle event |
| `CloseThreadpoolWait` | kernel32 | Vista | `UnregisterWaitEx`, waiting for the callback unless called from it, which takes the same work item as the timer |
| `FreeLibraryWhenCallbackReturns` | kernel32 | Vista | Records the module against the running callback, and the trampoline unloads it once that callback returns -- the deferral is what makes the function worth having. Per callback, so two concurrent ones do not overwrite each other |
| `InitializeSRWLock` | kernel32 | Vista | Real reader/writer lock; whole state is the one pointer, waiters park by address |
| `AcquireSRWLockExclusive` | kernel32 | Vista | |
| `ReleaseSRWLockExclusive` | kernel32 | Vista | |
| `AcquireSRWLockShared` | kernel32 | Vista | Genuinely concurrent with other readers; writers are preferred so they cannot starve |
| `ReleaseSRWLockShared` | kernel32 | Vista | |
| `TryAcquireSRWLockExclusive` | kernel32 | **Windows 7** | Vista has the rest of the family but not this |
| `TryAcquireSRWLockShared` | kernel32 | **Windows 7** | Likewise |
| `FlsAlloc` | kernel32 | Server 2003 / Vista | FLS on TLS, with thread-exit callbacks driven by a PE TLS callback |
| `FlsFree` | kernel32 | Server 2003 / Vista | Runs the callback for every thread holding a value, as Windows does per fiber |
| `FlsGetValue` | kernel32 | Server 2003 / Vista | |
| `FlsSetValue` | kernel32 | Server 2003 / Vista | |
| `GetCurrentProcessExplicitAppUserModelID` | shell32 | Windows 7 | Reports no ID set; Vista has no AppUserModelID concept to report |
| `SetCurrentProcessExplicitAppUserModelID` | shell32 | Windows 7 | Accepts and discards, but rejects a null ID like the real one |

### Not everything here succeeds

Most of the above is a full implementation and a caller cannot tell the
difference. Some of it cannot be, either because XP has nothing to build on or
because the honest answer is an error. Those are listed separately, with what
each one does instead and what it costs, in
[INCOMPLETE_FUNCS.md](INCOMPLETE_FUNCS.md); read it before relying on
`CancelIoEx`, `CancelSynchronousIo`, the `Fls*` family's scope, or
`GetQueuedCompletionStatusEx` with `fAlertable`.

## `msvcrt.dll`: MinGW builds only

These are not Win32 functions. They are the "secure" string functions of
`msvcrt.dll`, the C runtime that is part of Windows, which gained them in
Vista. Only a program built with MinGW-w64 against `msvcrt.dll` imports them:
MSVC's runtime is its own, and MinGW's UCRT flavour uses `ucrtbase.dll`. So
they are compiled only in that build, by `GNUmakefile`, and the MSVC and GN
builds leave `src/msvcrt` out.

They are redirected in the static form, and a `winwrap.dll` built by
`GNUmakefile` exports them, so a program using either form gets them. A
`winwrap.dll` from one of the other builds has none of them.

| Function | Native since | Notes |
|---|---|---|
| `strcpy_s`, `wcscpy_s` | Vista | The runtime's own algorithm |
| `strncpy_s`, `wcsncpy_s` | Vista | Likewise, `_TRUNCATE` and `STRUNCATE` included |
| `strcat_s`, `wcscat_s` | Vista | Likewise |
| `strncat_s`, `wcsncat_s` | Vista | Likewise |
| `swprintf_s`, `vswprintf_s` | Vista | `_vsnwprintf`, with the terminator and the error for a full buffer settled afterwards. `%n` is not refused |
| `_wsplitpath_s` | Vista | The runtime's own algorithm, in the form current Windows has: a `\\?\` prefix is kept as part of the directory. Vista's own `msvcrt.dll` steps over the prefix instead |
| `_splitpath_s` | Vista | The same algorithm for narrow strings, stepping over two-byte characters |
| `_makepath_s`, `_wmakepath_s` | Vista | The runtime's own algorithm |
| `strtok_s` | Vista | Likewise |
| `_strlwr_s`, `_strupr_s`, `_wcslwr_s`, `_wcsupr_s` | Vista | The size check, then the runtime's own `_strlwr` and relations, so the locale is honoured |
| `_itoa_s`, `_ltoa_s`, `_ultoa_s`, `_i64toa_s`, `_ui64toa_s` and their `w` forms (`_itow_s`, ...) | Vista | The runtime's own algorithm |
| `_snprintf_s`, `_vsnprintf_s`, `_snwprintf_s`, `_vsnwprintf_s` | Vista | `_vsnprintf` or `_vsnwprintf`, with the count, `_TRUNCATE` and the terminator settled afterwards. `%n` is not refused |
| `fopen_s`, `_wfopen_s` | Vista | `_fsopen`, with the sharing `_SH_SECURE` stands for: readers share with readers, a writer with nobody. Mode strings are XP's, so no `ccs=` |
| `mbstowcs_s`, `wcstombs_s` | Vista | `mbstowcs` or `wcstombs`, with the sizes, `_TRUNCATE` and the terminator settled afterwards |
| `printf_s`, `fprintf_s`, `vprintf_s`, `vfprintf_s` and their `w` forms (`wprintf_s`, ...) | Vista | The runtime's own `vfprintf` or `vfwprintf` after the checks for a stream and a format. `%n` is not refused |
| `vsnprintf_s` | Vista | `_vsnprintf_s` under its other name |
| `freopen_s`, `_wfreopen_s` | Vista | `freopen`. The file is reopened shared, not with the sharing of `fopen_s` |
| `_putenv_s`, `_wputenv_s` | Vista | `_putenv` with the name and value joined |
| `_wgetenv_s` | Vista | `_wgetenv` and a copy, with the size reported |
| `qsort_s` | Vista | A heap sort of winwrap's own, since the runtime's `qsort` cannot carry the context pointer |
| `bsearch_s` | Vista | The runtime's own loop |
| `sscanf_s`, `swscanf_s`, `_snscanf_s`, `_snwscanf_s` | Vista | The runtime's own `sscanf` or `swscanf`, one directive at a time, with the buffer size that `%s`, `%c` and `%[` take read and enforced by winwrap |
| `fscanf_s`, `fwscanf_s`, `scanf_s`, `wscanf_s` | Vista | The same over `fscanf` or `fwscanf` |

MinGW's own runtime already supplies a number of others on XP, among them
`memcpy_s`, `memmove_s`, `sprintf_s`, `vsprintf_s`, `wcstok_s`, `strerror_s`
and `getenv_s`, and those are left to it.

The formatting functions are in `src/msvcrt/printf.cc`, the scanning ones in
`src/msvcrt/scanf.cc` and the rest in `src/msvcrt/crt_secure.cc`.

None of them calls an invalid parameter handler, because XP's `msvcrt.dll`
has none. See [INCOMPLETE_FUNCS.md](INCOMPLETE_FUNCS.md).

The fallbacks can be reached by themselves, as `winwrap::crt_fallback::<name>`
in `src/msvcrt/msvcrt.h`. That is for the unit test, which runs them beside
the real functions on a Windows that has both and reports every case where
the two disagree.

## Not yet implemented

Nothing, for Windows XP. The 29 functions a Chromium-based binary statically
imports and XP SP3 does not export are all present above, measured against a
real XP SP3 x86 `kernel32.dll` with Electron Legacy's
`tools/check_win_imports.py`, which lives in that repo rather than this one.

Note the floor that was measured against: XP **SP3**. SP2 is a shorter
list but not an empty one -- `GetLogicalProcessorInformation` above is
the first of it, and the method for finding the rest is the same
`check_imports.py` run against an SP2 `kernel32.dll`.

That is a statement about one binary's needs, not about Win32. A different
consumer will import functions this list has never heard of, and adding one is
a file, a declaration, a redirect and a `.def` line. The groundwork that made
the hard ones tractable -- the parking lot behind SRWLOCK and condition
variables, the ntdll resolution behind the file and pipe queries -- is already
here to be reused.
