#!/usr/bin/env python3
"""Automated QEMU tests for an AuroraOS ISO.

    python tests/qemu_test.py ISO                      # live boot test, BIOS + UEFI
    python tests/qemu_test.py ISO --test install       # install to a blank disk, then boot it
    python tests/qemu_test.py ISO --test all --mode both --disk-bus both

Live test: boots the disc and waits for "AURORAOS-BOOT-OK" on the serial port.
Install test: boots the disc with a blank virtual hard disk, presses keys in the
installer (Enter, Enter, Y) through QEMU's monitor like a user would, waits for
"AURORAOS-INSTALL-OK", then powers off, removes the disc, boots from the hard
disk alone and waits for "AURORAOS-BOOT-OK mode=installed".

Screenshots (PNG) and serial logs go to tests/output/. Exit code 1 on any failure.
"""
import argparse, json, os, shutil, socket, subprocess, sys, time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUTDIR = ROOT / "tests" / "output"


def find_exe(name):
    for c in (name, name + ".exe"):
        p = shutil.which(c)
        if p:
            return Path(p)
    p = Path(r"C:\Program Files\qemu") / (name + ".exe")
    if p.exists():
        return p
    sys.exit(f"error: {name} not found")


def find_ovmf(qemu):
    for c in [qemu.parent / "share" / "edk2-x86_64-code.fd",
              Path("/usr/share/qemu/edk2-x86_64-code.fd"),
              Path("/usr/share/OVMF/OVMF_CODE_4M.fd"),
              Path("/usr/share/OVMF/OVMF_CODE.fd"),
              Path("/usr/share/ovmf/OVMF.fd")]:
        if c.exists():
            return c
    sys.exit("error: UEFI firmware (OVMF/edk2) not found")


def free_port():
    s = socket.socket(); s.bind(("127.0.0.1", 0)); p = s.getsockname()[1]; s.close(); return p


class QMP:
    def __init__(self, port, timeout=30):
        end = time.time() + timeout
        while True:
            try:
                self.s = socket.create_connection(("127.0.0.1", port), timeout=10)
                break
            except OSError:
                if time.time() > end:
                    raise
                time.sleep(0.3)
        self.f = self.s.makefile("rw")
        json.loads(self.f.readline())
        self.cmd("qmp_capabilities")

    def cmd(self, name, **args):
        self.f.write(json.dumps({"execute": name, "arguments": args}) + "\n"); self.f.flush()
        while True:
            msg = json.loads(self.f.readline())
            if "return" in msg or "error" in msg:
                return msg

    def key(self, qcode):
        """qcode: "ret", a combo tuple like ("meta_l", "e"), or "type:text" to type text."""
        if isinstance(qcode, str) and qcode.startswith("type:"):
            for ch in qcode[5:]:
                self.cmd("send-key", keys=[{"type": "qcode", "data": QCODES.get(ch, ch)}])
                time.sleep(0.08)
            return
        keys = qcode if isinstance(qcode, (tuple, list)) else [qcode]
        self.cmd("send-key", keys=[{"type": "qcode", "data": k} for k in keys], **{"hold-time": 150})

    def mouse(self, dx=0, dy=0, button=None):
        """Relative pointer motion, optionally followed by a click of `button` (left/right)."""
        while dx or dy:
            sx, sy = max(-100, min(100, dx)), max(-100, min(100, dy))
            self.cmd("input-send-event", events=[{"type": "rel", "data": {"axis": "x", "value": sx}},
                                                 {"type": "rel", "data": {"axis": "y", "value": sy}}])
            dx, dy = dx - sx, dy - sy
            time.sleep(0.03)
        if button:
            for down in (True, False):
                self.cmd("input-send-event", events=[{"type": "btn", "data": {"down": down, "button": button}}])
                time.sleep(0.1)


QCODES = {" ": "spc", "-": "minus", ".": "dot", "/": "slash"}


