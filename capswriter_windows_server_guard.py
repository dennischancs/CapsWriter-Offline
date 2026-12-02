"""Keep one Windows CapsWriter server per TCP port across install directories."""

from contextlib import contextmanager
import ctypes
from ctypes import wintypes
import socket


def server_port_mutex_name(port):
    return f'Global\\CapsWriterServerPort-{int(port)}'


def port_is_available(addr, port):
    """Check for a listener that does not participate in our named mutex."""
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as probe:
        probe.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        try:
            probe.bind((addr, int(port)))
        except OSError:
            return False
        return True


@contextmanager
def server_port_guard(port):
    port = int(port)
    if port == 0:
        # Port zero asks Windows to choose a free port.
        yield True
        return
    if not 0 < port <= 65535:
        raise ValueError(f'无效的服务端端口: {port}')

    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel.CreateMutexW.argtypes = (wintypes.LPVOID, wintypes.BOOL, wintypes.LPCWSTR)
    kernel.CreateMutexW.restype = wintypes.HANDLE
    kernel.CloseHandle.argtypes = (wintypes.HANDLE,)
    kernel.CloseHandle.restype = wintypes.BOOL
    # The kernel keeps the name alive while the server holds this handle, even
    # before a model has loaded and the TCP port has become reachable.
    mutex = kernel.CreateMutexW(None, False, server_port_mutex_name(port))
    error = ctypes.get_last_error()
    if not mutex:
        raise ctypes.WinError(error)
    try:
        yield error != 183  # ERROR_ALREADY_EXISTS
    finally:
        kernel.CloseHandle(mutex)
