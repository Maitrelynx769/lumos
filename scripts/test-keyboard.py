#!/usr/bin/env python3
import os
import socket
import subprocess
import sys
import time


def read_log(path):
    try:
        with open(path, "r", encoding="utf-8", errors="replace") as stream:
            return stream.read()
    except FileNotFoundError:
        return ""


def main():
    if len(sys.argv) != 3:
        print("usage: test-keyboard.py IMAGE LOG", file=sys.stderr)
        return 2
    image = os.path.abspath(sys.argv[1])
    log = os.path.abspath(sys.argv[2])
    monitor = log + ".monitor"
    for path in (log, monitor):
        try:
            os.unlink(path)
        except FileNotFoundError:
            pass
    qemu = os.environ.get("QEMU", "qemu-system-x86_64")
    process = subprocess.Popen(
        [
            qemu,
            "-cdrom", image,
            "-m", "128M",
            "-display", "none",
            "-serial", "file:" + log,
            "-monitor", "unix:" + monitor + ",server=on,wait=off",
            "-no-reboot",
        ],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.PIPE,
    )
    connection = None
    try:
        deadline = time.monotonic() + 10
        while time.monotonic() < deadline:
            if os.path.exists(monitor):
                try:
                    connection = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                    connection.connect(monitor)
                    break
                except OSError:
                    connection.close()
                    connection = None
            if process.poll() is not None:
                raise RuntimeError("QEMU exited before opening the monitor")
            time.sleep(0.1)
        if connection is None:
            raise RuntimeError("QEMU monitor is unavailable")
        deadline = time.monotonic() + 10
        while time.monotonic() < deadline:
            if "Keyboard: ready" in read_log(log):
                break
            if process.poll() is not None:
                raise RuntimeError("QEMU exited before keyboard initialization")
            time.sleep(0.1)
        else:
            raise RuntimeError("keyboard initialization timed out")
        for key in ("a", "b", "ret"):
            connection.sendall(("sendkey " + key + "\n").encode())
            time.sleep(0.25)
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            if "ab\n" in read_log(log).replace("\r\n", "\n"):
                print("Keyboard: sendkey echo OK")
                return 0
            time.sleep(0.1)
        raise RuntimeError("keyboard echo did not contain ab")
    except Exception as error:
        print("Keyboard test failed: " + str(error), file=sys.stderr)
        output = read_log(log)
        if output:
            print(output, file=sys.stderr)
        return 1
    finally:
        if connection is not None:
            connection.close()
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        process.stderr.close()


if __name__ == "__main__":
    sys.exit(main())
