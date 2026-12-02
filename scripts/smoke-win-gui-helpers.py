"""Smoke test the packaged Windows GUI with temporary installations."""

import argparse
import base64
from contextlib import contextmanager
import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
import uuid
import winreg
from zipfile import ZipFile

import commctrl
import psutil
from websockets.sync.client import connect
from websockets.sync.server import serve
import win32api
import win32con
import win32event
import win32gui
import win32job
import win32process
import win32service


IDC_START = 1003
IDC_SETTINGS_SAVE = 1005
IDC_MODEL = 1006
IDC_SETTINGS_RELOAD = 1008
ID_TRAY_SHOW = 2000
ID_TRAY_ASK_ON_CLOSE = 2004
ID_TRAY_QUIT = 2005
ID_CLOSE_TO_TRAY = 100
TDM_CLICK_BUTTON = win32con.WM_USER + 102
TDM_CLICK_VERIFICATION = win32con.WM_USER + 113
TRANSCRIPT = "独立运行通过。"
QWEN_6BIT = "qwen_asr:1.7b-6bit"
QWEN_MXFP4 = "qwen_asr:0.6b-mxfp4"

# Run as a separate process with the same entry-point name and model selection
# contract as the real backend. The tiny files in this fixture are not weights.
MOCK_START_SERVER = '''import logging
import os
from pathlib import Path

from websockets.sync.server import serve
from config_server import ModelPaths, Qwen3ASRGGUFArgs, ServerConfig
from core.server.engines.windows_models import configured_model, model_files_ready, qwen_model_files


def report_model(connection):
    connection.send(model)
    connection.close()


root = Path.cwd()
engine, preference = configured_model(ServerConfig)
if engine == "qwen_asr":
    variant, files = qwen_model_files(root, ModelPaths, Qwen3ASRGGUFArgs, preference)
    if not model_files_ready(files):
        raise RuntimeError(f"Missing model fixture files for {variant}: {files}")
    model = f"{engine}:{variant}"
else:
    model = engine
logging.getLogger("fixture").setLevel(logging.CRITICAL)
with serve(report_model, ServerConfig.addr, int(ServerConfig.port),
           subprotocols=["binary"], logger=logging.getLogger("fixture")) as server:
    (root / "logs" / "loaded_model.txt").write_text(model, encoding="utf-8")
    with (root / "listening-pids.log").open("a", encoding="utf-8") as log:
        print(os.getpid(), model, file=log)
    server.serve_forever()
'''

send_timeout = ctypes.WinDLL("user32", use_last_error=True).SendMessageTimeoutW
send_timeout.restype = wintypes.LPARAM
send_timeout.argtypes = (
    wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM,
    wintypes.UINT, wintypes.UINT, ctypes.POINTER(ctypes.c_size_t),
)


def message(hwnd, kind, wparam=0, lparam=0):
    result = ctypes.c_size_t()
    if not send_timeout(hwnd, kind, wparam, lparam, 3, 2000, ctypes.byref(result)):
        raise ctypes.WinError(ctypes.get_last_error())
    return result.value


def window_text(hwnd):
    length = message(hwnd, win32con.WM_GETTEXTLENGTH)
    buffer = ctypes.create_unicode_buffer(length + 1)
    message(hwnd, win32con.WM_GETTEXT, len(buffer), ctypes.addressof(buffer))
    return buffer.value


def set_text(hwnd, value):
    buffer = ctypes.create_unicode_buffer(value)
    if not message(hwnd, win32con.WM_SETTEXT, 0, ctypes.addressof(buffer)):
        raise RuntimeError(f"Failed to type {value!r}")
    assert window_text(hwnd) == value


def children(hwnd):
    handles = []
    win32gui.EnumChildWindows(hwnd, lambda child, _: handles.append(child) or True, None)
    return handles


def wait_for(label, check, seconds=30):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if value := check():
            return value
        time.sleep(0.05)
    raise TimeoutError(label)


