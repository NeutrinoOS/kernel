"""Build-interface checks that do not invoke compilers or alter build images."""
import importlib.util
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("arm_live", ROOT / "scripts/aarch64-live.py")
arm_live = importlib.util.module_from_spec(spec)
spec.loader.exec_module(arm_live)


class InterfaceTests(unittest.TestCase):
    def make(self, *arguments):
        env = os.environ.copy()
        for name in ("MAKEFLAGS", "MFLAGS", "MAKEOVERRIDES", "TARGET", "ARCH", "PACKAGES", "LIVE_PACKAGES", "RESOLUTION", "AARCH64_RESOLUTION", "CPUS"):
            env.pop(name, None)
        return subprocess.run(["make", "--no-print-directory", *arguments], cwd=ROOT,
                              env=env, text=True, capture_output=True)

    def test_bare_make_shows_help(self):
        result = self.make()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("make live", result.stdout)
        self.assertNotIn("[C++]", result.stdout)

    def test_target_and_package_aliases_resolve_dependencies(self):
        for target in ("x86_64", "arm64", "aarch64"):
            result = self.make("show-config", "TARGET=" + target, "PACKAGES=coreutils text-tools")
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("base-system coreutils text-tools", result.stdout)
            self.assertIn("aarch64" if target != "x86_64" else "x86_64", result.stdout)
        legacy = self.make("show-config", "ARCH=aarch64", "LIVE_PACKAGES=coreutils")
        self.assertEqual(legacy.returncode, 0, legacy.stderr)
        self.assertIn("base-system coreutils", legacy.stdout)

    def test_conflicting_selections_fail(self):
        for arguments in (("TARGET=arm64", "ARCH=x86_64"),
                          ("PACKAGES=coreutils", "LIVE_PACKAGES=text-tools")):
            result = self.make("show-config", *arguments)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("conflicts", result.stderr)

    def test_invalid_package_fails_before_build(self):
        result = self.make("live", "TARGET=arm64", "PACKAGES=package-that-does-not-exist")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("manifest not found", result.stderr)
        self.assertNotIn("[C++]", result.stdout)

    def test_module_loads_follow_package_selection(self):
        with tempfile.TemporaryDirectory() as temporary:
            loads = Path(temporary) / "modules/loads.txt"
            result = self.make(str(loads), "OUT_DIR=" + temporary, "PACKAGES=coreutils")
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(loads.read_text(), "")
            # Reuse the directory: selection changes must invalidate the list.
            result = self.make(str(loads), "OUT_DIR=" + temporary, "PACKAGES=e1000e")
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(loads.read_text(), "e1000e.ko\n")

    def test_arm_live_cpu_has_rng_profile_and_supports_override(self):
        with tempfile.TemporaryDirectory() as temporary:
            firmware = Path(temporary) / "firmware.fd"
            firmware.touch()
            with patch.dict(os.environ, {"AARCH64_UEFI": str(firmware)}):
                os.environ.pop("AARCH64_CPU", None)
                args = arm_live.qemu_args(Path("test.iso"))
                self.assertEqual(args[args.index("-cpu") + 1], "neoverse-n2,sve=off")
                self.assertNotIn("-seed", args)
                os.environ["AARCH64_CPU"] = "cortex-a72"
                args = arm_live.qemu_args(Path("test.iso"))
                self.assertEqual(args[args.index("-cpu") + 1], "cortex-a72")

    def test_arm_cpu_count(self):
        with patch.dict(os.environ, {}, clear=False):
            os.environ.pop("CPUS", None)
            self.assertEqual(arm_live.cpu_count(), 4)
            for count in ("1", "2", "4", "16"):
                os.environ["CPUS"] = count
                self.assertEqual(arm_live.cpu_count(), int(count))
            for count in ("0", "17", "-1", "four", "2,sockets=2"):
                os.environ["CPUS"] = count
                with self.assertRaisesRegex(SystemExit, "CPUS"):
                    arm_live.cpu_count()

    def test_shared_qemu_cpu_count(self):
        for target in ("x86_64", "arm64"):
            result = self.make("show-config", "TARGET=" + target, "CPUS=8", "PACKAGES=base-system")
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("QEMU CPUs:              8", result.stdout)
            for value in ("0", "17", "-1", "four", "2 4", "%"):
                result = self.make("show-config", "TARGET=" + target, "CPUS=" + value)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("CPUS must be an integer from 1 to 16", result.stderr)
        with tempfile.TemporaryDirectory() as temporary:
            probe = Path(temporary) / "cpus.mk"
            probe.write_text("include Makefile\n$(info CPU_ARGS=$(QEMU_BASE_ARGS))\n"
                             "cpu-probe:\n\t@python3 -c \"import os; print('EXPORTED_CPUS=' + os.environ['CPUS'])\"\n")
            for target in ("x86_64", "arm64"):
                result = self.make("-f", str(probe), "cpu-probe", "TARGET=" + target, "CPUS=8")
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(result.stdout.count("-smp 8"), 1)
                self.assertIn("EXPORTED_CPUS=8", result.stdout)
            firmware = Path(temporary) / "firmware.fd"
            firmware.touch()
            with patch.dict(os.environ, {"CPUS": "8", "AARCH64_UEFI": str(firmware)}):
                args = arm_live.qemu_args(Path("test.iso"))
                self.assertEqual(args[args.index("-smp") + 1], "8")

    def test_arm_resolution_configuration(self):
        self.assertEqual(arm_live.parse_resolution("01024X0768"), "1024x768")
        for disk in (False, True):
            config = arm_live.limine_configuration(disk, "1024x768")
            self.assertIn("    resolution: 1024x768x32\n", config)
            self.assertEqual(config.count("resolution:"), 1)
            self.assertEqual("ROOT=AHCI_0" in config, disk)
            self.assertEqual("module_path:" in config, not disk)
            self.assertNotIn("resolution:", arm_live.limine_configuration(disk))

    def test_invalid_resolution_fails_before_build(self):
        for value in ("0x768", "1024x0", "16385x768", "fullhd", "1024x768x32"):
            result = self.make("live", "TARGET=arm64", "PACKAGES=coreutils", "RESOLUTION=" + value)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("resolution must be WIDTHxHEIGHT", result.stderr)
            self.assertNotIn("[C++]", result.stdout)
        x86 = self.make("show-config", "TARGET=x86_64", "RESOLUTION=1024x768")
        self.assertNotEqual(x86.returncode, 0)
        self.assertIn("RESOLUTION currently applies", x86.stderr)
        for mode in ("--reuse-image", "--packages-only"):
            result = subprocess.run([sys.executable, str(ROOT / "scripts/aarch64-live.py"),
                                     mode, "--resolution", "1024x768"], capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("requires rebuilding the boot image", result.stderr)

    def test_arm_payload_validation(self):
        with tempfile.TemporaryDirectory() as temporary:
            archive = Path(temporary) / "test.zip"
            for machine in (183, 62):
                header = bytearray(20)
                header[:6] = b"\x7fELF\x02\x01"
                header[18:20] = machine.to_bytes(2, "little")
                with zipfile.ZipFile(archive, "w") as payload:
                    payload.writestr("binary/program.elf", header)
                if machine == 183:
                    arm_live.validate_archive("test", archive)
                else:
                    with self.assertRaisesRegex(SystemExit, "not an AArch64 ELF"):
                        arm_live.validate_archive("test", archive)


if __name__ == "__main__":
    unittest.main()
