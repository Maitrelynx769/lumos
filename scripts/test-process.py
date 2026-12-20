#!/usr/bin/env python3
import os
import re
import socket
import subprocess
import sys
import time


def read_log(path):
    try:
        with open(path, "r", encoding="utf-8", errors="replace") as stream:
            return stream.read().replace("\r\n", "\n")
    except FileNotFoundError:
        return ""


def wait_for_log(path, expected, process, timeout=10):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if expected in read_log(path):
            return
        if process.poll() is not None:
            raise RuntimeError("QEMU exited before the process test completed")
        time.sleep(0.05)
    raise RuntimeError("expected output not found: " + expected)


def monitor_command(connection, command):
    connection.sendall(command.encode() + b"\n")
    data = b""
    deadline = time.monotonic() + 1
    while time.monotonic() < deadline:
        try:
            chunk = connection.recv(65536)
            if not chunk:
                break
            data += chunk
            if b"(qemu)" in data:
                break
        except socket.timeout:
            if b"(qemu)" in data:
                break
    return data.decode("utf-8", errors="replace")


def main():
    if len(sys.argv) != 3:
        print("usage: test-process.py IMAGE LOG", file=sys.stderr)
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
            time.sleep(0.05)
        if connection is None:
            raise RuntimeError("QEMU monitor is unavailable")
        connection.settimeout(0.05)
        wait_for_log(log, "Paging: process isolation self-test OK", process)
        wait_for_log(log, "Process: user task created", process)
        wait_for_log(log, "lumos> ", process)
        try:
            connection.recv(65536)
        except socket.timeout:
            pass
        deadline = time.monotonic() + 10
        while time.monotonic() < deadline:
            output = monitor_command(connection, "info registers")
            cr3 = re.findall(r"CR3=([0-9A-Fa-f]+)", output)
            cpl = re.findall(r"CPL=(\d+)", output)
            rip = re.findall(r"RIP=([0-9A-Fa-f]+)", output)
            if cr3 and cpl and rip and cpl[-1] == "3":
                address = int(rip[-1], 16)
                if 0x0000008000000000 <= address < 0x0000008000200000:
                    print("Process isolation and ring 3: OK")
                    return 0
            time.sleep(0.02)
        raise RuntimeError("ring 3 user task was not observed")
    except Exception as error:
        print("Process isolation test failed: " + str(error), file=sys.stderr)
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
