// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Extra functions winwrap supplies for consumers to use.
//
// The declarations live in public/winwrap.h and nowhere else: these are
// the only functions here that a consumer calls by name, so the header they
// are declared in is the one shipped to the consumer, and this file includes
// that rather than a private copy of the same signatures.

#include "dispatch.h"
#include "framework.h"
#include "public/winwrap.h"
#include "winwrap_version.h"

namespace {

  // No service pack has had a higher number than NT 4.0's last.
  constexpr uint32_t kHighestServicePack = 6;
  // What QueryRealServicePack answers when it cannot find out.
  constexpr uint32_t kUnknownServicePack = 0xFFFFFFFFu;

  // _WIN32_WINNT packs the two numbers one byte each: 5.1 is 0x0501.
  inline constexpr uint32_t Pack(ULONG major, ULONG minor) {
    return ((major & 0xFF) << 8) | (minor & 0xFF);
  }

  /* Report the *true* NT kernel version. Two Windows mechanisms lie about
   it: since 8.1, GetVersionEx reports 6.2 (Windows 8) for apps without a
   compatibility manifest; and since XP, the "compatibility mode" tab can
   shim the version an app sees. Resolve dynamically (older targets lack
   the newer calls) and pick, per OS, the API that defeats every lie that
   applies there:
     RtlGetNtVersionNumbers: XP+, undocumented. Reads ntdll's baked-in
       build number, so it ignores BOTH the manifest lie and the compat
       tab. Preferred whenever present.
     RtlGetVersion: 2000+, documented. Defeats the manifest lie, but the
       compatibility tab can still shim it, so it is only reached on
       2000, which has neither a compat tab nor RtlGetNtVersionNumbers by
       name (only by ordinal), and where it is therefore exact. */
  uint32_t QueryRealNTVersion(uint32_t* out_build) {
    *out_build = 0;
    // RtlGetNtVersionNumbers first, per the comment above: the only one that
    // defeats both lies. Its build number carries flag bits in the top nibble
    // (0xF0000A28 is a free build of 2600), which are masked off.
    typedef void(NTAPI * RtlGetNtVersionNumbers_t)(LPDWORD, LPDWORD, LPDWORD);
    const auto pversion_numbers = WW_TRYFUNC_AS(RtlGetNtVersionNumbers_t, ::winwrap::Module::hNtDll,
                                                "RtlGetNtVersionNumbers");
    if (pversion_numbers != nullptr) {
      DWORD major = 0;
      DWORD minor = 0;
      DWORD build = 0;
      pversion_numbers(&major, &minor, &build);
      if (major != 0) {
        *out_build = build & 0xFFFF;
        return Pack(major, minor);
      }
    }

    // Then RtlGetVersion, reached by name only where the above is absent --
    // which is 2000, where it is exact.
    typedef LONG(NTAPI * RtlGetVersion_t)(PRTL_OSVERSIONINFOW);
    const auto pget_version =
        WW_TRYFUNC_AS(RtlGetVersion_t, ::winwrap::Module::hNtDll, "RtlGetVersion");
    if (pget_version != nullptr) {
      RTL_OSVERSIONINFOW info  = {};
      info.dwOSVersionInfoSize = sizeof(info);
      if (pget_version(&info) == STATUS_SUCCESS && info.dwMajorVersion != 0) {
        *out_build = info.dwBuildNumber;
        return Pack(info.dwMajorVersion, info.dwMinorVersion);
      }
    }

    // Deliberately no GetVersionEx fallback: both lies above apply to it, so a
    // wrong answer would be indistinguishable from a right one. 0 is the
    // honest result, and callers are told to read it as "older than anything".
    return 0;
  }

  // A service pack packed the way Pack does a version, and the way the system
  // keeps it: Service Pack 3 is 0x0300. The low byte is a minor number that
  // no released service pack has used.
  inline constexpr uint32_t PackServicePack(ULONG major, ULONG minor) {
    return ((major & 0xFF) << 8) | (minor & 0xFF);
  }