@contextmanager
def desktop_process(exe, cwd, env, *, isolated=True):
    """Contain the GUI and its children, optionally on a desktop we never activate."""
    name = "CapsWriterSmoke" + uuid.uuid4().hex
    original = win32service.GetThreadDesktop(win32api.GetCurrentThreadId()) if isolated else None
    desktop = win32service.CreateDesktop(name, 0, win32con.GENERIC_ALL, None) if isolated else None
    try:
        startup = win32process.STARTUPINFO()
        if desktop:
            startup.lpDesktop = name
        job = win32job.CreateJobObject(None, name)
        limits = win32job.QueryInformationJobObject(job, win32job.JobObjectExtendedLimitInformation)
        limits["BasicLimitInformation"]["LimitFlags"] = (
            win32job.JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | win32job.JOB_OBJECT_LIMIT_BREAKAWAY_OK
        )
        win32job.SetInformationJobObject(job, win32job.JobObjectExtendedLimitInformation, limits)
        process, thread, pid, _ = win32process.CreateProcess(
            str(exe), subprocess.list2cmdline([str(exe)]), None, None, False,
            win32con.CREATE_SUSPENDED | win32con.CREATE_UNICODE_ENVIRONMENT, env, str(cwd), startup,
        )
        try:
            win32job.AssignProcessToJobObject(job, process)
            win32process.ResumeThread(thread)
            if desktop:
                desktop.SetThreadDesktop()
            yield process, pid
        finally:
            if win32event.WaitForSingleObject(process, 0) != win32event.WAIT_OBJECT_0:
                win32process.TerminateProcess(process, 1)
                win32event.WaitForSingleObject(process, 5000)
            job.Close()
            thread.Close()
            process.Close()
            if original:
                original.SetThreadDesktop()
    finally:
        if desktop:
            desktop.CloseDesktop()


def windows_for(pid):
    handles = []

    def collect(hwnd, _):
        if win32process.GetWindowThreadProcessId(hwnd)[1] == pid:
            handles.append(hwnd)
        return True

    win32gui.EnumWindows(collect, None)
    return handles


def frame_on(pid):
    for hwnd in windows_for(pid):
        if (win32gui.GetClassName(hwnd) == "CapsWriterMainWnd"
                and win32gui.IsWindowVisible(hwnd)):
            return hwnd
    return None


def click_button(frame, command):
    hwnd = win32gui.GetDlgItem(frame, command)
    assert win32gui.IsWindowVisible(hwnd) and win32gui.IsWindowEnabled(hwnd), command
    # The test desktop cannot take focus. Send the native button notification.
    message(frame, win32con.WM_COMMAND, command, hwnd)


def switch_tab(tab, index, visible_control):
    message(tab, commctrl.TCM_SETCURFOCUS, index)
    wait_for(f"Tab {index} did not show its controls", lambda: win32gui.IsWindowVisible(visible_control), 5)


def verify_settings(frame, controls, root, port, tab):
    reload_button = win32gui.GetDlgItem(frame, IDC_SETTINGS_RELOAD)
    switch_tab(tab, 1, reload_button)
    edits = [hwnd for hwnd in controls
             if win32gui.GetClassName(hwnd) == "Edit" and win32gui.IsWindowVisible(hwnd)]

    def threshold():
        return next((hwnd for hwnd in edits
                     if window_text(hwnd) == "0.3" and win32gui.IsWindowEnabled(hwnd)), None)

    field = wait_for("Settings did not read the original threshold", threshold)
    assert "127.0.0.1" in [window_text(hwnd) for hwnd in edits]
    assert str(port) in [window_text(hwnd) for hwnd in edits]
    save_button = win32gui.GetDlgItem(frame, IDC_SETTINGS_SAVE)
    wait_for("Settings Save did not become available", lambda: win32gui.IsWindowEnabled(save_button))
    set_text(field, "0.47")
    click_button(frame, IDC_SETTINGS_SAVE)
    config = root / "config_client.py"
    wait_for("Settings did not write the threshold", lambda: re.search(
        r"(?m)^\s*threshold\s*=\s*0\.47\b", config.read_text(encoding="utf-8")))
    wait_for("Settings Reload remained disabled", lambda: win32gui.IsWindowEnabled(reload_button))
    set_text(field, "0.99")
    click_button(frame, IDC_SETTINGS_RELOAD)
    wait_for("Settings did not reload the saved threshold", lambda: window_text(field) == "0.47")
    print("PASS GUI settings read, saved, and reloaded the original installation's configuration", flush=True)


