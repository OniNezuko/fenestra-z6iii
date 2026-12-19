"""Host regressions for the C2.01 debug bridge protocol, CLI, and build."""
import contextlib
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "host"))

import z63_debug_cli as cli
import z63_debug_preimages as debug_preimages
from ptp_client import Client
import z63_ptp_profile as ptp_profile
import z63_item51_preimages as item51_preimages


def _compiler():
    compiler = shutil.which("clang") or shutil.which("gcc")
    if not compiler:
        raise unittest.SkipTest("host C compiler required")
    return compiler


class BridgeServer:
    def __init__(self, *, auto_ack=True):
        self.auto_ack = auto_ack
        self.submitted = None
        self.issue_count = 0
        self.completed_sequence = 0
        self.completed_result = 0
        self.pending_sequence = 0
        self.pending_action = 0
        self.denied_write_attempts = 0
        self.bad_flags = False
        self.config = [0] * 8
        self.probe = bytearray(256)
        self.modules = [
            {
                "name": f"mod{i}".encode(),
                "digest": bytes([i]) * 32,
                "phase": i % 5,
                "entered": 1 if i else 0,
                "ui_puts": i,
                "bytes": 1000 + i,
            }
            for i in range(9)
        ]
        self.log_records = [
            {"sequence": seq, "time": seq * 10, "level": seq & 3,
             "text": f"event{seq}".encode()}
            for seq in range(3, 19)
        ]
        self.log_dropped = 2

    def hello(self):
        return (
            struct.pack("<4sIQ4I", b"FXP2", 2, 0x123456789, 1024, 515, 201, 1)
            + struct.pack("<I", 0) + struct.pack("<I", 4)
            + b"Z6III".ljust(24, b"\0")
        )

    def read(self, opcode, params, maximum):
        if opcode == 0x95E0:
            return self.hello()
        if opcode != 0x95E2 or maximum != 1056 or self.submitted is None:
            raise AssertionError("unexpected PTP read")
        request = self.submitted
        magic, version, backend_op, _session, request_id, length, status, crc = \
            struct.unpack_from("<4sHHQIIII", request)
        if (magic, version, backend_op, status) != (b"FXP2", 2, cli.BRIDGE_OPERATION, 0):
            raise AssertionError("unexpected FXP2 submit")
        if zlib.crc32(request[:28] + b"\0" * 4 + request[32:]) != crc:
            raise AssertionError("bad FXP2 request CRC")
        reply = self.debug_reply(request[32:32 + length])
        head = bytearray(request[:24])
        struct.pack_into("<I", head, 20, len(reply))
        raw = bytes(head) + struct.pack("<I", 0x80000000) + bytes(4) + reply
        crc = zlib.crc32(raw[:28] + bytes(4) + raw[32:]) & 0xFFFFFFFF
        return raw[:28] + struct.pack("<I", crc) + raw[32:]

    def write(self, opcode, params, payload):
        if opcode != 0x95E1 or params:
            raise AssertionError("unexpected PTP write")
        self.submitted = bytes(payload)

    def _reply(self, operation, request_id, status=0, data=b"", *, flags=1, sequence=0):
        return struct.pack(
            "<4sHHIIIIII", b"FDBR", 2, operation, request_id, status,
            len(data), 0 if self.bad_flags else flags, sequence, 0,
        ) + data

    def debug_reply(self, request):
        magic, version, operation, request_id, arg0, address, arg1, reserved = \
            struct.unpack_from("<4sHHIIQII", request)
        if (magic, version, reserved) != (b"FDBG", 2, 0) or not request_id:
            return self._reply(operation, request_id, 4)
        payload = request[32:]
        if operation != cli.PROBE_WRITE and payload:
            return self._reply(operation, request_id, 1)
        if operation == cli.PROBE_WRITE and (not payload or arg1 != len(payload)):
            return self._reply(operation, request_id, 1)
        if operation == cli.WRITE_MEMORY:
            self.denied_write_attempts += 1
            return self._reply(operation, request_id, 5)
        if operation == cli.STATUS:
            if self.pending_sequence and self.auto_ack:
                self.completed_sequence = self.pending_sequence
                self.completed_result = 0
                self.pending_sequence = 0
            data = struct.pack(
                "<14I", 2, 0, 1, 1, 1, len(self.modules), 6,
                min(16, len(self.log_records)), self.log_dropped,
                self.issue_count, self.completed_sequence, self.completed_result, 1, 1)
            return self._reply(operation, request_id, 0, data)
        if operation == cli.REGISTERS:
            return self._reply(operation, request_id, 0, struct.pack("<10Q", *range(10)))
        if operation == cli.READ_MEMORY:
            if not 1 <= arg1 <= 512:
                return self._reply(operation, request_id, 1)
            if address < 0xA00010000 or address + arg1 > 0xA00011000:
                return self._reply(operation, request_id, 5)
            data = bytes((address + index) & 0xFF for index in range(arg1))
            return self._reply(operation, request_id, 0, data)
        if operation == cli.MODULES:
            if not 1 <= arg1 <= 8:
                return self._reply(operation, request_id, 1)
            chosen = self.modules[arg0:arg0 + arg1]
            body = bytearray(struct.pack("<II", len(self.modules), len(chosen)))
            for module in chosen:
                body.extend(module["name"].ljust(16, b"\0"))
                body.extend(module["digest"])
                body.extend(struct.pack(
                    "<4I", module["phase"], module["entered"],
                    module["ui_puts"], module["bytes"]))
            return self._reply(operation, request_id, 0, bytes(body))
        if operation == cli.LOGS:
            if not 1 <= arg1 <= 8:
                return self._reply(operation, request_id, 1)
            chosen = [row for row in self.log_records if row["sequence"] > address][:arg1]
            last = chosen[-1]["sequence"] if chosen else 0
            body = bytearray(struct.pack("<QII", last, self.log_dropped, len(chosen)))
            for row in chosen:
                text = row["text"]
                body.extend(struct.pack(
                    "<4I", row["sequence"], row["time"], row["level"], len(text)))
                body.extend(text.ljust(48, b"\0"))
            return self._reply(operation, request_id, 0, bytes(body))
        if operation == cli.MENU:
            data = struct.pack(
                "<IIIIQQ", 1, 51, 2, 0, 0x0002000070000000, 0xA1001234)
            return self._reply(operation, request_id, 0, data)
        if operation == cli.TRIGGER:
            if arg0 not in (1, 2) or address or arg1:
                return self._reply(operation, request_id, 1)
            if self.pending_sequence:
                return self._reply(operation, request_id, 2)
            self.issue_count += 1
            self.pending_sequence = self.issue_count
            self.pending_action = arg0
            data = struct.pack("<II", self.issue_count, arg0)
            return self._reply(operation, request_id, 0, data)
        if operation == cli.REMOTE_KEY:
            masks = {1: 1 << 5, 2: 1 << 4, 3: 1 << 6, 4: 1 << 7,
                     5: 1 << 16, 6: 1 << 31, 7: 1 << 30}
            if arg0 not in masks or address or arg1:
                return self._reply(operation, request_id, 1)
            data = struct.pack("<4I", arg0, masks[arg0], 1, 0)
            return self._reply(operation, request_id, 0, data)
        if operation == cli.REMOTE_TOGGLE:
            if arg0 >= len(self.modules) or arg1 not in (0, 1) or address:
                return self._reply(operation, request_id, 6)
            data = struct.pack("<6I", arg0, arg1, 1, 1, 1, 0)
            return self._reply(operation, request_id, 0, data)
        if operation == cli.REMOTE_TEST:
            if address or arg1:
                return self._reply(operation, request_id, 1)
            if arg0 == cli.TEST_ALL:
                indices = list(range(len(self.modules)))
            elif arg0 < len(self.modules):
                indices = [arg0]
            else:
                return self._reply(operation, request_id, 6)
            body = bytearray(struct.pack("<4I", len(indices), 0, 0, 1))
            passed = failed = 0
            for index in indices:
                result = 8 if index == 2 else 0
                if result:
                    failed += 1
                else:
                    passed += 1
                body.extend(struct.pack("<6I", index, result, 1, 1, 1, 0))
            struct.pack_into("<I", body, 4, passed)
            struct.pack_into("<I", body, 8, failed)
            return self._reply(operation, request_id, 0, bytes(body))
        if operation in (cli.CONFIG_GET, cli.CONFIG_SET):
            if address or not 0 <= arg0 < 8:
                return self._reply(operation, request_id, 6 if not 0 <= arg0 < 8 else 1)
            if operation == cli.CONFIG_SET:
                self.config[arg0] = arg1
            data = struct.pack("<4I", arg0, self.config[arg0], 3, 0)
            return self._reply(operation, request_id, 0, data)
        if operation == cli.PROBE_READ:
            if address or not 1 <= arg1 <= 64 or arg0 + arg1 > len(self.probe):
                return self._reply(operation, request_id, 1)
            return self._reply(operation, request_id, 0, bytes(self.probe[arg0:arg0 + arg1]))
        if operation == cli.PROBE_WRITE:
            if address or len(payload) != arg1 or not 1 <= arg1 <= 64 or arg0 + arg1 > len(self.probe):
                return self._reply(operation, request_id, 1)
            self.probe[arg0:arg0 + arg1] = payload
            return self._reply(operation, request_id, 0, struct.pack("<II", arg0, arg1))
        return self._reply(operation, request_id, 3)


