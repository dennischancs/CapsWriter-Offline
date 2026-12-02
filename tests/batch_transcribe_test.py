import asyncio
import contextlib
import io
import os
from pathlib import Path
import re
import socket
import subprocess
import sys
import tempfile
import time
import unittest
from unittest.mock import AsyncMock, Mock, patch

import batch_transcribe as batch


class InstalledTranscriberTest(unittest.IsolatedAsyncioTestCase):
    async def test_accepts_legacy_client_without_status_return(self):
        transcriber = Mock(
            check=AsyncMock(return_value=True),
            send=AsyncMock(return_value=None),
            receive=AsyncMock(return_value=None),
        )
        await batch.TranscribeSession()._run(transcriber)
        transcriber.receive.assert_awaited_once()

    async def test_reports_explicit_send_failure_without_waiting_for_result(self):
        transcriber = Mock(
            check=AsyncMock(return_value=True),
            send=AsyncMock(return_value=False),
            send_error='ffmpeg failed',
            receive=AsyncMock(),
        )
        with self.assertRaisesRegex(RuntimeError, 'ffmpeg failed'):
            await batch.TranscribeSession()._run(transcriber)
        transcriber.receive.assert_not_awaited()


class ModelSwitchTest(unittest.TestCase):
    def test_failed_restart_preserves_config(self):
        with tempfile.TemporaryDirectory() as temp:
            config = Path(temp) / 'config_server.py'
            original = "model_type = 'sensevoice'\n"
            config.write_text(original, encoding='utf-8')
            with self.assertRaisesRegex(RuntimeError, 'port in use'), contextlib.redirect_stdout(io.StringIO()):
                batch.apply_model_choice(
                    'fun_asr_nano', config, restart=self.fail_restart, server_up=True,
                )
            self.assertEqual(config.read_text(encoding='utf-8'), original)

    @staticmethod
    def fail_restart():
        raise RuntimeError('port in use')

    def test_no_start_refuses_to_stop_listener(self):
        with (
            patch.object(batch, 'server_endpoint', return_value=('127.0.0.1', 6016)),
            patch.object(batch, 'server_is_up', return_value=True),
            patch.object(batch, 'restart_running_server') as restart,
        ):
            with self.assertRaisesRegex(RuntimeError, '勾选启动服务端'):
                batch.restart_server_for_model(start=False)
            restart.assert_not_called()


