"""Build the x64 Windows helper and package it as a native RCDATA payload."""

import argparse
from contextlib import contextmanager
import ctypes
import os
from pathlib import Path, PurePosixPath
import shutil
import site
import struct
import subprocess
import sys


ROOT = Path(__file__).resolve().parent.parent
RUNNER = "CapsWriterRuntime"
SERVER_OVERLAY = (
    "core/server/engines/factory.py",
    "core/server/engines/windows_models.py",
    "core/server/worker/check_model.py",
    "core/server/worker/model_loader.py",
    "core/server/worker/process_manager.py",
)
HEADER = b"CAPSRT01"
MAX_FILE_SIZE = 1 << 29


def build_runner(work):
    command = [
        sys.executable, "-m", "PyInstaller", "--noconfirm", "--onedir", "--console", "--noupx",
        "--name", RUNNER, "--paths", str(ROOT), "--distpath", str(work / "dist"),
        "--workpath", str(work / "pyinstaller"), "--specpath", str(work),
        "--icon", str(ROOT / "win32/CapsWriter/assets/icon.ico"),
    ]
    # The shared code also serves the realtime client and the subtitle CLI.
    # Keep these optional paths out of the GUI even if installed in the venv.
    for package in (
        "config_client", "config_server", "core.client.app", "tkinter", "tkinterdnd2",
        "pystray", "PIL", "numpy", "typer",
    ):
        command.extend(("--exclude-module", package))
    # Prefer the OpenSSL pair shipped with the Python being frozen. DLLs with
    # identical names on the build machine's PATH can use incompatible exports.
    for directory in (Path(sys.base_prefix) / "DLLs", Path(sys.base_prefix) / "Library/bin"):
        ssl = directory / "libssl-3-x64.dll"
        crypto = directory / "libcrypto-3-x64.dll"
        if ssl.is_file() and crypto.is_file():
            for library in (ssl, crypto):
                command.extend(("--add-binary", f"{library}:."))
            break
    for relative in SERVER_OVERLAY:
        source = ROOT / relative
        destination = "server_overlay/" + PurePosixPath(relative).parent.as_posix()
        command.extend(("--add-data", f"{source}:{destination}"))
    subprocess.run([*command, str(ROOT / "scripts/win-gui-runtime.py")], cwd=ROOT, check=True)
    return work / "dist" / RUNNER


def add_runtime_notices(runtime):
    licenses = runtime / "licenses"
    licenses.mkdir(exist_ok=True)
    shutil.copyfile(ROOT / "LICENSE", licenses / "CapsWriter-MIT.txt")
    for name in ("LICENSE_PYTHON.txt", "LICENSE.txt", "LICENSE"):
        source = Path(sys.base_prefix) / name
        if source.is_file():
            shutil.copyfile(source, licenses / "Python-LICENSE.txt")
            break
    else:
        raise RuntimeError(f"Python license missing from {sys.base_prefix}")
    # Use the build environment's package paths so a venv does not pick up
    # notices from packages in an excluded base installation.
    for directory in map(Path, site.getsitepackages()):
        if not directory.is_dir():
            continue
        for metadata in directory.glob("*.dist-info"):
            name = metadata.name[:-len(".dist-info")]
            for license_file in metadata.rglob("*"):
                if not license_file.is_file() or not license_file.name.upper().startswith(("LICENSE", "COPYING", "NOTICE")):
                    continue
                target = licenses / "python-packages" / name / license_file.relative_to(metadata)
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(license_file, target)


@contextmanager
def windows_compressor():
    cabinet = ctypes.WinDLL("cabinet.dll", use_last_error=True)
    size = ctypes.c_size_t
    pointer = ctypes.c_void_p
    create = cabinet.CreateCompressor
    create.argtypes = [ctypes.c_ulong, pointer, ctypes.POINTER(pointer)]
    compress = cabinet.Compress
    compress.argtypes = [pointer, ctypes.c_char_p, size, pointer, size, ctypes.POINTER(size)]
    close = cabinet.CloseCompressor
    close.argtypes = [pointer]
    handle = pointer()
    # COMPRESS_ALGORITHM_XPRESS_HUFF, in default buffered mode.
    if not create(4, None, ctypes.byref(handle)):
        raise ctypes.WinError(ctypes.get_last_error())

    def encode(data):
        if len(data) < 128:
            return data
        output = ctypes.create_string_buffer(len(data) - 1)
        written = size()
        if compress(handle, data, len(data), output, len(output), ctypes.byref(written)):
            return output.raw[:written.value]
        error = ctypes.get_last_error()
        if error != 122:  # ERROR_INSUFFICIENT_BUFFER: raw representation is smaller.
            raise ctypes.WinError(error)
        return data

    try:
        yield encode
    finally:
        close(handle)


def build_payload(runtime, output):
    paths = sorted((path for path in runtime.rglob("*") if path.is_file()), key=lambda p: p.as_posix().casefold())
    pending = output.with_suffix(output.suffix + ".part")
    try:
        with windows_compressor() as compress, pending.open("wb") as archive:
            archive.write(struct.pack("<8sI", HEADER, len(paths)))
            for path in paths:
                relative = path.relative_to(runtime).as_posix().encode("utf-8")
                if path.stat().st_size > MAX_FILE_SIZE:
                    raise RuntimeError(f"Runtime file exceeds {MAX_FILE_SIZE} bytes: {path}")
                raw = path.read_bytes()
                packed = compress(raw)
                archive.write(struct.pack("<III", len(relative), len(raw), len(packed)))
                archive.write(relative)
                archive.write(packed)
        pending.replace(output)
    finally:
        pending.unlink(missing_ok=True)
    print(f"Built {output} ({output.stat().st_size:,} bytes from {len(paths)} files)")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    options = parser.parse_args()
    if os.name != "nt" or struct.calcsize("P") != 8:
        parser.error("A 64-bit Windows Python is required")
    output = options.output.resolve()
    output.parent.mkdir(parents=True, exist_ok=True)
    runtime = build_runner(output.parent)
    add_runtime_notices(runtime)
    build_payload(runtime, output)


if __name__ == "__main__":
    main()
