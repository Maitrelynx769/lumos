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


def wait_for(path, expected, timeout=8, start=0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if expected in normalized_log(path)[start:]:
            return
        time.sleep(0.1)
    raise RuntimeError("expected output not found: " + expected)


def log_mark(path):
    return len(normalized_log(path))


def send_text(connection, text):
    key_names = {" ": "spc", "/": "slash", ".": "dot", "\n": "ret"}
    for character in text:
        key = key_names.get(character, character)
        connection.sendall(("sendkey " + key + "\n").encode())
        time.sleep(0.12)


def send_function(connection, key):
    connection.sendall(("sendkey " + key + "\n").encode())
    time.sleep(0.25)


def read_ppm(path):
    with open(path, "rb") as stream:
        data = stream.read()
    position = 0
    tokens = []
    while len(tokens) < 4:
        while data[position:position + 1].isspace():
            position += 1
        if data[position:position + 1] == b"#":
            position = data.index(b"\n", position) + 1
            continue
        end = position
        while not data[end:end + 1].isspace():
            end += 1
        tokens.append(data[position:end])
        position = end
    if data[position:position + 1].isspace():
        position += 1
    if tokens[0] != b"P6":
        raise RuntimeError("unexpected screenshot format")
    width = int(tokens[1])
    height = int(tokens[2])
    pixels = data[position:position + width * height * 3]
    if len(pixels) != width * height * 3:
        raise RuntimeError("truncated screenshot")
    return width, height, pixels


def pixel(pixels, width, x, y):
    offset = (y * width + x) * 3
    return tuple(pixels[offset:offset + 3])


def test_mouse(connection, log):
    dump = log + ".ppm"
    try:
        os.unlink(dump)
    except FileNotFoundError:
        pass
    for command in ("mouse_move -412 -324", "mouse_button 1", "mouse_move 100 50", "mouse_button 0"):
        connection.sendall((command + "\n").encode())
        time.sleep(0.4)
    connection.sendall(("screendump " + dump + "\n").encode())
    deadline = time.monotonic() + 5
    while time.monotonic() < deadline and not os.path.exists(dump):
        time.sleep(0.1)
    if not os.path.exists(dump):
        raise RuntimeError("screenshot was not created")
    time.sleep(0.5)
    width, _, pixels = read_ppm(dump)
    if pixel(pixels, width, 140, 100) != (0x17, 0x5C, 0xD3):
        raise RuntimeError("terminal window did not move with the mouse")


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
    usb_hid = os.environ.get("LUMOS_USB_HID_TEST") == "1"
    usb_hub = os.environ.get("LUMOS_USB_HUB_TEST") == "1"
    qemu_args = [
        qemu,
        "-cdrom", image,
        "-m", "128M",
        "-display", "none",
        "-serial", "file:" + log,
        "-monitor", "unix:" + monitor + ",server=on,wait=off",
        "-no-reboot",
    ]
    if usb_hub:
        qemu_args += [
            "-usb",
            "-device", "usb-kbd",
            "-device", "usb-mouse",
        ]
    elif usb_hid:
        qemu_args += [
            "-usb",
            "-device", "usb-kbd,bus=usb-bus.0,port=1",
            "-device", "usb-mouse,bus=usb-bus.0,port=2",
        ]
    process = subprocess.Popen(
        qemu_args,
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
        if usb_hid or usb_hub:
            wait_for(log, "USB HID: bound=2")
        wait_for(log, "GUI: OK")
        wait_for(log, "lumos> ")
        wait_for(log, "First boot: type 'setup'")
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
        test_mouse(connection, log)
        mark = log_mark(log)
        send_text(connection, "setup\n")
        wait_for(log, "Lumos setup", start=mark)
        mark = log_mark(log)
        send_function(connection, "f1")
        wait_for(log, "Keyboard layout: AZERTY", start=mark)
        mark = log_mark(log)
        send_function(connection, "f2")
        wait_for(log, "Console display: serial only", start=mark)
        mark = log_mark(log)
        send_function(connection, "f2")
        wait_for(log, "Console display: VGA + serial", start=mark)
        mark = log_mark(log)
        send_function(connection, "f3")
        wait_for(log, "Disk installation is performed by host tools", start=mark)
        mark = log_mark(log)
        send_function(connection, "f4")
        wait_for(log, "Setup saved", start=mark)
        mark = log_mark(log)
        send_text(connection, "echo a\n")
        wait_for(log, "echo q\nq\n", start=mark)
        mark = log_mark(log)
        send_text(connection, "ls\n")
        wait_for(log, "setup.conf", start=mark)
        print("Keyboard, shell and GUI: OK")
        return 0
    except Exception as error:
        print("Keyboard/shell/GUI test failed: " + str(error), file=sys.stderr)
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
