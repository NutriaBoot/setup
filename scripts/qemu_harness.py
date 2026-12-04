"""Headless QEMU driver for automated UEFI firmware tests.

Serial console (UEFI ConIn/ConOut on OVMF) is attached over TCP so tests can
read output and type input. QMP is used for screenshots, key injection and
absolute-pointer (touch-equivalent) input.
"""
from __future__ import annotations

import json
import os
import re
import shutil
import socket
import subprocess
import time
from dataclasses import dataclass, field
from pathlib import Path

ANSI_RE = re.compile(r"\x1b\[[0-9;?]*[A-Za-z]|\x1b[()][A-Z0-9]|\x1b[=>]")


def _free_port() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


@dataclass
class QemuConfig:
    qemu: str
    code_fd: Path
    vars_fd: Path | None = None  # template; copied into workdir unless persist
    workdir: Path = Path("out/run")
    machine: str = "q35"
    cpu: str | None = None
    memory: str = "512M"
    esp_dir: Path | None = None  # host dir exposed as FAT ESP
    extra: list[str] = field(default_factory=list)
    fresh_vars: bool = True


class Qemu:
    def __init__(self, cfg: QemuConfig):
        self.cfg = cfg
        self.proc: subprocess.Popen | None = None
        self.serial: socket.socket | None = None
        self.qmp: socket.socket | None = None
        self.buf = ""
        self.log_path = cfg.workdir / "serial.log"

    # ---- lifecycle -------------------------------------------------------
    def start(self) -> "Qemu":
        c = self.cfg
        c.workdir.mkdir(parents=True, exist_ok=True)
        args = [c.qemu, "-machine", c.machine, "-m", c.memory, "-display", "none"]
        if c.cpu:
            args += ["-cpu", c.cpu]
        if c.vars_fd is not None:
            vars_copy = c.workdir / "vars.fd"
            if c.fresh_vars or not vars_copy.exists():
                shutil.copyfile(c.vars_fd, vars_copy)
            args += ["-drive", f"if=pflash,format=raw,unit=0,readonly=on,file={c.code_fd}",
                     "-drive", f"if=pflash,format=raw,unit=1,file={vars_copy}"]
        else:
            args += ["-bios", str(c.code_fd)]
        if c.esp_dir is not None:
            args += ["-drive", f"file=fat:rw:{c.esp_dir},format=raw,media=disk"]
        sport, qport = _free_port(), _free_port()
        args += ["-serial", f"tcp:127.0.0.1:{sport},server=on,wait=on",
                 "-qmp", f"tcp:127.0.0.1:{qport},server=on,wait=off",
                 "-net", "none"]
        args += c.extra
        self.args = args
        self.proc = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        self.serial = self._connect(sport)
        self.serial.settimeout(0.1)
        self.qmp = self._connect(qport)
        self._qmp_init()
        self._log = open(self.log_path, "w", encoding="utf-8", errors="replace")
        return self

    def _connect(self, port: int) -> socket.socket:
        deadline = time.time() + 20
        while time.time() < deadline:
            if self.proc and self.proc.poll() is not None:
                raise RuntimeError("qemu exited: " + self.proc.stderr.read().decode(errors="replace"))
            try:
                return socket.create_connection(("127.0.0.1", port), timeout=1)
            except OSError:
                time.sleep(0.1)
        raise TimeoutError(f"cannot connect to qemu port {port}")

    def stop(self) -> None:
        try:
            if self.qmp:
                self.qmp_cmd("quit")
        except OSError:
            pass
        if self.proc:
            try:
                self.proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                self.proc.kill()
        if getattr(self, "_log", None):
            self._log.close()

    def __enter__(self):
        return self.start()

    def __exit__(self, *exc):
        self.stop()

    # ---- serial ----------------------------------------------------------
    def _pump(self) -> None:
        try:
            data = self.serial.recv(65536)
        except socket.timeout:
            return
        except OSError:
            return
        if data:
            text = data.decode("utf-8", errors="replace")
            self._log.write(text)
            self._log.flush()
            self.buf += text

    def plain(self) -> str:
        return ANSI_RE.sub("", self.buf)

    def wait_for(self, pattern: str, timeout: float = 30.0, regex: bool = False) -> float:
        """Wait until pattern appears in serial output (ANSI stripped). Returns seconds waited."""
        start = time.time()
        while time.time() - start < timeout:
            self._pump()
            hay = self.plain()
            if (re.search(pattern, hay) if regex else pattern in hay):
                return time.time() - start
            if self.proc.poll() is not None:
                break
        tail = self.plain()[-2000:]
        raise TimeoutError(f"pattern {pattern!r} not seen in {timeout}s; tail:\n{tail}")

    def clear(self) -> None:
        self._pump()
        self.buf = ""

    def send(self, text: str) -> None:
        self.serial.sendall(text.encode())

    def send_slow(self, text: str, delay: float = 0.03) -> None:
        for ch in text:
            self.send(ch)
            time.sleep(delay)

    # ---- QMP -------------------------------------------------------------
    def _qmp_read(self) -> dict:
        f = self._qmp_file
        while True:
            line = f.readline()
            if not line:
                raise OSError("qmp closed")
            msg = json.loads(line)
            if "event" in msg:
                continue
            return msg

    def _qmp_init(self) -> None:
        self._qmp_file = self.qmp.makefile("r", encoding="utf-8")
        json.loads(self._qmp_file.readline())  # greeting
        self.qmp_cmd("qmp_capabilities")

    def qmp_cmd(self, cmd: str, **arguments) -> dict:
        msg = {"execute": cmd}
        if arguments:
            msg["arguments"] = arguments
        self.qmp.sendall((json.dumps(msg) + "\n").encode())
        if cmd == "quit":
            return {}
        r = self._qmp_read()
        if "error" in r:
            raise RuntimeError(f"QMP {cmd}: {r['error']}")
        return r.get("return", {})

    def screenshot(self, path: Path) -> Path:
        path = Path(path).resolve()
        path.parent.mkdir(parents=True, exist_ok=True)
        self.qmp_cmd("screendump", filename=str(path), format="png")
        return path

    def key(self, *keys: str, hold_ms: int = 60) -> None:
        """Inject keys via the emulated PS/2 keyboard (QEMU qcode names, e.g. 'ret', 'f12', 'shift-a')."""
        for k in keys:
            parts = k.split("-") if len(k) > 1 and "-" in k else [k]
            self.qmp_cmd("send-key", keys=[{"type": "qcode", "data": p} for p in parts], **{"hold-time": hold_ms})
            time.sleep(0.05)

    def touch(self, x: int, y: int, device: str | None = None) -> None:
        """Absolute pointer tap at (x, y) in 0..32767 coordinates (usb-tablet)."""
        events = [
            {"type": "abs", "data": {"axis": "x", "value": x}},
            {"type": "abs", "data": {"axis": "y", "value": y}},
            {"type": "btn", "data": {"down": True, "button": "left"}},
        ]
        kw = {"device": device} if device else {}
        self.qmp_cmd("input-send-event", events=events, **kw)
        time.sleep(0.05)
        self.qmp_cmd("input-send-event", events=[{"type": "btn", "data": {"down": False, "button": "left"}}], **kw)

    def reset(self) -> None:
        self.qmp_cmd("system_reset")


