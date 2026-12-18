// fpvDROID radio: what a watch does with the adapter's two antennas.
#pragma once

namespace kp {

// Path A alone; both combined (analog: maximal-ratio, combine.h; HDZero: in its decoder, carrier by carrier); or the
// cleaner of the two alone at a time (analog: combine.h, select; HDZero: dsp/hdz/select.h), for less processing than
// combining.
enum class Diversity { Off, Combine, Best, Fusion };

// Optical line capture observes the single decoded raster. Fusion publishes a different, assembled raster,
// so reporting A-path optical latency as Fusion latency would be misleading.
inline bool optical_line_capture_supported(Diversity d) { return d != Diversity::Fusion; }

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
