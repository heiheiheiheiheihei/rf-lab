#!/usr/bin/env python3
"""Static guardrails for the on-board hardware feedback layer.

The ESP32-DIV V2 has no PSRAM and the BLE/WiFi apps already run close to the
heap floor, so the feedback layer must stay heap-free and must not spawn a task
or timer thread of its own (one static FreeRTOS software timer on the existing
timer daemon is allowed). These tests keep that contract visible in host CI.
"""

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OVERLAY = ROOT / "overlay"
PATCH = ROOT / "patches" / "0001-esp32div-board.patch"


class TestHwFeedback(unittest.TestCase):
    def setUp(self):
        self.core = (OVERLAY / "components" / "notification" / "hw_feedback.c").read_text(
            encoding="utf-8"
        )
        self.header = (OVERLAY / "components" / "notification" / "hw_feedback.h").read_text(
            encoding="utf-8"
        )
        self.ui = (OVERLAY / "components" / "gui" / "hw_feedback_ui.h").read_text(
            encoding="utf-8"
        )
        self.patch = PATCH.read_text(encoding="utf-8")

    def test_overlay_files_present(self):
        for rel in (
            "components/notification/hw_feedback.c",
            "components/notification/hw_feedback.h",
            "components/gui/hw_feedback_ui.h",
        ):
            self.assertTrue((OVERLAY / rel).is_file(), rel)

    def test_ws2812_chain_and_bar_renderer(self):
        board = (OVERLAY / "components" / "furi_hal" / "boards" / "board_esp32div.h").read_text(
            encoding="utf-8"
        )
        self.assertIn("#define BOARD_WS2812_LED_COUNT  4", board)
        self.assertIn("furi_hal_light_set_pixel", self.core)
        self.assertIn("hw_feedback_push_leds", self.core)

    def test_core_has_no_heap_allocation_or_new_task(self):
        # Comments may mention malloc/tasks in prose; inspect the code only.
        code = re.sub(r"/\*.*?\*/", "", self.core, flags=re.S)
        code = re.sub(r"//[^\n]*", "", code)
        for token in ("malloc", "calloc", "realloc", "furi_thread_alloc", "xTaskCreate"):
            self.assertIsNone(
                re.search(rf"\b{token}\b", code), f"forbidden runtime allocation: {token}"
            )
        self.assertIsNone(re.search(r"\bfree\s*\(", code), "forbidden heap free")
        self.assertIn("xTimerCreateStatic", code)
        self.assertIn("StaticTimer_t", code)

    def test_settings_persisted_and_led_release_coordinated(self):
        for needle in (
            'INT_PATH(".hw_feedback.settings")',
            "saved_struct_load(",
            "saved_struct_save(",
            "hw_feedback_led_active",
            "hw_feedback_set_led_release_callback",
            "furi_hal_light_is_ws2812_suspended",
            "FuriHalRtcFlagStealthMode",
        ):
            self.assertIn(needle, self.core)
        for symbol in (
            "hw_feedback_init",
            "hw_feedback_event",
            "hw_feedback_rssi",
            "hw_feedback_clear",
            "hw_feedback_led_active",
            "hw_feedback_set_led_mode",
            "hw_feedback_set_buzzer_mode",
        ):
            self.assertIn(symbol, self.header)

    def test_notification_yields_led_while_feedback_active(self):
        for needle in (
            'SRCS "notification.c" "hw_feedback.c"',
            "if(hw_feedback_led_active()) return;",
            "notification_hw_feedback_release_callback",
            "hw_feedback_init();",
        ):
            self.assertIn(needle, self.patch)

    def test_rssi_bar_mapping_is_monotonic(self):
        self.assertIn("rssi > -128", self.ui)
        for rssi, expected in (("-58", 4), ("-70", 3), ("-82", 2)):
            self.assertRegex(
                self.ui,
                rf"if\(rssi >= {rssi}\) return {expected};",
                f"missing threshold {rssi} -> {expected}",
            )
        self.assertRegex(self.ui, r"return 1;\s*\n}")


if __name__ == "__main__":
    unittest.main()
