"""Helpers for Setup acceptance tests on QEMU/OVMF with the test platform
(scripts/build-platform.sh <plat> <ui> DEBUG --test)."""
import re
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
from qemu_harness import Qemu, QemuConfig, find_qemu, make_esp  # noqa: E402,F401


class Machine:
    """One QEMU machine whose NV variables persist across resets/restarts."""

    def __init__(self, fw: Path, out: Path, arch="X64", extra=None, fresh=True, splash_ms=3000):
        self.fw, self.out, self.arch = Path(fw), Path(out), arch
        self.out.mkdir(parents=True, exist_ok=True)
        self.esp = make_esp(self.out / "esp", self.fw / "Shell.efi", arch)
        self.extra = list(extra or [])
        self.fresh = fresh
        self.splash_ms = splash_ms
        self.q = None
        self.shots = 0
        # ArmVirt prints DEBUG output on the serial console (no debug port).
        self.debug_log = self.out / ("serial.log" if arch == "AARCH64" else "debug.log")

    def _pad(self, name, raw):
        src, dst = self.fw / name, self.fw / raw
        if not dst.exists() or dst.stat().st_mtime < src.stat().st_mtime:
            data = src.read_bytes()
            dst.write_bytes(data + b"\0" * (64 * 1024 * 1024 - len(data)))
        return dst

    def start(self):
        extra = ["-boot", "menu=on,splash-time=%d" % self.splash_ms] + self.extra
        machine, cpu, mem = "q35", None, "512M"
        if self.arch in ("X64", "IA32"):
            extra += ["-debugcon", "file:" + str(self.debug_log), "-global", "isa-debugcon.iobase=0x402"]
            code, vars_ = self.fw / "OVMF_CODE.fd", self.fw / "OVMF_VARS.fd"
        else:
            machine, cpu, mem = "virt", "cortex-a57", "1G"
            extra += ["-device", "qemu-xhci", "-device", "usb-kbd"]
            code, vars_ = self._pad("QEMU_EFI.fd", "QEMU_EFI-pflash.raw"), self._pad("QEMU_VARS.fd", "QEMU_VARS-pflash.raw")
        cfg = QemuConfig(qemu=find_qemu(self.arch), code_fd=code, vars_fd=vars_, workdir=self.out, machine=machine,
                         cpu=cpu, memory=mem, esp_dir=self.esp, extra=extra, fresh_vars=self.fresh)
        self.fresh = False      # later starts keep the variable store
        self.q = Qemu(cfg).start()
        return self

    def stop(self):
        if self.q:
            self.q.stop()
            self.q = None

    # ---- input / output
    def keys(self, *keys, wait=0.25):
        for k in keys:
            self.q.key(k)
            time.sleep(wait)

    def type(self, text, wait=0.12):
        names = {" ": "spc", "-": "minus", "=": "equal", ".": "dot", "/": "slash", ":": "shift-semicolon"}
        for ch in text:
            if ch.isupper():
                self.q.key("shift-" + ch.lower())
            elif ch in names:
                self.q.key(names[ch])
            else:
                self.q.key(ch)
            time.sleep(wait)

    def shot(self, name):
        self.shots += 1
        return self.q.screenshot(self.out / "shots" / ("%02d-%s.png" % (self.shots, name)))

    def screen_has(self, text, timeout=5.0, shot_on_fail=True):
        try:
            self.q.wait_for(text, timeout=timeout)
            return True
        except TimeoutError:
            if shot_on_fail:
                try:
                    p = self.shot("FAIL-" + "".join(c if c.isalnum() else "_" for c in text)[:24])
                    print("  (screenshot of failure: %s)" % p)
                except Exception:   # noqa: BLE001
                    pass
            return False

    def clear(self):
        self.q.clear()

    def log_lines(self, pattern="SETUPTEST"):
        if self.arch == "AARCH64" and self.q is not None:
            self.q._pump()          # serial is the debug log: keep reading it
        if not self.debug_log.exists():
            return []
        data = self.debug_log.read_text(encoding="utf-8", errors="replace")
        return [ln for ln in data.splitlines() if pattern in ln]

    def wait_log(self, pattern, count=1, timeout=30.0):
        t0 = time.time()
        while time.time() - t0 < timeout:
            lines = self.log_lines(pattern)
            if len(lines) >= count:
                return lines
            time.sleep(0.2)
        raise TimeoutError("debug log: %r x%d not seen; have %r" % (pattern, count, self.log_lines(pattern)))

    # ---- flows
    def enter_setup(self, key="f2"):
        """Press the Setup hot key during the boot timeout until Setup shows."""
        t0 = time.time()
        while time.time() - t0 < 20:
            self.q.key(key)
            if self.screen_has("Select Screen", timeout=0.6, shot_on_fail=False):
                time.sleep(0.8)
                return
        raise TimeoutError("Setup did not open")

    def reset(self):
        self.q.reset()


def boot_values(line):
    """Parse 'SETUPTEST boot k=v ...' into a dict."""
    return dict(kv.split("=", 1) for kv in re.findall(r"\b\w+=\S+", line))


def expect(cond, msg):
    if not cond:
        raise AssertionError(msg)
    print("  ok:", msg)
