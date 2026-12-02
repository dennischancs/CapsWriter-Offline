"""Launch and control a Windows batch server and all its descendants."""

from contextlib import ExitStack, contextmanager
import ctypes
from ctypes import wintypes
import errno
import math
import msvcrt
import os
import subprocess

import pywintypes
import win32api
import win32con
import win32event
import win32job
import win32process
import winerror


class _StartupInfoEx(ctypes.Structure):
    _fields_ = [
        ('cb', wintypes.DWORD),
        ('lpReserved', wintypes.LPWSTR),
        ('lpDesktop', wintypes.LPWSTR),
        ('lpTitle', wintypes.LPWSTR),
        ('dwX', wintypes.DWORD),
        ('dwY', wintypes.DWORD),
        ('dwXSize', wintypes.DWORD),
        ('dwYSize', wintypes.DWORD),
        ('dwXCountChars', wintypes.DWORD),
        ('dwYCountChars', wintypes.DWORD),
        ('dwFillAttribute', wintypes.DWORD),
        ('dwFlags', wintypes.DWORD),
        ('wShowWindow', wintypes.WORD),
        ('cbReserved2', wintypes.WORD),
        ('lpReserved2', wintypes.LPVOID),
        ('hStdInput', wintypes.HANDLE),
        ('hStdOutput', wintypes.HANDLE),
        ('hStdError', wintypes.HANDLE),
        ('lpAttributeList', wintypes.LPVOID),
    ]


class _ProcessInformation(ctypes.Structure):
    _fields_ = [
        ('hProcess', wintypes.HANDLE),
        ('hThread', wintypes.HANDLE),
        ('dwProcessId', wintypes.DWORD),
        ('dwThreadId', wintypes.DWORD),
    ]


_kernel = ctypes.WinDLL('kernel32', use_last_error=True)
_initialize_attributes = _kernel.InitializeProcThreadAttributeList
_initialize_attributes.argtypes = (wintypes.LPVOID, wintypes.DWORD, wintypes.DWORD,
                                   ctypes.POINTER(ctypes.c_size_t))
_initialize_attributes.restype = wintypes.BOOL
_update_attribute = _kernel.UpdateProcThreadAttribute
_update_attribute.argtypes = (wintypes.LPVOID, wintypes.DWORD, ctypes.c_size_t, wintypes.LPVOID,
                              ctypes.c_size_t, wintypes.LPVOID, wintypes.LPVOID)
_update_attribute.restype = wintypes.BOOL
_delete_attributes = _kernel.DeleteProcThreadAttributeList
_delete_attributes.argtypes = (wintypes.LPVOID,)
_delete_attributes.restype = None
_create_process = _kernel.CreateProcessW
_create_process.argtypes = (wintypes.LPCWSTR, wintypes.LPWSTR, wintypes.LPVOID, wintypes.LPVOID,
                            wintypes.BOOL, wintypes.DWORD, wintypes.LPVOID, wintypes.LPCWSTR,
                            ctypes.POINTER(_StartupInfoEx), ctypes.POINTER(_ProcessInformation))
_create_process.restype = wintypes.BOOL
_duplicate_handle = _kernel.DuplicateHandle
_duplicate_handle.argtypes = (wintypes.HANDLE, wintypes.HANDLE, wintypes.HANDLE,
                              ctypes.POINTER(wintypes.HANDLE), wintypes.DWORD,
                              wintypes.BOOL, wintypes.DWORD)
_duplicate_handle.restype = wintypes.BOOL

_HANDLE_LIST = 0x00020002  # PROC_THREAD_ATTRIBUTE_HANDLE_LIST
_JOB_LIST = 0x0002000D  # PROC_THREAD_ATTRIBUTE_JOB_LIST
_EXTENDED_STARTUPINFO_PRESENT = 0x00080000
_CREATE_BREAKAWAY_FROM_JOB = 0x01000000
_GUI_TASK_JOB = 'CAPSWRITER_GUI_TASK_JOB'


