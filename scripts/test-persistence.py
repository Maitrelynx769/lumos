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


def wait_for(path, expected, timeout=12, start=0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if expected in read_log(path)[start:]:
            return
        time.sleep(0.1)
    raise RuntimeError("expected output not found: " + expected + "\n" + read_log(path))


def send_text(connection, text):
    key_names = {" ": "spc", "/": "slash", ".": "dot", "-": "minus", "\n": "ret"}
    for character in text:
        connection.sendall(("sendkey " + key_names.get(character, character) + "\n").encode())
        time.sleep(0.08)


def send_and_wait(connection, log, text, expected):
    mark = len(read_log(log))
    send_text(connection, text)
    wait_for(log, expected, start=mark)


def login_user(connection, log, username):
    send_and_wait(connection, log, "login\n", "Username: ")
    send_and_wait(connection, log, username + "\n", "Password: ")
    send_and_wait(connection, log, username + "\n", "Login successful")


def read_sector_set(path, lbas):
    result = {}
    with open(path, "rb") as stream:
        for lba in lbas:
            stream.seek(lba * 512)
            result[lba] = stream.read(512)
    return result


def write_sector_set(path, sectors):
    with open(path, "r+b") as stream:
        for lba, data in sectors.items():
            stream.seek(lba * 512)
            stream.write(data)


def is_nvme_backend(backend):
    return backend in ("nvme", "nvme4k", "nvme2", "nvme4k2")


def prepare_diskfs(connection, log, backend):
    wait_for(log, "lumos> ")
    if is_nvme_backend(backend):
        send_text(connection, "nvme reset confirm\n")
        wait_for(log, "NVMe controller reset")


def start_qemu(qemu, image, disk, log, backend=""):
    monitor = log + ".monitor"
    for path in (log, monitor):
        try:
            os.unlink(path)
        except FileNotFoundError:
            pass
    command = [qemu, "-cdrom", image]
    if backend == "ahci":
        command += [
            "-device", "ich9-ahci,id=lumos_ahci",
            "-drive", "if=none,id=lumos_disk,file=" + disk + ",format=raw",
            "-device", "ide-hd,drive=lumos_disk,bus=lumos_ahci.0",
        ]
    elif backend in ("nvme", "nvme4k", "nvme2", "nvme4k2"):
        four_k = backend in ("nvme4k", "nvme4k2")
        namespace = "nvme-ns,drive=lumos_disk,nsid=1"
        if four_k:
            namespace += ",logical_block_size=4096,physical_block_size=4096"
        command += [
            "-device", "nvme,serial=lumos",
            "-drive", "if=none,id=lumos_disk,file=" + disk + ",format=raw",
            "-device", namespace,
        ]
        if backend in ("nvme2", "nvme4k2"):
            second_namespace = "nvme-ns,drive=lumos_disk2,nsid=2"
            if four_k:
                second_namespace += ",logical_block_size=4096,physical_block_size=4096"
            command += [
                "-drive", "if=none,id=lumos_disk2,file=" + disk + ".second,format=raw",
                "-device", second_namespace,
            ]
    else:
        command += ["-drive", "file=" + disk + ",format=raw,if=ide"]
    command += [
        "-m", "128M",
        "-display", "none",
        "-serial", "file:" + log,
        "-monitor", "unix:" + monitor + ",server=on,wait=off",
        "-no-reboot",
    ]
    process = subprocess.Popen(
        command,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.PIPE,
    )
    connection = None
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
        process.terminate()
        process.wait()
        raise RuntimeError("QEMU monitor is unavailable")
    return process, connection


def stop_qemu(process, connection):
    connection.close()
    if process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=3)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
    process.stderr.close()


def wait_diskfs_mounted(log, backend):
    if is_nvme_backend(backend):
        wait_for(log, "NVMe controller reset and DiskFS mounted")
    else:
        wait_for(log, "DiskFS: mounted, persistent files loaded")


