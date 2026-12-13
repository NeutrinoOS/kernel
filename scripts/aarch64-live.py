#!/usr/bin/env python3
"""Build/run the development QEMU virt image, or check production EL0 paths."""
import argparse
import os
import re
from pathlib import Path
import shutil
import subprocess
import tempfile
import time
import tomllib
import zipfile

ROOT = Path(__file__).resolve().parent.parent
PACKAGES = (ROOT / os.environ.get("NEUTRINO_PACKAGES_ROOT", "../neutrino-packages")).resolve()
OUT = (ROOT / os.environ.get("OUT_DIR", "out-aarch64")).resolve()
KERNEL_BUILD = (ROOT / os.environ.get("BUILD_DIR", "build-aarch64-live")).resolve()


def run(*args):
    subprocess.run([str(arg) for arg in args], cwd=ROOT, check=True)


DEFAULT_PACKAGES = ("base-system", "coreutils", "system-tools", "text-tools")


def resolve_packages(requested=None, require_boot=True):
    if requested is None:
        selection = os.environ.get("NEUTRINO_LIVE_PACKAGES")
        requested = selection.split() if selection is not None else list(DEFAULT_PACKAGES)
    else:
        requested = [name for item in requested for name in item.split()]
    if not requested:
        raise SystemExit("Choose at least one package (PACKAGES must not be empty)")
    result = subprocess.run([str(PACKAGES / "resolve-package-deps.sh"), *requested],
                            cwd=ROOT, text=True, capture_output=True)
    if result.returncode:
        raise SystemExit(result.stderr.strip())
    names = result.stdout.split()
    if require_boot and "base-system" not in names:
        raise SystemExit("A bootable live image requires base-system; include it in PACKAGES")
    print("Requested packages: " + " ".join(requested), flush=True)
    print("Resolved packages:  " + " ".join(names), flush=True)
    return names


def build_packages(names, jobs):
    run("make", "-C", ROOT / "userspace", "ARCH=aarch64", "NEWLIB_JOBS=" + jobs, "newlib-sdk")
    for name in names:
        run("make", "-C", PACKAGES / name, "ARCH=aarch64", "BUILD_DIR=build-aarch64",
            "OUT_DIR=out-aarch64", "-j" + jobs, "package")
        archive = PACKAGES / name / "out-aarch64" / (name + ".zip")
        validate_archive(name, archive)


def validate_archive(name, archive):
    # Package recipes may still assume another CPU. Reject foreign ELF payloads
    # before putting them into a boot image, including libraries and modules.
    with zipfile.ZipFile(archive) as package:
        for entry in package.infolist():
            if entry.is_dir():
                continue
            with package.open(entry) as payload:
                header = payload.read(20)
            if header[:4] == b"\x7fELF" and (len(header) < 20 or header[4:6] != b"\x02\x01" or
                                            int.from_bytes(header[18:20], "little") != 183):
                raise SystemExit(f"{name}: {entry.filename} is not an AArch64 ELF; its package build needs target support")


def parse_resolution(value):
    match = re.fullmatch(r"([0-9]{1,5})[xX]([0-9]{1,5})", value.strip())
    if match is None or any(not 1 <= int(dimension) <= 16384 for dimension in match.groups()):
        raise argparse.ArgumentTypeError("resolution must be WIDTHxHEIGHT with dimensions from 1 to 16384")
    return "x".join(str(int(dimension)) for dimension in match.groups())


def limine_configuration(disk_root=False, resolution=None):
    mode = "" if resolution is None else "    resolution: " + parse_resolution(resolution) + "x32\n"
    return ("timeout: 0\n\n/Neutrino ARM64 development\n"
            "    protocol: limine\n    path: boot():/boot/kernel.elf\n" + mode
            + ("    cmdline: ROOT=AHCI_0\n" if disk_root else
               "    module_path: boot():/boot/rootfs.img\n    module_cmdline: rootfs\n"))


