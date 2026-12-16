#ifndef WINWRAP_TEST_WINWRAP_UNITTEST_UTILS_H_
#define WINWRAP_TEST_WINWRAP_UNITTEST_UTILS_H_

#include "winwrap_unittest.h"

#ifdef WINWRAP_DLL
 // DLLVERSIONINFO, DLLVERSIONINFO2, MAKEDLLVERULL and DLLVER_PLATFORM_NT, for
 // the DllGetVersion coverage. framework.h pulls this in under the same
 // condition, but named here because this file is what uses those four, and a
 // test should not depend on a private header's conditional includes.
 //
 // No shlwapi.lib needed: all four are a struct, a struct, a macro and a macro,
 // and DllGetVersion itself is reached through GetProcAddress. So neither
 // TESTLIBS in the Makefile nor the link settings in test/BUILD.gn change.
 #include <shlwapi.h>
#endif // WINWRAP_DLL

// What %#x used to do. Two reasons it is a function returning a string rather
// than std::hex inline: a manipulator stays in effect, so one hex value would
// silently turn every later number on the stream into hex, and the cast keeps
// a negative HRESULT from being sign-extended -- 0x80070057 streamed as a
// long long would otherwise read 0xffffffff80070057.
template <typename T>
inline std::wstring Hex(T value) {
  static_assert(std::is_integral_v<T>, "Hex() formats integers");
  std::wostringstream stream;
  stream << L"0x" << std::hex << static_cast<std::make_unsigned_t<T>>(value);
  return stream.str();
}

// A string with everything outside printable ASCII spelled as \uXXXX, for
// anything that gets streamed to the console.
//
// std::wcout converts through the console's code page, which cannot represent
// most of what the locale tests deal in. A GitHub Actions log reported the
// uppercased form of "stra\u00dfe" as "STRA?x.E" -- unreadable, and worse,
// indistinguishable from a real defect, since the one thing a reader needs to
// know is which character came back. Escaping is also the only form that
// survives being pasted somewhere else.
inline std::wstring Printable(const wchar_t* text) {
  std::wostringstream stream;
  for (const wchar_t* p = text; p && *p; ++p) {
    if (*p >= 0x20 && *p < 0x7F) {
      stream << *p;
    } else {
      stream << L"\\u" << std::hex << std::setfill(L'0') << std::setw(4)
             << static_cast<unsigned int>(*p) << std::dec << std::setfill(L' ');
    }
  }
  return stream.str();
}

namespace {

// The message is a stream expression, not a format string:
//   CHECK(ok, L"expected " << expected << L", got " << actual);
//
// Parenthesise anything compound in it. The expression is spliced into a
// chain of <<, which binds tighter than comparison, ternary and logical
// operators, so `a == b` would bind as `(stream << a) == b`.
#define CHECK(cond, message)                                                        \
  do {                                                                              \
    if (!(cond)) {                                                                  \
      ++g_failures;                                                                 \
      std::wcout << L"    FAIL line " << __LINE__ << L": " << message << std::endl; \
    }                                                                               \
  } while (0)
} // namespace

// --- Constants ---------------------------------------------------------------

// How many threads the threaded tests run, and the most RunThreads takes.
inline constexpr DWORD kThreads = 16;

// The LCID for en-US, spelled out. LocaleNameToLCID is itself Vista+, so
// asking for it would make this test depend on the thing it is testing
// around.
inline const LCID kEnUs = MAKELCID(MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), SORT_DEFAULT);

// --- Output ------------------------------------------------------------------

// Points std::wcout at the console as UTF-16, or at whatever else stdout is
// as UTF-8, without the C runtime in between. Why is beside the class that
// does it, in winwrap_unittest_utils.cc. Called once, first thing in wmain.
void InstallTestOutput();

// Makes a crash report itself and end the program, in place of the system's
// error dialog. An access violation or the like prints one line with the
// exception, the module and the offset in it, under the name of the test that
// was running, and the process exits with the exception code.
//
// Without it a crash on XP, run from a batch file, leaves a dialog up and the
// console waiting on it, and says nothing about where it happened.
void InstallCrashReport();

// Whether this process created the console it is printing to, rather than
// inheriting one that will outlive it.
//
// Double-clicked from Explorer, a console program gets a console of its own
// and that console closes when the process exits, so the results flash past
// unreadably. Run from a prompt, or by nmake, or by CI, the console belongs
// to the shell and holding it would block whatever ran us.
bool OwnsItsConsole();

// --- Threads and time --------------------------------------------------------

// Runs `body` on `count` threads, at most kThreads, each handed its index,
// and waits for all of them. A thread that cannot be created is a failure.
void RunThreads(LPTHREAD_START_ROUTINE body, DWORD count);

// Whether a waitable handle is signalled, or becomes so within the timeout.
bool Signalled(HANDLE handle, DWORD timeout_ms = 0);

// The processor time this thread has used, kernel and user, in 100 ns units.
ULONGLONG ThreadProcessorTime();

// Burns roughly `milliseconds` of this thread's processor time, by the
// thread's own accounting rather than the wall clock, so the amount is the
// same however busy the machine is.
void BurnProcessorTime(DWORD milliseconds);

// A FILETIME as one number.
ULONGLONG AsTicks(const FILETIME& time);

// --- Modules and files -------------------------------------------------------

// Whether `module` exports `name` itself, which decides whether a call went
// to the system or to winwrap's own code. Several checks are
// only meaningful for one of those, so they have to know which happened.
//
// GetModuleHandleW rather than LoadLibraryW: every module asked about here
// is already loaded, and this way the probe cannot change what is in the
// process.
bool SystemHas(const wchar_t* module, const char* name);

// An export of msvcrt.dll, or nullptr. For the functions the real runtime
// has under the same names as the ones being tested, which no declaration
// here could tell apart from winwrap's.
template <typename Fn>
Fn MsvcrtExport(const char* name) {
  const HMODULE msvcrt = ::GetModuleHandleW(L"msvcrt.dll");
  return msvcrt ? reinterpret_cast<Fn>(reinterpret_cast<void*>(::GetProcAddress(msvcrt, name)))
                : nullptr;
}

// Makes a temp file holding `bytes` bytes. Returns the handle and writes out
// the path. `flags` is for the one caller that needs FILE_FLAG_OVERLAPPED,
// which must then ask for no content: WriteFile on an overlapped handle with
// a null OVERLAPPED is not a valid call.
HANDLE MakeTempFile(wchar_t* path_out, DWORD bytes, DWORD flags = FILE_ATTRIBUTE_NORMAL);

// Whether two paths name the same file, which is not the same question as
// whether they are the same string. A program run from a mapped network
// drive is Z:\dir\x.exe to GetModuleFileNameW and \\server\share\dir\x.exe
// to the system's own QueryFullProcessImageNameW, on every Windows that has
// one: the kernel names the file by where it is rather than by the letter
// it was reached through. Both are right.
//
// By file identity where the file system has one -- volume serial number
// and file index -- and by size, timestamp and leaf name where it does not,
// which is the case for some network redirectors.
bool SameFile(const wchar_t* left, const wchar_t* right);

// The first line of a file, without its line ending.
std::string FirstLineOf(const wchar_t* path);

// Whether two buffers hold the same string. Not memcmp: what lies after the
// terminator is not specified.
template <typename Char>
bool SameString(const Char* a, const Char* b, size_t size) {
  for (size_t i = 0; i < size; ++i) {
    if (a[i] != b[i]) {
      return false;
    }
    if (a[i] == 0) {
      return true;
    }
  }
  return true;
}

#endif // WINWRAP_TEST_WINWRAP_UNITTEST_UTILS_H_