def run_atomic(qemu, image, disk, prefix, backend):
    first_log = prefix + "-atomic-first.log"
    second_log = prefix + "-atomic-second.log"
    third_log = prefix + "-atomic-third.log"
    fourth_log = prefix + "-atomic-fourth.log"

    process, connection = start_qemu(qemu, image, disk, first_log, backend)
    try:
        prepare_diskfs(connection, first_log, backend)
        send_text(connection, "format confirm\n")
        wait_for(first_log, "Data disk formatted")
        send_text(connection, "write hello.txt old-data\n")
        wait_for(first_log, "written to RAMFS and disk")
    finally:
        stop_qemu(process, connection)

    metadata = {}
    with open(disk, "rb") as stream:
        for lba in (0, 1, 66, 67, 132, 133, 134, 135, 136, 137):
            stream.seek(lba * 512)
            metadata[lba] = stream.read(512)

    process, connection = start_qemu(qemu, image, disk, second_log, backend)
    try:
        prepare_diskfs(connection, second_log, backend)
        wait_diskfs_mounted(second_log, backend)
        send_text(connection, "write hello.txt new-data\n")
        wait_for(second_log, "written to RAMFS and disk")
        send_text(connection, "cat hello.txt\n")
        wait_for(second_log, "\nnew-data\n")
    finally:
        stop_qemu(process, connection)

    process, connection = start_qemu(qemu, image, disk, third_log, backend)
    try:
        prepare_diskfs(connection, third_log, backend)
        wait_diskfs_mounted(third_log, backend)
        send_text(connection, "cat hello.txt\n")
        wait_for(third_log, "\nnew-data\n")
    finally:
        stop_qemu(process, connection)

    with open(disk, "r+b") as stream:
        for lba, data in metadata.items():
            stream.seek(lba * 512)
            stream.write(data)
        stream.seek(68 * 512)
        stream.write(b"X" * 512)

    process, connection = start_qemu(qemu, image, disk, fourth_log, backend)
    try:
        prepare_diskfs(connection, fourth_log, backend)
        wait_diskfs_mounted(fourth_log, backend)
        send_text(connection, "cat hello.txt\n")
        wait_for(fourth_log, "\nold-data\n")
    finally:
        stop_qemu(process, connection)
    print("DiskFS interrupted-write fallback: OK")


def run_journal(qemu, image, disk, prefix, backend):
    first_log = prefix + "-journal-first.log"
    second_log = prefix + "-journal-second.log"
    third_log = prefix + "-journal-third.log"
    fourth_log = prefix + "-journal-fourth.log"

    process, connection = start_qemu(qemu, image, disk, first_log, backend)
    try:
        prepare_diskfs(connection, first_log, backend)
        send_text(connection, "format confirm\n")
        wait_for(first_log, "Data disk formatted")
        send_text(connection, "write hello.txt old-data\n")
        wait_for(first_log, "written to RAMFS and disk")
    finally:
        stop_qemu(process, connection)

    old_metadata = {}
    with open(disk, "rb") as stream:
        for lba in (0, 1, 66, 67):
            stream.seek(lba * 512)
            old_metadata[lba] = stream.read(512)

    process, connection = start_qemu(qemu, image, disk, second_log, backend)
    try:
        prepare_diskfs(connection, second_log, backend)
        wait_diskfs_mounted(second_log, backend)
        send_text(connection, "write hello.txt new-data\n")
        wait_for(second_log, "written to RAMFS and disk")
    finally:
        stop_qemu(process, connection)

    with open(disk, "r+b") as stream:
        for lba, data in old_metadata.items():
            stream.seek(lba * 512)
            stream.write(data)

    process, connection = start_qemu(qemu, image, disk, third_log, backend)
    try:
        prepare_diskfs(connection, third_log, backend)
        wait_diskfs_mounted(third_log, backend)
        send_text(connection, "cat hello.txt\n")
        wait_for(third_log, "\nnew-data\n")
    finally:
        stop_qemu(process, connection)

    with open(disk, "r+b") as stream:
        for lba in (0, 1, 66, 67):
            stream.seek(lba * 512)
            stream.write(b"X" * 512)

    process, connection = start_qemu(qemu, image, disk, fourth_log, backend)
    try:
        prepare_diskfs(connection, fourth_log, backend)
        wait_diskfs_mounted(fourth_log, backend)
        send_text(connection, "cat hello.txt\n")
        wait_for(fourth_log, "\nnew-data\n")
    finally:
        stop_qemu(process, connection)
    print("DiskFS journal replay: OK")


