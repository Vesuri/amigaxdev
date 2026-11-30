#!/usr/bin/env python3
"""Check launcher arguments without starting an emulator or reading game/ROM bytes."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
COMMON = ROOT / "share/fsuae_common.sh"


class Setups(unittest.TestCase):
    def setUp(self):
        (ROOT / "tmp").mkdir(exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(prefix="setup-test-", dir=ROOT / "tmp")
        self.addCleanup(self.temp.cleanup)
        self.work = Path(self.temp.name)
        self.stub = self.work / "fake emulator"
        self.stub.write_text('#!/bin/bash\nprintf "%s\\n" "$@"\n')
        self.stub.chmod(0o755)

    def run_launcher(self, setup="", mode="exec", extra="", common=COMMON, before="", monitor=""):
        env = {key: os.environ[key] for key in ("HOME", "PATH")}
        env.update(COMMON=str(common), FSUAE=str(self.stub), AMIGA_SETUP=setup,
                   AMIGA_SHARE=str(self.work / "shared files"), EXTRA_ARGS=extra)
        if monitor is not None:
            env["AMIGA_MONITOR"] = monitor
        script = '''set -eu
. "$COMMON"
AMIGA_MODEL=A4000 CPU=68040-NOMMU CHIP_KB=8192 FAST_KB=2048 SLOW_KB=1024
KICKSTART="wrong ROM"
fsuae_options || exit 1
''' + before + '\n'
        args = (' --amiga_model=A4000 --cpu=68040-NOMMU --chip_memory=8192'
                ' --uae_mmu_model=0 --uae_fpu_model=0 --jit_compiler=1'
                ' --uae_cpu_frequency=1 --uae_cpu_speed=max --uae_chipset=aga'
                ' --uae_cpu_data_cache=false --uae_uaeboard=min'
                ' --kickstart_file=wrong --hard_drive_0="game drive"')
        if mode == "exec":
            script += 'fsuae_exec' + args
        else:
            script += 'fsuae_launch' + args + ' >/dev/null\nwait "$FSUAE_PID"\ncat "$FSUAE_RUN/fsuae.log"'
        return subprocess.run(["/bin/bash", "-c", script], cwd=self.work, env=env,
                              text=True, capture_output=True)

    def effective(self, result):
        self.assertEqual(result.returncode, 0, result.stderr)
        values = {}
        for line in result.stdout.splitlines():
            key, sep, value = line.partition("=")
            self.assertTrue(sep, line)
            key = key.removeprefix("--")
            self.assertNotIn(key, values, 'duplicate option reached emulator: ' + key)
            values[key] = value
        return values

    def test_presets_both_launch_paths(self):
        cases = [
            ("a500", "A500", "68000", 512, 0, 512, 0, 0, 7093790),
            ("a500-1.5m", "A500", "68000", 512, 0, 1536, 0, 0, 7093790),
            ("a500+", "A500+", "68000", 1024, 0, 0, 0, 0, 7093790),
            ("a500-020", "A500", "68020", 512, 8192, 0, 0, 0, 14187580),
            ("a500+-020", "A500+", "68020", 1024, 8192, 0, 0, 0, 14187580),
            ("a3000", "A3000", "68030", 2048, 8192, 0, 68030, 68882, 25000000),
            ("a3000-50", "A3000", "68030", 2048, 8192, 0, 68030, 0, 50000000),
            ("a1200", "A1200", "68EC020", 2048, 0, 0, 0, 0, 14187580),
            ("a1200-4m", "A1200", "68EC020", 2048, 4096, 0, 0, 0, 14187580),
            ("a1200-fast", "A1200", "68EC020", 2048, 8192, 0, 0, 0, 14187580),
            ("a1200-030", "A1200", "68030", 2048, 8192, 0, 68030, 0, 50000000),
            ("a1200-040", "A1200", "68040", 2048, 0, 0, 68040, 68040, 25000000),
            ("a1200-060", "A1200", "68060", 2048, 8192, 0, 68060, 68060, 50000000),
        ]
        keys = ("amiga_model", "cpu", "chip_memory", "fast_memory", "slow_memory",
                "uae_mmu_model", "uae_fpu_model", "uae_cpu_frequency")
        exact_keys = ("uae_cpu_cycle_exact", "uae_cpu_memory_cycle_exact",
                      "uae_blitter_cycle_exact")
        for case in cases:
            for mode in ("exec", "launch"):
                with self.subTest(setup=case[0], mode=mode):
                    result = self.run_launcher(case[0], mode)
                    values = self.effective(result)
                    if mode == "exec":  # the pid to renice: exec keeps the shell's
                        self.assertRegex(result.stderr, r"(?m)^fs-uae pid \d+$")
                    self.assertEqual([values[k] for k in keys], list(map(str, case[1:])))
                    # Every setup but the 060 is cycle-exact: CPU, memory and blitter.
                    exact = "false" if case[0] == "a1200-060" else "true"
                    self.assertEqual([values[k] for k in exact_keys], [exact] * 3)
                    z3 = "32768" if case[0] == "a1200-040" else "0"
                    self.assertEqual(values["zorro_iii_memory"], z3)
                    self.assertEqual(values["hard_drive_0"], "game drive")
                    self.assertEqual(values["jit_compiler"], "0")
                    self.assertEqual(values["uae_cachesize"], "0")  # JIT cache, not CPU cache
                    self.assertEqual(values["uae_cpu_compatible"], "true")
                    data_cache = case[0] in ("a3000", "a3000-50", "a1200-030", "a1200-040", "a1200-060")
                    self.assertEqual(values["uae_cpu_data_cache"], str(data_cache).lower())
                    self.assertEqual(values["uae_uaeboard"], "full+indirect" if data_cache else "min")
                    rom = "kick40068.A1200" if case[0].startswith("a1200") else "kick40063.A600"
                    self.assertEqual(values["kickstart_file"], str(self.work / "shared files/Kickstarts" / rom))

    def test_a3000_ecs_and_rom_override(self):
        for mode in ("exec", "launch"):
            values = self.effective(self.run_launcher("a3000", mode,
                before='KICKSTART_A3000="custom A3000 ROM"'))
            self.assertEqual(values["uae_chipset"], "ecs")
            self.assertEqual(values["kickstart_file"], "custom A3000 ROM")
            for key in ("zorro_iii_memory", "uae_mbresmem_size", "uae_a3000mem_size"):
                self.assertEqual(values[key], "0")

    def test_extra_args_override_preset(self):
        values = self.effective(self.run_launcher("a1200-fast", extra="--fast_memory=4096"))
        self.assertEqual(values["fast_memory"], "4096")

    def test_explicit_cache_override(self):
        for mode in ("exec", "launch"):
            values = self.effective(self.run_launcher("a1200-040", mode,
                extra="--uae_cpu_data_cache=false"))
            self.assertEqual(values["uae_cpu_data_cache"], "false")

    def test_nommu_and_raw_memory_overrides(self):
        for mode in ("exec", "launch"):
            values = self.effective(self.run_launcher("a1200-040", mode,
                extra="--cpu=68040-NOMMU --uae_z3mem_size=32 --uae_cpu_data_cache=false"))
            self.assertEqual(values["uae_mmu_model"], "0")
            self.assertEqual(values["uae_z3mem_size"], "32")
            self.assertNotIn("zorro_iii_memory", values)
            self.assertEqual(values["uae_cpu_frequency"], "25000000")
            self.assertEqual(values["uae_cpu_data_cache"], "false")
            values = self.effective(self.run_launcher("a1200-040", mode,
                extra="--zorro_iii_memory=32768 --uae_z3mem_size=16 --uae_mmu_model=0"))
            self.assertEqual(values["zorro_iii_memory"], "32768")
            self.assertNotIn("uae_z3mem_size", values)
            self.assertEqual(values["uae_mmu_model"], "0")

    def test_reapply_after_project_changes(self):
        values = self.effective(self.run_launcher("a1200-060", before="CPU=68000 FAST_KB=0"))
        self.assertEqual(values["cpu"], "68060")
        self.assertEqual(values["fast_memory"], "8192")

    def test_cpu_variant_and_timing_aliases(self):
        for mode in ('exec', 'launch'):
            values = self.effective(self.run_launcher('a1200-040', mode,
                extra='--cpu=68EC030 --uae_ntsc=true'))
            self.assertEqual(values['uae_mmu_model'], '0')
            self.assertEqual(values['uae_fpu_model'], '0')
            self.assertEqual(values['ntsc_mode'], '1')
            self.assertEqual(values['uae_ntsc'], 'true')
            self.assertEqual(values['uae_cpu_frequency'], '25000000')

    def test_cpu_override_mmu_in_either_order(self):
        for mode in ('exec', 'launch'):
            for extra in ('--uae_mmu_model=0 --cpu=68030', '--cpu=68030 --uae_mmu_model=0'):
                values = self.effective(self.run_launcher('a1200-030', mode, extra=extra))
                self.assertEqual((values['cpu'], values['uae_mmu_model'], values['uae_fpu_model']),
                                 ('68030', '0', '0'), extra)
            # FS-UAE ignores case and punctuation in CPU names; so does the launcher.
            values = self.effective(self.run_launcher('a1200-040', mode, extra='--cpu=68040nommu'))
            self.assertEqual((values['uae_mmu_model'], values['uae_fpu_model']), ('0', '68040'))

    def test_window_title(self):
        # The work directory is tmp/setup-test-* in this checkout, which names the project.
        for mode in ('exec', 'launch'):
            title = self.effective(self.run_launcher('a1200', mode))['title']
            self.assertEqual(title, f'{ROOT.name} · {{machine}}')
            values = self.effective(self.run_launcher('a1200', mode, before='DEBUG=1 DEBUG_PORT=2999'))
            self.assertEqual(values['title'], f'{ROOT.name} · {{machine}} · gdb 2999')
            values = self.effective(self.run_launcher('a1200', mode, before='FSUAE_TITLE="my run"'))
            self.assertEqual(values['title'], 'my run')
            values = self.effective(self.run_launcher('a1200', mode, extra='--title=override'))
            self.assertEqual(values['title'], 'override')

    def test_unsupported_cpu_never_launches(self):
        for mode in ('exec', 'launch'):
            result = self.run_launcher('a1200-030', mode, extra='--cpu=68030-NOMMU --uae_mmu_model=0')
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("Unsupported CPU '68030-NOMMU'", result.stderr)
            self.assertIn('68EC030', result.stderr)
            self.assertEqual(result.stdout, '')
            self.assertFalse((self.work / '.run/fsuae.pid').exists())

    def test_jit_pair_and_unsupported_build(self):
        for mode in ('exec', 'launch'):
            values = self.effective(self.run_launcher('a1200-040', mode,
                extra='--jit_compiler=1'))
            self.assertEqual(values['uae_cachesize'], '8192')
            values = self.effective(self.run_launcher('a1200-040', mode,
                extra='--uae_cachesize=4096'))
            self.assertEqual(values['jit_compiler'], '1')
        (self.work / 'source-revision.txt').write_text('arm64; JIT disabled\n')
        for mode in ('exec', 'launch'):
            result = self.run_launcher('a1200-040', mode, extra='--jit_compiler=1')
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('JIT disabled', result.stderr)

    def test_ntsc_clock(self):
        values = self.effective(self.run_launcher("a1200", before="NTSC=1\nfsuae_options"))
        self.assertEqual(values["uae_cpu_frequency"], "14318180")
        self.assertEqual(values["ntsc_mode"], "1")

    def test_exports_and_cached_options(self):
        before = '''/bin/bash -c 'test "$AMIGA_MODEL/$CPU/$CHIP_KB/$FAST_KB/$SLOW_KB/$Z3_KB" = A1200/68040/2048/0/0/32768' || exit 2
AMIGA_SETUP=typo
'''
        result = self.run_launcher("a1200-040", before=before)
        self.assertEqual(result.returncode, 1)
        self.assertIn("Unknown AMIGA_SETUP", result.stderr)
        self.assertFalse((self.work / ".run/fsuae.pid").exists())

    def test_bad_name_never_launches(self):
        result = self.run_launcher("typo")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Unknown AMIGA_SETUP", result.stderr)
        self.assertEqual(result.stdout, "")
        self.assertFalse((self.work / ".run/fsuae.pid").exists())

    def test_no_preset_keeps_legacy_precedence(self):
        values = self.effective(self.run_launcher())
        self.assertEqual(values["amiga_model"], "A4000")
        self.assertEqual(values["uae_mmu_model"], "0")
        self.assertEqual(values["kickstart_file"], "wrong")

    def test_monitor_both_launch_paths_and_default(self):
        for mode in ("exec", "launch"):
            for monitor in (None, "left", "right", "primary"):
                with self.subTest(mode=mode, monitor=monitor):
                    values = self.effective(self.run_launcher(
                        mode=mode, monitor=monitor,
                        before='DEBUG=1\nfsuae_monitor_coordinates() { echo "-1880 40"; }'))
                    self.assertEqual(values["window_x"], "-1880")
                    self.assertEqual(values["window_y"], "40")

    def test_monitor_overrides_and_headless(self):
        stub = 'fsuae_monitor_coordinates() { echo "-1880 40"; }'
        values = self.effective(self.run_launcher(monitor="left", before=stub,
                                extra="--window_x=123 --window_y=456"))
        self.assertEqual(values["window_x"], "123")
        self.assertEqual(values["window_y"], "456")
        for monitor in (None, "left", ""):
            values = self.effective(self.run_launcher(monitor=monitor,
                extra="--video_driver=null",
                before='DEBUG=1\nfsuae_monitor_coordinates() { echo unexpected >&2; return 1; }'))
            self.assertNotIn("window_x", values)

    def test_monitor_failure_and_single_display(self):
        failure = 'DEBUG=1\nfsuae_monitor_coordinates() { return 1; }'
        self.assertEqual(self.run_launcher(monitor="left", before=failure).returncode, 1)
        values = self.effective(self.run_launcher(monitor=None, before=failure))
        self.assertNotIn("window_x", values)
        values = self.effective(self.run_launcher(monitor=None,
                                before='DEBUG=1\nfsuae_monitor_coordinates() { return 0; }'))
        self.assertNotIn("window_x", values)
        result = self.run_launcher(monitor="typo")
        self.assertEqual(result.returncode, 1)
        self.assertIn("Unknown AMIGA_MONITOR", result.stderr)

    def test_monitor_default_only_for_debug_runs(self):
        stub = 'fsuae_monitor_coordinates() { echo "-1880 40"; }'
        for mode in ("exec", "launch"):
            for flags, extra, placed in (
                ("", "", False),
                ("DEBUG=0 WARP=0 FSUAE_QUIET=0", "", False),
                ("DEBUG=1", "", True),
                ("WARP=1", "", True),
                ("FSUAE_QUIET=1", "", True),
                ("", "--warp_mode=1", True),
            ):
                with self.subTest(mode=mode, flags=flags, extra=extra):
                    values = self.effective(self.run_launcher(
                        mode=mode, monitor=None, extra=extra, before=flags + '\n' + stub))
                    self.assertEqual("window_x" in values, placed)
            values = self.effective(self.run_launcher(
                mode=mode, monitor="", before="DEBUG=1\n" + stub))
            self.assertNotIn("window_x", values)

    def test_fsemu_window_environment(self):
        self.stub.write_text('#!/bin/bash\nprintf "%s\\n" "$@"\n'
            'printf "env_x=%s\\nenv_y=%s\\nenv_w=%s\\nenv_h=%s\\n" '
            '"${FSEMU_WINDOW_X-}" "${FSEMU_WINDOW_Y-}" '
            '"${FSEMU_WINDOW_W-}" "${FSEMU_WINDOW_H-}"\n')
        for mode in ("exec", "launch"):
            values = self.effective(self.run_launcher(mode=mode, monitor="left",
                before='fsuae_monitor_coordinates() { echo "-1880 40"; }',
                extra='--window_x=-1700 --window_width=760 --window_height=600'))
            self.assertEqual([values[k] for k in ('env_x', 'env_y', 'env_w', 'env_h')],
                             ['-1700', '40', '760', '600'])
            values = self.effective(self.run_launcher(mode=mode, monitor=None))
            self.assertEqual(values['env_x'], '')


class EnvPath(unittest.TestCase):
    def test_native_fsuae_on_path_and_x86_64_off(self):
        (ROOT / "tmp").mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="env-test-", dir=ROOT / "tmp") as temp:
            prefix = Path(temp) / "local prefix"
            x86 = prefix / "fs-uae"
            arm = prefix / "share/amiga/fs-uae-arm"
            for d in (x86, arm):
                d.mkdir(parents=True)
                (d / "fs-uae").write_text("#!/bin/sh\n")
                (d / "fs-uae").chmod(0o755)
            path = f"/usr/bin:{x86}:/bin:{x86}"
            for shell in ("/bin/bash", "/bin/sh", "/bin/zsh"):
                out = subprocess.run(
                    [shell, "-c", '. "$1" 2>/dev/null; command -v fs-uae; printf "%s\\n" "$PATH"',
                     "env", str(ROOT / "share/env.sh")],
                    env={"HOME": os.environ["HOME"], "PATH": path, "AMIGA_PREFIX": str(prefix)},
                    capture_output=True, text=True, check=True).stdout.splitlines()
                self.assertEqual(out[0], str(arm / "fs-uae"), shell)
                entries = out[1].split(":")
                self.assertNotIn(str(x86), entries, shell)
                self.assertEqual(entries.count(str(arm)), 1, shell)
                self.assertIn("/usr/bin", entries, shell)
                self.assertIn("/bin", entries, shell)


if __name__ == "__main__":
    unittest.main()