@unittest.skipUnless(sys.platform == 'win32', 'requires Windows listener discovery')
class WindowsModelSwitchTest(unittest.TestCase):
    @staticmethod
    def unused_endpoint():
        with socket.socket() as reserve:
            reserve.bind(('127.0.0.1', 0))
            return reserve.getsockname()

    def wait_for_marker(self, marker):
        deadline = time.monotonic() + 15
        while time.monotonic() < deadline:
            if marker.exists():
                return
            time.sleep(0.05)
        self.fail(f'Child process did not reach {marker.name}')

    @contextlib.contextmanager
    def helper_process(self, root, endpoint, code):
        command = (
            "import sys\nfrom pathlib import Path\n"
            f"sys.path.insert(0, {str(Path(batch.__file__).resolve().parent)!r})\n"
            "import batch_transcribe as batch\n"
            f"batch.ROOT = Path({str(root)!r})\n"
            f"batch.server_endpoint = lambda: {endpoint!r}\n"
            "batch.server_launch_command = lambda root: [sys._base_executable, str(root / 'start_server.py')]\n"
            + code
        )
        with subprocess.Popen(
            [sys.executable, '-u', '-X', 'utf8', '-c', command],
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, encoding='utf-8',
            env=dict(os.environ, PYTHONIOENCODING='utf-8'),
            creationflags=subprocess.CREATE_NO_WINDOW,
        ) as process:
            try:
                yield process
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait(timeout=5)

    def helper_output(self, process):
        output, _ = process.communicate(timeout=25)
        self.assertEqual(process.returncode, 0, output)
        return output

    @contextlib.contextmanager
    def delayed_server(self, control, endpoint, *installs):
        import pywintypes
        import win32api
        import win32con
        import win32event

        for install in installs:
            (install / 'start_server.py').write_text(
                "import os, socket, time\n"
                "from pathlib import Path\n"
                f"control = Path({str(control)!r})\n"
                f"(control / ('starting-' + {install.name!r} + '-' + str(os.getpid()))).touch()\n"
                "release = control / 'listen'\n"
                "stop = control / 'stop'\n"
                "deadline = time.monotonic() + 60\n"
                "while not release.exists() and not stop.exists() and time.monotonic() < deadline:\n"
                "    time.sleep(0.05)\n"
                "if release.exists() and not stop.exists():\n"
                "    with socket.socket() as listener:\n"
                f"        listener.bind({endpoint!r})\n"
                "        listener.listen()\n"
                "        while not stop.exists() and time.monotonic() < deadline:\n"
                "            time.sleep(0.05)\n",
                encoding='utf-8',
            )
        try:
            yield
        finally:
            with contextlib.ExitStack() as cleanup:
                handles = []
                for marker in control.glob('starting-*'):
                    pid = int(marker.name.rsplit('-', 1)[1])
                    try:
                        handle = win32api.OpenProcess(win32con.SYNCHRONIZE, False, pid)
                    except pywintypes.error as error:
                        if error.winerror != 87:  # ERROR_INVALID_PARAMETER: process exited
                            raise
                        continue
                    cleanup.callback(handle.Close)
                    handles.append(handle)
                (control / 'stop').touch()
                for handle in handles:
                    self.assertEqual(win32event.WaitForSingleObject(handle, 5000), win32event.WAIT_OBJECT_0)

    def test_two_helpers_share_one_server_on_the_same_endpoint(self):
        with tempfile.TemporaryDirectory(prefix='CapsWriter 并发 ') as temp:
            root = Path(temp).resolve()
            first_install = root / '安装一'
            second_install = root / '安装二'
            first_install.mkdir()
            second_install.mkdir()
            endpoint = self.unused_endpoint()
            lock_busy = root / 'launch-lock-busy'

            with self.delayed_server(root, endpoint, first_install, second_install):
                run = (
                    "process = batch.ensure_server(True, 25)\n"
                    "print('reused' if process is None else 'launched')\n"
                    "if process is not None:\n"
                    "    process.close()\n"
                )
                # Confirm the second helper encounters the mutex while startup is
                # still in progress. The probe leaves the real blocking wait intact.
                observe = (
                    "import win32event\n"
                    "wait = win32event.WaitForSingleObject\n"
                    "def observe_wait(handle, timeout):\n"
                    "    win32event.WaitForSingleObject = wait\n"
                    "    status = wait(handle, 0)\n"
                    "    if status != win32event.WAIT_TIMEOUT:\n"
                    "        return status\n"
                    f"    Path({str(lock_busy)!r}).touch()\n"
                    "    return wait(handle, timeout)\n"
                    "win32event.WaitForSingleObject = observe_wait\n"
                )
                with self.helper_process(first_install, endpoint, run) as first:
                    deadline = time.monotonic() + 15
                    while not list(root.glob(f'starting-{first_install.name}-*')):
                        if first.poll() is not None:
                            self.fail(f'The first helper exited during startup:\n{self.helper_output(first)}')
                        if time.monotonic() >= deadline:
                            self.fail('The first helper did not start its server')
                        time.sleep(0.05)
                    with self.helper_process(second_install, endpoint, observe + run) as second:
                        self.wait_for_marker(lock_busy)
                        self.assertFalse(batch.server_is_up(*endpoint, timeout=0.2))
                        self.assertIsNone(second.poll())
                        (root / 'listen').touch()
                        self.assertIn('launched', self.helper_output(first))
                        self.assertIn('reused', self.helper_output(second))
                    self.assertEqual(len(list(root.glob('starting-*'))), 1)
                    self.assertTrue(batch.server_is_up(*endpoint))

    def test_warmup_waits_for_manually_started_legacy_server(self):
        self.verify_manually_started_legacy_server(exits=False)

    def test_warmup_recovers_if_manually_started_legacy_server_exits(self):
        self.verify_manually_started_legacy_server(exits=True)

    def verify_manually_started_legacy_server(self, *, exits):
        with tempfile.TemporaryDirectory(prefix='CapsWriter 手动启动 ') as temp:
            root = Path(temp).resolve()
            endpoint = self.unused_endpoint()
            config = root / 'config_server.py'
            original = "model_type = 'sensevoice'\n"
            config.write_text(original, encoding='utf-8')
            observed = root / 'waiting-for-existing-server'

            with self.delayed_server(root, endpoint, root), subprocess.Popen(
                [sys._base_executable, '-u', str(root / 'start_server.py')],
                creationflags=subprocess.CREATE_NO_WINDOW,
            ) as legacy:
                try:
                    self.wait_for_marker(root / f'starting-{root.name}-{legacy.pid}')
                    code = (
                        "import builtins\n"
                        "def observe_wait(*values, **options):\n"
                        "    if values and str(values[0]).startswith('正在等待后台服务端 '):\n"
                        f"        Path({str(observed)!r}).touch()\n"
                        "    builtins.print(*values, **options)\n"
                        "batch.print = observe_wait\n"
                        "print(batch.prepare_windows_server('fun_asr_nano', timeout=20))\n"
                    )
                    with self.helper_process(root, endpoint, code) as helper:
                        self.wait_for_marker(observed)
                        self.assertFalse(batch.server_is_up(*endpoint, timeout=0.2))
                        self.assertIsNone(helper.poll())
                        if exits:
                            legacy.terminate()
                            legacy.wait(timeout=5)
                        (root / 'listen').touch()
                        output = self.helper_output(helper)
                    self.assertIn(f'ready {endpoint[0]}:{endpoint[1]}', output.splitlines())
                    if exits:
                        self.assertIn('prepared-server ', output)
                        self.assertIn("model_type = 'fun_asr_nano'", config.read_text(encoding='utf-8'))
                        self.assertEqual(len(list(root.glob('starting-*'))), 2)
                    else:
                        self.assertNotIn('prepared-server ', output)
                        self.assertEqual(config.read_text(encoding='utf-8'), original)
                        self.assertEqual(len(list(root.glob('starting-*'))), 1)
                        self.assertIsNone(legacy.poll())
                finally:
                    (root / 'stop').touch()
                    try:
                        legacy.wait(timeout=5)
                    except subprocess.TimeoutExpired:
                        legacy.kill()
                        legacy.wait(timeout=5)

    def test_batch_leaves_server_running_until_owning_window_requests_stop(self):
        import win32api
        import win32con
        import win32event

        from capswriter_windows_server_job import terminate_server_job

        with tempfile.TemporaryDirectory(prefix='CapsWriter 批量 ') as temp:
            root = Path(temp)
            with socket.socket() as reserve:
                reserve.bind(('127.0.0.1', 0))
                endpoint = reserve.getsockname()
            (root / 'start_server.py').write_text(
                "import socket, time\n"
                "with socket.socket() as listener:\n"
                f"    listener.bind({endpoint!r})\n"
                "    listener.listen()\n"
                "    listener.settimeout(0.5)\n"
                "    deadline = time.monotonic() + 90\n"
                "    while time.monotonic() < deadline:\n"
                "        try:\n"
                "            connection, _ = listener.accept()\n"
                "        except TimeoutError:\n"
                "            continue\n"
                "        connection.close()\n",
                encoding='utf-8',
            )
            media = root / 'sample.wav'
            media.touch()
            server_processes = []
            launch_server = batch.launch_server

            def capture_server(command, log_handle, port):
                process = launch_server(command, log_handle, port)
                handle = win32api.OpenProcess(win32con.SYNCHRONIZE | win32con.PROCESS_QUERY_LIMITED_INFORMATION,
                                              False, process.pid)
                server_processes.append(handle)
                return process

            def run(*options):
                args = batch.build_parser().parse_args([
                    '--notify-server', '--force', '--server-timeout', '25', *options, str(media),
                ])
                with contextlib.redirect_stdout(io.StringIO()) as output:
                    try:
                        report = asyncio.run(batch.run_batch(args))
                    except RuntimeError as exc:
                        raise AssertionError(output.getvalue()) from exc
                self.assertEqual(report.ok, [str(media.resolve())])
                return output.getvalue()

            try:
                with (
                    patch.object(batch, 'ROOT', root),
                    patch.object(batch, 'server_endpoint', return_value=endpoint),
                    patch.object(batch, 'launch_server', side_effect=capture_server),
                    patch.object(batch, 'output_flags_error', return_value=None),
                    patch.object(batch.shutil, 'which', return_value='ffmpeg'),
                    patch.object(batch, 'TranscribeSession', return_value=Mock(close=AsyncMock())),
                    patch.object(batch, 'transcribe_media', new_callable=AsyncMock, return_value='whole'),
                ):
                    output = run()
                    identity = re.search(r'^prepared-server (\d+:\d+)$', output, re.MULTILINE)
                    self.assertIsNotNone(identity, output)
                    self.assertTrue(batch.server_is_up(*endpoint))

                    self.assertNotIn('服务端已停止', run('--stop-server'))
                    self.assertTrue(batch.server_is_up(*endpoint))
                    self.assertEqual(len(server_processes), 1)

                    self.assertIn('服务端已停止', run('--stop-server', '--prepared-server', identity[1]))
                    self.assertFalse(batch.server_is_up(*endpoint))
                    self.assertEqual(win32event.WaitForSingleObject(server_processes[0], 5000), win32event.WAIT_OBJECT_0)

                    self.assertIn('服务端已停止', run('--stop-server'))
                    self.assertFalse(batch.server_is_up(*endpoint))
                    self.assertEqual(len(server_processes), 2)
            finally:
                for handle in server_processes:
                    try:
                        if win32event.WaitForSingleObject(handle, 0) == win32event.WAIT_TIMEOUT:
                            terminate_server_job(endpoint[1], handle)
                            self.assertEqual(win32event.WaitForSingleObject(handle, 5000), win32event.WAIT_OBJECT_0)
                    finally:
                        handle.Close()

    def test_warmup_skips_while_other_batch_holds_same_installation(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            lock = batch.BatchLock(root / 'logs' / 'batch_transcribe.lock')
            lock.acquire()
            try:
                with (
                    patch.object(batch, 'ROOT', root),
                    patch.object(batch, 'server_endpoint', return_value=('127.0.0.1', 6016)),
                    patch.object(batch, 'ensure_server') as ensure,
                ):
                    self.assertTrue(batch.prepare_windows_server('sensevoice').startswith('skipped '))
                    ensure.assert_not_called()
            finally:
                lock.release()

    def test_warmup_skips_foreign_listener_and_preserves_config(self):
        with tempfile.TemporaryDirectory() as temp, socket.socket() as listener:
            root = Path(temp)
            config = root / 'config_server.py'
            original = "model_type = 'sensevoice'\n"
            config.write_text(original, encoding='utf-8')
            listener.bind(('127.0.0.1', 0))
            listener.listen()
            endpoint = listener.getsockname()
            with (
                patch.object(batch, 'ROOT', root),
                patch.object(batch, 'server_endpoint', return_value=endpoint),
                contextlib.redirect_stdout(io.StringIO()),
            ):
                self.assertTrue(batch.prepare_windows_server('fun_asr_nano').startswith('skipped '))
                self.assertTrue(batch.server_is_up(*endpoint))
            self.assertEqual(config.read_text(encoding='utf-8'), original)

    def test_warmup_returns_identity_only_for_new_listener_and_checks_it_when_stopping(self):
        with tempfile.TemporaryDirectory(prefix='CapsWriter 预加载 ') as temp:
            root = Path(temp)
            with socket.socket() as reserve:
                reserve.bind(('127.0.0.1', 0))
                host, port = reserve.getsockname()
            (root / 'config_server.py').write_text("model_type = 'sensevoice'\n", encoding='utf-8')
            (root / 'start_server.py').write_text(
                "import socket, time\n"
                "with socket.socket() as listener:\n"
                f"    listener.bind(({host!r}, {port}))\n"
                "    listener.listen(8)\n"
                "    time.sleep(25)\n",
                encoding='utf-8',
            )
            with (patch.object(batch, 'ROOT', root), patch.object(batch, 'server_endpoint', return_value=(host, port))):
                output = io.StringIO()
                with contextlib.redirect_stdout(output):
                    self.assertEqual(batch.prepare_windows_server('fun_asr_nano', timeout=5), f'ready {host}:{port}')
                identity = re.search(r'^prepared-server (\d+):(\d+)$', output.getvalue(), re.MULTILINE)
                self.assertIsNotNone(identity, output.getvalue())
                try:
                    with contextlib.redirect_stdout(io.StringIO()) as output:
                        self.assertEqual(batch.prepare_windows_server('fun_asr_nano', timeout=5), f'ready {host}:{port}')
                        self.assertEqual(batch.prepare_windows_server('sensevoice', timeout=5), f'ready {host}:{port}')
                    self.assertNotIn('prepared-server ', output.getvalue())
                    self.assertIn("model_type = 'fun_asr_nano'", (root / 'config_server.py').read_text(encoding='utf-8'))
                    batch.stop_prepared_windows_server(f'{identity[1]}:{int(identity[2]) - 1}')
                    self.assertTrue(batch.server_is_up(host, port))
                finally:
                    with contextlib.redirect_stdout(io.StringIO()):
                        batch.stop_prepared_windows_server(identity[0].split()[1])
                self.assertFalse(batch.server_is_up(host, port, timeout=0.4))

    def test_running_batch_lock_can_be_checked_without_stopping_its_owner(self):
        with tempfile.TemporaryDirectory() as temp:
            lock_path = Path(temp) / 'batch_transcribe.lock'
            process = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(30)'])
            try:
                lock_path.write_text(str(process.pid), encoding='ascii')
                with self.assertRaisesRegex(RuntimeError, '已有批量转录在运行'):
                    batch.BatchLock(lock_path).acquire()
                self.assertIsNone(process.poll())
            finally:
                process.kill()
                process.wait(timeout=5)

    def test_real_listener_from_other_program_is_left_running(self):
        with socket.socket() as listener:
            listener.bind(('127.0.0.1', 0))
            listener.listen()
            endpoint = listener.getsockname()
            self.assertIn(os.getpid(), {p['Pid'] for p in batch.windows_listener_processes(endpoint[1])})
            with patch.object(batch, 'server_endpoint', return_value=endpoint):
                with self.assertRaisesRegex(RuntimeError, '其他程序'):
                    batch.restart_running_server()
            self.assertTrue(batch.server_is_up(*endpoint))

    def test_releases_only_port_of_server_in_current_install(self):
        with tempfile.TemporaryDirectory(prefix='CapsWriter 仿真服务 ') as temp:
            root = Path(temp)
            script = root / 'start_server.py'
            script.write_text(
                "import socket, time\n"
                "with socket.socket() as listener:\n"
                "    listener.bind(('127.0.0.1', 0))\n"
                "    listener.listen(8)\n"
                "    print(listener.getsockname()[1], flush=True)\n"
                "    time.sleep(40)\n",
                encoding='utf-8',
            )
            process = subprocess.Popen(
                [sys.executable, '-u', str(script)],
                stdout=subprocess.PIPE, text=True, creationflags=subprocess.CREATE_NO_WINDOW,
            )
            try:
                endpoint = ('127.0.0.1', int(process.stdout.readline().strip()))
                with (
                    patch.object(batch, 'ROOT', root),
                    patch.object(batch, 'server_endpoint', return_value=endpoint),
                ):
                    self.assertIsNotNone(batch.listening_server_started_at(endpoint[1]))
                    batch.restart_running_server()
                self.assertIsNotNone(process.wait(timeout=5))
                self.assertFalse(batch.server_is_up(*endpoint))
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait(timeout=5)
                process.stdout.close()

    def test_explicit_model_switch_stops_only_the_legacy_listener_and_its_workers(self):
        import win32api
        import win32con
        import win32event

        worker = (
            "import subprocess, sys, time\n"
            "child = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(40)'])\n"
            "print(child.pid, flush=True)\n"
            "time.sleep(40)\n"
        )
        server = (
            "import socket, subprocess, sys, time\n"
            "with socket.socket() as listener:\n"
            "    listener.bind(('127.0.0.1', 0))\n"
            "    listener.listen()\n"
            f"    worker = subprocess.Popen([sys.executable, '-c', {worker!r}], stdout=subprocess.PIPE, text=True)\n"
            "    print(listener.getsockname()[1], worker.pid, worker.stdout.readline().strip(), flush=True)\n"
            "    time.sleep(40)\n"
        )
        with tempfile.TemporaryDirectory(prefix='CapsWriter 旧版子进程 ') as temp:
            root = Path(temp).resolve()
            script = root / 'start_server.py'
            script.write_text(server, encoding='utf-8')

            @contextlib.contextmanager
            def start_legacy():
                with subprocess.Popen(
                    [sys._base_executable, str(script)], stdout=subprocess.PIPE, text=True,
                    creationflags=subprocess.CREATE_NO_WINDOW,
                ) as process, contextlib.ExitStack() as cleanup:
                    handles = []
                    try:
                        port, *pids = map(int, process.stdout.readline().split())
                        self.assertEqual(len(pids), 2)
                        for pid in pids:
                            handle = win32api.OpenProcess(win32con.SYNCHRONIZE | win32con.PROCESS_TERMINATE, False, pid)
                            cleanup.callback(handle.Close)
                            handles.append(handle)
                        yield ('127.0.0.1', port), process, handles
                    finally:
                        for handle in handles:
                            if win32event.WaitForSingleObject(handle, 0) == win32event.WAIT_TIMEOUT:
                                win32api.TerminateProcess(handle, 1)
                                win32event.WaitForSingleObject(handle, 5000)
                        if process.poll() is None:
                            process.kill()
                            process.wait(timeout=5)

            with start_legacy() as (endpoint, listener, workers), start_legacy() as (other, other_listener, other_workers):
                with patch.object(batch, 'ROOT', root), patch.object(batch, 'server_endpoint', return_value=endpoint):
                    batch.restart_server_for_model(start=True)
                listener.wait(timeout=5)
                self.assertFalse(batch.server_is_up(*endpoint))
                for handle in workers:
                    self.assertEqual(win32event.WaitForSingleObject(handle, 0), win32event.WAIT_OBJECT_0)

                self.assertIsNone(other_listener.poll())
                self.assertTrue(batch.server_is_up(*other))
                for handle in other_workers:
                    self.assertEqual(win32event.WaitForSingleObject(handle, 0), win32event.WAIT_TIMEOUT)


class BatchPathTest(unittest.TestCase):
    def test_cli_lists_unicode_media_in_folder(self):
        with tempfile.TemporaryDirectory(prefix='CapsWriter 音频 ') as temp:
            root = Path(temp)
            media = root / '口述片段.wav'
            media.touch()
            env = dict(os.environ, PYTHONIOENCODING='cp1252') if os.name == 'nt' else None
            result = subprocess.run(
                [sys.executable, '-X', 'utf8', str(Path(batch.__file__).resolve()), str(root), '--dry-run'],
                capture_output=True, encoding='utf-8', check=True, timeout=10, env=env,
            )
            self.assertIn('待转录 1 个', result.stdout)
            self.assertIn(str(media.resolve()), result.stdout)