def run_fsck(qemu, image, disk, prefix, backend):
    first_log = prefix + "-fsck-first.log"
    second_log = prefix + "-fsck-second.log"
    third_log = prefix + "-fsck-third.log"
    fourth_log = prefix + "-fsck-fourth.log"

    process, connection = start_qemu(qemu, image, disk, first_log, backend)
    try:
        prepare_diskfs(connection, first_log, backend)
        send_text(connection, "format confirm\n")
        wait_for(first_log, "Data disk formatted")
        send_text(connection, "write hello.txt old-data\n")
        wait_for(first_log, "written to RAMFS and disk")
        send_text(connection, "fsck\n")
        wait_for(first_log, "fsck: DiskFS OK")
        send_text(connection, "fsck repair\n")
        wait_for(first_log, "usage: fsck | fsck repair confirm")
        send_text(connection, "logout\n")
        wait_for(first_log, "Logged out")
        send_text(connection, "fsck repair confirm\n")
        wait_for(first_log, "fsck: repair requires root")
    finally:
        stop_qemu(process, connection)

    old_metadata = {}
    with open(disk, "rb") as stream:
        for lba in (0, 1, 66, 67):
            stream.seek(lba * 512)
            old_metadata[lba] = stream.read(512)

    process, connection = start_qemu(qemu, image, disk, second_log, backend)
    try:
        prepare_diskfs(connection, second_log, backend)
        wait_diskfs_mounted(second_log, backend)
        send_text(connection, "write hello.txt new-data\n")
        wait_for(second_log, "written to RAMFS and disk")
    finally:
        stop_qemu(process, connection)

    with open(disk, "r+b") as stream:
        for lba, data in old_metadata.items():
            stream.seek(lba * 512)
            stream.write(data)
        stream.seek(0)
        stream.write(b"X" * 512)

    process, connection = start_qemu(qemu, image, disk, third_log, backend)
    try:
        prepare_diskfs(connection, third_log, backend)
        wait_diskfs_mounted(third_log, backend)
        send_text(connection, "fsck\n")
        wait_for(third_log, "fsck: errors found; use 'fsck repair confirm'")
        send_text(connection, "fsck repair confirm\n")
        wait_for(third_log, "fsck: metadata repaired; reboot to verify")
        send_text(connection, "cat hello.txt\n")
        wait_for(third_log, "\nnew-data\n")
    finally:
        stop_qemu(process, connection)

    process, connection = start_qemu(qemu, image, disk, fourth_log, backend)
    try:
        prepare_diskfs(connection, fourth_log, backend)
        wait_diskfs_mounted(fourth_log, backend)
        send_text(connection, "fsck\n")
        wait_for(fourth_log, "fsck: DiskFS OK")
        send_text(connection, "cat hello.txt\n")
        wait_for(fourth_log, "\nnew-data\n")
    finally:
        stop_qemu(process, connection)
    print("DiskFS fsck repair: OK")


