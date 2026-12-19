// fpvDROID radio: what a watch does with the adapter's two antennas.
#pragma once

namespace kp {

// Path A alone; both combined (analog: maximal-ratio, combine.h; HDZero: in its decoder, carrier by carrier); or the
// cleaner of the two alone at a time (analog: combine.h, select; HDZero: dsp/hdz/select.h), for less processing than
// combining.
enum class Diversity { Off, Combine, Best, Fusion };

// Optical capture is attached to the final FrameSink after mode selection and FrameGate,
// so Off, Combine, Best and Fusion all expose the raster actually delivered to the renderer.
inline bool optical_line_capture_supported(Diversity) { return true; }

inline const char *diversity_name(Diversity d) {
  switch (d) {
    case Diversity::Combine: return "combine";
    case Diversity::Best: return "best";
    case Diversity::Fusion: return "fusion";
    case Diversity::Off: break;
  }
  return "off";
}

}  // namespace kp
