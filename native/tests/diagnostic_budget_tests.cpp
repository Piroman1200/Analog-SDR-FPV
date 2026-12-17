#include <cstdint>

#define CHECK(condition) do { if (!(condition)) return __LINE__; } while (false)

#include "diagnostic_metrics.h"

int main() {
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
  return 0;
}