def run_v3(qemu, image, disk, prefix, backend):
    first_log = prefix + "-v3-first.log"
    second_log = prefix + "-v3-second.log"
    third_log = prefix + "-v3-third.log"
    process, connection = start_qemu(qemu, image, disk, first_log, backend)
    try:
        prepare_diskfs(connection, first_log, backend)
        send_and_wait(connection, first_log, "format v3 confirm\n",
                      "Data disk formatted as DiskFS v3")
        send_and_wait(connection, first_log, "mkdir /nested\n", "created directory")
        send_and_wait(connection, first_log, "mkdir /nested/deep\n", "created directory")
        send_and_wait(connection, first_log, "write /nested/deep/note.txt persisted-v3\n",
                      "written to RAMFS and disk")
        send_and_wait(connection, first_log, "chmod /nested/deep/note.txt 600\n",
                      "Permissions changed")
        send_and_wait(connection, first_log, "cd /nested/deep\n", "lumos> ")
        send_and_wait(connection, first_log, "write relative.txt relative-data\n",
                      "written to RAMFS and disk")
        send_and_wait(connection, first_log, "cat ../deep/note.txt\n", "\npersisted-v3\n")
        send_and_wait(connection, first_log, "fsck\n", "fsck: DiskFS OK")
        login_user(connection, first_log, "alice")
        send_and_wait(connection, first_log, "mkdir /alice-dir\n", "created directory")
        send_and_wait(connection, first_log, "write /alice-dir/private.txt alice-data\n",
                      "written to RAMFS and disk")
        send_and_wait(connection, first_log, "chmod /alice-dir 700\n", "Permissions changed")
        send_and_wait(connection, first_log, "chmod /alice-dir/private.txt 600\n",
                      "Permissions changed")
        send_and_wait(connection, first_log, "logout\n", "Logged out")
    finally:
        stop_qemu(process, connection)

    process, connection = start_qemu(qemu, image, disk, second_log, backend)
    try:
        prepare_diskfs(connection, second_log, backend)
        wait_diskfs_mounted(second_log, backend)
        send_and_wait(connection, second_log, "cat /nested/deep/note.txt\n", "\npersisted-v3\n")
        send_and_wait(connection, second_log, "ls -l /nested/deep\n", "0600")
        send_and_wait(connection, second_log, "cat /nested/deep/relative.txt\n", "\nrelative-data\n")
        send_and_wait(connection, second_log, "ls -l /\n", "0700 1000 1000 alice-dir/")
        send_and_wait(connection, second_log, "ls -l /alice-dir\n", "0600 1000 1000 private.txt")
        send_and_wait(connection, second_log, "cat /alice-dir/private.txt\n", "\nalice-data\n")
        send_and_wait(connection, second_log, "fsck\n", "fsck: DiskFS OK")
        send_and_wait(connection, second_log, "rmdir /nested\n",
                      "rmdir: directory not found or not empty")
        send_and_wait(connection, second_log, "rm /nested/deep/relative.txt\n", "removed")
        send_and_wait(connection, second_log, "rm /nested/deep/note.txt\n", "removed")
        send_and_wait(connection, second_log, "rmdir /nested/deep\n", "removed directory")
        send_and_wait(connection, second_log, "rmdir /nested\n", "removed directory")
        send_and_wait(connection, second_log, "logout\n", "Logged out")
        send_and_wait(connection, second_log, "cat /alice-dir/private.txt\n", "permission denied")
        send_and_wait(connection, second_log, "fsck\n", "fsck: DiskFS OK")
    finally:
        stop_qemu(process, connection)

    process, connection = start_qemu(qemu, image, disk, third_log, backend)
    try:
        prepare_diskfs(connection, third_log, backend)
        wait_diskfs_mounted(third_log, backend)
        send_and_wait(connection, third_log, "cat /nested/deep/note.txt\n", "cat: file not found")
        send_and_wait(connection, third_log, "fsck\n", "fsck: DiskFS OK")
    finally:
        stop_qemu(process, connection)
    print("DiskFS v3 persistence: OK")