def mock_transcription(received, connection):
    for raw in connection:
        request = json.loads(raw)
        received.extend(base64.b64decode(request["data"], validate=True))
        if request["is_final"]:
            now = time.time()
            connection.send(json.dumps({
                "task_id": request["task_id"], "is_final": True, "duration": 0.5,
                "time_start": request["time_start"], "time_submit": now, "time_complete": now,
                "text": TRANSCRIPT, "text_accu": TRANSCRIPT, "tokens": list(TRANSCRIPT),
                "timestamps": [0.05 * i for i in range(len(TRANSCRIPT))],
            }))


def point_to_mock(root, port):
    for name in ("config_client.py", "config_server.py"):
        config = root / name
        content, count = re.subn(r"(?m)^(    port\s*=\s*)['\"]\d+['\"]",
                                 rf"\g<1>'{port}'", config.read_text(encoding="utf-8"), count=1)
        if count != 1:
            raise ValueError(f"{name} has no quoted port setting")
        config.write_text(content, encoding="utf-8")


def exercise(package, upstream, ffmpeg, temporary):
    with ZipFile(upstream) as archive:
        archive.extractall(temporary)
    root = temporary / "CapsWriter-Offline"
    for name in ("start_client.exe", "start_server.exe", "config_client.py", "config_server.py"):
        assert (root / name).is_file(), name
    exe = root / "CapsWriter.exe"
    media_tool = root / "FFmpeg.exe"
    assert not exe.exists() and not media_tool.exists()
    shutil.copy2(package / exe.name, exe)
    # Exercise a real compressed audio input outside the application directory.
    media = temporary / "中文 音频.mp3"
    shutil.copy2(root / "models" / "demo.mp3", media)
    env = {key: value for key, value in os.environ.items() if not key.upper().startswith("PYTHON")}
    env["PATH"] = win32api.GetSystemDirectory()
    env["LOCALAPPDATA"] = str(temporary / "Local AppData")
    received = bytearray()
    with serve(lambda conn: mock_transcription(received, conn), "127.0.0.1", 0,
               subprotocols=["binary"]) as server:
        port = server.socket.getsockname()[1]
        point_to_mock(root, port)
        worker = threading.Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            verify_gui(exe, temporary, env, root, port, media, media_tool, ffmpeg, received)
        finally:
            server.shutdown()
            worker.join(5)


def verify_gui(exe, cwd, env, root, port, media, media_tool, ffmpeg, received):
    with desktop_process(exe, cwd, env) as (process, pid):
        frame = None
        log = None
        try:
            frame = wait_for("CapsWriter did not open from the original installation", lambda: frame_on(pid))
            assert message(frame, win32con.WM_GETICON, 0) and message(frame, win32con.WM_GETICON, 1)
            print("PASS the copied executable started with its window icons and a System32-only PATH", flush=True)
            controls = children(frame)
            edit, = (hwnd for hwnd in controls if win32gui.GetClassName(hwnd) == "Edit"
                     and win32gui.GetWindowLong(hwnd, win32con.GWL_EXSTYLE) & win32con.WS_EX_ACCEPTFILES)
            log, = (hwnd for hwnd in controls if win32gui.GetClassName(hwnd) == "Edit"
                    and win32gui.GetWindowLong(hwnd, win32con.GWL_STYLE) & win32con.ES_READONLY)
            tab, = (hwnd for hwnd in controls if win32gui.GetClassName(hwnd) == "SysTabControl32")
            start = win32gui.GetDlgItem(frame, IDC_START)
            wait_for("Automatic prepare did not reuse the existing connection",
                     lambda: "后台服务端已就绪" in window_text(log) and win32gui.IsWindowEnabled(start))
            print("PASS automatic prepare reused the service listening on the isolated port", flush=True)

            verify_settings(frame, controls, root, port, tab)
            switch_tab(tab, 0, start)
            set_text(edit, f'"{media}"')
            click_button(frame, IDC_START)
            wait_for("Missing FFmpeg.exe did not produce the installation instruction", lambda:
                     "请将 FFmpeg.exe 放在 CapsWriter 安装目录中" in window_text(log)
                     and win32gui.IsWindowEnabled(start))
            assert not received and not media.with_suffix(".srt").exists()
            print("PASS missing FFmpeg.exe produces instructions and leaves the task ready to retry", flush=True)

            shutil.copy2(ffmpeg, media_tool)
            click_button(frame, IDC_START)
            wait_for("Transcription did not finish",
                     lambda: media.with_suffix(".json").is_file() and win32gui.IsWindowEnabled(start), 60)
            assert received and any(received), "No decoded audio arrived"
            assert TRANSCRIPT.rstrip("。") in media.with_suffix(".srt").read_text(encoding="utf-8-sig")
            assert TRANSCRIPT in media.with_suffix(".txt").read_text(encoding="utf-8-sig")
            output = json.loads(media.with_suffix(".json").read_text(encoding="utf-8-sig"))
            assert output["tokens"] == list(TRANSCRIPT), output
            print("PASS the GUI decoded MP3 with the installation's FFmpeg.exe and produced SRT, TXT and JSON",
                  flush=True)
            message(frame, win32con.WM_COMMAND, ID_TRAY_QUIT)
            assert win32event.WaitForSingleObject(process, 5000) == win32event.WAIT_OBJECT_0
            assert win32process.GetExitCodeProcess(process) == 0
        except Exception:
            for hwnd in windows_for(pid):
                print(f"Window {win32gui.GetClassName(hwnd)}: {window_text(hwnd)}", flush=True)
            if log and win32gui.IsWindow(log):
                print(window_text(log), flush=True)
            raise


