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


def normalized_log(path):
    return read_log(path).replace("\r\n", "\n")


def wait_for(path, expected, timeout=8):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if expected in normalized_log(path):
            return
        time.sleep(0.1)
    raise RuntimeError("expected output not found: " + expected)


def send_text(connection, text):
    key_names = {" ": "spc", "/": "slash", ".": "dot", "\n": "ret"}
    for character in text:
        key = key_names.get(character, character)
        connection.sendall(("sendkey " + key + "\n").encode())
        time.sleep(0.12)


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
        wait_for(log, "lumos> ")
        send_text(connection, "echo ab\n")
        wait_for(log, "echo ab\nab\n")
        send_text(connection, "ls\n")
        wait_for(log, "hello.txt")
        send_text(connection, "cat /hello.txt\n")
        wait_for(log, "Hello from Lumos!")
        send_text(connection, "ps\n")
        wait_for(log, "RUNNING")
        send_text(connection, "meminfo\n")
        wait_for(log, "Free pages:")
        send_text(connection, "help\n")
        wait_for(log, "clear")
        send_text(connection, "clear\n")
        wait_for(log, "\x1b[2J")
        print("Keyboard and shell: OK")
        return 0
    except Exception as error:
        print("Keyboard/shell test failed: " + str(error), file=sys.stderr)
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