def _job_name(port):
    port = int(port)
    if not 0 < port <= 65535:
        raise ValueError(f'invalid server port: {port}')
    return f'Global\\CapsWriterServerJob-{port}'


def _set_kill_on_close(job):
    info_class = win32job.JobObjectExtendedLimitInformation
    limits = win32job.QueryInformationJobObject(job, info_class)
    limits['BasicLimitInformation']['LimitFlags'] |= win32job.JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
    win32job.SetInformationJobObject(job, info_class, limits)


@contextmanager
def _process_attributes(inherited_handles, job):
    # Windows 10 can associate the process with the job during CreateProcessW.
    # This avoids leaving an unmanaged child if the launcher is stopped during creation.
    handles = (wintypes.HANDLE * len(inherited_handles))(*inherited_handles)
    jobs = (wintypes.HANDLE * 1)(int(job))
    size = ctypes.c_size_t()
    _initialize_attributes(None, 2, 0, ctypes.byref(size))
    if not size.value:
        raise ctypes.WinError(ctypes.get_last_error())
    attributes = ctypes.create_string_buffer(size.value)
    if not _initialize_attributes(attributes, 2, 0, ctypes.byref(size)):
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        for kind, value in ((_HANDLE_LIST, handles), (_JOB_LIST, jobs)):
            if not _update_attribute(attributes, 0, kind, value, ctypes.sizeof(value), None, None):
                raise ctypes.WinError(ctypes.get_last_error())
        yield ctypes.cast(attributes, wintypes.LPVOID)
    finally:
        _delete_attributes(attributes)


class _ServerProcess:
    def __init__(self, command, pid, handle, job):
        self.args = command
        self.pid = pid
        self.returncode = None
        self._handle = handle
        self._job = job
        self._detached = False

    def _wait(self, milliseconds):
        if self.returncode is None:
            if self._handle is None:
                raise ValueError('server process handle is closed')
            if win32event.WaitForSingleObject(self._handle, milliseconds) == win32event.WAIT_OBJECT_0:
                self.returncode = win32process.GetExitCodeProcess(self._handle)
                self._handle.Close()
                self._handle = None
        return self.returncode

    def poll(self):
        return self._wait(0)

    def wait(self, timeout=None):
        milliseconds = (win32event.INFINITE if timeout is None else
                        min(0xFFFFFFFE, max(0, math.ceil(timeout * 1000))))
        if (returncode := self._wait(milliseconds)) is None:
            raise subprocess.TimeoutExpired(self.args, timeout)
        return returncode

    def contains(self, pid):
        """Return whether a current process belongs to this launcher's job."""
        return self._job is not None and _contains_pid(self._job, pid)

    def terminate(self):
        if self._job is None:
            raise ValueError('server job handle is closed')
        win32job.TerminateJobObject(self._job, 1)

    def detach(self):
        """Transfer a job reference to the ready server so it can outlive the launcher."""
        if self._detached:
            return
        if self._job is None or self._handle is None:
            raise ValueError('server process or job handle is closed')
        # Windows removes the name when the last handle closes, even while job
        # members are alive. Give the server a non-inheritable reference so later
        # helpers can reopen the job. Keep kill-on-close so Windows still reaps
        # descendants after the server exits and the last reference is gone.
        current = int(win32api.GetCurrentProcess())
        server_handle = wintypes.HANDLE()
        if not _duplicate_handle(current, int(self._job), int(self._handle),
                                 ctypes.byref(server_handle), win32job.JOB_OBJECT_QUERY, False, 0):
            raise ctypes.WinError(ctypes.get_last_error())
        self._detached = True

    def close(self):
        """Release the launcher's process and job handles."""
        handle, self._handle = self._handle, None
        job, self._job = self._job, None
        try:
            if handle is not None:
                handle.Close()
        finally:
            if job is not None:
                job.Close()