class DebugProtocolTests(unittest.TestCase):
    def test_c_protocol_fixture(self):
        build = ROOT / "build"
        build.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="z63-debug-", dir=build) as temporary:
            binary = Path(temporary) / "fixture.exe"
            command = [
                _compiler(), "-std=c11", "-Wall", "-Wextra", "-Werror",
                "-Wconversion", "-Wshadow", "-I", str(ROOT / "include"),
                str(ROOT / "src" / "z63_debug_protocol.c"),
                str(ROOT / "src" / "sha256.c"),
                str(ROOT / "src" / "memory.c"),
                str(ROOT / "tests" / "z63_debug_protocol_fixture.c"),
                "-o", str(binary),
            ]
            built = subprocess.run(command, capture_output=True, text=True, timeout=60)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([str(binary)], capture_output=True, text=True, timeout=10)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            self.assertIn("Z63_DEBUG_PROTOCOL_OK", ran.stdout)


class DebugCliTests(unittest.TestCase):
    def setUp(self):
        self.server = BridgeServer()
        self.transport = self.server
        self.client = Client(self.transport)
        self.bridge = cli.DebugBridgeClient(self.client)
        self.bridge.hello()

    def test_status_registers_and_menu(self):
        status = self.bridge.status()
        self.assertFalse(status["read_only"])
        self.assertTrue(status["write_enabled"])
        self.assertFalse(status["flash_write_enabled"])
        self.assertFalse(status["nvm_write_enabled"])
        self.assertFalse(status["firmware_write_enabled"])
        self.assertFalse(status["arbitrary_memory_write_enabled"])
        self.assertEqual(status["modules"], {"total": 9, "active": 6})
        self.assertEqual(self.bridge.registers()["CurrentEL"], "0x0000000000000000")
        self.assertEqual(self.bridge.registers()["CNTFRQ_EL0"], "0x0000000000000009")
        menu = self.bridge.menu()
        self.assertEqual(menu["rows"], 51)
        self.assertEqual(menu["page_identity"], "0x0002000070000000")

    def test_memory_chunks_and_denial(self):
        data = self.bridge.read_memory(0xA00010000, 600)
        self.assertEqual(data[:5], b"\x00\x01\x02\x03\x04")
        self.assertEqual(data[-1], bytes([(0xA00010000 + 599) & 0xFF])[0])
        with self.assertRaises(cli.DebugBridgeError) as caught:
            self.bridge.read_memory(0x40160000, 16)
        self.assertEqual(caught.exception.status, 5)

    def test_module_and_log_pagination(self):
        modules = self.bridge.modules(8)
        self.assertEqual(modules["total"], 9)
        self.assertEqual([entry["index"] for entry in modules["modules"]], list(range(9)))
        self.assertEqual(modules["modules"][8]["sha256"], "08" * 32)
        logs = self.bridge.logs(after=0, all_records=True)
        self.assertEqual([entry["sequence"] for entry in logs["records"]], list(range(3, 19)))
        self.assertEqual(logs["dropped"], 2)
        page = self.bridge.logs(after=3, count=4)
        self.assertEqual([entry["sequence"] for entry in page["records"]], [4, 5, 6, 7])
        self.assertEqual(page["last_sequence"], 7)

    def test_trigger_wait_and_timeout(self):
        result = self.bridge.trigger("selftest", wait=True, timeout=1)
        self.assertTrue(result["completed"])
        self.assertEqual(result["sequence"], 1)
        self.assertEqual(result["result"], 0)
        self.server.auto_ack = False
        with self.assertRaises(TimeoutError):
            self.bridge.trigger("ui-refresh", wait=True, timeout=0.05)

    def test_write_command_is_denied_without_effect(self):
        with self.assertRaises(cli.DebugBridgeError) as caught:
            self.bridge._request(cli.WRITE_MEMORY, address=0xA00010000, arg1=4)
        self.assertEqual(caught.exception.status, 5)
        self.assertEqual(self.server.denied_write_attempts, 1)

    def test_remote_key_toggle_and_tests(self):
        key = self.bridge.key("ok")
        self.assertTrue(key["injected"])
        self.assertEqual(key["mask"], "0x00010000")
        self.assertEqual(self.bridge.key("back")["mask"], "0x40000000")
        with self.assertRaises(ValueError):
            self.bridge.key("flash")
        toggled = self.bridge.toggle("mod1", "off")
        self.assertEqual(toggled["index"], 1)
        self.assertFalse(toggled["enabled"])
        tested = self.bridge.run_test("mod2")
        self.assertEqual(tested["kind"], "module_health_smoke")
        self.assertFalse(tested["all_passed"])
        self.assertEqual(tested["checks"][0]["result"], 8)
        everything = self.bridge.run_test("all")
        self.assertEqual((everything["total"], everything["passed"], everything["failed"]),
                         (9, 8, 1))

    def test_config_and_probe_scratch_roundtrip(self):
        self.assertEqual(self.bridge.config_set(3, 0x12345678)["value"], 0x12345678)
        self.assertEqual(self.bridge.config_get(3)["value"], 0x12345678)
        payload = bytes(range(80))
        written = self.bridge.probe_write(12, payload)
        self.assertEqual(written["bytes"], len(payload))
        self.assertEqual(self.bridge.probe_read(12, len(payload)), payload)
        with self.assertRaises(ValueError):
            self.bridge.probe_write(240, b"x" * 32)

    def test_reply_requires_read_only_flag(self):
        self.server.bad_flags = True
        with self.assertRaises(ValueError):
            self.bridge.status()
        self.server.bad_flags = False

    def test_cli_main_emits_structured_status(self):
        output = io.StringIO()
        with mock.patch.object(cli, "_open_transport", return_value=contextlib.nullcontext(self.transport)):
            with contextlib.redirect_stdout(output):
                self.assertEqual(cli.main(["status"]), 0)
        document = json.loads(output.getvalue())
        self.assertEqual(document["command"], "status")
        self.assertFalse(document["read_only"])
        self.assertTrue(document["result"]["write_enabled"])
        self.assertFalse(document["flash_write"])

    def test_cli_key_toggle_run_test_commands(self):
        def run(argv):
            output = io.StringIO()
            with mock.patch.object(cli, "_open_transport", return_value=contextlib.nullcontext(self.transport)):
                with contextlib.redirect_stdout(output):
                    self.assertEqual(cli.main(argv), 0)
            return json.loads(output.getvalue())
        self.assertEqual(run(["key", "--code", "menu"])["result"]["mask"], "0x80000000")
        self.assertTrue(run(["toggle", "--module", "mod1", "--state", "on"])["result"]["enabled"])
        report = run(["run-test", "--target", "mod0"])
        self.assertTrue(report["result"]["all_passed"])
        self.assertFalse(run(["config-set", "--key", "1", "--value", "7"])["read_only"])
        probe = run(["probe-write", "--offset", "4", "--hex", "aabbccdd"])
        self.assertEqual(probe["result"]["bytes"], 4)
        self.assertEqual(run(["probe-read", "--offset", "4", "--length", "4"])["result"]["hex"],
                         "aabbccdd")

    def test_import_does_not_open_transport(self):
        self.assertFalse(hasattr(cli, "transport"))


