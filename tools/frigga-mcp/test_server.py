#!/usr/bin/env python3
import base64
import json
import tempfile
import unittest
import zlib
from pathlib import Path
from unittest.mock import MagicMock

from server import EditorRpc, McpServer, ppm_to_png


class FakeRpc:
    def __init__(self):
        self.calls = []

    def call(self, method, params):
        self.calls.append((method, params))
        return {"result": {"ok": True, "data": {"method": method}}}


class McpServerTests(unittest.TestCase):
    def setUp(self):
        self.rpc = FakeRpc()
        self.server = McpServer(self.rpc)

    def test_initialize(self):
        response = self.server.handle({
            "jsonrpc": "2.0",
            "id": 1,
            "method": "initialize",
            "params": {"protocolVersion": "2024-11-05"},
        })
        self.assertEqual(response["id"], 1)
        self.assertIn("tools", response["result"]["capabilities"])

    def test_tools_list(self):
        response = self.server.handle({"jsonrpc": "2.0", "id": 2, "method": "tools/list"})
        self.assertTrue(response["result"]["tools"])
        names = {tool["name"] for tool in response["result"]["tools"]}
        self.assertIn("scene.inspect", names)
        self.assertIn("input.inspect", names)
        self.assertIn("input.replace", names)
        self.assertIn("modules.create", names)
        self.assertIn("modules.list", names)
        self.assertIn("modules.build", names)
        self.assertIn("modules.reload", names)

    def test_tool_call_is_forwarded(self):
        response = self.server.handle({
            "jsonrpc": "2.0",
            "id": 3,
            "method": "tools/call",
            "params": {"name": "scene.inspect", "arguments": {}},
        })
        self.assertEqual(self.rpc.calls, [("scene.inspect", {})])
        self.assertFalse(response["result"]["isError"])
        self.assertEqual(json.loads(response["result"]["content"][0]["text"])["ok"], True)

    def test_modules_create_is_forwarded(self):
        response = self.server.handle({
            "jsonrpc": "2.0",
            "id": 4,
            "method": "tools/call",
            "params": {"name": "modules.create", "arguments": {"name": "Player Animation"}},
        })
        self.assertEqual(self.rpc.calls, [("modules.create", {"name": "Player Animation"})])
        self.assertFalse(response["result"]["isError"])

    def test_modules_set_enabled_underscore_alias(self):
        response = self.server.handle({
            "jsonrpc": "2.0",
            "id": 5,
            "method": "tools/call",
            "params": {
                "name": "modules_set_enabled",
                "arguments": {"id": "playeranimation", "enabled": True},
            },
        })
        self.assertEqual(
            self.rpc.calls,
            [("modules.set_enabled", {"id": "playeranimation", "enabled": True})],
        )
        self.assertFalse(response["result"]["isError"])

    def test_input_replace_underscore_alias(self):
        response = self.server.handle({
            "jsonrpc": "2.0",
            "id": 6,
            "method": "tools/call",
            "params": {
                "name": "input_replace",
                "arguments": {"map": {"version": 1, "actions": {}, "axes": {}}, "dry_run": True},
            },
        })
        self.assertEqual(
            self.rpc.calls,
            [("input.replace", {"map": {"version": 1, "actions": {}, "axes": {}}, "dry_run": True})],
        )
        self.assertFalse(response["result"]["isError"])


    def test_render_debug_view_underscore_alias(self):
        self.server.handle({
            "jsonrpc": "2.0",
            "id": 7,
            "method": "tools/call",
            "params": {"name": "render_debug_view", "arguments": {"view": "Shadows"}},
        })
        self.assertEqual(self.rpc.calls, [("render.debug_view", {"view": "Shadows"})])


    def test_profiler_underscore_aliases(self):
        for name in ("summary", "frame", "scope"):
            self.server.handle({
                "jsonrpc": "2.0",
                "id": 8,
                "method": "tools/call",
                "params": {"name": f"profiler_{name}", "arguments": {"top": 3}},
            })
        self.assertEqual(self.rpc.calls, [
            ("profiler.summary", {"top": 3}),
            ("profiler.frame", {"top": 3}),
            ("profiler.scope", {"top": 3}),
        ])

    def test_viewport_capture_returns_a_png(self):
        with tempfile.TemporaryDirectory() as folder:
            ppm = Path(folder) / "capture.ppm"
            # Pixel bytes include a newline, which also separates the header fields.
            ppm.write_bytes(b"P6\n2 1\n255\n" + bytes([10, 20, 30, 255, 0, 10]))
            self.rpc.call = lambda method, params: {
                "result": {"ok": True, "data": {"path": str(ppm)}}}
            response = self.server.handle({
                "jsonrpc": "2.0",
                "id": 8,
                "method": "tools/call",
                "params": {"name": "viewport_capture", "arguments": {}},
            })
            text, image = response["result"]["content"]
            png = base64.b64decode(image["data"])
            self.assertEqual(image["mimeType"], "image/png")
            self.assertEqual(Path(json.loads(text["text"])["data"]["path"]).read_bytes(), png)
            self.assertFalse(ppm.exists())
        start = png.index(b"IDAT") + 4
        self.assertEqual(zlib.decompress(png[start:png.index(b"IEND") - 8]),
                         bytes([0, 10, 20, 30, 255, 0, 10]))

    def test_dotted_names_keep_their_underscores(self):
        called = []

        def call(method, params):
            called.append(method)
            return {"result": {"ok": True}}

        self.rpc.call = call
        for name in ("render.debug_view", "render_debug_view"):
            self.server.handle({"jsonrpc": "2.0", "id": 9, "method": "tools/call",
                                "params": {"name": name, "arguments": {}}})
        self.assertEqual(called, ["render.debug_view"] * 2)

    def test_invalid_capture_is_rejected(self):
        with self.assertRaises(ValueError):
            ppm_to_png(b"P6\n2 2\n255\nshort")


