#include "fusion_live_clock_lock.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>

namespace {
bool check(bool v,const char *m){if(!v)std::cerr<<"FAIL: "<<m<<'\n';return v;}
void prepare(kp::FusionLineRecord &r,std::array<uint32_t,720>&p,double t,int row,uint64_t gen=1){
  r={}; r.width=720;r.pal=false;r.field_parity=0;r.picture_row=row;
  r.samples_valid=true;r.hsync_locked=true;r.holdover=false;r.input_generation=gen;
  r.decoder_generation=1;r.source_time_s=t;r.completion_time_s=t+0.0002;r.valid=true;
  r.pixels=p;
}
void make_video_line(std::array<uint32_t,720> &pixels, int phase) {
  uint32_t noise = 0x9e3779b9u;
  for (int x = 0; x < 720; ++x) {
    // Broad picture features with small sensor-like texture: adjacent shifts remain
    // highly correlated, while a wrong alignment several pixels away is distinguishable.
    const int region = ((x + phase) / 11) % 8;
    noise = noise * 1664525u + 1013904223u;
    const int texture = static_cast<int>((noise >> 28) & 7u) - 3;
    const int y = std::clamp(36 + region * 25 + texture, 0, 255);
    const uint32_t c = static_cast<uint32_t>(y);
    pixels[static_cast<size_t>(x)] = 0xff000000u | (c << 16) | (c << 8) | c;
  }
}
bool acquire_offset_and_drift(){
  kp::FusionLiveClockLock lock;
  std::array<uint32_t,720>a_pixels{},b_pixels{};
  uint32_t state=0x12345678u;
  for(auto &p:a_pixels){state^=state<<13;state^=state>>17;state^=state<<5;const uint8_t y=static_cast<uint8_t>(state>>24);p=0xff000000u|(uint32_t(y)<<16)|(uint32_t(y)<<8)|y;}
  for(int x=0;x<720;++x)b_pixels[static_cast<size_t>(x)]=a_pixels[static_cast<size_t>(std::clamp(x-2,0,719))];
  for(int i=0;i<20;++i){
    const double ta=100.0+i*0.025;
    const double tb=ta+0.003+(ta-100.0)*150e-6;
    kp::FusionLineRecord a{},b{};prepare(a,a_pixels,ta,i);prepare(b,b_pixels,tb,i);
    if(!check(lock.observe(a,b,ta+0.001),"corresponding textured rows accepted"))return false;
  }
  auto s=lock.status(100.48);
  if(!check(s.state==kp::FusionClockLockState::Locked,"stable observations acquire lock"))return false;
  if(!check(std::abs(s.offset_s-0.003)<0.0001,"offset estimate is accurate"))return false;
  if(!check(std::abs(s.drift_ppm-150.0)<5.0,"drift estimate is accurate"))return false;
  auto c=lock.calibration(100.48);
  return check(c.valid && std::abs(c.to_common(100.4)-(100.4+0.003+0.4*150e-6))<0.0001,
               "live calibration maps A timestamps into B clock");
}
bool rgbx_channel_order_is_respected() {
  kp::FusionLiveClockLock lock;
  std::array<uint32_t,720> a_pixels{}, b_pixels{};
  uint32_t red_state = 0x12345678u, blue_state = 0x9abcdef0u;
  for (int i = 0; i < 720; ++i) {
    red_state ^= red_state << 13; red_state ^= red_state >> 17; red_state ^= red_state << 5;
    blue_state = blue_state * 1664525u + 1013904223u;
    const uint32_t red = red_state >> 24;
    const uint32_t blue = blue_state >> 24;
    // RGBX is packed as 0xXXBBGGRR. A has independent red/blue texture;
    // B retains the red texture only. Correct luminance weights keep them
    // strongly correlated; swapping red and blue weights makes them diverge.
    a_pixels[static_cast<size_t>(i)] = 0xff000000u | (blue << 16) | red;
    b_pixels[static_cast<size_t>(i)] = 0xff000000u | red;
  }
  kp::FusionLineRecord a{}, b{};
  prepare(a, a_pixels, 30.0, 7);
  prepare(b, b_pixels, 30.003, 7);
  return check(lock.observe(a, b, 30.01),
               "RGBX correlation uses the same red/blue channel order as the fusion pipeline");
}
bool natural_video_edges_do_not_fail_peak_margin() {
  kp::FusionLiveClockLock lock;
  std::array<uint32_t,720>a_pixels{},b_pixels{};
  make_video_line(a_pixels, 0);
  for (int x=0;x<720;++x)
    b_pixels[static_cast<size_t>(x)] = a_pixels[static_cast<size_t>(std::clamp(x-2,0,719))];
  kp::FusionLineRecord a{},b{};
  prepare(a,a_pixels,10.0,4);
  prepare(b,b_pixels,10.003,4);
  return check(lock.observe(a,b,10.01),
               "natural video line with correlated adjacent shifts remains usable");
}
bool reject_out_of_bounds_row_widths() {
  kp::FusionLiveClockLock lock;
  std::array<uint32_t,720> pixels{};
  uint32_t state = 0x31415926u;
  for (auto &p : pixels) {
    state = state * 1664525u + 1013904223u;
    const uint8_t y = static_cast<uint8_t>(state >> 24);
    p = 0xff000000u | (uint32_t(y) << 16) | (uint32_t(y) << 8) | y;
  }
  kp::FusionLineRecord a{}, b{};
  prepare(a,pixels,1.0,1);
  prepare(b,pixels,1.002,1);
  a.width = kp::kFusionLineMaxWidth + 1;
  b.width = kp::kFusionLineMaxWidth + 1;
  if (!check(!lock.observe(a,b,1.01),"oversized rows are rejected before pixel access")) return false;
  a.width = 95;
  b.width = 95;
  return check(!lock.observe(a,b,1.02),"rows below the correlation minimum are rejected");
}
bool reject_flat_rows_and_expire_holdover(){
  kp::FusionLiveClockLock lock;
  std::array<uint32_t,720>a_pixels{},b_pixels{};a_pixels.fill(0xff777777u);b_pixels=a_pixels;
  kp::FusionLineRecord a{},b{};prepare(a,a_pixels,1.0,1);prepare(b,b_pixels,1.003,1);
  if(!check(!lock.observe(a,b,1.01),"flat ambiguous rows cannot calibrate clock"))return false;
  return check(lock.status(2.0).state==kp::FusionClockLockState::Unlocked,
               "no observations means unlocked");
}
bool long_gap_restarts_fit(){
  kp::FusionLiveClockLock lock;
  std::array<uint32_t,720>a_pixels{},b_pixels{};uint32_t s=91;
  for(auto &p:a_pixels){s=s*1664525u+1013904223u;const uint8_t y=static_cast<uint8_t>(s>>24);p=0xff000000u|(uint32_t(y)*0x00010101u);}
  for(int x=0;x<720;++x)b_pixels[static_cast<size_t>(x)]=a_pixels[static_cast<size_t>(std::clamp(x-2,0,719))];
  for(int i=0;i<12;++i){kp::FusionLineRecord a{},b{};prepare(a,a_pixels,20+i*.025,i);prepare(b,b_pixels,20.002+i*.025,i);lock.observe(a,b,20.01+i*.025);}
  kp::FusionLineRecord a{},b{};prepare(a,a_pixels,21.0,12);prepare(b,b_pixels,21.002,12);
  if(!check(lock.observe(a,b,21.01),"first row after long gap is accepted as new acquisition"))return false;
  const auto status = lock.status(21.01);
  return check(status.observations==1,"old fit samples are discarded after holdover expiry") &&
         check(status.offset_s==0.0 && status.drift_ppm==0.0 && status.residual_rms_s==0.0,
               "expired fit estimates are cleared during reacquisition");
}
bool zero_time_observation_still_expires_holdover(){
  kp::FusionClockLockConfig config{};
  config.minimum_observation_interval_s = 0.0;
  kp::FusionLiveClockLock lock(config);
  std::array<uint32_t,720>a_pixels{},b_pixels{};
  uint32_t state=0x9e3779b9u;
  for(auto &p:a_pixels){state^=state<<13;state^=state>>17;state^=state<<5;const uint8_t y=static_cast<uint8_t>(state>>24);p=0xff000000u|(uint32_t(y)<<16)|(uint32_t(y)<<8)|y;}
  for(int x=0;x<720;++x)b_pixels[static_cast<size_t>(x)]=a_pixels[static_cast<size_t>(std::clamp(x-2,0,719))];
  for(int i=0;i<10;++i){
    const double ta=10.0+i*0.025;
    kp::FusionLineRecord a{},b{};prepare(a,a_pixels,ta,i);prepare(b,b_pixels,ta+0.002,i);
    if(!check(lock.observe(a,b,0.0),"zero-based monotonic observation accepted"))return false;
  }
  if(!check(lock.status(0.0).state==kp::FusionClockLockState::Locked,
            "lock can be acquired when monotonic observation time is zero"))return false;
  const double nan = std::numeric_limits<double>::quiet_NaN();
  if(!check(lock.status(nan).state==kp::FusionClockLockState::Unlocked,
            "non-finite status clock fails closed"))return false;
  if(!check(!lock.calibration(nan).valid,
            "non-finite calibration clock cannot return a valid mapping"))return false;
  if(!check(lock.status(-0.01).state==kp::FusionClockLockState::Unlocked,
            "backwards status clock cannot retain a stale lock"))return false;
  return check(lock.status(0.36).state==kp::FusionClockLockState::Unlocked,
               "holdover expires after a zero-time last observation");
}
bool generation_change_resets_acquisition(){
  kp::FusionLiveClockLock lock;
  std::array<uint32_t,720>a_pixels{},b_pixels{};uint32_t s=7;
  for(auto &p:a_pixels){s=s*1664525u+1013904223u;const uint8_t y=static_cast<uint8_t>(s>>24);p=0xff000000u|(uint32_t(y)*0x00010101u);}
  for(int x=0;x<720;++x)b_pixels[static_cast<size_t>(x)]=a_pixels[static_cast<size_t>(std::clamp(x-1,0,719))];
  for(int i=0;i<10;++i){kp::FusionLineRecord a{},b{};prepare(a,a_pixels,5+i*.03,i);prepare(b,b_pixels,5.002+i*.03,i);lock.observe(a,b,5.01+i*.03);}
  kp::FusionLineRecord a{},b{};prepare(a,a_pixels,5.4,11,2);prepare(b,b_pixels,5.402,11);
  lock.observe(a,b,5.41);
  const auto status = lock.status(5.41);
  return check(status.observations==1,"generation change discards prior calibration history") &&
         check(status.offset_s==0.0 && status.drift_ppm==0.0 && status.residual_rms_s==0.0,
               "generation change clears stale calibration diagnostics");
}
}
int main(){return acquire_offset_and_drift()&&rgbx_channel_order_is_respected()&&natural_video_edges_do_not_fail_peak_margin()&&
  reject_out_of_bounds_row_widths()&&reject_flat_rows_and_expire_holdover()&&long_gap_restarts_fit()&&
  zero_time_observation_still_expires_holdover()&&generation_change_resets_acquisition()?0:1;}
