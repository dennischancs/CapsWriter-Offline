"""Verify the packaged Windows helpers from a fresh installation directory."""
import json
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile


def run(command, root, *, data=None):
    result = subprocess.run(
        command, cwd=root, input=data, capture_output=True, encoding='utf-8', timeout=35,
    )
    if result.returncode:
        raise RuntimeError(f'{command[0].name} exited {result.returncode}\n{result.stdout}\n{result.stderr}')
    return result.stdout


def main(package):
    source = Path(__file__).resolve().parent.parent
    with tempfile.TemporaryDirectory(prefix='CapsWriter 安装验证 ') as temp:
        helper_dir = Path(temp) / '图形程序'
        helper_dir.mkdir()
        root = Path(temp) / '后端安装'
        root.mkdir()
        for filename in ('batch_transcribe.exe', 'config_form.exe'):
            shutil.copyfile(package / filename, helper_dir / filename)
        for filename in ('config_client.py', 'config_server.py'):
            shutil.copyfile(source / filename, root / filename)
        # A legacy installation provides its own core package, but it does
        # not include the Windows server management modules from this update.
        legacy_tools = root / 'core' / 'tools'
        legacy_tools.mkdir(parents=True)
        (root / 'core' / '__init__.py').touch()
        (legacy_tools / '__init__.py').touch()
        shutil.copyfile(source / 'core' / 'tools' / 'progress_log.py', legacy_tools / 'progress_log.py')

        config = helper_dir / 'config_form.exe'
        initial = json.loads(run([config, 'dump'], root))
        if not initial['client']['sections'] or not initial['server']['sections']:
            raise RuntimeError('Configuration sections were not exported')
        with socket.socket() as listener:
            listener.bind(('127.0.0.1', 0))
            listener.listen()
            port = listener.getsockname()[1]
            payload = json.dumps({'updates': [
                {'id': 'ClientConfig.addr', 'value': '127.0.0.1'},
                {'id': 'ClientConfig.port', 'value': str(port)},
            ]})
            result = json.loads(run([config, 'apply'], root, data=payload))
            if not result.get('ok'):
                raise RuntimeError('Configuration changes were not applied')
            batch = helper_dir / 'batch_transcribe.exe'
            ready = run([batch, '--install-root', str(root), '--prepare', '--no-start-server'], root)
            if f'ready 127.0.0.1:{port}' not in ready:
                raise RuntimeError(f'Packaged batch did not read installed configuration\n{ready}')

        (root / '录音 样本.wav').touch()
        result = run([batch, '--install-root', str(root), str(root), '--dry-run'], root)
        if '待转录 1 个' not in result or '录音 样本.wav' not in result:
            raise RuntimeError(f'Packaged batch did not scan the Unicode path\n{result}')

        with socket.socket() as vacant:
            vacant.bind(('127.0.0.1', port))
            cold = subprocess.run(
                [batch, '--install-root', str(root), '--prepare', '--model', 'sensevoice'],
                cwd=root, capture_output=True, encoding='utf-8', timeout=35,
            )
            if cold.returncode != 1 or '旁边没有可执行的 start_server' not in cold.stdout:
                raise RuntimeError(f'Packaged batch could not prepare a legacy install\n{cold.stdout}\n{cold.stderr}')
    print('Packaged helpers passed config dump/apply, port probe, Unicode scan, and legacy startup preflight.')


if __name__ == '__main__':
    main(Path(sys.argv[1]).resolve())
