#include "optical_latency.h"
#include <cstdint>
#include <iostream>
#include <vector>
namespace {
bool check(bool ok, const char *what) { if (!ok) std::cerr << "FAIL: " << what << '\n'; return ok; }
void paint(std::vector<uint8_t> &p, int w, int y, bool white, int x0 = 0, int x1 = -1) {
  if (x1 < 0) x1 = w;
  for (int x=x0; x<x1; ++x) { uint8_t *q=p.data()+(static_cast<size_t>(y)*w+x)*4;
    q[0]=q[1]=q[2]=white?255:0; q[3]=255; }
}
void paint_all(std::vector<uint8_t> &p, int w, int h, bool white) {
  for (int y=0;y<h;++y) paint(p,w,y,white);
}
bool test_first_and_full() {
  constexpr int w=64,h=12; std::vector<uint8_t> p(static_cast<size_t>(w)*h*4,0);
  kp::OpticalLatencyTracker t({8,56,2,10,8,128,0.5});
  if(!check(t.begin({true,1.0,7},p.data(),w,h,0.99),"begin with pre-transition baseline")) return false;
  kp::OpticalLatencyResult r;
  for(int y=2;y<10;++y) { paint(p,w,y,true);
    const double ts=1.010+(y-2)*0.001;
    r=t.observe(p.data(),w,h,y,y+1,ts,ts,7);
    if(y==2&&!check(r.first_pixel_valid&&r.first_row==2,"first changed row")) return false;
    if(y<9&&!check(!r.full_frame_valid,"not complete before last row")) return false;
  }
  return check(r.valid&&r.full_frame_valid&&r.rows_confirmed==8,"full ROI completes on last row") &&
         check(r.first_pixel_ms>=10.0&&r.full_frame_ms>=r.first_pixel_ms,"latencies monotonic");
}
bool test_preexisting_target_state_is_not_a_change() {
  constexpr int w=32,h=4;
  std::vector<uint8_t> baseline(static_cast<size_t>(w)*h*4,255);
  std::vector<uint8_t> observed=baseline;
  kp::OpticalLatencyTracker t({0,32,0,4,4,128,0.2});
  if(!check(t.begin({true,2.0,1},baseline.data(),w,h,1.99),"begin with already-white baseline")) return false;
  auto r=t.observe(observed.data(),w,h,0,h,2.01,2.04,1);
  if(!check(!r.first_pixel_valid&&r.rows_confirmed==0&&!r.full_frame_valid,
            "pixels already in target state must not count as changed")) return false;
  auto resized=t.observe(observed.data(),w+1,h,0,h,2.015,2.045,1);
  if(!check(!resized.first_pixel_valid&&resized.rows_confirmed==0,
            "frame dimensions must remain stable for one measurement")) return false;
  paint(observed,w,2,false);
  r=t.observe(observed.data(),w,h,2,3,2.05,2.05,1);
  if(!check(!r.first_pixel_valid,"change away from target state is not a target transition")) return false;
  paint(baseline,w,2,false);
  if(!check(t.begin({true,2.1,2},baseline.data(),w,h,2.09),"begin second transition")) return false;
  paint(observed,w,2,true);
  r=t.observe(observed.data(),w,h,2,3,2.11,2.11,2);
  return check(r.first_pixel_valid&&r.rows_confirmed==1,"only pixels changed from baseline count");
}
bool test_noise() {
  constexpr int w=64,h=8; std::vector<uint8_t> p(static_cast<size_t>(w)*h*4,0);
  kp::OpticalLatencyTracker t({4,60,1,7,8,128,0.5});
  if(!check(t.begin({true,2.0,1},p.data(),w,h,1.99),"begin noise")) return false;
  paint(p,w,3,true,10,12);
  auto r=t.observe(p.data(),w,h,3,4,2.01,2.01,1);
  return check(!r.first_pixel_valid&&r.rows_confirmed==0,"isolated noise rejected");
}
bool test_preexisting_target_pixels_cannot_bypass_noise_threshold() {
  constexpr int w=32,h=1;
  std::vector<uint8_t> baseline(static_cast<size_t>(w)*h*4,255);
  paint(baseline,w,0,false,8,10);
  std::vector<uint8_t> observed=baseline;
  kp::OpticalLatencyTracker t({0,32,0,1,8,128,0.2});
  if(!check(t.begin({true,2.0,1},baseline.data(),w,h,1.99),"begin sparse-transition noise test"))return false;
  paint(observed,w,0,true,8,10);
  auto r=t.observe(observed.data(),w,h,0,1,2.01,2.01,1);
  return check(!r.first_pixel_valid&&r.rows_confirmed==0&&!r.full_frame_valid,
               "sparse changed pixels cannot bypass contiguous-run threshold for full completion");
}
bool test_generation_and_stale() {
  constexpr int w=32,h=4; std::vector<uint8_t> p(static_cast<size_t>(w)*h*4,0);
  kp::OpticalLatencyTracker t({0,32,0,4,4,128,0.1});
  if(!check(t.begin({true,3.0,9},p.data(),w,h,2.99),"begin generation")) return false;
  paint_all(p,w,h,true);
  auto stale=t.observe(p.data(),w,h,0,h,2.0,2.01,9);
  if(!check(!stale.first_pixel_valid,"pre-transition rejected")) return false;
  auto wrong=t.observe(p.data(),w,h,0,h,3.01,3.02,10);
  return check(!wrong.first_pixel_valid&&!t.observe(p.data(),w,h,0,h,3.01,3.02,9).valid,
               "generation mismatch invalidates run");
}
bool test_missing_rows_and_latest_completion_time() {
  constexpr int w=32,h=6; std::vector<uint8_t> p(static_cast<size_t>(w)*h*4,0);
  kp::OpticalLatencyTracker t({0,32,1,5,4,128,0.2});
  if(!check(t.begin({true,4.0,2},p.data(),w,h,3.99),"begin missing")) return false;
  paint_all(p,w,h,true);
  auto later=t.observe(p.data(),w,h,3,5,4.030,4.040,2);
  if(!check(later.rows_confirmed==2&&!later.full_frame_valid,"later rows remain partial")) return false;
  auto earlier=t.observe(p.data(),w,h,1,2,4.010,4.010,2);
  if(!check(earlier.rows_confirmed==3&&!earlier.full_frame_valid,"missing row prevents completion")) return false;
  auto final=t.observe(p.data(),w,h,2,3,4.020,4.020,2);
  return check(final.full_frame_valid&&final.rows_confirmed==4,"full ROI completes after all rows") &&
         check(final.full_frame_ms>=40.0&&final.last_row==4,"completion uses latest confirmed row timestamp");
}
bool test_partial_row_does_not_count_as_full_frame() {
  constexpr int w=32,h=1; std::vector<uint8_t> p(static_cast<size_t>(w)*h*4,0);
  kp::OpticalLatencyTracker t({0,32,0,1,8,128,0.2});
  if(!check(t.begin({true,5.0,3},p.data(),w,h,4.99),"begin partial-row test")) return false;
  paint(p,w,0,true,0,8);
  auto partial=t.observe(p.data(),w,h,0,1,5.010,5.010,3);
  if(!check(partial.first_pixel_valid&&partial.rows_confirmed==0&&!partial.full_frame_valid,
            "first-pixel detection must not imply full-row completion")) return false;
  paint(p,w,0,true,8,32);
  auto complete=t.observe(p.data(),w,h,0,1,5.020,5.020,3);
  return check(complete.rows_confirmed==1&&complete.full_frame_valid,
               "full-frame completion waits until every required ROI pixel changes");
}
bool test_impossible_run_threshold_is_rejected() {
  constexpr int w=16,h=2;
  std::vector<uint8_t> p(static_cast<size_t>(w)*h*4,0);
  kp::OpticalLatencyTracker t({4,8,0,2,5,128,0.2});
  return check(!t.begin({true,1.0,1},p.data(),w,h,0.99),
               "contiguous-run threshold wider than ROI rejected");
}
bool test_timeout_is_terminal() {
  constexpr int w=32,h=2;
  std::vector<uint8_t> p(static_cast<size_t>(w)*h*4,0);
  kp::OpticalLatencyTracker t({0,32,0,2,4,128,0.1});
  if (!check(t.begin({true,6.0,4},p.data(),w,h,5.99),"begin timeout test")) return false;
  auto expired=t.observe(p.data(),w,h,0,h,6.101,6.102,4);
  if (!check(expired.timed_out&&!expired.valid&&!expired.first_pixel_valid&&!expired.full_frame_valid,
             "observation beyond max latency returns explicit timeout")) return false;
  paint_all(p,w,h,true);
  auto late=t.observe(p.data(),w,h,0,h,6.05,6.06,4);
  return check(late.timed_out&&!late.valid&&!late.first_pixel_valid&&!late.full_frame_valid,
               "expired measurement cannot be revived by stale/out-of-order frames");
}
bool test_invalid_baseline_and_time() {
  constexpr int w=16,h=4; std::vector<uint8_t> p(static_cast<size_t>(w)*h*4,0);
  kp::OpticalLatencyTracker t({0,16,0,4,4,128,0.2});
  if(!check(!t.begin({true,1.0,1},p.data(),w,h,1.0),"baseline must precede transition")) return false;
  if(!check(!t.begin({true,1.0,1},nullptr,w,h,0.99),"null baseline rejected")) return false;
  return check(t.begin({true,1.0,1},p.data(),w,h,0.99),"valid baseline accepted");
}
}
int main() {
  if(!test_first_and_full()||!test_partial_row_does_not_count_as_full_frame()||!test_preexisting_target_state_is_not_a_change()||
     !test_noise()||!test_preexisting_target_pixels_cannot_bypass_noise_threshold()||!test_generation_and_stale()||
     !test_missing_rows_and_latest_completion_time()||!test_impossible_run_threshold_is_rejected()||
     !test_timeout_is_terminal()||!test_invalid_baseline_and_time()) return 1;
  std::cout<<"Optical latency tracker tests passed\n"; return 0;
}
