#!/usr/bin/env python3
"""Exercise the shipped root supervisor's shutdown branch without root or PMIC."""
import os
import re
import signal
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
SCRIPT = ROOT / 'utils/m6-native/m6-gabagool.sh'
PLAYER = ROOT / 'firmware/target/hosted/fiio/fiio_m6/system-fiio-m6.c'


class ShutdownTest(unittest.TestCase):
    def run_case(self, code, umount_fail=False, backend_fail=False, latch_present=False,
                 smoke=False):
        source = SCRIPT.read_text()
        hold = re.findall(r'(?m)^m6_hold\(\).*\n', source)
        function = re.findall(r'(?ms)^m6_power_request\(\)\n\{\n.*?^\}\n', source)
        guard = re.findall(r'(?m)^if \[ -e "\$POWER_LATCH" \]; then.*\n', source)
        smoke_guard = re.findall(r'(?m)^if \[ -e "\$SMOKE_HOLD" \]; then.*\n', source)
        self.assertEqual((len(hold), len(function), len(guard)), (1, 1, 1))
        self.assertEqual(len(smoke_guard), 1)
        self.assertLess(source.index(smoke_guard[0]), source.index('elif sync && umount'))
        self.assertEqual(source.count('m6_power_request "$rc"'), 2)  # early and post-frame
        with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as directory:
            tmp = Path(directory)
            ready, accepted, latch = tmp / 'ready', tmp / 'accepted', tmp / 'power-request'
            ready.write_text('ready')
            accepted.write_text('accepted')
            if latch_present:
                latch.touch()
            smoke_latch = tmp / 'smoke-request'
            smoke_hold = tmp / 'smoke-hold'
            if smoke:
                smoke_latch.touch()
            mock = tmp / 'bin'
            mock.mkdir()
            (tmp / 'card').mkdir()
            helper = ('#!/bin/sh\necho "${0##*/} $*" >> "$M6_TEST_LOG"\n'
                      'case "${0##*/}" in\n'
                      '  sleep) exit 97;;\n'
                      '  umount) test "$M6_UMOUNT_FAIL" != 1;;\n'
                      '  poweroff|reboot) test "$M6_BACKEND_FAIL" != 1;;\n'
                      'esac\n')
            (mock / 'stub').write_text(helper)
            (mock / 'stub').chmod(0o755)
            for tool in ('sync', 'umount', 'poweroff', 'reboot', 'sleep'):
                (mock / tool).symlink_to('stub')
            case = ''.join(hold + function + guard + smoke_guard)
            case = case.replace('SMOKE_LATCH=/run/m6-smoke-request',
                                f'SMOKE_LATCH={smoke_latch}')
            case = case.replace('SMOKE_HOLD=/.m6-gabagool-smoke-hold',
                                f'SMOKE_HOLD={smoke_hold}')
            if smoke:  # the startup guard is bypassed to reach the runtime refusal
                case = case.replace('echo GABA_NATIVE_SMOKE_LATCHED; m6_hold; fi',
                                    'echo GABA_NATIVE_SMOKE_STARTUP_GUARD; fi')
            for original, replacement in (('/run/m6-sd', tmp / 'card'),
                                          ('/sbin/"$action"', '"$action"')):
                self.assertIn(original, case)
                case = case.replace(original, str(replacement))
            test = (f'rc={code}\nREADY="{ready}"\nPOWER_LATCH="{latch}"\n'
                    f'SMOKE_LATCH="{smoke_latch}"\nSMOKE_HOLD="{smoke_hold}"\n{case}'
                    'm6_power_request "$rc"\necho FELL_THROUGH\n')
            env = dict(os.environ, PATH=f'{mock}:{os.environ["PATH"]}',
                       M6_TEST_LOG=str(tmp / 'commands'),
                       M6_UMOUNT_FAIL=str(int(umount_fail)),
                       M6_BACKEND_FAIL=str(int(backend_fail)))
            proc = subprocess.run(['/bin/sh', '-eu', '-c', test], env=env,
                                  text=True, capture_output=True, timeout=5)
            commands = (tmp / 'commands').read_text().splitlines() if (tmp / 'commands').exists() else []
            return proc, commands, ready.exists(), accepted.exists(), latch.exists()

    def test_poweroff_and_reboot_do_not_respawn(self):
        for code, name in ((80, 'poweroff'), (81, 'reboot')):
            with self.subTest(code=code):
                proc, cmds, ready, accepted, latch = self.run_case(code)
                self.assertEqual(proc.returncode, 97, proc.stderr)
                self.assertNotIn('FELL_THROUGH', proc.stdout)
                self.assertIn(f'{name} ', cmds)
                self.assertIn(f'GABA_NATIVE_POWER_BACKEND_RETURN action={name} rc=0', proc.stdout)
                self.assertIn('umount ', '\n'.join(cmds))
                self.assertTrue(ready and accepted and latch)  # watchdog markers stay valid

    def test_smoke_session_refuses_power_and_restart(self):
        for code in (80, 81):
            with self.subTest(code=code):
                proc, cmds, ready, accepted, latch = self.run_case(code, smoke=True)
                self.assertEqual(proc.returncode, 97, proc.stderr)
                self.assertIn('GABA_NATIVE_SMOKE_POWER_REFUSED', proc.stdout)
                self.assertEqual(cmds, ['sleep 60'])  # no sync, umount or power backend
                self.assertFalse(latch)
                self.assertNotIn('FELL_THROUGH', proc.stdout)

    def test_launch_path_arms_power_interlock_before_player(self):
        source = SCRIPT.read_text()
        gate = source.index('if [ -e /.m6-gabagool-smoke-mode ]; then')
        arm = source.index(': > /run/m6-smoke-request) 2>/dev/null', gate)
        fail = source.index('GABA_NATIVE_SMOKE_ARM_FAILED', arm)
        player = source.index('/usr/sbin/m6-gaba-launch --keep-card &')
        self.assertLess(gate, arm)
        self.assertLess(arm, fail)
        self.assertLess(fail, player)
        self.assertIn('exit 1', source[fail:player])
        hold = source.index('SMOKE_HOLD=/.m6-gabagool-smoke-hold')
        self.assertLess(hold, gate)

    def test_smoke_guard_is_mandatory(self):
        # Latch prior to the test; without the runtime guard the run reaches sync+umount.
        for mutation in ('runtime',):
            with self.subTest(mutation=mutation):
                source = SCRIPT.read_text()
                self.assertIn('SMOKE_LATCH=/run/m6-smoke-request', source)
                self.assertIn('GABA_NATIVE_SMOKE_POWER_REFUSED', source)
                original = source
                start = source.index('            # A smoke-only session')
                end = source.index('echo GABA_NATIVE_SMOKE_POWER_REFUSED')
                source = source.replace(
                    source[start:source.index('            fi\n', end) + 15], '')
                try:
                    SCRIPT.write_text(source)
                    proc, cmds, _, _, _ = self.run_case(80, smoke=True)
                finally:
                    SCRIPT.write_text(original)
                self.assertTrue(any(c.startswith('umount ') for c in cmds),
                                f'{mutation} mutation not observable: {cmds}')

    def test_non_requests_fall_through(self):
        for code in (0, 1, 127, 137, 139, 255):
            with self.subTest(code=code):
                proc, cmds, ready, accepted, latch = self.run_case(code)
                self.assertEqual(proc.returncode, 0, proc.stderr)
                self.assertIn('FELL_THROUGH', proc.stdout)
                self.assertEqual(cmds, [])
                self.assertTrue(ready and accepted)
                self.assertFalse(latch)

    def test_failed_unmount_keeps_card_and_blocks_respawn(self):
        proc, cmds, ready, accepted, latch = self.run_case(80, umount_fail=True)
        self.assertEqual(proc.returncode, 97, proc.stderr)
        self.assertIn('GABA_NATIVE_POWER_GUARD_FAILED', proc.stdout)
        self.assertFalse(any(c.startswith('poweroff ') for c in cmds))
        self.assertTrue(ready and accepted and latch)

    def test_failed_backend_blocks_respawn(self):
        proc, cmds, ready, accepted, latch = self.run_case(81, backend_fail=True)
        self.assertEqual(proc.returncode, 97, proc.stderr)
        self.assertIn('GABA_NATIVE_POWER_BACKEND_RETURN action=reboot rc=1', proc.stdout)
        self.assertIn('reboot ', cmds)
        self.assertTrue(ready and accepted and latch)

    def test_latch_blocks_restart_without_mount_or_player(self):
        proc, cmds, ready, accepted, latch = self.run_case(80, latch_present=True)
        self.assertEqual(proc.returncode, 97, proc.stderr)
        self.assertIn('GABA_NATIVE_POWER_LATCHED', proc.stdout)
        self.assertEqual(cmds, ['sleep 60'])
        self.assertTrue(ready and accepted and latch)

    def _frame_loop(self, end='if kill -0 "$pid" 2>/dev/null; then\n    echo GABA_NATIVE_NO_FRAME'):
        source = SCRIPT.read_text()
        return source[source.index('i=0\nwhile [ "$i" -le 60 ]; do'):source.index(end)]

    def test_power_request_before_or_at_first_frame_timeout_is_not_lost(self):
        # The real first-frame loop only: its DEPLOY_STOP guard would fire on the
        # host's own /run marker, which these tests may not touch.
        loop = self._frame_loop()
        for code in (80, 81):
            for stop in (5, 60):
                with self.subTest(code=code, stop=stop):
                    mock = (f'pid=123; LOG=/dev/null; i=0; code={code}; stop={stop}\n'
                            'DEPLOY_STOP=/nonexistent/m6-deploy-stop\n'
                            'grep() { return 1; }\n'
                            'kill() { test -n "$1" && test "$i" -lt "$stop"; }\n'
                            'sync() { :; }\n'
                            'sleep() { :; }\n'
                            'wait() { test -n "$1" && return "$code"; }\n'
                            'm6_hold() { exit 1; }\n')
                    # Appended AFTER the loop: the supervisor's own exit would
                    # otherwise end the script before the stub can report.
                    script = mock + loop + f'echo "HANDOFF={code}"\n'
                    result = subprocess.run(['/bin/sh', '-eu', '-c', script],
                                            capture_output=True, text=True, timeout=5)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertIn(f'HANDOFF={code}', result.stdout)
                    self.assertNotIn('GABA_NATIVE_NO_FRAME', result.stdout)

    def test_clean_player_exit_after_first_frame_is_reported(self):
        loop = self._frame_loop().replace(
            '/run/m6-boot-accepted', '/tmp/m6-boot-accepted-test').replace(
            '/etc/m6-boot-accepted', '/tmp/m6-boot-accepted-test-persist')
        mock = ('pid=123; LOG=/dev/null; i=0; BOOT=x; code=80; READY=/tmp/m6-test-ready\n'
                'DEPLOY_STOP=/nonexistent/m6-deploy-stop\n'
                'grep() { return 0; }\n'                 # first frame observed
                'kill() { return 0; }\n'
                'sync() { :; }\n'
                'sleep() { :; }\n'
                'wait() { test -n "$1" && return "$code"; }\n'
                # The loop now reaps through m6_wait_player and captures its
                # status with rc=$?, so the mock returns it like the real one.
                'm6_wait_player() { if wait "$1"; then rc=0; else rc=$?; fi; return "$rc"; }\n'
                'chmod() { :; }\n'
                'm6_hold() { :; }\n'
                'm6_power_request() { echo "HANDOFF=$1"; }\n')
        script = mock + loop + 'echo "HANDOFF=$?"\n'
        # The real script captures m6_wait_player's status with rc=$?; -e here
        # would end the fixture before the loop's exit "$rc" is reached.
        result = subprocess.run(['/bin/sh', '-u', '-c', script],
                                capture_output=True, text=True, timeout=5)
        self.assertEqual(result.returncode, 80, result.stderr)
        self.assertIn('GABA_NATIVE_FIRST_FRAME launcher=123', result.stdout)
        self.assertIn('GABA_NATIVE_PLAYER_EXIT rc=80', result.stdout)
        self.assertIn('HANDOFF=80', result.stdout)

    def test_alive_launcher_at_timeout_is_reaped_before_supervisor_exit(self):
        # Exit 1 marks the timeout path, so the reap block ends the extraction.
        loop = (self._frame_loop(end='\nexit 1')
                .replace('sleep 1; i=$((i + 1))', 'i=$((i + 1))')   # no real 60 s wait
                # Reap window shortened: the real 3 x 1 s is what the device does,
                # not what this fixture needs to prove.
                .replace('while [ "$j" -lt 3 ]', 'while [ "$j" -lt 1 ]')
                .replace('kill -TERM "$pid"', 'kill -TERM "$pid"; /bin/kill -KILL "$pid"')
                .replace('[ "$i" -lt 60 ] || m6_hold', 'echo GABA_NATIVE_LAUNCH_EXIT rc=$rc'))
        mock = ('i=0; DEPLOY_STOP=/nonexistent/m6-deploy-stop; grep() { return 1; }; sync() { :; }; '
                'LOG=/dev/null; '
                # The only wait in this fixture is the pre-loop reap at exit.
                'wait() { test -n "$1" && return 0; }; m6_hold() { exit 1; }; '
                'm6_wait_player() { if wait "$1"; then rc=0; else rc=$?; fi; return \"$rc\"; }; '
                'm6_power_request() { :; }; m6_deploy_hold() { exit 1; }; '
                # The harness owns fixture cleanup, not the supervisor under test.
                'kill() { return 0; }; ')
        script = mock + '/bin/sleep 20 & pid=$!; echo "LAUNCHER=$pid"\n' + loop
        proc = subprocess.Popen(['/bin/sh', '-eu', '-c', script],
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                text=True, start_new_session=True)
        try:
            try:
                out, err = proc.communicate(timeout=3)
            except subprocess.TimeoutExpired:
                self.fail('supervisor exited with a live launcher still holding stdout')
            self.assertEqual(proc.returncode, 0, err)
            self.assertIn('GABA_NATIVE_NO_FRAME', out)
            match = re.search(r'LAUNCHER=(\d+)', out)
            assert match is not None, out
            child = int(match.group(1))
            with self.assertRaises(ProcessLookupError):
                os.kill(child, 0)
        finally:
            try:
                os.killpg(proc.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            try:
                proc.communicate()
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()

    def test_player_uses_matching_exit_codes_without_host_power_applet(self):
        player = PLAYER.read_text()
        for function, code in (('power_off', 80), ('system_reboot', 81)):
            body = re.search(rf'void {function}\(void\)\s*\{{([^}}]+)\}}', player)
            if body is None:
                self.fail(f'{function} not found')
            self.assertIn(f'_exit({code})', body.group(1))
            self.assertNotIn('system(', body.group(1))

    def test_hosted_supervisor_handles_poweroff_reboot_and_unexpected_exit(self):
        hosted_start = (ROOT / 'utils/m6-hosted/start-player.sh').read_text()
        hosted_auto = (ROOT / 'utils/m6-native/hosted-autostart.sh').read_text()
        self.assertIn('setsid /system/bin/sh "$BASE/start-player.sh"', hosted_auto)
        fn = re.findall(r'(?ms)^hosted_handle_exit\(\) \{\n.*?^\}\n', hosted_start)
        self.assertEqual(len(fn), 1)
        body = fn[0].replace('/system/bin/reboot', 'reboot')
        for code, expect_cmd, lock_held in (
            (80, 'setprop sys.powerctl shutdown', False),
            (81, 'setprop sys.powerctl reboot', False),
            (1, 'start surfaceflinger', False),
            (1, None, True),
        ):
            with self.subTest(code=code, lock_held=lock_held):
                with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as directory:
                    tmp = Path(directory)
                    base = tmp / 'base'
                    base.mkdir()
                    if lock_held:
                        (base / '.install.lock').mkdir()
                    mock = tmp / 'bin'
                    mock.mkdir()
                    cmdlog = tmp / 'cmds'
                    stub = ('#!/bin/sh\necho "${0##*/} $*" >> "$M6_TEST_LOG"\n'
                            'case "${0##*/}" in\n'
                            '  getprop) echo stopped ;;\n'
                            '  pidof) exit 1 ;;\n'
                            'esac\n')
                    (mock / 'stub').write_text(stub)
                    (mock / 'stub').chmod(0o755)
                    for tool in ('sync', 'setprop', 'sleep', 'reboot', 'pidof', 'getprop', 'start'):
                        (mock / tool).symlink_to('stub')
                    script = f'BASE="{base}"\nLOG="{tmp}/log"\n{body}\nhosted_handle_exit {code}\n'
                    env = dict(os.environ, PATH=f'{mock}:{os.environ["PATH"]}', M6_TEST_LOG=str(cmdlog))
                    proc = subprocess.run(['/bin/sh', '-eu', '-c', script], env=env,
                                          text=True, capture_output=True, timeout=5)
                    self.assertEqual(proc.returncode, 0, proc.stderr)
                    cmds = cmdlog.read_text().splitlines() if cmdlog.exists() else []
                    if expect_cmd:
                        self.assertIn(expect_cmd, cmds)
                    else:
                        self.assertNotIn('start surfaceflinger', cmds)


if __name__ == '__main__':
    unittest.main()