#include "dxvk_joint_trace.h"

#if defined(_WIN64)
#include <windows.h>
#include <atomic>
#include <cwchar>
#include <mutex>

namespace dxvk::joint {
  namespace {
    constexpr uint64_t RegionBytes = 16 * 1024 * 1024;
    constexpr uint64_t TraceBytes = 4 * RegionBytes;
    constexpr uint64_t Magic = 0x3145434152544a4bull;

    struct Header {
      volatile LONG64 magic;
      uint64_t region;
      uint64_t pid;
      uint64_t frequency;
      volatile LONG64 claimed;
      volatile LONG64 dropped;
      uint64_t origin;
      volatile LONG64 capture;
    };

    struct Record {
      volatile LONG64 commit;
      uint64_t kind, tid, object, begin, end, arg0, arg1;
    };

    static_assert(sizeof(Header) == 64 && sizeof(Record) == 64);
    constexpr uint64_t Capacity = (RegionBytes - sizeof(Header)) / sizeof(Record);
    std::atomic<Header*> output = nullptr;
    std::atomic<Header*> control = nullptr;

    uint64_t clock() {
      LARGE_INTEGER value;
      QueryPerformanceCounter(&value);
      return value.QuadPart;
    }

    void open() {
      wchar_t path[4096];
      DWORD size = GetEnvironmentVariableW(L"DXVK_JOINT_TRACE", path, 4096);
      if (!size || size >= 4096)
        return;

      static const int moduleAnchor = 0;
      HMODULE module = nullptr;
      if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                              GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                              reinterpret_cast<LPCWSTR>(&moduleAnchor), &module))
        return;
      wchar_t name[MAX_PATH];
      DWORD length = GetModuleFileNameW(module, name, MAX_PATH);
      if (!length || length >= MAX_PATH)
        return;
      const wchar_t* leaf = std::wcsrchr(name, L'\\');
      leaf = leaf ? leaf + 1 : name;
      uint64_t region = !_wcsicmp(leaf, L"d3d11.dll") ? 2 :
                        !_wcsicmp(leaf, L"dxgi.dll") ? 3 : 0;
      if (!region)
        return;

      HANDLE file = CreateFileW(path, GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
      if (file == INVALID_HANDLE_VALUE)
        return;
      LARGE_INTEGER bytes, frequency;
      BY_HANDLE_FILE_INFORMATION info;
      HANDLE map = nullptr;
      if (GetFileInformationByHandle(file, &info) &&
          !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) &&
          GetFileSizeEx(file, &bytes) && bytes.QuadPart == TraceBytes &&
          QueryPerformanceFrequency(&frequency) && frequency.QuadPart > 0)
        map = CreateFileMappingW(file, nullptr, PAGE_READWRITE, 0, 0, nullptr);
      CloseHandle(file);
      if (!map)
        return;
      auto* header = static_cast<Header*>(MapViewOfFile(
        map, FILE_MAP_WRITE, 0, DWORD(region * RegionBytes), RegionBytes));
      auto* controlHeader = static_cast<Header*>(MapViewOfFile(
        map, FILE_MAP_READ, 0, 0, sizeof(Header)));
      CloseHandle(map);
      if (!header || !controlHeader) {
        if (header)
          UnmapViewOfFile(header);
        if (controlHeader)
          UnmapViewOfFile(controlHeader);
        return;
      }
      if (InterlockedCompareExchange64(&header->magic, -1, 0)) {
        UnmapViewOfFile(header);
        UnmapViewOfFile(controlHeader);
        return;
      }
      header->region = region;
      header->pid = GetCurrentProcessId();
      header->frequency = frequency.QuadPart;
      header->origin = clock();
      InterlockedExchange64(&header->magic, Magic);
      control.store(controlHeader, std::memory_order_release);
      output.store(header, std::memory_order_release);
    }
  }

  void initialize() {
    static std::once_flag once;
    std::call_once(once, open);
  }

  uint64_t now() {
    auto header = control.load(std::memory_order_acquire);
    return header && header->capture == 1 ? clock() : 0;
  }

  void emit(Kind kind, const void* object, uint64_t begin, uint64_t end,
      uint64_t arg0, uint64_t arg1) {
    if (!begin)
      return;
    auto header = output.load(std::memory_order_acquire);
    if (!header)
      return;
    uint64_t index = InterlockedIncrement64(&header->claimed) - 1;
    if (index >= Capacity) {
      InterlockedIncrement64(&header->dropped);
      return;
    }
    auto& row = reinterpret_cast<Record*>(header + 1)[index];
    row.kind = kind;
    row.tid = GetCurrentThreadId();
    row.object = reinterpret_cast<uintptr_t>(object);
    row.begin = begin;
    row.end = end;
    row.arg0 = arg0;
    row.arg1 = arg1;
    InterlockedExchange64(&row.commit, index + 1);
  }
}

#else
namespace dxvk::joint {
  void initialize() { }
  uint64_t now() { return 0; }
  void emit(Kind, const void*, uint64_t, uint64_t, uint64_t, uint64_t) { }
}
#endif
