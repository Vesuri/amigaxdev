#!/usr/bin/env python3
"""Check which host device and Amiga mode each joystick port gets on a native FS-UAE:
    scripts/test_fsuae_ports.py [FS-UAE]      (default $AMIGA_SHARE/fs-uae-arm/fs-uae)

joystick_port_N and joystick_port_N_mode (the launcher's JOY0/JOY1) choose a port's device
and mode, and with neither set the keyboard is never put in a port: keyboard-driven games
keep the cursor keys. Read from the emulator log: its input port summary (--log_input=4)
and the port modes the patch logs. Headless, installed ROMs, no game data; a
gamepad connected to the host may fill an unset joystick port, which the checks allow.
"""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
# FS-UAE's port names: FSEMU port 0 is Amiga port 1 (the joystick port).
NAMES = {0: 'Joystick Port 0', 1: 'Joystick Port 1'}


def stop(pid):
    """SIGTERM, then SIGKILL after 1 s: a headless emulator ignores SIGTERM."""
    for sig in (15, 9):
        try: os.kill(pid, sig)
        except ProcessLookupError: return
        for _ in range(4):
            try: os.kill(pid, 0)
            except ProcessLookupError: return
            time.sleep(.25)


def run(binary, joy, extra=''):
    """Launch with JOY0/JOY1 from joy; return ({amiga port: device name or None},
    {amiga port: mode}) as the log reports them once the ports are set up."""
    with tempfile.TemporaryDirectory(prefix='ports-smoke-', dir=ROOT / 'tmp') as temp:
        work = Path(temp)
        env = dict(os.environ, COMMON=str(ROOT / 'share/fsuae_common.sh'), FSUAE=str(binary),
                   AMIGA_SETUP='a1200-030', EXTRA_ARGS='--log_input=4 ' + extra, AMIGA_MONITOR='',
                   FSUAE_RUN='.run', FSUAE_LOG='.run/fsuae.log', DEBUG='0', NTSC='0')
        for n in (0, 1):
            env.pop(f'JOY{n}', None)
            if f'JOY{n}' in joy:
                env[f'JOY{n}'] = joy[f'JOY{n}']
        script = '. "$COMMON"\nWINDOW=none SOUND=0 WARP=1\nfsuae_launch\n'
        subprocess.run(['/bin/bash', '-c', script], cwd=work, env=env, check=True,
                       capture_output=True)
        pid = int((work / '.run/fsuae.pid').read_text().split()[0])
        try:
            log = work / '.run/fsuae/Cache/Logs/fs-uae.log.txt'
            for _ in range(150):
                text = log.read_text(errors='replace') if log.exists() else ''
                found = re.findall(r'\[INPUT\] Port modes: 0=(\d) 1=(\d)', text)
                # Autofill and its port summary follow the mode line, before sound starts.
                if found and 'init_sound' in text.split('Port modes:', 1)[1]:
                    modes = {0: int(found[-1][0]), 1: int(found[-1][1])}
                    devices = {}
                    for _, name, index, device in re.findall(
                            r'Input port\[(\d)\] \(([^)]*)\) <- (-?\d+) ?(.*)', text):
                        port = next(p for p, n in NAMES.items() if n == name)
                        devices[port] = device.strip() if int(index) >= 0 else None
                    return devices, modes
                try: os.kill(pid, 0)
                except ProcessLookupError:
                    raise RuntimeError('FS-UAE exited:\n' + (work / '.run/fsuae.log').read_text())
                time.sleep(.2)
            raise TimeoutError('no port modes in the log')
        finally:
            stop(pid)


def main():
    share = Path(os.environ.get('AMIGA_SHARE', Path.home() / '.local/share/amiga'))
    binary = (Path(sys.argv[1]) if len(sys.argv) > 1 else share / 'fs-uae-arm/fs-uae').resolve()
    (ROOT / 'tmp').mkdir(exist_ok=True)
    NONE, MOUSE, JOYSTICK = 0, 1, 2
    gamepad = lambda d: d not in ('Keyboard', 'Mouse')  # None or a host controller
    cases = [
        # Nothing set: the mouse in port 0, never the keyboard in port 1.
        ({}, '', lambda d: d == 'Mouse', gamepad, MOUSE, JOYSTICK),
        # The keyboard only when asked for.
        ({'JOY1': 'keyboard'}, '', lambda d: d == 'Mouse', lambda d: d == 'Keyboard', MOUSE, JOYSTICK),
        # No host device in either port (the host mouse moves no counters); the Amiga mouse
        # and joystick stay plugged in for monitor mouse and monitor input.
        ({'JOY0': 'none', 'JOY1': 'none'}, '', lambda d: d is None, lambda d: d is None, MOUSE, JOYSTICK),
        # FS-UAE's own spellings; _mode=nothing empties the Amiga port.
        ({}, '--joystick_port_0=mouse --joystick_port_1=nothing --joystick_port_1_mode=nothing',
         lambda d: d == 'Mouse', lambda d: d is None, MOUSE, NONE),
        # An explicit mode beside the device.
        ({}, '--joystick_port_1=keyboard --joystick_port_1_mode=mouse --joystick_port_0=none',
         lambda d: d is None, lambda d: d == 'Keyboard', MOUSE, MOUSE),
    ]
    for joy, extra, dev0, dev1, mode0, mode1 in cases:
        devices, modes = run(binary, joy, extra)
        label = ' '.join([f'{k}={v}' for k, v in joy.items()] + [extra]).strip() or 'defaults'
        assert dev0(devices.get(0)) and dev1(devices.get(1)), (label, devices)
        assert modes == {0: mode0, 1: mode1}, (label, modes)
        print('PASS', label, devices, modes)
    print('joystick port checks passed')


if __name__ == '__main__':
    main()
