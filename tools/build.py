#!/usr/bin/env python3
"""AuroraOS build script.

Compiles the kernel with clang + ld.lld, downloads the pinned Limine
bootloader, and writes a hybrid BIOS/UEFI ISO with pycdlib.

    python tools/build.py            # build out/AuroraOS-<version>-amd64.iso
    python tools/build.py --clean    # remove build/ and out/ first

Works on Windows (LLVM installed) and Linux (apt install clang lld).
Requires: pip install pycdlib
"""
import argparse, hashlib, io, os, re, shutil, subprocess, sys, urllib.request, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"
OUT = ROOT / "out"
DEPS = ROOT / "deps"

LIMINE_VERSION = "12.12.0"
LIMINE_URL = f"https://github.com/limine-bootloader/limine/releases/download/v{LIMINE_VERSION}/limine-binary.zip"
LIMINE_SHA256 = "94a02d9f4e35708fb3320b3cf371c7d2b8dd7500e4d71b67642baf8dd626e64b"

CFLAGS = [
    "--target=x86_64-unknown-none-elf", "-std=gnu11", "-O2", "-g0",
    "-Wall", "-Wextra", "-Werror=implicit-function-declaration",
    "-ffreestanding", "-fno-stack-protector", "-fno-stack-check",
    "-fno-lto", "-fno-PIC", "-fno-pie", "-ffunction-sections", "-fdata-sections",
    "-m64", "-march=x86-64", "-mabi=sysv", "-mno-80387", "-mno-mmx",
    "-mno-sse", "-mno-sse2", "-mno-red-zone", "-mcmodel=kernel",
]


def ALIGN(x, a):
    return (x + a - 1) // a * a


def find_tool(name):
    """Find an LLVM tool on PATH, then in the default Windows install folder."""
    env = os.environ.get(name.upper().replace(".", "_").replace("-", "_"))
    if env:
        return env
    for cand in (name, name + ".exe"):
        p = shutil.which(cand)
        if p:
            return p
    for d in (r"C:\Program Files\LLVM\bin",):
        p = Path(d) / (name + ".exe")
        if p.exists():
            return str(p)
    sys.exit(f"error: {name} not found (install LLVM/clang and lld)")


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def fetch_limine():
    """Download and unpack the pinned Limine release; verify its checksum."""
    dest = DEPS / f"limine-{LIMINE_VERSION}"
    if (dest / "BOOTX64.EFI").exists():
        return dest
    DEPS.mkdir(exist_ok=True)
    zpath = DEPS / f"limine-{LIMINE_VERSION}-binary.zip"
    if not zpath.exists():
        print(f"Downloading Limine {LIMINE_VERSION} ...")
        with urllib.request.urlopen(LIMINE_URL) as r, open(zpath, "wb") as f:
            shutil.copyfileobj(r, f)
    got = sha256(zpath)
    if got != LIMINE_SHA256:
        zpath.unlink()
        sys.exit(f"error: Limine checksum mismatch: {got}")
    dest.mkdir(exist_ok=True)
    with zipfile.ZipFile(zpath) as z:
        for m in z.namelist():
            name = m.split("/", 1)[1] if "/" in m else m
            if not name or m.endswith("/") or ".." in name:
                continue
            target = dest / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(z.read(m))
    return dest


def build_kernel():
    clang, lld = find_tool("clang"), find_tool("ld.lld")
    objdir = BUILD / "obj"
    objdir.mkdir(parents=True, exist_ok=True)
    srcdir = ROOT / "kernel" / "src"
    objs = []
    for src in sorted(list(srcdir.rglob("*.c")) + list(srcdir.rglob("*.S"))):
        obj = objdir / (src.relative_to(srcdir).as_posix().replace("/", "_") + ".o")
        cmd = [clang, *CFLAGS, f"-DAURORA_BUILD=\"{version()}\"", "-I", str(srcdir), "-c", str(src), "-o", str(obj)]
        print("CC", src.relative_to(ROOT).as_posix())
        subprocess.run(cmd, check=True)
        objs.append(str(obj))
    kernel = BUILD / "kernel.elf"
    cmd = [lld, "-m", "elf_x86_64", "-nostdlib", "-static", "-z", "max-page-size=0x1000",
           "--gc-sections", "-T", str(ROOT / "kernel" / "linker.ld"), *objs, "-o", str(kernel)]
    print("LD kernel.elf")
    subprocess.run(cmd, check=True)
    return kernel


def version():
    v = (ROOT / "VERSION").read_text().strip()
    n = os.environ.get("BUILD_NUMBER")
    return f"{v}-build{n}" if n else v


def limine_hdd_bin(limine):
    """Limine's BIOS hard-disk boot code (boot sector + stage 2), which the
    installer writes to the target disk. It ships as a C array in limine-bios-hdd.h."""
    text = (limine / "limine-bios-hdd.h").read_text()
    body = text[text.index("{") + 1:text.rindex("}")]
    data = bytes(int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]{2})", body))
    if len(data) < 1024:
        sys.exit("error: could not read limine-bios-hdd.h")
    return data