@contextmanager
def close_preference():
    """Restore the current user's close preference even if the dialog check fails."""
    name = "CloseBehavior"
    with winreg.CreateKey(winreg.HKEY_CURRENT_USER, r"Software\CapsWriter") as key:
        try:
            previous = winreg.QueryValueEx(key, name)
        except FileNotFoundError:
            previous = None
        winreg.SetValueEx(key, name, 0, winreg.REG_DWORD, 0)
        try:
            yield key
        finally:
            if previous is None:
                winreg.DeleteValue(key, name)
            else:
                value, kind = previous
                winreg.SetValueEx(key, name, 0, kind, value)


def qwen_model_directory(root, variant):
    return root / "models" / "Qwen3-ASR" / f"Qwen3-ASR-{variant}"


def create_model_fixture(root, exe, port):
    from pip._vendor.distlib.scripts import ScriptMaker

    checkout = Path(__file__).resolve().parents[1]
    for name in ("config_client.py", "config_server.py", "core/server/app.py",
                 "core/server/engines/windows_models.py"):
        (root / name).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(checkout / name, root / name)
    shutil.copy2(exe, root / "CapsWriter.exe")
    point_to_mock(root, port)
    server_config = root / "config_server.py"
    server_config.write_text(server_config.read_text(encoding="utf-8").replace(
        "addr = '0.0.0.0'", "addr = '127.0.0.1'", 1), encoding="utf-8")
    for variant in ("1.7B-6bit", "1.7B-4bit", "0.6B-MXFP4"):
        model = qwen_model_directory(root, variant)
        model.mkdir(parents=True)
        for name in ("qwen3_asr_encoder_frontend.onnx", "qwen3_asr_encoder_backend.onnx", "qwen3_asr_llm.gguf"):
            (model / name).write_bytes(b"test fixture")
    (root / "logs").mkdir()
    # The launcher runs this named script as a separate Python process, so
    # listener identity and parent/child cleanup can be verified independently.
    scripts = root / "launcher"
    scripts.mkdir()
    (scripts / "start_server.py").write_text(
        "#!python\nimport subprocess\nimport sys\nfrom pathlib import Path\n"
        "sys.exit(subprocess.call([sys.executable, str(Path.cwd() / 'start_server.py')]))\n",
        encoding="utf-8",
    )
    (root / "start_server.py").write_text(MOCK_START_SERVER, encoding="utf-8")
    maker = ScriptMaker(str(scripts), str(root))
    maker.executable = subprocess.list2cmdline([sys.executable])
    maker.force = True
    launcher, = maker.make("start_server.py")
    assert Path(launcher) == root / "start_server.exe"


def listener_report(root, port, model):
    try:
        lines = (root / "listening-pids.log").read_text(encoding="utf-8").splitlines()
        pid, reported = lines[-1].split()
        if reported != model:
            return None
        with connect(f"ws://127.0.0.1:{port}", subprotocols=["binary"], open_timeout=0.5) as connection:
            return int(pid) if connection.recv(timeout=0.5) == model else None
    except (OSError, TimeoutError, IndexError, ValueError):
        return None