class DebugPreimageTests(unittest.TestCase):
    def test_invalid_window_fails_closed(self):
        with self.assertRaises(ValueError):
            ptp_profile.verify(bytearray(0x700000), complete=False)

    def test_out_of_stage6_window_is_deferred_and_host_verified(self):
        self.assertEqual(item51_preimages.window_flags(0x50000000, 16), 0x3)
        self.assertEqual(len(debug_preimages.RUNTIME_CHECKS), 20)

    @unittest.skipUnless(os.environ.get("Z63_STOCK_EG_201"),
                         "set Z63_STOCK_EG_201 to a local C2.01 EG")
    def test_stock_eg_and_mutated_callback(self):
        original = Path(os.environ["Z63_STOCK_EG_201"]).read_bytes()
        report = ptp_profile.verify(original)
        self.assertTrue(report["fail_closed"])
        self.assertEqual(len(report["hooks"]), 3)
        debug_report = debug_preimages.verify(original)
        self.assertTrue(debug_report["fail_closed"])
        self.assertEqual(len(debug_report["windows"]), 5)
        prefix = bytearray(original[:0x700000])
        ptp_profile.verify(prefix, complete=False)
        prefix[0x40831300 - ptp_profile.APPLICATION_BASE] ^= 1
        with self.assertRaises(ValueError):
            ptp_profile.verify(prefix, complete=False)
        mutated = bytearray(original)
        mutated[0x403EDEBC - ptp_profile.APPLICATION_BASE] ^= 1
        with self.assertRaises(ValueError):
            debug_preimages.verify(mutated)