def build(check, disk_root=False, preserve_root=False, requested_packages=None, resolution=None):
    cpu_count()  # Validate before building or replacing any images.
    boot_config = limine_configuration(disk_root, resolution)
    jobs = str(min(os.cpu_count() or 1, 8))
    names = resolve_packages(requested_packages) if not preserve_root else None
    OUT.mkdir(exist_ok=True)
    if preserve_root and not (OUT / "rootfs-disk.img").is_file():
        raise SystemExit("Build the initial disk with make arm64-disk first")
    if not (ROOT / "limine/BOOTAA64.EFI").is_file():
        run("make", "limine")
    manifest = tomllib.loads((PACKAGES / "neutrino-kernel/package/manifest.toml").read_text())
    version = manifest["neutrino-kernel"]["version"]
    # Keep the production-complete gate closed. This explicit development
    # image is tested on QEMU virt, not a claim of arbitrary board support.
    run("make", "ARCH=aarch64", "ARCH_PORT_COMPLETE=1", "BUILD_DIR=" + str(KERNEL_BUILD),
        "OUT_DIR=" + str(OUT), "BUILTIN_DRIVER_CPP=" + str(PACKAGES / "e1000e/src/e1000e.cpp"), "KERNEL_VERSION=" + version, "-j" + jobs, "all")
    if not preserve_root:
        build_packages(names, jobs)
    if check:
        run("aarch64-linux-gnu-g++", "-std=c++20", "-O2", "-ffreestanding", "-fno-builtin",
            "-fno-stack-protector", "-mno-outline-atomics", "-fno-exceptions", "-fno-rtti",
            "-nostdlib", "-fPIE", "-pie", "-Wl,--no-dynamic-linker,-z,max-page-size=4096",
            "-I" + str(PACKAGES / "userspace-support/crt"), "-I" + str(ROOT / "shared/include"),
            ROOT / "tests/aarch64/userspace.cpp", PACKAGES / "userspace-support/crt/aarch64.S",
            PACKAGES / "userspace-support/libc/string.cpp",
            "-o", OUT / "arm64-smoke.elf")
    suffix = ("-disk" if disk_root else "") + ("-check" if check else "")
    rootfs = OUT / ("rootfs" + suffix + ".img")
    iso = OUT / ("neutrino" + suffix + ".iso")
    with tempfile.TemporaryDirectory(prefix="live-stage-", dir=OUT) as temporary:
        stage = Path(temporary)
        if not preserve_root:
            root = stage / "root"
            run(PACKAGES / "install-packages-root.sh", root,
                *[PACKAGES / name / "out-aarch64" / (name + ".zip") for name in names])
            (root / "system").mkdir(exist_ok=True)
            # Same explicit empty v4 first-boot credential store as the x86 live
            # medium. Runtime writes use the RAM overlay and vanish on reboot.
            (root / "system/users.ntd").write_bytes(bytes.fromhex(
                "55 44 54 4e 04 00 80 00 00 00 00 00 01 00 00 00 "
                "00 00 00 00 01 00 00 00 00 00 00 00 00 00 00 00"))
            if check:
                shutil.copyfile(OUT / "arm64-smoke.elf", root / "binary/arm64-smoke.elf")
                (root / "KERNEL.CFG").write_text("KERNEL.INIT_TASK: @sys/binary/arm64-smoke.elf\n")
            with rootfs.open("wb") as image:
                image.truncate(64 * 1024 * 1024)
            run("mkfs.fat", "-F", "32", rootfs)
            run("mcopy", "-s", "-i", rootfs, *sorted(root.iterdir()), "::/")
        cd = stage / "iso"
        (cd / "boot").mkdir(parents=True)
        (cd / "EFI/BOOT").mkdir(parents=True)
        shutil.copyfile(OUT / "kernel.elf", cd / "boot/kernel.elf")
        if not disk_root:
            shutil.copyfile(rootfs, cd / "boot/rootfs.img")
        shutil.copyfile(ROOT / "limine/BOOTAA64.EFI", cd / "EFI/BOOT/BOOTAA64.EFI")
        (cd / "limine.conf").write_text(boot_config)
        run("xorriso", "-as", "mkisofs", "-R", "-r", "-J", "--efi-boot", "limine-uefi-cd.bin",
            "-efi-boot-part", "--efi-boot-image", "--protective-msdos-label", "-o", iso, cd,
            "-graft-points", "limine-uefi-cd.bin=" + str(ROOT / "limine/limine-uefi-cd.bin"))
    return iso, rootfs if disk_root else None


def cpu_count():
    value = os.environ.get("CPUS", "4")
    if not value.isdecimal() or not 1 <= int(value) <= 16:
        raise SystemExit("CPUS must be an integer from 1 to 16")
    return int(value)