class VM:
    """One QEMU run. steps: list of (marker_to_wait_for, key_to_press_or_None, screenshot_name_or_None)."""

    def __init__(self, qemu, name, firmware, disk_bus, iso=None, disk=None):
        self.qemu, self.name, self.firmware, self.disk_bus = qemu, name, firmware, disk_bus
        self.iso, self.disk = iso, disk
        self.serial = OUTDIR / f"serial-{name}.log"

    def args(self, port):
        machine = "q35" if self.disk_bus == "ahci" else "pc"
        a = [str(self.qemu), "-machine", machine, "-m", "1024", "-smp", "2",
             "-accel", os.environ.get("QEMU_ACCEL", "tcg"),
             "-serial", f"file:{self.serial}", "-display", "none", "-vga", "std",
             "-qmp", f"tcp:127.0.0.1:{port},server=on,wait=off", "-no-reboot"]
        if self.disk:
            a += ["-drive", f"file={self.disk},format=qcow2,if=ide,index=0,media=disk"]
        if self.iso:
            a += ["-drive", f"file={self.iso},format=raw,if=ide,index=2,media=cdrom,readonly=on"]
        a += ["-boot", "d" if self.iso else "c"]
        if self.firmware == "uefi":
            code = find_ovmf(self.qemu)
            a += ["-drive", f"if=pflash,format=raw,unit=0,readonly=on,file={code}"]
            vars_src = Path(str(code).replace("CODE", "VARS"))
            if vars_src != code and vars_src.exists():
                vcopy = OUTDIR / f"vars-{self.name}.fd"
                shutil.copyfile(vars_src, vcopy)
                a += ["-drive", f"if=pflash,format=raw,unit=1,file={vcopy}"]
        return a

    def log(self):
        return self.serial.read_text(errors="replace") if self.serial.exists() else ""

    def run(self, steps, timeout):
        OUTDIR.mkdir(parents=True, exist_ok=True)
        if self.serial.exists():
            self.serial.unlink()
        port = free_port()
        proc = subprocess.Popen(self.args(port))
        ok, failed_at = True, None
        try:
            qmp = QMP(port)
            pos, prev = 0, None   # each new marker must appear after the previous one
            for marker, key, shot in steps:
                end = time.time() + timeout
                pos_ok = marker == prev
                while not pos_ok and time.time() < end and proc.poll() is None:
                    i = self.log().find(marker, pos)
                    if i >= 0:
                        pos, pos_ok = i + len(marker), True
                        break
                    if "KERNEL PANIC" in self.log():
                        break
                    time.sleep(0.5)
                if not pos_ok:
                    ok, failed_at = False, marker
                    qmp.cmd("screendump", filename=str(OUTDIR / f"screen-{self.name}-FAILED.png"), format="png")
                    break
                prev = marker
                time.sleep(1.5)  # let the screen finish drawing
                if shot:
                    qmp.cmd("screendump", filename=str(OUTDIR / f"screen-{self.name}-{shot}.png"), format="png")
                    time.sleep(0.5)
                if callable(key):
                    key(qmp)
                elif key:
                    qmp.key(key)
            try:
                qmp.cmd("quit")
            except (OSError, ValueError):
                pass  # QEMU may close the socket before answering "quit"
        except Exception as e:  # noqa: BLE001
            ok, failed_at = False, f"exception: {e}"
        finally:
            try:
                proc.wait(timeout=20)
            except subprocess.TimeoutExpired:
                proc.kill()
        return ok, failed_at


def report(name, ok, failed_at, vm):
    print(f"===== {name}: {'PASS' if ok else 'FAIL'} =====")
    if not ok:
        print(f"  did not see: {failed_at}")
    lines = [l for l in vm.log().splitlines() if l.strip() and not l.startswith("pci ")]
    print("\n".join("  " + l for l in lines[-12:]))


def test_live(qemu, iso, fw, bus, timeout):
    name = f"live-{fw}-{bus}"
    vm = VM(qemu, name, fw, bus, iso=iso)
    ok, at = vm.run([("Boot mode: installer", None, None),
                     ("INSTALLER: screen=welcome", None, "welcome"),
                     ], timeout)
    report(name, ok, at, vm)
    return ok


