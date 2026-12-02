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
    def test_batch_leaves_server_running_until_owning_window_requests_stop(self):
        with tempfile.TemporaryDirectory(prefix='CapsWriter 批量 ') as temp:
            root = Path(temp)
            with socket.socket() as reserve:
                reserve.bind(('127.0.0.1', 0))
                endpoint = reserve.getsockname()
            (root / 'start_server.py').write_text(
                "import socket, time\n"
                "with socket.socket() as listener:\n"
                f"    listener.bind({endpoint!r})\n"
                "    listener.listen(8)\n"
                "    time.sleep(60)\n",
                encoding='utf-8',
            )
            media = root / 'sample.wav'
            media.touch()
            server_processes = []
            launch_server = batch.launch_server

            def capture_server(command, log_handle):
                process = launch_server(command, log_handle)
                server_processes.append(process)
                return process

            def run(*options):
                args = batch.build_parser().parse_args([
                    '--notify-server', '--force', '--server-timeout', '5', *options, str(media),
                ])
                with contextlib.redirect_stdout(io.StringIO()) as output:
                    report = asyncio.run(batch.run_batch(args))
                self.assertEqual(report.ok, [str(media)])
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

                    self.assertIn('服务端已停止', run('--stop-server'))
                    self.assertFalse(batch.server_is_up(*endpoint))
                    self.assertEqual(len(server_processes), 2)
            finally:
                for process in server_processes:
                    if process.poll() is None:
                        process.kill()
                    process.wait(timeout=5)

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
                        self.assertTrue(batch.prepare_windows_server('sensevoice', timeout=5).startswith('skipped '))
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