def window_and_log(pid):
    frame = wait_for("CapsWriter window did not open", lambda: frame_on(pid))
    log, = (hwnd for hwnd in children(frame) if win32gui.GetClassName(hwnd) == "Edit"
            and win32gui.GetWindowLong(hwnd, win32con.GWL_STYLE) & win32con.ES_READONLY)
    return frame, log


def model_option(combo, name):
    label = ctypes.create_unicode_buffer(name)
    index = message(combo, win32con.CB_FINDSTRINGEXACT, -1, ctypes.addressof(label))
    return index if index < message(combo, win32con.CB_GETCOUNT) else None


def verify_switch(frame, log, root, port):
    wait_for("Automatic preparation did not complete", lambda: "后台服务端已就绪" in window_text(log), 60)
    first = wait_for("Expected automatic 1.7B 6bit listener", lambda: listener_report(root, port, QWEN_6BIT))
    old_listener = win32api.OpenProcess(win32con.SYNCHRONIZE, False, first)
    try:
        combo = win32gui.GetDlgItem(frame, IDC_MODEL)
        assert model_option(combo, "Qwen3-ASR 1.7B 4bit") is not None, "The renamed 4bit directory was not detected"
        index = model_option(combo, "Qwen3-ASR 0.6B MXFP4")
        assert index is not None, "Installed model was missing from the list"
        assert message(combo, win32con.CB_SETCURSEL, index) == index
        message(frame, win32con.WM_COMMAND, IDC_MODEL | (win32con.CBN_SELENDOK << 16), combo)
        current = wait_for("MXFP4 listener did not start", lambda: listener_report(root, port, QWEN_MXFP4), 60)
        assert current != first
        assert win32event.WaitForSingleObject(old_listener, 5000) == win32event.WAIT_OBJECT_0
        wait_for("The GUI did not report that the selected model was ready",
                 lambda: f"模型已就绪 {QWEN_MXFP4}" in window_text(log) and win32gui.IsWindowEnabled(
                     win32gui.GetDlgItem(frame, IDC_START)))
        print("PASS the model control switched automatic 1.7B 6bit to 0.6B MXFP4 and reaped the old listener",
              flush=True)
        return current
    finally:
        old_listener.Close()


def verify_minimize(frame, pid, root, port, listener, close_key):
    win32gui.PostMessage(frame, win32con.WM_CLOSE, 0, 0)

    def close_dialog():
        return next((hwnd for hwnd in windows_for(pid) if win32gui.IsWindowVisible(hwnd)
                     and win32gui.GetClassName(hwnd) == "#32770"
                     and win32gui.GetWindow(hwnd, win32con.GW_OWNER) == frame), None)

    try:
        dialog = wait_for("First close did not ask for a choice", close_dialog, 10)
    except TimeoutError as exc:
        preference = winreg.QueryValueEx(close_key, "CloseBehavior")
        raise TimeoutError(f"{exc} (frame visible: {bool(win32gui.IsWindowVisible(frame))}, "
                           f"CloseBehavior: {preference[0]})") from exc
    message(dialog, TDM_CLICK_VERIFICATION, 1)
    win32gui.PostMessage(dialog, TDM_CLICK_BUTTON, ID_CLOSE_TO_TRAY, 0)
    wait_for("Close did not hide the window", lambda: not win32gui.IsWindowVisible(frame), 5)
    assert winreg.QueryValueEx(close_key, "CloseBehavior")[0] == 1
    assert listener_report(root, port, QWEN_MXFP4) == listener
    message(frame, win32con.WM_COMMAND, ID_TRAY_SHOW)
    wait_for("Tray show did not restore the window", lambda: win32gui.IsWindowVisible(frame), 5)
    win32gui.PostMessage(frame, win32con.WM_CLOSE, 0, 0)
    wait_for("Remembered close asked again", lambda: not win32gui.IsWindowVisible(frame), 5)
    assert not close_dialog()
    message(frame, win32con.WM_COMMAND, ID_TRAY_SHOW)
    message(frame, win32con.WM_COMMAND, ID_TRAY_ASK_ON_CLOSE)
    assert winreg.QueryValueEx(close_key, "CloseBehavior")[0] == 0
    print("PASS first close asked, remembered tray minimization kept the listener, and tray commands restored the window and reset the choice",
          flush=True)


