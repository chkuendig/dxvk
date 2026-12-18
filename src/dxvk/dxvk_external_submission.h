#pragma once

#include <cstdint>
#include <utility>

namespace dxvk {

  // Private callback outcome, never returned by vkQueueSubmit: no native
  // work was submitted because the bridge suspended a local resource.
  constexpr int32_t DxvkExternalDeclined = 5; // VK_INCOMPLETE

  inline bool externalSubmissionFailed(int32_t status) {
    return status != 0 && status != DxvkExternalDeclined;
  }

  // Called under the FIFO mutex. An entry occupies a slot through its
  // finish-thread retirement, or until the submit thread declines it.
  class DxvkExternalDepth {
  public:
    uint32_t count() const { return m_count; }
    bool full() const { return m_count == 32; }
    uint32_t admitted() { return ++m_count; }
    void retired() { --m_count; }

  private:
    uint32_t m_count = 0;
  };

#ifdef _WIN32
#define DXVK_EXTERNAL_CALL __stdcall
#else
#define DXVK_EXTERNAL_CALL
#endif

  // Private same-process PE64 ABI. Submit runs under the graphics queue
  // mutex and may only submit prepared native commands. Retire runs outside
  // the queue and FIFO mutexes, exactly once for each accepted batch.
  struct DxvkExternalBatch {
    uint32_t size;
    uint32_t version;
    uint32_t flags;
    uint32_t reserved;
    void* payload;
    int32_t (DXVK_EXTERNAL_CALL *submit)(void*, uint64_t lockWaitNs);
    void (DXVK_EXTERNAL_CALL *retire)(void*, int32_t status);

    bool valid() const {
      return sizeof(void*) == 8 && size == sizeof(*this) && version == 2
          && flags <= 1 && reserved == 0 && payload && submit && retire;
    }
  };

  #undef DXVK_EXTERNAL_CALL

  class DxvkExternalWork {
  public:
    DxvkExternalWork() = default;
    explicit DxvkExternalWork(const DxvkExternalBatch& batch) : m_batch(batch) { }
    DxvkExternalWork(const DxvkExternalWork&) = delete;
    DxvkExternalWork& operator=(const DxvkExternalWork&) = delete;
    DxvkExternalWork(DxvkExternalWork&& other) noexcept
    : m_batch(std::exchange(other.m_batch, {})) { }
    DxvkExternalWork& operator=(DxvkExternalWork&& other) noexcept {
      retire(DeviceLost);
      m_batch = std::exchange(other.m_batch, {});
      return *this;
    }
    ~DxvkExternalWork() { retire(DeviceLost); }

    explicit operator bool() const { return m_batch.payload != nullptr; }
    bool measure() const { return m_batch.flags == 1; }
    int32_t execute(uint64_t queueWait) const { return m_batch.submit(m_batch.payload, queueWait); }

    void retire(int32_t status) {
      auto batch = std::exchange(m_batch, {});
      if (batch.payload)
        batch.retire(batch.payload, status);
    }

  private:
    static constexpr int32_t DeviceLost = -4; // VK_ERROR_DEVICE_LOST
    DxvkExternalBatch m_batch = {};
  };

}
