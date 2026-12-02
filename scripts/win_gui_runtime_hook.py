"""Use UTF-8 for Windows GUI pipes and read installed configuration."""
import sys
from pathlib import Path

root = Path(sys.executable).resolve().parent
if Path(sys.executable).stem.lower() == 'batch_transcribe' and sys.argv[1:2] == ['--install-root'] and len(sys.argv) >= 3:
    root = Path(sys.argv[2]).resolve()
sys.path.insert(0, str(root))
if sys.stdin is not None:
    sys.stdin.reconfigure(encoding='utf-8')
for stream in (sys.stdout, sys.stderr):
    if stream is not None:
        stream.reconfigure(encoding='utf-8', line_buffering=True)