def quit_from_tray(frame, process):
    win32gui.PostMessage(frame, win32con.WM_COMMAND, ID_TRAY_QUIT, 0)
    assert win32event.WaitForSingleObject(process, 10000) == win32event.WAIT_OBJECT_0
    assert win32process.GetExitCodeProcess(process) == 0


def exercise_model_lifecycle(exe, root):
    with socket.socket() as reservation:
        reservation.bind(("127.0.0.1", 0))
        port = reservation.getsockname()[1]
        create_model_fixture(root, exe, port)
    exe = root / "CapsWriter.exe"
    env = {key: value for key, value in os.environ.items()
           if not key.upper().startswith(("PYTHON", "CAPSWRITER_"))}
    env["LOCALAPPDATA"] = str(root / "Local AppData")
    # Explorer's notification area is on the interactive desktop.
    with desktop_process(exe, root, env, isolated=False) as (process, pid):
        frame, log = window_and_log(pid)
        try:
            listener = verify_switch(frame, log, root, port)
            handle = win32api.OpenProcess(win32con.SYNCHRONIZE, False, listener)
            try:
                with close_preference() as close_key:
                    verify_minimize(frame, pid, root, port, listener, close_key)
                quit_from_tray(frame, process)
                # Assert before the harness job closes and performs its own cleanup.
                assert win32event.WaitForSingleObject(handle, 5000) == win32event.WAIT_OBJECT_0
                print("PASS tray exit reaped the GUI-owned listener", flush=True)
            finally:
                handle.Close()
        except Exception:
            for hwnd in windows_for(pid):
                print(f"Window {win32gui.GetClassName(hwnd)}: {window_text(hwnd)}", flush=True)
            if win32gui.IsWindow(log):
                print(window_text(log), flush=True)
            raise

    with subprocess.Popen([sys.executable, str(root / "start_server.py")], cwd=root, env=env,
                          creationflags=subprocess.CREATE_NO_WINDOW) as external:
        try:
            external_pid = wait_for("External listener did not start", lambda: listener_report(root, port, QWEN_6BIT))
            # Windows venv python.exe can launch the interpreter as a child process.
            external_process = psutil.Process(external_pid)
            assert external_pid == external.pid or external.pid in {parent.pid for parent in external_process.parents()}
            launches = (root / "listening-pids.log").read_text(encoding="utf-8")
            with desktop_process(exe, root, env, isolated=False) as (process, pid):
                frame, log = window_and_log(pid)
                wait_for("Automatic preparation did not reuse the external listener",
                         lambda: "后台服务端已就绪" in window_text(log), 60)
                assert listener_report(root, port, QWEN_6BIT) == external_pid
                quit_from_tray(frame, process)
            assert external_process.is_running() and listener_report(root, port, QWEN_6BIT) == external_pid
            assert (root / "listening-pids.log").read_text(encoding="utf-8") == launches
            print("PASS GUI startup reused the external listener and tray exit preserved it", flush=True)
        finally:
            external.terminate()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path, nargs="?", help="Extracted GUI update ZIP")
    parser.add_argument("upstream", type=Path, nargs="?", help="Original Windows ZIP or ZIP of a local installation fixture")
    parser.add_argument("ffmpeg", type=Path, nargs="?", help="Standalone FFmpeg.exe for this test")
    parser.add_argument("--model-lifecycle", type=Path, metavar="EXE",
                        help="Test model switching and server ownership in packaged CapsWriter.exe on the interactive desktop")
    args = parser.parse_args()
    if args.model_lifecycle:
        if any((args.package, args.upstream, args.ffmpeg)):
            parser.error("--model-lifecycle cannot be combined with package, upstream or ffmpeg")
        with tempfile.TemporaryDirectory(prefix="CapsWriter models ") as temporary:
            exercise_model_lifecycle(args.model_lifecycle.resolve(), Path(temporary))
        return
    if not all((args.package, args.upstream, args.ffmpeg)):
        parser.error("provide package, upstream and ffmpeg, or use --model-lifecycle")
    with tempfile.TemporaryDirectory(prefix="CapsWriter 中文 ") as temporary:
        exercise(args.package.resolve(), args.upstream.resolve(), args.ffmpeg.resolve(), Path(temporary))


if __name__ == "__main__":
    main()
