#!/usr/bin/env python3
"""Regression tests for recorded Fusion replay failure classification."""
import unittest

from sdfp_replay import validate_fusion_exit_code, validate_fusion_stats


def fusion_summary(**overrides):
    stats = {
        "frame_callbacks": 0, "completed_fields": 0, "complete_row_fields": 0,
        "rejected_frames": 0, "queue_drops": 0, "push_rejects_a": 0,
        "push_rejects_b": 0, "fused_rows": 0, "lost_rows": 0,
        "assembler_accepted_rows": 105, "assembler_rejected_rows": 0,
        "assembler_completed_fields": 0, "frame_gate_forwarded": 0,
        "field_start_rejections": 0, "row_order_rejections": 0,
        "assembler_aborted_fields": 0, "large_forward_gaps": 0,
        "input_a_gaps": 0, "input_b_gaps": 0, "input_time_pairs": 105,
        "input_identity_pairs": 105, "input_row_mismatch": 0,
        "input_parity_mismatch": 0, "input_pal_v_mismatch": 1,
        "clock_observations": 1, "early_row_zero_restarts": 0,
        "backwards_rows": 0, "parity_changes_mid_field": 0,
        "input_generation_changes_mid_field": 0,
        "decoder_generation_changes_mid_field": 0,
        "field_sequence_changes_mid_field": 0, "clock_rejections": 104,
    }
    stats.update(overrides)
    values = " ".join(f"{key}={value}" for key, value in stats.items()
                      if key not in ("input_a_gaps", "input_b_gaps"))
    return (
        "fusion_replay " + values +
        " input_a_gaps=0/0 max=0 resets=0 seq_changes=0 epoch_changes=0" +
        " input_b_gaps=0/0 max=0 resets=0 seq_changes=0 epoch_changes=0"
    )


class FusionReplayExitCodeTests(unittest.TestCase):
    def test_success_is_not_a_short_capture(self):
        self.assertFalse(validate_fusion_exit_code(
            0, context="fixture", log="fusion_replay completed_fields=20"
        ))

    def test_short_capture_is_the_only_fallback_eligible_failure(self):
        self.assertTrue(validate_fusion_exit_code(
            4, context="fixture", log="fusion_replay completed_fields=2"
        ))

    def test_io_usage_and_unexpected_failures_cannot_be_tail_repeated(self):
        for code in (1, 2, 3, 5, 127):
            with self.subTest(code=code):
                with self.assertRaisesRegex(RuntimeError, "unexpected exit code"):
                    validate_fusion_exit_code(
                        code, context="fixture", log="fusion_replay completed_fields=2"
                    )

    def test_integrity_clean_short_capture_can_be_extended(self):
        stats = validate_fusion_stats(
            fusion_summary(), minimum_fields=0, context="short fixture",
            require_output=False,
        )
        self.assertEqual(stats["input_time_pairs"], 105)
        self.assertEqual(stats["fused_rows"], 0)

    def test_short_capture_must_not_pass_as_final_fusion_output(self):
        with self.assertRaisesRegex(RuntimeError, "no fused rows"):
            validate_fusion_stats(
                fusion_summary(), minimum_fields=0, context="short fixture"
            )

    def test_multiple_pal_v_state_disagreements_reject_short_capture(self):
        with self.assertRaisesRegex(RuntimeError, "PAL V-switch"):
            validate_fusion_stats(
                fusion_summary(input_pal_v_mismatch=2), minimum_fields=0,
                context="short fixture", require_output=False,
            )


if __name__ == "__main__":
    unittest.main()
