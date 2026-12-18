#pragma once

namespace kp {

// A queued gap belongs to the context carried by that FusionWork item. When the
// drained batch crosses a context boundary, discard any pending gap from the
// previous generation before considering the new item's gap flag.
inline bool fusion_work_gap_after_item(bool pending_gap, bool context_changed,
                                       bool item_gap) noexcept {
  return context_changed ? item_gap : (pending_gap || item_gap);
}

}  // namespace kp