def run_v3_journal(qemu, image, disk, prefix, backend):
    metadata_lbas = tuple(range(0, 26))
    journal_lbas = tuple(range(154, 182))
    first_log = prefix + "-v3-journal-first.log"
    second_log = prefix + "-v3-journal-second.log"
    third_log = prefix + "-v3-journal-third.log"
    fourth_log = prefix + "-v3-journal-fourth.log"
    fifth_log = prefix + "-v3-journal-fifth.log"

    process, connection = start_qemu(qemu, image, disk, first_log, backend)
    try:
        prepare_diskfs(connection, first_log, backend)
        send_and_wait(connection, first_log, "format v3 confirm\n",
                      "Data disk formatted as DiskFS v3")
        send_and_wait(connection, first_log, "mkdir /nested\n", "created directory")
        send_and_wait(connection, first_log, "write /nested/note.txt old-data\n",
                      "written to RAMFS and disk")
    finally:
        stop_qemu(process, connection)
    old_metadata = read_sector_set(disk, metadata_lbas)
    old_journal = read_sector_set(disk, journal_lbas)

    process, connection = start_qemu(qemu, image, disk, second_log, backend)
    try:
        prepare_diskfs(connection, second_log, backend)
        wait_diskfs_mounted(second_log, backend)
        send_and_wait(connection, second_log, "write /nested/note.txt new-data\n",
                      "written to RAMFS and disk")
    finally:
        stop_qemu(process, connection)
    new_journal = read_sector_set(disk, journal_lbas)
    new_data = read_sector_set(disk, (90,))

    write_sector_set(disk, old_metadata)
    write_sector_set(disk, old_journal)
    write_sector_set(disk, {90: b"X" * 512})
    process, connection = start_qemu(qemu, image, disk, third_log, backend)
    try:
        prepare_diskfs(connection, third_log, backend)
        wait_diskfs_mounted(third_log, backend)
        send_and_wait(connection, third_log, "cat /nested/note.txt\n", "\nold-data\n")
    finally:
        stop_qemu(process, connection)

    write_sector_set(disk, old_metadata)
    write_sector_set(disk, new_journal)
    write_sector_set(disk, new_data)
    write_sector_set(disk, {0: b"X" * 512})
    process, connection = start_qemu(qemu, image, disk, fourth_log, backend)
    try:
        prepare_diskfs(connection, fourth_log, backend)
        wait_diskfs_mounted(fourth_log, backend)
        send_and_wait(connection, fourth_log, "cat /nested/note.txt\n", "\nnew-data\n")
        send_and_wait(connection, fourth_log, "fsck\n",
                      "fsck: errors found; use 'fsck repair confirm'")
        send_and_wait(connection, fourth_log, "fsck repair confirm\n",
                      "fsck: metadata repaired; reboot to verify")
    finally:
        stop_qemu(process, connection)

    process, connection = start_qemu(qemu, image, disk, fifth_log, backend)
    try:
        prepare_diskfs(connection, fifth_log, backend)
        wait_diskfs_mounted(fifth_log, backend)
        send_and_wait(connection, fifth_log, "fsck\n", "fsck: DiskFS OK")
        send_and_wait(connection, fifth_log, "cat /nested/note.txt\n", "\nnew-data\n")
    finally:
        stop_qemu(process, connection)
    print("DiskFS v3 journal and fsck: OK")


def run_namespaces(qemu, image, disk, prefix, backend):
    first_log = prefix + "-namespaces-first.log"
    second_log = prefix + "-namespaces-second.log"
    third_log = prefix + "-namespaces-third.log"

    process, connection = start_qemu(qemu, image, disk, first_log, backend)
    try:
        prepare_diskfs(connection, first_log, backend)
        send_text(connection, "nvme namespaces\n")
        wait_for(first_log, "NSID 1")
        wait_for(first_log, "NSID 2")
        send_text(connection, "nvme use 1\n")
        wait_for(first_log, "NVMe namespace 1 selected")
        send_text(connection, "format confirm\n")
        wait_for(first_log, "Data disk formatted")
        send_text(connection, "write hello.txt first-data\n")
        wait_for(first_log, "written to RAMFS and disk")
    finally:
        stop_qemu(process, connection)

    process, connection = start_qemu(qemu, image, disk, second_log, backend)
    try:
        prepare_diskfs(connection, second_log, backend)
        send_text(connection, "nvme use 2\n")
        wait_for(second_log, "NVMe namespace 2 selected")
        send_text(connection, "format confirm\n")
        wait_for(second_log, "Data disk formatted")
        send_text(connection, "write hello.txt second-data\n")
        wait_for(second_log, "written to RAMFS and disk")
    finally:
        stop_qemu(process, connection)

    process, connection = start_qemu(qemu, image, disk, third_log, backend)
    try:
        prepare_diskfs(connection, third_log, backend)
        wait_diskfs_mounted(third_log, backend)
        send_text(connection, "cat hello.txt\n")
        wait_for(third_log, "\nfirst-data\n")
        send_text(connection, "nvme use 2\n")
        wait_for(third_log, "NVMe namespace 2 selected and DiskFS mounted")
        send_text(connection, "cat hello.txt\n")
        wait_for(third_log, "\nsecond-data\n")
    finally:
        stop_qemu(process, connection)
    print("NVMe multiple namespaces: OK")