class DebugModuleBuildTests(unittest.TestCase):
    def test_module_state_machine_fixture(self):
        build = ROOT / "build"
        build.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="z63-debug-module-", dir=build) as temporary:
            binary = Path(temporary) / "fixture.exe"
            command = [
                _compiler(), "-std=c11", "-Wall", "-Wextra", "-Werror",
                "-Wconversion", "-Wshadow", "-I", str(ROOT / "include"),
                str(ROOT / "tests" / "z63_debug_module_fixture.c"),
                str(ROOT / "src" / "memory.c"), "-o", str(binary),
            ]
            built = subprocess.run(command, capture_output=True, text=True, timeout=60)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([str(binary)], capture_output=True, text=True, timeout=10)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            self.assertIn("Z63_DEBUG_MODULE_OK", ran.stdout)

    def test_debug_bridge_portable_wlm_builds_with_locked_capabilities(self):
        clang = shutil.which("clang")
        lld = shutil.which("ld.lld")
        if not clang or not lld:
            self.skipTest("LLVM AArch64 compiler/linker required")
        build = ROOT / "build"
        build.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="z63-debug-wlm-", dir=build) as temporary:
            output = Path(temporary) / "module"
            command = [
                sys.executable, "-B", str(ROOT / "fenestra.py"), "module",
                str(ROOT / "modules" / "debug_bridge" / "module.c"),
                "--id", "debug_bridge", "--portable", "--required", "0x310000",
                "--output-dir", str(output),
            ]
            built = subprocess.run(command, cwd=ROOT, capture_output=True, text=True, timeout=120)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            package = output / "debug_bridge.wlm"
            self.assertTrue(package.is_file())
            data = package.read_bytes()
            self.assertEqual(data[:8], b"FENESTRA")
            report = json.loads((output / "module.json").read_text(encoding="utf-8"))
            self.assertEqual(report["modules"][0]["required"], 0x310000)
            self.assertTrue(report["portable"])
            self.assertEqual(report["modules"][0]["sha256"],
                             hashlib.sha256(data).hexdigest())


