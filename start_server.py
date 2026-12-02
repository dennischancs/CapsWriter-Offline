# coding: utf-8
import sys
from multiprocessing import freeze_support


def start():
    from core.server.app import CapsWriterServer

    CapsWriterServer().start()


if __name__ == '__main__':
    # 启用对 PyInstaller 打包后的多进程支持
    freeze_support()
    if sys.platform == 'win32':
        from config_server import ServerConfig
        from capswriter_windows_server_guard import port_is_available, server_port_guard

        with server_port_guard(ServerConfig.port) as allowed:
            if not allowed:
                print(f'服务端已在端口 {ServerConfig.port} 启动或正在加载。', file=sys.stderr, flush=True)
                raise SystemExit(0)
            if not port_is_available(ServerConfig.addr, ServerConfig.port):
                print(f'端口冲突：{ServerConfig.addr}:{ServerConfig.port} 已被占用。', file=sys.stderr, flush=True)
                raise SystemExit(1)
            start()
    else:
        start()
