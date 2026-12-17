#pragma once

#include <cstdint>

namespace dxvk::joint {

  enum Kind : uint64_t {
    EnqueueSubmit = 1, EnqueuePresent, WorkerService,
    WorkerMutexWait, WorkerMutexHold, QueueCallback,
    QueueSubmit, QueuePresent, FenceWait, FenceReset,
    EagerAcquire, ForegroundAcquire, Recreate,
    FifoMutexWait, FifoDrain, ExternalMutexWait, ExternalCallback,
    ExternalRelease, PresenterState, WorkerWork, WorkerPop,
    ForegroundSurfaceWait, PresentSurfaceWait, AcquireResult,
  };

  void initialize();
  uint64_t now();
  void emit(Kind kind, const void* object, uint64_t begin, uint64_t end,
    uint64_t arg0 = 0, uint64_t arg1 = 0);

}