BOOT_NAME = {"X64": "BOOTX64.EFI", "IA32": "BOOTIA32.EFI", "AARCH64": "BOOTAA64.EFI"}


def make_esp(esp: Path, shell_efi: Path, arch: str, apps: dict[str, Path] | None = None,
             startup: str | None = None) -> Path:
    """Create a host directory used as a FAT ESP: Shell as the default boot loader,
    extra applications in the root, optional startup.nsh."""
    esp = Path(esp)
    if esp.exists():
        shutil.rmtree(esp)
    (esp / "EFI" / "BOOT").mkdir(parents=True)
    shutil.copyfile(shell_efi, esp / "EFI" / "BOOT" / BOOT_NAME[arch])
    for name, src in (apps or {}).items():
        shutil.copyfile(src, esp / name)
    if startup is not None:
        (esp / "startup.nsh").write_text(startup.replace("\n", "\r\n"), encoding="ascii")
    return esp


def find_qemu(arch: str) -> str:
    name = {"X64": "qemu-system-x86_64", "IA32": "qemu-system-i386", "AARCH64": "qemu-system-aarch64"}[arch]
    exe = shutil.which(name) or shutil.which(name + ".exe")
    if not exe:
        cand = Path(os.environ.get("LOCALAPPDATA", "")) / "Programs" / "QEMU" / (name + ".exe")
        if cand.exists():
            exe = str(cand)
    if not exe:
        raise FileNotFoundError(name)
    return exe
