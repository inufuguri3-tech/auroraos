#!/usr/bin/env python3
"""Boot-test an AuroraOS ISO in QEMU, in BIOS and/or UEFI mode.

    python tests/qemu_test.py out/AuroraOS-0.1.0-amd64.iso [--mode bios|uefi|both]

For each mode it boots the ISO headless, waits for the kernel to print
AURORAOS-BOOT-OK on the serial port, saves a screenshot (PNG) and the serial
log into tests/output/, and exits non-zero if any mode fails.
"""
import argparse, json, os, shutil, socket, subprocess, sys, time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUTDIR = ROOT / "tests" / "output"
MARKER = "AURORAOS-BOOT-OK"


def find_qemu():
    for c in ("qemu-system-x86_64", "qemu-system-x86_64.exe"):
        p = shutil.which(c)
        if p:
            return Path(p)
    p = Path(r"C:\Program Files\qemu\qemu-system-x86_64.exe")
    if p.exists():
        return p
    sys.exit("error: qemu-system-x86_64 not found")


def find_ovmf(qemu):
    cands = [qemu.parent / "share" / "edk2-x86_64-code.fd",
             Path("/usr/share/qemu/edk2-x86_64-code.fd"),
             Path("/usr/share/OVMF/OVMF_CODE_4M.fd"),
             Path("/usr/share/OVMF/OVMF_CODE.fd"),
             Path("/usr/share/ovmf/OVMF.fd")]
    for c in cands:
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
                self.s = socket.create_connection(("127.0.0.1", port), timeout=5)
                break
            except OSError:
                if time.time() > end:
                    raise
                time.sleep(0.3)
        self.f = self.s.makefile("rw")
        json.loads(self.f.readline())  # greeting
        self.cmd("qmp_capabilities")

    def cmd(self, name, **args):
        self.f.write(json.dumps({"execute": name, "arguments": args}) + "\n"); self.f.flush()
        while True:
            msg = json.loads(self.f.readline())
            if "return" in msg or "error" in msg:
                return msg


def run(qemu, iso, mode, timeout):
    OUTDIR.mkdir(parents=True, exist_ok=True)
    serial = OUTDIR / f"serial-{mode}.log"
    shot = OUTDIR / f"screen-{mode}.png"
    for p in (serial, shot):
        if p.exists():
            p.unlink()
    port = free_port()
    args = [str(qemu), "-machine", "q35", "-m", "512", "-smp", "2",
            "-accel", os.environ.get("QEMU_ACCEL", "tcg"),
            "-cdrom", str(iso), "-boot", "d",
            "-serial", f"file:{serial}", "-display", "none", "-vga", "std",
            "-qmp", f"tcp:127.0.0.1:{port},server=on,wait=off", "-no-reboot"]
    if mode == "uefi":
        code = find_ovmf(qemu)
        args += ["-drive", f"if=pflash,format=raw,unit=0,readonly=on,file={code}"]
        # Distro OVMF builds (e.g. Ubuntu) also want a writable variable store.
        vars_src = Path(str(code).replace("CODE", "VARS"))
        if vars_src != code and vars_src.exists():
            vars_copy = OUTDIR / "uefi-vars.fd"
            shutil.copyfile(vars_src, vars_copy)
            args += ["-drive", f"if=pflash,format=raw,unit=1,file={vars_copy}"]
    proc = subprocess.Popen(args)
    ok = False
    try:
        qmp = QMP(port)
        end = time.time() + timeout
        while time.time() < end and proc.poll() is None:
            if serial.exists() and MARKER in serial.read_text(errors="replace"):
                ok = True
                break
            time.sleep(1)
        time.sleep(2)  # let the screen finish drawing
        qmp.cmd("screendump", filename=str(shot), format="png")
        time.sleep(1)
        qmp.cmd("quit")
    finally:
        try:
            proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            proc.kill()
    log = serial.read_text(errors="replace") if serial.exists() else ""
    print(f"===== {mode.upper()}: {'PASS' if ok else 'FAIL'} =====")
    print(log.strip()[-2000:])
    print(f"screenshot: {shot}")
    return ok


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("iso")
    ap.add_argument("--mode", choices=["bios", "uefi", "both"], default="both")
    ap.add_argument("--timeout", type=int, default=180)
    a = ap.parse_args()
    qemu = find_qemu()
    modes = ["bios", "uefi"] if a.mode == "both" else [a.mode]
    results = {m: run(qemu, Path(a.iso).resolve(), m, a.timeout) for m in modes}
    print("SUMMARY:", ", ".join(f"{m}={'PASS' if r else 'FAIL'}" for m, r in results.items()))
    sys.exit(0 if all(results.values()) else 1)


if __name__ == "__main__":
    main()