def qemu_args(iso, disk=None):
    firmware = os.environ.get("AARCH64_UEFI", "/usr/share/edk2/aarch64/QEMU_EFI.fd")
    if not Path(firmware).is_file():
        raise SystemExit("Set AARCH64_UEFI to an AArch64 QEMU UEFI firmware image")
    # Neoverse N2 exposes RNDR for the existing secure-entropy platform hook.
    # Keep SVE disabled until its register state is supported by context switches.
    arguments = [os.environ.get("QEMU_AARCH64", "qemu-system-aarch64"),
            "-machine", "virt,gic-version=3", "-cpu",
            os.environ.get("AARCH64_CPU", "neoverse-n2,sve=off"), "-m", "1G", "-smp", str(cpu_count()),
            "-bios", firmware, "-device", "ramfb", "-device", "qemu-xhci", "-device", "usb-kbd",
            "-netdev", "user,id=net0", "-device",
            "e1000e,netdev=net0,mac=" + os.environ.get("QEMU_NET_MAC", "52:54:00:12:34:56"),
            "-no-reboot", "-cdrom", str(iso)]
    if disk is not None:
        arguments += ["-device", "ich9-ahci,id=ahci0", "-drive",
                      "file=" + str(disk) + ",format=raw,if=none,id=rootdisk",
                      "-device", "ide-hd,drive=rootdisk,bus=ahci0.0"]
    return arguments


def check_image(iso, disk=None):
    log = OUT / "userspace-check.log"
    with log.open("w") as output:
        process = subprocess.Popen(qemu_args(iso, disk) + ["-display", "none", "-monitor", "none",
                                                   "-serial", "stdio"], stdout=output, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + 60
            while process.poll() is None and time.monotonic() < deadline:
                text = log.read_text(errors="replace")
                if "ARM64 userspace: all checks passed" in text:
                    expected = cpu_count()
                    if f"SMP: {expected}/{expected} CPUs online" not in text:
                        raise SystemExit("ARM64 SMP topology check failed; see " + str(log))
                    print(text[text.index("ARM64 userspace: entered EL0"):], flush=True)
                    if disk is not None:
                        # QEMU must release the image before host-side verification.
                        process.terminate()
                        process.wait(timeout=5)
                        content = subprocess.check_output(
                            ["mtype", "-i", str(disk), "::/arm64-persistent.txt"])
                        if content != b"ARM64 persistent root verified":
                            raise SystemExit("Persistent disk marker mismatch")
                        print("ARM64 persistent disk: host verified saved contents", flush=True)
                    return
                if "ARM64 userspace FAIL" in text or "[ERROR] AArch64 exception" in text:
                    break
                time.sleep(0.1)
            raise SystemExit("ARM64 userspace check failed; see " + str(log))
        finally:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_true")
    mode.add_argument("--run", action="store_true")
    mode.add_argument("--packages-only", action="store_true", help="build selected packages and dependencies without an image")
    parser.add_argument("--packages", nargs="+", metavar="PACKAGE", help="package roots; manifest dependencies are included")
    parser.add_argument("--disk-root", action="store_true", help="boot the generated writable AHCI root image")
    parser.add_argument("--reuse-image", action="store_true", help="run existing images without rebuilding or resetting disk contents")
    parser.add_argument("--refresh-kernel", action="store_true", help="rebuild the disk boot kernel while preserving the existing root disk")
    parser.add_argument("--resolution", type=parse_resolution, default=os.environ.get("AARCH64_RESOLUTION"),
                        metavar="WIDTHxHEIGHT", help="request a UEFI framebuffer mode in the generated boot image")
    options = parser.parse_args()
    if options.resolution is not None and (options.reuse_image or options.packages_only):
        parser.error("--resolution requires rebuilding the boot image; omit --reuse-image/--packages-only")
    if os.environ.get("NEUTRINO_RELEASE", "0") != "0":
        parser.error("ARM64 release image/package builds are not supported by this development workflow yet")
    if options.packages_only:
        if options.disk_root or options.refresh_kernel or options.reuse_image:
            parser.error("--packages-only cannot be combined with disk/image options")
        build_packages(resolve_packages(options.packages, require_boot=False), str(min(os.cpu_count() or 1, 8)))
        raise SystemExit(0)
    if (options.packages is not None or "NEUTRINO_LIVE_PACKAGES" in os.environ) and (options.refresh_kernel or options.reuse_image):
        parser.error("package selection requires an image build, not --refresh-kernel/--reuse-image")
    if options.refresh_kernel and (not options.disk_root or options.check or options.reuse_image):
        parser.error("--refresh-kernel requires --disk-root and cannot be combined with --check/--reuse-image")
    if options.reuse_image:
        if not options.run:
            parser.error("--reuse-image requires --run")
        image = OUT / ("neutrino-disk.iso" if options.disk_root else "neutrino.iso")
        disk = OUT / "rootfs-disk.img" if options.disk_root else None
        if not image.is_file() or (disk is not None and not disk.is_file()):
            parser.error("build the requested image first")
    else:
        image, disk = build(options.check, options.disk_root, options.refresh_kernel, options.packages, options.resolution)
    print("ARM64 image: " + str(image), flush=True)
    if options.check:
        check_image(image, disk)
    elif options.run:
        run(*qemu_args(image, disk), "-serial", "stdio")