def main():
    if (len(sys.argv) not in (3, 4, 5) or
            (len(sys.argv) >= 4 and sys.argv[3] not in ("ata", "ahci", "nvme", "nvme4k", "nvme2", "nvme4k2")) or
            (len(sys.argv) == 5 and sys.argv[4] not in ("recover", "atomic", "namespaces", "journal", "fsck", "v3", "v3journal"))):
        print("usage: test-persistence.py IMAGE WORK_PREFIX [ata|ahci|nvme|nvme4k|nvme2|nvme4k2] [recover|atomic|namespaces|journal|fsck|v3|v3journal]", file=sys.stderr)
        return 2
    backend = sys.argv[3] if len(sys.argv) >= 4 else ""
    mode = sys.argv[4] if len(sys.argv) == 5 else ""
    recover = mode == "recover"
    image = os.path.abspath(sys.argv[1])
    prefix = os.path.abspath(sys.argv[2])
    disk = prefix + ".img"
    first_log = prefix + "-first.log"
    second_log = prefix + "-second.log"
    recovery_log = prefix + "-recovery.log"
    with open(disk, "wb") as stream:
        stream.truncate(1024 * 1024)
    if mode == "namespaces":
        with open(disk + ".second", "wb") as stream:
            stream.truncate(1024 * 1024)
    qemu = os.environ.get("QEMU", "qemu-system-x86_64")
    try:
        if mode == "atomic":
            run_atomic(qemu, image, disk, prefix, backend)
            return 0
        if mode == "journal":
            run_journal(qemu, image, disk, prefix, backend)
            return 0
        if mode == "fsck":
            run_fsck(qemu, image, disk, prefix, backend)
            return 0
        if mode == "v3":
            run_v3(qemu, image, disk, prefix, backend)
            return 0
        if mode == "v3journal":
            run_v3_journal(qemu, image, disk, prefix, backend)
            return 0
        if mode == "namespaces":
            run_namespaces(qemu, image, disk, prefix, backend)
            return 0
        process, connection = start_qemu(qemu, image, disk, first_log, backend)
        try:
            prepare_diskfs(connection, first_log, backend)
            send_text(connection, "format confirm\n")
            wait_for(first_log, "Data disk formatted")
            send_text(connection, "mkdir /nested\n")
            wait_for(first_log, "created directory")
            send_text(connection, "write /nested/volatile.txt nested-data\n")
            wait_for(first_log, "written to RAM only; DiskFS v2 is flat")
            send_text(connection, "cat /nested/volatile.txt\n")
            wait_for(first_log, "\nnested-data\n")
            send_text(connection, "write /hello.txt persisted-data\n")
            wait_for(first_log, "written to RAMFS and disk")
            send_text(connection, "cat hello.txt\n")
            wait_for(first_log, "\npersisted-data\n")
        finally:
            stop_qemu(process, connection)

        process, connection = start_qemu(qemu, image, disk, second_log, backend)
        try:
            prepare_diskfs(connection, second_log, backend)
            wait_diskfs_mounted(second_log, backend)
            send_text(connection, "cat hello.txt\n")
            wait_for(second_log, "\npersisted-data\n")
            send_text(connection, "ls\n")
            wait_for(second_log, "hello.txt")
            send_text(connection, "cat /nested/volatile.txt\n")
            wait_for(second_log, "cat: file not found")
        finally:
            stop_qemu(process, connection)

        if recover:
            with open(disk, "r+b") as stream:
                stream.seek(0)
                stream.write(b"X")
            process, connection = start_qemu(qemu, image, disk, recovery_log, backend)
            try:
                prepare_diskfs(connection, recovery_log, backend)
                wait_diskfs_mounted(recovery_log, backend)
                send_text(connection, "cat hello.txt\n")
                wait_for(recovery_log, "\npersisted-data\n")
            finally:
                stop_qemu(process, connection)
            print("Metadata recovery after primary corruption: OK")
        else:
            print((backend.upper() if backend else "ATA") + " disk persistence across reboot: OK")
        return 0
    except Exception as error:
        print("Disk persistence test failed: " + str(error), file=sys.stderr)
        for path in (first_log, second_log, recovery_log):
            output = read_log(path)
            if output:
                print(output, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
