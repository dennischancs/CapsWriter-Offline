"""Exercise the packaged Windows GUI with a real Qwen3-ASR 1.7B 4bit model."""

import argparse
import importlib.util
import json
import os
from pathlib import Path
import re
import shutil
import socket
import tempfile
from _winapi import CreateJunction

import psutil
import win32con
import win32gui


def load_gui_helpers():
    path = Path(__file__).with_name("smoke-win-gui-helpers.py")
    spec = importlib.util.spec_from_file_location("smoke_win_gui_helpers", path)
    helpers = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(helpers)
    return helpers


def set_setting(config, name, value):
    text = config.read_text(encoding="utf-8-sig")
    text, count = re.subn(rf"(?m)^(    {name}\s*=\s*)[^#\r\n]+", rf"\g<1>{value} ", text, count=1)
    if count != 1:
        raise ValueError(f"{config.name} has no {name} setting")
    config.write_text(text, encoding="utf-8")


def create_installation(installation, root, exe):
    root.mkdir()
    for name in ("core", "internal", "assets", "LLM"):
        source = installation / name
        if source.is_dir():
            shutil.copytree(source, root / name, ignore=shutil.ignore_patterns("__pycache__"))
    for name in ("config_server.py", "config_client.py", "start_server.exe", "FFmpeg.exe"):
        shutil.copy2(installation / name, root / name)
    for name in ("hot.txt", "hot-server.txt", "hot-rule.txt"):
        (root / name).touch()
    model = Path("models/Qwen3-ASR/Qwen3-ASR-1.7B-4bit")
    for weight in ("qwen3_asr_encoder_frontend.onnx", "qwen3_asr_encoder_backend.onnx", "qwen3_asr_llm.gguf"):
        path = installation / model / weight
        if not path.is_file() or path.stat().st_size == 0:
            raise ValueError(f"Missing 4bit model file: {path}")
    (root / model.parent).mkdir(parents=True)
    CreateJunction(str(installation / model), str(root / model))
    shutil.copy2(exe, root / "CapsWriter.exe")


def listener_pid(port):
    return next((entry.pid for entry in psutil.net_connections(kind="tcp4")
                 if entry.laddr.port == port and entry.status == psutil.CONN_LISTEN), None)


def exercise(exe, installation, audio, temporary):
    smoke = load_gui_helpers()
    root = temporary / "Original installation"
    create_installation(installation, root, exe)
    media = temporary / audio.name
    shutil.copy2(audio, media)
    with socket.socket() as reservation:
        reservation.bind(("127.0.0.1", 0))
        port = reservation.getsockname()[1]
    client = root / "config_client.py"
    server = root / "config_server.py"
    for config in (client, server):
        set_setting(config, "addr", "'127.0.0.1'")
        set_setting(config, "port", repr(str(port)))
    set_setting(server, "enable_tray", "False")
    for suffix in ("srt", "txt", "json"):
        set_setting(client, f"file_save_{suffix}", "True")
    set_setting(client, "udp_broadcast", "False")
    config_before = server.read_bytes()

    cache = temporary / "LocalAppData"
    env = {name: value for name, value in os.environ.items() if not name.upper().startswith(("CAPSWRITER_", "PYTHON"))}
    env["LOCALAPPDATA"] = str(cache)
    with smoke.desktop_process(root / "CapsWriter.exe", root, env) as (process, pid):
        frame, log = smoke.window_and_log(pid)
        try:
            combo = win32gui.GetDlgItem(frame, smoke.IDC_MODEL)
            assert smoke.message(combo, win32con.CB_GETCOUNT) == 2, "Expected Auto and one installed model"
            assert smoke.model_option(combo, "Qwen3-ASR 1.7B 4bit") is not None
            smoke.wait_for("4bit model did not become ready", lambda: "后台服务端已就绪" in smoke.window_text(log), 180)
            first = smoke.wait_for("4bit service did not listen", lambda: listener_pid(port))
            model_stamp = root / "logs/loaded_model.txt"
            assert model_stamp.read_text(encoding="utf-8").strip() == "qwen_asr:legacy"

            def model_log_found():
                logs = list((cache / "CapsWriter/server").rglob("server_latest.log"))
                logs.append(root / "logs/server_latest.log")
                for path in logs:
                    if path.is_file():
                        text = path.read_text(encoding="utf-8", errors="replace")
                        if "Qwen3-ASR-1.7B-4bit" in text and "Q4_K - Medium" in text:
                            return True
                return False

            smoke.wait_for("Server log did not identify the renamed Q4_K_M model", model_log_found, 10)
            print(f"PASS automatic warm-up loaded Qwen3-ASR 1.7B Q4_K_M (PID {first})", flush=True)

            edit, = (hwnd for hwnd in smoke.children(frame) if win32gui.GetClassName(hwnd) == "Edit"
                     and win32gui.GetWindowLong(hwnd, win32con.GWL_EXSTYLE) & win32con.WS_EX_ACCEPTFILES)
            smoke.set_text(edit, str(media))
            smoke.click_button(frame, smoke.IDC_START)
            start = win32gui.GetDlgItem(frame, smoke.IDC_START)
            smoke.wait_for("Batch did not finish successfully", lambda: win32gui.IsWindowEnabled(start)
                           and "完成 (" in smoke.window_text(log), 240)
            assert "-->" in media.with_suffix(".srt").read_text(encoding="utf-8-sig")
            assert media.with_suffix(".txt").read_text(encoding="utf-8-sig").strip()
            result = json.loads(media.with_suffix(".json").read_text(encoding="utf-8-sig"))
            assert result["tokens"] and result["timestamps"]
            assert listener_pid(port) == first, "Batch restarted the warm service"
            assert any(smoke.window_text(hwnd) == "Ready" for hwnd in smoke.children(frame))
            assert server.read_bytes() == config_before, "GUI unexpectedly rewrote the server configuration"
            print("PASS actual audio produced SRT, TXT and JSON and kept the service ready", flush=True)

            owned_servers = [entry for entry in psutil.process_iter(["name", "exe"])
                             if (entry.info["name"] or "").lower() == "start_server.exe" and entry.info["exe"]
                             and Path(entry.info["exe"]).is_relative_to(temporary)]
            assert any(entry.pid == first for entry in owned_servers)
            smoke.quit_from_tray(frame, process)
            smoke.wait_for("GUI exit left the server running", lambda: not listener_pid(port)
                           and not any(entry.is_running() for entry in owned_servers), 10)
            print(f"PASS tray exit reaped {len(owned_servers)} server processes and closed port {port}", flush=True)
        except Exception:
            if win32gui.IsWindow(log):
                print(smoke.window_text(log), flush=True)
            logfile = root / "logs/batch_server.log"
            if logfile.is_file():
                print(logfile.read_text(encoding="utf-8", errors="replace")[-5000:], flush=True)
            raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path, help="CapsWriter.exe from the Windows GUI update ZIP")
    parser.add_argument("installation", type=Path, help="Installed backend with FFmpeg.exe and the renamed 4bit model")
    parser.add_argument("audio", type=Path, help="Speech audio to transcribe, preferably a short sample")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="CapsWriter 真实转录 ") as temporary:
        exercise(args.exe.resolve(), args.installation.resolve(), args.audio.resolve(), Path(temporary))


if __name__ == "__main__":
    main()
