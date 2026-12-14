#include "pipeline_metrics.h"

#include <cstdint>
#include <iostream>

namespace {
bool check(bool ok, const char *what) {
  if (!ok) std::cerr << "FAIL: " << what << '\n';
  return ok;
}
}

int main() {
  kp::StageMetric metric;
  if (!check(metric.count() == 0 && metric.average_ns() == 0 &&
             metric.percentile_ns(95) == 0 && metric.maximum_ns() == 0,
             "empty metrics are zero")) return 1;

  metric.add(42);
  metric.add(64);
  metric.add(1024);
  if (!check(metric.count() == 3, "sample count increments")) return 1;
  if (!check(metric.average_ns() == (42 + 64 + 1024) / 3, "arithmetic average is reported")) return 1;
  if (!check(metric.maximum_ns() == 1024, "maximum is reported")) return 1;
  if (!check(metric.percentile_ns(50) == 128, "p50 is a bucket upper bound")) return 1;
  if (!check(metric.percentile_ns(95) == 2048 && metric.percentile_ns(99) == 2048,
             "tail percentiles use bounded histogram buckets")) return 1;

  kp::PipelineMetrics pipeline;
  pipeline.usb_callback_copy.add(100);
  pipeline.decode_queue_wait.add(200);
  pipeline.reset();
  if (!check(pipeline.usb_callback_copy.count() == 0 &&
             pipeline.decode_queue_wait.count() == 0,
             "pipeline reset clears all stage counters")) return 1;

  std::cout << "Pipeline metric tests passed\n";
  return 0;
}
