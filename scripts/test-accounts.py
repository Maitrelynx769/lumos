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


def wait_for(path, expected, process, timeout=10, start=0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if expected in read_log(path)[start:]:
            return
        if process.poll() is not None:
            raise RuntimeError("QEMU exited before the accounts test completed")
        time.sleep(0.05)
    raise RuntimeError("expected output not found: " + expected)


def send_text(connection, text):
    key_names = {" ": "spc", "/": "slash", ".": "dot", "\n": "ret", "-": "minus"}
    for character in text:
        key = key_names.get(character, character)
        connection.sendall(("sendkey " + key + "\n").encode())
        time.sleep(0.08)


def login_user(connection, log, process, username):
    mark = len(read_log(log))
    send_text(connection, "login\n")
    wait_for(log, "Username: ", process, start=mark)
    send_text(connection, username + "\n")
    wait_for(log, "Password: ", process, start=mark)
    send_text(connection, username + "\n")
    wait_for(log, "Login successful", process, start=mark)


def main():
    if len(sys.argv) != 3:
        print("usage: test-accounts.py IMAGE LOG", file=sys.stderr)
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
        wait_for(log, "Accounts: self-test OK", process)
        wait_for(log, "lumos> ", process)
        try:
            connection.recv(65536)
        except socket.timeout:
            pass
        send_text(connection, "whoami\n")
        wait_for(log, "root (uid=0", process)
        send_text(connection, "login\n")
        wait_for(log, "Username: ", process)
        send_text(connection, "alice\n")
        wait_for(log, "Password: ", process)
        mark = len(read_log(log))
        send_text(connection, "badpass\n")
        wait_for(log, "Login failed", process, start=mark)
        if "badpass" in read_log(log)[mark:]:
            raise RuntimeError("password was echoed")
        send_text(connection, "login\n")
        wait_for(log, "Username: ", process, start=mark)
        send_text(connection, "alice\n")
        wait_for(log, "Password: ", process, start=mark)
        send_text(connection, "alice\n")
        wait_for(log, "Login successful", process, start=mark)
        send_text(connection, "whoami\n")
        wait_for(log, "alice (uid=1000", process, start=mark)
        send_text(connection, "groups\n")
        wait_for(log, "users admins", process, start=mark)
        send_text(connection, "logout\n")
        wait_for(log, "Logged out", process, start=mark)
        send_text(connection, "whoami\n")
        wait_for(log, "guest (uid=65534", process, start=mark)

        login_user(connection, log, process, "alice")
        mark = len(read_log(log))
        send_text(connection, "write alice.txt alice-data\n")
        wait_for(log, "written to RAM only", process, start=mark)
        send_text(connection, "ls -l\n")
        wait_for(log, "0644 1000 1000 alice.txt", process, start=mark)
        send_text(connection, "cat alice.txt\n")
        wait_for(log, "alice-data", process, start=mark)
        send_text(connection, "chmod hello.txt 600\n")
        wait_for(log, "chmod: permission denied", process, start=mark)

        mark = len(read_log(log))
        send_text(connection, "logout\n")
        wait_for(log, "Logged out", process, start=mark)
        mark = len(read_log(log))
        send_text(connection, "cat /hello.txt\n")
        wait_for(log, "Hello from Lumos!", process, start=mark)
        mark = len(read_log(log))
        send_text(connection, "write alice.txt hacked\n")
        wait_for(log, "write: permission denied", process, start=mark)
        mark = len(read_log(log))
        send_text(connection, "rm alice.txt\n")
        wait_for(log, "rm: permission denied", process, start=mark)
        mark = len(read_log(log))
        send_text(connection, "cat alice.txt\n")
        wait_for(log, "alice-data", process, start=mark)

        login_user(connection, log, process, "alice")
        mark = len(read_log(log))
        send_text(connection, "chmod alice.txt 600\n")
        wait_for(log, "Permissions changed", process, start=mark)
        mark = len(read_log(log))
        send_text(connection, "logout\n")
        wait_for(log, "Logged out", process, start=mark)
        mark = len(read_log(log))
        send_text(connection, "cat alice.txt\n")
        wait_for(log, "cat: permission denied", process, start=mark)

        login_user(connection, log, process, "root")
        mark = len(read_log(log))
        send_text(connection, "chmod alice.txt 000\n")
        wait_for(log, "Permissions changed", process, start=mark)
        mark = len(read_log(log))
        send_text(connection, "rm alice.txt\n")
        wait_for(log, "removed\n", process, start=mark)
        print("Accounts, groups, login and filesystem permissions: OK")
        return 0
    except Exception as error:
        print("Accounts test failed: " + str(error), file=sys.stderr)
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
