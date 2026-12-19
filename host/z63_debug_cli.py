"""Controlled Nikon Z6III C2.01 debug bridge CLI over native USB/PTP.

Importing this module does not open a camera. The bridge can read diagnostics
and issue gated key, runtime-toggle, health-smoke, volatile-config and debug
scratch commands. Flash/NOR/NAND, NVM, firmware loading and arbitrary memory
writes are not exposed by the protocol or CLI.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import time
import zlib

from ptp_client import Client

BRIDGE_OPERATION = 10
PROTOCOL_VERSION = 2
PROTOCOL_VERSION_V1 = 1
HEADER = 32
MAX_DATA = 768
MAX_PAYLOAD = 64
MAX_CLI_READ = 16 * 1024 * 1024
CONFIG_SLOTS = 8
PROBE_BYTES = 256
TEST_PAGE = 24
TEST_ALL = 0xFFFFFFFF

STATUS = 1
REGISTERS = 2
READ_MEMORY = 3
MODULES = 4
LOGS = 5
MENU = 6
TRIGGER = 7
WRITE_MEMORY = 9
REMOTE_KEY = 10
REMOTE_TOGGLE = 11
REMOTE_TEST = 12
CONFIG_GET = 13
CONFIG_SET = 14
PROBE_WRITE = 15
PROBE_READ = 16
GATE_GET = 17
GATE_SET = 18
DIAG_DUMP = 19
DIAG_READ = 20
FLAG_CLEAR = 21
FS_STAT = 22
FS_READ_CHUNK = 23
FS_WRITE_BEGIN = 24
FS_WRITE_CHUNK = 25
FS_WRITE_COMMIT = 26
FS_WRITE_ABORT = 27
UI_TAP = 28
UI_GOTO = 29
UI_STATE = 30
V1_OPERATIONS = frozenset((STATUS, REGISTERS, READ_MEMORY, MODULES, LOGS, MENU, TRIGGER))

GATE_MASTER = 0xFFFFFFFF
GATE_FLAG_ENABLE = 1
GATE_FLAG_PERSIST = 2
FLAG_CLEAR_BACKUP = 1
FS_CHUNK = 512
FS_MAX_NAME = 48
FS_MAX_FILE_BYTES = 16 * 1024 * 1024
MAX_REQ_PAYLOAD = FS_CHUNK
FS_CHECK_CRC32 = 1
FS_CHECK_SHA256 = 2
CARD_ALLOWED_EXTS = (".cfg", ".txt", ".log", ".bin", ".wlm", ".hif", ".json", ".0")
UI_NORM_MAX = 10000
UI_ACTIONS = {"tap": 0, "press": 1, "release": 2}
UI_PAGE_ALIASES = {
    "setup": 690,
    "fenestra": 0x7000,
    "h265": 0x7004,
    "nraw": 0x7005,
    "desqueeze": 0x7006,
}


def validate_card_name(name):
    if not isinstance(name, str) or not name:
        raise ValueError("card filename must be a non-empty string")
    raw = name.encode("ascii")
    if len(raw) >= FS_MAX_NAME:
        raise ValueError(f"card filename must be < {FS_MAX_NAME} bytes")
    if name.startswith(".") or name.endswith(".") or ".." in name:
        raise ValueError(f"invalid card filename: {name!r}")
    for ch in name:
        code = ord(ch)
        if code <= 0x20 or code >= 0x7F or ch in '/\\:*?"<>|':
            raise ValueError(f"forbidden character in card filename: {name!r}")
    dot = name.rfind(".")
    if dot <= 0 or dot == len(name) - 1:
        raise ValueError(f"card filename missing extension: {name!r}")
    ext = name[dot:].lower()
    if ext not in CARD_ALLOWED_EXTS:
        raise ValueError(f"extension {ext!r} not in A:\\FENESTRA\\ allowlist")
    return raw


def parse_ui_page(text):
    key = str(text).strip().lower()
    if key in UI_PAGE_ALIASES:
        return UI_PAGE_ALIASES[key]
    return int(key, 0)

STATUS_NAMES = {
    0: "ok",
    1: "argument",
    2: "busy",
    3: "unsupported",
    4: "integrity",
    5: "denied",
    6: "bounds",
    7: "stale",
    8: "not_ready",
}
REGISTER_NAMES = (
    "CurrentEL", "DAIF", "TTBR0_EL1", "TTBR1_EL1", "TCR_EL1",
    "MAIR_EL1", "VBAR_EL1", "TPIDRRO_EL0", "CNTPCT_EL0", "CNTFRQ_EL0",
)
TRIGGER_ACTIONS = {"selftest": 1, "ui-refresh": 2, "ui_refresh": 2}
PHASE_NAMES = ("loading", "active", "finished", "stopped", "fault")
KEY_CODES = {
    "up": 1, "down": 2, "left": 3, "right": 4,
    "ok": 5, "menu": 6, "back": 7,
}
KEY_MASKS = {
    "up": 1 << 5,
    "down": 1 << 4,
    "left": 1 << 6,
    "right": 1 << 7,
    "ok": 1 << 16,
    "menu": 1 << 31,
    "back": 1 << 30,
}


class DebugBridgeError(RuntimeError):
    def __init__(self, status, operation=None):
        name = STATUS_NAMES.get(status, f"unknown_{status}")
        self.status = status
        self.operation = operation
        suffix = f" for operation {operation}" if operation is not None else ""
        super().__init__(f"debug bridge response {name}{suffix}")


class DebugBridgeClient:
    def __init__(self, client, *, protocol=None):
        if not isinstance(client, Client):
            raise TypeError("Fenestra Client required")
        if protocol not in (None, PROTOCOL_VERSION_V1, PROTOCOL_VERSION):
            raise ValueError("debug bridge protocol must be 1, 2 or None")
        self.client = client
        self.next_request = 0
        self.protocol_version = PROTOCOL_VERSION if protocol is None else protocol

    def hello(self):
        report = self.client.hello()
        if not self.client.capabilities & (1 << (BRIDGE_OPERATION - 1)):
            raise RuntimeError("endpoint does not advertise the C2.01 debug bridge")
        return report

    def _exchange(self, version, operation, request_id, arg0, address, arg1, data):
        raw = struct.pack(
            "<4sHHIIQII", b"FDBG", version, operation, request_id,
            arg0, address, arg1, 0,
        ) + data
        reply = self.client.query(BRIDGE_OPERATION, raw)
        if len(reply) < HEADER:
            raise ValueError("short debug bridge reply")
        magic, echoed_ver, echoed, echoed_id, status, length, flags, sequence, reserved = \
            struct.unpack_from("<4sHHIIIIII", reply)
        return reply, magic, echoed_ver, echoed, echoed_id, status, length, flags, sequence, reserved

    def _request(self, operation, *, arg0=0, address=0, arg1=0, data=b""):
        if not 0 <= address < 1 << 64 or not 0 <= arg0 < 1 << 32 or not 0 <= arg1 < 1 << 32:
            raise ValueError("debug bridge request fields must be uint64/uint32")
        if not isinstance(data, (bytes, bytearray)):
            raise TypeError("debug bridge payload must be bytes")
        data = bytes(data)
        if len(data) > MAX_REQ_PAYLOAD:
            raise ValueError(f"debug bridge payload exceeds {MAX_REQ_PAYLOAD} bytes")
        if operation == PROBE_WRITE:
            if not data or arg1 != len(data) or len(data) > MAX_PAYLOAD:
                raise ValueError("probe write requires a 1..64 byte payload matching arg1")
        elif operation in (FS_STAT, FS_READ_CHUNK):
            if not data or arg1 != len(data) or len(data) >= FS_MAX_NAME:
                raise ValueError("fs name payload length mismatch")
        elif operation == FS_WRITE_BEGIN:
            if len(data) != 104 or arg1 != 104:
                raise ValueError("fs write begin requires 104-byte descriptor")
        elif operation == FS_WRITE_CHUNK:
            if not data or arg1 != len(data) or len(data) > FS_CHUNK:
                raise ValueError("fs write chunk requires 1..512 byte payload matching arg1")
        elif data:
            raise ValueError("unexpected payload for debug bridge operation")
        if self.protocol_version == PROTOCOL_VERSION_V1 and operation not in V1_OPERATIONS:
            raise DebugBridgeError(3, operation)
        self.next_request = (self.next_request % 0xFFFFFFFF) + 1
        request_id = self.next_request
        req_version = self.protocol_version
        reply, magic, echoed_ver, echoed, echoed_id, status, length, flags, sequence, reserved = \
            self._exchange(req_version, operation, request_id, arg0, address, arg1, data)
        if (req_version == PROTOCOL_VERSION and not data and operation in V1_OPERATIONS and
                (magic, echoed_ver, echoed, echoed_id, status, length, reserved) ==
                (b"FDBR", PROTOCOL_VERSION_V1, operation, request_id, 4, 0, 0) and
                flags & 1 and len(reply) == HEADER):
            self.protocol_version = PROTOCOL_VERSION_V1
            req_version = PROTOCOL_VERSION_V1
            self.next_request = (self.next_request % 0xFFFFFFFF) + 1
            request_id = self.next_request
            reply, magic, echoed_ver, echoed, echoed_id, status, length, flags, sequence, reserved = \
                self._exchange(req_version, operation, request_id, arg0, address, arg1, data)
        if (magic, echoed_ver, echoed, echoed_id) != (b"FDBR", req_version, operation, request_id):
            raise ValueError("debug bridge reply identity differs")
        if reserved or not flags & 1 or length > MAX_DATA or len(reply) != HEADER + length:
            raise ValueError("debug bridge reply bounds/flag differs")
        if status:
            raise DebugBridgeError(status, operation)
        return reply[HEADER:], sequence

    def status(self):
        data, _ = self._request(STATUS)
        if len(data) != 56:
            raise ValueError("debug bridge status length differs")
        values = struct.unpack("<14I", data)
        if self.protocol_version == PROTOCOL_VERSION_V1:
            if values[0] != PROTOCOL_VERSION_V1 or values[1] != 1 or values[2] != 0:
                raise ValueError("debug bridge endpoint is not read-only protocol v1")
            return {
                "protocol": values[0],
                "read_only": True,
                "write_enabled": False,
                "scope": "read_only_v1",
                "flash_write_enabled": False,
                "nvm_write_enabled": False,
                "firmware_write_enabled": False,
                "arbitrary_memory_write_enabled": False,
                "capabilities": [
                    "registers", "read-memory", "modules", "logs", "menu", "trigger",
                ],
                "enabled": bool(values[3]),
                "attached": bool(values[4]),
                "modules": {"total": values[5], "active": values[6]},
                "logs": {"cached": values[7], "dropped": values[8]},
                "trigger": {
                    "issue_count": values[9],
                    "completed_sequence": values[10],
                    "completed_result": values[11],
                },
                "menu_snapshot_ready": bool(values[12]),
                "preimage_ok": bool(values[13]),
            }
        if values[0] != PROTOCOL_VERSION or values[1] != 0:
            raise ValueError("debug bridge endpoint is not controlled protocol v2")
        return {
            "protocol": values[0],
            "read_only": False,
            "write_enabled": bool(values[2]),
            "scope": "controlled_ram_debug_only",
            "flash_write_enabled": False,
            "nvm_write_enabled": False,
            "firmware_write_enabled": False,
            "arbitrary_memory_write_enabled": False,
            "capabilities": [
                "registers", "read-memory", "modules", "logs", "menu", "trigger",
                "remote-key", "remote-toggle", "remote-test", "debug-config", "debug-probe",
            ],
            "enabled": bool(values[3]),
            "attached": bool(values[4]),
            "modules": {"total": values[5], "active": values[6]},
            "logs": {"cached": values[7], "dropped": values[8]},
            "trigger": {
                "issue_count": values[9],
                "completed_sequence": values[10],
                "completed_result": values[11],
            },
            "menu_snapshot_ready": bool(values[12]),
            "preimage_ok": bool(values[13]),
        }

    def registers(self):
        data, _ = self._request(REGISTERS)
        if len(data) != 80:
            raise ValueError("debug bridge register payload length differs")
        values = struct.unpack("<10Q", data)
        return {name: f"0x{value:016x}" for name, value in zip(REGISTER_NAMES, values)}

    def read_memory(self, address, length):
        if type(address) is not int or type(length) is not int:
            raise ValueError("integer address and length required")
        if not 0 <= address < 1 << 64 or length < 1 or length > MAX_CLI_READ or address + length > 1 << 64:
            raise ValueError(f"read requires a bounded range of 1..{MAX_CLI_READ} bytes")
        output = bytearray()
        for offset in range(0, length, 512):
            count = min(512, length - offset)
            data, _ = self._request(
                READ_MEMORY, address=address + offset, arg1=count)
            if len(data) != count:
                raise ValueError("debug bridge short memory read")
            output.extend(data)
        return bytes(output)

    def modules(self, page_size=8):
        if not 1 <= page_size <= 8:
            raise ValueError("module page size must be 1..8")
        cursor = 0
        entries = []
        total = None
        while True:
            data, _ = self._request(MODULES, arg0=cursor, arg1=page_size)
            if len(data) < 8:
                raise ValueError("short module page")
            page_total, count = struct.unpack_from("<II", data, 0)
            if total is None:
                total = page_total
            if total != page_total or count > page_size or len(data) != 8 + count * 64:
                raise ValueError("module page geometry differs")
            for index in range(count):
                record = data[8 + index * 64:8 + (index + 1) * 64]
                name = record[:16].split(b"\0", 1)[0].decode("ascii", "replace")
                digest = record[16:48].hex()
                phase, entered, ui_puts, size = struct.unpack_from("<4I", record, 48)
                entries.append({
                    "index": cursor + index,
                    "file": name,
                    "sha256": digest,
                    "phase": phase,
                    "phase_name": PHASE_NAMES[phase] if phase < len(PHASE_NAMES) else "unknown",
                    "entered": bool(entered),
                    "ui_puts": ui_puts,
                    "bytes": size,
                })
            cursor += count
            if not count or cursor >= total:
                break
        return {"total": total or 0, "modules": entries}

    def logs(self, after=0, count=8, all_records=False):
        if type(after) is not int or not 0 <= after < 1 << 64:
            raise ValueError("log cursor must be uint64")
        if type(count) is not int or not 1 <= count <= 8:
            raise ValueError("log page count must be 1..8")
        remaining = 0 if all_records else count
        records = []
        last = after
        dropped = 0
        while True:
            limit = 8 if all_records else min(8, remaining - len(records))
            if limit <= 0:
                break
            data, _ = self._request(LOGS, address=last, arg1=limit)
            if len(data) < 16:
                raise ValueError("short log page")
            page_last, dropped, page_count = struct.unpack_from("<QII", data, 0)
            if page_count > limit or len(data) != 16 + page_count * 64:
                raise ValueError("log page geometry differs")
            if page_count and page_last <= last:
                raise ValueError("log cursor did not advance")
            for index in range(page_count):
                record = data[16 + index * 64:16 + (index + 1) * 64]
                sequence, time_ms, level, text_bytes = struct.unpack_from("<4I", record, 0)
                if text_bytes >= 48 or sequence <= last:
                    raise ValueError("log record bounds/order differs")
                records.append({
                    "sequence": sequence,
                    "time_ms": time_ms,
                    "level": level,
                    "text": record[16:16 + text_bytes].decode("utf-8", "replace"),
                })
            if page_count:
                last = page_last
            else:
                break
        return {"after": after, "last_sequence": last, "dropped": dropped, "records": records}

    def menu(self):
        data, _ = self._request(MENU)
        if len(data) != 32:
            raise ValueError("debug bridge menu payload length differs")
        installed, rows, catalog, reserved, page, descriptor = struct.unpack("<IIIIQQ", data)
        if reserved:
            raise ValueError("debug bridge menu reserved field differs")
        return {
            "installed": bool(installed),
            "rows": rows,
            "catalog_state": catalog,
            "page_identity": f"0x{page:016x}",
            "descriptor": f"0x{descriptor:016x}",
        }

    def trigger(self, action, wait=True, timeout=5.0):
        if action not in TRIGGER_ACTIONS:
            raise ValueError("action must be selftest or ui-refresh")
        code = TRIGGER_ACTIONS[action]
        data, _ = self._request(TRIGGER, arg0=code)
        if len(data) != 8:
            raise ValueError("debug bridge trigger payload length differs")
        sequence, echoed = struct.unpack("<II", data)
        if not sequence or echoed != code:
            raise ValueError("debug bridge trigger identity differs")
        result = {"sequence": sequence, "action": action, "completed": False, "result": None}
        if not wait:
            return result
        deadline = time.monotonic() + timeout
        while True:
            state = self.status()
            trigger_state = state["trigger"]
            if trigger_state["completed_sequence"] >= sequence:
                result["completed"] = True
                result["result"] = trigger_state["completed_result"]
                return result
            if time.monotonic() >= deadline:
                raise TimeoutError(f"trigger {sequence} not acknowledged; issue state remains queryable")
            time.sleep(0.02)

    def resolve_module(self, target):
        text = str(target).strip()
        if not text:
            raise ValueError("module target is required")
        listing = self.modules()
        matches = [
            entry for entry in listing["modules"]
            if entry["file"].lower() in (text.lower(), f"{text.lower()}.wlm")
        ]
        if not matches:
            raise ValueError(f"module {text!r} is not loaded")
        if len(matches) != 1:
            raise ValueError(f"module {text!r} is ambiguous")
        return matches[0]

    def key(self, code):
        name = str(code).lower()
        if name not in KEY_CODES:
            raise ValueError("key code must be one of up/down/left/right/ok/menu/back")
        data, _ = self._request(REMOTE_KEY, arg0=KEY_CODES[name])
        if len(data) != 16:
            raise ValueError("remote key payload length differs")
        echoed, mask, injected, reserved = struct.unpack("<4I", data)
        if echoed != KEY_CODES[name] or mask != KEY_MASKS[name] or injected != 1 or reserved:
            raise ValueError("remote key acknowledgement differs")
        return {
            "code": name,
            "key_id": echoed,
            "mask": f"0x{mask:08x}",
            "injected": True,
        }

    def toggle(self, module, state):
        if state not in ("on", "off", True, False):
            raise ValueError("state must be on or off")
        enabled = 1 if state in ("on", True) else 0
        entry = self.resolve_module(module)
        data, _ = self._request(REMOTE_TOGGLE, arg0=entry["index"], arg1=enabled)
        if len(data) != 24:
            raise ValueError("remote toggle payload length differs")
        index, readback, applied, phase, entered, reserved = struct.unpack("<6I", data)
        if index != entry["index"] or readback != enabled or applied != 1 or reserved:
            raise ValueError("remote toggle readback differs")
        return {
            "module": entry["file"],
            "index": index,
            "enabled": bool(readback),
            "applied": True,
            "phase": phase,
            "phase_name": PHASE_NAMES[phase] if phase < len(PHASE_NAMES) else "unknown",
            "entered": bool(entered),
        }

    def run_test(self, target="all"):
        listing = self.modules()
        if str(target).lower() == "all":
            selected = TEST_ALL
            expected = [entry["index"] for entry in listing["modules"]]
        else:
            entry = self.resolve_module(target)
            selected = entry["index"]
            expected = [selected]
        data, _ = self._request(REMOTE_TEST, arg0=selected)
        if len(data) < 16:
            raise ValueError("short remote-test header")
        total, passed, failed, kind = struct.unpack_from("<4I", data, 0)
        if kind != 1 or total != len(expected) or total > TEST_PAGE or \
                len(data) != 16 + total * 24 or passed + failed != total:
            raise ValueError("remote-test geometry differs")
        by_index = {entry["index"]: entry["file"] for entry in listing["modules"]}
        checks = []
        for at in range(total):
            record = data[16 + at * 24:16 + (at + 1) * 24]
            index, result, phase, entered, runtime_enabled, reserved = struct.unpack("<6I", record)
            if index != expected[at] or reserved:
                raise ValueError("remote-test record identity differs")
            checks.append({
                "index": index,
                "module": by_index.get(index, "unknown"),
                "pass": result == 0,
                "result": result,
                "result_name": STATUS_NAMES.get(result, f"unknown_{result}"),
                "phase": phase,
                "phase_name": PHASE_NAMES[phase] if phase < len(PHASE_NAMES) else "unknown",
                "entered": bool(entered),
                "runtime_enabled": bool(runtime_enabled),
            })
        return {
            "target": "all" if selected == TEST_ALL else str(target),
            "kind": "module_health_smoke",
            "total": total,
            "passed": passed,
            "failed": failed,
            "all_passed": failed == 0,
            "checks": checks,
        }

    def _config(self, operation, key, value=0):
        if type(key) is not int or not 0 <= key < CONFIG_SLOTS:
            raise ValueError(f"config key must be 0..{CONFIG_SLOTS - 1}")
        if not 0 <= value < 1 << 32:
            raise ValueError("config value must be uint32")
        data, _ = self._request(operation, arg0=key, arg1=value)
        if len(data) != 16:
            raise ValueError("debug config payload length differs")
        echoed, readback, flags, reserved = struct.unpack("<4I", data)
        if echoed != key or flags != 3 or reserved:
            raise ValueError("debug config identity/readback differs")
        return {"key": echoed, "value": readback, "writable": True, "volatile": True}

    def config_get(self, key):
        return self._config(CONFIG_GET, key)

    def config_set(self, key, value):
        return self._config(CONFIG_SET, key, value)

    def probe_read(self, offset, length):
        if type(offset) is not int or type(length) is not int or \
                offset < 0 or length < 0 or offset + length > PROBE_BYTES:
            raise ValueError(f"probe range must be within 0..{PROBE_BYTES}")
        output = bytearray()
        for at in range(offset, offset + length, MAX_PAYLOAD):
            count = min(MAX_PAYLOAD, offset + length - at)
            data, _ = self._request(PROBE_READ, arg0=at, arg1=count)
            if len(data) != count:
                raise ValueError("debug probe short read")
            output.extend(data)
        return bytes(output)

    def gate_get(self, feature_id=GATE_MASTER):
        if type(feature_id) is not int or (feature_id != GATE_MASTER and not 0 <= feature_id < 24):
            raise ValueError("gate feature_id must be 0..23 or master (0xffffffff)")
        data, _ = self._request(GATE_GET, arg0=feature_id)
        if len(data) != 24:
            raise ValueError("debug gate reply length differs")
        fid, master_on, armed, visible, persisted, reserved = struct.unpack("<6I", data)
        if reserved:
            raise ValueError("debug gate reply reserved non-zero")
        return {
            "feature_id": fid,
            "master_on": bool(master_on),
            "armed": armed if fid == GATE_MASTER else bool(armed),
            "visible": visible if fid == GATE_MASTER else bool(visible),
            "persisted": persisted if fid == GATE_MASTER else bool(persisted),
        }

    def gate_set(self, feature_id, enabled, persist=False):
        if type(feature_id) is not int or (feature_id != GATE_MASTER and not 0 <= feature_id < 24):
            raise ValueError("gate feature_id must be 0..23 or master (0xffffffff)")
        flags = (GATE_FLAG_ENABLE if enabled else 0) | (GATE_FLAG_PERSIST if persist else 0)
        data, _ = self._request(GATE_SET, arg0=feature_id, arg1=flags)
        if len(data) != 24:
            raise ValueError("debug gate reply length differs")
        fid, master_on, armed, visible, persisted, reserved = struct.unpack("<6I", data)
        if reserved:
            raise ValueError("debug gate reply reserved non-zero")
        return {
            "feature_id": fid,
            "master_on": bool(master_on),
            "armed": armed if fid == GATE_MASTER else bool(armed),
            "visible": visible if fid == GATE_MASTER else bool(visible),
            "persisted": bool(persisted) if fid != GATE_MASTER else persisted,
        }

    def diag_dump(self):
        data, _ = self._request(DIAG_DUMP)
        if len(data) != 16:
            raise ValueError("debug diag dump reply length differs")
        total, crc, dumped, reserved = struct.unpack("<4I", data)
        if reserved:
            raise ValueError("debug diag dump reserved non-zero")
        return {"total_bytes": total, "crc32": f"0x{crc:08x}", "dumped": bool(dumped)}

    def diag_read(self, dump=False, max_bytes=65536):
        dump_info = self.diag_dump() if dump else None
        out = bytearray()
        offset = 0
        total = None
        crc = 0
        while offset < max_bytes:
            want = min(FS_CHUNK, max_bytes - offset)
            data, _ = self._request(DIAG_READ, arg0=offset, arg1=want)
            if len(data) < 16:
                raise ValueError("short diag read reply")
            r_off, r_len, r_total, r_crc = struct.unpack_from("<4I", data)
            chunk = data[16:]
            if r_off != offset or r_len != len(chunk):
                raise ValueError("diag read chunk bounds differ")
            total = r_total
            crc = r_crc
            out.extend(chunk)
            offset += r_len
            if r_len == 0 or offset >= r_total:
                break
        return {
            "dumped": dump_info,
            "total_bytes": total if total is not None else len(out),
            "bytes": len(out),
            "crc32": f"0x{crc:08x}",
            "sha256": hashlib.sha256(out).hexdigest(),
            "text": out.decode("utf-8", errors="replace"),
        }

    def flag_clear(self, backup=False):
        flags = FLAG_CLEAR_BACKUP if backup else 0
        data, _ = self._request(FLAG_CLEAR, arg0=flags)
        if len(data) != 16:
            raise ValueError("debug flag clear reply length differs")
        existed, backed_up, cleared, reserved = struct.unpack("<4I", data)
        if reserved:
            raise ValueError("debug flag clear reserved non-zero")
        return {"existed": bool(existed), "backed_up": bool(backed_up), "cleared": bool(cleared)}

    def card_stat(self, name):
        raw_name = validate_card_name(name)
        data, _ = self._request(FS_STAT, arg1=len(raw_name), data=raw_name)
        if len(data) != 56:
            raise ValueError("debug fs stat reply length differs")
        size, exists, flags, crc, reserved = struct.unpack_from("<QIIII", data)
        sha = data[24:56].hex()
        if reserved:
            raise ValueError("debug fs stat reserved non-zero")
        return {
            "name": name,
            "path": f"A:\\FENESTRA\\{name}",
            "exists": bool(exists),
            "size": size,
            "flags": flags,
            "crc32": f"0x{crc:08x}",
            "sha256": sha,
        }

    def card_read(self, name, max_bytes=FS_MAX_FILE_BYTES):
        raw_name = validate_card_name(name)
        if max_bytes < 0 or max_bytes > FS_MAX_FILE_BYTES:
            raise ValueError("card read max_bytes out of bounds")
        out = bytearray()
        offset = 0
        total = None
        while offset < max_bytes:
            want = min(FS_CHUNK, max_bytes - offset)
            data, _ = self._request(
                FS_READ_CHUNK, arg0=want, address=offset, arg1=len(raw_name), data=raw_name)
            if len(data) < 16:
                raise ValueError("short fs read chunk reply")
            r_off, r_len, r_total, r_crc = struct.unpack_from("<4I", data)
            chunk = data[16:]
            if r_off != (offset & 0xFFFFFFFF) or r_len != len(chunk):
                raise ValueError("fs read chunk bounds differ")
            if (zlib.crc32(chunk) & 0xFFFFFFFF) != r_crc:
                raise ValueError("fs read chunk crc32 mismatch")
            total = r_total
            out.extend(chunk)
            offset += r_len
            if r_len == 0 or offset >= r_total:
                break
        return bytes(out), total if total is not None else len(out)

    def card_abort(self, session_id):
        data, _ = self._request(FS_WRITE_ABORT, arg0=session_id)
        if len(data) != 16:
            raise ValueError("debug fs abort reply length differs")
        sid, max_chunk, active, cleaned = struct.unpack("<4I", data)
        return {"session_id": sid, "active": bool(active), "cleaned": bool(cleaned)}

    def card_write(self, name, payload, *, check_mode=FS_CHECK_CRC32 | FS_CHECK_SHA256):
        raw_name = validate_card_name(name)
        payload = bytes(payload)
        if len(payload) > FS_MAX_FILE_BYTES:
            raise ValueError("card write payload exceeds 16 MiB limit")
        expected_crc = zlib.crc32(payload) & 0xFFFFFFFF
        expected_sha = hashlib.sha256(payload).digest()
        desc = struct.pack(
            "<QIIII32s48s",
            len(payload), expected_crc, check_mode, len(raw_name), 0,
            expected_sha, raw_name.ljust(FS_MAX_NAME, b"\0"),
        )
        data, _ = self._request(FS_WRITE_BEGIN, arg1=len(desc), data=desc)
        if len(data) != 16:
            raise ValueError("debug fs begin reply length differs")
        sid, max_chunk, active, _ = struct.unpack("<4I", data)
        if not active or max_chunk == 0 or max_chunk > FS_CHUNK:
            raise ValueError("invalid fs write session")
        try:
            offset = 0
            while offset < len(payload):
                chunk = payload[offset:offset + max_chunk]
                resp, _ = self._request(
                    FS_WRITE_CHUNK, arg0=sid, address=offset, arg1=len(chunk), data=chunk)
                if len(resp) != 16:
                    raise ValueError("debug fs chunk reply length differs")
                offset += len(chunk)
            commit, _ = self._request(FS_WRITE_COMMIT, arg0=sid)
        except Exception:
            try:
                self.card_abort(sid)
            except Exception:
                pass
            raise
        if len(commit) != 56:
            raise ValueError("debug fs commit reply length differs")
        size, exists, flags, crc, reserved = struct.unpack_from("<QIIII", commit)
        return {
            "name": name,
            "path": f"A:\\FENESTRA\\{name}",
            "session_id": sid,
            "exists": bool(exists),
            "size": size,
            "crc32": f"0x{crc:08x}",
            "sha256": commit[24:56].hex(),
        }

    def ui_key(self, code):
        return self.key(code)

    def ui_tap(self, norm_x, norm_y, action="tap"):
        if not (0 <= norm_x <= UI_NORM_MAX and 0 <= norm_y <= UI_NORM_MAX):
            raise ValueError(f"normalized coordinates must be 0..{UI_NORM_MAX}")
        if action not in UI_ACTIONS:
            raise ValueError(f"unknown ui tap action: {action!r}")
        packed = (norm_y << 16) | norm_x
        data, _ = self._request(UI_TAP, arg0=packed, arg1=UI_ACTIONS[action])
        if len(data) != 20:
            raise ValueError("debug ui tap reply length differs")
        rx, ry, act, injected, preimage_ok = struct.unpack("<5I", data)
        return {
            "norm_x": rx, "norm_y": ry, "action": action,
            "injected": bool(injected), "preimage_ok": bool(preimage_ok),
        }

    def ui_goto(self, page):
        page_id = parse_ui_page(page) if isinstance(page, str) else int(page)
        if page_id <= 0 or page_id > 0xFFFFFFFF:
            raise ValueError("ui page id must be positive uint32")
        data, _ = self._request(UI_GOTO, arg0=page_id)
        if len(data) != 16:
            raise ValueError("debug ui goto reply length differs")
        pid, accepted, preimage_ok, reserved = struct.unpack("<4I", data)
        if reserved:
            raise ValueError("debug ui goto reserved non-zero")
        return {
            "page_id": pid, "page_hex": f"0x{pid:x}",
            "accepted": bool(accepted), "preimage_ok": bool(preimage_ok),
        }

    def ui_state(self):
        data, _ = self._request(UI_STATE)
        if len(data) != 32:
            raise ValueError("debug ui state reply length differs")
        page_id, selected_row, rows, master_on, armed_mask, flags, preimage_ok, reserved = \
            struct.unpack("<8I", data)
        if reserved:
            raise ValueError("debug ui state reserved non-zero")
        return {
            "page_id": page_id,
            "page_hex": f"0x{page_id:x}",
            "selected_row": selected_row,
            "rows": rows,
            "master_on": bool(master_on),
            "armed_mask": f"0x{armed_mask:08x}",
            "menu_installed": bool(flags & 1),
            "ui_tap_confirmed": bool(flags & 2),
            "ui_goto_confirmed": bool(flags & 4),
            "ui_key_confirmed": bool(flags & 8),
            "preimage_ok": bool(preimage_ok),
        }

    def probe_write(self, offset, data):
        data = bytes(data)
        if type(offset) is not int or offset < 0 or not data or offset + len(data) > PROBE_BYTES:
            raise ValueError(f"probe write must be non-empty within 0..{PROBE_BYTES}")
        for at in range(0, len(data), MAX_PAYLOAD):
            chunk = data[at:at + MAX_PAYLOAD]
            echoed, written = struct.unpack(
                "<II", self._request(
                    PROBE_WRITE, arg0=offset + at, arg1=len(chunk), data=chunk)[0])
            if echoed != offset + at or written != len(chunk):
                raise ValueError("debug probe write acknowledgement differs")
        return {
            "offset": offset,
            "bytes": len(data),
            "sha256": hashlib.sha256(data).hexdigest(),
        }


def _open_transport(args):
    from ptp_transport import open_transport
    return open_transport(
        serial=args.serial,
        device_index=args.device_index,
        detach_kernel_driver=args.detach_kernel_driver,
    )


READ_ONLY_COMMANDS = {
    "status", "registers", "read", "modules", "logs", "menu",
    "gate-get", "card-stat", "card-get", "ui-state",
    "config-get", "probe-read",
}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=(
        "status", "registers", "read", "modules", "logs", "menu", "trigger",
        "key", "toggle", "run-test", "config-get", "config-set",
        "probe-read", "probe-write",
        "gate-get", "gate-set", "diag-read", "flag-clear",
        "card-stat", "card-get", "card-put",
        "ui-key", "ui-tap", "ui-goto", "ui-state"))
    parser.add_argument("--address", type=lambda value: int(value, 0))
    parser.add_argument("--length", type=lambda value: int(value, 0), default=256)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--page-size", type=int, default=8)
    parser.add_argument("--after", type=lambda value: int(value, 0), default=0)
    parser.add_argument("--count", type=int, default=8)
    parser.add_argument("--all", action="store_true", dest="all_records")
    parser.add_argument("--action", choices=sorted(TRIGGER_ACTIONS), default="selftest")
    parser.add_argument("--no-wait", action="store_true")
    parser.add_argument("--timeout", type=float, default=5.0)
    parser.add_argument("--code", choices=sorted(KEY_CODES))
    parser.add_argument("--module")
    parser.add_argument("--state", choices=("on", "off"))
    parser.add_argument("--target", default="all")
    parser.add_argument("--key", type=lambda value: int(value, 0))
    parser.add_argument("--value", type=lambda value: int(value, 0))
    parser.add_argument("--offset", type=lambda value: int(value, 0))
    parser.add_argument("--hex", dest="hex_text")
    parser.add_argument("--feature", default="master",
                        help="gate-get/gate-set: feature id 0..23 or master")
    parser.add_argument("--persist", action="store_true",
                        help="gate-set: persist change to GATE.CFG")
    parser.add_argument("--dump", action="store_true",
                        help="diag-read: trigger DIAG.TXT export before reading")
    parser.add_argument("--backup", action="store_true",
                        help="flag-clear: back up B_236BBD.FLG to .BAK before delete")
    parser.add_argument("--name", help="card-stat/card-get/card-put: filename inside A:\\FENESTRA\\")
    parser.add_argument("--input", dest="input_path", type=Path,
                        help="card-put: local source file path")
    parser.add_argument("--x", type=int, help="ui-tap: normalized X (0..10000)")
    parser.add_argument("--y", type=int, help="ui-tap: normalized Y (0..10000)")
    parser.add_argument("--tap-action", choices=sorted(UI_ACTIONS), default="tap",
                        help="ui-tap: tap/press/release")
    parser.add_argument("--page", help="ui-goto: setup/fenestra/h265/nraw/desqueeze or page id")
    parser.add_argument("--serial")
    parser.add_argument("--device-index", type=int)
    parser.add_argument("--detach-kernel-driver", action="store_true")
    args = parser.parse_args(argv)

    if args.command == "read":
        if args.address is None or not 0 <= args.address < 1 << 64:
            parser.error("read requires a uint64 --address")
        if not 1 <= args.length <= MAX_CLI_READ or args.address + args.length > 1 << 64:
            parser.error(f"read requires --length 1..{MAX_CLI_READ} within uint64")
        if args.output is not None and (args.output.exists() or args.output.is_symlink()):
            parser.error("--output must not already exist")
    elif args.command == "card-get":
        if not args.name:
            parser.error("card-get requires --name")
        if args.output is not None and (args.output.exists() or args.output.is_symlink()):
            parser.error("--output must not already exist")
    elif args.address is not None or args.output is not None:
        parser.error("--address/--output are only valid with read (or --output with card-get)")
    if args.command != "modules" and args.page_size != 8:
        parser.error("--page-size is only valid with modules")
    if args.command != "logs" and (args.after or args.count != 8 or args.all_records):
        parser.error("--after/--count/--all are only valid with logs")
    if args.command == "logs" and (args.after < 0 or args.after >= 1 << 64 or not 1 <= args.count <= 8):
        parser.error("invalid log cursor/count")
    if args.command == "modules" and not 1 <= args.page_size <= 8:
        parser.error("--page-size must be 1..8")
    if args.command != "trigger" and (args.action != "selftest" or args.no_wait):
        parser.error("--action/--no-wait are only valid with trigger")
    if args.command in ("key", "ui-key") and args.code is None:
        parser.error(f"{args.command} requires --code")
    if args.command not in ("key", "ui-key") and args.code is not None:
        parser.error("--code is only valid with key/ui-key")
    if args.command == "toggle":
        if not args.module or args.state is None:
            parser.error("toggle requires --module and --state")
    elif args.command == "gate-set":
        if args.state is None:
            parser.error("gate-set requires --state on|off")
    elif args.command == "pipeline":
        if args.state is not None:
            parser.error("--state is only valid with toggle/gate-set")
    elif args.module is not None or args.state is not None:
        parser.error("--module/--state are only valid with toggle/gate-set")
    if args.command in ("card-stat", "card-get", "card-put") and not args.name:
        parser.error(f"{args.command} requires --name")
    if args.command == "card-put" and (args.input_path is None or not args.input_path.is_file()):
        parser.error("card-put requires an existing --input file")
    if args.command == "ui-tap" and (args.x is None or args.y is None):
        parser.error("ui-tap requires --x and --y")
    if args.command == "ui-goto" and not args.page:
        parser.error("ui-goto requires --page")
    if args.command == "run-test" and not args.target:
        parser.error("run-test --target cannot be empty")
    if args.command != "run-test" and args.target != "all":
        parser.error("--target is only valid with run-test")
    if args.command in ("config-get", "config-set"):
        if args.key is None:
            parser.error(f"{args.command} requires --key")
        if args.command == "config-set" and args.value is None:
            parser.error("config-set requires --value")
    elif args.key is not None or args.value is not None:
        parser.error("--key/--value are only valid with config-get/config-set")
    if args.command in ("probe-read", "probe-write"):
        if args.offset is None:
            parser.error(f"{args.command} requires --offset")
    elif args.offset is not None:
        parser.error("--offset is only valid with probe-read/probe-write")
    if args.command == "probe-write":
        if args.hex_text is None:
            parser.error("probe-write requires --hex")
        try:
            probe_data = bytes.fromhex(args.hex_text)
        except ValueError as error:
            parser.error(f"invalid --hex: {error}")
    elif args.hex_text is not None:
        parser.error("--hex is only valid with probe-write")
    else:
        probe_data = b""
    if not 0 < args.timeout <= 300:
        parser.error("--timeout must be 0..300 seconds")

    with _open_transport(args) as transport:
        client = Client(transport, timeout=min(30.0, max(3.0, args.timeout)))
        bridge = DebugBridgeClient(client)
        hello = bridge.hello()
        if args.command == "status":
            result = bridge.status()
        elif args.command == "registers":
            result = bridge.registers()
        elif args.command == "read":
            data = bridge.read_memory(args.address, args.length)
            result = {
                "address": f"0x{args.address:016x}",
                "bytes": len(data),
                "sha256": hashlib.sha256(data).hexdigest(),
                "atomic_snapshot": False,
            }
            if args.output is not None:
                with args.output.open("xb") as stream:
                    stream.write(data)
                result["output"] = str(args.output.resolve())
            else:
                result["hex"] = data.hex()
        elif args.command == "modules":
            result = bridge.modules(args.page_size)
        elif args.command == "logs":
            result = bridge.logs(args.after, args.count, args.all_records)
        elif args.command == "menu":
            result = bridge.menu()
        elif args.command == "trigger":
            result = bridge.trigger(args.action, not args.no_wait, args.timeout)
        elif args.command == "key":
            result = bridge.key(args.code)
        elif args.command == "toggle":
            result = bridge.toggle(args.module, args.state)
        elif args.command == "run-test":
            result = bridge.run_test(args.target)
        elif args.command == "config-get":
            result = bridge.config_get(args.key)
        elif args.command == "config-set":
            result = bridge.config_set(args.key, args.value)
        elif args.command == "probe-read":
            data = bridge.probe_read(args.offset, args.length)
            result = {
                "offset": args.offset,
                "bytes": len(data),
                "sha256": hashlib.sha256(data).hexdigest(),
                "hex": data.hex(),
            }
        elif args.command == "probe-write":
            result = bridge.probe_write(args.offset, probe_data)
        elif args.command == "gate-get":
            fid = GATE_MASTER if args.feature.lower() == "master" else int(args.feature, 0)
            result = bridge.gate_get(fid)
        elif args.command == "gate-set":
            fid = GATE_MASTER if args.feature.lower() == "master" else int(args.feature, 0)
            result = bridge.gate_set(fid, args.state == "on", persist=args.persist)
        elif args.command == "diag-read":
            result = bridge.diag_read(dump=args.dump)
        elif args.command == "flag-clear":
            result = bridge.flag_clear(backup=args.backup)
        elif args.command == "card-stat":
            result = bridge.card_stat(args.name)
        elif args.command == "card-get":
            data, total = bridge.card_read(args.name)
            result = {
                "name": args.name,
                "path": f"A:\\FENESTRA\\{args.name}",
                "total_bytes": total,
                "bytes": len(data),
                "crc32": f"0x{(zlib.crc32(data) & 0xFFFFFFFF):08x}",
                "sha256": hashlib.sha256(data).hexdigest(),
            }
            if args.output is not None:
                with args.output.open("xb") as stream:
                    stream.write(data)
                result["output"] = str(args.output.resolve())
            else:
                result["hex"] = data.hex()
        elif args.command == "card-put":
            payload = args.input_path.read_bytes()
            result = bridge.card_write(args.name, payload)
        elif args.command == "ui-key":
            result = bridge.ui_key(args.code)
        elif args.command == "ui-tap":
            result = bridge.ui_tap(args.x, args.y, args.tap_action)
        elif args.command == "ui-goto":
            result = bridge.ui_goto(args.page)
        elif args.command == "ui-state":
            result = bridge.ui_state()
        summary = {
            "command": args.command,
            "read_only": bridge.protocol_version == PROTOCOL_VERSION_V1,
            "protocol": bridge.protocol_version,
            "command_is_read_only": args.command in READ_ONLY_COMMANDS,
            "flash_write": False,
            "nvm_write": False,
            "firmware_write": False,
            "arbitrary_memory_write": False,
            "firmware": hello.get("firmware"),
            "payload_limit": hello.get("payload_limit"),
            "result": result,
        }
        if hello.get("model"):
            summary["model"] = hello["model"]
        print(json.dumps(summary, indent=2, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
