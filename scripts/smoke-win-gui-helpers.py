"""Verify the packaged Windows scripts in a fresh installation directory."""
import json
from pathlib import Path
import re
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
    executables = {path.relative_to(package).as_posix() for path in package.rglob('*.exe')}
    if executables != {'CapsWriter.exe'}:
        raise RuntimeError(f'Expected only the CapsWriter GUI executable: {executables}')
    with tempfile.TemporaryDirectory(prefix='CapsWriter 安装验证 ') as temp:
        root = Path(temp) / '后端安装'
        root.mkdir()
        for path in (*package.rglob('*.py'), package / 'requirements-win-gui.txt'):
            destination = root / path.relative_to(package)
            destination.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(path, destination)
        for filename in ('config_client.py', 'config_server.py'):
            shutil.copyfile(source / filename, root / filename)
        server_config = root / 'config_server.py'
        # A v2.6 configuration has no Windows variant field yet.
        legacy_config = re.sub(r'(?m)^ +qwen_gguf_variant = .*\n', '', server_config.read_text(encoding='utf-8'))
        server_config.write_text(legacy_config, encoding='utf-8')
        # Simulate the package markers supplied by the base installation.
        legacy_tools = root / 'core' / 'tools'
        (root / 'core' / '__init__.py').touch()
        (legacy_tools / '__init__.py').touch()

        python = Path(sys.executable)
        config = [python, '-X', 'utf8', '-m', 'core.tools.config_form']
        batch = [python, '-X', 'utf8', root / 'batch_transcribe.py', '--install-root', str(root)]
        initial = json.loads(run([*config, 'dump'], root))
        if not initial['client']['sections'] or not initial['server']['sections']:
            raise RuntimeError('Configuration sections were not exported')
        with socket.socket() as listener:
            listener.bind(('127.0.0.1', 0))
            listener.listen()
            port = listener.getsockname()[1]
            payload = json.dumps({'updates': [
                {'id': 'ClientConfig.addr', 'value': '127.0.0.1'},
                {'id': 'ClientConfig.port', 'value': str(port)},
                {'id': 'ServerConfig.qwen_gguf_variant', 'value': '0.6b-mxfp4'},
            ]})
            result = json.loads(run([*config, 'apply'], root, data=payload))
            if not result.get('ok'):
                raise RuntimeError('Configuration changes were not applied')
            saved = server_config.read_text(encoding='utf-8')
            restored, inserted = re.subn(r"(?m)^ +qwen_gguf_variant = '0\.6b-mxfp4'\n", '', saved)
            if inserted != 1 or restored != legacy_config:
                raise RuntimeError('Adding the Windows model variant changed unrelated server settings')
            ready = run([*batch, '--prepare', '--no-start-server'], root)
            if f'ready 127.0.0.1:{port}' not in ready:
                raise RuntimeError(f'Packaged batch did not read installed configuration\n{ready}')

        (root / '录音 样本.wav').touch()
        result = run([*batch, str(root), '--dry-run'], root)
        if '待转录 1 个' not in result or '录音 样本.wav' not in result:
            raise RuntimeError(f'Packaged batch did not scan the Unicode path\n{result}')

        with socket.socket() as vacant:
            vacant.bind(('127.0.0.1', port))
            cold = subprocess.run(
                [*batch, '--prepare', '--no-start-server'],
                cwd=root, capture_output=True, encoding='utf-8', timeout=35,
            )
            if cold.returncode != 1 or f'not-ready 127.0.0.1:{port}' not in cold.stdout:
                raise RuntimeError(f'Packaged batch did not report an unavailable server\n{cold.stdout}\n{cold.stderr}')
    print('Packaged Python scripts passed config dump/apply, Windows model selection, port probe, and Unicode scan.')


if __name__ == '__main__':
    main(Path(sys.argv[1]).resolve())