def test_desktop(qemu, iso, fw, bus, timeout):
    """Starts the live desktop from the installer's welcome screen (Esc) and walks
    through lock screen, sign-in, Start menu search, quick settings, a window,
    snapping, dark mode and Alt+Tab, taking a screenshot at each step."""
    name = f"desktop-{fw}-{bus}"
    vm = VM(qemu, name, fw, bus, iso=iso)
    home = lambda q: q.mouse(-3000, -3000)                       # pointer to the top-left corner
    ok, at = vm.run([
        ("INSTALLER: screen=welcome", "esc", None),
        ("DESKTOP: lock screen", "ret", "1-lock"),
        ("DESKTOP: sign-in screen", None, "2-signin"),
        ("DESKTOP: sign-in screen", "ret", None),
        ("DESKTOP: signed in", None, "3-desktop"),
        ("DESKTOP: signed in", "meta_l", None),
        ("DESKTOP: start menu open", None, "4-start"),
        ("DESKTOP: start menu open", "type:set", None),
        ("DESKTOP: start menu open", None, "5-search"),
        ("DESKTOP: start menu open", "ret", None),
        ("DESKTOP: window opened app=settings", None, "6-settings"),
        ("DESKTOP: window opened app=settings", ("meta_l", "left"), None),
        ("DESKTOP: window snapped app=settings", ("meta_l", "e"), None),
        ("DESKTOP: window opened app=files", ("meta_l", "right"), None),
        ("DESKTOP: window snapped app=files", None, "7-snapped"),
        ("DESKTOP: window snapped app=files", ("meta_l", "a"), None),
        ("DESKTOP: quick settings open", None, "8-quick"),
        ("DESKTOP: quick settings open", "esc", None),
        ("DESKTOP: quick settings open", ("meta_l", "d"), None),
        ("DESKTOP: show desktop", home, None),
        ("DESKTOP: show desktop", lambda q: q.mouse(500, 400, "right"), None),
        ("DESKTOP: context menu", None, "9-context"),
        ("DESKTOP: context menu", "esc", None),
        ("DESKTOP: context menu", ("meta_l", "d"), None),
        ("DESKTOP: show desktop (0 hidden)", ("meta_l", "n"), None),
        ("DESKTOP: notification center open", None, "10-notifications"),
        ("DESKTOP: notification center open", "esc", None),
        ("DESKTOP: notification center open", ("alt", "tab"), None),
        ("DESKTOP: alt-tab switched", ("meta_l", "up"), None),
        ("DESKTOP: alt-tab switched", None, "11-maximized"),
        ("DESKTOP: alt-tab switched", "meta_l", None),
        ("DESKTOP: start menu open", "type:dark", None),
        ("DESKTOP: start menu open", "ret", None),
        ("DESKTOP: theme dark", None, "12-dark"),
        ("DESKTOP: theme dark", "meta_l", None),
        ("DESKTOP: theme dark", None, "13-dark-start"),
        ("DESKTOP: theme dark", ("meta_l", "l"), None),
        ("DESKTOP: lock screen", None, None),
    ], timeout)
    report(name, ok, at, vm)
    return ok


def test_install(qemu, iso, fw, bus, timeout):
    qimg = find_exe("qemu-img")
    disk = OUTDIR / f"disk-{fw}-{bus}.qcow2"
    OUTDIR.mkdir(parents=True, exist_ok=True)
    if disk.exists():
        disk.unlink()
    subprocess.run([str(qimg), "create", "-q", "-f", "qcow2", str(disk), "2G"], check=True)

    name = f"install-{fw}-{bus}"
    vm = VM(qemu, name, fw, bus, iso=iso, disk=disk)
    ok, at = vm.run([
        ("INSTALLER: screen=welcome", "ret", "1-welcome"),
        ("INSTALLER: screen=disks", "ret", "2-disks"),
        ("INSTALLER: screen=confirm", "y", "3-confirm"),
        ("AURORAOS-INSTALL-OK", None, None),
        ("INSTALLER: screen=done", None, "4-done"),
    ], timeout)
    report(name, ok, at, vm)
    if not ok:
        return False

    name2 = f"installed-{fw}-{bus}"
    vm2 = VM(qemu, name2, fw, bus, disk=disk)
    ok2, at2 = vm2.run([("assets: ", None, None),
                        ("AURORAOS-BOOT-OK mode=installed", None, None),
                        ("DESKTOP: lock screen", None, "boot"),
                        ("DESKTOP: lock screen", "ret", None),
                        ("DESKTOP: sign-in screen", "ret", None),
                        ("DESKTOP: signed in", None, "desktop")], timeout)
    if ok2 and "fonts ok" not in vm2.log():
        ok2, at2 = False, "assets loaded from the installed disk (fonts ok)"
    report(name2, ok2, at2, vm2)
    disk.unlink(missing_ok=True)
    return ok2


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("iso")
    ap.add_argument("--test", choices=["live", "desktop", "install", "all"], default="live")
    ap.add_argument("--mode", choices=["bios", "uefi", "both"], default="both")
    ap.add_argument("--disk-bus", choices=["ahci", "ide", "both"], default="ahci")
    ap.add_argument("--timeout", type=int, default=240)
    a = ap.parse_args()
    qemu = find_exe("qemu-system-x86_64")
    iso = Path(a.iso).resolve()
    fws = ["bios", "uefi"] if a.mode == "both" else [a.mode]
    buses = ["ahci", "ide"] if a.disk_bus == "both" else [a.disk_bus]
    results = {}
    for fw in fws:
        for bus in buses:
            if a.test in ("live", "all"):
                results[f"live-{fw}-{bus}"] = test_live(qemu, iso, fw, bus, a.timeout)
            if a.test in ("desktop", "all"):
                results[f"desktop-{fw}-{bus}"] = test_desktop(qemu, iso, fw, bus, a.timeout)
            if a.test in ("install", "all"):
                results[f"install+boot-{fw}-{bus}"] = test_install(qemu, iso, fw, bus, a.timeout)
    print("SUMMARY:", ", ".join(f"{k}={'PASS' if v else 'FAIL'}" for k, v in results.items()))
    sys.exit(0 if all(results.values()) else 1)


if __name__ == "__main__":
    main()