def launch_server_job(command, log_handle, cwd, port, env=None):
    """Start a windowless server whose job is cleaned up until explicitly detached."""
    args = [os.fsdecode(arg) for arg in command]
    command_line = ctypes.create_unicode_buffer(subprocess.list2cmdline(args))
    breakaway = os.environ.get(_GUI_TASK_JOB) == '1'
    if breakaway:
        # The GUI stops its task job independently. This job controls server
        # startup until detach() transfers a reference to the ready server.
        env = dict(os.environ if env is None else env)
        env.pop(_GUI_TASK_JOB, None)
    environment = None
    if env is not None:
        entries = [f'{key}={env[key]}' for key in sorted(env, key=str.upper)]
        environment = ctypes.create_unicode_buffer('\0'.join(entries) + '\0')
    name = _job_name(port)
    win32api.SetLastError(0)
    job = win32job.CreateJobObject(None, name)
    exists = win32api.GetLastError() == winerror.ERROR_ALREADY_EXISTS
    try:
        if exists:
            raise FileExistsError(errno.EEXIST, 'server job already exists', name)
        _set_kill_on_close(job)
        with ExitStack() as cleanup:
            null = cleanup.enter_context(open(os.devnull, 'rb'))
            current = win32api.GetCurrentProcess()
            handles = []
            for file in (null, log_handle):
                handle = win32api.DuplicateHandle(current, msvcrt.get_osfhandle(file.fileno()),
                                                  current, 0, True, win32con.DUPLICATE_SAME_ACCESS)
                cleanup.callback(handle.Close)
                handles.append(int(handle))
            attributes = cleanup.enter_context(_process_attributes(handles, job))
            startup = _StartupInfoEx(cb=ctypes.sizeof(_StartupInfoEx), dwFlags=win32con.STARTF_USESTDHANDLES,
                                     hStdInput=handles[0], hStdOutput=handles[1], hStdError=handles[1],
                                     lpAttributeList=attributes)
            info = _ProcessInformation()
            flags = win32con.CREATE_NO_WINDOW | win32con.CREATE_UNICODE_ENVIRONMENT | _EXTENDED_STARTUPINFO_PRESENT
            if breakaway:
                flags |= _CREATE_BREAKAWAY_FROM_JOB
            if not _create_process(None, command_line, None, None, True, flags, environment,
                                   os.fsdecode(cwd), ctypes.byref(startup), ctypes.byref(info)):
                raise ctypes.WinError(ctypes.get_last_error())
            win32api.CloseHandle(info.hThread)
            process_handle = pywintypes.HANDLE(info.hProcess)
        return _ServerProcess(args, info.dwProcessId, process_handle, job)
    except BaseException:
        job.Close()
        raise


def _contains_pid(job, pid):
    try:
        process = win32api.OpenProcess(win32con.PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
        try:
            return bool(win32job.IsProcessInJob(process, job))
        finally:
            process.Close()
    except pywintypes.error:
        return False


def server_job_contains(port, pid):
    """Check membership in a managed server job started by an earlier launcher."""
    try:
        job = win32job.OpenJobObject(win32job.JOB_OBJECT_QUERY, False, _job_name(port))
        try:
            return _contains_pid(job, pid)
        finally:
            job.Close()
    except pywintypes.error:
        return False


def terminate_server_job(port, verified_process_handle):
    """Terminate the entire job if the caller's verified live process belongs to it."""
    access = win32job.JOB_OBJECT_QUERY | win32job.JOB_OBJECT_TERMINATE
    try:
        job = win32job.OpenJobObject(access, False, _job_name(port))
        try:
            if not win32job.IsProcessInJob(verified_process_handle, job):
                return False
            win32job.TerminateJobObject(job, 1)
            return True
        finally:
            job.Close()
    except (OSError, pywintypes.error):
        return False
