// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Stress tests for winwrap.
//
// These exercise the Win32 names, not the winwrap_ ones, so what is under test
// is the whole mechanism: whether a call site reaches winwrap's implementation
// at all, and then whether that implementation is right. Build with
// use_winwrap = false and this instead tests the operating system, which is a
// useful thing to be able to do -- the same binary should pass either way, and
// a failure that only appears with use_winwrap = true is winwrap's.
//
// No test framework on purpose: winwrap has no dependencies and its tests
// should not acquire any.
//
// The locks are checked by assertion rather than by outcome. A correct result
// from a broken lock is the normal case -- races are rare -- so each critical
// section verifies that nobody else is inside it while it runs, which turns an
// intermittent wrong answer into a reliable complaint.

#include "winwrap_unittest.h"

// The two functions plain_names_test.c calls through a table of addresses.
#include "plain_names_test.h"

#ifdef WINWRAP_DLL
 // DLLVERSIONINFO, DLLVERSIONINFO2, MAKEDLLVERULL and DLLVER_PLATFORM_NT, for
 // the DllGetVersion coverage below. framework.h pulls this in under the same
 // condition, but named here because this file is what uses those four, and a
 // test should not depend on a private header's conditional includes.
 //
 // No shlwapi.lib needed: all four are a struct, a struct, a macro and a macro,
 // and DllGetVersion itself is reached through GetProcAddress. So neither
 // TESTLIBS in the Makefile nor the link settings in test/BUILD.gn change.
 #include <shlwapi.h>
#endif // WINWRAP_DLL

// The XP code path of ww_RegGetValueW, which TestRegGetValue compares against
// the real advapi32 function. Declared here rather than at the point of use
// because a linkage specification may only appear at namespace scope -- inside
// a function body it is ill-formed, and both gcc and clang reject it outright
// rather than warning.
//
// Not in winwrap_base.h: that header declares the ww_* stand-ins, and this is not
// one. See src/advapi32/registry.cc for why it exists as a separate entry point.
extern "C" LSTATUS APIENTRY winwrap_RegGetValueFallbackW(HKEY hkey,
                                                         LPCWSTR lpSubKey,
                                                         LPCWSTR lpValue,
                                                         DWORD dwFlags,
                                                         LPDWORD pdwType,
                                                         PVOID pvData,
                                                         LPDWORD pcbData);

// winwrap's own task dialog, which TestTaskDialog drives directly: the Win32
// name reaches it only where comctl32 has none of its own. See
// src/comctl32/task_dialog.cc.
extern "C" HRESULT WINAPI winwrap_TaskDialogIndirectFallback(const TASKDIALOGCONFIG* pTaskConfig,
                                                             int* pnButton,
                                                             int* pnRadioButton,
                                                             BOOL* pfVerificationFlagChecked);

// The two iphlpapi functions TestNetworkInterfaces calls, declared here rather
// than by including iphlpapi.h: that header wants Winsock 2 ahead of it, and
// <windows.h> has already brought in Winsock 1. Declared without dllimport,
// which is the harder of the two cases for winwrap to satisfy -- the call
// references the function itself rather than its import slot. See interfaces.cc.
extern "C" DWORD WINAPI ConvertInterfaceIndexToLuid(ULONG InterfaceIndex, NET_LUID* InterfaceLuid);
extern "C" DWORD WINAPI ConvertInterfaceLuidToNameW(const NET_LUID* InterfaceLuid,
                                                    PWSTR InterfaceName,
                                                    SIZE_T Length);

namespace {

  constexpr DWORD kThreads      = 16;
  constexpr int kLockIterations = 20000;

  void RunThreads(LPTHREAD_START_ROUTINE body, DWORD count) {
    HANDLE threads[kThreads] = {};
    for (DWORD i = 0; i < count; ++i) {
      threads[i] = ::CreateThread(nullptr, 0, body,
                                  reinterpret_cast<LPVOID>(static_cast<ULONG_PTR>(i)), 0, nullptr);
      if (!threads[i]) {
        ++g_failures;
        std::wcout << L"    FAIL could not create thread " << i << std::endl;
        count = i;
        break;
      }
    }
    if (count) {
      ::WaitForMultipleObjects(count, threads, TRUE, INFINITE);
    }
    for (DWORD i = 0; i < count; ++i) {
      ::CloseHandle(threads[i]);
    }
  }

  // --- SRWLOCK, exclusive ----------------------------------------------------

  SRWLOCK g_exclusive_lock;
  volatile LONG g_inside = 0;
  // Deliberately not atomic. Its final value is only correct if the lock really
  // excluded everyone, which is the point.
  unsigned long long g_plain_counter = 0;

  DWORD WINAPI ExclusiveBody(LPVOID) {
    for (int i = 0; i < kLockIterations; ++i) {
      ::AcquireSRWLockExclusive(&g_exclusive_lock);
      LONG inside = ::InterlockedIncrement(&g_inside);
      CHECK(inside == 1, inside << L" threads inside an exclusive lock");
      ++g_plain_counter;
      ::InterlockedDecrement(&g_inside);
      ::ReleaseSRWLockExclusive(&g_exclusive_lock);
    }
    return 0;
  }

  void TestExclusive() {
    std::wcout << L"  SRWLOCK exclusive" << std::endl;
    ::InitializeSRWLock(&g_exclusive_lock);
    g_plain_counter = 0;
    RunThreads(ExclusiveBody, kThreads);

    unsigned long long expected = static_cast<unsigned long long>(kThreads) * kLockIterations;
    CHECK(g_plain_counter == expected,
          L"counter is " << g_plain_counter << L", expected " << expected);
  }

  // --- SRWLOCK, shared vs exclusive ------------------------------------------

  SRWLOCK g_shared_lock;
  volatile LONG g_readers     = 0;
  volatile LONG g_writers     = 0;
  volatile LONG g_max_readers = 0;
  // Writers keep these equal; a reader that sees them differ caught a writer
  // mid-update, which a shared lock must make impossible.
  volatile LONG g_left  = 0;
  volatile LONG g_right = 0;

  DWORD WINAPI SharedBody(LPVOID) {
    for (int i = 0; i < kLockIterations; ++i) {
      if ((i & 7) == 0) {
        ::AcquireSRWLockExclusive(&g_shared_lock);
        CHECK(::InterlockedIncrement(&g_writers) == 1, L"two writers at once");
        CHECK(g_readers == 0, g_readers << L" readers inside an exclusive lock");
        LONG value = g_left + 1;
        g_left     = value;
        ::Sleep(0); // Widen the window a torn read could fall into.
        g_right = value;
        ::InterlockedDecrement(&g_writers);
        ::ReleaseSRWLockExclusive(&g_shared_lock);
      } else {
        ::AcquireSRWLockShared(&g_shared_lock);
        LONG now = ::InterlockedIncrement(&g_readers);
        if (now > g_max_readers) {
          g_max_readers = now; // Racy, but only ever used as a lower bound.
        }
        CHECK(g_writers == 0, L"a writer is inside while " << now << L" readers are");
        CHECK(g_left == g_right, L"reader saw a torn update: " << g_left << L" vs " << g_right);
        ::InterlockedDecrement(&g_readers);
        ::ReleaseSRWLockShared(&g_shared_lock);
      }
    }
    return 0;
  }

  void TestShared() {
    std::wcout << L"  SRWLOCK shared" << std::endl;
    ::InitializeSRWLock(&g_shared_lock);
    g_max_readers = 0;
    RunThreads(SharedBody, kThreads);

    // The old CRITICAL_SECTION implementation serialised readers, so this is
    // the assertion that distinguishes a real reader/writer lock from a mutex
    // wearing its name.
    CHECK(g_max_readers > 1, L"readers never overlapped (max "
                                 << g_max_readers << L"); shared is behaving like exclusive");
    std::wcout << L"    peak concurrent readers: " << g_max_readers << std::endl;
  }

  void TestTryAcquire() {
    std::wcout << L"  SRWLOCK try variants" << std::endl;
    SRWLOCK lock;
    ::InitializeSRWLock(&lock);

    CHECK(::TryAcquireSRWLockExclusive(&lock), L"try-exclusive failed when free");
    ::ReleaseSRWLockExclusive(&lock);

    ::AcquireSRWLockShared(&lock);
    CHECK(!::TryAcquireSRWLockExclusive(&lock), L"try-exclusive succeeded while held shared");
    CHECK(::TryAcquireSRWLockShared(&lock), L"try-shared failed while held shared");
    ::ReleaseSRWLockShared(&lock);
    ::ReleaseSRWLockShared(&lock);

    ::AcquireSRWLockExclusive(&lock);
    CHECK(!::TryAcquireSRWLockShared(&lock), L"try-shared succeeded while held exclusive");
    ::ReleaseSRWLockExclusive(&lock);
  }

  // --- Condition variables ---------------------------------------------------

  constexpr int kQueueCapacity    = 8;
  constexpr int kItemsPerProducer = 4000;
  constexpr DWORD kProducers      = 4;
  constexpr DWORD kConsumers      = 4;

  CRITICAL_SECTION g_queue_lock;
  CONDITION_VARIABLE g_not_empty;
  CONDITION_VARIABLE g_not_full;
  int g_queue[kQueueCapacity];
  int g_queue_count        = 0;
  int g_queue_head         = 0;
  int g_queue_tail         = 0;
  int g_produced           = 0;
  long long g_consumed_sum = 0;
  int g_consumed_count     = 0;
  bool g_producers_done    = false;

  DWORD WINAPI ProducerBody(LPVOID) {
    for (int i = 0; i < kItemsPerProducer; ++i) {
      ::EnterCriticalSection(&g_queue_lock);
      while (g_queue_count == kQueueCapacity) {
        ::SleepConditionVariableCS(&g_not_full, &g_queue_lock, INFINITE);
      }
      g_queue[g_queue_tail] = 1;
      g_queue_tail          = (g_queue_tail + 1) % kQueueCapacity;
      ++g_queue_count;
      ++g_produced;
      ::LeaveCriticalSection(&g_queue_lock);
      ::WakeConditionVariable(&g_not_empty);
    }
    return 0;
  }

  DWORD WINAPI ConsumerBody(LPVOID) {
    for (;;) {
      ::EnterCriticalSection(&g_queue_lock);
      while (g_queue_count == 0 && !g_producers_done) {
        ::SleepConditionVariableCS(&g_not_empty, &g_queue_lock, INFINITE);
      }
      if (g_queue_count == 0 && g_producers_done) {
        ::LeaveCriticalSection(&g_queue_lock);
        return 0;
      }
      int value    = g_queue[g_queue_head];
      g_queue_head = (g_queue_head + 1) % kQueueCapacity;
      --g_queue_count;
      g_consumed_sum += value;
      ++g_consumed_count;
      ::LeaveCriticalSection(&g_queue_lock);
      ::WakeConditionVariable(&g_not_full);
    }
  }

  void TestConditionVariableQueue() {
    std::wcout << L"  CONDITION_VARIABLE producer/consumer" << std::endl;
    ::InitializeCriticalSection(&g_queue_lock);
    ::InitializeConditionVariable(&g_not_empty);
    ::InitializeConditionVariable(&g_not_full);

    HANDLE threads[kProducers + kConsumers] = {};
    DWORD n                                 = 0;
    for (DWORD i = 0; i < kConsumers; ++i) {
      threads[n++] = ::CreateThread(nullptr, 0, ConsumerBody, nullptr, 0, nullptr);
    }
    for (DWORD i = 0; i < kProducers; ++i) {
      threads[n++] = ::CreateThread(nullptr, 0, ProducerBody, nullptr, 0, nullptr);
    }

    // Let the producers finish, then release any consumer still waiting. A
    // consumer asleep here with nobody to wake it is precisely the lost-wake-up
    // this implementation has to prevent.
    ::WaitForMultipleObjects(kProducers, threads + kConsumers, TRUE, INFINITE);
    ::EnterCriticalSection(&g_queue_lock);
    g_producers_done = true;
    ::LeaveCriticalSection(&g_queue_lock);
    ::WakeAllConditionVariable(&g_not_empty);

    DWORD wait = ::WaitForMultipleObjects(kConsumers, threads, TRUE, 30000);
    CHECK(wait != WAIT_TIMEOUT, L"consumers never woke up -- lost wake-up");

    for (DWORD i = 0; i < n; ++i) {
      ::CloseHandle(threads[i]);
    }

    int expected = static_cast<int>(kProducers) * kItemsPerProducer;
    CHECK(g_produced == expected, L"produced " << g_produced << L", expected " << expected);
    CHECK(g_consumed_count == expected,
          L"consumed " << g_consumed_count << L", expected " << expected);
    ::DeleteCriticalSection(&g_queue_lock);
  }

  CONDITION_VARIABLE g_timeout_cv;
  CRITICAL_SECTION g_timeout_cs;

  DWORD WINAPI TryEnterBody(LPVOID held) {
    BOOL got = ::TryEnterCriticalSection(&g_timeout_cs);
    if (got) {
      ::LeaveCriticalSection(&g_timeout_cs);
    }
    *static_cast<BOOL*>(held) = !got;
    return 0;
  }

  void TestConditionVariableTimeout() {
    std::wcout << L"  CONDITION_VARIABLE timed wait" << std::endl;
    ::InitializeCriticalSection(&g_timeout_cs);
    ::InitializeConditionVariable(&g_timeout_cv);

    ::EnterCriticalSection(&g_timeout_cs);
    DWORD start   = ::GetTickCount();
    BOOL result   = ::SleepConditionVariableCS(&g_timeout_cv, &g_timeout_cs, 200);
    DWORD elapsed = ::GetTickCount() - start;
    DWORD error   = ::GetLastError();

    CHECK(!result, L"a timed wait with no wake-up returned success");
    CHECK(error == ERROR_TIMEOUT, L"last error is " << error << L", expected ERROR_TIMEOUT");
    // Timer granularity on these systems is ~15ms, so allow slack below.
    CHECK(elapsed >= 150, L"returned after " << elapsed << L"ms, asked for 200ms");

    // The caller must hold the lock again on return, including after a timeout.
    BOOL still_held = FALSE;
    HANDLE prober   = ::CreateThread(nullptr, 0, TryEnterBody, &still_held, 0, nullptr);
    ::WaitForSingleObject(prober, INFINITE);
    ::CloseHandle(prober);
    CHECK(still_held, L"lock was not re-acquired after a timed wait");

    ::LeaveCriticalSection(&g_timeout_cs);
    ::DeleteCriticalSection(&g_timeout_cs);
  }

  CONDITION_VARIABLE g_broadcast_cv;
  SRWLOCK g_broadcast_lock;
  bool g_broadcast_go             = false;
  volatile LONG g_broadcast_woken = 0;

  DWORD WINAPI BroadcastBody(LPVOID) {
    ::AcquireSRWLockExclusive(&g_broadcast_lock);
    while (!g_broadcast_go) {
      ::SleepConditionVariableSRW(&g_broadcast_cv, &g_broadcast_lock, INFINITE, 0);
    }
    ::ReleaseSRWLockExclusive(&g_broadcast_lock);
    ::InterlockedIncrement(&g_broadcast_woken);
    return 0;
  }

  void TestConditionVariableBroadcast() {
    std::wcout << L"  CONDITION_VARIABLE broadcast over SRWLOCK" << std::endl;
    ::InitializeSRWLock(&g_broadcast_lock);
    ::InitializeConditionVariable(&g_broadcast_cv);
    g_broadcast_go    = false;
    g_broadcast_woken = 0;

    HANDLE threads[kThreads] = {};
    for (DWORD i = 0; i < kThreads; ++i) {
      threads[i] = ::CreateThread(nullptr, 0, BroadcastBody, nullptr, 0, nullptr);
    }
    ::Sleep(100); // Give them time to actually be waiting.

    ::AcquireSRWLockExclusive(&g_broadcast_lock);
    g_broadcast_go = true;
    ::ReleaseSRWLockExclusive(&g_broadcast_lock);
    // Every waiter must be released by one call, not just the first.
    ::WakeAllConditionVariable(&g_broadcast_cv);

    DWORD wait = ::WaitForMultipleObjects(kThreads, threads, TRUE, 30000);
    CHECK(wait != WAIT_TIMEOUT, L"only " << g_broadcast_woken << L" of " << kThreads
                                         << L" waiters woke from a broadcast");
    for (DWORD i = 0; i < kThreads; ++i) {
      ::CloseHandle(threads[i]);
    }
  }

  // --- Fiber-local storage ---------------------------------------------------

  DWORD g_fls_index             = FLS_OUT_OF_INDEXES;
  volatile LONG g_fls_callbacks = 0;

  void WINAPI FlsCallback(PVOID) {
    ::InterlockedIncrement(&g_fls_callbacks);
  }

  DWORD WINAPI FlsBody(LPVOID id) {
    CHECK(::FlsGetValue(g_fls_index) == nullptr, L"a fresh thread already had an FLS value");
    PVOID mine =
        reinterpret_cast<PVOID>(static_cast<ULONG_PTR>(reinterpret_cast<ULONG_PTR>(id) + 1));
    CHECK(::FlsSetValue(g_fls_index, mine), L"FlsSetValue failed");
    ::Sleep(5); // Let every other thread store its own value first.
    CHECK(::FlsGetValue(g_fls_index) == mine, L"another thread's FLS value leaked in");
    return 0;
  }

  void TestFls() {
    std::wcout << L"  Fiber-local storage" << std::endl;
    g_fls_callbacks = 0;
    g_fls_index     = ::FlsAlloc(FlsCallback);
    CHECK(g_fls_index != FLS_OUT_OF_INDEXES, L"FlsAlloc failed");
    if (g_fls_index == FLS_OUT_OF_INDEXES) {
      return;
    }

    RunThreads(FlsBody, kThreads);

    // The callback fires from a TLS callback at thread exit, which is the part
    // of this that XP does not do by itself.
    CHECK(g_fls_callbacks == static_cast<LONG>(kThreads),
          g_fls_callbacks << L" thread-exit callbacks, expected " << kThreads);

    CHECK(::FlsFree(g_fls_index), L"FlsFree failed");
    CHECK(!::FlsFree(g_fls_index), L"freeing an index twice succeeded");
  }

  // --- Odds and ends ---------------------------------------------------------

  INIT_ONCE g_once          = INIT_ONCE_STATIC_INIT;
  volatile LONG g_once_runs = 0;

  BOOL CALLBACK OnceBody(PINIT_ONCE, PVOID, PVOID*) {
    ::InterlockedIncrement(&g_once_runs);
    ::Sleep(10);
    return TRUE;
  }

  DWORD WINAPI OnceCaller(LPVOID) {
    CHECK(::InitOnceExecuteOnce(&g_once, OnceBody, nullptr, nullptr),
          L"InitOnceExecuteOnce failed");
    return 0;
  }

  // The context values handed through the INIT_ONCE. Their addresses are what
  // matters: a context has to leave the low two bits clear, and an int's
  // address does.
  int g_once_payload_a = 0;
  int g_once_payload_b = 0;

  BOOL CALLBACK OnceBodyWithContext(PINIT_ONCE, PVOID parameter, PVOID* context) {
    *context = parameter;
    return TRUE;
  }

  BOOL CALLBACK OnceBodyFailing(PINIT_ONCE, PVOID, PVOID*) {
    ::InterlockedIncrement(&g_once_runs);
    ::SetLastError(ERROR_NOT_READY);
    return FALSE;
  }

  INIT_ONCE g_begin_once          = INIT_ONCE_STATIC_INIT;
  volatile LONG g_begin_winners   = 0;
  volatile LONG g_begin_followers = 0;

  // Every thread asks; exactly one is told to do the work, and the rest wait
  // for it and are handed its context.
  DWORD WINAPI BeginCaller(LPVOID) {
    BOOL pending  = FALSE;
    PVOID context = nullptr;
    if (!::InitOnceBeginInitialize(&g_begin_once, 0, &pending, &context)) {
      ++g_failures;
      std::wcout << L"    FAIL InitOnceBeginInitialize failed in a thread with " << ::GetLastError()
                 << std::endl;
      return 0;
    }
    if (pending) {
      ::InterlockedIncrement(&g_begin_winners);
      ::Sleep(20); // Long enough for the others to arrive and have to wait.
      CHECK(::InitOnceComplete(&g_begin_once, 0, &g_once_payload_a),
            L"the winning thread could not complete");
    } else {
      CHECK(context == &g_once_payload_a, L"a waiting thread was handed the wrong context");
      ::InterlockedIncrement(&g_begin_followers);
    }
    return 0;
  }

  void TestInitOnce() {
    std::wcout << L"  InitOnceBeginInitialize, InitOnceComplete" << std::endl;

    // Error codes are only pinned down where winwrap is the one answering;
    // against the system the test settles for "it failed".
    const bool winwrap_answers =
        !::GetProcAddress(::GetModuleHandleW(L"kernel32.dll"), "InitOnceBeginInitialize");

    // --- InitOnceExecuteOnce carries a context ---
    {
      INIT_ONCE once = INIT_ONCE_STATIC_INIT;
      PVOID context  = nullptr;
      CHECK(::InitOnceExecuteOnce(&once, OnceBodyWithContext, &g_once_payload_a, &context),
            L"InitOnceExecuteOnce with a context failed");
      CHECK(context == &g_once_payload_a, L"the first caller did not get its context back");

      // The callback must not run again, and the stored context -- not the
      // new parameter -- is what comes back.
      context = nullptr;
      CHECK(::InitOnceExecuteOnce(&once, OnceBodyWithContext, &g_once_payload_b, &context),
            L"the second InitOnceExecuteOnce failed");
      CHECK(context == &g_once_payload_a, L"a later caller was not handed the stored context");
    }

    // --- A failing callback leaves the INIT_ONCE free for another attempt ---
    {
      INIT_ONCE once = INIT_ONCE_STATIC_INIT;
      g_once_runs    = 0;
      CHECK(!::InitOnceExecuteOnce(&once, OnceBodyFailing, nullptr, nullptr),
            L"a failing callback was reported as success");
      CHECK(!::InitOnceExecuteOnce(&once, OnceBodyFailing, nullptr, nullptr),
            L"the retry of a failing callback was reported as success");
      CHECK(g_once_runs == 2, L"the failing callback ran " << g_once_runs << L" times, not 2");

      PVOID context = nullptr;
      CHECK(::InitOnceExecuteOnce(&once, OnceBodyWithContext, &g_once_payload_b, &context) &&
                context == &g_once_payload_b,
            L"an INIT_ONCE that had only seen failures could not then succeed");
    }

    // --- Synchronous, one thread: every transition in turn ---
    {
      INIT_ONCE once = INIT_ONCE_STATIC_INIT;
      BOOL pending   = FALSE;
      PVOID context  = nullptr;

      ::SetLastError(0);
      CHECK(!::InitOnceBeginInitialize(&once, INIT_ONCE_CHECK_ONLY, &pending, &context),
            L"INIT_ONCE_CHECK_ONLY succeeded on a fresh INIT_ONCE");
      if (winwrap_answers) {
        CHECK(::GetLastError() == ERROR_GEN_FAILURE,
              L"INIT_ONCE_CHECK_ONLY on a fresh INIT_ONCE set " << ::GetLastError());
      }
      CHECK(!::InitOnceBeginInitialize(&once, INIT_ONCE_CHECK_ONLY | INIT_ONCE_ASYNC, &pending,
                                       &context),
            L"INIT_ONCE_CHECK_ONLY | INIT_ONCE_ASYNC was accepted");
      CHECK(!::InitOnceComplete(&once, 0, nullptr),
            L"InitOnceComplete succeeded with nothing begun");

      CHECK(::InitOnceBeginInitialize(&once, 0, &pending, &context) && pending,
            L"the first InitOnceBeginInitialize did not report pending");
      CHECK(!::InitOnceBeginInitialize(&once, INIT_ONCE_CHECK_ONLY, &pending, &context),
            L"INIT_ONCE_CHECK_ONLY succeeded while initialisation was running");
      CHECK(!::InitOnceBeginInitialize(&once, INIT_ONCE_ASYNC, &pending, &context),
            L"an asynchronous begin joined a synchronous initialisation");

      // Failing hands the INIT_ONCE back, so the next begin is pending again.
      CHECK(!::InitOnceComplete(&once, INIT_ONCE_INIT_FAILED, &g_once_payload_a),
            L"INIT_ONCE_INIT_FAILED accepted a context");
      CHECK(::InitOnceComplete(&once, INIT_ONCE_INIT_FAILED, nullptr),
            L"InitOnceComplete(INIT_ONCE_INIT_FAILED) failed");
      pending = FALSE;
      CHECK(::InitOnceBeginInitialize(&once, 0, &pending, &context) && pending,
            L"a failed initialisation did not leave the INIT_ONCE to be retried");

      // A context has to keep clear of the state bits.
      PVOID misaligned =
          reinterpret_cast<PVOID>(reinterpret_cast<ULONG_PTR>(&g_once_payload_a) | 1);
      ::SetLastError(0);
      CHECK(!::InitOnceComplete(&once, 0, misaligned),
            L"InitOnceComplete accepted a context with a reserved bit set");
      if (winwrap_answers) {
        CHECK(::GetLastError() == ERROR_INVALID_PARAMETER,
              L"a misaligned context set " << ::GetLastError());
      }
      // Mismatched modes on InitOnceComplete are refused by winwrap, but that is
      // only asserted there: implementations differ on it, and where one lets
      // it through this would complete the INIT_ONCE out from under the test.
      if (winwrap_answers) {
        CHECK(!::InitOnceComplete(&once, INIT_ONCE_ASYNC, &g_once_payload_a),
              L"an asynchronous complete ended a synchronous initialisation");
      }

      CHECK(::InitOnceComplete(&once, 0, &g_once_payload_a), L"InitOnceComplete failed");
      CHECK(!::InitOnceComplete(&once, 0, &g_once_payload_b),
            L"InitOnceComplete succeeded a second time");

      pending = TRUE;
      context = nullptr;
      CHECK(::InitOnceBeginInitialize(&once, 0, &pending, &context) && !pending,
            L"a completed INIT_ONCE still reported pending");
      CHECK(context == &g_once_payload_a, L"a completed INIT_ONCE returned the wrong context");

      pending = TRUE;
      context = nullptr;
      CHECK(::InitOnceBeginInitialize(&once, INIT_ONCE_CHECK_ONLY, &pending, &context) && !pending,
            L"INIT_ONCE_CHECK_ONLY failed on a completed INIT_ONCE");
      CHECK(context == &g_once_payload_a, L"INIT_ONCE_CHECK_ONLY returned the wrong context");

      // What Begin/Complete stored, ExecuteOnce has to read: one state word.
      context = nullptr;
      CHECK(::InitOnceExecuteOnce(&once, OnceBodyWithContext, &g_once_payload_b, &context) &&
                context == &g_once_payload_a,
            L"InitOnceExecuteOnce did not honour an INIT_ONCE completed by InitOnceComplete");
    }

    // --- Asynchronous: both may begin, one completion wins ---
    {
      INIT_ONCE once = INIT_ONCE_STATIC_INIT;
      BOOL pending   = FALSE;
      PVOID context  = nullptr;

      CHECK(::InitOnceBeginInitialize(&once, INIT_ONCE_ASYNC, &pending, &context) && pending,
            L"the first asynchronous begin did not report pending");
      pending = FALSE;
      CHECK(::InitOnceBeginInitialize(&once, INIT_ONCE_ASYNC, &pending, &context) && pending,
            L"a second asynchronous begin was not also told to go ahead");
      CHECK(!::InitOnceBeginInitialize(&once, 0, &pending, &context),
            L"a synchronous begin joined an asynchronous initialisation");
      CHECK(!::InitOnceComplete(&once, 0, &g_once_payload_a),
            L"a synchronous complete ended an asynchronous initialisation");
      CHECK(!::InitOnceComplete(&once, INIT_ONCE_ASYNC | INIT_ONCE_INIT_FAILED, nullptr),
            L"INIT_ONCE_ASYNC | INIT_ONCE_INIT_FAILED was accepted");

      CHECK(::InitOnceComplete(&once, INIT_ONCE_ASYNC, &g_once_payload_a),
            L"the first asynchronous complete failed");
      CHECK(!::InitOnceComplete(&once, INIT_ONCE_ASYNC, &g_once_payload_b),
            L"the losing asynchronous complete was reported as success");

      // The loser's way of finding out what the winner stored.
      pending = TRUE;
      context = nullptr;
      CHECK(::InitOnceBeginInitialize(&once, INIT_ONCE_CHECK_ONLY, &pending, &context) && !pending,
            L"INIT_ONCE_CHECK_ONLY failed after an asynchronous completion");
      CHECK(context == &g_once_payload_a, L"the losing completion's context was stored");
    }

    // --- Synchronous under contention: one winner, the rest wait for it ---
    g_begin_once.Ptr  = nullptr; // INIT_ONCE_STATIC_INIT, without InitOnceInitialize.
    g_begin_winners   = 0;
    g_begin_followers = 0;
    RunThreads(BeginCaller, kThreads);
    CHECK(g_begin_winners == 1, g_begin_winners << L" threads were told to initialise, not 1");
    CHECK(g_begin_followers == static_cast<LONG>(kThreads) - 1,
          g_begin_followers << L" threads saw it complete, expected " << (kThreads - 1));
  }

  void TestMisc() {
    std::wcout << L"  InitOnceExecuteOnce, GetTickCount64" << std::endl;

    g_once_runs = 0;
    RunThreads(OnceCaller, kThreads);
    CHECK(g_once_runs == 1, L"the once-callback ran " << g_once_runs << L" times");

    TestInitOnce();

    ULONGLONG first = ::GetTickCount64();
    ::Sleep(50);
    ULONGLONG second = ::GetTickCount64();
    CHECK(second >= first, L"GetTickCount64 went backwards");
    CHECK(second - first >= 30,
          L"GetTickCount64 advanced only " << (second - first) << L" ms over 50");
  }

  // --- Locale and string -----------------------------------------------------

  // Whether `module` exports `name` itself, which decides whether a call went
  // to the system or to winwrap's own code. Several of the checks below are
  // only meaningful for one of those, so they have to know which happened.
  //
  // GetModuleHandleW rather than LoadLibraryW: every module asked about here
  // is already loaded, and this way the probe cannot change what is in the
  // process.
  bool SystemHas(const wchar_t* module, const char* name) {
    HMODULE loaded = ::GetModuleHandleW(module);
    return loaded != nullptr && ::GetProcAddress(loaded, name) != nullptr;
  }

  // The LCID for en-US, spelled out. LocaleNameToLCID is itself Vista+, so
  // asking for it would make this test depend on the thing it is testing
  // around.
  const LCID kEnUs = MAKELCID(MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), SORT_DEFAULT);

  void TestLocale() {
    std::wcout << L"  CompareStringOrdinal, GetLocaleInfoEx, LCMapStringEx, CompareStringEx"
               << std::endl;

    CHECK(::CompareStringOrdinal(L"abc", -1, L"abc", -1, FALSE) == CSTR_EQUAL,
          L"equal strings did not compare equal");
    CHECK(::CompareStringOrdinal(L"abc", -1, L"ABC", -1, TRUE) == CSTR_EQUAL,
          L"case-insensitive compare failed");
    CHECK(::CompareStringOrdinal(L"abc", -1, L"ABC", -1, FALSE) == CSTR_GREATER_THAN,
          L"lowercase did not sort after uppercase ordinally");
    CHECK(::CompareStringOrdinal(L"abc", -1, L"abcd", -1, FALSE) == CSTR_LESS_THAN,
          L"a prefix did not sort before the longer string");
    CHECK(::CompareStringOrdinal(L"abcd", 3, L"abc", -1, FALSE) == CSTR_EQUAL,
          L"an explicit length was not honoured");

    // Not every system has this locale; only check the shape of the answer.
    wchar_t buffer[64] = {};
    int written = ::GetLocaleInfoEx(L"en-US", LOCALE_SENGLANGUAGE, buffer, ARRAYSIZE(buffer));
    if (written > 0) {
      std::wcout << L"    GetLocaleInfoEx(en-US) -> \"" << buffer << L"\"" << std::endl;
    } else {
      std::wcout << L"    GetLocaleInfoEx(en-US) unavailable on this system" << std::endl;
    }

    // --- LCMapStringEx and CompareStringEx
    //
    // Both resolve the locale name to an LCID and then call the XP function,
    // so the check that matters is that doing it by name gives the same answer
    // as doing it by LCID. That is the premise the fallback rests on, and it
    // can be verified anywhere -- unlike the fallback itself, which only runs
    // on a Windows that lacks these, so a test machine never reaches it.

    // "strasse" with a sharp s, written as a universal character name rather
    // than as the character. This file is UTF-8 with no BOM and nothing passes
    // /utf-8, so cl reads it in the system code page: on the CI runner the two
    // bytes of U+00DF arrived as two CP1252 characters, which is what made the
    // log read "STRA?x.E". The mapping still agreed with itself, so the checks
    // passed while testing a different string than the one written here. A
    // \u escape is read the same way by every compiler in every code page.
    const wchar_t kSharpS[] = L"stra\u00dfe";

    wchar_t upper_ex[16] = {};
    wchar_t upper_w[16]  = {};
    int ex_len           = ::LCMapStringEx(L"en-US", LCMAP_UPPERCASE, kSharpS, -1, upper_ex,
                                           ARRAYSIZE(upper_ex), nullptr, nullptr, 0);
    int w_len = ::LCMapStringW(kEnUs, LCMAP_UPPERCASE, kSharpS, -1, upper_w, ARRAYSIZE(upper_w));
    CHECK(ex_len == w_len,
          L"LCMapStringEx returned " << ex_len << L" chars, LCMapStringW " << w_len);
    if (ex_len > 0 && ex_len == w_len) {
      CHECK(::wcscmp(upper_ex, upper_w) == 0, L"LCMapStringEx gave \""
                                                  << Printable(upper_ex) << L"\", LCMapStringW \""
                                                  << Printable(upper_w) << L"\"");
      // Escaped, because the answer is not ASCII and the console would mangle
      // it: Windows maps a lone sharp s to itself rather than to SS unless
      // asked for linguistic casing, so this reads STRA\u00dfE on a machine
      // that agrees with itself.
      std::wcout << L"    LCMapStringEx(en-US, UPPERCASE) -> \"" << Printable(upper_ex) << L"\""
                 << std::endl;
    }

    // A sort order the ordinal comparison above would get wrong, so this is
    // actually exercising the linguistic path rather than agreeing by accident.
    const int ex_cmp =
        ::CompareStringEx(L"en-US", 0, L"apple", -1, L"Banana", -1, nullptr, nullptr, 0);
    const int w_cmp = ::CompareStringW(kEnUs, 0, L"apple", -1, L"Banana", -1);
    CHECK(ex_cmp == w_cmp,
          L"CompareStringEx said " << ex_cmp << L", CompareStringW said " << w_cmp);
    CHECK(ex_cmp == CSTR_LESS_THAN,
          L"\"apple\" did not sort before \"Banana\" linguistically (" << ex_cmp << L")");

    CHECK(::CompareStringEx(L"en-US", NORM_IGNORECASE, L"abc", -1, L"ABC", -1, nullptr, nullptr,
                            0) == CSTR_EQUAL,
          L"NORM_IGNORECASE was not honoured");

    // The three arguments the Ex forms added, which winwrap refuses because XP
    // has nothing to map them onto. Only assertable where winwrap is the one
    // answering: where the system exports these, the call is forwarded and the
    // real function decides, and it accepts a sort version perfectly well.
    if (!SystemHas(L"kernel32.dll", "CompareStringEx")) {
      ::SetLastError(ERROR_SUCCESS);
      CHECK(::CompareStringEx(L"en-US", 0, L"a", -1, L"a", -1, nullptr, reinterpret_cast<LPVOID>(1),
                              0) == 0,
            L"CompareStringEx accepted a non-null lpReserved");
      CHECK(::GetLastError() == ERROR_INVALID_PARAMETER,
            L"refusing lpReserved set last error to " << Hex(::GetLastError()));
      std::wcout << L"    on the fallback path; refusal of the Ex-only arguments checked"
                 << std::endl;
    } else {
      std::wcout << L"    forwarding to the system; Ex-only arguments are its business"
                 << std::endl;
    }
  }

  void TestLocaleNames() {
    std::wcout << L"  LocaleNameToLCID, LCIDToLocaleName, ResolveLocaleName" << std::endl;

    // Two flags, not one, because this covers two Windows versions: the pair
    // is Vista and ResolveLocaleName is Windows 7, so on Vista exactly the
    // third one is winwrap's. Keeping them apart is what stops the summary at
    // the end claiming the system answered all three when it answered two.
    const bool winwrap_answers  = !SystemHas(L"kernel32.dll", "LocaleNameToLCID");
    const bool winwrap_resolves = !SystemHas(L"kernel32.dll", "ResolveLocaleName");

    // en-US both ways. Asserted against the spelled-out LCID rather than
    // against whatever the machine's default is, because this is the one
    // locale every Windows install has and 0x0409 is what it has always been.
    const LCID en_us = ::LocaleNameToLCID(L"en-US", 0);
    std::wcout << L"    en-US -> " << Hex(en_us) << std::endl;
    CHECK(en_us == kEnUs, L"en-US resolved to " << Hex(en_us) << L" rather than " << Hex(kEnUs));

    // The two predefined default names. The fallback answers these with the
    // machine's real LCID rather than with the LOCALE_USER_DEFAULT (0x0400) or
    // LOCALE_SYSTEM_DEFAULT (0x0800) sentinel that stands for it, because this
    // is a conversion function and a caller may look the result up -- see
    // LcidForName.
    //
    // Which of the two a real Windows returns is not documented either way, so
    // both values are printed next to what the dedicated calls say and only
    // the fallback is held to it. If the system path ever prints a sentinel
    // where the dedicated call prints a real LCID, that is the answer, and the
    // fallback should follow it rather than this comment.
    const LCID from_user_name   = ::LocaleNameToLCID(LOCALE_NAME_USER_DEFAULT, 0);
    const LCID from_system_name = ::LocaleNameToLCID(LOCALE_NAME_SYSTEM_DEFAULT, 0);
    std::wcout << L"    user default -> " << Hex(from_user_name) << L" (GetUserDefaultLCID "
               << Hex(::GetUserDefaultLCID()) << L"), system default -> " << Hex(from_system_name)
               << L" (GetSystemDefaultLCID " << Hex(::GetSystemDefaultLCID()) << L")" << std::endl;
    if (winwrap_answers) {
      CHECK(from_user_name == ::GetUserDefaultLCID(), L"the user default name gave "
                                                          << Hex(from_user_name) << L" rather than "
                                                          << Hex(::GetUserDefaultLCID()));
      CHECK(from_system_name == ::GetSystemDefaultLCID(),
            L"the system default name gave " << Hex(from_system_name) << L" rather than "
                                             << Hex(::GetSystemDefaultLCID()));
    }

    wchar_t name[LOCALE_NAME_MAX_LENGTH] = {};
    int written                          = ::LCIDToLocaleName(kEnUs, name, ARRAYSIZE(name), 0);
    std::wcout << L"    " << Hex(kEnUs) << L" -> " << Printable(name) << L" (" << written
               << L" chars)" << std::endl;
    CHECK(written > 0, L"LCIDToLocaleName failed with " << Hex(::GetLastError()));
    if (written > 0) {
      // The count includes the terminator, which is the half of this contract
      // easiest to get wrong in either direction.
      CHECK(written == static_cast<int>(::wcslen(name)) + 1,
            L"returned " << written << L" for a " << ::wcslen(name) << L" character name");
      CHECK(::CompareStringOrdinal(name, -1, L"en-US", -1, TRUE) == CSTR_EQUAL,
            L"0x0409 named itself " << Printable(name) << L" rather than en-US");
    }

    // A zero count measures, and must not touch the buffer; a short one fails.
    const int needed = ::LCIDToLocaleName(kEnUs, nullptr, 0, 0);
    CHECK(needed == written,
          L"the measuring call wanted " << needed << L" but the real one wrote " << written);
    // Three characters declared out of a four character buffer, so the fourth
    // is a canary for a write past the count. The declared three are fair game
    // and are not asserted: cchName is what the parameter is annotated to
    // write, and a real Windows does write there -- it leaves the terminator
    // in a buffer it is about to reject, which this test caught it doing and
    // which ReturnName now matches. What neither may do is touch the element
    // past the count.
    wchar_t tiny[4] = {L'!', L'!', L'!', L'!'};
    CHECK(::LCIDToLocaleName(kEnUs, tiny, 3, 0) == 0, L"a three-character buffer was accepted");
    CHECK(tiny[3] == L'!', L"the buffer was written past the count it declared");
    // The raw value rather than a guess at what it means: 0x21 is the fill, so
    // untouched; 0 is a terminator; anything else is a partial copy. Printed
    // and not interpreted, because it is a wrong answer on this line that
    // would need reading carefully. Not Printable(), which would run off the
    // end if nothing wrote a terminator.
    std::wcout << L"    a short buffer left " << Hex(tiny[0])
               << L" in the first declared character (0x21 is the fill)" << std::endl;
    if (winwrap_answers) {
      CHECK(::GetLastError() == ERROR_INSUFFICIENT_BUFFER,
            L"a short buffer set last error to " << Hex(::GetLastError()));
    }

    // LOCALE_ALLOW_NEUTRAL_NAMES has to be accepted rather than rejected as an
    // unknown flag: ICU's locmap.cpp passes it on every call, so refusing it
    // would fail the only caller in the tree.
    wchar_t neutral[LOCALE_NAME_MAX_LENGTH] = {};
    const int neutral_len =
        ::LCIDToLocaleName(kEnUs, neutral, ARRAYSIZE(neutral), LOCALE_ALLOW_NEUTRAL_NAMES);
    const DWORD neutral_error = neutral_len > 0 ? ERROR_SUCCESS : ::GetLastError();
    // Asserted everywhere, Vista included. Vista has its own LCIDToLocaleName,
    // which predates the flag and turns it away; winwrap retries without it,
    // so the caller gets the name it would have had for the asking. For a
    // specific locale that is the same name the unflagged call gives.
    CHECK(neutral_len > 0, L"LOCALE_ALLOW_NEUTRAL_NAMES was rejected with " << Hex(neutral_error));
    wchar_t unflagged[LOCALE_NAME_MAX_LENGTH] = {};
    if (neutral_len > 0 && ::LCIDToLocaleName(kEnUs, unflagged, ARRAYSIZE(unflagged), 0) > 0) {
      CHECK(wcscmp(neutral, unflagged) == 0, L"with LOCALE_ALLOW_NEUTRAL_NAMES en-US is "
                                                 << Printable(neutral) << L", without "
                                                 << Printable(unflagged));
    }

    // The same flag in the other direction, which Vista refuses the same way.
    ::SetLastError(0);
    const LCID flagged_lcid = ::LocaleNameToLCID(L"en-US", LOCALE_ALLOW_NEUTRAL_NAMES);
    CHECK(flagged_lcid == kEnUs, L"LocaleNameToLCID(en-US, LOCALE_ALLOW_NEUTRAL_NAMES) gave "
                                     << Hex(flagged_lcid) << L", last error "
                                     << Hex(::GetLastError()));

    // The invariant locale's name is the empty string, which is the inverse of
    // the mapping the name-to-LCID direction applies to it.
    wchar_t invariant[LOCALE_NAME_MAX_LENGTH] = {L'!'};
    const int invariant_len =
        ::LCIDToLocaleName(LOCALE_INVARIANT, invariant, ARRAYSIZE(invariant), 0);
    CHECK(invariant_len == 1 && invariant[0] == L'\0',
          L"LOCALE_INVARIANT named itself " << Printable(invariant) << L" (" << invariant_len
                                            << L" chars) rather than the empty string");

    // Round trip, which is the property that actually matters to a caller:
    // whatever the system calls a locale has to map back to the same LCID.
    wchar_t round[LOCALE_NAME_MAX_LENGTH] = {};
    if (::LCIDToLocaleName(kEnUs, round, ARRAYSIZE(round), 0) > 0) {
      CHECK(::LocaleNameToLCID(round, 0) == kEnUs,
            L"round trip through " << Printable(round) << L" lost the LCID");
    }

    // ResolveLocaleName normalises a name the system has. Case is the part
    // both implementations agree on; the fallback half of "resolve" -- walking
    // up from a tag with no such locale -- is deliberately absent, see
    // locale.cc, so an unresolvable name is not asserted either way.
    wchar_t resolved[LOCALE_NAME_MAX_LENGTH] = {};
    const int resolved_len = ::ResolveLocaleName(L"EN-us", resolved, ARRAYSIZE(resolved));
    std::wcout << L"    EN-us resolves to " << Printable(resolved) << std::endl;
    CHECK(resolved_len > 0, L"ResolveLocaleName failed with " << Hex(::GetLastError()));
    if (resolved_len > 0) {
      CHECK(resolved_len == static_cast<int>(::wcslen(resolved)) + 1,
            L"ResolveLocaleName returned " << resolved_len << L" for a " << ::wcslen(resolved)
                                           << L" character name");
      CHECK(::CompareStringOrdinal(resolved, -1, L"en-US", -1, TRUE) == CSTR_EQUAL,
            L"EN-us resolved to " << Printable(resolved) << L" rather than en-US");
    }

    if (winwrap_answers) {
      // A flag neither function can honour. Only assertable on the fallback:
      // a real Windows may add meaning to a bit this one has never heard of.
      CHECK(::LocaleNameToLCID(L"en-US", 0x00000004) == 0,
            L"LocaleNameToLCID accepted an unsupported flag");
      CHECK(::GetLastError() == ERROR_INVALID_FLAGS,
            L"an unsupported flag set last error to " << Hex(::GetLastError()));
      std::wcout << L"    LCID mapping on the fallback path; flag and buffer handling checked"
                 << std::endl;
    } else {
      std::wcout << L"    LCID mapping forwarding to the system" << std::endl;
    }
    std::wcout << L"    ResolveLocaleName "
               << (winwrap_resolves ? L"on the fallback path" : L"forwarding to the system")
               << std::endl;
  }

  void TestLocaleFormatters() {
    std::wcout << L"  GetDateFormatEx, GetTimeFormatEx, GetNumberFormatEx, GetCurrencyFormatEx"
               << std::endl;

    const bool winwrap_answers = !SystemHas(L"kernel32.dll", "GetDateFormatEx");

    // A fixed moment, so the expected output does not depend on the clock.
    SYSTEMTIME when = {};
    when.wYear = 2026, when.wMonth = 11, when.wDay = 21;
    when.wHour = 14, when.wMinute = 30, when.wSecond = 45;
    when.wDayOfWeek = 6; // A Saturday, and ignored by a picture string anyway.

    // Each of the four against the LCID form of the same call. That is exactly
    // what the fallback does internally, so on XP this confirms the name
    // resolution; on a current Windows it confirms the system's Ex function
    // and its own older one agree, which is the claim the shim rests on.
    wchar_t ex[128]  = {};
    wchar_t old[128] = {};

    const int date_ex =
        ::GetDateFormatEx(L"en-US", 0, &when, L"yyyy'-'MM'-'dd", ex, ARRAYSIZE(ex), nullptr);
    const int date_old = ::GetDateFormatW(kEnUs, 0, &when, L"yyyy'-'MM'-'dd", old, ARRAYSIZE(old));
    std::wcout << L"    date " << Printable(ex) << L" / " << Printable(old) << std::endl;
    CHECK(date_ex > 0, L"GetDateFormatEx failed with " << Hex(::GetLastError()));
    CHECK(date_ex == date_old && ::CompareStringOrdinal(ex, -1, old, -1, FALSE) == CSTR_EQUAL,
          L"GetDateFormatEx gave " << Printable(ex) << L" where GetDateFormatW gave "
                                   << Printable(old));
    // The picture string is explicit, so the answer is not locale-dependent
    // and can be named outright.
    CHECK(::CompareStringOrdinal(ex, -1, L"2026-11-21", -1, FALSE) == CSTR_EQUAL,
          L"the fixed date formatted as " << Printable(ex) << L" rather than 2026-11-21");

    const int time_ex  = ::GetTimeFormatEx(L"en-US", 0, &when, L"HH':'mm':'ss", ex, ARRAYSIZE(ex));
    const int time_old = ::GetTimeFormatW(kEnUs, 0, &when, L"HH':'mm':'ss", old, ARRAYSIZE(old));
    std::wcout << L"    time " << Printable(ex) << L" / " << Printable(old) << std::endl;
    CHECK(time_ex > 0, L"GetTimeFormatEx failed with " << Hex(::GetLastError()));
    CHECK(time_ex == time_old && ::CompareStringOrdinal(ex, -1, old, -1, FALSE) == CSTR_EQUAL,
          L"GetTimeFormatEx gave " << Printable(ex) << L" where GetTimeFormatW gave "
                                   << Printable(old));
    CHECK(::CompareStringOrdinal(ex, -1, L"14:30:45", -1, FALSE) == CSTR_EQUAL,
          L"the fixed time formatted as " << Printable(ex) << L" rather than 14:30:45");

    // Numbers and currency with a null format, which means the locale's own
    // conventions -- so these are compared against the LCID call rather than
    // against a literal, since the expected text depends on the machine.
    const int num_ex =
        ::GetNumberFormatEx(L"en-US", 0, L"-1234567.891", nullptr, ex, ARRAYSIZE(ex));
    const int num_old = ::GetNumberFormatW(kEnUs, 0, L"-1234567.891", nullptr, old, ARRAYSIZE(old));
    std::wcout << L"    number " << Printable(ex) << L" / " << Printable(old) << std::endl;
    CHECK(num_ex > 0, L"GetNumberFormatEx failed with " << Hex(::GetLastError()));
    CHECK(num_ex == num_old && ::CompareStringOrdinal(ex, -1, old, -1, FALSE) == CSTR_EQUAL,
          L"GetNumberFormatEx gave " << Printable(ex) << L" where GetNumberFormatW gave "
                                     << Printable(old));

    const int cur_ex  = ::GetCurrencyFormatEx(L"en-US", 0, L"1234.5", nullptr, ex, ARRAYSIZE(ex));
    const int cur_old = ::GetCurrencyFormatW(kEnUs, 0, L"1234.5", nullptr, old, ARRAYSIZE(old));
    std::wcout << L"    currency " << Printable(ex) << L" / " << Printable(old) << std::endl;
    CHECK(cur_ex > 0, L"GetCurrencyFormatEx failed with " << Hex(::GetLastError()));
    CHECK(cur_ex == cur_old && ::CompareStringOrdinal(ex, -1, old, -1, FALSE) == CSTR_EQUAL,
          L"GetCurrencyFormatEx gave " << Printable(ex) << L" where GetCurrencyFormatW gave "
                                       << Printable(old));

    // The measuring convention carries over from the older calls untouched,
    // so a zero count has to report the length rather than format anything.
    const int measured =
        ::GetDateFormatEx(L"en-US", 0, &when, L"yyyy'-'MM'-'dd", nullptr, 0, nullptr);
    CHECK(measured == date_ex,
          L"the measuring call wanted " << measured << L" but the real one wrote " << date_ex);

    if (winwrap_answers) {
      // lpCalendar is documented as "Reserved; must set to NULL", so a
      // non-null one is outside the contract and this says so rather than
      // dropping it. Only assertable on the fallback -- not because a real
      // Windows honours the parameter, which it does not, but because what it
      // does with a reserved one it has been told to ignore is unspecified,
      // and it may well succeed.
      CHECK(::GetDateFormatEx(L"en-US", 0, &when, L"yyyy", ex, ARRAYSIZE(ex), L"1") == 0,
            L"GetDateFormatEx accepted a non-null lpCalendar");
      CHECK(::GetLastError() == ERROR_INVALID_PARAMETER,
            L"refusing lpCalendar set last error to " << Hex(::GetLastError()));
      std::wcout << L"    on the fallback path; lpCalendar refusal checked" << std::endl;
    } else {
      std::wcout << L"    forwarding to the system; lpCalendar is its business" << std::endl;
    }
  }

  // --- ETW manifest-based providers ------------------------------------------

  void TestEtw() {
    std::wcout << L"  EventWriteTransfer" << std::endl;

    const EVENT_DESCRIPTOR descriptor = {};

    // REGHANDLE 0 is never a registered provider, so this has to fail -- and
    // that is assertable on every Windows. On XP there is no manifest-based
    // ETW at all and winwrap answers; everywhere else the real function
    // answers, and both say the same thing about an invalid handle.
    const ULONG result = ::EventWriteTransfer(0, &descriptor, nullptr, nullptr, 0, nullptr);
    CHECK(result != ERROR_SUCCESS, L"writing through an unregistered handle reported success");

    if (!SystemHas(L"advapi32.dll", "EventWriteTransfer")) {
      // Where there is no system function, winwrap answered, and this is the
      // contract it promises: ERROR_INVALID_HANDLE, because on such a Windows
      // nothing could ever have produced a valid REGHANDLE.
      CHECK(result == ERROR_INVALID_HANDLE,
            L"the fallback returned " << Hex(result) << L", expected ERROR_INVALID_HANDLE");
      std::wcout << L"    no manifest-based ETW here; winwrap answered" << std::endl;
    } else {
      std::wcout << L"    forwarded to the system's own EventWriteTransfer" << std::endl;
    }
    std::wcout << L"    unregistered handle -> " << Hex(result) << std::endl;

    std::wcout << L"  EventRegister, EventUnregister" << std::endl;

    // Zero is no provider's handle on any Windows, so unregistering it fails
    // everywhere, whoever answers.
    CHECK(::EventUnregister(0) != ERROR_SUCCESS,
          L"unregistering a handle that was never issued reported success");

    // A GUID nothing else uses. Where the system has manifest-based ETW this
    // registers and has to be undone; where it does not, winwrap says so and
    // leaves a zero handle, which is what lets a caller that ignored the
    // result go on to write and unregister harmlessly.
    static const GUID kProvider = {
        0x8f6c3b21, 0x54de, 0x4a70, {0x9b, 0x1e, 0x77, 0x61, 0x6e, 0x77, 0x72, 0x70}};
    REGHANDLE handle       = 0x1234567812345678ULL;
    const ULONG registered = ::EventRegister(&kProvider, nullptr, nullptr, &handle);
    if (!SystemHas(L"advapi32.dll", "EventRegister")) {
      CHECK(registered == ERROR_NOT_SUPPORTED,
            L"the fallback EventRegister returned " << Hex(registered));
      CHECK(handle == 0, L"a failed EventRegister left a non-zero handle");
      CHECK(::EventUnregister(handle) == ERROR_INVALID_HANDLE,
            L"the fallback EventUnregister did not refuse the zero handle");
      CHECK(::EventRegister(&kProvider, nullptr, nullptr, nullptr) == ERROR_INVALID_PARAMETER,
            L"the fallback EventRegister accepted a null handle pointer");
      handle = 0x1234567812345678ULL;
      CHECK(::EventRegister(nullptr, nullptr, nullptr, &handle) == ERROR_INVALID_PARAMETER &&
                handle == 0,
            L"the fallback EventRegister, refusing a null provider, left the handle set");
      std::wcout << L"    no manifest-based ETW here; winwrap answered" << std::endl;
    } else {
      CHECK(registered == ERROR_SUCCESS,
            L"the system's EventRegister failed with " << Hex(registered));
      if (registered == ERROR_SUCCESS) {
        CHECK(handle != 0, L"a successful EventRegister returned a zero handle");
        CHECK(::EventUnregister(handle) == ERROR_SUCCESS,
              L"a registered provider could not be unregistered");
      }
      std::wcout << L"    forwarded to the system's own EventRegister" << std::endl;
    }

    std::wcout << L"  EventSetInformation" << std::endl;

    // Same shape, two Windows later: this arrived in Windows 8, so Vista and
    // Windows 7 both reach winwrap for it while reaching the system for
    // everything else in the family. An unregistered handle must fail here
    // too, and that is assertable wherever this runs.
    //
    // EventProviderSetTraits is 2 in evntprov.h's EVENT_INFO_CLASS. Written as
    // the enumerator so this breaks loudly if that ever stops being true,
    // rather than passing a literal that silently means something else.
#if defined(_MSC_VER)
    const EVENT_INFO_CLASS traits = EventProviderSetTraits;
#else
    // MinGW's evntprov.h declares the enumeration and the function but stops
    // short of this member, so there the number has to be written after all.
    const EVENT_INFO_CLASS traits = static_cast<EVENT_INFO_CLASS>(2);
#endif
    const ULONG info = ::EventSetInformation(0, traits, nullptr, 0);
    CHECK(info != ERROR_SUCCESS, L"setting information on an unregistered handle reported success");

    if (!SystemHas(L"advapi32.dll", "EventSetInformation")) {
      // winwrap answered. ERROR_NOT_SUPPORTED and deliberately not the
      // ERROR_INVALID_HANDLE above -- see src/advapi32/etw.cc for why the two siblings
      // differ, which comes down to Vista and 7 having a real EventRegister
      // where XP has none.
      CHECK(info == ERROR_NOT_SUPPORTED,
            L"the fallback returned " << Hex(info) << L", expected ERROR_NOT_SUPPORTED");
      std::wcout << L"    no provider information to set here; winwrap answered" << std::endl;
    } else {
      std::wcout << L"    forwarded to the system's own EventSetInformation" << std::endl;
    }
    std::wcout << L"    unregistered handle -> " << Hex(info) << std::endl;
  }

  // --- Registry --------------------------------------------------------------

  // RegGetValueW is the one shim here that is a reimplementation rather than a
  // translation, so it gets a self-contained key rather than reading something
  // the machine happens to have. Everything is written under HKCU and removed
  // again, so the test needs no privilege and leaves nothing behind.
  void TestRegGetValue() {
    std::wcout << L"  RegGetValueW" << std::endl;

    wchar_t subkey[64] = {};
    ::wsprintfW(subkey, L"Software\\winwrap-test-%lu", ::GetCurrentProcessId());

    HKEY key = nullptr;
    if (::RegCreateKeyExW(HKEY_CURRENT_USER, subkey, 0, nullptr, 0, KEY_READ | KEY_WRITE, nullptr,
                          &key, nullptr) != ERROR_SUCCESS) {
      std::wcout << L"    could not create " << subkey << L"; skipped" << std::endl;
      return;
    }

    const wchar_t kText[]       = L"winwrap";
    const wchar_t kUnexpanded[] = L"%SystemRoot%\\explorer.exe";
    const DWORD kNumber         = 0xC0FFEE;
    // Double terminated, as a REG_MULTI_SZ is supposed to be.
    const wchar_t kMulti[] = L"one\0two\0";
    // Deliberately stored without its terminator, which is the case the
    // terminator handling exists for and the one it used to get wrong.
    const wchar_t kRaw[] = L"raw";

    ::RegSetValueExW(key, L"Text", 0, REG_SZ, reinterpret_cast<const BYTE*>(kText), sizeof(kText));
    ::RegSetValueExW(key, L"Number", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&kNumber),
                     sizeof(kNumber));
    ::RegSetValueExW(key, L"Expandable", 0, REG_EXPAND_SZ,
                     reinterpret_cast<const BYTE*>(kUnexpanded), sizeof(kUnexpanded));
    ::RegSetValueExW(key, L"Multi", 0, REG_MULTI_SZ, reinterpret_cast<const BYTE*>(kMulti),
                     sizeof(kMulti));
    ::RegSetValueExW(key, L"Unterminated", 0, REG_SZ, reinterpret_cast<const BYTE*>(kRaw),
                     3 * sizeof(wchar_t));

    // A plain string, with the type reported back.
    wchar_t text[64] = {};
    DWORD type       = 0;
    DWORD size       = sizeof(text);
    LSTATUS status   = ::RegGetValueW(key, nullptr, L"Text", RRF_RT_REG_SZ, &type, text, &size);
    CHECK(status == ERROR_SUCCESS, L"reading Text failed with " << status);
    CHECK(::wcscmp(text, kText) == 0, L"Text read back as \"" << text << L"\"");
    CHECK(type == REG_SZ, L"Text reported type " << type);
    CHECK(size == sizeof(kText), L"Text reported " << size << L" bytes, wrote " << sizeof(kText));

    // The type filter, which is the whole reason this function exists rather
    // than RegQueryValueExW.
    size   = sizeof(text);
    status = ::RegGetValueW(key, nullptr, L"Number", RRF_RT_REG_SZ, nullptr, text, &size);
    CHECK(status == ERROR_UNSUPPORTED_TYPE,
          L"asking for a string and getting a DWORD returned " << status);

    DWORD number = 0;
    size         = sizeof(number);
    status       = ::RegGetValueW(key, nullptr, L"Number", RRF_RT_REG_DWORD, &type, &number, &size);
    CHECK(status == ERROR_SUCCESS, L"reading Number failed with " << status);
    CHECK(number == kNumber, L"Number read back as " << Hex(number));
    CHECK(type == REG_DWORD, L"Number reported type " << type);

    // Environment expansion. RRF_RT_REG_SZ on a REG_EXPAND_SZ value is what
    // asks for it; RRF_NOEXPAND is what declines.
    wchar_t expanded[MAX_PATH] = {};
    size                       = sizeof(expanded);
    status = ::RegGetValueW(key, nullptr, L"Expandable", RRF_RT_REG_SZ, &type, expanded, &size);
    CHECK(status == ERROR_SUCCESS, L"reading Expandable failed with " << status);
    CHECK(::wcschr(expanded, L'%') == nullptr,
          L"Expandable still contains a %: \"" << expanded << L"\"");

    wchar_t literal[MAX_PATH] = {};
    size                      = sizeof(literal);
    status = ::RegGetValueW(key, nullptr, L"Expandable", RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND, &type,
                            literal, &size);
    CHECK(status == ERROR_SUCCESS, L"reading Expandable unexpanded failed with " << status);
    CHECK(::wcscmp(literal, kUnexpanded) == 0,
          L"RRF_NOEXPAND gave \"" << literal << L"\" rather than the stored string");
    std::wcout << L"    expanded \"" << literal << L"\" to \"" << expanded << L"\"" << std::endl;

    // A size query, which is a null buffer and a non-null size.
    //
    // The answer is the stored size *plus room for a terminator*, and not the
    // stored size, which is worth being explicit about because it looks like
    // an off-by-one. Nothing has read the data at this point, so neither
    // implementation can know whether it carries a terminator of its own, and
    // both have promised the caller a terminated string -- so both quote the
    // worst case. The real RegGetValueW does exactly the same; this is where
    // that promise is paid for. A read into a buffer large enough reports the
    // true size instead, which is what the check further up measures.
    const DWORD kPadded = static_cast<DWORD>(sizeof(kText) + sizeof(wchar_t));

    size   = 0;
    status = ::RegGetValueW(key, nullptr, L"Text", RRF_RT_REG_SZ, nullptr, nullptr, &size);
    CHECK(status == ERROR_SUCCESS, L"a size query returned " << status);
    CHECK(size == kPadded, L"a size query reported " << size << L" bytes, expected " << kPadded);

    // And a buffer that cannot hold the answer, which gets the same worst case
    // for the same reason.
    wchar_t tiny[2] = {};
    size            = sizeof(tiny);
    status          = ::RegGetValueW(key, nullptr, L"Text", RRF_RT_REG_SZ, nullptr, tiny, &size);
    CHECK(status == ERROR_MORE_DATA, L"a short buffer returned " << status);
    CHECK(size == kPadded,
          L"a short buffer reported " << size << L" bytes needed, expected " << kPadded);

    // Where the system has its own RegGetValueW, ours must agree with it, the
    // same way the GetErrorMode check above does. Ground truth rather than an
    // expectation written here, and the only thing that can say this
    // reimplementation matches what it reimplements.
    //
    // Through winwrap_RegGetValueFallbackW -- declared above this namespace,
    // because a linkage specification may only appear at namespace scope --
    // rather than ::RegGetValueW, because the latter hands over to advapi32 on
    // any OS that has it, which is every OS this test can run on. Calling the
    // public name here compared the system function with itself and could not
    // fail, on either side of the branch: identical pointers above XP, and the
    // whole block skipped on XP for want of a system_version to compare
    // against.
    using RegGetValueFunction =
        LSTATUS(APIENTRY*)(HKEY, LPCWSTR, LPCWSTR, DWORD, LPDWORD, PVOID, LPDWORD);
    RegGetValueFunction system_version = nullptr;
    if (HMODULE advapi32 = ::GetModuleHandleW(L"advapi32.dll")) {
      system_version = reinterpret_cast<RegGetValueFunction>(
          reinterpret_cast<void*>(::GetProcAddress(advapi32, "RegGetValueW")));
    }
    if (system_version) {
      struct Probe {
        const wchar_t* value;
        DWORD flags;
        DWORD cap; // bytes offered to the call; 0 means the whole buffer
      } probes[] = {
          {L"Text", RRF_RT_REG_SZ, 0},
          {L"Number", RRF_RT_REG_DWORD, 0},
          {L"Expandable", RRF_RT_REG_SZ, 0},
          {L"Expandable", RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND, 0},
          // REG_MULTI_SZ needs two terminators rather than one, and had no
          // coverage at all.
          {L"Multi", RRF_RT_REG_MULTI_SZ, 0},
          // A value stored without its terminator: the shim has to add one and
          // say so in the size it reports.
          {L"Unterminated", RRF_RT_REG_SZ, 0},
          // Buffers that are exactly the stored size, which is where the
          // terminator handling decides between success and ERROR_MORE_DATA --
          // the case that used to answer ERROR_MORE_DATA spuriously for an
          // already terminated value, and to over-report its size by one
          // character.
          {L"Text", RRF_RT_REG_SZ, sizeof(kText)},
          {L"Unterminated", RRF_RT_REG_SZ, 3 * sizeof(wchar_t)},
          {L"Multi", RRF_RT_REG_MULTI_SZ, sizeof(kMulti)},
          {L"Number", RRF_RT_REG_SZ, 0}, // the rejection path
          {L"Absent", RRF_RT_ANY, 0},    // the missing-value path
      };
      for (const Probe& probe : probes) {
        BYTE ours[MAX_PATH * sizeof(wchar_t)]   = {};
        BYTE theirs[MAX_PATH * sizeof(wchar_t)] = {};
        DWORD our_type = 0, their_type = 0;
        DWORD our_size   = probe.cap ? probe.cap : sizeof(ours);
        DWORD their_size = probe.cap ? probe.cap : sizeof(theirs);

        // The size query first: it is what a caller allocates from, so the two
        // disagreeing there is as wrong as disagreeing on the data.
        DWORD our_needed = 0, their_needed = 0;
        LSTATUS our_query = winwrap_RegGetValueFallbackW(key, nullptr, probe.value, probe.flags,
                                                         nullptr, nullptr, &our_needed);
        LSTATUS their_query =
            system_version(key, nullptr, probe.value, probe.flags, nullptr, nullptr, &their_needed);
        CHECK(our_query == their_query, L"sizing " << probe.value << L"/" << Hex(probe.flags)
                                                   << L" winwrap returned " << our_query
                                                   << L", the system " << their_query);
        if (our_query == ERROR_SUCCESS) {
          CHECK(our_needed == their_needed, L"sizing " << probe.value << L" winwrap wanted "
                                                       << our_needed << L" bytes, the system "
                                                       << their_needed);
        }

        LSTATUS our_status   = winwrap_RegGetValueFallbackW(key, nullptr, probe.value, probe.flags,
                                                            &our_type, ours, &our_size);
        LSTATUS their_status = system_version(key, nullptr, probe.value, probe.flags, &their_type,
                                              theirs, &their_size);

        CHECK(our_status == their_status, L"on " << probe.value << L"/" << Hex(probe.flags)
                                                 << L" winwrap returned " << our_status
                                                 << L", the system " << their_status);
        if (our_status == ERROR_SUCCESS && their_status == ERROR_SUCCESS) {
          CHECK(our_type == their_type, L"on " << probe.value << L" winwrap said type " << our_type
                                               << L", the system " << their_type);
          CHECK(our_size == their_size, L"on " << probe.value << L" winwrap said " << our_size
                                               << L" bytes, the system " << their_size);

          // The content, compared as whatever the type says it is. For a single
          // string that means up to the terminator and no further, because past
          // it neither implementation defines what the buffer holds -- and they
          // differ there. The real RegGetValueW reads the stored value into the
          // caller's buffer and expands in place, so for
          // %SystemRoot%\explorer.exe the bytes after the expanded terminator
          // still carry the tail of the unexpanded form, where winwrap leaves
          // them as the caller had them. Comparing those compares a leftover.
          // The reported size is checked exactly just above, which is the part
          // a caller can act on.
          //
          // REG_MULTI_SZ keeps the full comparison: its embedded terminators
          // are content, so stopping at the first would check almost nothing.
          if (our_type == REG_SZ || our_type == REG_EXPAND_SZ) {
            auto* ours_str   = reinterpret_cast<const wchar_t*>(ours);
            auto* theirs_str = reinterpret_cast<const wchar_t*>(theirs);
            CHECK(::wcscmp(ours_str, theirs_str) == 0,
                  L"on " << probe.value << L" winwrap gave \"" << Printable(ours_str)
                         << L"\", the system \"" << Printable(theirs_str) << L"\"");
          } else {
            CHECK(::memcmp(ours, theirs, our_size < their_size ? our_size : their_size) == 0,
                  L"on " << probe.value << L" the two disagreed on the data");
          }
        }
      }
      std::wcout << L"    agrees with the system's own RegGetValueW" << std::endl;
    } else {
      std::wcout << L"    no system RegGetValueW to compare against" << std::endl;
    }

    ::RegCloseKey(key);
    ::RegDeleteKeyW(HKEY_CURRENT_USER, subkey);
  }

  // --- DPI awareness ---------------------------------------------------------

  void TestDpiAware() {
    std::wcout << L"  SetProcessDPIAware" << std::endl;

    // This one changes the calling process for good, and cannot be undone --
    // so it runs last of the process-wide tests, and nothing after it may
    // depend on the old state. Harmless here: this is a console program with
    // no windows to be scaled.
    const BOOL result = ::SetProcessDPIAware();

    if (::GetModuleHandleW(L"user32.dll") != nullptr &&
        SystemHas(L"user32.dll", "SetProcessDPIAware")) {
      // Forwarded. FALSE is a legitimate answer: the real function refuses if
      // awareness has already been set, which an application manifest may well
      // have done before main() ran. So the only wrong outcome is a crash.
      std::wcout << L"    forwarded to the system -> " << (result ? L"TRUE" : L"FALSE")
                 << std::endl;
    } else {
      // winwrap answered, and it promises success: XP has no DPI
      // virtualisation to opt out of, so the state it is asked for already
      // holds.
      CHECK(result, L"the fallback reported failure");
      std::wcout << L"    no system SetProcessDPIAware; winwrap reported success" << std::endl;
    }
  }

  // --- File information by handle --------------------------------------------

  // Makes a temp file holding `bytes` bytes. Returns the handle and writes out
  // the path. `flags` is for the one caller that needs FILE_FLAG_OVERLAPPED,
  // which must then ask for no content: WriteFile on an overlapped handle with
  // a null OVERLAPPED is not a valid call.
  HANDLE MakeTempFile(wchar_t* path_out, DWORD bytes, DWORD flags = FILE_ATTRIBUTE_NORMAL) {
    wchar_t directory[MAX_PATH] = {};
    if (::GetTempPathW(ARRAYSIZE(directory), directory) == 0) {
      return INVALID_HANDLE_VALUE;
    }
    if (::GetTempFileNameW(directory, L"wwt", 0, path_out) == 0) {
      return INVALID_HANDLE_VALUE;
    }

    HANDLE file = ::CreateFileW(path_out, GENERIC_READ | GENERIC_WRITE | DELETE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                OPEN_EXISTING, flags, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
      return file;
    }
    if (bytes != 0) {
      auto* payload = static_cast<BYTE*>(::HeapAlloc(::GetProcessHeap(), HEAP_ZERO_MEMORY, bytes));
      DWORD written = 0;
      ::WriteFile(file, payload, bytes, &written, nullptr);
      ::FlushFileBuffers(file);
      ::HeapFree(::GetProcessHeap(), 0, payload);
    }
    return file;
  }

  void TestFileInformationQuery() {
    std::wcout << L"  GetFileInformationByHandleEx" << std::endl;

    wchar_t path[MAX_PATH] = {};
    HANDLE file            = MakeTempFile(path, 123);
    CHECK(file != INVALID_HANDLE_VALUE,
          L"could not create a temp file (" << ::GetLastError() << L")");
    if (file == INVALID_HANDLE_VALUE) {
      return;
    }

    FILE_STANDARD_INFO standard = {};
    CHECK(::GetFileInformationByHandleEx(file, FileStandardInfo, &standard, sizeof(standard)),
          L"FileStandardInfo failed (" << ::GetLastError() << L")");
    CHECK(standard.EndOfFile.QuadPart == 123,
          L"size is " << (standard.EndOfFile.QuadPart) << L", expected 123");
    CHECK(!standard.Directory, L"a file reported itself as a directory");

    FILE_BASIC_INFO basic = {};
    CHECK(::GetFileInformationByHandleEx(file, FileBasicInfo, &basic, sizeof(basic)),
          L"FileBasicInfo failed (" << ::GetLastError() << L")");
    CHECK(basic.FileAttributes != 0, L"no attributes reported");
    CHECK(basic.LastWriteTime.QuadPart != 0, L"no write time reported");

    // FileNameInfo is variable length and needs more than the bare struct.
    BYTE name_buffer[sizeof(FILE_NAME_INFO) + MAX_PATH * sizeof(WCHAR)] = {};
    auto* name = reinterpret_cast<FILE_NAME_INFO*>(name_buffer);
    CHECK(::GetFileInformationByHandleEx(file, FileNameInfo, name, sizeof(name_buffer)),
          L"FileNameInfo failed (" << ::GetLastError() << L")");
    CHECK(name->FileNameLength > 0, L"an empty name came back");

    FILE_ATTRIBUTE_TAG_INFO tag = {};
    CHECK(::GetFileInformationByHandleEx(file, FileAttributeTagInfo, &tag, sizeof(tag)),
          L"FileAttributeTagInfo failed (" << ::GetLastError() << L")");
    CHECK(tag.FileAttributes == basic.FileAttributes, L"attributes disagree between classes: "
                                                          << (tag.FileAttributes) << L" vs "
                                                          << (basic.FileAttributes));

    // Windows 8 added this one; below that it is assembled from the volume
    // serial number and the index number, both of which must be populated.
    FILE_ID_INFO id = {};
    if (::GetFileInformationByHandleEx(file, FileIdInfo, &id, sizeof(id))) {
      CHECK(id.VolumeSerialNumber != 0, L"a zero volume serial number");
      bool any = false;
      for (size_t i = 0; i < sizeof(id.FileId.Identifier); ++i) {
        any = any || id.FileId.Identifier[i] != 0;
      }
      CHECK(any, L"an all-zero file ID");
    } else {
      std::wcout << L"    FileIdInfo unavailable (" << ::GetLastError() << L")" << std::endl;
    }

    // A buffer too small to hold the answer, and a class that does not exist.
    // Both must be refused rather than half-filled.
    BYTE tiny[2] = {};
    CHECK(!::GetFileInformationByHandleEx(file, FileStandardInfo, tiny, sizeof(tiny)),
          L"an undersized buffer was accepted");
    CHECK(!::GetFileInformationByHandleEx(file, static_cast<FILE_INFO_BY_HANDLE_CLASS>(99),
                                          &standard, sizeof(standard)),
          L"an unknown information class was accepted");
    CHECK(
        ::GetLastError() == ERROR_INVALID_PARAMETER,
        L"unknown class gave error " << ::GetLastError() << L", expected ERROR_INVALID_PARAMETER");

    ::CloseHandle(file);
    ::DeleteFileW(path);
  }

  void TestFileInformationSet() {
    std::wcout << L"  SetFileInformationByHandle" << std::endl;

    wchar_t path[MAX_PATH] = {};
    HANDLE file            = MakeTempFile(path, 500);
    if (file == INVALID_HANDLE_VALUE) {
      CHECK(false, L"could not create a temp file (" << ::GetLastError() << L")");
      return;
    }

    FILE_END_OF_FILE_INFO eof = {};
    eof.EndOfFile.QuadPart    = 10;
    CHECK(::SetFileInformationByHandle(file, FileEndOfFileInfo, &eof, sizeof(eof)),
          L"FileEndOfFileInfo failed (" << ::GetLastError() << L")");
    FILE_STANDARD_INFO standard = {};
    ::GetFileInformationByHandleEx(file, FileStandardInfo, &standard, sizeof(standard));
    CHECK(standard.EndOfFile.QuadPart == 10,
          L"truncation left " << (standard.EndOfFile.QuadPart) << L" bytes");

    FILE_BASIC_INFO basic = {};
    ::GetFileInformationByHandleEx(file, FileBasicInfo, &basic, sizeof(basic));
    basic.FileAttributes = FILE_ATTRIBUTE_NORMAL | FILE_ATTRIBUTE_TEMPORARY;
    CHECK(::SetFileInformationByHandle(file, FileBasicInfo, &basic, sizeof(basic)),
          L"FileBasicInfo set failed (" << ::GetLastError() << L")");

    CHECK(!::SetFileInformationByHandle(file, static_cast<FILE_INFO_BY_HANDLE_CLASS>(99), &basic,
                                        sizeof(basic)),
          L"an unknown set class was accepted");

    // Delete-on-close through the disposition class, which is what libuv's
    // process code uses to discard a crash dump it could not finish writing.
    FILE_DISPOSITION_INFO disposition = {};
    disposition.DeleteFile            = TRUE;
    CHECK(
        ::SetFileInformationByHandle(file, FileDispositionInfo, &disposition, sizeof(disposition)),
        L"FileDispositionInfo failed (" << ::GetLastError() << L")");
    ::CloseHandle(file);
    CHECK(::GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES,
          L"the file survived a delete-on-close disposition");
    ::DeleteFileW(path);
  }

  void TestFinalPathAndReOpen() {
    std::wcout << L"  GetFinalPathNameByHandleW, ReOpenFile" << std::endl;

    wchar_t path[MAX_PATH] = {};
    HANDLE file            = MakeTempFile(path, 8);
    if (file == INVALID_HANDLE_VALUE) {
      CHECK(false, L"could not create a temp file (" << ::GetLastError() << L")");
      return;
    }

    // The documented two-call shape: with no buffer it returns the length
    // including the terminator, and callers size their buffer from that.
    DWORD needed = ::GetFinalPathNameByHandleW(file, nullptr, 0, VOLUME_NAME_DOS);
    CHECK(needed > 0, L"length probe failed (" << ::GetLastError() << L")");
    if (needed > 0) {
      auto* buffer = static_cast<wchar_t*>(
          ::HeapAlloc(::GetProcessHeap(), HEAP_ZERO_MEMORY, (needed + 1) * sizeof(wchar_t)));
      DWORD written = ::GetFinalPathNameByHandleW(file, buffer, needed, VOLUME_NAME_DOS);
      CHECK(written > 0 && written < needed,
            L"second call returned " << written << L" against a probe of " << needed);
      CHECK(::wcsncmp(buffer, L"\\\\?\\", 4) == 0,
            L"the DOS form is not prefixed with \\\\?\\: \"" << buffer << L"\"");
      std::wcout << L"    final path: " << buffer << std::endl;
      ::HeapFree(::GetProcessHeap(), 0, buffer);
    }

    wchar_t nt_path[1024] = {};
    DWORD nt_written =
        ::GetFinalPathNameByHandleW(file, nt_path, ARRAYSIZE(nt_path), VOLUME_NAME_NT);
    CHECK(nt_written > 0, L"VOLUME_NAME_NT failed (" << ::GetLastError() << L")");
    if (nt_written > 0) {
      CHECK(nt_path[0] == L'\\', L"an NT path not starting with a separator");
    }

    HANDLE reopened = ::ReOpenFile(file, FILE_READ_ATTRIBUTES,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, 0);
    CHECK(reopened != INVALID_HANDLE_VALUE,
          L"ReOpenFile on a file failed (" << ::GetLastError() << L")");
    if (reopened != INVALID_HANDLE_VALUE) {
      ::CloseHandle(reopened);
    }

    ::CloseHandle(file);
    ::DeleteFileW(path);

    // A directory, which is the case that breaks if the implementation forbids
    // directories outright. FILE_FLAG_BACKUP_SEMANTICS is how a caller says the
    // handle might be one, and libuv depends on it to reopen a directory for
    // FILE_WRITE_ATTRIBUTES.
    //
    // Only assertable where winwrap is the one answering. The system's own
    // ReOpenFile refuses this outright -- ERROR_ACCESS_DENIED on Windows
    // Server 2022, which is not what the documented flag list predicts, since
    // FILE_FLAG_BACKUP_SEMANTICS is not in it. winwrap's NtCreateFile path
    // does honour it, by asking for FILE_OPEN_FOR_BACKUP_INTENT rather than
    // FILE_NON_DIRECTORY_FILE, so this is a case where the emulation is the
    // more capable of the two and the test cannot demand the system match it.
    wchar_t directory[MAX_PATH] = {};
    ::GetTempPathW(ARRAYSIZE(directory), directory);
    HANDLE dir = ::CreateFileW(directory, FILE_READ_ATTRIBUTES,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (dir != INVALID_HANDLE_VALUE) {
      HANDLE dir_again = ::ReOpenFile(dir, FILE_READ_ATTRIBUTES,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      FILE_FLAG_BACKUP_SEMANTICS);
      // Before SystemHas, whose GetProcAddress would clobber it.
      const DWORD reopen_error = ::GetLastError();
      if (!SystemHas(L"kernel32.dll", "ReOpenFile")) {
        CHECK(dir_again != INVALID_HANDLE_VALUE,
              L"ReOpenFile could not reopen a directory (" << reopen_error << L")");
      } else if (dir_again != INVALID_HANDLE_VALUE) {
        std::wcout << L"    the system's ReOpenFile reopened a directory" << std::endl;
      } else {
        std::wcout << L"    the system's ReOpenFile refuses a directory (" << reopen_error
                   << L"); winwrap's own path allows it" << std::endl;
      }
      if (dir_again != INVALID_HANDLE_VALUE) {
        ::CloseHandle(dir_again);
      }
      ::CloseHandle(dir);
    }
  }

  // --- Named pipes -----------------------------------------------------------

  void TestNamedPipes() {
    std::wcout << L"  Named pipe process IDs" << std::endl;

    wchar_t name[128] = {};
    ::wsprintfW(name, L"\\\\.\\pipe\\winwrap-test-%lu", ::GetCurrentProcessId());

    HANDLE server = ::CreateNamedPipeW(name, PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_WAIT, 1, 512,
                                       512, 0, nullptr);
    CHECK(server != INVALID_HANDLE_VALUE, L"CreateNamedPipeW failed (" << ::GetLastError() << L")");
    if (server == INVALID_HANDLE_VALUE) {
      return;
    }

    HANDLE client =
        ::CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(client != INVALID_HANDLE_VALUE,
          L"connecting to the pipe failed (" << ::GetLastError() << L")");

    // Both ends belong to this process, so any answer at all must be this
    // process. Where the information is unavailable the call has to fail
    // cleanly rather than invent one: a wrong process ID here would defeat the
    // privilege check Mojo builds on top of it.
    const DWORD self = ::GetCurrentProcessId();
    ULONG pid        = 0;
    if (::GetNamedPipeServerProcessId(server, &pid)) {
      CHECK(pid == self, L"server process ID is " << pid << L", expected " << self);
    } else {
      CHECK(::GetLastError() == ERROR_NOT_SUPPORTED,
            L"server ID failed with " << ::GetLastError() << L", expected ERROR_NOT_SUPPORTED");
      std::wcout << L"    peer process IDs unavailable, as expected before Vista" << std::endl;
    }

    if (client != INVALID_HANDLE_VALUE) {
      pid = 0;
      if (::GetNamedPipeClientProcessId(server, &pid)) {
        CHECK(pid == self, L"client process ID is " << pid << L", expected " << self);
      } else {
        CHECK(::GetLastError() == ERROR_NOT_SUPPORTED,
              L"client ID failed with " << ::GetLastError() << L", expected ERROR_NOT_SUPPORTED");
      }
      ::CloseHandle(client);
    }

    // A null out parameter has to be refused. *Which* refusal differs, and the
    // test takes either: winwrap answers ERROR_INVALID_PARAMETER, while the
    // system treats it as a zero-length output buffer and answers
    // ERROR_INSUFFICIENT_BUFFER. The part that matters to a caller -- that it
    // fails rather than writing through the null -- is the same.
    CHECK(!::GetNamedPipeServerProcessId(server, nullptr), L"a null out parameter was accepted");
    const DWORD null_error = ::GetLastError();
    CHECK(null_error == ERROR_INVALID_PARAMETER || null_error == ERROR_INSUFFICIENT_BUFFER,
          L"a null out parameter gave " << null_error
                                        << L", expected ERROR_INVALID_PARAMETER or "
                                           L"ERROR_INSUFFICIENT_BUFFER");

    ::CloseHandle(server);
  }

  // --- Thread pool timers and waits ------------------------------------------
  //
  // The most directly testable group in this file. Unlike most shims, whether
  // these work is observable from the outside: a timer either fires or it does
  // not. So these check behaviour rather than refusals, and they check the same
  // behaviour on both paths -- the system's implementation on a current
  // Windows, winwrap's timer-queue one below Vista.

  // A thread pool callback carries no state of its own, so observations land
  // here. Read only after the completion event has been waited on, which is
  // the barrier that makes plain reads of the rest safe.
  struct TimerSighting {
    HANDLE done;
    PVOID context;
    PTP_TIMER timer;
    PTP_CALLBACK_INSTANCE instance;
    LONG calls;
  };
  TimerSighting g_timer = {};

  VOID NTAPI TimerSeen(PTP_CALLBACK_INSTANCE instance, PVOID context, PTP_TIMER timer) {
    g_timer.context  = context;
    g_timer.timer    = timer;
    g_timer.instance = instance;
    ::InterlockedIncrement(&g_timer.calls);
    ::SetEvent(g_timer.done);
  }

  struct WaitSighting {
    HANDLE done;
    PVOID context;
    PTP_WAIT wait;
    TP_WAIT_RESULT result;
    LONG calls;
  };
  WaitSighting g_wait = {};

  VOID NTAPI WaitSeen(PTP_CALLBACK_INSTANCE /*instance*/,
                      PVOID context,
                      PTP_WAIT wait,
                      TP_WAIT_RESULT result) {
    g_wait.context = context;
    g_wait.wait    = wait;
    g_wait.result  = result;
    ::InterlockedIncrement(&g_wait.calls);
    ::SetEvent(g_wait.done);
  }

  // For the overlapping-callback case, which is the one a single "current
  // callback" field cannot represent. Counts how many callbacks of the same
  // timer are inside at once, and the highest that ever got.
  struct OverlapSighting {
    LONG inside;
    LONG peak;
    LONG calls;
  };
  OverlapSighting g_overlap = {};

  VOID NTAPI OverlapSeen(PTP_CALLBACK_INSTANCE /*instance*/,
                         PVOID /*context*/,
                         PTP_TIMER /*timer*/) {
    const LONG now = ::InterlockedIncrement(&g_overlap.inside);
    for (LONG seen = g_overlap.peak; now > seen; seen = g_overlap.peak) {
      if (::InterlockedCompareExchange(&g_overlap.peak, now, seen) == seen) {
        break;
      }
    }
    ::InterlockedIncrement(&g_overlap.calls);
    // Longer than the period it will be armed with, which is what makes the
    // next firing land on top of this one.
    ::Sleep(120);
    ::InterlockedDecrement(&g_overlap.inside);
  }

  // For closing a timer from inside its own callback, which the API permits
  // and which is the one teardown that can neither free nor wait on the spot.
  struct SelfCloseSighting {
    HANDLE done;
    LONG calls;
    LONG closed;
  };
  SelfCloseSighting g_self_close = {};

  VOID NTAPI SelfClosing(PTP_CALLBACK_INSTANCE /*instance*/, PVOID /*context*/, PTP_TIMER timer) {
    ::InterlockedIncrement(&g_self_close.calls);
    // Once only. A period already queued behind this one may still run, on
    // Windows as much as here, and closing a second time would be this test's
    // bug rather than anything it was looking for.
    if (::InterlockedCompareExchange(&g_self_close.closed, 1, 0) == 0) {
      ::CloseThreadpoolTimer(timer);
      ::SetEvent(g_self_close.done);
    }
  }

  // A due time the way both the real function and the shim read it: negative
  // means relative, in 100ns units.
  FILETIME RelativeDueTime(LONGLONG ms) {
    LARGE_INTEGER due;
    due.QuadPart = -(ms * 10000);
    FILETIME ft;
    ft.dwLowDateTime  = due.LowPart;
    ft.dwHighDateTime = static_cast<DWORD>(due.HighPart);
    return ft;
  }

  void TestThreadpoolTimer() {
    std::wcout << L"  CreateThreadpoolTimer, SetThreadpoolTimer, CloseThreadpoolTimer" << std::endl;

    const bool winwrap_answers = !SystemHas(L"kernel32.dll", "CreateThreadpoolTimer");

    g_timer      = TimerSighting{};
    g_timer.done = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    CHECK(g_timer.done != nullptr, L"could not create the completion event");
    if (g_timer.done == nullptr) {
      return;
    }

    int marker  = 0;
    PTP_TIMER t = ::CreateThreadpoolTimer(TimerSeen, &marker, nullptr);
    CHECK(t != nullptr, L"CreateThreadpoolTimer failed with " << Hex(::GetLastError()));
    if (t == nullptr) {
      ::CloseHandle(g_timer.done);
      return;
    }

    // One shot, soon. A generous wait, because this is a pool thread being
    // scheduled rather than a tight loop, and a slow machine is not a defect.
    FILETIME due = RelativeDueTime(50);
    ::SetThreadpoolTimer(t, &due, 0, 0);
    const DWORD fired = ::WaitForSingleObject(g_timer.done, 10000);
    CHECK(fired == WAIT_OBJECT_0, L"the one-shot timer did not fire; wait returned " << Hex(fired));

    if (fired == WAIT_OBJECT_0) {
      CHECK(g_timer.calls == 1, L"fired " << g_timer.calls << L" times, expected once");
      CHECK(g_timer.context == &marker, L"the callback got the wrong context");
      // The Timer argument has to be the handle the caller holds, or a callback
      // cannot re-arm or close the thing that called it.
      CHECK(g_timer.timer == t, L"the callback was handed a different PTP_TIMER");
      CHECK(g_timer.instance != nullptr, L"the callback got a null callback instance");
    }

    // Armed again with nothing in between -- no cancel, no drain. The handle
    // underneath is a one-shot that has already expired, which the legacy
    // ChangeTimerQueueTimer will not move, so an implementation that reaches
    // for it here loses the re-arm without any error to show for it.
    ::ResetEvent(g_timer.done);
    g_timer.calls = 0;
    due           = RelativeDueTime(50);
    ::SetThreadpoolTimer(t, &due, 0, 0);
    const DWORD refired = ::WaitForSingleObject(g_timer.done, 10000);
    CHECK(refired == WAIT_OBJECT_0,
          L"a one-shot re-armed after firing never fired again; wait returned " << Hex(refired));

    ::WaitForThreadpoolTimerCallbacks(t, TRUE);

    // Cancellation has to mean it. Arm, cancel with a null due time, and
    // confirm nothing arrives -- this is the case where a non-blocking teardown
    // lets one already-queued callback through anyway.
    ::ResetEvent(g_timer.done);
    g_timer.calls = 0;
    due           = RelativeDueTime(60);
    ::SetThreadpoolTimer(t, &due, 0, 0);
    ::SetThreadpoolTimer(t, nullptr, 0, 0);
    const DWORD after_cancel = ::WaitForSingleObject(g_timer.done, 500);
    CHECK(after_cancel == WAIT_TIMEOUT,
          L"a cancelled timer fired anyway (" << g_timer.calls << L" call(s))");

    // Periodic, then stopped. Two firings is enough to show the period is
    // honoured without making the test depend on timing precision.
    ::ResetEvent(g_timer.done);
    g_timer.calls = 0;
    due           = RelativeDueTime(20);
    ::SetThreadpoolTimer(t, &due, 25, 0);
    ::Sleep(600);
    ::SetThreadpoolTimer(t, nullptr, 0, 0);
    ::WaitForThreadpoolTimerCallbacks(t, TRUE);
    const LONG periodic = g_timer.calls;
    std::wcout << L"    periodic timer fired " << periodic << L" time(s) in 600ms" << std::endl;
    CHECK(periodic >= 2, L"a 25ms periodic timer fired only " << periodic << L" time(s)");

    // And nothing more after it was stopped and drained.
    const LONG settled = g_timer.calls;
    ::Sleep(200);
    CHECK(g_timer.calls == settled, L"the timer fired again after being stopped and drained");

    ::CloseThreadpoolTimer(t);
    ::CloseHandle(g_timer.done);

    // A period shorter than the callback, so two callbacks of the same timer
    // overlap. The real pool allows this and so does the emulation, and the
    // bookkeeping either side of the callback has to be per invocation to
    // survive it: with one "current callback thread" per object, the first to
    // finish declares the object idle while the second is still inside it.
    //
    // The assertion is what that would break. Once the drain returns, no
    // callback may still be running -- an early return there is what lets a
    // close free the object under a live callback.
    g_overlap   = OverlapSighting{};
    PTP_TIMER o = ::CreateThreadpoolTimer(OverlapSeen, nullptr, nullptr);
    CHECK(o != nullptr, L"CreateThreadpoolTimer failed with " << Hex(::GetLastError()));
    if (o != nullptr) {
      due = RelativeDueTime(20);
      ::SetThreadpoolTimer(o, &due, 30, 0);
      ::Sleep(500);
      ::SetThreadpoolTimer(o, nullptr, 0, 0);
      ::WaitForThreadpoolTimerCallbacks(o, TRUE);

      CHECK(g_overlap.inside == 0,
            L"the drain returned with " << g_overlap.inside << L" callback(s) still running");
      const LONG drained = g_overlap.calls;
      ::Sleep(200);
      CHECK(g_overlap.calls == drained, L"a drained periodic timer fired again ("
                                            << drained << L" -> " << g_overlap.calls << L")");
      std::wcout << L"    overlapping callbacks: " << g_overlap.calls << L" call(s), peak "
                 << g_overlap.peak << L" at once" << std::endl;
      if (g_overlap.peak < 2) {
        // Not a failure: whether they overlap is the scheduler's business, and
        // a single-processor or heavily loaded machine may serialise them.
        std::wcout << L"    note: they did not overlap here, so that path went unexercised"
                   << std::endl;
      }
      ::CloseThreadpoolTimer(o);
    }

    // Closed from inside its own callback, and periodic so there is something
    // queued behind the callback doing the closing. Nothing to assert on the
    // object itself -- it is gone, which is the point -- so what is checked is
    // that the process survives the teardown and the firing stops. Under a
    // debugger or page heap this is also where a premature free would show.
    g_self_close      = SelfCloseSighting{};
    g_self_close.done = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    PTP_TIMER s       = g_self_close.done != nullptr
                            ? ::CreateThreadpoolTimer(SelfClosing, nullptr, nullptr)
                            : nullptr;
    CHECK(s != nullptr, L"could not set up the self-closing timer");
    if (s != nullptr) {
      due = RelativeDueTime(20);
      ::SetThreadpoolTimer(s, &due, 20, 0);
      const DWORD closed = ::WaitForSingleObject(g_self_close.done, 10000);
      CHECK(closed == WAIT_OBJECT_0, L"the self-closing timer never fired; got " << Hex(closed));
      // Long enough for anything already queued to run and for the deferred
      // teardown to finish, then long enough again to see that it stayed quiet.
      ::Sleep(300);
      const LONG settled_calls = g_self_close.calls;
      ::Sleep(300);
      CHECK(g_self_close.calls == settled_calls,
            L"a timer closed from its own callback kept firing (" << settled_calls << L" -> "
                                                                  << g_self_close.calls << L")");
      std::wcout << L"    closed from inside its callback after " << g_self_close.calls
                 << L" call(s)" << std::endl;
    }
    if (g_self_close.done != nullptr) {
      ::CloseHandle(g_self_close.done);
    }

    std::wcout << (winwrap_answers ? L"    answered by winwrap (timer queues)"
                                   : L"    answered by kernel32")
               << std::endl;
  }

  void TestThreadpoolWait() {
    std::wcout << L"  CreateThreadpoolWait, SetThreadpoolWait, "
                  L"WaitForThreadpoolWaitCallbacks, CloseThreadpoolWait"
               << std::endl;

    g_wait         = WaitSighting{};
    g_wait.done    = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE watched = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    CHECK(g_wait.done != nullptr && watched != nullptr, L"could not create the test events");
    if (g_wait.done == nullptr || watched == nullptr) {
      if (g_wait.done != nullptr) {
        ::CloseHandle(g_wait.done);
      }
      if (watched != nullptr) {
        ::CloseHandle(watched);
      }
      return;
    }

    int marker = 0;
    PTP_WAIT w = ::CreateThreadpoolWait(WaitSeen, &marker, nullptr);
    CHECK(w != nullptr, L"CreateThreadpoolWait failed with " << Hex(::GetLastError()));
    if (w == nullptr) {
      ::CloseHandle(g_wait.done);
      ::CloseHandle(watched);
      return;
    }

    // Signalled, so the callback should report WAIT_OBJECT_0.
    ::SetThreadpoolWait(w, watched, nullptr);
    ::SetEvent(watched);
    DWORD fired = ::WaitForSingleObject(g_wait.done, 10000);
    CHECK(fired == WAIT_OBJECT_0, L"the wait did not fire; got " << Hex(fired));
    if (fired == WAIT_OBJECT_0) {
      CHECK(g_wait.result == WAIT_OBJECT_0,
            L"the callback reported " << Hex(g_wait.result) << L" for a signalled object");
      CHECK(g_wait.context == &marker, L"the wait callback got the wrong context");
      CHECK(g_wait.wait == w, L"the callback was handed a different PTP_WAIT");
    }

    // The wait's counterpart to WaitForThreadpoolTimerCallbacks. The event
    // above says the callback started; this says it has finished, which is the
    // only thing that makes the object safe to re-arm or close. Returning at
    // all is most of the assertion -- the failure mode is a hang.
    ::WaitForThreadpoolWaitCallbacks(w, FALSE);
    CHECK(g_wait.calls == 1,
          L"after draining, the callback had run " << g_wait.calls << L" time(s)");

    // A TP_WAIT is one-shot, so re-arming is the caller's job. This is also the
    // timeout path, which has to report WAIT_TIMEOUT rather than stay silent.
    ::ResetEvent(g_wait.done);
    ::ResetEvent(watched);
    g_wait.calls     = 0;
    g_wait.result    = 0xFFFFFFFF;
    FILETIME timeout = RelativeDueTime(80);
    ::SetThreadpoolWait(w, watched, &timeout);
    fired = ::WaitForSingleObject(g_wait.done, 10000);
    CHECK(fired == WAIT_OBJECT_0, L"the timing-out wait never called back; got " << Hex(fired));
    if (fired == WAIT_OBJECT_0) {
      CHECK(g_wait.result == WAIT_TIMEOUT,
            L"a wait that timed out reported " << Hex(g_wait.result));
    }

    // Cancelling with a null handle has to stop it arriving at all.
    ::ResetEvent(g_wait.done);
    ::ResetEvent(watched);
    g_wait.calls = 0;
    ::SetThreadpoolWait(w, watched, nullptr);
    ::SetThreadpoolWait(w, nullptr, nullptr);
    ::SetEvent(watched);
    const DWORD after_cancel = ::WaitForSingleObject(g_wait.done, 500);
    CHECK(after_cancel == WAIT_TIMEOUT,
          L"a cancelled wait fired anyway (" << g_wait.calls << L" call(s))");

    // The cancelling form, on an object with nothing left to cancel. Has to be
    // a no-op that returns rather than one that waits for a callback no longer
    // registered.
    ::WaitForThreadpoolWaitCallbacks(w, TRUE);
    CHECK(g_wait.calls == 0, L"cancelling drain reported " << g_wait.calls << L" call(s)");

    ::CloseThreadpoolWait(w);
    ::CloseHandle(watched);
    ::CloseHandle(g_wait.done);

    // FreeLibraryWhenCallbackReturns is named rather than exercised: a real
    // test would need a DLL built only to be unloaded, and the interesting half
    // of the shim is that it defers rather than unloading underneath a running
    // callback. What is assertable cheaply is that it ignores an instance that
    // is not one of winwrap's instead of writing through the pointer.
    //
    // Only on the fallback. The system's own function takes the instance on
    // trust and dereferences it, so handing it a null or a stack buffer is an
    // access violation there -- which is how this test first failed, on
    // Windows 10, having printed its heading and nothing else.
    std::wcout << L"  FreeLibraryWhenCallbackReturns" << std::endl;
    if (!SystemHas(L"kernel32.dll", "FreeLibraryWhenCallbackReturns")) {
      // A real module handle, so the request gets as far as the signature
      // check rather than being turned away for a null module first.
      const HMODULE self = ::GetModuleHandleW(nullptr);
      ::FreeLibraryWhenCallbackReturns(nullptr, self);
      // Zeroed and comfortably larger than the header the shim reads, so the
      // probe itself cannot run off the end of the buffer.
      ULONG_PTR not_an_instance[16] = {};
      ::FreeLibraryWhenCallbackReturns(reinterpret_cast<PTP_CALLBACK_INSTANCE>(not_an_instance),
                                       self);
      std::wcout << L"    survived a null and a foreign callback instance" << std::endl;
    } else {
      std::wcout << L"    forwarding to the system; a foreign instance is not safe to pass it"
                 << std::endl;
    }
  }

  // --- Threads, error mode, restart ------------------------------------------

  DWORD WINAPI IdleUntilSignalled(LPVOID event) {
    ::WaitForSingleObject(static_cast<HANDLE>(event), INFINITE);
    return 0;
  }

  void TestThreadId() {
    std::wcout << L"  GetThreadId" << std::endl;

    // The pseudo-handle for this thread is the one case with an independent
    // answer already to hand.
    CHECK(::GetThreadId(::GetCurrentThread()) == ::GetCurrentThreadId(),
          L"GetThreadId(GetCurrentThread()) gave " << ::GetThreadId(::GetCurrentThread())
                                                   << L", GetCurrentThreadId "
                                                   << ::GetCurrentThreadId());

    // A real handle to another thread, kept alive so the ID is asked of a
    // running thread; CreateThread reports the same ID by its own route.
    HANDLE release = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    DWORD created  = 0;
    HANDLE thread  = ::CreateThread(nullptr, 0, IdleUntilSignalled, release, 0, &created);
    CHECK(release && thread, L"could not create a thread to ask about");
    if (release && thread) {
      CHECK(::GetThreadId(thread) == created,
            L"GetThreadId gave " << ::GetThreadId(thread) << L" for thread " << created);

      // And still, once it has exited: the handle keeps the thread object,
      // and with it the ID, until it is closed.
      ::SetEvent(release);
      ::WaitForSingleObject(thread, INFINITE);
      CHECK(::GetThreadId(thread) == created,
            L"GetThreadId gave " << ::GetThreadId(thread) << L" for exited thread " << created);

      // A handle that is not a thread's. An event will do.
      ::SetLastError(0);
      CHECK(::GetThreadId(release) == 0 && ::GetLastError() != 0,
            L"GetThreadId accepted an event handle, or failed without an error");
    }
    if (thread) {
      ::CloseHandle(thread);
    }
    if (release) {
      ::CloseHandle(release);
    }
    std::wcout << (SystemHas(L"kernel32.dll", "GetThreadId")
                       ? L"    forwarded to the system's own GetThreadId"
                       : L"    winwrap answered, through NtQueryInformationThread")
               << std::endl;
  }

  void TestProcessorNumber() {
    std::wcout << L"  GetCurrentProcessorNumber" << std::endl;

    SYSTEM_INFO info = {};
    ::GetSystemInfo(&info);

    // Pinning the thread makes the answer stable, which is the only property
    // worth asserting: the numbering itself comes from firmware.
    DWORD_PTR previous = ::SetThreadAffinityMask(::GetCurrentThread(), 1);
    DWORD first        = ::GetCurrentProcessorNumber();
    DWORD second       = ::GetCurrentProcessorNumber();
    if (previous != 0) {
      ::SetThreadAffinityMask(::GetCurrentThread(), previous);
    }

    CHECK(first == second,
          L"pinned to one processor but reported " << first << L" then " << second);
    std::wcout << L"    reported processor " << first << L" of " << (info.dwNumberOfProcessors)
               << std::endl;
    if (first >= info.dwNumberOfProcessors) {
      // Not a failure: the APIC IDs this derives from need not be dense.
      std::wcout << L"    note: above the processor count, so IDs are sparse here" << std::endl;
    }
  }

#ifdef WINWRAP_DLL
  // Reached through GetProcAddress rather than by linking the name, which is
  // not a stylistic choice: shlwapi.h says so where it declares this protocol,
  // in as many words -- "The caller should always GetProcAddress(
  // \"DllGetVersion\"), not implicitly link to it." A dozen system DLLs export
  // the name, so going through a module handle is the only spelling that says
  // whose. It is also why winwrap.h does not declare it.
  //
  // DLLGETVERSIONPROC is the SDK's own typedef for the pointer, beside the
  // structures, so there is no hand-written signature here to drift from it.
  void TestDllGetVersion(HMODULE dll) {
    std::wcout << L"  DllGetVersion" << std::endl;

    const auto get_version = reinterpret_cast<DLLGETVERSIONPROC>(
        reinterpret_cast<void*>(::GetProcAddress(dll, "DllGetVersion")));
    CHECK(get_version != nullptr, L"winwrap.dll does not export DllGetVersion");
    if (get_version == nullptr) {
      return;
    }

    // Null first: there is nowhere to report a size through, so this cannot be
    // folded into the cbSize handling below.
    const HRESULT null_hr = get_version(nullptr);
    CHECK(null_hr == E_POINTER,
          L"a null DLLVERSIONINFO returned " << Hex(null_hr) << L" rather than E_POINTER");

    // DLLVERSIONINFO2, the larger of the two shapes. cbSize lives in the
    // embedded info1, and the implementation fills the extended fields and
    // then falls through to the base ones, so one call answers for both.
    DLLVERSIONINFO2 info2 = {};
    info2.info1.cbSize    = sizeof(info2);
    const HRESULT hr2     = get_version(&info2.info1);

    std::wcout << L"    DLLVERSIONINFO2 -> " << Hex(hr2) << L" ullVersion " << Hex(info2.ullVersion)
               << L" dwFlags " << Hex(info2.dwFlags) << std::endl;
    std::wcout << L"    version " << info2.info1.dwMajorVersion << L"."
               << info2.info1.dwMinorVersion << L"." << info2.info1.dwBuildNumber << L" platform "
               << Hex(info2.info1.dwPlatformID) << std::endl;

    CHECK(hr2 == S_OK, L"the DLLVERSIONINFO2 call returned " << Hex(hr2));
    if (hr2 == S_OK) {
      // MAKEDLLVERULL packs major, minor, build and a fourth field winwrap has
      // no component for, which is why the last argument is a literal zero
      // here as it is in winwrap_dll.cc.
      const ULONGLONG expect =
          MAKEDLLVERULL(WINWRAP_MAJOR_VERSION, WINWRAP_MINOR_VERSION, WINWRAP_BUILD_VERSION, 0);
      CHECK(info2.ullVersion == expect, L"ullVersion is " << Hex(info2.ullVersion)
                                                          << L" but this test's headers pack "
                                                          << Hex(expect));
      CHECK(info2.info1.dwMajorVersion == WINWRAP_MAJOR_VERSION &&
                info2.info1.dwMinorVersion == WINWRAP_MINOR_VERSION &&
                info2.info1.dwBuildNumber == WINWRAP_BUILD_VERSION,
            L"the base fields disagree with this test's headers");
      CHECK(info2.info1.dwPlatformID == DLLVER_PLATFORM_NT,
            L"dwPlatformID is " << Hex(info2.info1.dwPlatformID)
                                << L" rather than DLLVER_PLATFORM_NT");
    }

    // DLLVERSIONINFO on its own: the backward-compatible shape a caller that
    // predates the extended one passes, and it has to report the same numbers.
    DLLVERSIONINFO info1 = {};
    info1.cbSize         = sizeof(info1);
    const HRESULT hr1    = get_version(&info1);
    CHECK(hr1 == S_OK, L"the DLLVERSIONINFO call returned " << Hex(hr1));
    if (hr1 == S_OK && hr2 == S_OK) {
      CHECK(info1.dwMajorVersion == info2.info1.dwMajorVersion &&
                info1.dwMinorVersion == info2.info1.dwMinorVersion &&
                info1.dwBuildNumber == info2.info1.dwBuildNumber &&
                info1.dwPlatformID == info2.info1.dwPlatformID,
            L"the two structure sizes report different versions");
    }

    // Neither size. The switch has no case for it, so this is the only path
    // that reaches the function's default.
    DLLVERSIONINFO odd   = {};
    odd.cbSize           = sizeof(odd) + 1;
    const HRESULT odd_hr = get_version(&odd);
    CHECK(odd_hr == E_INVALIDARG,
          L"an unrecognised cbSize returned " << Hex(odd_hr) << L" rather than E_INVALIDARG");
  }
#endif // WINWRAP_DLL

  void TestWinWrapApi() {
    std::wcout << L"  GetWinWrapVersion" << std::endl;

    // Seeded with a value no version component can be, rather than with 0,
    // because WINWRAP_MAJOR_VERSION is itself 0 -- so zero-initialising would
    // let "wrote nothing at all" pass the major-version check below by
    // accident.
    constexpr unsigned int kUnset = 0xFFFFFFFFu;
    unsigned int major = kUnset, minor = kUnset, build = kUnset;
    const wchar_t* linked = GetWinWrapVersion(&major, &minor, &build);

    CHECK(linked != nullptr, L"GetWinWrapVersion returned no string");
    if (linked == nullptr) {
      return;
    }
    std::wcout << L"    linked winwrap v" << linked << std::endl;

    // Not a tautology, because kWinWrapVer comes from the winwrap_version.h
    // this test compiled against while the string comes out of the library
    // binary. A mismatch is a winwrap.lib or winwrap.dll from a different
    // checkout than the headers beside it, which is otherwise silent until
    // some shim behaves in a way its documentation does not describe.
    CHECK(kWinWrapVer == linked, L"the linked winwrap reports v"
                                     << linked << L" but this test was built against v"
                                     << kWinWrapVer);
    CHECK(major == WINWRAP_MAJOR_VERSION && minor == WINWRAP_MINOR_VERSION &&
              build == WINWRAP_BUILD_VERSION,
          L"numbers " << major << L"." << minor << L"." << build << L" disagree with the header's "
                      << WINWRAP_MAJOR_VERSION << L"." << WINWRAP_MINOR_VERSION << L"."
                      << WINWRAP_BUILD_VERSION);

    // Every out parameter is documented as optional, so all three omitted has
    // to work rather than fault.
    CHECK(GetWinWrapVersion(nullptr, nullptr, nullptr) != nullptr,
          L"the string is not returned when no numbers are asked for");

    // Which form of winwrap this is linked against, and -- more usefully --
    // that the two ways of knowing agree. WINWRAP_DLL is what the build said
    // at compile time; winwrap.dll being in the process is what is actually
    // true. A disagreement means the library form and the test's defines were
    // chosen independently, and the half of the coverage that only exists in
    // one form was silently skipped.
    const HMODULE dll = ::GetModuleHandleW(L"winwrap.dll");
#ifdef WINWRAP_DLL
    std::wcout << L"    linked form: winwrap.dll (shared)" << std::endl;
    CHECK(dll != nullptr,
          L"built against the shared winwrap, but winwrap.dll is not loaded in this process");
    if (dll != nullptr) {
      TestDllGetVersion(dll);
    }
#else
    std::wcout << L"    linked form: winwrap.lib (static)" << std::endl;
    // Nothing builds winwrap.dll when the static form is selected, so its
    // presence here means WINWRAP_DLL was not passed to a test that is in fact
    // running against the DLL -- the exact wiring mistake that leaves
    // DllGetVersion untested while the run reports success.
    CHECK(dll == nullptr,
          L"winwrap.dll is loaded but WINWRAP_DLL was not defined for this test, so "
          L"DllGetVersion went untested -- check is_component_winwrap in test/BUILD.gn "
          L"or FORMDEF in the Makefile");
#endif // WINWRAP_DLL
  }

  // Set bits in an affinity mask, for comparing against what the topology
  // entries claim to cover.
  DWORD CountBits(DWORD_PTR mask) {
    DWORD n = 0;
    for (; mask != 0; mask &= mask - 1) {
      ++n;
    }
    return n;
  }

  void TestLogicalProcessorInformation() {
    std::wcout << L"  GetLogicalProcessorInformation" << std::endl;

    using Entry = SYSTEM_LOGICAL_PROCESSOR_INFORMATION;

    // A null length is rejected before anything else is looked at.
    CHECK(!::GetLogicalProcessorInformation(nullptr, nullptr),
          L"a null ReturnedLength was accepted");

    // The documented two-step call. A zero length must fail, must say how much
    // is needed, and that figure must be a whole number of entries.
    DWORD length = 0;
    BOOL ok      = ::GetLogicalProcessorInformation(nullptr, &length);
    DWORD err    = ok ? ERROR_SUCCESS : ::GetLastError();

    CHECK(!ok, L"the zero-length probe succeeded, leaving no length to use");
    CHECK(err == ERROR_INSUFFICIENT_BUFFER,
          L"probe reported " << err << L" rather than ERROR_INSUFFICIENT_BUFFER");
    CHECK(length > 0, L"probe asked for a zero-byte buffer");
    CHECK(length % sizeof(Entry) == 0, L"required length "
                                           << length << L" is not a multiple of the entry size "
                                           << sizeof(Entry));

    if (length == 0 || length % sizeof(Entry) != 0) {
      return; // Nothing trustworthy to allocate from.
    }

    // std::vector<Entry> rather than of bytes: the entries carry pointer-sized
    // members, and a byte vector guarantees only one-byte alignment.
    std::vector<Entry> entries(length / sizeof(Entry));
    DWORD filled = length;
    ok           = ::GetLogicalProcessorInformation(entries.data(), &filled);

    CHECK(ok, L"the sized call failed with " << ::GetLastError());
    if (!ok) {
      return;
    }
    CHECK(filled <= length, L"filled " << filled << L" bytes into a " << length << L" byte buffer");
    CHECK(filled % sizeof(Entry) == 0,
          L"returned length " << filled << L" is not a whole number of entries");

    entries.resize(filled / sizeof(Entry));

    // Every entry's mask must be a subset of the active processors, and the
    // union of the core entries must cover all of them. That is the part the
    // fallback in cpu.cc has to get right: it is what a caller counting
    // processors actually reads.
    SYSTEM_INFO info = {};
    ::GetSystemInfo(&info);

    DWORD_PTR covered = 0;
    DWORD cores = 0, caches = 0, packages = 0, nodes = 0, other = 0;
    for (const Entry& e : entries) {
      switch (e.Relationship) {
        case RelationProcessorCore:
          ++cores;
          covered |= e.ProcessorMask;
          break;
        case RelationCache:
          ++caches;
          break;
        case RelationProcessorPackage:
          ++packages;
          break;
        case RelationNumaNode:
          ++nodes;
          break;
        default:
          ++other;
          break;
      }
      CHECK((e.ProcessorMask & ~info.dwActiveProcessorMask) == 0,
            L"an entry names processors outside the active mask: entry 0x"
                << std::hex << e.ProcessorMask << L" active 0x" << info.dwActiveProcessorMask
                << std::dec);
    }

    CHECK(cores > 0, L"no RelationProcessorCore entries at all");
    CHECK(covered == info.dwActiveProcessorMask,
          L"core entries cover 0x" << std::hex << covered << L" but the active mask is 0x"
                                   << info.dwActiveProcessorMask << std::dec);

    std::wcout << L"    " << entries.size() << L" entries: " << cores << L" core, " << caches
               << L" cache, " << packages << L" package, " << nodes << L" numa";
    if (other != 0) {
      std::wcout << L", " << other << L" other";
    }
    std::wcout << std::endl;

    // Which implementation answered, and so which result was just checked.
    // Below XP SP3 it is winwrap's, which reports no caches and no SMT -- see
    // cpu.cc. Saying so keeps a thin-looking result on an old machine from
    // reading as a failure.
    const bool is_system_impl = SystemHas(L"kernel32.dll", "GetLogicalProcessorInformation");
    if (is_system_impl) {
      std::wcout << L"    answered by kernel32" << std::endl;
    } else {
      std::wcout << L"    answered by winwrap: counts exact, topology approximated" << std::endl;
      CHECK(caches == 0,
            L"the fallback reported " << caches << L" cache entries, which it cannot know");
      CHECK(cores == CountBits(info.dwActiveProcessorMask),
            L"the fallback reported " << cores << L" cores for "
                                      << CountBits(info.dwActiveProcessorMask)
                                      << L" active processors");
    }
  }

  void TestErrorModeAndRestart() {
    std::wcout << L"  GetErrorMode, RegisterApplicationRestart, GetApplicationRestartSettings"
               << std::endl;

    const UINT original = ::GetErrorMode();

    // Some bits are the system's to decide and cannot be cleared. On x86 and
    // x64 the kernel always fixes alignment faults, so SEM_NOALIGNMENTFAULTEXCEPT
    // reads back set whatever was asked for, and attempts to clear it are
    // ignored. Which bits behave that way differs by Windows version -- XP
    // reports none -- so rather than hard-code a list, ask: whatever survives
    // setting zero is what the system insists on.
    ::SetErrorMode(0);
    const UINT sticky = ::GetErrorMode();
    if (sticky != 0) {
      std::wcout << L"    the system holds " << Hex(sticky) << L" set regardless" << std::endl;
    }

    // A round trip through SetErrorMode is what catches an inverted bit, which
    // is the one way this is easy to get wrong.
    const UINT wanted = SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX;
    ::SetErrorMode(wanted);
    CHECK(::GetErrorMode() == (wanted | sticky),
          L"set " << Hex(wanted) << L", read back " << Hex(::GetErrorMode()));

    ::SetErrorMode(SEM_NOOPENFILEERRORBOX);
    CHECK(::GetErrorMode() == (SEM_NOOPENFILEERRORBOX | sticky),
          L"set " << Hex(SEM_NOOPENFILEERRORBOX) << L", read back " << Hex(::GetErrorMode()));

    ::SetErrorMode(0);
    CHECK(::GetErrorMode() == sticky, L"set 0, read back " << Hex(::GetErrorMode()));

    // Where the system has its own GetErrorMode, ours must agree with it
    // exactly. That is ground truth rather than an expectation written here,
    // and it is the only check in this file that can say the emulation matches
    // the thing it emulates. Absent before Vista, where it simply does not run.
    using GetErrorModeFunction          = UINT(WINAPI*)();
    GetErrorModeFunction system_version = nullptr;
    if (HMODULE kernel32 = ::GetModuleHandleW(L"kernel32.dll")) {
      system_version = reinterpret_cast<GetErrorModeFunction>(
          reinterpret_cast<void*>(::GetProcAddress(kernel32, "GetErrorMode")));
    }
    if (system_version) {
      const UINT probes[] = {0, SEM_FAILCRITICALERRORS,
                             SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX, wanted};
      for (UINT probe : probes) {
        ::SetErrorMode(probe);
        CHECK(::GetErrorMode() == system_version(),
              L"after setting " << Hex(probe) << L" winwrap says " << Hex(::GetErrorMode())
                                << L", the system says " << Hex(system_version()));
      }
      std::wcout << L"    agrees with the system's own GetErrorMode" << std::endl;
    } else {
      std::wcout << L"    no system GetErrorMode to compare against" << std::endl;
    }

    ::SetErrorMode(original);

    // The Restart Manager, which XP has no part of. winwrap must fail rather
    // than claim a registration it cannot honour -- a caller that believes it
    // will be restarted and is not has lost whatever it was relying on that
    // for. Only assertable where winwrap is the one answering: from Vista the
    // call is forwarded and really does register, so there the test undoes it
    // and says nothing about the result.
    HRESULT hr = ::RegisterApplicationRestart(L"--restarted", 0);
    if (!SystemHas(L"kernel32.dll", "RegisterApplicationRestart")) {
      CHECK(FAILED(hr), L"RegisterApplicationRestart reported success (" << Hex(hr) << L")");
      hr = ::UnregisterApplicationRestart();
      CHECK(FAILED(hr), L"UnregisterApplicationRestart reported success (" << Hex(hr) << L")");
      // And nothing to read back, with the buffer left as it was.
      wchar_t command_line[64] = L"untouched";
      DWORD length             = 64;
      DWORD flags              = 0xABCD;
      hr = ::GetApplicationRestartSettings(::GetCurrentProcess(), command_line, &length, &flags);
      CHECK(FAILED(hr), L"GetApplicationRestartSettings reported success (" << Hex(hr) << L")");
      CHECK(wcscmp(command_line, L"untouched") == 0 && length == 64 && flags == 0xABCD,
            L"GetApplicationRestartSettings failed but wrote through its pointers");
    } else {
      CHECK(SUCCEEDED(hr), L"the system's RegisterApplicationRestart failed (" << Hex(hr) << L")");
      // What was just registered, read back through the third of the family.
      wchar_t command_line[64] = {};
      DWORD length             = 64;
      DWORD flags              = 0xABCD;
      hr = ::GetApplicationRestartSettings(::GetCurrentProcess(), command_line, &length, &flags);
      CHECK(SUCCEEDED(hr) && wcscmp(command_line, L"--restarted") == 0 && flags == 0,
            L"the system's GetApplicationRestartSettings returned "
                << Hex(hr) << L" with \"" << Printable(command_line) << L"\" and flags " << flags);
      hr = ::UnregisterApplicationRestart();
      CHECK(SUCCEEDED(hr),
            L"the system's UnregisterApplicationRestart failed (" << Hex(hr) << L")");
      std::wcout << L"    forwarded to the system's own Restart Manager" << std::endl;
    }
  }

  // --- Directories -----------------------------------------------------------

  void TestFindFirstFileEx() {
    std::wcout << L"  FindFirstFileExW (Windows 7 arguments)" << std::endl;

    // A directory of its own with three files, so the count is known.
    wchar_t temp[MAX_PATH] = {};
    ::GetTempPathW(ARRAYSIZE(temp), temp);
    wchar_t directory[MAX_PATH] = {};
    ::wsprintfW(directory, L"%swinwrap-find-%lu", temp, ::GetCurrentProcessId());
    CHECK(::CreateDirectoryW(directory, nullptr), L"could not create a scratch directory");
    wchar_t path[MAX_PATH] = {};
    for (int i = 0; i < 3; ++i) {
      ::wsprintfW(path, L"%s\\a long file name %d.txt", directory, i);
      HANDLE file = ::CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
      CHECK(file != INVALID_HANDLE_VALUE, L"could not create a scratch file");
      if (file != INVALID_HANDLE_VALUE) {
        ::CloseHandle(file);
      }
    }
    wchar_t pattern[MAX_PATH] = {};
    ::wsprintfW(pattern, L"%s\\*.txt", directory);

    // The plain form, which every Windows accepts, as the reference.
    const auto count = [&](FINDEX_INFO_LEVELS level, DWORD flags, bool* short_names) {
      WIN32_FIND_DATAW data;
      memset(&data, 0xCC, sizeof(data));
      HANDLE find =
          ::FindFirstFileExW(pattern, level, &data, FindExSearchNameMatch, nullptr, flags);
      if (find == INVALID_HANDLE_VALUE) {
        return -static_cast<int>(::GetLastError()) - 1;
      }
      // The first entry only: it is the one FindFirstFileExW itself fills in.
      // The rest come from FindNextFileW, which winwrap does not stand in
      // front of, so after a retry they carry short names as the standard
      // level does.
      if (short_names && data.cAlternateFileName[0] != L'\0') {
        *short_names = true;
      }
      int found = 0;
      do {
        ++found;
      } while (::FindNextFileW(find, &data));
      ::FindClose(find);
      return found;
    };

    CHECK(count(FindExInfoStandard, 0, nullptr) == 3,
          L"the standard search found " << count(FindExInfoStandard, 0, nullptr) << L" of 3");

    // FindExInfoBasic and FIND_FIRST_EX_LARGE_FETCH (0x2) are Windows 7's.
    // On anything older the system refuses them and winwrap has to retry.
    bool short_names = false;
    int found        = count(FindExInfoBasic, 0, &short_names);
    CHECK(found == 3, L"FindExInfoBasic gave " << found << L" (negative is -(error)-1)");
    CHECK(!short_names, L"FindExInfoBasic returned a short name on the first entry");

    found = count(FindExInfoBasic, 0x00000002, nullptr);
    CHECK(found == 3, L"FindExInfoBasic with LARGE_FETCH gave " << found);
    found = count(FindExInfoStandard, 0x00000002, nullptr);
    CHECK(found == 3, L"FindExInfoStandard with LARGE_FETCH gave " << found);
    // Once more, for the path taken once the refusal has been remembered.
    found = count(FindExInfoBasic, 0x00000002, nullptr);
    CHECK(found == 3, L"the second FindExInfoBasic search gave " << found);

    // FIND_FIRST_EX_ON_DISK_ENTRIES_ONLY (0x4) is Windows 10's, and is taken
    // off separately from the other two: Windows 7 and 8 refuse it alone.
    found = count(FindExInfoBasic, 0x00000004 | 0x00000002, nullptr);
    CHECK(found == 3, L"FindExInfoBasic with ON_DISK_ENTRIES_ONLY gave " << found);
    found = count(FindExInfoStandard, 0x00000004, nullptr);
    CHECK(found == 3, L"FindExInfoStandard with ON_DISK_ENTRIES_ONLY gave " << found);
    // And a search without it afterwards is none the worse for it.
    short_names = false;
    found       = count(FindExInfoBasic, 0x00000002, &short_names);
    CHECK(found == 3, L"FindExInfoBasic after ON_DISK_ENTRIES_ONLY gave " << found);
    CHECK(!short_names, L"FindExInfoBasic returned a short name after ON_DISK_ENTRIES_ONLY");

    // A failure that has nothing to do with the new arguments must come back
    // as itself, not be retried into something else.
    ::wsprintfW(path, L"%s\\no-such-*.xyz", directory);
    WIN32_FIND_DATAW data = {};
    ::SetLastError(0);
    HANDLE none = ::FindFirstFileExW(path, FindExInfoBasic, &data, FindExSearchNameMatch, nullptr,
                                     0x00000002);
    CHECK(none == INVALID_HANDLE_VALUE && ::GetLastError() == ERROR_FILE_NOT_FOUND,
          L"a search matching nothing gave error " << ::GetLastError());
    if (none != INVALID_HANDLE_VALUE) {
      ::FindClose(none);
    }

    for (int i = 0; i < 3; ++i) {
      ::wsprintfW(path, L"%s\\a long file name %d.txt", directory, i);
      ::DeleteFileW(path);
    }
    CHECK(::RemoveDirectoryW(directory), L"could not remove the scratch directory");
  }

  void TestDirectories() {
    std::wcout << L"  CreateSymbolicLinkW, NeedCurrentDirectoryForExePathW" << std::endl;

    wchar_t directory[MAX_PATH] = {};
    ::GetTempPathW(ARRAYSIZE(directory), directory);
    wchar_t link[MAX_PATH] = {};
    ::wsprintfW(link, L"%swinwrap-link-%lu", directory, ::GetCurrentProcessId());

    if (::CreateSymbolicLinkW(link, directory, SYMBOLIC_LINK_FLAG_DIRECTORY)) {
      std::wcout << L"    symbolic links are available here" << std::endl;
      ::RemoveDirectoryW(link);
    } else {
      std::wcout << L"    symbolic link refused (" << ::GetLastError()
                 << L"), as expected without support" << std::endl;
    }

    // A name that already carries a path never consults the environment.
    CHECK(::NeedCurrentDirectoryForExePathW(L"dir\\program.exe"),
          L"a path-qualified name was refused the current directory");

    const wchar_t kVariable[] = L"NoDefaultCurrentDirectoryInExePath";
    const bool had            = ::GetEnvironmentVariableW(kVariable, nullptr, 0) != 0;

    ::SetEnvironmentVariableW(kVariable, nullptr);
    CHECK(::NeedCurrentDirectoryForExePathW(L"program.exe"),
          L"the current directory was refused with the variable unset");

    ::SetEnvironmentVariableW(kVariable, L"1");
    CHECK(!::NeedCurrentDirectoryForExePathW(L"program.exe"),
          L"the current directory was allowed with the variable set");
    CHECK(::NeedCurrentDirectoryForExePathW(L"dir\\program.exe"),
          L"a path-qualified name was affected by the variable");

    // Any value counts as set, including an empty one -- but only if the system
    // kept the variable at all. Setting an environment variable to an empty
    // string removes it outright on some Windows versions, which would make this
    // a test of SetEnvironmentVariableW rather than of the function under test,
    // so check the premise before asserting on it.
    ::SetEnvironmentVariableW(kVariable, L"");
    ::SetLastError(ERROR_SUCCESS);
    DWORD probe = ::GetEnvironmentVariableW(kVariable, nullptr, 0);
    if (probe != 0 || ::GetLastError() != ERROR_ENVVAR_NOT_FOUND) {
      CHECK(!::NeedCurrentDirectoryForExePathW(L"program.exe"),
            L"an empty value did not count as set");
    } else {
      std::wcout << L"    an empty value removes the variable here; skipped" << std::endl;
    }

    if (!had) {
      ::SetEnvironmentVariableW(kVariable, nullptr);
    }
  }

  // --- Fibers ----------------------------------------------------------------

  DWORD WINAPI FiberBody(LPVOID) {
    CHECK(!::IsThreadAFiber(), L"a fresh worker thread claimed to be a fiber");

    LPVOID fiber = ::ConvertThreadToFiberEx(nullptr, FIBER_FLAG_FLOAT_SWITCH);
    CHECK(fiber != nullptr, L"ConvertThreadToFiberEx failed (" << ::GetLastError() << L")");
    if (fiber == nullptr) {
      return 0;
    }

    CHECK(::IsThreadAFiber(), L"a converted thread did not report as a fiber");
    CHECK(::ConvertFiberToThread(), L"ConvertFiberToThread failed (" << ::GetLastError() << L")");
    CHECK(!::IsThreadAFiber(), L"a thread converted back still reports as a fiber");
    return 0;
  }

  // The sequence Electron's wWinMain actually performs on 32-bit, reproduced
  // here because every step of it depends on IsThreadAFiber being right and the
  // consequence of being wrong is invisible.
  //
  // wWinMain asks IsThreadAFiber() on the main thread; a false "yes" makes it
  // skip enlarging the stack and run Chromium startup in the default 1 MiB,
  // which overflows somewhere inside initialisation with no window and no log.
  // A false "no" on the big fiber makes the recursive entry try to convert a
  // thread that is already a fiber.
  struct SwitchState {
    LPVOID original;
    bool reported_as_fiber;
    bool ran;
  };

  VOID CALLBACK BigStackFiber(PVOID parameter) {
    auto* state = static_cast<SwitchState*>(parameter);
    state->ran  = true;
    // This is the check that matters: running on a fiber created by
    // CreateFiberEx and entered by SwitchToFiber, not merely a converted thread.
    state->reported_as_fiber = ::IsThreadAFiber() != FALSE;
    ::SwitchToFiber(state->original);
  }

  void TestMainThreadFiberSequence() {
    std::wcout << L"  Fiber state on the main thread" << std::endl;

    // Raw, because the answer is derived from it and the two systems disagreeing
    // here is what any difference in behaviour would come down to.
    std::wcout << L"    GetCurrentFiber() on the main thread = " << ::GetCurrentFiber()
               << std::endl;
    CHECK(!::IsThreadAFiber(), L"the main thread claimed to be a fiber before any conversion");

    LPVOID original = ::ConvertThreadToFiberEx(nullptr, FIBER_FLAG_FLOAT_SWITCH);
    CHECK(original != nullptr,
          L"ConvertThreadToFiberEx failed on the main thread (" << ::GetLastError() << L")");
    if (original == nullptr) {
      return;
    }
    std::wcout << L"    after conversion GetCurrentFiber() = " << ::GetCurrentFiber() << std::endl;
    CHECK(::IsThreadAFiber(), L"the main thread did not report as a fiber after conversion");

    // 4 MiB with float switching, exactly as wWinMain asks for it. If XP
    // refuses either the size or the flag, Electron falls through to the small
    // stack, so a failure here is the whole bug.
    SwitchState state = {original, false, false};
    LPVOID big =
        ::CreateFiberEx(0, 4 * 1024 * 1024, FIBER_FLAG_FLOAT_SWITCH, BigStackFiber, &state);
    CHECK(big != nullptr,
          L"CreateFiberEx(4 MiB, FLOAT_SWITCH) failed (" << ::GetLastError() << L")");
    if (big != nullptr) {
      ::SwitchToFiber(big);
      CHECK(state.ran, L"the big-stack fiber never ran");
      CHECK(state.reported_as_fiber, L"code running on a created fiber did not report as a fiber");
      ::DeleteFiber(big);
    }

    CHECK(::ConvertFiberToThread(), L"ConvertFiberToThread failed (" << ::GetLastError() << L")");
    CHECK(!::IsThreadAFiber(), L"the main thread still reports as a fiber after converting back");
  }

  void TestFibers() {
    std::wcout << L"  ConvertThreadToFiberEx, IsThreadAFiber" << std::endl;
    // On a worker, so the main thread is not left converted.
    RunThreads(FiberBody, 1);
  }

  // --- Critical sections and I/O cancellation --------------------------------

  void TestCriticalSectionEx() {
    std::wcout << L"  InitializeCriticalSectionEx" << std::endl;

    CRITICAL_SECTION section;
    CHECK(::InitializeCriticalSectionEx(&section, 1000, CRITICAL_SECTION_NO_DEBUG_INFO),
          L"InitializeCriticalSectionEx failed (" << ::GetLastError() << L")");
    ::EnterCriticalSection(&section);
    CHECK(::TryEnterCriticalSection(&section), L"a critical section refused its owning thread");
    ::LeaveCriticalSection(&section);
    ::LeaveCriticalSection(&section);
    ::DeleteCriticalSection(&section);
  }

  // --- Events, semaphores and waitable timers --------------------------------

  bool Signalled(HANDLE handle, DWORD timeout_ms = 0) {
    return ::WaitForSingleObject(handle, timeout_ms) == WAIT_OBJECT_0;
  }

  void TestSyncObjects() {
    std::wcout << L"  CreateEventExW, CreateSemaphoreExW, CreateWaitableTimerExW" << std::endl;

    // Flag validation is only pinned down where winwrap is the one answering.
    const bool winwrap_answers = !SystemHas(L"kernel32.dll", "CreateEventExW");

    // --- Events: the two flags, in the combinations that tell them apart ---
    HANDLE event = ::CreateEventExW(nullptr, nullptr, 0, EVENT_ALL_ACCESS);
    CHECK(event != nullptr, L"CreateEventExW failed (" << ::GetLastError() << L")");
    if (event) {
      CHECK(!Signalled(event), L"an event created without INITIAL_SET was signalled");
      ::SetEvent(event);
      CHECK(Signalled(event), L"SetEvent did not signal the event");
      CHECK(!Signalled(event), L"an auto-reset event stayed signalled after a wait");
      ::CloseHandle(event);
    }

    event = ::CreateEventExW(nullptr, nullptr, CREATE_EVENT_INITIAL_SET, EVENT_ALL_ACCESS);
    CHECK(event != nullptr, L"CreateEventExW(INITIAL_SET) failed");
    if (event) {
      CHECK(Signalled(event), L"CREATE_EVENT_INITIAL_SET did not signal the event");
      CHECK(!Signalled(event), L"INITIAL_SET alone produced a manual-reset event");
      ::CloseHandle(event);
    }

    event = ::CreateEventExW(nullptr, nullptr, CREATE_EVENT_MANUAL_RESET | CREATE_EVENT_INITIAL_SET,
                             EVENT_ALL_ACCESS);
    CHECK(event != nullptr, L"CreateEventExW(MANUAL_RESET | INITIAL_SET) failed");
    if (event) {
      CHECK(Signalled(event) && Signalled(event),
            L"CREATE_EVENT_MANUAL_RESET did not keep the event signalled across a wait");
      ::ResetEvent(event);
      CHECK(!Signalled(event), L"ResetEvent did not clear a manual-reset event");
      ::CloseHandle(event);
    }

    if (winwrap_answers) {
      ::SetLastError(0);
      event = ::CreateEventExW(nullptr, nullptr, 0x80, EVENT_ALL_ACCESS);
      CHECK(event == nullptr && ::GetLastError() == ERROR_INVALID_PARAMETER,
            L"an unknown event flag was not refused with ERROR_INVALID_PARAMETER");
      if (event) {
        ::CloseHandle(event);
      }
    }

    // --- A named event: the second create opens the first ---
    wchar_t name[64] = {};
    ::wsprintfW(name, L"winwrap-test-event-%lu", ::GetCurrentProcessId());
    HANDLE first = ::CreateEventExW(nullptr, name, CREATE_EVENT_MANUAL_RESET, EVENT_ALL_ACCESS);
    CHECK(first != nullptr && ::GetLastError() != ERROR_ALREADY_EXISTS,
          L"creating a new named event failed or claimed it already existed");
    ::SetLastError(0);
    HANDLE second = ::CreateEventExW(nullptr, name, 0, EVENT_ALL_ACCESS);
    CHECK(second != nullptr && ::GetLastError() == ERROR_ALREADY_EXISTS,
          L"re-creating a named event did not report ERROR_ALREADY_EXISTS (" << ::GetLastError()
                                                                             << L")");
    if (first && second) {
      ::SetEvent(first);
      CHECK(Signalled(second), L"the two handles to one named event were different objects");
    }
    if (second) {
      ::CloseHandle(second);
    }
    if (first) {
      ::CloseHandle(first);
    }

    // --- A named event this caller may only wait on ---
    //
    // The descriptor grants Everyone SYNCHRONIZE and nothing else, so opening
    // it for all access is refused. The Vista function asked for SYNCHRONIZE
    // only and gets it; a shim that merely called CreateEventW would fail.
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (::ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:(A;;0x00100000;;;WD)", SDDL_REVISION_1, &descriptor, nullptr)) {
      SECURITY_ATTRIBUTES attributes = {sizeof(attributes), descriptor, FALSE};
      ::wsprintfW(name, L"winwrap-test-waitonly-%lu", ::GetCurrentProcessId());
      HANDLE guarded =
          ::CreateEventExW(&attributes, name, CREATE_EVENT_MANUAL_RESET | CREATE_EVENT_INITIAL_SET,
                           EVENT_ALL_ACCESS);
      CHECK(guarded != nullptr,
            L"creating the wait-only event failed (" << ::GetLastError() << L")");
      if (guarded) {
        ::SetLastError(0);
        HANDLE waiter = ::CreateEventExW(nullptr, name, 0, SYNCHRONIZE);
        CHECK(waiter != nullptr, L"an existing event could not be opened for SYNCHRONIZE alone ("
                                     << ::GetLastError() << L")");
        if (waiter) {
          CHECK(::GetLastError() == ERROR_ALREADY_EXISTS,
                L"opening the wait-only event did not report ERROR_ALREADY_EXISTS");
          CHECK(Signalled(waiter), L"the SYNCHRONIZE-only handle could not be waited on");
          ::CloseHandle(waiter);
        }
        ::CloseHandle(guarded);
      }
      ::LocalFree(descriptor);
    } else {
      std::wcout << L"    (no security descriptor, wait-only event not exercised)" << std::endl;
    }

    // --- Semaphores ---
    HANDLE semaphore = ::CreateSemaphoreExW(nullptr, 1, 2, nullptr, 0, SEMAPHORE_ALL_ACCESS);
    CHECK(semaphore != nullptr, L"CreateSemaphoreExW failed (" << ::GetLastError() << L")");
    if (semaphore) {
      CHECK(Signalled(semaphore), L"a semaphore with an initial count of 1 could not be taken");
      CHECK(!Signalled(semaphore), L"a semaphore with an initial count of 1 was taken twice");
      LONG previous = -1;
      CHECK(::ReleaseSemaphore(semaphore, 2, &previous) && previous == 0,
            L"releasing up to the maximum failed, or the previous count was " << previous);
      CHECK(!::ReleaseSemaphore(semaphore, 1, nullptr),
            L"a semaphore was released past its maximum count");
      ::CloseHandle(semaphore);
    }
    if (winwrap_answers) {
      ::SetLastError(0);
      semaphore = ::CreateSemaphoreExW(nullptr, 0, 1, nullptr, 1, SEMAPHORE_ALL_ACCESS);
      CHECK(semaphore == nullptr && ::GetLastError() == ERROR_INVALID_PARAMETER,
            L"a non-zero reserved semaphore flag was not refused");
      if (semaphore) {
        ::CloseHandle(semaphore);
      }
    }

    // --- Waitable timers: 10 ms, relative ---
    LARGE_INTEGER due = {};
    due.QuadPart      = -100000;

    HANDLE timer = ::CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    CHECK(timer != nullptr, L"CreateWaitableTimerExW failed (" << ::GetLastError() << L")");
    if (timer) {
      CHECK(!Signalled(timer), L"a timer that was never set was signalled");
      CHECK(::SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE),
            L"SetWaitableTimer failed");
      CHECK(Signalled(timer, 2000), L"the timer never fired");
      CHECK(!Signalled(timer), L"a synchronisation timer stayed signalled after a wait");
      ::CloseHandle(timer);
    }

    timer = ::CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_MANUAL_RESET,
                                     TIMER_ALL_ACCESS);
    CHECK(timer != nullptr, L"CreateWaitableTimerExW(MANUAL_RESET) failed");
    if (timer) {
      CHECK(::SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE),
            L"SetWaitableTimer failed on the manual-reset timer");
      CHECK(Signalled(timer, 2000) && Signalled(timer),
            L"a manual-reset timer did not stay signalled across a wait");
      ::CloseHandle(timer);
    }

    // The high-resolution flag, 0x2, is Windows 10 1803's. winwrap refuses it
    // as every earlier Windows does; a system that has it is simply reported.
    ::SetLastError(0);
    timer = ::CreateWaitableTimerExW(nullptr, nullptr, 0x00000002, TIMER_ALL_ACCESS);
    if (winwrap_answers) {
      CHECK(timer == nullptr && ::GetLastError() == ERROR_INVALID_PARAMETER,
            L"the high-resolution timer flag was not refused with ERROR_INVALID_PARAMETER");
    } else {
      std::wcout << L"    (high-resolution timers: " << (timer ? L"supported" : L"not supported")
                 << L" by this system)" << std::endl;
    }
    if (timer) {
      ::CloseHandle(timer);
    }

    // --- The access mask is a limit, not a suggestion ---
    //
    // True of the system's function and, by duplicating the handle down, of
    // winwrap's; so this is asserted either way.
    event = ::CreateEventExW(nullptr, nullptr, CREATE_EVENT_INITIAL_SET, SYNCHRONIZE);
    CHECK(event != nullptr, L"CreateEventExW(SYNCHRONIZE) failed (" << ::GetLastError() << L")");
    if (event) {
      CHECK(Signalled(event), L"a SYNCHRONIZE-only event could not be waited on");
      ::SetLastError(0);
      CHECK(!::SetEvent(event) && ::GetLastError() == ERROR_ACCESS_DENIED,
            L"a handle created with SYNCHRONIZE alone was able to SetEvent");
      ::CloseHandle(event);
    }

    // Generic rights have to be mapped onto the event's own, not dropped.
    event = ::CreateEventExW(nullptr, nullptr, 0, GENERIC_ALL);
    CHECK(event != nullptr, L"CreateEventExW(GENERIC_ALL) failed (" << ::GetLastError() << L")");
    if (event) {
      CHECK(::SetEvent(event) && Signalled(event),
            L"a GENERIC_ALL event handle could not be set and waited on");
      ::CloseHandle(event);
    }

    event = ::CreateEventExW(nullptr, nullptr, 0, MAXIMUM_ALLOWED);
    CHECK(event != nullptr,
          L"CreateEventExW(MAXIMUM_ALLOWED) failed (" << ::GetLastError() << L")");
    if (event) {
      CHECK(::SetEvent(event) && Signalled(event),
            L"a MAXIMUM_ALLOWED event handle could not be set and waited on");
      ::CloseHandle(event);
    }

    // Narrowing must not lose the "it was already there" report.
    ::wsprintfW(name, L"winwrap-test-narrow-%lu", ::GetCurrentProcessId());
    first = ::CreateEventExW(nullptr, name, 0, EVENT_MODIFY_STATE);
    CHECK(first != nullptr && ::GetLastError() != ERROR_ALREADY_EXISTS,
          L"creating a named event with EVENT_MODIFY_STATE failed");
    ::SetLastError(0);
    second = ::CreateEventExW(nullptr, name, 0, SYNCHRONIZE);
    CHECK(second != nullptr && ::GetLastError() == ERROR_ALREADY_EXISTS,
          L"re-creating a named event with a narrow mask lost ERROR_ALREADY_EXISTS ("
              << ::GetLastError() << L")");
    if (first && second) {
      CHECK(::SetEvent(first) && Signalled(second),
            L"the narrowed handles to one named event did not each keep their own right");
      CHECK(!::SetEvent(second), L"the SYNCHRONIZE-only handle to a named event could set it");
    }
    if (second) {
      ::CloseHandle(second);
    }
    if (first) {
      ::CloseHandle(first);
    }

    semaphore = ::CreateSemaphoreExW(nullptr, 1, 1, nullptr, 0, SYNCHRONIZE);
    CHECK(semaphore != nullptr, L"CreateSemaphoreExW(SYNCHRONIZE) failed");
    if (semaphore) {
      CHECK(Signalled(semaphore), L"a SYNCHRONIZE-only semaphore could not be taken");
      CHECK(!::ReleaseSemaphore(semaphore, 1, nullptr),
            L"a handle created with SYNCHRONIZE alone was able to ReleaseSemaphore");
      ::CloseHandle(semaphore);
    }

    timer = ::CreateWaitableTimerExW(nullptr, nullptr, 0, SYNCHRONIZE);
    CHECK(timer != nullptr, L"CreateWaitableTimerExW(SYNCHRONIZE) failed");
    if (timer) {
      CHECK(!::SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE),
            L"a handle created with SYNCHRONIZE alone was able to SetWaitableTimer");
      ::CloseHandle(timer);
    }

    // What V8's PreciseSleepTimer asks for, minus the high-resolution flag.
    timer = ::CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_MODIFY_STATE | SYNCHRONIZE);
    CHECK(timer != nullptr, L"CreateWaitableTimerExW(TIMER_MODIFY_STATE | SYNCHRONIZE) failed");
    if (timer) {
      CHECK(::SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE) && Signalled(timer, 2000),
            L"a timer with exactly the rights to set and wait could not do both");
      ::CloseHandle(timer);
    }
  }

  // --- The last of node's XP imports ------------------------------------------

  DWORD WINAPI FlushCaller(LPVOID) {
    for (int i = 0; i < 50; ++i) {
      ::FlushProcessWriteBuffers();
    }
    return 0;
  }

  // Burns roughly `milliseconds` of this thread's processor time, by the
  // thread's own accounting rather than the wall clock, so the amount is the
  // same however busy the machine is.
  ULONGLONG ThreadProcessorTime() {
    FILETIME creation, exit, kernel, user;
    if (!::GetThreadTimes(::GetCurrentThread(), &creation, &exit, &kernel, &user)) {
      return 0;
    }
    return ((static_cast<ULONGLONG>(kernel.dwHighDateTime) << 32) | kernel.dwLowDateTime) +
           ((static_cast<ULONGLONG>(user.dwHighDateTime) << 32) | user.dwLowDateTime);
  }

  void BurnProcessorTime(DWORD milliseconds) {
    const ULONGLONG target = static_cast<ULONGLONG>(milliseconds) * 10000;
    const ULONGLONG start  = ThreadProcessorTime();
    const DWORD deadline   = ::GetTickCount() + 30000; // In case the accounting never moves.
    volatile unsigned sink = 0;
    while (ThreadProcessorTime() - start < target &&
           static_cast<LONG>(deadline - ::GetTickCount()) > 0) {
      for (unsigned i = 0; i < 1000000; ++i) {
        sink = sink + i;
      }
    }
  }

  void TestFlushAndCycleTime() {
    std::wcout << L"  FlushProcessWriteBuffers, QueryThreadCycleTime" << std::endl;

    // There is no observing a store buffer from here. What can be shown is
    // that the call returns, repeatedly, and that many threads making it at
    // once neither deadlock nor fault -- the fallback changes a page's
    // protection and writes to it, which is exactly what would fault if its
    // lock were wrong.
    ::FlushProcessWriteBuffers();
    ::FlushProcessWriteBuffers();
    RunThreads(FlushCaller, kThreads);

    ULONG64 before = 0;
    ::SetLastError(0);
    if (!::QueryThreadCycleTime(::GetCurrentThread(), &before) &&
        ::GetLastError() == ERROR_CALL_NOT_IMPLEMENTED) {
      // Wine exports the function and implements none of it. Nothing of
      // winwrap's is involved, the export being there, so there is nothing
      // here to test.
      std::wcout << L"    (QueryThreadCycleTime is a stub on this system, not exercised)"
                 << std::endl;
      return;
    }
    CHECK(::QueryThreadCycleTime(::GetCurrentThread(), &before),
          L"QueryThreadCycleTime failed (" << ::GetLastError() << L")");
    BurnProcessorTime(200);
    ULONG64 after = 0;
    CHECK(::QueryThreadCycleTime(::GetCurrentThread(), &after),
          L"the second QueryThreadCycleTime failed (" << ::GetLastError() << L")");
    CHECK(after > before, L"200 ms of processor time did not advance the cycle count ("
                              << before << L" -> " << after << L")");

    // Cycles, not time: 200 ms at even 100 MHz is twenty million. This is
    // what tells a count scaled by the processor's rate from one left in
    // 100 ns units, which would show two million.
    CHECK(after - before >= 20000000ULL,
          L"200 ms of processor time came to only " << (after - before) << L" cycles");
    std::wcout << L"    (200 ms of processor time: " << (after - before) << L" cycles)"
               << std::endl;

    ULONG64 untouched = 12345;
    CHECK(!::QueryThreadCycleTime(nullptr, &untouched),
          L"QueryThreadCycleTime accepted a null thread handle");
  }

  void TestDynamicTimeZone() {
    std::wcout << L"  GetDynamicTimeZoneInformation" << std::endl;

    TIME_ZONE_INFORMATION plain = {};
    const DWORD plain_result    = ::GetTimeZoneInformation(&plain);

    DYNAMIC_TIME_ZONE_INFORMATION dynamic;
    memset(&dynamic, 0xCC, sizeof(dynamic));
    const DWORD result = ::GetDynamicTimeZoneInformation(&dynamic);

    CHECK(result != TIME_ZONE_ID_INVALID,
          L"GetDynamicTimeZoneInformation failed (" << ::GetLastError() << L")");
    if (result == TIME_ZONE_ID_INVALID) {
      return;
    }
    CHECK(result == plain_result, L"GetDynamicTimeZoneInformation returned "
                                      << result << L" where GetTimeZoneInformation returned "
                                      << plain_result);
    CHECK(dynamic.Bias == plain.Bias && dynamic.StandardBias == plain.StandardBias &&
              dynamic.DaylightBias == plain.DaylightBias,
          L"the dynamic and plain time zone information disagree on a bias");
    CHECK(memcmp(&dynamic.StandardDate, &plain.StandardDate, sizeof(SYSTEMTIME)) == 0 &&
              memcmp(&dynamic.DaylightDate, &plain.DaylightDate, sizeof(SYSTEMTIME)) == 0,
          L"the dynamic and plain time zone information disagree on a transition date");

    // The key name must be a terminated string whatever else it is; the
    // buffer went in full of 0xCC.
    bool terminated = false;
    for (const wchar_t character : dynamic.TimeZoneKeyName) {
      if (character == L'\0') {
        terminated = true;
        break;
      }
    }
    CHECK(terminated, L"TimeZoneKeyName was not terminated");
    if (!terminated) {
      return;
    }
    CHECK(dynamic.DynamicDaylightTimeDisabled == 0 || dynamic.DynamicDaylightTimeDisabled == 1,
          L"DynamicDaylightTimeDisabled was neither 0 nor 1");

    std::wcout << L"    (zone key: \""
               << (dynamic.TimeZoneKeyName[0] ? dynamic.TimeZoneKeyName : L"<none found>")
               << L"\", automatic daylight time "
               << (dynamic.DynamicDaylightTimeDisabled ? L"off" : L"on") << L")" << std::endl;

    // A name that was found has to be the name of a real zone.
    if (dynamic.TimeZoneKeyName[0] != L'\0') {
      wchar_t path[256] = {};
      ::wsprintfW(path, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Time Zones\\%s",
                  dynamic.TimeZoneKeyName);
      HKEY key = nullptr;
      // KEY_WOW64_64KEY, as the shim's search uses: the system's own list,
      // not a 32-bit process's private view of it.
      const LONG status =
          ::RegOpenKeyExW(HKEY_LOCAL_MACHINE, path, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &key);
      CHECK(status == ERROR_SUCCESS, L"TimeZoneKeyName names no key under Time Zones");
      if (status == ERROR_SUCCESS) {
        ::RegCloseKey(key);
      }
    }
  }

  void TestKnownFolderPath() {
    std::wcout << L"  SHGetKnownFolderPath" << std::endl;

    const bool winwrap_answers = !SystemHas(L"shell32.dll", "SHGetKnownFolderPath");

    // Written out, as libuv does, rather than taken from knownfolders.h: the
    // FOLDERID_* objects live in uuid.lib, which this test does not link.
    static const GUID kLocalAppData = {
        0xF1B32785, 0x6FBA, 0x4FCF, {0x9D, 0x55, 0x7B, 0x8E, 0x7F, 0x15, 0x70, 0x91}};
    static const GUID kRoamingAppData = {
        0x3EB685DB, 0x65F9, 0x4CF6, {0xA0, 0x3A, 0xE3, 0xEF, 0x65, 0x72, 0x9F, 0x3D}};
    static const GUID kWindows = {
        0xF38BF404, 0x1D43, 0x42F2, {0x93, 0x05, 0x67, 0xDE, 0x0B, 0x28, 0xFC, 0x23}};
#if !defined(_WIN64)
    static const GUID kProgramFiles = {
        0x905E63B6, 0xC1BF, 0x494E, {0xB2, 0x9C, 0x65, 0xB7, 0x32, 0xD3, 0xD2, 0x1A}};
#endif
    static const GUID kProgramFilesX86 = {
        0x7C5A40EF, 0xA0FB, 0x4BFC, {0x87, 0x4A, 0xC0, 0xF2, 0xE0, 0xB9, 0xFA, 0x8E}};
    static const GUID kSystemX86 = {
        0xD65231B0, 0xB2F1, 0x4857, {0xA4, 0xCE, 0xA8, 0xE7, 0xC6, 0xEA, 0x7D, 0x27}};
    static const GUID kNoSuchFolder = {
        0x12345678, 0x1234, 0x1234, {0x12, 0x34, 0x12, 0x34, 0x12, 0x34, 0x12, 0x34}};

    // Each known folder must be the folder its CSIDL has always named.
    const struct {
      const GUID* id;
      int csidl;
      const wchar_t* label;
    } folders[] = {
        {&kLocalAppData, CSIDL_LOCAL_APPDATA, L"LocalAppData"},
        {&kRoamingAppData, CSIDL_APPDATA, L"RoamingAppData"},
        {&kWindows, CSIDL_WINDOWS, L"Windows"},
    };
    for (const auto& folder : folders) {
      PWSTR path           = nullptr;
      const HRESULT result = ::SHGetKnownFolderPath(*folder.id, 0, nullptr, &path);
      CHECK(result == S_OK && path != nullptr, L"SHGetKnownFolderPath("
                                                   << folder.label << L") failed with 0x"
                                                   << std::hex << result << std::dec);
      if (result == S_OK && path) {
        wchar_t expected[MAX_PATH] = {};
        if (SUCCEEDED(
                ::SHGetFolderPathW(nullptr, folder.csidl, nullptr, SHGFP_TYPE_CURRENT, expected))) {
          CHECK(::lstrcmpiW(path, expected) == 0, folder.label << L" is \"" << path
                                                               << L"\" but its CSIDL says \""
                                                               << expected << L"\"");
        }
        if (folder.id == &kLocalAppData) {
          std::wcout << L"    (LocalAppData: " << path << L")" << std::endl;
        }
      }
      ::CoTaskMemFree(path);
    }

    // The X86 folders exist on every Windows, 32-bit ones included, where
    // they are simply the only Program Files and system directory there are.
    // Not compared against their CSIDLs, which is the point: on 32-bit XP
    // those CSIDLs may not answer, and the shim has to cope.
    PWSTR program_files_x86 = nullptr;
    HRESULT x86_result = ::SHGetKnownFolderPath(kProgramFilesX86, 0, nullptr, &program_files_x86);
    CHECK(x86_result == S_OK && program_files_x86 && program_files_x86[0] != L'\0',
          L"SHGetKnownFolderPath(ProgramFilesX86) failed with 0x" << std::hex << x86_result
                                                                  << std::dec);
#if !defined(_WIN64)
    // To a 32-bit process, on either kind of Windows, it is Program Files.
    PWSTR program_files = nullptr;
    if (program_files_x86 &&
        ::SHGetKnownFolderPath(kProgramFiles, 0, nullptr, &program_files) == S_OK) {
      CHECK(::lstrcmpiW(program_files_x86, program_files) == 0,
            L"ProgramFilesX86 is \"" << program_files_x86 << L"\" but ProgramFiles is \""
                                     << program_files << L"\"");
    }
    ::CoTaskMemFree(program_files);
#endif
    ::CoTaskMemFree(program_files_x86);

    PWSTR system_x86 = nullptr;
    x86_result       = ::SHGetKnownFolderPath(kSystemX86, 0, nullptr, &system_x86);
    CHECK(x86_result == S_OK && system_x86 && system_x86[0] != L'\0',
          L"SHGetKnownFolderPath(SystemX86) failed with 0x" << std::hex << x86_result << std::dec);
    ::CoTaskMemFree(system_x86);

    // An ID no system has. The out parameter must come back null, because
    // callers free it without looking -- libuv's does.
    PWSTR path     = reinterpret_cast<PWSTR>(static_cast<ULONG_PTR>(0x1));
    HRESULT result = ::SHGetKnownFolderPath(kNoSuchFolder, 0, nullptr, &path);
    CHECK(FAILED(result), L"SHGetKnownFolderPath succeeded for a folder ID that does not exist");
    CHECK(path == nullptr, L"a failed SHGetKnownFolderPath left the out parameter set");
    // Printed either way. The documentation says E_INVALIDARG for an ID the
    // system lacks and winwrap answers ERROR_FILE_NOT_FOUND, on the strength
    // of what Windows has been seen to do; this line is how to find out.
    std::wcout << L"    (unknown folder ID: 0x" << std::hex << static_cast<unsigned long>(result)
               << std::dec << (winwrap_answers ? L" from winwrap)" : L" from the system)")
               << std::endl;
    if (winwrap_answers) {
      CHECK(result == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND),
            L"an unknown folder ID gave 0x" << std::hex << result << std::dec);

      // KF_FLAG_DEFAULT_PATH takes the other SHGetFolderPathW mode.
      path   = nullptr;
      result = ::SHGetKnownFolderPath(kWindows, 0x00000400, nullptr, &path);
      CHECK(result == S_OK && path != nullptr,
            L"KF_FLAG_DEFAULT_PATH failed with 0x" << std::hex << result << std::dec);
      ::CoTaskMemFree(path);

      // KF_FLAG_ALIAS_ONLY has no CSIDL form.
      path   = reinterpret_cast<PWSTR>(static_cast<ULONG_PTR>(0x1));
      result = ::SHGetKnownFolderPath(kWindows, 0x80000000, nullptr, &path);
      CHECK(result == E_INVALIDARG && path == nullptr,
            L"KF_FLAG_ALIAS_ONLY was not refused cleanly (0x" << std::hex << result << std::dec
                                                              << L")");
    }
  }

  // --- Network interfaces -----------------------------------------------------

  // MIB_IFROW and MIB_IFTABLE, written out for the reason the declarations at
  // the top of this file are: iphlpapi.h cannot be included here.
  struct InterfaceRow {
    WCHAR wszName[256];
    DWORD dwIndex;
    DWORD dwType;
    DWORD dwMtu;
    DWORD dwSpeed;
    DWORD dwPhysAddrLen;
    UCHAR bPhysAddr[8];
    DWORD dwAdminStatus;
    DWORD dwOperStatus;
    DWORD dwLastChange;
    DWORD dwCounters[12]; // dwInOctets through dwOutQLen; not read.
    DWORD dwDescrLen;
    UCHAR bDescr[256];
  };
  static_assert(sizeof(InterfaceRow) == 860, "InterfaceRow does not match MIB_IFROW");

  struct InterfaceTable {
    DWORD dwNumEntries;
    InterfaceRow table[1];
  };

  void TestNetworkInterfaces() {
    std::wcout << L"  ConvertInterfaceIndexToLuid, ConvertInterfaceLuidToNameW" << std::endl;

    // Loaded rather than linked, so that neither the Makefile nor the GN and
    // GYP tests need iphlpapi.lib for one call.
    HMODULE iphlpapi = ::LoadLibraryW(L"iphlpapi.dll");
    CHECK(iphlpapi != nullptr, L"iphlpapi.dll could not be loaded");
    if (!iphlpapi) {
      return;
    }
    const bool winwrap_answers = !::GetProcAddress(iphlpapi, "ConvertInterfaceIndexToLuid");

    using GetIfTableFn      = DWORD(WINAPI*)(InterfaceTable*, PULONG, BOOL);
    const auto get_if_table = reinterpret_cast<GetIfTableFn>(
        reinterpret_cast<void*>(::GetProcAddress(iphlpapi, "GetIfTable")));
    CHECK(get_if_table != nullptr, L"iphlpapi.dll has no GetIfTable");
    if (!get_if_table) {
      return;
    }

    ULONG size = 0;
    get_if_table(nullptr, &size, FALSE);
    std::vector<BYTE> storage(size + sizeof(InterfaceTable));
    size                  = static_cast<ULONG>(storage.size());
    InterfaceTable* table = reinterpret_cast<InterfaceTable*>(storage.data());
    const DWORD status    = get_if_table(table, &size, FALSE);
    CHECK(status == NO_ERROR, L"GetIfTable failed with " << status);
    if (status != NO_ERROR) {
      return;
    }
    if (table->dwNumEntries == 0) {
      std::wcout << L"    (no network interfaces, nothing to convert)" << std::endl;
    }

    for (DWORD i = 0; i < table->dwNumEntries; ++i) {
      const InterfaceRow& row = table->table[i];

      NET_LUID luid;
      luid.Value         = ~0ULL;
      const DWORD result = ::ConvertInterfaceIndexToLuid(row.dwIndex, &luid);
      CHECK(result == NO_ERROR,
            L"ConvertInterfaceIndexToLuid(" << row.dwIndex << L") failed with " << result);
      if (result != NO_ERROR) {
        continue;
      }
      CHECK(luid.Info.IfType == row.dwType, L"interface " << row.dwIndex << L" has type "
                                                          << row.dwType << L" but its LUID says "
                                                          << static_cast<DWORD>(luid.Info.IfType));

      wchar_t name[64]        = {};
      const DWORD name_result = ::ConvertInterfaceLuidToNameW(&luid, name, ARRAYSIZE(name));
      CHECK(name_result == NO_ERROR && name[0] != L'\0', L"ConvertInterfaceLuidToNameW failed with "
                                                             << name_result << L" for interface "
                                                             << row.dwIndex);
      if (name_result != NO_ERROR) {
        continue;
      }
      std::wcout << L"    (interface " << row.dwIndex << L", type " << row.dwType << L": " << name
                 << L")" << std::endl;

      // "<type>_<number>" on every Windows, with the well-known types named.
      const wchar_t* separator = wcschr(name, L'_');
      CHECK(separator != nullptr && separator[1] >= L'0' && separator[1] <= L'9',
            L"\"" << name << L"\" is not a type, an underscore and a number");
      if (row.dwType == 24) { // IF_TYPE_SOFTWARE_LOOPBACK
        CHECK(wcsncmp(name, L"loopback_", 9) == 0,
              L"the loopback interface is called \"" << name << L"\"");
      }
      if (row.dwType == 6) { // IF_TYPE_ETHERNET_CSMACD
        CHECK(wcsncmp(name, L"ethernet_", 9) == 0,
              L"an Ethernet interface is called \"" << name << L"\"");
      }

      // A buffer that cannot hold the name has to be refused, not overrun.
      wchar_t tiny[2] = {L'#', L'#'};
      CHECK(::ConvertInterfaceLuidToNameW(&luid, tiny, 1) != NO_ERROR,
            L"a one-character buffer was reported as holding \"" << name << L"\"");
      CHECK(tiny[1] == L'#', L"a one-character buffer was written past its end");
      if (winwrap_answers) {
        CHECK(tiny[0] == L'\0', L"a refused buffer was left holding an unterminated fragment");
      }
    }

    // An index nothing has.
    NET_LUID luid;
    luid.Value         = ~0ULL;
    const DWORD result = ::ConvertInterfaceIndexToLuid(0x00FFFFF0, &luid);
    CHECK(result != NO_ERROR, L"ConvertInterfaceIndexToLuid accepted an index no interface has");
    if (winwrap_answers) {
      CHECK(result == ERROR_FILE_NOT_FOUND, L"an unknown interface index gave " << result);
      CHECK(luid.Value == 0, L"a failed conversion did not zero the LUID");

      // A type with no name of its own is spelled out by number.
      NET_LUID odd;
      odd.Value             = 0;
      odd.Info.IfType       = 200;
      odd.Info.NetLuidIndex = 7;
      wchar_t name[64]      = {};
      CHECK(::ConvertInterfaceLuidToNameW(&odd, name, ARRAYSIZE(name)) == NO_ERROR &&
                wcscmp(name, L"iftype200_7") == 0,
            L"an unnamed interface type was rendered as \"" << name << L"\"");

      // Exactly enough room, and one short of it.
      wchar_t exact[12] = {};
      CHECK(::ConvertInterfaceLuidToNameW(&odd, exact, 12) == NO_ERROR,
            L"a buffer of exactly the right size was refused");
      CHECK(::ConvertInterfaceLuidToNameW(&odd, exact, 11) == ERROR_NOT_ENOUGH_MEMORY,
            L"a buffer one character short was not refused with ERROR_NOT_ENOUGH_MEMORY");
      CHECK(exact[0] == L'\0', L"a buffer one character short was left unterminated");

      // An index too wide for the LUID's 24-bit field. No interface has one
      // to convert, so the LUID is laid out as the conversion would: top byte
      // in Reserved. The name has to carry all 32 bits, 0x12ABCDEF.
      NET_LUID wide;
      wide.Value             = 0;
      wide.Info.IfType       = 6;
      wide.Info.Reserved     = 0x12;
      wide.Info.NetLuidIndex = 0xABCDEF;
      CHECK(::ConvertInterfaceLuidToNameW(&wide, name, ARRAYSIZE(name)) == NO_ERROR &&
                wcscmp(name, L"ethernet_313249263") == 0,
            L"an index above 24 bits was rendered as \"" << name << L"\"");
    }
    ::FreeLibrary(iphlpapi);
  }

  // --- Symbol search path -----------------------------------------------------

  void TestSymbolSearchPath() {
    std::wcout << L"  SymGetSearchPathW, SymSetSearchPathW" << std::endl;

    // By bare name, which is how a program that did not ship its own would
    // get it, and is the dbghelp winwrap will then find already loaded.
    HMODULE dbghelp = ::LoadLibraryW(L"dbghelp.dll");
    if (!dbghelp) {
      std::wcout << L"    (no dbghelp.dll on this system, not exercised)" << std::endl;
      return;
    }
    const bool winwrap_answers = !::GetProcAddress(dbghelp, "SymSetSearchPathW");

    using SymInitializeFn = BOOL(WINAPI*)(HANDLE, PCSTR, BOOL);
    using SymCleanupFn    = BOOL(WINAPI*)(HANDLE);
    const auto initialize = reinterpret_cast<SymInitializeFn>(
        reinterpret_cast<void*>(::GetProcAddress(dbghelp, "SymInitialize")));
    const auto cleanup = reinterpret_cast<SymCleanupFn>(
        reinterpret_cast<void*>(::GetProcAddress(dbghelp, "SymCleanup")));
    CHECK(initialize && cleanup, L"dbghelp.dll has no SymInitialize or SymCleanup");
    if (!initialize || !cleanup) {
      ::FreeLibrary(dbghelp);
      return;
    }

    // A search path belongs to a symbol session, so there has to be one.
    // FALSE: do not go and load symbols for every module in the process.
    const HANDLE process = ::GetCurrentProcess();
    if (!initialize(process, nullptr, FALSE)) {
      std::wcout << L"    (SymInitialize failed with " << ::GetLastError() << L", not exercised)"
                 << std::endl;
      ::FreeLibrary(dbghelp);
      return;
    }

    wchar_t path[1024] = {};
    CHECK(::SymGetSearchPathW(process, path, ARRAYSIZE(path)),
          L"SymGetSearchPathW failed (" << ::GetLastError() << L")");
    std::wcout << L"    (default path: " << path << L"; "
               << (winwrap_answers ? L"winwrap, over the ANSI functions)"
                                   : L"this dbghelp's own function)")
               << std::endl;

    // What V8 does: read it, append a directory, write it back.
    const wchar_t kWanted[] = L"C:\\winwrap-test-symbols;C:\\winwrap-test-second";
    CHECK(::SymSetSearchPathW(process, kWanted),
          L"SymSetSearchPathW failed (" << ::GetLastError() << L")");
    path[0] = L'\0';
    CHECK(::SymGetSearchPathW(process, path, ARRAYSIZE(path)),
          L"SymGetSearchPathW failed after a set (" << ::GetLastError() << L")");
    CHECK(::lstrcmpiW(path, kWanted) == 0, L"the search path read back as \"" << path << L"\"");

    // Null puts the default back, and is not an error.
    CHECK(::SymSetSearchPathW(process, nullptr), L"SymSetSearchPathW(null) failed");
    path[0] = L'#';
    CHECK(::SymGetSearchPathW(process, path, ARRAYSIZE(path)) && ::lstrcmpiW(path, kWanted) != 0,
          L"a null search path did not replace the one that was set");

    // A buffer too small for the path. dbghelp's own wide function, on Vista,
    // 7 and 8, reports success and leaves an empty string -- found by
    // printing what it did, which this still does -- and winwrap's does the
    // same over the ANSI one, so that is asserted where winwrap answers.
    CHECK(::SymSetSearchPathW(process, kWanted), L"SymSetSearchPathW failed the second time");
    wchar_t cramped[8] = {L'#', L'#', L'#', L'#', L'#', L'#', L'#', L'#'};
    ::SetLastError(0);
    const BOOL cramped_ok     = ::SymGetSearchPathW(process, cramped, 4);
    const DWORD cramped_error = ::GetLastError();
    CHECK(cramped[4] == L'#', L"a four-character buffer was written past its end");
    if (winwrap_answers) {
      CHECK(cramped_ok && cramped[0] == L'\0',
            L"a four-character buffer did not come back empty with success, as dbghelp's own "
            L"does (returned "
                << cramped_ok << L", error " << cramped_error << L")");
      CHECK(!::SymGetSearchPathW(process, nullptr, 16),
            L"SymGetSearchPathW accepted a null buffer");
    } else {
      cramped[3] = L'\0'; // In case it filled all four and terminated nothing.
      std::wcout << L"    (a 4-character buffer: this dbghelp returned "
                 << (cramped_ok ? L"TRUE" : L"FALSE") << L", last error " << cramped_error
                 << L", and left \"" << cramped << L"\")" << std::endl;
    }

    // The library is released here, as a program is entitled to do, and the
    // pair is then called again. winwrap keeps its own reference to the
    // dbghelp it resolved against, so this must fail cleanly -- the session
    // is gone -- or succeed, and must not fault.
    cleanup(process);
    ::FreeLibrary(dbghelp);
    wchar_t after[64] = {};
    ::SymGetSearchPathW(process, after, ARRAYSIZE(after));
    ::SymSetSearchPathW(process, L"C:\\winwrap-test-after-unload");
  }

  // --- The precise clock, and a process's own name ---------------------------

  ULONGLONG AsTicks(const FILETIME& time) {
    return (static_cast<ULONGLONG>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
  }

  void TestPreciseSystemTime() {
    std::wcout << L"  GetSystemTimePreciseAsFileTime" << std::endl;

    // Bracketed by the ordinary clock. The precise one reads the same clock
    // at a finer grain, so it can run ahead of the reading before it by up to
    // one tick, never behind it, and never ahead of a reading taken after by
    // more than that. 50 ms is three ticks: room for a slow machine, far too
    // little to hide a value in the wrong units or from the wrong epoch.
    FILETIME before = {}, precise = {}, after = {};
    ::GetSystemTimeAsFileTime(&before);
    ::GetSystemTimePreciseAsFileTime(&precise);
    ::GetSystemTimeAsFileTime(&after);

    constexpr ULONGLONG kSlack = 50 * 10000; // 50 ms in 100 ns units.
    CHECK(AsTicks(precise) + kSlack >= AsTicks(before),
          L"the precise time is behind the system time read before it");
    CHECK(AsTicks(precise) <= AsTicks(after) + kSlack,
          L"the precise time is ahead of the system time read after it");

    // A second reading a moment later is not far behind the first. Not
    // "never behind": the real precise clock is steered while the system
    // synchronises its time and can step back a little, which is the clock
    // working rather than this failing.
    FILETIME second = {};
    ::GetSystemTimePreciseAsFileTime(&second);
    CHECK(AsTicks(second) + kSlack >= AsTicks(precise),
          L"the precise time went backwards by more than 50 ms");

    std::wcout << (SystemHas(L"kernel32.dll", "GetSystemTimePreciseAsFileTime")
                       ? L"    forwarded to the system's own precise clock"
                       : L"    no interpolated clock here; winwrap answered at tick resolution")
               << std::endl;
  }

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
  bool SameFile(const wchar_t* left, const wchar_t* right) {
    if (::lstrcmpiW(left, right) == 0) {
      return true;
    }
    const DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    HANDLE a          = ::CreateFileW(left, 0, share, nullptr, OPEN_EXISTING, 0, nullptr);
    HANDLE b          = ::CreateFileW(right, 0, share, nullptr, OPEN_EXISTING, 0, nullptr);
    bool same         = false;
    BY_HANDLE_FILE_INFORMATION ia = {}, ib = {};
    if (a != INVALID_HANDLE_VALUE && b != INVALID_HANDLE_VALUE &&
        ::GetFileInformationByHandle(a, &ia) && ::GetFileInformationByHandle(b, &ib)) {
      const bool indexed = (ia.nFileIndexHigh | ia.nFileIndexLow) != 0 &&
                           (ib.nFileIndexHigh | ib.nFileIndexLow) != 0;
      if (indexed) {
        same = ia.dwVolumeSerialNumber == ib.dwVolumeSerialNumber &&
               ia.nFileIndexHigh == ib.nFileIndexHigh && ia.nFileIndexLow == ib.nFileIndexLow;
      } else {
        const wchar_t* leaf_a = wcsrchr(left, L'\\');
        const wchar_t* leaf_b = wcsrchr(right, L'\\');
        same = leaf_a && leaf_b && ::lstrcmpiW(leaf_a, leaf_b) == 0 &&
               ia.nFileSizeHigh == ib.nFileSizeHigh && ia.nFileSizeLow == ib.nFileSizeLow &&
               ::CompareFileTime(&ia.ftLastWriteTime, &ib.ftLastWriteTime) == 0;
      }
    }
    if (a != INVALID_HANDLE_VALUE) {
      ::CloseHandle(a);
    }
    if (b != INVALID_HANDLE_VALUE) {
      ::CloseHandle(b);
    }
    return same;
  }

  void TestProcessImageName() {
    std::wcout << L"  QueryFullProcessImageNameW" << std::endl;

    const bool winwrap_answers = !SystemHas(L"kernel32.dll", "QueryFullProcessImageNameW");

    // This process, which is the one whose path is known another way. The
    // two are compared as files rather than as strings: started by an 8.3
    // name, or from a mapped network drive, a program is remembered under one
    // spelling by the loader and another by the kernel. See SameFile.
    wchar_t expected[MAX_PATH] = {};
    ::GetModuleFileNameW(nullptr, expected, ARRAYSIZE(expected));

    wchar_t name[1024] = {};
    DWORD size         = ARRAYSIZE(name);
    CHECK(::QueryFullProcessImageNameW(::GetCurrentProcess(), 0, name, &size),
          L"QueryFullProcessImageNameW failed (" << ::GetLastError() << L")");
    CHECK(size == wcslen(name), L"the reported length is " << size << L" but the name is "
                                                           << wcslen(name) << L" characters");
    CHECK(SameFile(name, expected),
          L"this process is \"" << expected << L"\" but was named \"" << name << L"\"");
    std::wcout << L"    (" << name << L")" << std::endl;

    // Through a real handle, opened with the least XP will accept.
    HANDLE self = ::OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, ::GetCurrentProcessId());
    CHECK(self != nullptr, L"could not open this process for query");
    if (self) {
      wchar_t again[1024] = {};
      size                = ARRAYSIZE(again);
      ::SetLastError(0);
      const BOOL named        = ::QueryFullProcessImageNameW(self, 0, again, &size);
      const DWORD named_error = ::GetLastError();
      if (!named && winwrap_answers) {
        // winwrap's documented limit, and where it shows: run from a volume
        // no drive mapping accounts for -- a share with no letter mapped
        // through its redirector, a folder-mounted volume -- the fallback
        // reads the path from the process's memory, and this handle was
        // opened without the right to. Not a failure of the shim, so reported
        // and not counted.
        std::wcout << L"    (a PROCESS_QUERY_INFORMATION handle was refused with " << named_error
                   << L"; expected when no drive mapping accounts for this volume)" << std::endl;
      } else {
        CHECK(named && ::lstrcmpiW(again, name) == 0, L"a PROCESS_QUERY_INFORMATION handle gave \""
                                                          << again << L"\" (" << named_error
                                                          << L")");
      }
      ::CloseHandle(self);
    }

    // The native form: the same file as the kernel names it, by device.
    wchar_t native[1024] = {};
    size                 = ARRAYSIZE(native);
    CHECK(::QueryFullProcessImageNameW(::GetCurrentProcess(), 1 /* PROCESS_NAME_NATIVE */, native,
                                       &size) &&
              native[0] == L'\\' && size == wcslen(native),
          L"the native name came back as \"" << native << L"\" (" << ::GetLastError() << L")");
    std::wcout << L"    (" << native << L")" << std::endl;

    // A buffer that cannot hold it, and the size in characters that exactly
    // can: the name and its terminator.
    wchar_t cramped[8] = {};
    size               = ARRAYSIZE(cramped);
    ::SetLastError(0);
    CHECK(!::QueryFullProcessImageNameW(::GetCurrentProcess(), 0, cramped, &size) &&
              ::GetLastError() == ERROR_INSUFFICIENT_BUFFER,
          L"an eight-character buffer was not refused with ERROR_INSUFFICIENT_BUFFER");
    const DWORD exact_size = static_cast<DWORD>(wcslen(name)) + 1;
    std::vector<wchar_t> exact(exact_size + 1, L'#');
    size = exact_size;
    CHECK(::QueryFullProcessImageNameW(::GetCurrentProcess(), 0, exact.data(), &size) &&
              exact[exact_size] == L'#',
          L"a buffer of exactly the right size was refused or overrun");
    size = exact_size - 1;
    CHECK(!::QueryFullProcessImageNameW(::GetCurrentProcess(), 0, exact.data(), &size),
          L"a buffer one character short was accepted");

    if (winwrap_answers) {
      size = ARRAYSIZE(name);
      ::SetLastError(0);
      CHECK(!::QueryFullProcessImageNameW(::GetCurrentProcess(), 0x80, name, &size) &&
                ::GetLastError() == ERROR_INVALID_PARAMETER,
            L"an unknown flag was not refused with ERROR_INVALID_PARAMETER");
      std::wcout << L"    winwrap answered, through psapi" << std::endl;
    } else {
      std::wcout << L"    forwarded to the system's own QueryFullProcessImageNameW" << std::endl;
    }
  }

  // --- Functions referenced by name rather than through the import slot -------

  void TestPlainNames() {
    std::wcout << L"  Plain names (address-of in a C table, as SQLite does)" << std::endl;

    // That this links at all is most of the test: see plain_names_test.c.
    // What is left is that the name leads where the slot does, so the same
    // function is called both ways and the answers compared.
    const ULONGLONG by_slot  = ::GetTickCount64();
    const ULONGLONG by_name  = winwrap_test_table_tick_count();
    const ULONGLONG distance = by_name >= by_slot ? by_name - by_slot : by_slot - by_name;
    CHECK(by_name != 0 && distance < 1000,
          L"GetTickCount64 through a table gave " << by_name << L", through its slot " << by_slot);

    SYSTEM_INFO info = {};
    ::GetSystemInfo(&info);
    const DWORD processor = winwrap_test_table_processor_number();
    CHECK(processor < info.dwNumberOfProcessors, L"GetCurrentProcessorNumber through a table gave "
                                                     << processor << L" of "
                                                     << info.dwNumberOfProcessors);
  }

  void TestIoCancellation() {
    std::wcout << L"  CancelIoEx, CancelSynchronousIo" << std::endl;

    wchar_t path[MAX_PATH] = {};
    HANDLE file            = MakeTempFile(path, 4);
    if (file != INVALID_HANDLE_VALUE) {
      // Nothing is outstanding, and the two implementations differ on what
      // that is -- a divergence cancel_io.cc documents rather than one found
      // here. The real CancelIoEx reports ERROR_NOT_FOUND when it finds no
      // request to cancel. winwrap's goes through CancelIo, which reports
      // success either way and gives it no means of telling "cancelled
      // something" from "there was nothing to cancel", so it says success.
      //
      // Either answer is accepted, because a caller cannot act on the
      // difference: both mean nothing is left pending. What would not be
      // acceptable is a third error, which is what this catches.
      const BOOL cancelled     = ::CancelIoEx(file, nullptr);
      const DWORD cancel_error = ::GetLastError();
      CHECK(cancelled || cancel_error == ERROR_NOT_FOUND,
            L"CancelIoEx with nothing pending failed with " << cancel_error
                                                            << L", expected ERROR_NOT_FOUND");
      ::CloseHandle(file);
      ::DeleteFileW(path);
    }

    // Cancelling another thread's synchronous I/O is what cannot be done before
    // Vista, and what must not be claimed.
    if (!::CancelSynchronousIo(::GetCurrentThread())) {
      CHECK(::GetLastError() == ERROR_NOT_FOUND, L"CancelSynchronousIo failed with "
                                                     << ::GetLastError()
                                                     << L", expected ERROR_NOT_FOUND");
    }
  }

  // --- Completion ports ------------------------------------------------------

  // Counts rather than doing nothing, so the alertable test below can tell "the
  // APC ran and the wait was reported oddly" from "the wait ended without
  // running the APC at all". Those are different faults and look identical
  // from the return value.
  LONG g_apc_runs = 0;

  VOID CALLBACK NoopApc(ULONG_PTR) {
    ::InterlockedIncrement(&g_apc_runs);
  }

  void TestCompletionPort() {
    std::wcout << L"  GetQueuedCompletionStatusEx, SetFileCompletionNotificationModes" << std::endl;

    HANDLE port = ::CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 0);
    CHECK(port != nullptr, L"CreateIoCompletionPort failed (" << ::GetLastError() << L")");
    if (port == nullptr) {
      return;
    }

    // Hand-posted packets carry a null OVERLAPPED and must still count as
    // dequeued; libuv posts exactly these to break its loop out of a wait.
    constexpr ULONG kPosted = 4;
    for (ULONG i = 0; i < kPosted; ++i) {
      ::PostQueuedCompletionStatus(port, i, 100 + i, nullptr);
    }

    OVERLAPPED_ENTRY entries[8] = {};
    ULONG removed               = 0;
    CHECK(::GetQueuedCompletionStatusEx(port, entries, ARRAYSIZE(entries), &removed, 1000, FALSE),
          L"dequeue failed (" << ::GetLastError() << L")");
    CHECK(removed == kPosted, L"removed " << removed << L" entries, expected " << kPosted);
    for (ULONG i = 0; i < removed && i < kPosted; ++i) {
      CHECK(entries[i].lpCompletionKey == 100 + i,
            L"entry " << i << L" has key "
                      << (static_cast<unsigned long long>(entries[i].lpCompletionKey))
                      << L", expected " << (100 + i));
      CHECK(entries[i].dwNumberOfBytesTransferred == i,
            L"entry " << i << L" has " << (entries[i].dwNumberOfBytesTransferred)
                      << L" bytes, expected " << i);
    }

    // An empty port must time out rather than report a phantom entry.
    removed = 99;
    CHECK(!::GetQueuedCompletionStatusEx(port, entries, ARRAYSIZE(entries), &removed, 0, FALSE),
          L"an empty port reported success");
    CHECK(::GetLastError() == WAIT_TIMEOUT, L"an empty port gave error " << ::GetLastError());

    // The alertable path: a queued APC must end the wait, which the
    // non-alertable path cannot do at all.
    //
    // The documented shape is FALSE with WAIT_IO_COMPLETION and nothing
    // dequeued. That is what Windows 7 and later do, and what winwrap's own
    // implementation does -- so XP agrees with 11, and the assertion below is
    // the real check for everything this library is responsible for.
    //
    // Vista's own GetQueuedCompletionStatusEx does something else entirely,
    // and winwrap forwards to it there rather than substituting, so this is
    // measured rather than asserted. What it was observed to do, on a port the
    // call just above confirmed empty:
    //
    //   returns TRUE, sets no error -- the error seen afterwards was 258, the
    //   WAIT_TIMEOUT left behind by that previous call -- and reports one
    //   entry removed.
    //
    // The *success* is the dangerous half, not the count. Windows 10 leaves 1
    // in the count too, which is unremarkable there because it fails the call
    // and an output parameter of a failed call means nothing. Vista reports
    // success, and on that path the count is authoritative: a caller is told
    // there is one completion to process when there is none. That is why this
    // prints the entry and whether the APC ran. entries is zeroed first so the
    // contents are attributable -- a zero entry means Vista wrote one, and the
    // key from the dequeue further up means it left the buffer alone.
    //
    // Not a failure here. It is not winwrap's defect, and a Vista run that is
    // permanently red teaches people to stop reading the output. See
    // docs/INCOMPLETE_FUNCS.md, which is where a caller needs to find this.
    ::ZeroMemory(entries, sizeof(entries));
    g_apc_runs = 0;
    ::QueueUserAPC(NoopApc, ::GetCurrentThread(), 0);
    removed = 99;
    const BOOL alertable =
        ::GetQueuedCompletionStatusEx(port, entries, ARRAYSIZE(entries), &removed, 1000, TRUE);
    const DWORD alertable_error = ::GetLastError();
    const LONG apc_runs         = g_apc_runs;

    if (!alertable) {
      // The error, and only the error. The count is an output parameter of a
      // call that failed, so nothing defines it -- and Windows 10 does write
      // to it: seeded at 99, it came back as 1 alongside a correct
      // FALSE/WAIT_IO_COMPLETION. Asserting it was zero was this test's
      // mistake, not the system's, and it is worth not repeating: an output
      // parameter is part of the contract only on the success path.
      CHECK(alertable_error == WAIT_IO_COMPLETION,
            L"a queued APC gave error " << alertable_error << L", expected WAIT_IO_COMPLETION");
      std::wcout << L"    a queued APC ended the wait as documented; it also left " << removed
                 << L" in the count, which means nothing on a failure" << std::endl;
    } else {
      std::wcout << L"    a queued APC ended the wait as SUCCESS, which is Vista's shape and"
                 << L" not the documented one:" << std::endl;
      std::wcout << L"      entries removed: " << removed << L" (should be none)" << std::endl;
      std::wcout << L"      first entry:     key "
                 << static_cast<unsigned long long>(entries[0].lpCompletionKey) << L", "
                 << entries[0].dwNumberOfBytesTransferred << L" bytes, overlapped "
                 << (entries[0].lpOverlapped ? L"non-null" : L"null") << std::endl;
      // The one thing worth failing on, now that Vista's shape is known: the
      // phantom entry must not look like a real completion. Measured on Vista
      // it is entirely zero, so lpOverlapped is NULL -- which is the shape of
      // a hand-posted PostQueuedCompletionStatus packet, and a caller that
      // dispatches on lpOverlapped treats it as a wake-up rather than I/O.
      // A non-null pointer here would be categorically worse, because the
      // caller would dereference whatever it found.
      CHECK(entries[0].lpOverlapped == nullptr,
            L"a phantom entry carried a non-null OVERLAPPED, which a caller would follow");
      std::wcout << L"      APC ran:         " << (apc_runs ? L"yes" : L"NO, still queued")
                 << std::endl;
    }

    ::CloseHandle(port);

    // The two notification flags are not equally safe to pretend about.
    // Skipping the handle event is harmless; skipping the completion packet is
    // not, and must be refused where it cannot actually be arranged.
    //
    // FILE_FLAG_OVERLAPPED is not decoration here. The system's own
    // SetFileCompletionNotificationModes refuses a synchronous handle with
    // ERROR_INVALID_PARAMETER -- which made both checks below fail against a
    // plain handle, the first because it expected success and the second
    // because it expected winwrap's refusal and got the system's. winwrap's
    // own implementation ignores the handle entirely, so it would have passed
    // either way; the overlapped handle is what makes this test mean the same
    // thing on both. Hence no content: see MakeTempFile.
    wchar_t path[MAX_PATH] = {};
    HANDLE file            = MakeTempFile(path, 0, FILE_FLAG_OVERLAPPED);
    if (file != INVALID_HANDLE_VALUE) {
      CHECK(::SetFileCompletionNotificationModes(file, FILE_SKIP_SET_EVENT_ON_HANDLE),
            L"skipping the handle event was refused (" << ::GetLastError() << L")");

      // The packet-skipping flag, which only winwrap has to refuse and only
      // winwrap can be held to. From Vista the system implements it and the
      // call is forwarded, and whether it accepts the flag for a handle not
      // bound to a completion port is its own affair -- an expectation written
      // here about that would be one more guess about Windows, which is what
      // sent most of this function wrong to begin with.
      const BOOL skipped =
          ::SetFileCompletionNotificationModes(file, FILE_SKIP_COMPLETION_PORT_ON_SUCCESS);
      const DWORD skip_error = ::GetLastError();
      if (!SystemHas(L"kernel32.dll", "SetFileCompletionNotificationModes")) {
        CHECK(!skipped, L"winwrap accepted FILE_SKIP_COMPLETION_PORT_ON_SUCCESS");
        CHECK(skip_error == ERROR_INVALID_FUNCTION,
              L"the refusal gave " << skip_error << L", expected ERROR_INVALID_FUNCTION");
      } else {
        std::wcout << L"    the system's FILE_SKIP_COMPLETION_PORT_ON_SUCCESS -> "
                   << (skipped ? L"accepted" : L"refused") << L" (" << skip_error << L")"
                   << std::endl;
      }
      ::CloseHandle(file);
      ::DeleteFileW(path);
    }
  }

  // --- Tray icons -------------------------------------------------------------

  void TestNotifyIcon() {
    std::wcout << L"  Shell_NotifyIconW, Shell_NotifyIconGetRect" << std::endl;

    // A tray icon needs a window to own it. Message-only will do; nothing is
    // ever dispatched to it here.
    HWND window = ::CreateWindowExW(0, L"STATIC", L"winwrap tray test", 0, 0, 0, 0, 0, HWND_MESSAGE,
                                    nullptr, nullptr, nullptr);
    CHECK(window != nullptr, L"could not create a window to own the icon");
    if (!window) {
      return;
    }

    // The structure exactly as a program built against a current SDK passes
    // it: full size, which is the size XP's shell has never heard of.
    NOTIFYICONDATAW data  = {};
    data.cbSize           = sizeof(data);
    data.hWnd             = window;
    data.uID              = 1;
    data.uFlags           = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    data.uCallbackMessage = WM_APP + 1;
    data.hIcon            = ::LoadIconW(nullptr, MAKEINTRESOURCEW(32512)); // IDI_APPLICATION
    ::lstrcpyW(data.szTip, L"winwrap test");

    // No Explorer, no tray: a service session, some CI runners. That is the
    // one legitimate way for this to fail, and it is not winwrap's.
    if (!::FindWindowW(L"Shell_TrayWnd", nullptr)) {
      std::wcout << L"    (no taskbar in this session, not exercised)" << std::endl;
      ::DestroyWindow(window);
      return;
    }

    const BOOL added = ::Shell_NotifyIconW(NIM_ADD, &data);
    CHECK(added, L"NIM_ADD with a full-size NOTIFYICONDATAW failed (" << ::GetLastError() << L")");
    CHECK(data.cbSize == sizeof(data), L"the caller's structure was modified");
    if (added) {
      ::lstrcpyW(data.szTip, L"winwrap test, modified");
      CHECK(::Shell_NotifyIconW(NIM_MODIFY, &data), L"NIM_MODIFY failed");

      // Version 4 is Vista's. Asking for it has to succeed everywhere, by
      // being granted or by being answered with 3.
      data.uVersion = NOTIFYICON_VERSION_4;
      CHECK(::Shell_NotifyIconW(NIM_SETVERSION, &data), L"NIM_SETVERSION failed");

      NOTIFYICONIDENTIFIER id = {};
      id.cbSize               = sizeof(id);
      id.hWnd                 = window;
      id.uID                  = 1;
      RECT rect               = {};
      const HRESULT located   = ::Shell_NotifyIconGetRect(&id, &rect);
      CHECK(SUCCEEDED(located),
            L"Shell_NotifyIconGetRect failed with 0x" << std::hex << located << std::dec);
      if (SUCCEEDED(located)) {
        CHECK(rect.right > rect.left && rect.bottom > rect.top,
              L"Shell_NotifyIconGetRect returned an empty rectangle");
        std::wcout << L"    (icon at " << rect.left << L"," << rect.top << L" - " << rect.right
                   << L"," << rect.bottom
                   << (SystemHas(L"shell32.dll", "Shell_NotifyIconGetRect")
                           ? L", from the system)"
                           : L", the notification area as a whole)")
                   << std::endl;
      }

      CHECK(::Shell_NotifyIconW(NIM_DELETE, &data), L"NIM_DELETE failed");
    }
    ::DestroyWindow(window);
  }

  // --- Task dialogs -----------------------------------------------------------

  // What one dialog's callback is to do, and what it saw. Nobody is at the
  // keyboard, so the callback presses the buttons itself, by the messages a
  // program is allowed to send its own task dialog.
  struct TaskDialogScript {
    int first_click;  // Sent as TDM_CLICK_BUTTON once the dialog exists; 0 for none.
    int second_click; // And then this one.
    int refused;      // A button whose click the callback turns down.
    bool close;       // Post WM_CLOSE instead, as Electron does to dismiss one.
    int clicks;
    bool created;
    bool destroyed;
    bool timed_out;
  };

  HRESULT CALLBACK
  TaskDialogTestCallback(HWND window, UINT notification, WPARAM w_param, LPARAM, LONG_PTR data) {
    auto* script = reinterpret_cast<TaskDialogScript*>(data);
    switch (notification) {
      case TDN_CREATED:
        script->created = true;
        if (script->close) {
          ::PostMessageW(window, WM_CLOSE, 0, 0);
        }
        if (script->first_click) {
          ::PostMessageW(window, TDM_CLICK_BUTTON, static_cast<WPARAM>(script->first_click), 0);
        }
        if (script->second_click) {
          ::PostMessageW(window, TDM_CLICK_BUTTON, static_cast<WPARAM>(script->second_click), 0);
        }
        break;
      case TDN_BUTTON_CLICKED:
        ++script->clicks;
        if (static_cast<int>(w_param) == script->refused) {
          return S_FALSE;
        }
        break;
      case TDN_TIMER:
        // The way out if a script did not end its dialog: a modal dialog with
        // nobody to dismiss it would hang the run, and whoever started it.
        if (w_param > 10000 && !script->timed_out) {
          script->timed_out = true;
          script->refused   = 0;
          ::PostMessageW(window, WM_CLOSE, 0, 0);
        }
        break;
      case TDN_DESTROYED:
        script->destroyed = true;
        break;
      default:
        break;
    }
    return S_OK;
  }

  using TaskDialogFn = HRESULT(WINAPI*)(const TASKDIALOGCONFIG*, int*, int*, BOOL*);

  // The three dialogs, shown by whichever implementation is passed in.
  void RunTaskDialogScripts(TaskDialogFn show) {
    int button                   = -1;
    const TASKDIALOG_FLAGS flags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_CALLBACK_TIMER;

    // Custom buttons beside a common one, a checkbox that starts ticked, and
    // a callback that refuses the first click and accepts the second.
    {
      const TASKDIALOG_BUTTON buttons[] = {{100, L"&First"}, {101, L"&Second"}};
      TaskDialogScript script           = {};
      script.first_click                = 100;
      script.second_click               = 101;
      script.refused                    = 100;

      TASKDIALOGCONFIG config   = {};
      config.cbSize             = sizeof(config);
      config.dwFlags            = flags | TDF_VERIFICATION_FLAG_CHECKED;
      config.dwCommonButtons    = TDCBF_CANCEL_BUTTON;
      config.pszWindowTitle     = L"winwrap test";
      config.pszMainIcon        = TD_INFORMATION_ICON;
      config.pszMainInstruction = L"A heading";
      config.pszContent =
          L"Some text under it, long enough that it has to be measured "
          L"and wrapped rather than fitting on a line of its own.";
      config.pButtons            = buttons;
      config.cButtons            = 2;
      config.nDefaultButton      = 101;
      config.pszVerificationText = L"A checkbox";
      config.pfCallback          = &TaskDialogTestCallback;
      config.lpCallbackData      = reinterpret_cast<LONG_PTR>(&script);

      BOOL checked     = FALSE;
      button           = -1;
      const HRESULT hr = show(&config, &button, nullptr, &checked);
      CHECK(hr == S_OK, L"the dialog failed with " << Hex(hr));
      CHECK(script.created, L"TDN_CREATED was never sent");
      CHECK(script.destroyed, L"TDN_DESTROYED was never sent");
      CHECK(!script.timed_out, L"the dialog had to be closed by the timer");
      CHECK(script.clicks == 2, L"the callback saw " << script.clicks << L" clicks, not 2");
      CHECK(button == 101, L"button " << button << L" was returned, not the accepted 101");
      CHECK(checked, L"the checkbox that started ticked came back clear");
    }

    // No buttons asked for, so there is an OK; and WM_CLOSE, which with
    // TDF_ALLOW_DIALOG_CANCELLATION is a cancel whether or not there is a
    // Cancel button. No checkbox, so that answer is FALSE.
    {
      TaskDialogScript script = {};
      script.close            = true;

      TASKDIALOGCONFIG config = {};
      config.cbSize           = sizeof(config);
      config.dwFlags          = flags;
      config.pszContent       = L"Text only.";
      config.pfCallback       = &TaskDialogTestCallback;
      config.lpCallbackData   = reinterpret_cast<LONG_PTR>(&script);

      BOOL checked     = TRUE;
      button           = -1;
      const HRESULT hr = show(&config, &button, nullptr, &checked);
      CHECK(hr == S_OK, L"the dialog failed with " << Hex(hr));
      CHECK(!script.timed_out, L"the dialog had to be closed by the timer");
      CHECK(button == IDCANCEL, L"WM_CLOSE returned button " << button << L", not IDCANCEL");
      CHECK(!checked, L"a dialog with no checkbox reported one ticked");
    }

    // Command links and radio buttons, with the second radio button the
    // default.
    {
      const TASKDIALOG_BUTTON links[]  = {{100, L"Do the thing\nWith a note saying what it is"},
                                          {101, L"Do the other thing"}};
      const TASKDIALOG_BUTTON radios[] = {{200, L"One"}, {201, L"Two"}};
      TaskDialogScript script          = {};
      script.first_click               = 100;

      TASKDIALOGCONFIG config    = {};
      config.cbSize              = sizeof(config);
      config.dwFlags             = flags | TDF_USE_COMMAND_LINKS;
      config.pszMainIcon         = TD_WARNING_ICON;
      config.pszMainInstruction  = L"A choice";
      config.pButtons            = links;
      config.cButtons            = 2;
      config.pRadioButtons       = radios;
      config.cRadioButtons       = 2;
      config.nDefaultRadioButton = 201;
      config.pfCallback          = &TaskDialogTestCallback;
      config.lpCallbackData      = reinterpret_cast<LONG_PTR>(&script);

      int radio        = -1;
      button           = -1;
      const HRESULT hr = show(&config, &button, &radio, nullptr);
      CHECK(hr == S_OK, L"the dialog failed with " << Hex(hr));
      CHECK(!script.timed_out, L"the dialog had to be closed by the timer");
      CHECK(button == 100, L"button " << button << L" was returned, not 100");
      CHECK(radio == 201, L"radio button " << radio << L" was returned, not the default 201");
    }
  }

  void TestTaskDialog() {
    std::wcout << L"  TaskDialogIndirect" << std::endl;

    // Arguments first: these put nothing on screen.
    int button = -1;
    CHECK(::TaskDialogIndirect(nullptr, &button, nullptr, nullptr) == E_INVALIDARG,
          L"a null configuration was accepted");
    TASKDIALOGCONFIG wrong_size = {};
    wrong_size.cbSize           = sizeof(wrong_size) - 4;
    CHECK(::TaskDialogIndirect(&wrong_size, &button, nullptr, nullptr) == E_INVALIDARG,
          L"a configuration of the wrong size was accepted");

    // A dialog needs a desktop somebody could see. A service session has
    // none, and that is not winwrap's to fix.
    USEROBJECTFLAGS station = {};
    DWORD needed            = 0;
    if (!::GetUserObjectInformationW(::GetProcessWindowStation(), UOI_FLAGS, &station,
                                     sizeof(station), &needed) ||
        !(station.dwFlags & WSF_VISIBLE)) {
      std::wcout << L"    (no interactive window station, not exercised)" << std::endl;
      return;
    }

    // winwrap's own dialog first and always, by its own name: it is what XP
    // gets, and the Win32 name only reaches it where comctl32 cannot answer.
    std::wcout << L"    winwrap's dialog" << std::endl;
    RunTaskDialogScripts(&winwrap_TaskDialogIndirectFallback);

    // Then the Win32 name, whoever that turns out to be. Asked the way the
    // shim asks: by bare name, so a manifest decides. This program has no
    // manifest asking for comctl32 version 6, so on Windows it is normally
    // winwrap's dialog a second time.
    HMODULE comctl32   = ::LoadLibraryW(L"comctl32.dll");
    const bool systems = comctl32 && ::GetProcAddress(comctl32, "TaskDialogIndirect");
    std::wcout << L"    TaskDialogIndirect, which is "
               << (systems ? L"the system's" : L"winwrap's again") << std::endl;
    RunTaskDialogScripts(&::TaskDialogIndirect);

    if (comctl32) {
      ::FreeLibrary(comctl32);
    }
  }

  // --- AppUserModelID --------------------------------------------------------

  void TestAppUserModelId() {
    std::wcout << L"  Get/SetCurrentProcessExplicitAppUserModelID" << std::endl;

    // A null ID goes only to winwrap's own implementation, which is defined
    // to refuse it. The system's is not: handed null it has been seen to fault
    // on Windows 10 and to report success under Wine, and neither is a fact
    // about winwrap. The system answers whenever shell32 has the export, now
    // that the shim loads shell32 rather than hoping it is already there --
    // which is how this came to light, the test having quietly exercised the
    // fallback on every Windows until it linked shell32 for another reason.
    HMODULE shell32 = ::LoadLibraryW(L"shell32.dll");
    const bool winwrap_answers =
        !shell32 || !::GetProcAddress(shell32, "SetCurrentProcessExplicitAppUserModelID");
    if (winwrap_answers) {
      CHECK(::SetCurrentProcessExplicitAppUserModelID(nullptr) == E_INVALIDARG,
            L"a null application ID was accepted");
    } else {
      std::wcout << L"    forwarding to the system; a null ID is not safe to pass it" << std::endl;
    }
    if (shell32) {
      ::FreeLibrary(shell32);
    }

    HRESULT hr = ::SetCurrentProcessExplicitAppUserModelID(L"winwrap.test");
    CHECK(SUCCEEDED(hr), L"setting an application ID failed (" << Hex(hr) << L")");

    PWSTR current = reinterpret_cast<PWSTR>(static_cast<ULONG_PTR>(0xdeadbeef));
    hr            = ::GetCurrentProcessExplicitAppUserModelID(&current);
    if (SUCCEEDED(hr)) {
      CHECK(current != nullptr, L"success with no identifier returned");
      ::CoTaskMemFree(current);
    } else {
      // The out parameter must be cleared even on failure: callers free it
      // unconditionally, and freeing an uninitialised pointer is a crash.
      CHECK(current == nullptr, L"failure left the out parameter untouched, and callers free it");
    }
  }

  // --- Keeping the window open -----------------------------------------------

  // Whether this process created the console it is printing to, rather than
  // inheriting one that will outlive it.
  //
  // Double-clicked from Explorer, a console program gets a console of its own
  // and that console closes when the process exits, so the results flash past
  // unreadably. Run from a prompt, or by nmake, or by CI, the console belongs
  // to the shell and holding it would block whatever ran us.
  bool OwnsItsConsole() {
    // No console at all: launched by a GUI parent with no handles, or with
    // output redirected and no console allocated. Nothing to hold open.
    if (::GetConsoleWindow() == nullptr) {
      return false;
    }

    // Resolved rather than imported, which is winwrap's own habit and here for
    // winwrap's own reason: this binary has to load on XP, and a statically
    // imported function the OS does not export is fatal before any of this
    // runs. check_imports.py would not catch that either -- it only knows the
    // names winwrap covers, and this is not one of them. Treat an absent
    // function as "not ours", which keeps the old behaviour rather than
    // risking a wait nobody is there to satisfy.
    using GetConsoleProcessListFn = DWORD(WINAPI*)(LPDWORD, DWORD);
    // Through void*, which is the one function-pointer conversion GCC's
    // -Wcast-function-type does not question; the other two lookups in this
    // file do the same.
    auto* process_list = reinterpret_cast<GetConsoleProcessListFn>(reinterpret_cast<void*>(
        ::GetProcAddress(::GetModuleHandleW(L"kernel32.dll"), "GetConsoleProcessList")));
    if (process_list == nullptr) {
      return false;
    }

    // One attached process is this one, so the console came with it. Two or
    // more means a shell is attached and owns the window's lifetime.
    //
    // The count is what the return value carries whether or not the buffer was
    // big enough -- too small and it reports the number required and stores
    // nothing -- so a two-element array answers the question for any number of
    // processes.
    DWORD pids[2] = {};
    return process_list(pids, ARRAYSIZE(pids)) == 1;
  }

  // --- Visual styles ---------------------------------------------------------

  // A function of a DLL this test does not link, typed from its declaration.
  // uxtheme and gdi32 are wanted by one test and no build lists them.
#define FROM_DLL(dll, name)            \
  reinterpret_cast<decltype(&::name)>( \
      reinterpret_cast<void*>(::GetProcAddress(::LoadLibraryW(dll), #name)))

  void TestDrawThemeTextEx() {
    std::wcout << L"  DrawThemeTextEx" << std::endl;

    const auto open_theme  = FROM_DLL(L"uxtheme.dll", OpenThemeData);
    const auto close_theme = FROM_DLL(L"uxtheme.dll", CloseThemeData);
    const auto create_dc   = FROM_DLL(L"gdi32.dll", CreateCompatibleDC);
    const auto create_dib  = FROM_DLL(L"gdi32.dll", CreateDIBSection);
    const auto select      = FROM_DLL(L"gdi32.dll", SelectObject);
    const auto delete_obj  = FROM_DLL(L"gdi32.dll", DeleteObject);
    const auto delete_dc   = FROM_DLL(L"gdi32.dll", DeleteDC);
    if (!open_theme || !close_theme || !create_dc || !create_dib || !select || !delete_obj ||
        !delete_dc) {
      std::wcout << L"    uxtheme.dll or gdi32.dll could not be used; skipped" << std::endl;
      return;
    }

    // A null theme is refused before anything else is looked at.
    {
      RECT rect       = {0, 0, 10, 10};
      DTTOPTS options = {};
      options.dwSize  = sizeof(options);
      const HRESULT hr =
          ::DrawThemeTextEx(nullptr, nullptr, 1, 1, L"x", -1, DT_LEFT, &rect, &options);
      CHECK(FAILED(hr), L"a null theme handle was accepted (" << Hex(hr) << L")");
    }

    // The checkbox part of the button class: a part every visual style has,
    // and one whose text programs draw themselves.
    constexpr int kCheckBox        = 3; // BP_CHECKBOX
    constexpr int kUncheckedNormal = 1; // CBS_UNCHECKEDNORMAL
    const HTHEME theme             = open_theme(nullptr, L"BUTTON");
    if (!theme) {
      std::wcout << L"    no visual style is active (classic theme); nothing to draw with"
                 << std::endl;
      return;
    }

    // A white bitmap whose pixels can be read back directly.
    constexpr int kWidth         = 200;
    constexpr int kHeight        = 40;
    BITMAPINFO info              = {};
    info.bmiHeader.biSize        = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth       = kWidth;
    info.bmiHeader.biHeight      = -kHeight;
    info.bmiHeader.biPlanes      = 1;
    info.bmiHeader.biBitCount    = 32;
    info.bmiHeader.biCompression = BI_RGB;
    DWORD* pixels                = nullptr;
    const HDC dc                 = create_dc(nullptr);
    const HBITMAP bitmap =
        dc ? create_dib(dc, &info, DIB_RGB_COLORS, reinterpret_cast<void**>(&pixels), nullptr, 0)
           : nullptr;
    if (!dc || !bitmap || !pixels) {
      CHECK(false, L"could not make a bitmap to draw on");
    } else {
      const HGDIOBJ previous = select(dc, bitmap);
      const auto clear       = [&]() {
        for (int i = 0; i < kWidth * kHeight; ++i) {
          pixels[i] = 0x00FFFFFF;
        }
      };
      // How many pixels are clearly of one colour and how many are dark:
      // text drawn in pure red leaves the first and none of the second,
      // however its edges are smoothed.
      const auto count = [&](int* red, int* dark) {
        *red = *dark = 0;
        for (int i = 0; i < kWidth * kHeight; ++i) {
          const int r = (pixels[i] >> 16) & 0xFF, g = (pixels[i] >> 8) & 0xFF, b = pixels[i] & 0xFF;
          if (r > 200 && g < 90 && b < 90) {
            ++*red;
          }
          if (r < 90 && g < 90 && b < 90) {
            ++*dark;
          }
        }
      };

      // The caller's colour, which is what DrawThemeText cannot do.
      clear();
      RECT rect       = {4, 4, kWidth - 4, kHeight - 4};
      DTTOPTS options = {};
      options.dwSize  = sizeof(options);
      options.dwFlags = DTT_TEXTCOLOR;
      options.crText  = RGB(255, 0, 0);
      HRESULT hr      = ::DrawThemeTextEx(theme, dc, kCheckBox, kUncheckedNormal, L"WWWWWW", -1,
                                          DT_LEFT | DT_SINGLELINE, &rect, &options);
      int red = 0, dark = 0;
      count(&red, &dark);
      CHECK(SUCCEEDED(hr), L"drawing in a given colour failed (" << Hex(hr) << L")");
      CHECK(red > 20 && dark == 0,
            L"text drawn in red left " << red << L" red pixels and " << dark << L" dark ones");
      CHECK(rect.right == kWidth - 4 && rect.bottom == kHeight - 4,
            L"the rectangle was changed by a call that was not measuring");

      // No options: the theme's own colour, so something is drawn and it is
      // not red.
      clear();
      options.dwFlags = 0;
      hr              = ::DrawThemeTextEx(theme, dc, kCheckBox, kUncheckedNormal, L"WWWWWW", -1,
                                          DT_LEFT | DT_SINGLELINE, &rect, &options);
      int changed     = 0;
      for (int i = 0; i < kWidth * kHeight; ++i) {
        changed += (pixels[i] & 0x00FFFFFF) != 0x00FFFFFF;
      }
      count(&red, &dark);
      CHECK(SUCCEEDED(hr) && changed > 20 && red == 0,
            L"drawing with no options returned " << Hex(hr) << L", changed " << changed
                                                 << L" pixels, " << red << L" of them red");

      // Measuring: the rectangle comes back as the text's, nothing is drawn,
      // and longer text is wider.
      clear();
      options.dwFlags = DTT_CALCRECT;
      RECT narrow     = {0, 0, kWidth, kHeight};
      hr              = ::DrawThemeTextEx(theme, dc, kCheckBox, kUncheckedNormal, L"WW", -1,
                                          DT_LEFT | DT_SINGLELINE | DT_CALCRECT, &narrow, &options);
      RECT wide       = {0, 0, kWidth, kHeight};
      const HRESULT hr_wide =
          ::DrawThemeTextEx(theme, dc, kCheckBox, kUncheckedNormal, L"WWWWWW", -1,
                            DT_LEFT | DT_SINGLELINE | DT_CALCRECT, &wide, &options);
      changed = 0;
      for (int i = 0; i < kWidth * kHeight; ++i) {
        changed += (pixels[i] & 0x00FFFFFF) != 0x00FFFFFF;
      }
      CHECK(SUCCEEDED(hr) && SUCCEEDED(hr_wide),
            L"measuring failed (" << Hex(hr) << L", " << Hex(hr_wide) << L")");
      CHECK(narrow.right > 0 && narrow.right < wide.right && wide.right < kWidth &&
                narrow.bottom > 0 && narrow.bottom < kHeight,
            L"measuring gave " << narrow.right << L"x" << narrow.bottom
                               << L" for two characters and " << wide.right << L"x" << wide.bottom
                               << L" for six");
      CHECK(changed == 0, L"measuring drew " << changed << L" pixels");

      select(dc, previous);
    }
    if (bitmap) {
      delete_obj(bitmap);
    }
    if (dc) {
      delete_dc(dc);
    }
    close_theme(theme);
  }

  void TestBufferedAnimation() {
    std::wcout << L"  BeginBufferedAnimation, BufferedPaintRenderAnimation, "
                  L"GetThemeTransitionDuration"
               << std::endl;

    // Loaded first, so that the question below is about the system and not
    // about whether anything has used uxtheme yet.
    ::LoadLibraryW(L"uxtheme.dll");
    if (SystemHas(L"uxtheme.dll", "BeginBufferedAnimation")) {
      // The real engine wants BufferedPaintInit and a window that paints;
      // that it is reached is all there is to check from here.
      std::wcout << L"    forwarded to the system's own" << std::endl;
      return;
    }

    // What a control's paint handler does, in order. Each answer has to
    // send it on to draw the control directly.
    const HWND window = ::GetDesktopWindow();
    CHECK(!::BufferedPaintRenderAnimation(window, nullptr),
          L"BufferedPaintRenderAnimation claimed to have painted a frame");

    DWORD duration = 123;
    HRESULT hr     = ::GetThemeTransitionDuration(reinterpret_cast<HTHEME>(window), 1, 1, 2,
                                                  6000 /* TMT_TRANSITIONDURATIONS */, &duration);
    CHECK(FAILED(hr) && duration == 0,
          L"GetThemeTransitionDuration returned " << Hex(hr) << L" and a duration of " << duration);

    RECT target                   = {0, 0, 10, 10};
    BP_ANIMATIONPARAMS params     = {};
    params.cbSize                 = sizeof(params);
    params.style                  = BPAS_LINEAR;
    params.dwDuration             = 100;
    HDC from                      = reinterpret_cast<HDC>(window);
    HDC to                        = reinterpret_cast<HDC>(window);
    const HANIMATIONBUFFER buffer = ::BeginBufferedAnimation(
        window, nullptr, &target, BPBF_COMPATIBLEBITMAP, nullptr, &params, &from, &to);
    CHECK(buffer == nullptr, L"BeginBufferedAnimation returned a buffer");
    CHECK(from == nullptr && to == nullptr,
          L"BeginBufferedAnimation failed and left a DC to draw into");

    CHECK(FAILED(::EndBufferedAnimation(nullptr, TRUE)),
          L"EndBufferedAnimation accepted a buffer that was never issued");
    hr = ::BufferedPaintStopAllAnimations(window);
    CHECK(hr == S_OK, L"BufferedPaintStopAllAnimations returned " << Hex(hr));
  }

  void TestLoadLibraryFlags() {
    std::wcout << L"  LoadLibraryExW with the newer flags" << std::endl;

    // A DLL every Windows has in its system directory and that nothing in
    // this test needs otherwise.
    const wchar_t* const kName   = L"version.dll";
    wchar_t system_dir[MAX_PATH] = {};
    const UINT system_length     = ::GetSystemDirectoryW(system_dir, MAX_PATH);
    std::wstring full_path       = std::wstring(system_dir, system_length) + L"\\" + kName;

    // The flag the redirect mostly exists for: a system DLL by bare name,
    // from the system directory and nowhere else. Whether the system knows
    // the flag or winwrap had to load it by path, the result is the same.
    {
      const HMODULE module = ::LoadLibraryExW(kName, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
      CHECK(module != nullptr, L"LOAD_LIBRARY_SEARCH_SYSTEM32 failed with " << ::GetLastError());
      if (module) {
        wchar_t loaded_from[MAX_PATH] = {};
        ::GetModuleFileNameW(module, loaded_from, MAX_PATH);
        // A 32-bit program on 64-bit Windows has its system directory
        // redirected, and XP x64 and Server 2003 x64 name a module by where
        // it really is, SysWOW64, where later ones say System32.
        wchar_t wow64_dir[MAX_PATH] = {};
        UINT wow64_length           = 0;
        using GetWow64DirFn         = UINT(WINAPI*)(LPWSTR, UINT);
        if (const auto get_wow64_dir =
                reinterpret_cast<GetWow64DirFn>(reinterpret_cast<void*>(::GetProcAddress(
                    ::GetModuleHandleW(L"kernel32.dll"), "GetSystemWow64DirectoryW")))) {
          wow64_length = get_wow64_dir(wow64_dir, MAX_PATH);
        }
        CHECK(_wcsnicmp(loaded_from, system_dir, system_length) == 0 ||
                  (wow64_length != 0 && _wcsnicmp(loaded_from, wow64_dir, wow64_length) == 0),
              L"it was loaded from \"" << Printable(loaded_from) << L"\"");
        ::FreeLibrary(module);
      }
    }

    // A name that is in no system directory has to be "not found", and not
    // the "invalid parameter" an old Windows gives for the flag itself.
    {
      ::SetLastError(0);
      const HMODULE module =
          ::LoadLibraryExW(L"winwrap-no-such-library.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
      const DWORD error = ::GetLastError();
      CHECK(module == nullptr && error == ERROR_MOD_NOT_FOUND,
            L"a missing library gave " << module << L" and error " << error);
      if (module) {
        ::FreeLibrary(module);
      }
    }

    // The other forms, each of which only has to load.
    const struct {
      const wchar_t* what;
      const wchar_t* name;
      DWORD flags;
    } kCases[] = {
        {L"LOAD_LIBRARY_SEARCH_DEFAULT_DIRS", kName, LOAD_LIBRARY_SEARCH_DEFAULT_DIRS},
        {L"LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR with a full path", full_path.c_str(),
         LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS},
        {L"LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE", full_path.c_str(),
         LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE},
        {L"LOAD_LIBRARY_AS_IMAGE_RESOURCE", full_path.c_str(), LOAD_LIBRARY_AS_IMAGE_RESOURCE},
        {L"no flags at all", kName, 0},
    };
    for (const auto& test : kCases) {
      const HMODULE module = ::LoadLibraryExW(test.name, nullptr, test.flags);
      CHECK(module != nullptr, test.what << L" failed with " << ::GetLastError());
      if (module) {
        ::FreeLibrary(module);
      }
    }

    // What this Windows says to each flag when asked directly, so that the
    // output shows which of the checks here were answered by the system and
    // which by winwrap. Printed, not judged: it differs by Windows, and that
    // is the point. kernel32's own function, found by address, which no
    // redirect touches.
    using LoadFn           = HMODULE(WINAPI*)(LPCWSTR, HANDLE, DWORD);
    const auto system_load = reinterpret_cast<LoadFn>(reinterpret_cast<void*>(
        ::GetProcAddress(::GetModuleHandleW(L"kernel32.dll"), "LoadLibraryExW")));
    if (system_load) {
      const struct {
        const wchar_t* what;
        const wchar_t* name;
        DWORD flags;
      } kAsked[] = {
          {L"LOAD_LIBRARY_SEARCH_SYSTEM32", kName, LOAD_LIBRARY_SEARCH_SYSTEM32},
          {L"LOAD_LIBRARY_SEARCH_DEFAULT_DIRS", kName, LOAD_LIBRARY_SEARCH_DEFAULT_DIRS},
          {L"LOAD_LIBRARY_SAFE_CURRENT_DIRS", kName, 0x00002000},
          {L"LOAD_LIBRARY_SEARCH_SYSTEM32_NO_FORWARDER", kName, 0x00004000},
          {L"LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE", full_path.c_str(),
           LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE},
          {L"LOAD_LIBRARY_AS_IMAGE_RESOURCE", full_path.c_str(), LOAD_LIBRARY_AS_IMAGE_RESOURCE},
      };
      for (const auto& asked : kAsked) {
        ::SetLastError(0);
        const HMODULE module = system_load(asked.name, nullptr, asked.flags);
        const DWORD error    = ::GetLastError();
        std::wcout << L"    the system itself, " << asked.what << L": ";
        if (module) {
          std::wcout << L"accepted" << std::endl;
          ::FreeLibrary(module);
        } else {
          std::wcout << L"refused, error " << error << std::endl;
        }
      }
    }
    std::wcout << L"    AddDllDirectory is "
               << (SystemHas(L"kernel32.dll", "AddDllDirectory") ? L"present" : L"absent")
               << std::endl;

    // The Windows 10 flags, each with one from Windows 8. Windows 8 refuses
    // the first and accepts the second, and the load has to succeed there
    // without the second being given up.
    for (const DWORD flag : {DWORD{0x00002000}, DWORD{0x00004000}}) {
      const HMODULE module = ::LoadLibraryExW(kName, nullptr, flag | LOAD_LIBRARY_SEARCH_SYSTEM32);
      CHECK(module != nullptr, L"flag " << Hex(flag) << L" with LOAD_LIBRARY_SEARCH_SYSTEM32 "
                                        << L"failed with " << ::GetLastError());
      if (module) {
        ::FreeLibrary(module);
      }
    }

    // A way of using the flags that a Windows which has them refuses. It has
    // to be refused everywhere, and with that error: retried without the
    // flag it would load, by the standard search, what was asked for
    // precisely so as not to be searched for.
    {
      ::SetLastError(0);
      const HMODULE module = ::LoadLibraryExW(kName, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR);
      const DWORD error    = ::GetLastError();
      CHECK(module == nullptr && error == ERROR_INVALID_PARAMETER,
            L"LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR with a bare name gave " << module << L" and error "
                                                                       << error);
      if (module) {
        ::FreeLibrary(module);
      }
    }

    // LOAD_WITH_ALTERED_SEARCH_PATH with a search flag. The documentation
    // calls it a misuse, and Windows 10 was seen to load a full path given
    // that way all the same, so the answer is reported and not judged.
    {
      ::SetLastError(0);
      const HMODULE module = ::LoadLibraryExW(
          full_path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH | LOAD_LIBRARY_SEARCH_SYSTEM32);
      const DWORD error = ::GetLastError();
      std::wcout << L"    LOAD_WITH_ALTERED_SEARCH_PATH with a search flag: ";
      if (module) {
        std::wcout << L"loaded" << std::endl;
        ::FreeLibrary(module);
      } else {
        std::wcout << L"refused, error " << error << std::endl;
      }
    }

    // A DLL the manifest redirects. Asked for from the system directory, it
    // is still the one the manifest names: the same module a plain load
    // gives, and not a second comctl32 of another version beside it.
    {
      const HMODULE plain = ::LoadLibraryW(L"comctl32.dll");
      const HMODULE system =
          ::LoadLibraryExW(L"comctl32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
      CHECK(plain != nullptr && system == plain,
            L"comctl32 from the system directory is " << system << L", a plain load " << plain);
      if (system) {
        ::FreeLibrary(system);
      }
      if (plain) {
        ::FreeLibrary(plain);
      }
    }

    // The current directory, which the search flags exist to leave out. A
    // DLL is put in a directory of its own under a name nothing else has,
    // and that directory made the current one.
    wchar_t temp[MAX_PATH]    = {};
    const DWORD temp_length   = ::GetTempPathW(MAX_PATH, temp);
    wchar_t old_dir[MAX_PATH] = {};
    const DWORD old_length    = ::GetCurrentDirectoryW(MAX_PATH, old_dir);
    if (temp_length == 0 || temp_length >= MAX_PATH || old_length == 0 || old_length >= MAX_PATH) {
      std::wcout << L"    no temporary or current directory; the planted DLL is not tried"
                 << std::endl;
      return;
    }
    const wchar_t* const kPlanted = L"winwrap-planted-library.dll";
    const std::wstring plant_dir  = std::wstring(temp, temp_length) + L"winwrap-test-" +
                                    std::to_wstring(::GetCurrentProcessId());
    const std::wstring planted    = plant_dir + L"\\" + kPlanted;
    ::CreateDirectoryW(plant_dir.c_str(), nullptr);
    if (!::CopyFileW(full_path.c_str(), planted.c_str(), FALSE) ||
        !::SetCurrentDirectoryW(plant_dir.c_str())) {
      std::wcout << L"    could not plant a DLL in \"" << Printable(plant_dir.c_str())
                 << L"\" (error " << ::GetLastError() << L"); not tried" << std::endl;
    } else {
      const struct {
        const wchar_t* what;
        DWORD flags;
      } kSearches[] = {
          {L"LOAD_LIBRARY_SEARCH_SYSTEM32", LOAD_LIBRARY_SEARCH_SYSTEM32},
          {L"LOAD_LIBRARY_SEARCH_APPLICATION_DIR", LOAD_LIBRARY_SEARCH_APPLICATION_DIR},
          {L"LOAD_LIBRARY_SEARCH_DEFAULT_DIRS", LOAD_LIBRARY_SEARCH_DEFAULT_DIRS},
          {L"LOAD_LIBRARY_SEARCH_USER_DIRS", LOAD_LIBRARY_SEARCH_USER_DIRS},
      };
      for (const auto& test : kSearches) {
        ::SetLastError(0);
        const HMODULE module = ::LoadLibraryExW(kPlanted, nullptr, test.flags);
        const DWORD error    = ::GetLastError();
        CHECK(module == nullptr && error == ERROR_MOD_NOT_FOUND,
              test.what << L" found a DLL in the current directory: " << module << L", error "
                        << error);
        if (module) {
          ::FreeLibrary(module);
        }
      }
      // That it was there to be found, by the search the flags replace.
      // Printed only: a machine can be configured to leave the current
      // directory out of that search as well.
      const HMODULE plain = ::LoadLibraryW(kPlanted);
      std::wcout << L"    a plain load " << (plain ? L"finds" : L"does not find")
                 << L" the planted DLL" << std::endl;
      if (plain) {
        ::FreeLibrary(plain);
      }
    }
    ::SetCurrentDirectoryW(old_dir);
    ::DeleteFileW(planted.c_str());
    ::RemoveDirectoryW(plant_dir.c_str());
  }

  void TestDwm() {
    std::wcout << L"  DwmGetColorizationColor, DwmSetWindowAttribute" << std::endl;

    // Loaded first, so that the question below is about the system and not
    // about whether anything has used dwmapi yet. XP has no such file.
    ::LoadLibraryW(L"dwmapi.dll");
    DWORD color = 0;
    BOOL opaque = FALSE;
    HRESULT hr  = ::DwmGetColorizationColor(&color, &opaque);
    if (SystemHas(L"dwmapi.dll", "DwmGetColorizationColor")) {
      // The compositor's own answer, which depends on the machine: printed,
      // not judged.
      std::wcout << L"    forwarded to the system's own, which returned " << Hex(hr)
                 << L" and the colour " << Hex(color) << std::endl;
      return;
    }

    // No compositor: the colour of the active title bar, opaque, in the
    // 0xAARRGGBB order this function uses and a COLORREF does not.
    const COLORREF caption = ::GetSysColor(COLOR_ACTIVECAPTION);
    const DWORD expected   = 0xFF000000u | (static_cast<DWORD>(GetRValue(caption)) << 16) |
                             (static_cast<DWORD>(GetGValue(caption)) << 8) | GetBValue(caption);
    CHECK(hr == S_OK && color == expected && opaque == TRUE,
          L"DwmGetColorizationColor returned " << Hex(hr) << L", the colour " << Hex(color)
                                               << L" where the title bar is " << Hex(expected)
                                               << L", opaque " << opaque);
    // The second pointer is optional here; the first is the point of the call.
    color = 0;
    CHECK(::DwmGetColorizationColor(&color, nullptr) == S_OK && color == expected,
          L"DwmGetColorizationColor without the opaque flag gave " << Hex(color));
    CHECK(FAILED(::DwmGetColorizationColor(nullptr, &opaque)),
          L"DwmGetColorizationColor accepted a null colour pointer");

    // An instruction to a compositor that is not there.
    BOOL value = TRUE;
    hr = ::DwmSetWindowAttribute(::GetDesktopWindow(), 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */,
                                 &value, sizeof(value));
    CHECK(FAILED(hr), L"DwmSetWindowAttribute reported success (" << Hex(hr) << L")");
  }

#if defined(WINWRAP_CRT_THUNKS)

} // namespace

// Older mingw-w64 headers declare qsort_s and leave bsearch_s out. Said again
// here exactly as the newer ones say it, which is allowed where they do and
// is the only declaration where they do not.
extern "C" _CRTIMP void* __cdecl bsearch_s(const void* key,
                                           const void* base,
                                           size_t count,
                                           size_t width,
                                           int(__cdecl* compare)(void*, const void*, const void*),
                                           void* context);

namespace {

  void TestCrtSecure() {
    std::wcout << L"  msvcrt.dll secure string functions" << std::endl;
    // --- The names a program writes, on arguments that are in order --------
    //
    // These go through the import slots, which the static library fills
    // itself and winwrap.dll fills by exporting the names, so to msvcrt.dll's
    // own functions where it has them. Nothing here is an error case: the real functions
    // end the program over one.
    {
      wchar_t wide[8] = L"#######";
      CHECK(::wcscpy_s(wide, 8, L"abc") == 0 && wcscmp(wide, L"abc") == 0,
            L"wcscpy_s gave \"" << Printable(wide) << L"\"");
      CHECK(::wcscat_s(wide, 8, L"def") == 0 && wcscmp(wide, L"abcdef") == 0,
            L"wcscat_s gave \"" << Printable(wide) << L"\"");
      CHECK(::wcsncpy_s(wide, 8, L"0123456789", _TRUNCATE) == STRUNCATE &&
                wcscmp(wide, L"0123456") == 0,
            L"wcsncpy_s with _TRUNCATE gave \"" << Printable(wide) << L"\"");
      CHECK(::wcsncpy_s(wide, 8, L"0123456789", 3) == 0 && wcscmp(wide, L"012") == 0,
            L"wcsncpy_s of 3 gave \"" << Printable(wide) << L"\"");
      CHECK(::wcsncat_s(wide, 8, L"xyz", 2) == 0 && wcscmp(wide, L"012xy") == 0,
            L"wcsncat_s of 2 gave \"" << Printable(wide) << L"\"");

      char narrow[8] = "#######";
      CHECK(::strcpy_s(narrow, 8, "abc") == 0 && strcmp(narrow, "abc") == 0, L"strcpy_s");
      CHECK(::strcat_s(narrow, 8, "def") == 0 && strcmp(narrow, "abcdef") == 0, L"strcat_s");
      CHECK(::strncpy_s(narrow, 8, "0123456789", _TRUNCATE) == STRUNCATE &&
                strcmp(narrow, "0123456") == 0,
            L"strncpy_s with _TRUNCATE");
      CHECK(::strncpy_s(narrow, 8, "0123456789", 3) == 0 && strcmp(narrow, "012") == 0,
            L"strncpy_s of 3");
      CHECK(::strncat_s(narrow, 8, "xyz", _TRUNCATE) == 0 && strcmp(narrow, "012xyz") == 0,
            L"strncat_s with _TRUNCATE");

      wchar_t text[16]  = {};
      const int written = ::swprintf_s(text, 16, L"%d-%s", 42, L"ok");
      CHECK(written == 5 && wcscmp(text, L"42-ok") == 0,
            L"swprintf_s returned " << written << L" and gave \"" << Printable(text) << L"\"");
      // Exactly full: seven characters and the terminator.
      const int full = ::swprintf_s(text, 8, L"%s", L"1234567");
      CHECK(full == 7 && wcscmp(text, L"1234567") == 0,
            L"swprintf_s into an exactly large enough buffer returned " << full);

      wchar_t drive[_MAX_DRIVE], dir[_MAX_DIR], fname[_MAX_FNAME], ext[_MAX_EXT];
      const errno_t split = ::_wsplitpath_s(L"C:\\dir\\sub/file.tar.gz", drive, _MAX_DRIVE, dir,
                                            _MAX_DIR, fname, _MAX_FNAME, ext, _MAX_EXT);
      CHECK(split == 0 && wcscmp(drive, L"C:") == 0 && wcscmp(dir, L"\\dir\\sub/") == 0 &&
                wcscmp(fname, L"file.tar") == 0 && wcscmp(ext, L".gz") == 0,
            L"_wsplitpath_s returned " << split << L": \"" << drive << L"\" \"" << dir << L"\" \""
                                       << fname << L"\" \"" << ext << L"\"");
      // Only the pieces asked for.
      const errno_t only_ext =
          ::_wsplitpath_s(L"name.txt", nullptr, 0, nullptr, 0, nullptr, 0, ext, _MAX_EXT);
      CHECK(only_ext == 0 && wcscmp(ext, L".txt") == 0,
            L"_wsplitpath_s for the extension alone returned " << only_ext);
    }
  }

  // The second batch, the same way: by the names a program writes, on
  // arguments that are in order.
  void TestCrtSecureMore() {
    std::wcout << L"  msvcrt.dll secure functions: paths, numbers, formatting, files" << std::endl;
    {
      char drive[_MAX_DRIVE], dir[_MAX_DIR], fname[_MAX_FNAME], ext[_MAX_EXT];
      CHECK(::_splitpath_s("C:\\dir\\sub/file.tar.gz", drive, _MAX_DRIVE, dir, _MAX_DIR, fname,
                           _MAX_FNAME, ext, _MAX_EXT) == 0 &&
                strcmp(drive, "C:") == 0 && strcmp(dir, "\\dir\\sub/") == 0 &&
                strcmp(fname, "file.tar") == 0 && strcmp(ext, ".gz") == 0,
            L"_splitpath_s");
      char path[_MAX_PATH];
      CHECK(::_makepath_s(path, _MAX_PATH, "c", "\\dir", "file", "txt") == 0 &&
                strcmp(path, "c:\\dir\\file.txt") == 0,
            L"_makepath_s gave \"" << path << L"\"");
      wchar_t wide_path[_MAX_PATH];
      CHECK(::_wmakepath_s(wide_path, _MAX_PATH, L"c:", L"dir/", L"file", L".txt") == 0 &&
                wcscmp(wide_path, L"c:dir/file.txt") == 0,
            L"_wmakepath_s gave \"" << Printable(wide_path) << L"\"");
    }
    {
      char text[]   = " one, two,,three ";
      char* context = nullptr;
      const char* a = ::strtok_s(text, " ,", &context);
      const char* b = ::strtok_s(nullptr, " ,", &context);
      const char* c = ::strtok_s(nullptr, " ,", &context);
      const char* d = ::strtok_s(nullptr, " ,", &context);
      CHECK(a && b && c && !d && strcmp(a, "one") == 0 && strcmp(b, "two") == 0 &&
                strcmp(c, "three") == 0,
            L"strtok_s");
    }
    {
      char narrow[8]  = "MiXed1";
      wchar_t wide[8] = L"MiXed1";
      CHECK(::_strlwr_s(narrow, 8) == 0 && strcmp(narrow, "mixed1") == 0, L"_strlwr_s");
      CHECK(::_strupr_s(narrow, 8) == 0 && strcmp(narrow, "MIXED1") == 0, L"_strupr_s");
      CHECK(::_wcslwr_s(wide, 8) == 0 && wcscmp(wide, L"mixed1") == 0, L"_wcslwr_s");
      CHECK(::_wcsupr_s(wide, 8) == 0 && wcscmp(wide, L"MIXED1") == 0, L"_wcsupr_s");
    }
    {
      char narrow[72];
      wchar_t wide[72];
      CHECK(::_itoa_s(-1234, narrow, 72, 10) == 0 && strcmp(narrow, "-1234") == 0, L"_itoa_s");
      CHECK(::_itoa_s(-1, narrow, 72, 16) == 0 && strcmp(narrow, "ffffffff") == 0,
            L"_itoa_s in base 16 gave \"" << narrow << L"\"");
      CHECK(::_ltoa_s(-2147483647L - 1, narrow, 72, 10) == 0 && strcmp(narrow, "-2147483648") == 0,
            L"_ltoa_s of the smallest long");
      CHECK(::_ultoa_s(4294967295UL, narrow, 72, 36) == 0 && strcmp(narrow, "1z141z3") == 0,
            L"_ultoa_s in base 36 gave \"" << narrow << L"\"");
      CHECK(::_i64toa_s(-9223372036854775807LL - 1, narrow, 72, 10) == 0 &&
                strcmp(narrow, "-9223372036854775808") == 0,
            L"_i64toa_s of the smallest value");
      CHECK(::_ui64toa_s(18446744073709551615ULL, narrow, 72, 2) == 0 && strlen(narrow) == 64,
            L"_ui64toa_s in base 2");
      CHECK(::_itow_s(-1234, wide, 72, 10) == 0 && wcscmp(wide, L"-1234") == 0, L"_itow_s");
      CHECK(::_ltow_s(255, wide, 72, 16) == 0 && wcscmp(wide, L"ff") == 0, L"_ltow_s");
      CHECK(::_ultow_s(0, wide, 72, 10) == 0 && wcscmp(wide, L"0") == 0, L"_ultow_s of zero");
      CHECK(::_i64tow_s(-5, wide, 72, 10) == 0 && wcscmp(wide, L"-5") == 0, L"_i64tow_s");
      CHECK(::_ui64tow_s(18446744073709551615ULL, wide, 72, 16) == 0 &&
                wcscmp(wide, L"ffffffffffffffff") == 0,
            L"_ui64tow_s");
    }
    {
      char narrow[8]   = "#######";
      wchar_t wide[8]  = L"#######";
      const int fitted = ::_snprintf_s(narrow, 8, _TRUNCATE, "%d-%s", 42, "ok");
      CHECK(fitted == 5 && strcmp(narrow, "42-ok") == 0, L"_snprintf_s returned " << fitted);
      // Cut to what fits, which is not an error when it was asked for.
      const int cut = ::_snprintf_s(narrow, 8, _TRUNCATE, "%s", "0123456789");
      CHECK(cut == -1 && strcmp(narrow, "0123456") == 0,
            L"_snprintf_s with _TRUNCATE returned " << cut << L" and gave \"" << narrow << L"\"");
      // A count smaller than the buffer cuts there.
      const int counted = ::_snprintf_s(narrow, 8, 3, "%s", "0123456789");
      CHECK(counted == -1 && strcmp(narrow, "012") == 0, L"_snprintf_s with a count of 3 returned "
                                                             << counted << L" and gave \"" << narrow
                                                             << L"\"");
      const int wide_fitted = ::_snwprintf_s(wide, 8, _TRUNCATE, L"%d-%s", 42, L"ok");
      CHECK(wide_fitted == 5 && wcscmp(wide, L"42-ok") == 0,
            L"_snwprintf_s returned " << wide_fitted);
      const int wide_cut = ::_snwprintf_s(wide, 8, _TRUNCATE, L"%s", L"0123456789");
      CHECK(wide_cut == -1 && wcscmp(wide, L"0123456") == 0,
            L"_snwprintf_s with _TRUNCATE returned " << wide_cut);
    }
    {
      wchar_t path[MAX_PATH] = {};
      HANDLE made            = MakeTempFile(path, 0, 0);
      if (made != INVALID_HANDLE_VALUE) {
        ::CloseHandle(made);
        FILE* file = nullptr;
        CHECK(::_wfopen_s(&file, path, L"w") == 0 && file != nullptr, L"_wfopen_s for writing");
        if (file) {
          // Open for writing is open for nobody else. Wine's msvcrt.dll lets
          // the second one in.
          if (!IsRunningOnWine()) {
            FILE* second = nullptr;
            CHECK(::_wfopen_s(&second, path, L"r") != 0 && second == nullptr,
                  L"_wfopen_s opened a file that is open for writing");
            if (second) {
              fclose(second);
            }
          }
          fputs("x", file);
          fclose(file);
        }
        char narrow_path[MAX_PATH] = {};
        size_t converted           = 0;
        CHECK(::wcstombs_s(&converted, narrow_path, MAX_PATH, path, _TRUNCATE) == 0 &&
                  converted == strlen(narrow_path) + 1,
              L"wcstombs_s reported " << converted << L" characters");
        file = nullptr;
        CHECK(::fopen_s(&file, narrow_path, "r") == 0 && file != nullptr, L"fopen_s for reading");
        if (file) {
          // Open for reading may be read by others.
          FILE* second = nullptr;
          CHECK(::fopen_s(&second, narrow_path, "r") == 0 && second != nullptr,
                L"fopen_s could not open for reading a file that is open for reading");
          if (second) {
            fclose(second);
          }
          fclose(file);
        }
        file = nullptr;
        CHECK(::fopen_s(&file, "ww-no-such-dir\\ww-no-such-file", "r") == ENOENT && file == nullptr,
              L"fopen_s of a file that is not there");
        ::DeleteFileW(path);
      }
    }
    {
      wchar_t wide[8]  = L"#######";
      char narrow[8]   = "#######";
      size_t converted = 0;
      CHECK(::mbstowcs_s(&converted, wide, 8, "abc", _TRUNCATE) == 0 && converted == 4 &&
                wcscmp(wide, L"abc") == 0,
            L"mbstowcs_s reported " << converted);
      CHECK(::mbstowcs_s(&converted, wide, 4, "abcdef", _TRUNCATE) == STRUNCATE && converted == 4 &&
                wcscmp(wide, L"abc") == 0,
            L"mbstowcs_s with _TRUNCATE reported " << converted);
      CHECK(::mbstowcs_s(&converted, nullptr, 0, "abcdef", 0) == 0 && converted == 7,
            L"mbstowcs_s asked for the size reported " << converted);
      CHECK(::wcstombs_s(&converted, narrow, 8, L"abc", _TRUNCATE) == 0 && converted == 4 &&
                strcmp(narrow, "abc") == 0,
            L"wcstombs_s reported " << converted);
    }
  }

  // For qsort_s and bsearch_s: ints in order, counting through the context
  // pointer how often it was asked, which shows the pointer arrived.
  int __cdecl CompareIntsCounting(void* context, const void* a, const void* b) {
    ++*static_cast<int*>(context);
    const int left = *static_cast<const int*>(a), right = *static_cast<const int*>(b);
    return left < right ? -1 : left > right ? 1 : 0;
  }

  // The first line of a file, without its line ending.
  std::string FirstLineOf(const wchar_t* path) {
    char line[64] = {};
    if (FILE* file = _wfopen(path, L"r")) {
      if (!fgets(line, sizeof(line), file)) {
        line[0] = 0;
      }
      fclose(file);
    }
    line[strcspn(line, "\r\n")] = 0;
    return line;
  }

  // The third batch, by the names a program writes. printf_s and wprintf_s
  // themselves are left alone: they are fprintf_s and fwprintf_s to stdout,
  // which this test does not write to.
  void TestCrtSecureStreams() {
    std::wcout << L"  msvcrt.dll secure functions: streams, the environment, sorting" << std::endl;
    {
      wchar_t path[MAX_PATH] = {};
      HANDLE made            = MakeTempFile(path, 0, 0);
      if (made != INVALID_HANDLE_VALUE) {
        ::CloseHandle(made);
        if (FILE* file = _wfopen(path, L"w")) {
          const int written = ::fprintf_s(file, "%d-%s\n", 42, "ok");
          fclose(file);
          CHECK(written == 6 && FirstLineOf(path) == "42-ok", L"fprintf_s returned " << written);
        }
        if (FILE* file = _wfopen(path, L"w")) {
          const int written = ::fwprintf_s(file, L"%d-%s\n", 43, L"ok");
          fclose(file);
          CHECK(written == 6 && FirstLineOf(path) == "43-ok", L"fwprintf_s returned " << written);
        }

        // A stream moved from one file to another.
        wchar_t other[MAX_PATH] = {};
        HANDLE second           = MakeTempFile(other, 0, 0);
        if (second != INVALID_HANDLE_VALUE) {
          ::CloseHandle(second);
          if (FILE* file = _wfopen(path, L"w")) {
            FILE* moved = nullptr;
            CHECK(::_wfreopen_s(&moved, other, L"w", file) == 0 && moved != nullptr,
                  L"_wfreopen_s");
            if (moved) {
              fputs("moved\n", moved);
              fclose(moved);
            } else {
              fclose(file);
            }
            CHECK(FirstLineOf(other) == "moved", L"_wfreopen_s did not move the stream");
          }
          ::DeleteFileW(other);
        }
        ::DeleteFileW(path);
      }
    }
    {
      const auto format = [](char* dest, size_t size, size_t count, const char* text, ...) {
        va_list arguments;
        va_start(arguments, text);
        const int result = ::vsnprintf_s(dest, size, count, text, arguments);
        va_end(arguments);
        return result;
      };
      char text[8] = "#######";
      CHECK(format(text, 8, _TRUNCATE, "%s", "0123456789") == -1 && strcmp(text, "0123456") == 0,
            L"vsnprintf_s with _TRUNCATE gave \"" << text << L"\"");
    }
    {
      CHECK(::_putenv_s("WW_TEST_VARIABLE", "value one") == 0, L"_putenv_s");
      wchar_t value[32] = L"###";
      size_t needed     = 0;
      CHECK(::_wgetenv_s(&needed, value, 32, L"WW_TEST_VARIABLE") == 0 && needed == 10 &&
                wcscmp(value, L"value one") == 0,
            L"_wgetenv_s reported " << needed << L" and gave \"" << Printable(value) << L"\"");
      // The size alone. What comes back with it has differed between
      // runtimes, zero or ERANGE, so only the size is held to.
      needed = 0;
      ::_wgetenv_s(&needed, nullptr, 0, L"WW_TEST_VARIABLE");
      CHECK(needed == 10, L"_wgetenv_s asked for the size reported " << needed);
      CHECK(::_wputenv_s(L"WW_TEST_VARIABLE", L"") == 0, L"_wputenv_s");
      needed = 99;
      CHECK(::_wgetenv_s(&needed, value, 32, L"WW_TEST_VARIABLE") == 0 && needed == 0 &&
                value[0] == 0,
            L"_wgetenv_s of a variable that was removed reported " << needed);
    }
    {
      int values[]        = {9, 3, 7, 3, 1, 8, 2, 6, 5, 4, 0};
      const size_t kCount = sizeof(values) / sizeof(values[0]);
      int asked           = 0;
      ::qsort_s(values, kCount, sizeof(int), CompareIntsCounting, &asked);
      bool sorted = asked > 0;
      for (size_t i = 1; i < kCount; ++i) {
        sorted = sorted && values[i - 1] <= values[i];
      }
      CHECK(sorted, L"qsort_s left the array out of order, or never used the context");
      asked           = 0;
      const int seven = 7, absent = 10;
      const void* found =
          ::bsearch_s(&seven, values, kCount, sizeof(int), CompareIntsCounting, &asked);
      CHECK(found != nullptr && *static_cast<const int*>(found) == 7 && asked > 0, L"bsearch_s");
      CHECK(
          ::bsearch_s(&absent, values, kCount, sizeof(int), CompareIntsCounting, &asked) == nullptr,
          L"bsearch_s found a value that is not there");
    }
  }

 #if defined(WINWRAP_STATIC)

  // An export of msvcrt.dll, or nullptr. For the functions the real runtime
  // has under the same names as the ones being tested, which no declaration
  // here could tell apart from winwrap's.
  template <typename Fn>
  Fn MsvcrtExport(const char* name) {
    const HMODULE msvcrt = ::GetModuleHandleW(L"msvcrt.dll");
    return msvcrt ? reinterpret_cast<Fn>(reinterpret_cast<void*>(::GetProcAddress(msvcrt, name)))
                  : nullptr;
  }

  // The real functions end the program over a bad argument unless a handler
  // is installed, and this one returns, which makes them return their error.
  void __cdecl IgnoreInvalidParameter(const wchar_t*,
                                      const wchar_t*,
                                      const wchar_t*,
                                      unsigned int,
                                      uintptr_t) {
  }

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

  // Runs one string function's fallback and the real one over every
  // combination below, and counts where they differ.
  //
  // `dest_length` is the string already in the destination, which only the
  // two that append read; 99 is a destination with no terminator in it. The
  // cases the fallback says are errors are only given to the real function
  // if `errors_are_safe`, since without a handler it would end the test.
  template <typename Char, typename Fallback, typename Real>
  void CompareStringFunction(const wchar_t* name,
                             Fallback fallback,
                             Real real,
                             bool takes_count,
                             bool errors_are_safe) {
    if (real == nullptr) {
      std::wcout << L"    " << name << L": not in this msvcrt.dll, nothing to compare with"
                 << std::endl;
      return;
    }
    constexpr size_t kBuffer      = 16;
    const size_t kSourceLengths[] = {0, 1, 2, 3, 4, 5, 7, 8, 9};
    const size_t kSizes[]         = {0, 1, 2, 3, 4, 5, 6, 8, 9, 10, 12};
    const size_t kDestLengths[]   = {0, 1, 3, 5, 99};
    // One pass with a count nothing reads, for the functions that take none.
    const std::vector<size_t> counts =
        takes_count ? std::vector<size_t>{0, 1, 2, 3, 4, 5, 7, 8, 9, 20, _TRUNCATE}
                    : std::vector<size_t>{0};
    int compared = 0, skipped = 0, different = 0;

    for (int null_source = 0; null_source < 2; ++null_source) {
      for (size_t source_length : kSourceLengths) {
        for (size_t size : kSizes) {
          for (int null_dest = 0; null_dest < 2; ++null_dest) {
            for (size_t dest_length : kDestLengths) {
              for (size_t count : counts) {
                Char source[kBuffer] = {};
                for (size_t i = 0; i < source_length; ++i) {
                  source[i] = static_cast<Char>('a' + i);
                }
                Char ours[kBuffer], theirs[kBuffer];
                for (size_t i = 0; i < kBuffer; ++i) {
                  const bool filler = dest_length == 99 || i > dest_length;
                  ours[i] = theirs[i] = filler             ? static_cast<Char>('#')
                                        : i == dest_length ? 0
                                                           : static_cast<Char>('A' + i);
                }
                const Char* src = null_source ? nullptr : source;

                errno                  = 0;
                const errno_t our_code = fallback(null_dest ? nullptr : ours, size, src, count);
                const int our_errno    = errno;
                if (our_code != 0 && our_code != STRUNCATE && !errors_are_safe) {
                  ++skipped;
                  continue;
                }
                errno                    = 0;
                const errno_t their_code = real(null_dest ? nullptr : theirs, size, src, count);
                const int their_errno    = errno;
                ++compared;

                if (our_code != their_code || our_errno != their_errno ||
                    !SameString(ours, theirs, kBuffer)) {
                  if (++different <= 5) {
                    CHECK(false, name << L": source " << (null_source ? L"null" : L"of ")
                                      << source_length << L", size " << size
                                      << (null_dest ? L" (null)" : L"") << L", destination holding "
                                      << dest_length << L", count " << static_cast<long long>(count)
                                      << L": msvcrt.dll gave " << their_code << L" (errno "
                                      << their_errno << L"), the fallback " << our_code
                                      << L" (errno " << our_errno << L")");
                  } else {
                    ++g_failures;
                  }
                }
              }
            }
          }
        }
      }
    }
    std::wcout << L"    " << name << L": " << compared << L" cases compared with msvcrt.dll, "
               << different << L" different";
    if (skipped != 0) {
      std::wcout << L" (" << skipped << L" error cases not tried: no handler to install)";
    }
    std::wcout << std::endl;
  }

  // The three- and four-argument functions through one signature, so that
  // CompareStringFunction is written once.
  template <typename Char>
  using Counted = errno_t(__cdecl*)(Char*, size_t, const Char*, size_t);
  template <typename Char>
  using Uncounted = errno_t(__cdecl*)(Char*, size_t, const Char*);

  template <typename Char>
  struct DropCount {
    Uncounted<Char> function;
    explicit operator bool() const { return function != nullptr; }
    bool operator==(std::nullptr_t) const { return function == nullptr; }
    errno_t operator()(Char* dest, size_t size, const Char* src, size_t) const {
      return function(dest, size, src);
    }
  };

  struct SplitResult {
    errno_t code;
    wchar_t drive[40], dir[40], fname[40], ext[40];
  };

  template <typename Fn>
  SplitResult Split(Fn function,
                    const wchar_t* path,
                    size_t drive,
                    size_t dir,
                    size_t fname,
                    size_t ext) {
    SplitResult result;
    for (wchar_t* buffer : {result.drive, result.dir, result.fname, result.ext}) {
      for (int i = 0; i < 40; ++i) {
        buffer[i] = L'#';
      }
    }
    result.code =
        function(path, drive ? result.drive : nullptr, drive, dir ? result.dir : nullptr, dir,
                 fname ? result.fname : nullptr, fname, ext ? result.ext : nullptr, ext);
    return result;
  }

  int CallVswprintf(int(__cdecl* function)(wchar_t*, size_t, const wchar_t*, va_list),
                    wchar_t* dest,
                    size_t size,
                    const wchar_t* format,
                    ...) {
    va_list arguments;
    va_start(arguments, format);
    const int written = function(dest, size, format, arguments);
    va_end(arguments);
    return written;
  }

  // The fallbacks by themselves. Static form only: winwrap.dll does not
  // export them, having no caller for them but this.
  void TestCrtSecureFallbacks() {
    std::wcout << L"  msvcrt.dll secure string functions, the fallbacks" << std::endl;
    namespace fallback = ::winwrap::crt_fallback;

    // --- The fallbacks, on the cases the real functions are documented by --
    //
    // On every Windows, the ones that have the real functions included,
    // since the fallbacks are reached directly. Errors too: a fallback
    // returns where the real function would call the handler.
    {
      wchar_t buffer[4] = L"###";
      errno             = 0;
      CHECK(fallback::wcscpy_s(buffer, 4, L"abcd") == ERANGE && buffer[0] == 0 && errno == ERANGE,
            L"wcscpy_s fallback: a source that does not fit should be ERANGE and empty the "
            L"destination");
      CHECK(fallback::wcscpy_s(buffer, 4, L"abc") == 0 && wcscmp(buffer, L"abc") == 0,
            L"wcscpy_s fallback: a source that exactly fits");
      CHECK(fallback::wcscpy_s(nullptr, 4, L"a") == EINVAL, L"wcscpy_s fallback: null destination");
      CHECK(fallback::wcscpy_s(buffer, 0, L"a") == EINVAL, L"wcscpy_s fallback: size of zero");
      wcscpy(buffer, L"abc");
      CHECK(fallback::wcscpy_s(buffer, 4, nullptr) == EINVAL && buffer[0] == 0,
            L"wcscpy_s fallback: null source should be EINVAL and empty the destination");

      // Three characters and no room for the terminator: an error unless
      // truncation was asked for.
      CHECK(fallback::wcsncpy_s(buffer, 3, L"abcdef", 3) == ERANGE && buffer[0] == 0,
            L"wcsncpy_s fallback: count that leaves no room for the terminator");
      CHECK(fallback::wcsncpy_s(buffer, 4, L"abcdef", 3) == 0 && wcscmp(buffer, L"abc") == 0,
            L"wcsncpy_s fallback: count that exactly fits");
      CHECK(fallback::wcsncpy_s(buffer, 4, L"abcdef", _TRUNCATE) == STRUNCATE &&
                wcscmp(buffer, L"abc") == 0,
            L"wcsncpy_s fallback: _TRUNCATE");
      CHECK(fallback::wcsncpy_s(buffer, 4, nullptr, 0) == 0 && buffer[0] == 0,
            L"wcsncpy_s fallback: a count of zero empties the destination and ignores the source");
      CHECK(fallback::wcsncpy_s(nullptr, 0, nullptr, 0) == 0,
            L"wcsncpy_s fallback: nothing to nowhere is allowed");

      wchar_t unterminated[4] = {L'a', L'b', L'c', L'd'};
      CHECK(fallback::wcscat_s(unterminated, 4, L"x") == EINVAL && unterminated[0] == 0,
            L"wcscat_s fallback: an unterminated destination should be EINVAL, not ERANGE");
      wcscpy(buffer, L"ab");
      CHECK(fallback::wcscat_s(buffer, 4, L"cd") == ERANGE && buffer[0] == 0,
            L"wcscat_s fallback: an append that does not fit");
      wcscpy(buffer, L"ab");
      CHECK(fallback::wcsncat_s(buffer, 4, L"cdef", _TRUNCATE) == STRUNCATE &&
                wcscmp(buffer, L"abc") == 0,
            L"wcsncat_s fallback: _TRUNCATE");
      wcscpy(buffer, L"ab");
      CHECK(fallback::wcsncat_s(buffer, 4, nullptr, 0) == 0 && wcscmp(buffer, L"ab") == 0,
            L"wcsncat_s fallback: a count of zero leaves the destination and ignores the source");

      char narrow[4] = "###";
      CHECK(fallback::strcpy_s(narrow, 4, "abcd") == ERANGE && narrow[0] == 0,
            L"strcpy_s fallback");
      CHECK(fallback::strncpy_s(narrow, 4, "abcdef", _TRUNCATE) == STRUNCATE &&
                strcmp(narrow, "abc") == 0,
            L"strncpy_s fallback");
      strcpy(narrow, "ab");
      CHECK(fallback::strcat_s(narrow, 4, "c") == 0 && strcmp(narrow, "abc") == 0,
            L"strcat_s fallback");
      strcpy(narrow, "ab");
      CHECK(fallback::strncat_s(narrow, 4, "cdef", 1) == 0 && strcmp(narrow, "abc") == 0,
            L"strncat_s fallback");

      wchar_t text[8] = L"#######";
      errno           = 0;
      CHECK(CallVswprintf(fallback::vswprintf_s, text, 8, L"%s", L"12345678") == -1 &&
                text[0] == 0 && errno == ERANGE,
            L"vswprintf_s fallback: output that does not fit should be -1, ERANGE and an empty "
            L"buffer");
      // Seven characters fill the buffer with no room for a terminator,
      // which the function underneath reports as success.
      CHECK(CallVswprintf(fallback::vswprintf_s, text, 7, L"%s", L"1234567") == -1 && text[0] == 0,
            L"vswprintf_s fallback: output that leaves no room for the terminator");
      CHECK(CallVswprintf(fallback::vswprintf_s, text, 8, L"%s", L"1234567") == 7 &&
                wcscmp(text, L"1234567") == 0,
            L"vswprintf_s fallback: output that exactly fits");
      CHECK(CallVswprintf(fallback::vswprintf_s, text, 8, nullptr) == -1,
            L"vswprintf_s fallback: null format");

      const SplitResult whole =
          Split(fallback::_wsplitpath_s, L"C:\\dir\\file.txt", 40, 40, 40, 40);
      CHECK(whole.code == 0 && wcscmp(whole.drive, L"C:") == 0 &&
                wcscmp(whole.dir, L"\\dir\\") == 0 && wcscmp(whole.fname, L"file") == 0 &&
                wcscmp(whole.ext, L".txt") == 0,
            L"_wsplitpath_s fallback returned " << whole.code << L": \"" << whole.drive << L"\" \""
                                                << whole.dir << L"\" \"" << whole.fname << L"\" \""
                                                << whole.ext << L"\"");
      // A dot in a directory name is not an extension.
      const SplitResult dotted = Split(fallback::_wsplitpath_s, L"dir.d\\file", 40, 40, 40, 40);
      CHECK(dotted.code == 0 && wcscmp(dotted.dir, L"dir.d\\") == 0 &&
                wcscmp(dotted.fname, L"file") == 0 && dotted.ext[0] == 0,
            L"_wsplitpath_s fallback: a dot before the last slash");
      // One piece too small empties all four.
      const SplitResult small = Split(fallback::_wsplitpath_s, L"C:\\dir\\file.txt", 40, 40, 4, 40);
      CHECK(small.code == ERANGE && small.drive[0] == 0 && small.dir[0] == 0 &&
                small.fname[0] == 0 && small.ext[0] == 0,
            L"_wsplitpath_s fallback: a name that does not fit should be ERANGE and empty every "
            L"buffer, returned "
                << small.code);
      wchar_t stray[4] = L"###";
      CHECK(fallback::_wsplitpath_s(L"a", stray, 0, nullptr, 0, nullptr, 0, nullptr, 0) == EINVAL,
            L"_wsplitpath_s fallback: a buffer with a size of zero");
    }

    // --- The fallbacks against the real functions --------------------------
    //
    // The only check of the fallbacks that does not rest on a reading of the
    // documentation, and only possible where msvcrt.dll has the real ones:
    // Vista and later. On XP there is nothing to compare with, and on Wine
    // the comparison would be with Wine's own reimplementation, which
    // differs from Microsoft's in corners of its own.
    if (IsRunningOnWine()) {
      std::wcout << L"    Not compared with msvcrt.dll: this one is Wine's" << std::endl;
      return;
    }
    using Handler =
        void(__cdecl*)(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, uintptr_t);
    const auto set_handler =
        MsvcrtExport<Handler(__cdecl*)(Handler)>("_set_invalid_parameter_handler");
    Handler previous = nullptr;
    if (set_handler != nullptr) {
      previous = set_handler(IgnoreInvalidParameter);
    }
    const bool errors_are_safe = set_handler != nullptr;

    CompareStringFunction<char>(L"strcpy_s", DropCount<char>{fallback::strcpy_s},
                                DropCount<char>{MsvcrtExport<Uncounted<char>>("strcpy_s")}, false,
                                errors_are_safe);
    CompareStringFunction<wchar_t>(L"wcscpy_s", DropCount<wchar_t>{fallback::wcscpy_s},
                                   DropCount<wchar_t>{MsvcrtExport<Uncounted<wchar_t>>("wcscpy_s")},
                                   false, errors_are_safe);
    CompareStringFunction<char>(L"strcat_s", DropCount<char>{fallback::strcat_s},
                                DropCount<char>{MsvcrtExport<Uncounted<char>>("strcat_s")}, false,
                                errors_are_safe);
    CompareStringFunction<wchar_t>(L"wcscat_s", DropCount<wchar_t>{fallback::wcscat_s},
                                   DropCount<wchar_t>{MsvcrtExport<Uncounted<wchar_t>>("wcscat_s")},
                                   false, errors_are_safe);
    CompareStringFunction<char>(L"strncpy_s", fallback::strncpy_s,
                                MsvcrtExport<Counted<char>>("strncpy_s"), true, errors_are_safe);
    CompareStringFunction<wchar_t>(L"wcsncpy_s", fallback::wcsncpy_s,
                                   MsvcrtExport<Counted<wchar_t>>("wcsncpy_s"), true,
                                   errors_are_safe);
    CompareStringFunction<char>(L"strncat_s", fallback::strncat_s,
                                MsvcrtExport<Counted<char>>("strncat_s"), true, errors_are_safe);
    CompareStringFunction<wchar_t>(L"wcsncat_s", fallback::wcsncat_s,
                                   MsvcrtExport<Counted<wchar_t>>("wcsncat_s"), true,
                                   errors_are_safe);

    using SplitFn = errno_t(__cdecl*)(const wchar_t*, wchar_t*, size_t, wchar_t*, size_t, wchar_t*,
                                      size_t, wchar_t*, size_t);
    if (const auto real_split = MsvcrtExport<SplitFn>("_wsplitpath_s")) {
      const wchar_t* const kPaths[] = {L"",
                                       L"C:",
                                       L"C:\\",
                                       L"C:\\dir\\file.txt",
                                       L"C:/dir/sub/file.tar.gz",
                                       L"file",
                                       L"file.",
                                       L".hidden",
                                       L"dir\\",
                                       L"dir.d\\file",
                                       L"C:file",
                                       L"CD:\\x",
                                       L":",
                                       L"..",
                                       L"C:\\a.b\\",
                                       L"x:y:z.q",
                                       L"/",
                                       L".",
                                       L"\\\\server\\share\\f.x",
                                       L"\\\\?\\C:\\dir\\f.txt"};
      const size_t kSizes[]         = {0, 1, 2, 3, 4, 5, 8, 40};
      int compared = 0, skipped = 0, different = 0, prefix_skipped = 0;
      for (const wchar_t* path : kPaths) {
        // The runtime has not always agreed with itself about a path that
        // starts with \\?\. Vista's msvcrt.dll steps over the prefix and
        // splits what follows it; Windows 10's splits the path as it stands,
        // which is what the fallback does. Either is the real function.
        const bool has_prefix = wcsncmp(path, L"\\\\?\\", 4) == 0;
        for (size_t drive : kSizes) {
          for (size_t dir : kSizes) {
            for (size_t fname : kSizes) {
              for (size_t ext : kSizes) {
                const SplitResult ours =
                    Split(fallback::_wsplitpath_s, path, drive, dir, fname, ext);
                if (ours.code != 0 && !errors_are_safe) {
                  ++skipped;
                  continue;
                }
                const SplitResult theirs = Split(real_split, path, drive, dir, fname, ext);
                ++compared;
                const auto same = [&](const SplitResult& a, const SplitResult& b) {
                  return a.code == b.code && (!drive || SameString(a.drive, b.drive, 40)) &&
                         (!dir || SameString(a.dir, b.dir, 40)) &&
                         (!fname || SameString(a.fname, b.fname, 40)) &&
                         (!ext || SameString(a.ext, b.ext, 40));
                };
                if (same(ours, theirs)) {
                  continue;
                }
                if (has_prefix &&
                    same(Split(fallback::_wsplitpath_s, path + 4, drive, dir, fname, ext),
                         theirs)) {
                  ++prefix_skipped;
                  continue;
                }
                {
                  if (++different <= 5) {
                    CHECK(false, L"_wsplitpath_s: \""
                                     << path << L"\" into buffers of " << drive << L", " << dir
                                     << L", " << fname << L", " << ext << L": msvcrt.dll gave "
                                     << theirs.code << L" \"" << (drive ? theirs.drive : L"")
                                     << L"\" \"" << (dir ? theirs.dir : L"") << L"\", the fallback "
                                     << ours.code << L" \"" << (drive ? ours.drive : L"")
                                     << L"\" \"" << (dir ? ours.dir : L"") << L"\"");
                  } else {
                    ++g_failures;
                  }
                }
              }
            }
          }
        }
      }
      std::wcout << L"    _wsplitpath_s: " << compared << L" cases compared with msvcrt.dll, "
                 << different << L" different";
      if (skipped != 0) {
        std::wcout << L" (" << skipped << L" error cases not tried: no handler to install)";
      }
      std::wcout << std::endl;
      if (prefix_skipped != 0) {
        std::wcout << L"    this msvcrt.dll steps over a \\\\?\\ prefix, which the fallback keeps ("
                   << prefix_skipped << L" cases)" << std::endl;
      }
    }

    using VswprintfFn = int(__cdecl*)(wchar_t*, size_t, const wchar_t*, va_list);
    if (const auto real_vswprintf = MsvcrtExport<VswprintfFn>("vswprintf_s")) {
      const wchar_t* const kFormats[] = {L"", L"x", L"%d", L"ab%dcd", L"%5d", L"%s|%d", L"%ls!"};
      const size_t kSizes[]           = {1, 2, 5, 6, 7, 8, 9, 20};
      const int kValues[]             = {0, 7, 123456, -5};
      int compared = 0, skipped = 0, different = 0;
      for (const wchar_t* format : kFormats) {
        for (size_t size : kSizes) {
          for (int value : kValues) {
            const bool has_string = wcschr(format, L's') != nullptr;
            wchar_t ours[24], theirs[24];
            for (int i = 0; i < 24; ++i) {
              ours[i] = theirs[i] = L'#';
            }
            errno = 0;
            const int our_result =
                has_string ? CallVswprintf(fallback::vswprintf_s, ours, size, format, L"hey", value)
                           : CallVswprintf(fallback::vswprintf_s, ours, size, format, value);
            const int our_errno = errno;
            if (our_result < 0 && !errors_are_safe) {
              ++skipped;
              continue;
            }
            errno = 0;
            const int their_result =
                has_string ? CallVswprintf(real_vswprintf, theirs, size, format, L"hey", value)
                           : CallVswprintf(real_vswprintf, theirs, size, format, value);
            const int their_errno = errno;
            ++compared;
            if (our_result != their_result || !SameString(ours, theirs, 24) ||
                (our_result < 0 && our_errno != their_errno)) {
              if (++different <= 5) {
                CHECK(false, L"vswprintf_s: \"" << format << L"\" with " << value << L" into "
                                                << size << L": msvcrt.dll gave " << their_result
                                                << L" (errno " << their_errno << L"), the fallback "
                                                << our_result << L" (errno " << our_errno << L")");
              } else {
                ++g_failures;
              }
            }
          }
        }
      }
      std::wcout << L"    vswprintf_s: " << compared << L" cases compared with msvcrt.dll, "
                 << different << L" different";
      if (skipped != 0) {
        std::wcout << L" (" << skipped << L" error cases not tried: no handler to install)";
      }
      std::wcout << std::endl;
    }

    if (set_handler != nullptr) {
      set_handler(previous);
    }
  }

  // The second batch of fallbacks: first on the corners, which a fallback
  // returns from where the real function would call the handler, and then
  // beside msvcrt.dll's own on a Windows that has them.
  void TestCrtSecureMoreFallbacks() {
    std::wcout << L"  msvcrt.dll secure functions: paths, numbers, formatting, files, the "
               << L"fallbacks" << std::endl;
    namespace fallback = ::winwrap::crt_fallback;

    {
      char text[8] = "#######";
      CHECK(fallback::_itoa_s(12345, text, 5, 10) == ERANGE && text[0] == 0,
            L"_itoa_s fallback: digits that leave no room for the terminator");
      CHECK(fallback::_itoa_s(1234, text, 5, 10) == 0 && strcmp(text, "1234") == 0,
            L"_itoa_s fallback: digits that exactly fit");
      CHECK(fallback::_itoa_s(-1, text, 2, 10) == ERANGE, L"_itoa_s fallback: no room for a sign");
      CHECK(
          fallback::_itoa_s(1, text, 8, 1) == EINVAL && fallback::_itoa_s(1, text, 8, 37) == EINVAL,
          L"_itoa_s fallback: a base outside 2 to 36");
      CHECK(fallback::_itoa_s(1, nullptr, 8, 10) == EINVAL &&
                fallback::_itoa_s(1, text, 0, 10) == EINVAL,
            L"_itoa_s fallback: no buffer");
      CHECK(fallback::_itoa_s(-255, text, 8, 10) == 0 && strcmp(text, "-255") == 0,
            L"_itoa_s fallback: a negative number in base ten");
      char wide_enough[40];
      CHECK(
          fallback::_itoa_s(-255, wide_enough, 40, 16) == 0 && strcmp(wide_enough, "ffffff01") == 0,
          L"_itoa_s fallback: a negative number in base 16 gave \"" << wide_enough << L"\"");
      CHECK(fallback::_i64toa_s(-255, wide_enough, 40, 16) == 0 &&
                strcmp(wide_enough, "ffffffffffffff01") == 0,
            L"_i64toa_s fallback: a negative number in base 16 gave \"" << wide_enough << L"\"");
    }
    {
      char path[16];
      CHECK(fallback::_makepath_s(path, 16, "cd", "dir", "name", "e") == 0 &&
                strcmp(path, "c:dir\\name.e") == 0,
            L"_makepath_s fallback gave \"" << path << L"\"");
      CHECK(
          fallback::_makepath_s(path, 16, nullptr, nullptr, nullptr, nullptr) == 0 && path[0] == 0,
          L"_makepath_s fallback: no pieces at all");
      CHECK(fallback::_makepath_s(path, 16, "", "dir\\", "", ".e") == 0 &&
                strcmp(path, "dir\\.e") == 0,
            L"_makepath_s fallback: a slash and a dot already there gave \"" << path << L"\"");
      strcpy(path, "###");
      CHECK(fallback::_makepath_s(path, 8, "c", "dir", "name", "e") == ERANGE && path[0] == 0,
            L"_makepath_s fallback: a path that does not fit");
      CHECK(fallback::_makepath_s(path, 13, "c", "dir", "name", "e") == 0,
            L"_makepath_s fallback: a path that exactly fits");
      CHECK(fallback::_makepath_s(path, 12, "c", "dir", "name", "e") == ERANGE,
            L"_makepath_s fallback: a path one character too long");
    }
    {
      char drive[4], dir[16], fname[16], ext[8];
      CHECK(fallback::_splitpath_s("C:\\a.b\\c.d.e", drive, 4, dir, 16, fname, 16, ext, 8) == 0 &&
                strcmp(drive, "C:") == 0 && strcmp(dir, "\\a.b\\") == 0 &&
                strcmp(fname, "c.d") == 0 && strcmp(ext, ".e") == 0,
            L"_splitpath_s fallback");
      CHECK(fallback::_splitpath_s("C:\\dir\\file.txt", drive, 4, dir, 4, fname, 16, ext, 8) ==
                    ERANGE &&
                drive[0] == 0 && fname[0] == 0,
            L"_splitpath_s fallback: a directory that does not fit empties every piece");
    }
    {
      char* context = nullptr;
      errno         = 0;
      CHECK(fallback::strtok_s(nullptr, ",", &context) == nullptr && errno == EINVAL,
            L"strtok_s fallback: nothing to continue from");
      char text[] = ",,,";
      CHECK(fallback::strtok_s(text, ",", &context) == nullptr,
            L"strtok_s fallback: only delimiters");
      char whole[]      = "abc";
      const char* token = fallback::strtok_s(whole, ",", &context);
      CHECK(token && strcmp(token, "abc") == 0 &&
                fallback::strtok_s(nullptr, ",", &context) == nullptr,
            L"strtok_s fallback: no delimiter in the string");
    }
    {
      char unterminated[4] = {'A', 'B', 'C', 'D'};
      CHECK(fallback::_strlwr_s(unterminated, 4) == EINVAL && unterminated[0] == 0,
            L"_strlwr_s fallback: a string that does not end inside its size");
      CHECK(fallback::_strupr_s(nullptr, 4) == EINVAL, L"_strupr_s fallback: null");
    }
    {
      const auto format = [](char* dest, size_t size, size_t count, const char* text, ...) {
        va_list arguments;
        va_start(arguments, text);
        const int result =
            ::winwrap::crt_fallback::_vsnprintf_s(dest, size, count, text, arguments);
        va_end(arguments);
        return result;
      };
      char text[8] = "#######";
      errno        = 0;
      CHECK(format(text, 8, 8, "%s", "0123456789") == -1 && text[0] == 0 && errno == ERANGE,
            L"_vsnprintf_s fallback: output that does not fit should be -1, ERANGE and an empty "
            L"buffer");
      CHECK(format(text, 8, 7, "%s", "0123456789") == -1 && strcmp(text, "0123456") == 0,
            L"_vsnprintf_s fallback: a count of one less than the buffer cuts there");
      CHECK(format(text, 8, 8, "%s", "0123456") == 7 && strcmp(text, "0123456") == 0,
            L"_vsnprintf_s fallback: output that exactly fits");
      CHECK(format(text, 8, 3, "%s", "012") == 3 && strcmp(text, "012") == 0,
            L"_vsnprintf_s fallback: output of exactly the count");
      CHECK(format(nullptr, 0, 0, "%s", "x") == 0, L"_vsnprintf_s fallback: nothing to nowhere");
      CHECK(format(text, 8, 8, nullptr) == -1, L"_vsnprintf_s fallback: null format");
    }
    {
      FILE* file = reinterpret_cast<FILE*>(1);
      CHECK(fallback::fopen_s(&file, nullptr, "r") == EINVAL && file == nullptr,
            L"fopen_s fallback: null name");
      CHECK(fallback::fopen_s(nullptr, "x", "r") == EINVAL, L"fopen_s fallback: nowhere to put it");
    }
    {
      wchar_t wide[4]  = L"###";
      size_t converted = 99;
      CHECK(fallback::mbstowcs_s(&converted, wide, 4, "abcdef", 6) == ERANGE && wide[0] == 0 &&
                converted == 0,
            L"mbstowcs_s fallback: a string that does not fit");
      CHECK(fallback::mbstowcs_s(&converted, wide, 4, "abcdef", 3) == 0 && converted == 4 &&
                wcscmp(wide, L"abc") == 0,
            L"mbstowcs_s fallback: a count that exactly fits reported " << converted);
      CHECK(fallback::mbstowcs_s(&converted, wide, 0, "a", 1) == EINVAL &&
                fallback::mbstowcs_s(&converted, nullptr, 4, "a", 1) == EINVAL,
            L"mbstowcs_s fallback: a buffer without a size, and a size without a buffer");
      char narrow[4] = "###";
      CHECK(fallback::wcstombs_s(&converted, narrow, 4, L"abcdef", _TRUNCATE) == STRUNCATE &&
                converted == 4 && strcmp(narrow, "abc") == 0,
            L"wcstombs_s fallback: _TRUNCATE reported " << converted);
    }

    // The sharing the fallback asks for itself, which the system's function
    // is not there to show on XP.
    {
      wchar_t path[MAX_PATH] = {};
      HANDLE made            = MakeTempFile(path, 0, 0);
      if (made != INVALID_HANDLE_VALUE) {
        ::CloseHandle(made);
        FILE* writer = nullptr;
        FILE* second = nullptr;
        CHECK(fallback::_wfopen_s(&writer, path, L"r+") == 0 && writer != nullptr,
              L"_wfopen_s fallback: could not open for update");
        CHECK(fallback::_wfopen_s(&second, path, L"r") != 0 && second == nullptr,
              L"_wfopen_s fallback: opened a file that is open for update");
        if (second) {
          fclose(second);
        }
        if (writer) {
          fclose(writer);
        }
        FILE* reader = nullptr;
        second       = nullptr;
        CHECK(fallback::_wfopen_s(&reader, path, L"r") == 0 &&
                  fallback::_wfopen_s(&second, path, L"rb") == 0,
              L"_wfopen_s fallback: two readers of one file");
        writer = nullptr;
        CHECK(fallback::_wfopen_s(&writer, path, L"a") != 0 && writer == nullptr,
              L"_wfopen_s fallback: opened for writing a file that is being read");
        for (FILE* file : {reader, second, writer}) {
          if (file) {
            fclose(file);
          }
        }
        ::DeleteFileW(path);
      }
    }

    // --- Beside msvcrt.dll's own -------------------------------------------
    //
    // Only calls the real function returns from by itself: an error case
    // would end the test, there being no handler to install in msvcrt.dll.
    // Not on Wine, as for the first batch.
    if (IsRunningOnWine()) {
      std::wcout << L"    Not compared with msvcrt.dll: this one is Wine's" << std::endl;
      return;
    }
    {
      using ToNarrow         = errno_t(__cdecl*)(long long, char*, size_t, int);
      using IntToNarrow      = errno_t(__cdecl*)(int, char*, size_t, int);
      const auto real_itoa   = MsvcrtExport<IntToNarrow>("_itoa_s");
      const auto real_i64toa = MsvcrtExport<ToNarrow>("_i64toa_s");
      if (real_itoa && real_i64toa) {
        const long long kValues[] = {0,
                                     1,
                                     -1,
                                     9,
                                     10,
                                     35,
                                     36,
                                     255,
                                     -255,
                                     2147483647LL,
                                     -2147483647LL - 1,
                                     9223372036854775807LL,
                                     -9223372036854775807LL - 1};
        int compared = 0, different = 0;
        for (const long long value : kValues) {
          for (int radix = 2; radix <= 36; ++radix) {
            for (const size_t size : {size_t{2}, size_t{9}, size_t{12}, size_t{34}, size_t{70}}) {
              char ours[72] = {}, theirs[72] = {};
              if (fallback::_i64toa_s(value, ours, size, radix) == 0) {
                ++compared;
                if (real_i64toa(value, theirs, size, radix) != 0 || strcmp(ours, theirs) != 0) {
                  ++different;
                }
              }
              const int small = static_cast<int>(value);
              if (fallback::_itoa_s(small, ours, size, radix) == 0) {
                ++compared;
                if (real_itoa(small, theirs, size, radix) != 0 || strcmp(ours, theirs) != 0) {
                  ++different;
                }
              }
            }
          }
        }
        CHECK(different == 0, L"_itoa_s and _i64toa_s differ from msvcrt.dll's");
        std::wcout << L"    _itoa_s, _i64toa_s: " << compared
                   << L" cases compared with msvcrt.dll, " << different << L" different"
                   << std::endl;
      } else {
        std::wcout << L"    _itoa_s: not in this msvcrt.dll, nothing to compare with" << std::endl;
      }
    }
    {
      using MakeFn =
          errno_t(__cdecl*)(char*, size_t, const char*, const char*, const char*, const char*);
      if (const auto real_make = MsvcrtExport<MakeFn>("_makepath_s")) {
        const char* const kDrives[] = {nullptr, "", "c", "c:", "cd"};
        const char* const kDirs[]   = {nullptr, "", "dir", "dir\\", "dir/", "\\a\\b"};
        const char* const kNames[]  = {nullptr, "", "name", "na.me"};
        const char* const kExts[]   = {nullptr, "", "e", ".e", ".tar.gz"};
        int compared = 0, different = 0;
        for (const char* drive : kDrives) {
          for (const char* dir : kDirs) {
            for (const char* name : kNames) {
              for (const char* ext : kExts) {
                for (const size_t size :
                     {size_t{1}, size_t{4}, size_t{9}, size_t{14}, size_t{40}}) {
                  char ours[40] = {}, theirs[40] = {};
                  if (fallback::_makepath_s(ours, size, drive, dir, name, ext) != 0) {
                    continue;
                  }
                  ++compared;
                  if (real_make(theirs, size, drive, dir, name, ext) != 0 ||
                      strcmp(ours, theirs) != 0) {
                    if (++different <= 3) {
                      CHECK(false, L"_makepath_s into " << size << L": msvcrt.dll gave \"" << theirs
                                                        << L"\", the fallback \"" << ours << L"\"");
                    } else {
                      ++g_failures;
                    }
                  }
                }
              }
            }
          }
        }
        std::wcout << L"    _makepath_s: " << compared << L" cases compared with msvcrt.dll, "
                   << different << L" different" << std::endl;
      } else {
        std::wcout << L"    _makepath_s: not in this msvcrt.dll, nothing to compare with"
                   << std::endl;
      }
    }
    {
      using FormatFn = int(__cdecl*)(char*, size_t, size_t, const char*, ...);
      if (const auto real_format = MsvcrtExport<FormatFn>("_snprintf_s")) {
        const auto ours_format = [](char* dest, size_t size, size_t count, const char* text, ...) {
          va_list arguments;
          va_start(arguments, text);
          const int result =
              ::winwrap::crt_fallback::_vsnprintf_s(dest, size, count, text, arguments);
          va_end(arguments);
          return result;
        };
        const size_t kCounts[] = {0, 1, 3, 4, 5, 7, 8, 40, _TRUNCATE};
        int compared = 0, skipped = 0, different = 0;
        for (const char* text : {"", "a", "abc", "abcd", "abcdefg", "abcdefgh", "abcdefghijkl"}) {
          for (const size_t size : {size_t{1}, size_t{4}, size_t{5}, size_t{8}, size_t{16}}) {
            for (const size_t count : kCounts) {
              char ours[16], theirs[16];
              memset(ours, '#', sizeof(ours));
              memset(theirs, '#', sizeof(theirs));
              errno          = 0;
              const int mine = ours_format(ours, size, count, "%s", text);
              if (mine == -1 && errno == ERANGE) {
                ++skipped;
                continue;
              }
              ++compared;
              const int real = real_format(theirs, size, count, "%s", text);
              if (mine != real || !SameString(ours, theirs, 16)) {
                if (++different <= 3) {
                  CHECK(false, L"_snprintf_s of \""
                                   << text << L"\" into " << size << L" with a count of " << count
                                   << L": msvcrt.dll gave " << real << L", the fallback " << mine);
                } else {
                  ++g_failures;
                }
              }
            }
          }
        }
        std::wcout << L"    _snprintf_s: " << compared << L" cases compared with msvcrt.dll, "
                   << different << L" different (" << skipped << L" error cases not tried)"
                   << std::endl;
      } else {
        std::wcout << L"    _snprintf_s: not in this msvcrt.dll, nothing to compare with"
                   << std::endl;
      }
    }
    {
      using ConvertFn = errno_t(__cdecl*)(size_t*, wchar_t*, size_t, const char*, size_t);
      if (const auto real_convert = MsvcrtExport<ConvertFn>("mbstowcs_s")) {
        const size_t kCounts[] = {0, 1, 3, 4, 7, 40, _TRUNCATE};
        int compared = 0, skipped = 0, different = 0;
        for (const char* text : {"", "a", "abc", "abcd", "abcdefgh"}) {
          for (const size_t size : {size_t{0}, size_t{1}, size_t{4}, size_t{5}, size_t{16}}) {
            for (const size_t count : kCounts) {
              wchar_t ours[16], theirs[16];
              for (int i = 0; i < 16; ++i) {
                ours[i] = theirs[i] = L'#';
              }
              size_t ours_count = 99, their_count = 99;
              const errno_t mine =
                  fallback::mbstowcs_s(&ours_count, size ? ours : nullptr, size, text, count);
              if (mine != 0 && mine != STRUNCATE) {
                ++skipped;
                continue;
              }
              ++compared;
              const errno_t real =
                  real_convert(&their_count, size ? theirs : nullptr, size, text, count);
              if (mine != real || ours_count != their_count ||
                  (size && !SameString(ours, theirs, 16))) {
                if (++different <= 3) {
                  CHECK(false, L"mbstowcs_s of \""
                                   << text << L"\" into " << size << L" with a count of " << count
                                   << L": msvcrt.dll gave " << real << L" and " << their_count
                                   << L", the fallback " << mine << L" and " << ours_count);
                } else {
                  ++g_failures;
                }
              }
            }
          }
        }
        std::wcout << L"    mbstowcs_s: " << compared << L" cases compared with msvcrt.dll, "
                   << different << L" different (" << skipped << L" error cases not tried)"
                   << std::endl;
      } else {
        std::wcout << L"    mbstowcs_s: not in this msvcrt.dll, nothing to compare with"
                   << std::endl;
      }
    }
  }

  // The third batch of fallbacks.
  void TestCrtSecureStreamsFallbacks() {
    std::wcout << L"  msvcrt.dll secure functions: streams, the environment, sorting, the "
               << L"fallbacks" << std::endl;
    namespace fallback = ::winwrap::crt_fallback;
    {
      const auto print = [](FILE* stream, const char* text, ...) {
        va_list arguments;
        va_start(arguments, text);
        const int result = ::winwrap::crt_fallback::vfprintf_s(stream, text, arguments);
        va_end(arguments);
        return result;
      };
      const auto wide_print = [](FILE* stream, const wchar_t* text, ...) {
        va_list arguments;
        va_start(arguments, text);
        const int result = ::winwrap::crt_fallback::vfwprintf_s(stream, text, arguments);
        va_end(arguments);
        return result;
      };
      errno = 0;
      CHECK(print(nullptr, "x") == -1 && errno == EINVAL, L"vfprintf_s fallback: no stream");
      wchar_t path[MAX_PATH] = {};
      HANDLE made            = MakeTempFile(path, 0, 0);
      if (made != INVALID_HANDLE_VALUE) {
        ::CloseHandle(made);
        if (FILE* file = _wfopen(path, L"w")) {
          CHECK(print(file, nullptr) == -1, L"vfprintf_s fallback: no format");
          // The runtime's own reading of a format: %I64d is its, and %s in a
          // wide format is a wide string.
          const int narrow = print(file, "%I64d-%s\n", 5000000000LL, "ok");
          fclose(file);
          CHECK(narrow == 14 && FirstLineOf(path) == "5000000000-ok",
                L"vfprintf_s fallback returned " << narrow);
        }
        if (FILE* file = _wfopen(path, L"w")) {
          const int wide = wide_print(file, L"%s-%d\n", L"wide", 7);
          fclose(file);
          CHECK(wide == 7 && FirstLineOf(path) == "wide-7",
                L"vfwprintf_s fallback returned " << wide);
        }
        FILE* moved = reinterpret_cast<FILE*>(1);
        CHECK(fallback::freopen_s(&moved, "x", "w", nullptr) == EINVAL && moved == nullptr,
              L"freopen_s fallback: no stream to reopen");
        ::DeleteFileW(path);
      }
    }
    {
      CHECK(fallback::_putenv_s("WW_TEST_FALLBACK", "abc") == 0, L"_putenv_s fallback");
      wchar_t value[8] = L"###";
      size_t needed    = 0;
      CHECK(fallback::_wgetenv_s(&needed, value, 8, L"WW_TEST_FALLBACK") == 0 && needed == 4 &&
                wcscmp(value, L"abc") == 0,
            L"_wgetenv_s fallback reported " << needed);
      CHECK(fallback::_wgetenv_s(&needed, value, 3, L"WW_TEST_FALLBACK") == ERANGE && needed == 4 &&
                value[0] == 0,
            L"_wgetenv_s fallback: a buffer too small should be ERANGE and say what it takes");
      needed = 0;
      CHECK(fallback::_wgetenv_s(&needed, nullptr, 0, L"WW_TEST_FALLBACK") == 0 && needed == 4,
            L"_wgetenv_s fallback: asked for the size alone reported " << needed);
      CHECK(
          fallback::_wgetenv_s(&needed, value, 8, L"WW_TEST_NO_SUCH_VARIABLE") == 0 && needed == 0,
          L"_wgetenv_s fallback: a variable that is not there is not an error");
      CHECK(fallback::_wgetenv_s(nullptr, value, 8, L"x") == EINVAL &&
                fallback::_wgetenv_s(&needed, value, 0, L"x") == EINVAL,
            L"_wgetenv_s fallback: nowhere to report to, and a buffer without a size");
      CHECK(fallback::_wputenv_s(L"WW_TEST_FALLBACK", L"") == 0 &&
                fallback::_wgetenv_s(&needed, value, 8, L"WW_TEST_FALLBACK") == 0 && needed == 0,
            L"_wputenv_s fallback: an empty value removes the variable");
      CHECK(fallback::_putenv_s(nullptr, "x") == EINVAL &&
                fallback::_putenv_s("x", nullptr) == EINVAL &&
                fallback::_putenv_s("", "x") == EINVAL,
            L"_putenv_s fallback: no name, no value, an empty name");
    }
    {
      // Every length from none to a few dozen, in a scrambled order with
      // repeats, sorted and then searched for every value in and out of it.
      int out_of_order = 0, not_found = 0, wrongly_found = 0;
      for (int count = 0; count <= 40; ++count) {
        int values[40];
        for (int i = 0; i < count; ++i) {
          values[i] = (i * 37 + 11) % 23 * 2;
        }
        int asked = 0;
        fallback::qsort_s(values, static_cast<size_t>(count), sizeof(int), CompareIntsCounting,
                          &asked);
        for (int i = 1; i < count; ++i) {
          if (values[i - 1] > values[i]) {
            ++out_of_order;
          }
        }
        for (int key = -1; key <= 47; ++key) {
          bool present = false;
          for (int i = 0; i < count; ++i) {
            present = present || values[i] == key;
          }
          const void* found = fallback::bsearch_s(&key, values, static_cast<size_t>(count),
                                                  sizeof(int), CompareIntsCounting, &asked);
          if (present && (found == nullptr || *static_cast<const int*>(found) != key)) {
            ++not_found;
          }
          if (!present && found != nullptr) {
            ++wrongly_found;
          }
        }
      }
      CHECK(out_of_order == 0, L"qsort_s fallback left " << out_of_order << L" pairs out of order");
      CHECK(not_found == 0 && wrongly_found == 0, L"bsearch_s fallback missed "
                                                      << not_found << L" values and found "
                                                      << wrongly_found << L" that were not there");
      int value = 1, asked = 0;
      errno = 0;
      fallback::qsort_s(&value, 1, 0, CompareIntsCounting, &asked);
      CHECK(errno == EINVAL, L"qsort_s fallback: elements of no size");
      CHECK(fallback::bsearch_s(&value, &value, 1, sizeof(int), nullptr, &asked) == nullptr,
            L"bsearch_s fallback: no comparison");
    }

    // --- Beside msvcrt.dll's own -------------------------------------------
    //
    // As for the first batch: where msvcrt.dll has the real functions, and
    // not on Wine. The calls the real functions refuse are only made where a
    // handler can be installed for them to return from.
    if (IsRunningOnWine()) {
      std::wcout << L"    Not compared with msvcrt.dll: this one is Wine's" << std::endl;
      return;
    }
    using Handler =
        void(__cdecl*)(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, uintptr_t);
    const auto set_handler =
        MsvcrtExport<Handler(__cdecl*)(Handler)>("_set_invalid_parameter_handler");
    Handler previous = nullptr;
    if (set_handler != nullptr) {
      previous = set_handler(IgnoreInvalidParameter);
    }
    const bool errors_are_safe = set_handler != nullptr;
    {
      using GetFn = errno_t(__cdecl*)(size_t*, wchar_t*, size_t, const wchar_t*);
      if (const auto real_get = MsvcrtExport<GetFn>("_wgetenv_s")) {
        fallback::_putenv_s("WW_TEST_COMPARE", "abcdef");
        int compared       = 0;
        const auto compare = [&](const wchar_t* what, bool with_needed, bool with_dest, size_t size,
                                 const wchar_t* name) {
          wchar_t ours[16], theirs[16];
          for (int i = 0; i < 16; ++i) {
            ours[i] = theirs[i] = L'#';
          }
          size_t ours_needed = 99, their_needed = 99;
          const errno_t mine = fallback::_wgetenv_s(with_needed ? &ours_needed : nullptr,
                                                    with_dest ? ours : nullptr, size, name);
          const errno_t real = real_get(with_needed ? &their_needed : nullptr,
                                        with_dest ? theirs : nullptr, size, name);
          ++compared;
          CHECK(mine == real && ours_needed == their_needed && SameString(ours, theirs, 16),
                L"_wgetenv_s, " << what << L": msvcrt.dll gave " << real << L" and " << their_needed
                                << L" and left '" << theirs[0] << L"' first, the fallback " << mine
                                << L" and " << ours_needed << L" and '" << ours[0] << L"'");
        };
        const wchar_t* const kName = L"WW_TEST_COMPARE";
        compare(L"room to spare", true, true, 16, kName);
        compare(L"exactly enough room", true, true, 7, kName);
        compare(L"one short", true, true, 6, kName);
        compare(L"a buffer of 3", true, true, 3, kName);
        compare(L"a buffer of 1", true, true, 1, kName);
        compare(L"asked for the size alone", true, false, 0, kName);
        compare(L"no such variable", true, true, 16, L"WW_TEST_NO_SUCH_VARIABLE");
        compare(L"no such variable, size alone", true, false, 0, L"WW_TEST_NO_SUCH_VARIABLE");
        if (errors_are_safe) {
          compare(L"nowhere to report the size", false, true, 16, kName);
          compare(L"a size without a buffer", true, false, 4, kName);
          compare(L"a buffer without a size", true, true, 0, kName);
          compare(L"no name", true, true, 16, nullptr);
        }
        fallback::_putenv_s("WW_TEST_COMPARE", "");
        std::wcout << L"    _wgetenv_s: " << compared << L" cases compared with msvcrt.dll"
                   << (errors_are_safe ? L"" : L" (error cases not tried)") << std::endl;
      } else {
        std::wcout << L"    _wgetenv_s: not in this msvcrt.dll, nothing to compare with"
                   << std::endl;
      }
    }
    {
      // Each sets a variable of its own, and the two are then read back: the
      // return values and what became of the environment should both agree.
      using PutFn              = errno_t(__cdecl*)(const char*, const char*);
      using WidePutFn          = errno_t(__cdecl*)(const wchar_t*, const wchar_t*);
      const auto real_put      = MsvcrtExport<PutFn>("_putenv_s");
      const auto real_wide_put = MsvcrtExport<WidePutFn>("_wputenv_s");
      if (real_put && real_wide_put) {
        int compared       = 0;
        const auto compare = [&](const wchar_t* what, auto ours_put, auto their_put, auto read,
                                 const auto& ours_base, const auto& their_base, const auto& suffix,
                                 const auto& value) {
          const auto ours_name         = ours_base + suffix;
          const auto their_name        = their_base + suffix;
          const errno_t mine           = ours_put(ours_name.c_str(), value.c_str());
          const errno_t real           = their_put(their_name.c_str(), value.c_str());
          const auto* const ours_now   = read(ours_base.c_str());
          const auto* const theirs_now = read(their_base.c_str());
          const bool same_state =
              (ours_now == nullptr) == (theirs_now == nullptr) &&
              (ours_now == nullptr || std::decay_t<decltype(ours_base)>(ours_now) == theirs_now);
          ++compared;
          CHECK(mine == real && same_state,
                what << L": msvcrt.dll gave " << real << L", the fallback " << mine
                     << (same_state ? L"" : L", and the variables were left different"));
        };
        using S = std::string;
        using W = std::wstring;
        const S narrow_ours("WW_CMP_O"), narrow_theirs("WW_CMP_T");
        const W wide_ours(L"WW_CMP_WO"), wide_theirs(L"WW_CMP_WT");
        const auto narrow = [&](const wchar_t* what, const char* suffix, const char* value) {
          compare(what, fallback::_putenv_s, real_put, ::getenv, narrow_ours, narrow_theirs,
                  S(suffix), S(value));
        };
        const auto wide = [&](const wchar_t* what, const wchar_t* suffix, const wchar_t* value) {
          compare(what, fallback::_wputenv_s, real_wide_put, ::_wgetenv, wide_ours, wide_theirs,
                  W(suffix), W(value));
        };
        narrow(L"_putenv_s, a new variable", "", "abc");
        narrow(L"_putenv_s, a new value", "", "defgh");
        narrow(L"_putenv_s, a value with an equals sign", "", "a=b");
        narrow(L"_putenv_s, an empty value", "", "");
        narrow(L"_putenv_s, an empty value for a variable that is not there", "", "");
        narrow(L"_putenv_s, a name with an equals sign", "=Q", "x");
        narrow(L"_putenv_s, removing it again", "", "");
        wide(L"_wputenv_s, a new variable", L"", L"abc");
        wide(L"_wputenv_s, a new value", L"", L"defgh");
        wide(L"_wputenv_s, an empty value", L"", L"");
        wide(L"_wputenv_s, a name with an equals sign", L"=Q", L"x");
        wide(L"_wputenv_s, removing it again", L"", L"");
        if (errors_are_safe) {
          const auto codes = [&](const wchar_t* what, const char* name, const char* value) {
            const errno_t mine = fallback::_putenv_s(name, value);
            const errno_t real = real_put(name, value);
            ++compared;
            CHECK(mine == real, L"_putenv_s, " << what << L": msvcrt.dll gave " << real
                                               << L", the fallback " << mine);
          };
          codes(L"no name", nullptr, "x");
          codes(L"no value", "WW_CMP_O", nullptr);
          codes(L"an empty name", "", "x");
          codes(L"an empty name and value", "", "");
        }
        std::wcout << L"    _putenv_s, _wputenv_s: " << compared
                   << L" cases compared with msvcrt.dll"
                   << (errors_are_safe ? L"" : L" (error cases not tried)") << std::endl;
      } else {
        std::wcout << L"    _putenv_s: not in this msvcrt.dll, nothing to compare with"
                   << std::endl;
      }
    }
    {
      using CompareFn = int(__cdecl*)(void*, const void*, const void*);
      using SortFn    = void(__cdecl*)(void*, size_t, size_t, CompareFn, void*);
      using SearchFn  = void*(__cdecl*)(const void*, const void*, size_t, size_t, CompareFn, void*);
      const auto real_sort   = MsvcrtExport<SortFn>("qsort_s");
      const auto real_search = MsvcrtExport<SearchFn>("bsearch_s");
      if (real_sort && real_search) {
        // Whole numbers: two that compare equal are the same bytes, so the
        // sorted arrays must be identical whatever order equals were left in.
        // The search is over runs of equal values, where which of them is
        // found is the thing compared.
        int sorted = 0, sorted_differently = 0, searched = 0, found_differently = 0;
        for (int count = 0; count <= 40; ++count) {
          for (const int modulus : {41, 23, 5, 1}) {
            int ours[40], theirs[40];
            for (int i = 0; i < count; ++i) {
              ours[i] = theirs[i] = (i * 37 + 11) % modulus;
            }
            int asked = 0;
            fallback::qsort_s(ours, static_cast<size_t>(count), sizeof(int), CompareIntsCounting,
                              &asked);
            real_sort(theirs, static_cast<size_t>(count), sizeof(int), CompareIntsCounting, &asked);
            ++sorted;
            if (count != 0 && memcmp(ours, theirs, static_cast<size_t>(count) * sizeof(int)) != 0) {
              ++sorted_differently;
              continue;
            }
            for (int key = -1; key <= modulus; ++key) {
              const void* const mine = fallback::bsearch_s(
                  &key, ours, static_cast<size_t>(count), sizeof(int), CompareIntsCounting, &asked);
              const void* const real = real_search(&key, ours, static_cast<size_t>(count),
                                                   sizeof(int), CompareIntsCounting, &asked);
              ++searched;
              if (mine != real) {
                ++found_differently;
              }
            }
          }
        }
        CHECK(sorted_differently == 0,
              L"qsort_s: " << sorted_differently << L" arrays sorted differently by msvcrt.dll");
        CHECK(found_differently == 0,
              L"bsearch_s: " << found_differently
                             << L" searches found a different element than msvcrt.dll's");
        int key = 1, asked = 0;
        CHECK(fallback::bsearch_s(&key, nullptr, 0, sizeof(int), CompareIntsCounting, &asked) ==
                  real_search(&key, nullptr, 0, sizeof(int), CompareIntsCounting, &asked),
              L"bsearch_s of no array differs from msvcrt.dll's");
        if (errors_are_safe) {
          int value             = 1;
          const auto sort_errno = [&](bool real, void* base, size_t count, size_t width,
                                      CompareFn compare) {
            errno = 0;
            if (real) {
              real_sort(base, count, width, compare, &asked);
            } else {
              fallback::qsort_s(base, count, width, compare, &asked);
            }
            return errno;
          };
          const auto search_same = [&](const void* base, size_t count, size_t width,
                                       CompareFn compare) {
            errno              = 0;
            const void* mine   = fallback::bsearch_s(&key, base, count, width, compare, &asked);
            const int my_errno = errno;
            errno              = 0;
            const void* real   = real_search(&key, base, count, width, compare, &asked);
            return mine == real && my_errno == errno;
          };
          CHECK(sort_errno(false, &value, 1, 0, CompareIntsCounting) ==
                    sort_errno(true, &value, 1, 0, CompareIntsCounting),
                L"qsort_s, elements of no size: errno differs from msvcrt.dll's");
          CHECK(sort_errno(false, &value, 1, sizeof(int), nullptr) ==
                    sort_errno(true, &value, 1, sizeof(int), nullptr),
                L"qsort_s, no comparison: errno differs from msvcrt.dll's");
          CHECK(sort_errno(false, nullptr, 1, sizeof(int), CompareIntsCounting) ==
                    sort_errno(true, nullptr, 1, sizeof(int), CompareIntsCounting),
                L"qsort_s, no array: errno differs from msvcrt.dll's");
          CHECK(sort_errno(false, nullptr, 0, sizeof(int), CompareIntsCounting) ==
                    sort_errno(true, nullptr, 0, sizeof(int), CompareIntsCounting),
                L"qsort_s, no array and no elements: errno differs from msvcrt.dll's");
          CHECK(search_same(&value, 1, 0, CompareIntsCounting),
                L"bsearch_s, elements of no size: differs from msvcrt.dll's");
          CHECK(search_same(&value, 1, sizeof(int), nullptr),
                L"bsearch_s, no comparison: differs from msvcrt.dll's");
          CHECK(search_same(nullptr, 1, sizeof(int), CompareIntsCounting),
                L"bsearch_s, no array: differs from msvcrt.dll's");
        }
        std::wcout << L"    qsort_s: " << sorted << L" arrays compared with msvcrt.dll, "
                   << sorted_differently << L" different; bsearch_s: " << searched << L" searches, "
                   << found_differently << L" different"
                   << (errors_are_safe ? L"" : L" (error cases not tried)") << std::endl;
      } else {
        std::wcout << L"    qsort_s: not in this msvcrt.dll, nothing to compare with" << std::endl;
      }
    }
    {
      // The return value, and what the caller's pointer holds afterwards. A
      // stream is opened afresh for every call, a reopening that fails having
      // closed the one it was given.
      using ReopenFn         = errno_t(__cdecl*)(FILE**, const char*, const char*, FILE*);
      using WideReopenFn     = errno_t(__cdecl*)(FILE**, const wchar_t*, const wchar_t*, FILE*);
      const auto real_reopen = MsvcrtExport<ReopenFn>("freopen_s");
      const auto real_wide_reopen = MsvcrtExport<WideReopenFn>("_wfreopen_s");
      wchar_t path[MAX_PATH] = {}, other[MAX_PATH] = {};
      HANDLE made =
          real_reopen && real_wide_reopen ? MakeTempFile(path, 0, 0) : INVALID_HANDLE_VALUE;
      HANDLE second =
          made != INVALID_HANDLE_VALUE ? MakeTempFile(other, 0, 0) : INVALID_HANDLE_VALUE;
      if (made != INVALID_HANDLE_VALUE) {
        ::CloseHandle(made);
      }
      if (second != INVALID_HANDLE_VALUE) {
        ::CloseHandle(second);
        int compared = 0;
        // `closes` says whether the call is one that takes the stream away,
        // whether or not it then opens anything.
        const auto compare = [&](const wchar_t* what, bool with_out, const wchar_t* name,
                                 const wchar_t* mode, bool with_stream, bool closes) {
          errno_t results[2]  = {};
          bool same_stream[2] = {}, null_out[2] = {};
          for (int real = 0; real < 2; ++real) {
            FILE* const stream = with_stream ? _wfopen(path, L"r") : nullptr;
            FILE* out          = reinterpret_cast<FILE*>(1);
            results[real] =
                real ? real_wide_reopen(with_out ? &out : nullptr, name, mode, stream)
                     : fallback::_wfreopen_s(with_out ? &out : nullptr, name, mode, stream);
            same_stream[real] = out == stream;
            null_out[real]    = out == nullptr;
            // Closed before the other is asked: the real one opens unshared.
            if (out != nullptr && out != reinterpret_cast<FILE*>(1)) {
              fclose(out);
            } else if (stream != nullptr && !closes) {
              fclose(stream);
            }
          }
          ++compared;
          CHECK(results[0] == results[1] && same_stream[0] == same_stream[1] &&
                    null_out[0] == null_out[1],
                L"_wfreopen_s, " << what << L": msvcrt.dll gave " << results[1]
                                 << (null_out[1] ? L" and a null stream" : L" and a stream")
                                 << L", the fallback " << results[0]
                                 << (null_out[0] ? L" and a null stream" : L" and a stream"));
        };
        const std::wstring missing = std::wstring(path) + L"\\f.txt";
        compare(L"onto another file", true, other, L"w", true, true);
        compare(L"onto another file to read", true, other, L"r", true, true);
        compare(L"onto a path that is not there", true, missing.c_str(), L"r", true, true);
        if (errors_are_safe) {
          compare(L"no stream", true, other, L"w", false, false);
          compare(L"nowhere to put the stream", false, other, L"w", true, false);
          compare(L"no name", true, nullptr, L"w", true, false);
          compare(L"no mode", true, other, nullptr, true, false);
          compare(L"an empty name", true, L"", L"w", true, false);
          FILE* ours_out     = reinterpret_cast<FILE*>(1);
          FILE* theirs_out   = reinterpret_cast<FILE*>(1);
          const errno_t mine = fallback::freopen_s(&ours_out, "x", "w", nullptr);
          const errno_t real = real_reopen(&theirs_out, "x", "w", nullptr);
          ++compared;
          CHECK(mine == real && ours_out == theirs_out,
                L"freopen_s, no stream: msvcrt.dll gave " << real << L", the fallback " << mine);
        }
        ::DeleteFileW(other);
        std::wcout << L"    freopen_s, _wfreopen_s: " << compared
                   << L" cases compared with msvcrt.dll"
                   << (errors_are_safe ? L"" : L" (error cases not tried)") << std::endl;
      } else if (!real_reopen || !real_wide_reopen) {
        std::wcout << L"    freopen_s: not in this msvcrt.dll, nothing to compare with"
                   << std::endl;
      }
      if (path[0] != 0) {
        ::DeleteFileW(path);
      }
    }
    if (set_handler != nullptr) {
      set_handler(previous);
    }
  }

 #endif // defined(WINWRAP_STATIC)

#endif // defined(WINWRAP_CRT_THUNKS)

  // Where std::wcout writes: straight to the console as UTF-16, or to
  // whatever else stdout is, a file, a pipe, the log of a CI run, as UTF-8.
  //
  // The C runtime is left out of it because no one way through it works in
  // every runtime this test is built against. Left alone, std::wcout converts
  // through the C locale, which is ASCII-only: a path or locale name with a
  // character outside ASCII does not merely print wrong, it fails the
  // conversion, sets badbit and silences every later line, so a non-English
  // user profile would hide most of the run. _setmode with _O_U16TEXT cures
  // that in the UCRT, is refused by msvcrt.dll before Vista, and from Vista
  // makes msvcrt.dll stop after the first write to a console. And redirected,
  // it is UTF-16 in a log that is read as UTF-8.
  //
  // Text goes out at each end of line and at each flush, so a line is on the
  // screen before the test it announces can hang or crash. A write never
  // fails as far as the stream is told: losing output is better than losing
  // all of it from there on.
  class WinOutput : public std::wstreambuf {
   public:
    WinOutput() : handle_(::GetStdHandle(STD_OUTPUT_HANDLE)) {
      DWORD mode  = 0;
      is_console_ = ::GetConsoleMode(handle_, &mode) != FALSE;
      ::InitializeCriticalSection(&lock_);
    }

   protected:
    int_type overflow(int_type ch) override {
      if (!traits_type::eq_int_type(ch, traits_type::eof())) {
        const wchar_t one = traits_type::to_char_type(ch);
        xsputn(&one, 1);
      }
      return traits_type::not_eof(ch);
    }

    std::streamsize xsputn(const wchar_t* text, std::streamsize count) override {
      ::EnterCriticalSection(&lock_);
      bool line_ended = false;
      for (std::streamsize i = 0; i < count; ++i) {
        if (text[i] == L'\n') {
          pending_ += L'\r';
          line_ended = true;
        }
        pending_ += text[i];
      }
      if (line_ended) {
        Write();
      }
      ::LeaveCriticalSection(&lock_);
      return count;
    }

    int sync() override {
      ::EnterCriticalSection(&lock_);
      Write();
      ::LeaveCriticalSection(&lock_);
      return 0;
    }

   private:
    // Called with the lock held.
    void Write() {
      if (is_console_) {
        // In pieces, since one call takes only so much.
        constexpr size_t kPiece = 4096;
        for (size_t at = 0; at < pending_.size(); at += kPiece) {
          const size_t left = pending_.size() - at;
          DWORD written     = 0;
          ::WriteConsoleW(handle_, pending_.data() + at,
                          static_cast<DWORD>(left < kPiece ? left : kPiece), &written, nullptr);
        }
      } else if (!pending_.empty()) {
        const int wide_length = static_cast<int>(pending_.size());
        const int length = ::WideCharToMultiByte(CP_UTF8, 0, pending_.data(), wide_length, nullptr,
                                                 0, nullptr, nullptr);
        std::string bytes(static_cast<size_t>(length > 0 ? length : 0), '\0');
        if (length > 0) {
          ::WideCharToMultiByte(CP_UTF8, 0, pending_.data(), wide_length, &bytes[0], length,
                                nullptr, nullptr);
        }
        for (size_t at = 0; at < bytes.size();) {
          DWORD written = 0;
          if (!::WriteFile(handle_, bytes.data() + at, static_cast<DWORD>(bytes.size() - at),
                           &written, nullptr) ||
              written == 0) {
            break;
          }
          at += written;
        }
      }
      pending_.clear();
    }

    HANDLE handle_;
    bool is_console_ = false;
    CRITICAL_SECTION lock_;
    std::wstring pending_;
  };

} // namespace

int wmain(int argc, WCHAR* argv[]) {
  // argc/argv unused for now.
  UNREFERENCED_PARAMETER(argc);
  UNREFERENCED_PARAMETER(argv);
  // std::wcout goes through WinOutput, above, and not through the C runtime.
  // Never deleted: std::wcout is flushed after everything here is gone.
  std::wcout.rdbuf(new WinOutput);

  std::wcout << L"Winwrap Stress Tests" << std::endl;
  std::wcout << L"Built against winwrap v" << kWinWrapVer << std::endl;

  // Which OS the dispatch in dispatch.h is actually deciding against. Printed
  // rather than asserted: the right answer differs per machine, and a test run
  // whose results depend on the OS should say which one it was.
  const uint32_t nt = GetRealNTVersion();
  std::wcout << L"Real NT version " << Hex(nt);
  if (nt == 0) {
    std::wcout << L" (could not be determined)";
  }
  std::wcout << std::endl;

  const char* wine_version = nullptr;
  if (IsRunningOnWine(&wine_version)) {
    std::wcout << L"Running on Wine " << (wine_version ? wine_version : "?")
               << L" -- failures below may be Wine's, not winwrap's" << std::endl;
  }

  // First: winwrap's own API rather than a shim, and a version mismatch
  // between the library and these headers would explain anything below it.
  TestWinWrapApi();

  TestExclusive();
  TestShared();
  TestTryAcquire();
  TestConditionVariableQueue();
  TestConditionVariableTimeout();
  TestConditionVariableBroadcast();
  TestFls();
  TestMisc();
  TestLocale();
  TestLocaleNames();
  TestLocaleFormatters();
  TestEtw();

  TestFileInformationQuery();
  TestFileInformationSet();
  TestFinalPathAndReOpen();
  TestNamedPipes();
  TestProcessorNumber();
  TestThreadId();
  TestLogicalProcessorInformation();
  TestErrorModeAndRestart();
  TestDirectories();
  TestFindFirstFileEx();
  TestFibers();
  TestMainThreadFiberSequence();
  TestCriticalSectionEx();
  TestSyncObjects();
  TestFlushAndCycleTime();
  TestDynamicTimeZone();
  TestKnownFolderPath();
  TestNetworkInterfaces();
  TestSymbolSearchPath();
  TestPreciseSystemTime();
  TestProcessImageName();
  TestPlainNames();
#if defined(WINWRAP_CRT_THUNKS)
  TestCrtSecure();
  TestCrtSecureMore();
  TestCrtSecureStreams();
 #if defined(WINWRAP_STATIC)
  TestCrtSecureFallbacks();
  TestCrtSecureMoreFallbacks();
  TestCrtSecureStreamsFallbacks();
 #endif
#endif
  TestThreadpoolTimer();
  TestThreadpoolWait();
  TestIoCancellation();
  TestCompletionPort();
  TestNotifyIcon();
  TestTaskDialog();
  TestDrawThemeTextEx();
  TestBufferedAnimation();
  TestDwm();
  TestLoadLibraryFlags();
  TestAppUserModelId();
  TestRegGetValue();

  // Last: it alters the process irreversibly.
  TestDpiAware();

  if (g_failures == 0) {
    std::wcout << L"\nAll Passed!" << std::endl;
  } else {
    std::wcout << L"\n" << g_failures << L" Failure(s)" << std::endl;
  }

  // After the summary and before the return, so there is something to read and
  // the exit code is unaffected: the harness reports through its return value
  // and CI checks it, so waiting must not become part of the result.
  //
  // Only when this process owns the console. From a prompt, from nmake, or
  // from CI there is a shell attached and nothing waits.
  if (OwnsItsConsole()) {
    std::wcout << L"\nPress any key to exit." << std::endl;
    ::_getch();
  }

  return g_failures == 0 ? 0 : 1;
}