class DebugV1CompatTests(unittest.TestCase):
    def setUp(self):
        self.server = BridgeServer()
        orig_reply = self.server._reply

        def v1_reply(operation, request_id, status=0, data=b"", *, flags=1, sequence=0):
            return struct.pack(
                "<4sHHIIIIII", b"FDBR", 1, operation, request_id, status,
                len(data), 0 if self.server.bad_flags else flags, sequence, 0,
            ) + data

        def v1_debug_reply(request):
            magic, version, operation, request_id, arg0, address, arg1, reserved = \
                struct.unpack_from("<4sHHIIQII", request)
            if (magic, version, reserved) != (b"FDBG", 1, 0) or not request_id:
                return v1_reply(operation, request_id, 4)
            if operation == cli.STATUS:
                data = struct.pack(
                    "<14I", 1, 1, 0, 1, 1, len(self.server.modules), 6,
                    min(16, len(self.server.log_records)), self.server.log_dropped,
                    self.server.issue_count, self.server.completed_sequence,
                    self.server.completed_result, 1, 1)
                return v1_reply(operation, request_id, 0, data)
            if operation == cli.MODULES:
                subset = self.server.modules[arg0:arg0 + arg1]
                data = bytearray(struct.pack("<II", len(self.server.modules), len(subset)))
                for entry in subset:
                    data.extend(entry["name"].ljust(16, b"\0"))
                    data.extend(entry["digest"])
                    data.extend(struct.pack("<4I", entry["phase"], entry["entered"],
                                            entry["ui_puts"], entry["bytes"]))
                return v1_reply(operation, request_id, 0, bytes(data))
            if operation == cli.LOGS:
                subset = [r for r in self.server.log_records if r["sequence"] > address][:arg1]
                last = subset[-1]["sequence"] if subset else address
                data = bytearray(struct.pack("<QII", last, self.server.log_dropped, len(subset)))
                for r in subset:
                    data.extend(struct.pack("<4I", r["sequence"], r["time"], r["level"], len(r["text"])))
                    data.extend(r["text"].ljust(48, b"\0"))
                return v1_reply(operation, request_id, 0, bytes(data))
            return v1_reply(operation, request_id, 3)

        self.server._reply = orig_reply
        self.server.debug_reply = v1_debug_reply
        self.bridge = cli.DebugBridgeClient(Client(self.server))
        self.bridge.hello()

    def test_auto_negotiates_v1_and_reads_status_modules_logs(self):
        self.assertEqual(self.bridge.protocol_version, 2)
        status = self.bridge.status()
        self.assertEqual(self.bridge.protocol_version, 1)
        self.assertEqual(status["protocol"], 1)
        self.assertTrue(status["read_only"])
        self.assertFalse(status["write_enabled"])
        self.assertEqual(status["scope"], "read_only_v1")
        modules = self.bridge.modules(8)
        self.assertEqual(modules["total"], len(self.server.modules))
        logs = self.bridge.logs(after=0, all_records=True)
        self.assertEqual(len(logs["records"]), len(self.server.log_records))

    def test_v1_rejects_v2_control_operations_locally(self):
        self.bridge.status()
        with self.assertRaises(cli.DebugBridgeError) as caught:
            self.bridge.key("menu")
        self.assertEqual(caught.exception.status, 3)
        with self.assertRaises(cli.DebugBridgeError):
            self.bridge.config_set(0, 1)
        with self.assertRaises(cli.DebugBridgeError):
            self.bridge.probe_write(0, b"x")