  // The service pack the system says it has, packed, or kUnknownServicePack
  // when it cannot be found out. Only asked for a Windows that has service
  // packs.
  //
  // The registry first, for the reason RtlGetNtVersionNumbers comes first
  // above: the compatibility tab's choices name a service pack ("Windows XP
  // (Service Pack 2)") and the version functions then answer with that one.
  // CSDVersion is the system's own record, in the packed form already:
  // 0x0300 is Service Pack 3, and 0 is none. RtlGetVersion after it, for a
  // system where the value cannot be read.
  uint32_t QueryRealServicePack() {
    HKEY key = nullptr;
    if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Windows", 0,
                        KEY_QUERY_VALUE, &key) == ERROR_SUCCESS) {
      DWORD type = 0, value = 0, size = sizeof(value);
      const LSTATUS status = ::RegQueryValueExW(key, L"CSDVersion", nullptr, &type,
                                                reinterpret_cast<LPBYTE>(&value), &size);
      ::RegCloseKey(key);
      if (status == ERROR_SUCCESS && type == REG_DWORD && size == sizeof(value)) {
        if (((value >> 8) & 0xFF) <= kHighestServicePack) {
          return PackServicePack((value >> 8) & 0xFF, value & 0xFF);
        }
      }
    }

    typedef LONG(NTAPI * RtlGetVersion_t)(PRTL_OSVERSIONINFOW);
    const auto pget_version =
        WW_TRYFUNC_AS(RtlGetVersion_t, ::winwrap::Module::hNtDll, "RtlGetVersion");
    if (pget_version != nullptr) {
      RTL_OSVERSIONINFOEXW info = {};
      info.dwOSVersionInfoSize  = sizeof(info);
      if (pget_version(reinterpret_cast<PRTL_OSVERSIONINFOW>(&info)) == STATUS_SUCCESS &&
          info.wServicePackMajor <= kHighestServicePack) {
        return PackServicePack(info.wServicePackMajor, info.wServicePackMinor);
      }
    }
    return kUnknownServicePack;
  }

} // namespace

extern "C" {

uint32_t GetRealNTVersion(uint32_t* dBuildNumber) {
  // Cached because the answer cannot change while the process runs, and this
  // is cheap enough to be called from a branch rather than hoisted. Same
  // benign race as the dispatch slots: two threads compute the same value.
  // The build is stored before the version and read after it, so a thread that
  // sees a version also sees its build.
  static std::atomic<uint32_t> cached{0};
  static std::atomic<uint32_t> cached_build{0};
  uint32_t version = cached.load(std::memory_order_acquire);
  if (version == 0) {
    // A query must not disturb the caller's error state, the way resolving a
    // dispatch slot must not.
    const DWORD entry_error = ::GetLastError();
    uint32_t build          = 0;
    version                 = QueryRealNTVersion(&build);
    cached_build.store(build, std::memory_order_relaxed);
    cached.store(version, std::memory_order_release);
    ::SetLastError(entry_error);
  }
  // Optional: callers that only want the version pass nothing.
  if (dBuildNumber != nullptr) {
    *dBuildNumber = cached_build.load(std::memory_order_relaxed);
  }
  return version;
}

uint32_t GetRealServicePack() {
  // Cached like the version, and for the same reason.
  static std::atomic<uint32_t> cached{kUnknownServicePack};
  uint32_t service_pack = cached.load(std::memory_order_relaxed);
  if (service_pack == kUnknownServicePack) {
    // Windows 8 and later have no service packs, which reads here just as
    // having none installed does.
    if (GetRealNTVersion() >= kWindows8) {
      service_pack = 0;
    } else {
      const DWORD entry_error = ::GetLastError();
      service_pack            = QueryRealServicePack();
      ::SetLastError(entry_error);
      // Not found out: none, which like a version of 0 reads as older than
      // whatever is being asked about. Not cached, so it is asked again.
      if (service_pack == kUnknownServicePack) {
        return 0;
      }
    }
    cached.store(service_pack, std::memory_order_relaxed);
  }
  return service_pack;
}

bool IsRunningOnWine(const char** outWineVer) {
  // Cleaner one-liner via a typedef than splitting the function-pointer
  // declaration and the assignment across two lines.
  typedef const char*(CDECL * WineGetVersion_t)(void);
  const WineGetVersion_t pwine_get_version =
      WW_TRYFUNC_AS(WineGetVersion_t, ::winwrap::Module::hNtDll, "wine_get_version");
  if (pwine_get_version == nullptr) {
    return false;
  }
  // Wine's implementation always returns a valid string in practice, but
  // handing a caller a null and calling it a success would not be, so guard
  // it: a true return has to mean outWineVer is usable.
  const char* wineVer = pwine_get_version();
  if (wineVer == nullptr) {
    return false;
  }
  // outWineVer is optional: callers that only care about the bool can pass
  // nullptr. Without this null-check we'd crash on the dereference below.
  if (outWineVer != nullptr) {
    *outWineVer = wineVer;
  }
  return true;
}

const wchar_t* GetWinWrapVersion(unsigned int* major, unsigned int* minor, unsigned int* build) {
  // Every one optional, so a caller wanting only the string passes three
  // nullptrs and a caller wanting only the numbers ignores the return.
  if (major != nullptr) {
    *major = WINWRAP_MAJOR_VERSION;
  }
  if (minor != nullptr) {
    *minor = WINWRAP_MINOR_VERSION;
  }
  if (build != nullptr) {
    *build = WINWRAP_BUILD_VERSION;
  }
  // A wide string literal, so static storage duration: there is nothing to
  // free and the pointer outlives any caller. Built from the same three macros
  // just returned, by winwrap_version.h, so the string and the numbers cannot
  // disagree about which winwrap this is.
  return WINWRAP_VERSION_STRING;
}

} // extern "C"
