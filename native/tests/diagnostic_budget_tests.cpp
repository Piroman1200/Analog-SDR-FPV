#include <cstdint>

#define CHECK(condition) do { if (!(condition)) return __LINE__; } while (false)

#include "diagnostic_metrics.h"

int main() {
  // If close() wins the lifecycle-mutex race, the subsequent start must not allocate.
  CHECK(kp::diagnostic_receiver_accepts_start(true, false));
  CHECK(!kp::diagnostic_receiver_accepts_start(true, true));
  CHECK(!kp::diagnostic_receiver_accepts_start(false, false));
  CHECK(!kp::diagnostic_receiver_accepts_start(false, true));

  constexpr uint64_t kBytesPerSample = 8;
  constexpr uint64_t kBudget = 24ULL * 1024ULL * 1024ULL;
  constexpr uint64_t kBankSamples = 8192;
  constexpr uint64_t kBankBytes = kBankSamples * kBytesPerSample;

  static_assert(kBudget % kBankBytes == 0);
  CHECK(kBudget / kBankBytes == 384);

  uint64_t remaining = kBudget;
  for (int bank = 0; bank < 383; ++bank) {
    const uint64_t accepted = kp::diagnostic_budget_sample_count(
        remaining, kBankSamples, kBytesPerSample);
    CHECK(accepted == kBankSamples);
    remaining -= accepted * kBytesPerSample;
  }
  CHECK(remaining == kBankBytes);
  const uint64_t final_bank = kp::diagnostic_budget_sample_count(
      remaining, kBankSamples, kBytesPerSample);
  CHECK(final_bank == kBankSamples);
  remaining -= final_bank * kBytesPerSample;
  CHECK(remaining == 0);
  CHECK(kBudget - remaining == kBudget);

  CHECK(kp::diagnostic_budget_sample_count(7, kBankSamples, kBytesPerSample) == 0);
  CHECK(kp::diagnostic_budget_sample_count(15, kBankSamples, kBytesPerSample) == 1);
  CHECK(kp::diagnostic_budget_sample_count(24, 2, kBytesPerSample) == 2);
  CHECK(kp::diagnostic_budget_sample_count(24, 10, kBytesPerSample) == 3);
  CHECK(kp::diagnostic_budget_sample_count(24, 10, 0) == 0);

  // A capture triggered mid-bank can require one partial leading record and 384 further
  // bank callbacks (the last one is partial), so capacity must allow 385 headers.
  remaining = kBudget;
  CHECK(kp::diagnostic_budget_sample_count(remaining, 1, kBytesPerSample) == 1);
  remaining -= kBytesPerSample;
  uint64_t records = 1;
  for (int bank = 0; bank < 383; ++bank) {
    const uint64_t accepted = kp::diagnostic_budget_sample_count(
        remaining, kBankSamples, kBytesPerSample);
    CHECK(accepted == kBankSamples);
    remaining -= accepted * kBytesPerSample;
    ++records;
  }
  CHECK(remaining == kBytesPerSample * (kBankSamples - 1));
  const uint64_t clipped_final = kp::diagnostic_budget_sample_count(
      remaining, kBankSamples, kBytesPerSample);
  CHECK(clipped_final == kBankSamples - 1);
  remaining -= clipped_final * kBytesPerSample;
  ++records;
  CHECK(remaining == 0);
  CHECK(records == 385);

  return 0;
}
