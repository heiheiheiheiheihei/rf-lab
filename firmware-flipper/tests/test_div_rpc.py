#!/usr/bin/env python3
"""Host-side tests for the minimal Flipper RPC client (no hardware needed)."""
import importlib.util
import unittest
from pathlib import Path

MOD_PATH = Path(__file__).resolve().parent.parent / "div_rpc.py"
spec = importlib.util.spec_from_file_location("div_rpc", MOD_PATH)
div_rpc = importlib.util.module_from_spec(spec)
spec.loader.exec_module(div_rpc)


class TestProto(unittest.TestCase):
    def test_varint_roundtrip(self):
        for n in (0, 1, 127, 128, 300, 2**32 - 1, 2**64 - 1):
            enc = div_rpc.enc_varint(n)
            val, idx = div_rpc.dec_varint(enc, 0)
            self.assertEqual((val, idx), (n, len(enc)))

    def test_main_encode_parse_ping(self):
        body = div_rpc.make_main(7, div_rpc.TAG_PING_REQ, div_rpc.f_bytes(1, b"hi"))
        parsed = div_rpc.parse_main(body)
        self.assertEqual(parsed["cmd_id"], 7)
        self.assertEqual(parsed["content_tag"], div_rpc.TAG_PING_REQ)
        self.assertEqual(div_rpc.decode_ping(parsed["content"]), b"hi")

    def test_device_info_fields_and_has_next(self):
        payload = div_rpc.f_bytes(1, "heap_free") + div_rpc.f_bytes(2, "1234")
        body = div_rpc.make_main(9, div_rpc.TAG_SYSTEM_DEVICE_INFO_RESP, payload) + div_rpc.f_varint(3, 1)
        parsed = div_rpc.parse_main(body)
        self.assertEqual(div_rpc.decode_device_info(parsed["content"]), ("heap_free", "1234"))
        self.assertTrue(parsed["has_next"])

    def test_screen_frame_decode(self):
        payload = div_rpc.f_bytes(1, bytes(range(256)) * 4) + div_rpc.f_varint(2, 1)
        data, orient = div_rpc.decode_screen_frame(payload)
        self.assertEqual(len(data), 1024)
        self.assertEqual(orient, 1)

    def test_storage_file_and_list_decode(self):
        f = (div_rpc.f_varint(1, 1) + div_rpc.f_bytes(2, "subghz") +
             div_rpc.f_varint(3, 42) + div_rpc.f_bytes(4, b"payload"))
        lst = div_rpc.f_bytes(1, f) + div_rpc.f_bytes(1, f)
        files = div_rpc.decode_storage_list(lst)
        self.assertEqual(len(files), 2)
        self.assertEqual(files[0]["name"], "subghz")
        self.assertEqual(files[0]["size"], 42)
        self.assertEqual(files[0]["data"], b"payload")

    def test_storage_write_message_shape(self):
        # storage_write builds path(1) + file(2){size(3), data(4)}
        data = b"\x19" + b"\x00" * 8
        file_msg = div_rpc.f_varint(3, len(data)) + div_rpc.f_bytes(4, data)
        payload = div_rpc.f_bytes(1, "/int/.bt.settings") + div_rpc.f_bytes(2, file_msg)
        fields = dict((t, v) for t, w, v in div_rpc.pb_fields(payload))
        self.assertEqual(fields[1], b"/int/.bt.settings")
        inner = div_rpc.pb_fields(fields[2])
        self.assertIn((4, 2, data), inner)


if __name__ == "__main__":
    unittest.main()
