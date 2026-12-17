#include "../src/dxvk/dxvk_external_submission.h"

#include <cassert>
#include <deque>
#include <vector>

struct Job {
  std::vector<int>* log;
  int id;
  int retired = 0;
  int status = 1;
};
int32_t execute(void* p, uint64_t wait) {
  auto& job = *static_cast<Job*>(p);
  assert(wait == 17);
  job.log->push_back(job.id);
  return 0;
}
void retire(void* p, int32_t status) {
  auto& job = *static_cast<Job*>(p);
  assert(++job.retired == 1);
  job.status = status;
}
int main() {
  std::vector<int> log;
  Job releaseX { &log, 1 }, releaseY { &log, 2 }, acquireX { &log, 3 }, lost { &log, 4 };
  auto batch = [](Job& job) {
    return dxvk::DxvkExternalBatch { sizeof(dxvk::DxvkExternalBatch), 1, 1, 0,
      &job, execute, retire };
  };
  auto invalid = batch(lost);
  invalid.version = 2;
  assert(!invalid.valid());
  invalid = batch(lost);
  invalid.flags = 2;
  assert(!invalid.valid() && lost.retired == 0);
  std::deque<dxvk::DxvkExternalWork> fifo;
  std::deque<dxvk::DxvkExternalWork> finish;
  for (Job* job : { &releaseX, &releaseY, &acquireX }) {
    const auto input = batch(*job);
    assert(input.valid());
    fifo.emplace_back(input);
  }
  while (!fifo.empty()) {
    auto entry = std::move(fifo.front());
    fifo.pop_front();
    assert(entry.measure() && entry.execute(17) == 0);
    finish.push_back(std::move(entry));
  }
  assert((log == std::vector<int>{1, 2, 3}));
  assert(releaseX.retired == 0 && releaseY.retired == 0 && acquireX.retired == 0);
  for (auto& entry : finish)
    entry.retire(0);
  finish.clear();
  assert(releaseX.status == 0 && releaseY.status == 0 && acquireX.status == 0);
  fifo.emplace_back(batch(lost));
  fifo.clear();
  assert(lost.retired == 1 && lost.status == -4 && log.size() == 3);
}
