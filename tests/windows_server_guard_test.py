import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time
import unittest


ROOT = Path(__file__).resolve().parents[1]
STUB_SERVER = """
from pathlib import Path
import runpy
import sys
from types import ModuleType, SimpleNamespace

script, port, marker = sys.argv[1:]
sys.path.insert(0, str(Path(script).parent))
config = ModuleType('config_server')
config.ServerConfig = SimpleNamespace(addr='127.0.0.1', port=port)
sys.modules[config.__name__] = config

class Server:
    def start(self):
        Path(marker).touch()
        sys.stdin.read()

app = ModuleType('core.server.app')
app.CapsWriterServer = Server
sys.modules[app.__name__] = app
runpy.run_path(script, run_name='__main__')
"""


@unittest.skipUnless(sys.platform == 'win32', 'requires Windows named mutexes')
class WindowsServerGuardTest(unittest.TestCase):
    def test_startup_reserves_port_across_installations_until_process_exits(self):
        with socket.socket() as first_reservation, socket.socket() as second_reservation:
            first_reservation.bind(('127.0.0.1', 0))
            second_reservation.bind(('127.0.0.1', 0))
            first_port = first_reservation.getsockname()[1]
            other_port = second_reservation.getsockname()[1]
        with tempfile.TemporaryDirectory(prefix='CapsWriter 服务端 ') as temp:
            install_a = Path(temp) / '安装甲'
            install_b = Path(temp) / '安装乙'
            install_a.mkdir()
            install_b.mkdir()

            def command(port):
                return [sys.executable, '-c', STUB_SERVER, str(ROOT / 'start_server.py'),
                        str(port), 'entered.start']

            env = dict(os.environ, PYTHONIOENCODING='utf-8')
            with subprocess.Popen(
                command(first_port), cwd=install_a, env=env, stdin=subprocess.PIPE,
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
            ) as owner:
                try:
                    deadline = time.monotonic() + 10
                    while not (install_a / 'entered.start').exists():
                        self.assertIsNone(owner.poll())
                        self.assertLess(time.monotonic(), deadline, 'owner did not start')
                        time.sleep(0.05)

                    def try_start(port):
                        return subprocess.run(
                            command(port), cwd=install_b, env=env, stdin=subprocess.DEVNULL,
                            capture_output=True, encoding='utf-8', timeout=10, check=True,
                        )

                    duplicate = try_start(first_port)
                    self.assertIn('启动或正在加载', duplicate.stderr)
                    self.assertFalse((install_b / 'entered.start').exists())
                    try_start(other_port)
                    self.assertTrue((install_b / 'entered.start').is_file())
                finally:
                    owner.terminate()
                    owner.wait(timeout=5)
            (install_b / 'entered.start').unlink()
            try_start(first_port)
            self.assertTrue((install_b / 'entered.start').is_file())

    def test_foreign_listener_prevents_model_start(self):
        with tempfile.TemporaryDirectory(prefix='CapsWriter 服务端 ') as temp, socket.socket() as listener:
            listener.bind(('127.0.0.1', 0))
            listener.listen()
            command = [sys.executable, '-c', STUB_SERVER, str(ROOT / 'start_server.py'),
                       str(listener.getsockname()[1]), 'entered.start']
            result = subprocess.run(
                command, cwd=temp, env=dict(os.environ, PYTHONIOENCODING='utf-8'), stdin=subprocess.DEVNULL,
                capture_output=True, encoding='utf-8', timeout=10,
            )
            self.assertEqual(result.returncode, 1, result.stderr)
            self.assertIn('端口冲突', result.stderr)
            self.assertFalse((Path(temp) / 'entered.start').exists())
