"""Dispatch the native Windows GUI's private runtime commands."""

import multiprocessing
import sys


def main(argv):
    for stream in (sys.stdin, sys.stdout, sys.stderr):
        if stream is not None:
            stream.reconfigure(encoding="utf-8")

    if argv[:1] == ["config"]:
        from core.tools.config_form import main as configure

        return configure(argv[1:])

    if argv[:1] == ["batch"]:
        from batch_transcribe import main as transcribe

        return transcribe(argv[1:])

    print("Usage: CapsWriterRuntime.exe batch|config ...", file=sys.stderr)
    return 2


if __name__ == "__main__":
    multiprocessing.freeze_support()
    raise SystemExit(main(sys.argv[1:]))
