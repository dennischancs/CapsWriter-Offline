import contextlib
import io
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import batch_transcribe as batch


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
            result = subprocess.run(
                [sys.executable, '-X', 'utf8', str(Path(batch.__file__).resolve()), str(root), '--dry-run'],
                capture_output=True, encoding='utf-8', check=True, timeout=10,
            )
            self.assertIn('待转录 1 个', result.stdout)
            self.assertIn(str(media.resolve()), result.stdout)
