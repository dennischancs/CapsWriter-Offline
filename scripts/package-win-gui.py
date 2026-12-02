"""Build and verify the Windows x64 GUI update ZIP."""

import argparse
from hashlib import file_digest
from pathlib import Path
from struct import unpack
import tempfile
from zipfile import ZIP_DEFLATED, ZipFile


REPO = Path(__file__).resolve().parents[1]
PYTHON_HELPERS = (
    "batch_transcribe.py",
    "capswriter_windows_server_guard.py",
    "capswriter_windows_server_job.py",
    "core/tools/config_form.py",
)
REQUIREMENTS = "requirements-win-gui.txt"
SERVER_OVERLAY = (
    "core/server/engines/windows_models.py",
    "core/server/engines/factory.py",
    "core/server/worker/check_model.py",
    "core/server/worker/model_loader.py",
    "core/server/worker/process_manager.py",
)


def check_exe(path):
    with path.open("rb") as executable:
        if executable.read(2) != b"MZ":
            raise ValueError(f"Missing Windows executable header: {path}")
        executable.seek(0x3C)
        offset = executable.read(4)
        if len(offset) != 4:
            raise ValueError(f"Truncated Windows executable header: {path}")
        executable.seek(unpack("<I", offset)[0])
        if executable.read(6) != b"PE\x00\x00\x64\x86":
            raise ValueError(f"Expected a Windows x64 executable: {path}")


def sha256(path):
    with path.open("rb") as stream:
        return file_digest(stream, "sha256").hexdigest()


def package_gui(gui, output):
    files = {
        "CapsWriter.exe": gui,
        **{name: REPO / name for name in (*PYTHON_HELPERS, *SERVER_OVERLAY)},
        REQUIREMENTS: REPO / REQUIREMENTS,
        "README.md": REPO / "docs/windows-gui-install.md",
        "windows-qwen-models.md": REPO / "docs/windows-qwen-models.md",
    }
    for name, path in files.items():
        if not path.is_file() or not path.stat().st_size:
            raise ValueError(f"Missing or empty package member {name}: {path}")
        if name == "CapsWriter.exe":
            check_exe(path)
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        candidate = Path(temp) / output.name
        with ZipFile(candidate, "w", ZIP_DEFLATED) as archive:
            for name, path in files.items():
                archive.write(path, name)
        with ZipFile(candidate) as archive:
            if archive.namelist() != list(files):
                raise ValueError("The ZIP member list differs from the update package")
            for name, path in files.items():
                with archive.open(name) as member:
                    if file_digest(member, "sha256").hexdigest() != sha256(path):
                        raise ValueError(f"Packaged member differs from {path}")
        candidate.replace(output)
    print(f"{output} ({output.stat().st_size:,} bytes)")
    print(f"SHA-256: {sha256(output)}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--gui", type=Path, required=True, help="Built Windows x64 CapsWriter executable")
    parser.add_argument("--output", type=Path, required=True, help="Destination ZIP")
    options = parser.parse_args()
    try:
        package_gui(options.gui, options.output)
    except (OSError, ValueError) as error:
        parser.exit(1, f"Packaging failed: {error}\n")


if __name__ == "__main__":
    main()
