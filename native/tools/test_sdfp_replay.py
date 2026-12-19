#!/usr/bin/env python3
"""Regression tests for recorded Fusion replay failure classification."""
import unittest

from sdfp_replay import validate_fusion_exit_code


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


if __name__ == "__main__":
    unittest.main()
