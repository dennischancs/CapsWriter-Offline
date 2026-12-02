"""Exercise the packaged Windows GUI on a clean official v2.6 installation."""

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
import subprocess
import tempfile
import threading
import time
import uuid
from zipfile import ZipFile

import commctrl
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
IDC_SETTINGS_RELOAD = 1008
ID_TRAY_QUIT = 2005
TRANSCRIPT = "独立运行通过。"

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
def desktop_process(exe, cwd, env):
    """Run the GUI on a desktop we never activate and contain all its children."""
    name = "CapsWriterSmoke" + uuid.uuid4().hex
    original = win32service.GetThreadDesktop(win32api.GetCurrentThreadId())
    desktop = win32service.CreateDesktop(name, 0, win32con.GENERIC_ALL, None)
    try:
        startup = win32process.STARTUPINFO()
        startup.lpDesktop = name
        job = win32job.CreateJobObject(None, name)
        limits = win32job.QueryInformationJobObject(job, win32job.JobObjectExtendedLimitInformation)
        limits["BasicLimitInformation"]["LimitFlags"] = win32job.JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
        win32job.SetInformationJobObject(job, win32job.JobObjectExtendedLimitInformation, limits)
        process, thread, pid, _ = win32process.CreateProcess(
            str(exe), subprocess.list2cmdline([str(exe)]), None, None, False,
            win32con.CREATE_SUSPENDED | win32con.CREATE_UNICODE_ENVIRONMENT, env, str(cwd), startup,
        )
        try:
            win32job.AssignProcessToJobObject(job, process)
            win32process.ResumeThread(thread)
            desktop.SetThreadDesktop()
            yield process, pid
        finally:
            if win32event.WaitForSingleObject(process, 0) != win32event.WAIT_OBJECT_0:
                win32process.TerminateProcess(process, 1)
                win32event.WaitForSingleObject(process, 5000)
            job.Close()
            thread.Close()
            process.Close()
            original.SetThreadDesktop()
    finally:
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
            raise ValueError(f"{name} has no v2.6 port setting")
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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path, help="Extracted GUI update ZIP")
    parser.add_argument("upstream", type=Path, help="Untouched official v2.6 Windows ZIP")
    parser.add_argument("ffmpeg", type=Path, help="Standalone FFmpeg.exe for this test")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="CapsWriter 中文 ") as temporary:
        exercise(args.package.resolve(), args.upstream.resolve(), args.ffmpeg.resolve(), Path(temporary))


if __name__ == "__main__":
    main()