class DebugExtendedOpsTests(unittest.TestCase):
    def setUp(self):
        import zlib
        self.zlib = zlib
        self.server = BridgeServer()
        self.gate_master = 1
        self.gate_armed = {}
        self.gate_persisted = 0
        self.diag_data = b""
        self.flag_exists = True
        self.flag_backed_up = False
        self.files = {"GATE.CFG": b"orig"}
        self.tmp = None
        self.tmp_name = None
        self.tmp_meta = None
        self.tmp_aborted = 0
        self.next_sid = 0
        self.ui_page = 690
        base_handler = self.server.debug_reply

        def ext_reply(request):
            magic, version, op, req_id, arg0, address, arg1, reserved = \
                struct.unpack_from("<4sHHIIQII", request)
            payload = request[32:]
            if op == cli.GATE_GET:
                armed = 1 if arg0 == cli.GATE_MASTER else self.gate_armed.get(arg0, 0)
                return self.server._reply(op, req_id, 0, struct.pack(
                    "<6I", arg0, self.gate_master, armed, armed, self.gate_persisted, 0))
            if op == cli.GATE_SET:
                en = 1 if (arg1 & 1) else 0
                if arg0 == cli.GATE_MASTER:
                    self.gate_master = en
                else:
                    self.gate_armed[arg0] = en
                if arg1 & 2:
                    self.gate_persisted = 1
                armed = en if arg0 != cli.GATE_MASTER else 1
                return self.server._reply(op, req_id, 0, struct.pack(
                    "<6I", arg0, self.gate_master, armed, armed, self.gate_persisted, 0))
            if op == cli.DIAG_DUMP:
                self.diag_data = b"FENESTRA_DIAG v1\n" * 40
                crc = self.zlib.crc32(self.diag_data) & 0xFFFFFFFF
                return self.server._reply(op, req_id, 0, struct.pack(
                    "<4I", len(self.diag_data), crc, 1, 0))
            if op == cli.DIAG_READ:
                chunk = self.diag_data[arg0:arg0 + arg1]
                crc = self.zlib.crc32(self.diag_data) & 0xFFFFFFFF
                return self.server._reply(op, req_id, 0, struct.pack(
                    "<4I", arg0, len(chunk), len(self.diag_data), crc) + chunk)
            if op == cli.FLAG_CLEAR:
                existed = 1 if self.flag_exists else 0
                backed = 1 if (self.flag_exists and (arg0 & 1)) else 0
                if backed:
                    self.flag_backed_up = True
                cleared = 1 if self.flag_exists else 0
                self.flag_exists = False
                return self.server._reply(op, req_id, 0, struct.pack(
                    "<4I", existed, backed, cleared, 0))
            if op == cli.FS_STAT:
                name = payload.decode("ascii")
                try:
                    cli.validate_card_name(name)
                except ValueError:
                    return self.server._reply(op, req_id, 5)
                blob = self.files.get(name)
                if blob is None:
                    return self.server._reply(op, req_id, 0, struct.pack(
                        "<QIIII32s", 0, 0, 0, 0, 0, b"\0" * 32))
                return self.server._reply(op, req_id, 0, struct.pack(
                    "<QIIII32s", len(blob), 1, 0,
                    self.zlib.crc32(blob) & 0xFFFFFFFF, 0,
                    hashlib.sha256(blob).digest()))
            if op == cli.FS_READ_CHUNK:
                name = payload.decode("ascii")
                blob = self.files.get(name)
                if blob is None:
                    return self.server._reply(op, req_id, 8)
                chunk = blob[address:address + arg0]
                return self.server._reply(op, req_id, 0, struct.pack(
                    "<4I", address, len(chunk), len(blob),
                    self.zlib.crc32(chunk) & 0xFFFFFFFF) + chunk)
            if op == cli.FS_WRITE_BEGIN:
                total, crc, mode, nlen, res, sha, raw_name = struct.unpack(
                    "<QIIII32s48s", payload)
                name = raw_name[:nlen].decode("ascii")
                self.next_sid += 1
                self.tmp = bytearray()
                self.tmp_name = name
                self.tmp_meta = (self.next_sid, total, crc, mode, sha)
                return self.server._reply(op, req_id, 0, struct.pack(
                    "<4I", self.next_sid, cli.FS_CHUNK, 1, 0))
            if op == cli.FS_WRITE_CHUNK:
                if self.tmp is None or arg0 != self.tmp_meta[0]:
                    return self.server._reply(op, req_id, 7)
                self.tmp.extend(payload)
                crc = self.zlib.crc32(self.tmp) & 0xFFFFFFFF
                return self.server._reply(op, req_id, 0, struct.pack(
                    "<4I", arg0, len(self.tmp), 0, crc))
            if op == cli.FS_WRITE_COMMIT:
                if self.tmp is None or arg0 != self.tmp_meta[0]:
                    return self.server._reply(op, req_id, 7)
                _, total, ecrc, mode, esha = self.tmp_meta
                acrc = self.zlib.crc32(self.tmp) & 0xFFFFFFFF
                asha = hashlib.sha256(self.tmp).digest()
                if len(self.tmp) != total or ((mode & 1) and acrc != ecrc) or \
                        ((mode & 2) and asha != esha):
                    self.tmp = None
                    self.tmp_aborted += 1
                    return self.server._reply(op, req_id, 4)
                self.files[self.tmp_name] = bytes(self.tmp)
                self.tmp = None
                return self.server._reply(op, req_id, 0, struct.pack(
                    "<QIIII32s", total, 1, 0, acrc, 0, asha))
            if op == cli.FS_WRITE_ABORT:
                self.tmp = None
                self.tmp_aborted += 1
                return self.server._reply(op, req_id, 0, struct.pack("<4I", arg0, 0, 0, 1))
            if op == cli.UI_TAP:
                return self.server._reply(op, req_id, 3)
            if op == cli.UI_GOTO:
                if arg0 not in (690, 0x7000, 0x7004, 0x7005, 0x7006):
                    return self.server._reply(op, req_id, 5)
                self.ui_page = arg0
                return self.server._reply(op, req_id, 0, struct.pack("<4I", arg0, 1, 1, 0))
            if op == cli.UI_STATE:
                return self.server._reply(op, req_id, 0, struct.pack(
                    "<8I", self.ui_page, 0, 51, self.gate_master, 0, 0b1101, 1, 0))
            return base_handler(request)

        self.server.debug_reply = ext_reply
        self.bridge = cli.DebugBridgeClient(Client(self.server))
        self.bridge.hello()

    def test_validate_card_name_allowlist_and_rejections(self):
        for good in ("GATE.CFG", "DIAG.TXT", "run.LOG", "data.BIN",
                     "mod.wlm", "font.HIF", "cfg.json", "S_236BBD.0"):
            cli.validate_card_name(good)
        for bad in ("../GATE.CFG", "A:\\GATE.CFG", "sub/a.CFG", "B_236BBD.FLG",
                    "tmp.TMP", "bak.BAK", "evil.exe", ".CFG", "noext", "a b.CFG"):
            with self.assertRaises(ValueError, msg=bad):
                cli.validate_card_name(bad)

    def test_gate_diag_flag_and_ui_ops(self):
        st = self.bridge.gate_set(2, True, persist=True)
        self.assertTrue(st["armed"] and st["persisted"])
        self.assertTrue(self.bridge.gate_get(2)["armed"])
        diag = self.bridge.diag_read(dump=True)
        self.assertEqual(diag["bytes"], len(self.diag_data))
        cleared = self.bridge.flag_clear(backup=True)
        self.assertEqual(cleared, {"existed": True, "backed_up": True, "cleared": True})
        self.assertTrue(self.flag_backed_up)
        with self.assertRaises(cli.DebugBridgeError) as caught:
            self.bridge.ui_tap(5000, 5000)
        self.assertEqual(caught.exception.status, 3)
        self.assertTrue(self.bridge.ui_goto("fenestra")["accepted"])
        ui = self.bridge.ui_state()
        self.assertEqual(ui["page_id"], 0x7000)
        self.assertFalse(ui["ui_tap_confirmed"])
        self.assertTrue(ui["ui_goto_confirmed"])
        self.assertTrue(ui["ui_key_confirmed"])

    def test_card_chunked_write_read_and_integrity_rollback(self):
        blob = bytes(range(256)) * 6  # 1536 bytes => 3 chunks
        res = self.bridge.card_write("TEST.BIN", blob)
        self.assertEqual(res["size"], len(blob))
        self.assertEqual(res["sha256"], hashlib.sha256(blob).hexdigest())
        st = self.bridge.card_stat("TEST.BIN")
        self.assertTrue(st["exists"])
        self.assertEqual(st["size"], len(blob))
        readback, total = self.bridge.card_read("TEST.BIN")
        self.assertEqual(total, len(blob))
        self.assertEqual(readback, blob)
        # Verify abort cleans TMP when chunk fails
        self.tmp_aborted = 0
        orig_exchange = self.bridge._exchange
        def bad_commit(ver, op, rid, arg0, addr, arg1, data):
            if op == cli.FS_WRITE_COMMIT:
                return orig_exchange(ver, op, rid, arg0, addr, arg1, data)
            if op == cli.FS_WRITE_CHUNK and addr > 0:
                return (self.server._reply(op, rid, 4), b"FDBR", ver, op, rid, 4, 0, 1, 0, 0)
            return orig_exchange(ver, op, rid, arg0, addr, arg1, data)
        self.bridge._exchange = bad_commit
        with self.assertRaises(cli.DebugBridgeError):
            self.bridge.card_write("FAIL.BIN", blob)
        self.assertIsNone(self.tmp)
        self.assertEqual(self.tmp_aborted, 1)


if __name__ == "__main__":
    unittest.main()
