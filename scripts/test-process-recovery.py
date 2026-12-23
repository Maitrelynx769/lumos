#!/usr/bin/env python3
import os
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


def wait_for(path, expected, process, timeout=15, start=0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if expected in read_log(path)[start:]:
            return
        if process.poll() is not None:
            raise RuntimeError("QEMU exited before the recovery test completed")
        time.sleep(0.05)
    raise RuntimeError("expected output not found: " + expected)


def send_text(connection, text):
    key_names = {" ": "spc", "/": "slash", ".": "dot", "\n": "ret"}
    for character in text:
        key = key_names.get(character, character)
        connection.sendall(("sendkey " + key + "\n").encode())
        time.sleep(0.08)


def main():
    if len(sys.argv) != 3:
        print("usage: test-process-recovery.py IMAGE LOG", file=sys.stderr)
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
        wait_for(log, "watchdog stopped faulty process", process)
        wait_for(log, "lumos> ", process)
        try:
            connection.recv(65536)
        except socket.timeout:
            pass
        mark = len(read_log(log))
        send_text(connection, "coredump\n")
        wait_for(log, "Fault count: 4", process, start=mark)
        wait_for(log, "vector=14", process, start=mark)
        wait_for(log, "CR2=0x0000010000000000", process, start=mark)
        mark = len(read_log(log))
        send_text(connection, "echo ok\n")
        wait_for(log, "echo ok\nok\n", process, start=mark)
        print("Process fault recovery, core dump and watchdog: OK")
        return 0
    except Exception as error:
        print("Process recovery test failed: " + str(error), file=sys.stderr)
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