def build_assets():
    """Fonts, icons and wallpapers (tools/make_assets.py), cached until the script changes."""
    out = BUILD / "assets.bin"
    stamp = BUILD / "assets.stamp"
    script = ROOT / "tools" / "make_assets.py"
    key = sha256(script)
    if out.exists() and stamp.exists() and stamp.read_text() == key:
        print("ASSETS (cached)")
        return out
    print("ASSETS", out.name)
    subprocess.run([sys.executable, str(script), str(out)], check=True)
    stamp.write_text(key)
    return out


def make_iso(kernel, limine, iso_path, assets):
    import pycdlib

    files = {
        "/boot/kernel.elf": kernel.read_bytes(),
        "/boot/limine/limine.conf": (ROOT / "boot" / "limine.conf").read_bytes(),
        "/boot/limine/limine-bios.sys": (limine / "limine-bios.sys").read_bytes(),
        "/boot/limine/limine-bios-cd.bin": (limine / "limine-bios-cd.bin").read_bytes(),
        "/boot/limine/limine-uefi-cd.bin": (limine / "limine-uefi-cd.bin").read_bytes(),
        "/boot/limine/limine-bios-hdd.bin": limine_hdd_bin(limine),
        "/boot/limine/limine-installed.conf": (ROOT / "boot" / "limine-installed.conf").read_bytes(),
        "/boot/aurora/assets.bin": assets.read_bytes(),
        "/EFI/BOOT/BOOTX64.EFI": (limine / "BOOTX64.EFI").read_bytes(),
    }
    iso = pycdlib.PyCdlib()
    iso.new(interchange_level=3, rock_ridge="1.09", joliet=3,
            vol_ident="AURORAOS", app_ident_str="AuroraOS")

    def iso_name(part, is_file):
        n = part.upper().replace("-", "_")
        return n + ";1" if is_file else n

    made = set()
    for path, data in files.items():
        parts = path.strip("/").split("/")
        for i in range(1, len(parts)):
            d = "/" + "/".join(parts[:i])
            if d in made:
                continue
            iso.add_directory("/" + "/".join(iso_name(p, False) for p in parts[:i]),
                              rr_name=parts[i - 1], joliet_path=d)
            made.add(d)
        iso_path_str = "/" + "/".join(iso_name(p, i == len(parts) - 1) for i, p in enumerate(parts))
        iso.add_fp(io.BytesIO(data), len(data), iso_path_str, rr_name=parts[-1], joliet_path=path)

    # El Torito: BIOS (no emulation, boot info table) + UEFI (FAT image)
    iso.add_eltorito("/BOOT/LIMINE/LIMINE_BIOS_CD.BIN;1", bootcatfile="/BOOT/BOOT.CAT;1",
                     media_name="noemul", boot_load_size=4, boot_info_table=True)
    iso.add_eltorito("/BOOT/LIMINE/LIMINE_UEFI_CD.BIN;1", bootcatfile="/BOOT/BOOT.CAT;1",
                     media_name="noemul", efi=True)
    iso.write(str(iso_path))
    iso.close()
    # Pad the image: boot loaders read the disc in large aligned blocks, and a
    # block that runs past the end of the medium fails (xorriso pads for the
    # same reason). 1 MiB of zeros, rounded up to a 64 KiB boundary.
    size = iso_path.stat().st_size
    padded = ALIGN(size + (1 << 20), 1 << 16)
    with open(iso_path, "ab") as f:
        f.write(b"\0" * (padded - size))


def limine_bios_install(limine, iso_path):
    """Make the ISO also bootable from a USB stick / hard disk image in BIOS mode."""
    if os.name == "nt":
        tool = limine / "limine-tool-windows-x86" / "limine.exe"
    else:
        tool = BUILD / "limine-tool"
        if not tool.exists():
            cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
            if not cc:
                print("warning: no C compiler for the limine tool; skipping bios-install")
                return
            subprocess.run([cc, "-O2", "-std=c99", "-D_FILE_OFFSET_BITS=64",
                            str(limine / "limine.c"), "-o", str(tool)], check=True)
    # The ISO has no MBR partition table yet, so this only succeeds once one is
    # added; it is optional because CD/DVD boot (VirtualBox, QEMU) does not need it.
    r = subprocess.run([str(tool), "bios-install", str(iso_path)],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if r.returncode != 0:
        print("note: USB/hard-disk BIOS boot not installed (CD boot is unaffected)")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--clean", action="store_true")
    args = ap.parse_args()
    if args.clean:
        shutil.rmtree(BUILD, ignore_errors=True)
        shutil.rmtree(OUT, ignore_errors=True)
    BUILD.mkdir(exist_ok=True)
    OUT.mkdir(exist_ok=True)

    limine = fetch_limine()
    kernel = build_kernel()
    assets = build_assets()
    iso_path = OUT / f"AuroraOS-{version()}-amd64.iso"
    print("ISO", iso_path.name)
    make_iso(kernel, limine, iso_path, assets)
    limine_bios_install(limine, iso_path)
    digest = sha256(iso_path)
    (OUT / (iso_path.name + ".sha256")).write_text(f"{digest}  {iso_path.name}\n")
    print(f"\n{iso_path}\nSHA-256: {digest}\nSize: {iso_path.stat().st_size / 1e6:.1f} MB")


if __name__ == "__main__":
    main()
