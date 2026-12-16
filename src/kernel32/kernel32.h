// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef WINWRAP_KERNEL32_KERNEL32_H_
#define WINWRAP_KERNEL32_KERNEL32_H_

#include "../base/framework.h"

// The functions winwrap stands in for from kernel32.dll, each named
// ww_<Win32Name> with the signature of the function it replaces.
extern "C" {

// --- Tick count ------------------------------------------------------------
// GetTickCount64: Vista+.
ULONGLONG WINAPI ww_GetTickCount64(void);
// GetSystemTimePreciseAsFileTime: Windows 8+, so absent from 7 too. Before 8
// there is no interpolated clock, and this is GetSystemTimeAsFileTime: the
// right time at tick resolution. See tick_count.cc.
VOID WINAPI ww_GetSystemTimePreciseAsFileTime(LPFILETIME lpSystemTimeAsFileTime);

// --- Slim reader/writer locks ----------------------------------------------
// The whole SRWLOCK family is Vista+, so XP needs all of it; Vista has
// everything except the two TryAcquire variants.
VOID WINAPI ww_InitializeSRWLock(PSRWLOCK SRWLock);
VOID WINAPI ww_AcquireSRWLockExclusive(PSRWLOCK SRWLock);
VOID WINAPI ww_ReleaseSRWLockExclusive(PSRWLOCK SRWLock);
VOID WINAPI ww_AcquireSRWLockShared(PSRWLOCK SRWLock);
VOID WINAPI ww_ReleaseSRWLockShared(PSRWLOCK SRWLock);
BOOLEAN WINAPI ww_TryAcquireSRWLockExclusive(PSRWLOCK SRWLock);
BOOLEAN WINAPI ww_TryAcquireSRWLockShared(PSRWLOCK SRWLock);

// --- File information by handle --------------------------------------------
// Vista+ (ReOpenFile is Server 2003+). The information class parameter is
// typed int rather than FILE_INFO_BY_HANDLE_CLASS because that enum is gated
// on NTDDI_LONGHORN and so does not exist here; the ABI is identical.
BOOL WINAPI ww_GetFileInformationByHandleEx(HANDLE hFile,
                                            int FileInformationClass,
                                            LPVOID lpFileInformation,
                                            DWORD dwBufferSize);
BOOL WINAPI ww_SetFileInformationByHandle(HANDLE hFile,
                                          int FileInformationClass,
                                          LPVOID lpFileInformation,
                                          DWORD dwBufferSize);
DWORD WINAPI ww_GetFinalPathNameByHandleW(HANDLE hFile,
                                          LPWSTR lpszFilePath,
                                          DWORD cchFilePath,
                                          DWORD dwFlags);
HANDLE WINAPI ww_ReOpenFile(HANDLE hOriginalFile,
                            DWORD dwDesiredAccess,
                            DWORD dwShareMode,
                            DWORD dwFlagsAndAttributes);

// --- Directories -----------------------------------------------------------
// CreateSymbolicLinkW is Vista+ and not emulable: XP has no symbolic links at
// all, so it always fails with ERROR_NOT_SUPPORTED. Note the BOOLEAN return,
// unlike its neighbours. NeedCurrentDirectoryForExePathW is Server 2003+ and
// is implemented in full; its rule lives entirely in user space.
BOOLEAN WINAPI ww_CreateSymbolicLinkW(LPCWSTR lpSymlinkFileName,
                                      LPCWSTR lpTargetFileName,
                                      DWORD dwFlags);
BOOL WINAPI ww_NeedCurrentDirectoryForExePathW(LPCWSTR ExeName);
// FindFirstFileExW exists everywhere; what XP and Vista lack is two arguments
// Windows 7 added, FindExInfoBasic and FIND_FIRST_EX_LARGE_FETCH. Retried
// without them when the system refuses. See directories.cc.
HANDLE WINAPI ww_FindFirstFileExW(LPCWSTR lpFileName,
                                  FINDEX_INFO_LEVELS fInfoLevelId,
                                  LPVOID lpFindFileData,
                                  FINDEX_SEARCH_OPS fSearchOp,
                                  LPVOID lpSearchFilter,
                                  DWORD dwAdditionalFlags);

// --- Named pipes -----------------------------------------------------------
// Vista+. Answer only where the kernel can be made to say; see pipes.cc for
// why no inference is attempted.
BOOL WINAPI ww_GetNamedPipeClientProcessId(HANDLE Pipe, PULONG ClientProcessId);
BOOL WINAPI ww_GetNamedPipeServerProcessId(HANDLE Pipe, PULONG ServerProcessId);

// --- Threads ---------------------------------------------------------------
// Server 2003+. Derived from the CPUID initial APIC ID; see threads.cc.
DWORD WINAPI ww_GetCurrentProcessorNumber(void);
// QueryThreadCycleTime: Vista+. GetThreadTimes scaled to cycles at the
// processor's nominal rate, so it has the clock tick's resolution rather than
// the counter's. See threads.cc.
BOOL WINAPI ww_QueryThreadCycleTime(HANDLE ThreadHandle, PULONG64 CycleTime);
// GetThreadId: Server 2003+, so missing from 32-bit XP only. The same
// NtQueryInformationThread the real one is built on.
DWORD WINAPI ww_GetThreadId(HANDLE Thread);

// --- Process-wide state ----------------------------------------------------
// GetErrorMode: Vista+. Reads what the kernel already tracks. See process.cc.
UINT WINAPI ww_GetErrorMode(void);
// FlushProcessWriteBuffers: Vista+. The interprocessor interrupt is provoked
// by revoking write access to a page; see process.cc.
VOID WINAPI ww_FlushProcessWriteBuffers(void);
// QueryFullProcessImageNameW: Vista+. psapi's GetProcessImageFileNameW, with
// the device translated to a drive letter unless PROCESS_NAME_NATIVE asks
// otherwise. The handle needs PROCESS_QUERY_INFORMATION. See process.cc.
BOOL WINAPI ww_QueryFullProcessImageNameW(HANDLE hProcess,
                                          DWORD dwFlags,
                                          LPWSTR lpExeName,
                                          PDWORD lpdwSize);

// --- Time zones ------------------------------------------------------------
// GetDynamicTimeZoneInformation: Vista+. GetTimeZoneInformation, with the
// registry key name searched for since XP does not record it. See
// timezone.cc.
DWORD WINAPI ww_GetDynamicTimeZoneInformation(PDYNAMIC_TIME_ZONE_INFORMATION pTimeZoneInformation);

// --- Application restart ----------------------------------------------------
// RegisterApplicationRestart is Vista+ and always fails: XP has no Restart
// Manager to register with.
HRESULT WINAPI ww_RegisterApplicationRestart(PCWSTR pwzCommandline, DWORD dwFlags);
HRESULT WINAPI ww_UnregisterApplicationRestart(void);
// GetApplicationRestartSettings: Vista+, and the same answer as those two.
HRESULT WINAPI ww_GetApplicationRestartSettings(HANDLE hProcess,
                                                PWSTR pwzCommandline,
                                                PDWORD pcchSize,
                                                PDWORD pdwFlags);

// --- Fibers ----------------------------------------------------------------
// Vista+. XP has fibers, just not these two on top of them.
LPVOID WINAPI ww_ConvertThreadToFiberEx(LPVOID lpParameter, DWORD dwFlags);
LPVOID WINAPI ww_CreateFiberEx(SIZE_T dwStackCommitSize,
                               SIZE_T dwStackReserveSize,
                               DWORD dwFlags,
                               LPFIBER_START_ROUTINE lpStartAddress,
                               LPVOID lpParameter);
BOOL WINAPI ww_IsThreadAFiber(void);

// --- Condition variables ---------------------------------------------------
// Vista+. CONDITION_VARIABLE and the lockmode flag are not version-gated --
// only the functions are -- so only these declarations are needed.
VOID WINAPI ww_InitializeConditionVariable(PCONDITION_VARIABLE ConditionVariable);
BOOL WINAPI ww_SleepConditionVariableCS(PCONDITION_VARIABLE ConditionVariable,
                                        PCRITICAL_SECTION CriticalSection,
                                        DWORD dwMilliseconds);
BOOL WINAPI ww_SleepConditionVariableSRW(PCONDITION_VARIABLE ConditionVariable,
                                         PSRWLOCK SRWLock,
                                         DWORD dwMilliseconds,
                                         ULONG Flags);
VOID WINAPI ww_WakeConditionVariable(PCONDITION_VARIABLE ConditionVariable);
VOID WINAPI ww_WakeAllConditionVariable(PCONDITION_VARIABLE ConditionVariable);

// --- One-time initialisation -----------------------------------------------
// All Vista+, and all three or none: they share the INIT_ONCE's state word,
// so winwrap's only ever meet each other. See init_once.cc.
// InitOnceExecuteOnce: libuv's uv_once() is built directly on this.
BOOL WINAPI ww_InitOnceExecuteOnce(PINIT_ONCE InitOnce,
                                   PINIT_ONCE_FN InitFn,
                                   PVOID Parameter,
                                   LPVOID* Context);
// InitOnceBeginInitialize / InitOnceComplete: the two-call form, synchronous
// or INIT_ONCE_ASYNC.
BOOL WINAPI ww_InitOnceBeginInitialize(LPINIT_ONCE lpInitOnce,
                                       DWORD dwFlags,
                                       PBOOL fPending,
                                       LPVOID* lpContext);
BOOL WINAPI ww_InitOnceComplete(LPINIT_ONCE lpInitOnce, DWORD dwFlags, LPVOID lpContext);

// --- Thread pool timers and waits ------------------------------------------
// All Vista+, and built on XP's timer queues rather than wrapped. TP_TIMER,
// TP_WAIT, TP_CALLBACK_INSTANCE and both callback types are plain typedefs in
// winnt.h with no version gate, so only the functions needed declaring.
//
// A handle from these is winwrap's own structure and not an OS object, so it
// must be closed by the copy of winwrap that made it, and the
// PTP_CALLBACK_INSTANCE a callback receives is not a real one. See
// thread_pool.cc, which is also where the Concurrency Runtime's part in all
// this is written down.
PTP_TIMER WINAPI ww_CreateThreadpoolTimer(PTP_TIMER_CALLBACK pfnti,
                                          PVOID pv,
                                          PTP_CALLBACK_ENVIRON pcbe);
VOID WINAPI ww_SetThreadpoolTimer(PTP_TIMER pti,
                                  PFILETIME pftDueTime,
                                  DWORD msPeriod,
                                  DWORD msWindowLength);
VOID WINAPI ww_WaitForThreadpoolTimerCallbacks(PTP_TIMER pti, BOOL fCancelPendingCallbacks);
VOID WINAPI ww_CloseThreadpoolTimer(PTP_TIMER pti);
PTP_WAIT WINAPI ww_CreateThreadpoolWait(PTP_WAIT_CALLBACK pfnwa,
                                        PVOID pv,
                                        PTP_CALLBACK_ENVIRON pcbe);
VOID WINAPI ww_SetThreadpoolWait(PTP_WAIT pwa, HANDLE h, PFILETIME pftTimeout);
VOID WINAPI ww_WaitForThreadpoolWaitCallbacks(PTP_WAIT pwa, BOOL fCancelPendingCallbacks);
VOID WINAPI ww_CloseThreadpoolWait(PTP_WAIT pwa);
VOID WINAPI ww_FreeLibraryWhenCallbackReturns(PTP_CALLBACK_INSTANCE pci, HMODULE mod);

// --- System information ----------------------------------------------------
// GetLogicalProcessorInformation: XP SP3 and Server 2003 SP1. Its absence is
// what stops an otherwise-fine binary loading on XP SP2, and the CRT imports
// it whether or not anything ever calls it. See cpu.cc for what the fallback
// can and cannot know.
BOOL WINAPI ww_GetLogicalProcessorInformation(PSYSTEM_LOGICAL_PROCESSOR_INFORMATION Buffer,
                                              PDWORD ReturnedLength);

// --- Locale and string -----------------------------------------------------
// All Vista+ except where noted.
//
// LOCALE_ALLOW_NEUTRAL_NAMES is gated on WINVER >= _WIN32_WINNT_WIN7 in
// winnls.h, and winwrap compiles at WINVER=0x0501 everywhere except the GN
// build -- the Makefile, winwrap.gyp and the clang-cl syntax check all lower
// it -- so it has to be spelled out or three of the four builds fail to
// compile. Needed at all because ICU passes it to LCIDToLocaleName on every
// call; see locale.cc.
//
// LOCALE_NAME_MAX_LENGTH needs no such treatment and never did: it lives in
// winnt.h with no version gate at all, so it is always visible. The one other
// constant this family needs is LOCALE_NAME_SYSTEM_DEFAULT, which *is* gated
// (WINVER >= 0x0600) and is spelled out where it is used, in locale.cc.
#if !defined(LOCALE_ALLOW_NEUTRAL_NAMES)
 #define LOCALE_ALLOW_NEUTRAL_NAMES 0x08000000
#endif

int WINAPI ww_CompareStringOrdinal(LPCWCH lpString1,
                                   int cchCount1,
                                   LPCWCH lpString2,
                                   int cchCount2,
                                   BOOL bIgnoreCase);
int WINAPI ww_GetLocaleInfoEx(LPCWSTR lpLocaleName, LCTYPE LCType, LPWSTR lpLCData, int cchData);
int WINAPI ww_LCMapStringEx(LPCWSTR lpLocaleName,
                            DWORD dwMapFlags,
                            LPCWSTR lpSrcStr,
                            int cchSrc,
                            LPWSTR lpDestStr,
                            int cchDest,
                            LPNLSVERSIONINFO lpVersionInformation,
                            LPVOID lpReserved,
                            LPARAM sortHandle);
int WINAPI ww_CompareStringEx(LPCWSTR lpLocaleName,
                              DWORD dwCmpFlags,
                              LPCWCH lpString1,
                              int cchCount1,
                              LPCWCH lpString2,
                              int cchCount2,
                              LPNLSVERSIONINFO lpVersionInformation,
                              LPVOID lpReserved,
                              LPARAM lParam);

// The two halves of the LCID/name mapping, and the resolver built on both.
// LCIDToLocaleName and LocaleNameToLCID are Vista; ResolveLocaleName is
// Windows 7, and is the odd one out of this file in that respect.
LCID WINAPI ww_LocaleNameToLCID(LPCWSTR lpName, DWORD dwFlags);
int WINAPI ww_LCIDToLocaleName(LCID Locale, LPWSTR lpName, int cchName, DWORD dwFlags);
int WINAPI ww_ResolveLocaleName(LPCWSTR lpNameToResolve, LPWSTR lpLocaleName, int cchLocaleName);

// The four formatters, all Vista and all the older call addressed by locale
// name. NUMBERFMTW, CURRENCYFMTW and SYSTEMTIME are all available at XP's
// level, so only the functions needed shimming.
int WINAPI ww_GetDateFormatEx(LPCWSTR lpLocaleName,
                              DWORD dwFlags,
                              const SYSTEMTIME* lpDate,
                              LPCWSTR lpFormat,
                              LPWSTR lpDateStr,
                              int cchDate,
                              LPCWSTR lpCalendar);
int WINAPI ww_GetTimeFormatEx(LPCWSTR lpLocaleName,
                              DWORD dwFlags,
                              const SYSTEMTIME* lpTime,
                              LPCWSTR lpFormat,
                              LPWSTR lpTimeStr,
                              int cchTime);
int WINAPI ww_GetNumberFormatEx(LPCWSTR lpLocaleName,
                                DWORD dwFlags,
                                LPCWSTR lpValue,
                                const NUMBERFMTW* lpFormat,
                                LPWSTR lpNumberStr,
                                int cchNumber);
int WINAPI ww_GetCurrencyFormatEx(LPCWSTR lpLocaleName,
                                  DWORD dwFlags,
                                  LPCWSTR lpValue,
                                  const CURRENCYFMTW* lpFormat,
                                  LPWSTR lpCurrencyStr,
                                  int cchCurrency);

// --- I/O completion ports --------------------------------------------------
// Both Vista+. OVERLAPPED_ENTRY needs no declaration here: minwinbase.h
// defines it next to OVERLAPPED with no version gate at all, so it is present
// even at NTDDI_WINXPSP3. Only the skip flags are gated.
#if !defined(FILE_SKIP_COMPLETION_PORT_ON_SUCCESS)
 #define FILE_SKIP_COMPLETION_PORT_ON_SUCCESS 0x1
 #define FILE_SKIP_SET_EVENT_ON_HANDLE        0x2
#endif

BOOL WINAPI ww_GetQueuedCompletionStatusEx(HANDLE CompletionPort,
                                           LPOVERLAPPED_ENTRY lpCompletionPortEntries,
                                           ULONG ulCount,
                                           PULONG ulNumEntriesRemoved,
                                           DWORD dwMilliseconds,
                                           BOOL fAlertable);
BOOL WINAPI ww_SetFileCompletionNotificationModes(HANDLE FileHandle, UCHAR Flags);

// --- I/O cancellation ------------------------------------------------------
// Both Vista+, and both exist to cancel I/O issued by another thread, which XP
// cannot do at all. CancelIoEx is best effort through CancelIo;
// CancelSynchronousIo always fails. See cancel_io.cc.
BOOL WINAPI ww_CancelIoEx(HANDLE hFile, LPOVERLAPPED lpOverlapped);
BOOL WINAPI ww_CancelSynchronousIo(HANDLE hThread);

// --- Events, semaphores and waitable timers ---------------------------------
// The Ex forms: Vista+. Flags are translated onto the XP functions, and the
// handle is then duplicated down to the access mask. See sync_objects.cc.
// The SDK may hide the flag names below 0x0600.
#if !defined(CREATE_EVENT_MANUAL_RESET)
 #define CREATE_EVENT_MANUAL_RESET 0x00000001
#endif
#if !defined(CREATE_EVENT_INITIAL_SET)
 #define CREATE_EVENT_INITIAL_SET 0x00000002
#endif
#if !defined(CREATE_WAITABLE_TIMER_MANUAL_RESET)
 #define CREATE_WAITABLE_TIMER_MANUAL_RESET 0x00000001
#endif

HANDLE WINAPI ww_CreateEventExW(LPSECURITY_ATTRIBUTES lpEventAttributes,
                                LPCWSTR lpName,
                                DWORD dwFlags,
                                DWORD dwDesiredAccess);
HANDLE WINAPI ww_CreateSemaphoreExW(LPSECURITY_ATTRIBUTES lpSemaphoreAttributes,
                                    LONG lInitialCount,
                                    LONG lMaximumCount,
                                    LPCWSTR lpName,
                                    DWORD dwFlags,
                                    DWORD dwDesiredAccess);
// CREATE_WAITABLE_TIMER_HIGH_RESOLUTION is refused, as before Windows 10 1803.
HANDLE WINAPI ww_CreateWaitableTimerExW(LPSECURITY_ATTRIBUTES lpTimerAttributes,
                                        LPCWSTR lpTimerName,
                                        DWORD dwFlags,
                                        DWORD dwDesiredAccess);

// --- Critical sections -----------------------------------------------------
// InitializeCriticalSectionEx: Vista+. The SDK hides the flag below 0x0600.
#if !defined(CRITICAL_SECTION_NO_DEBUG_INFO)
 #define CRITICAL_SECTION_NO_DEBUG_INFO 0x01000000
#endif

BOOL WINAPI ww_InitializeCriticalSectionEx(LPCRITICAL_SECTION lpCriticalSection,
                                           DWORD dwSpinCount,
                                           DWORD Flags);

// --- Fiber-local storage ---------------------------------------------------
// kernel32, Server 2003 and Vista. The SDK hides the type and the sentinel
// below _WIN32_WINNT 0x0600, which winwrap compiles under, so declare them.
#if !defined(FLS_OUT_OF_INDEXES)
 #define FLS_OUT_OF_INDEXES ((DWORD)0xFFFFFFFF)
typedef VOID(WINAPI* PFLS_CALLBACK_FUNCTION)(PVOID lpFlsData);
#endif

DWORD WINAPI ww_FlsAlloc(PFLS_CALLBACK_FUNCTION lpCallback);
PVOID WINAPI ww_FlsGetValue(DWORD dwFlsIndex);
BOOL WINAPI ww_FlsSetValue(DWORD dwFlsIndex, PVOID lpFlsData);
BOOL WINAPI ww_FlsFree(DWORD dwFlsIndex);

// --- Loading libraries -----------------------------------------------------
// In every Windows. Redirected for the flags an older one refuses: the
// LOAD_LIBRARY_SEARCH_ family, which is Windows 8's and reached Vista and 7
// in an update, and Vista's two ways of loading a file for its resources.
// Asked of the system as given, and again in an older form only if it
// refuses. See loader.cc.
HMODULE WINAPI ww_LoadLibraryExW(LPCWSTR lpLibFileName, HANDLE hFile, DWORD dwFlags);

} // extern "C"

#endif // WINWRAP_KERNEL32_KERNEL32_H_