class EditorRpcReconnectTests(unittest.TestCase):
    def test_mutation_is_not_retried_after_response_timeout(self):
        rpc = EditorRpc(Path("/tmp/frigga-mcp-test.endpoint"), timeout=1.0)
        rpc.sock = MagicMock()
        sent = []
        rpc._send = sent.append
        rpc._read = MagicMock(side_effect=TimeoutError("response timed out"))
        rpc.close = MagicMock()

        with self.assertRaises(RuntimeError):
            rpc.call("scene.create", {"name": "Example"})

        self.assertEqual(len(sent), 1)

    def test_malformed_response_drops_the_connection(self):
        rpc = EditorRpc(Path("/tmp/frigga-mcp-test.endpoint"), timeout=1.0)
        rpc.sock = MagicMock()
        rpc._send = MagicMock()
        rpc._read = MagicMock(side_effect=json.JSONDecodeError("bad", "{", 1))

        with self.assertRaises(ValueError):
            rpc.call("scene.inspect", {})

        self.assertIsNone(rpc.sock)

    def test_call_reconnects_after_connection_drop(self):
        rpc = EditorRpc(Path("/tmp/frigga-mcp-test.endpoint"), timeout=1.0)
        rpc.sock = MagicMock()
        reads = {"n": 0}
        connects = {"n": 0}

        def fake_send(_message):
            return None

        def fake_read():
            reads["n"] += 1
            if reads["n"] == 1:
                raise ConnectionError("Editor closed the MCP connection")
            return {"result": {"ok": True, "data": {}}}

        def fake_connect():
            connects["n"] += 1
            rpc.sock = MagicMock()

        rpc._send = fake_send
        rpc._read = fake_read
        rpc.connect = fake_connect

        result = rpc.call("scene.inspect", {})
        self.assertTrue(result["result"]["ok"])
        self.assertEqual(reads["n"], 2)
        self.assertEqual(connects["n"], 1)
        self.assertIsNotNone(rpc.sock)

    def test_call_without_editor_raises_clear_error(self):
        missing = Path(tempfile.gettempdir()) / "frigga-mcp-test-missing.endpoint"
        if missing.exists():
            missing.unlink()
        rpc = EditorRpc(missing, timeout=0.2)
        with self.assertRaises(RuntimeError) as ctx:
            rpc.call("scene.inspect", {})
        self.assertIn("not running", str(ctx.exception))

    def test_mcp_server_survives_editor_unavailable(self):
        missing = Path(tempfile.gettempdir()) / "frigga-mcp-test-missing.endpoint"
        if missing.exists():
            missing.unlink()
        rpc = EditorRpc(missing, timeout=0.2)
        server = McpServer(rpc)

        init = server.handle({
            "jsonrpc": "2.0",
            "id": 1,
            "method": "initialize",
            "params": {"protocolVersion": "2024-11-05"},
        })
        self.assertIn("result", init)

        call = server.handle({
            "jsonrpc": "2.0",
            "id": 2,
            "method": "tools/call",
            "params": {"name": "scene.inspect", "arguments": {}},
        })
        self.assertIn("error", call)
        self.assertIn("not running", call["error"]["message"])

        again = server.handle({
            "jsonrpc": "2.0",
            "id": 3,
            "method": "initialize",
            "params": {"protocolVersion": "2024-11-05"},
        })
        self.assertIn("result", again)


if __name__ == "__main__":
    unittest.main()
