#!/usr/bin/env python3
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

OFFSET = 1048576
OWNER_GUID = "a0baa8a3-041d-48a8-bc87-c36d121b5e3d"


def run(command):
    result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    if result.returncode != 0:
        lines = result.stderr.strip().splitlines()
        detail = lines[-1] if lines else "unknown error"
        raise RuntimeError(f"{Path(command[0]).name} failed: {detail}")


def require_file(path, description):
    if path.is_symlink() or not path.is_file():
        raise RuntimeError(f"{description} must be a regular file: {path}")


def prepare_output(path):
    if path.is_symlink() or (path.exists() and not path.is_file()):
        raise RuntimeError(f"output must be a regular file: {path}")
    if path.exists() or path.is_symlink():
        path.unlink()


def read_log(path):
    try:
        return path.read_text(encoding="utf-8", errors="replace").replace("\r\n", "\n")
    except FileNotFoundError:
        return ""


def run_qemu(qemu, code, variables, image, log):
    prepare_output(log)
    command = [
        qemu,
        "-machine", "q35",
        "-drive", f"if=pflash,format=raw,unit=0,file={code},readonly=on",
        "-drive", f"if=pflash,format=raw,unit=1,file={variables}",
        "-drive", f"file={image},format=raw,if=ide,snapshot=on",
        "-m", "128M",
        "-display", "none",
        "-serial", f"file:{log}",
        "-no-reboot",
    ]
    process = subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    try:
        _, stderr = process.communicate(timeout=20)
    except subprocess.TimeoutExpired:
        process.terminate()
        try:
            _, stderr = process.communicate(timeout=3)
        except subprocess.TimeoutExpired:
            process.kill()
            _, stderr = process.communicate()
    return read_log(log), stderr.decode("utf-8", errors="replace")


def require_log(log, expected, label, stderr):
    if expected not in log:
        detail = stderr.strip().splitlines()
        suffix = f": {detail[-1]}" if detail else ""
        raise RuntimeError(f"{label}: missing {expected!r}{suffix}")


def main():
    if len(sys.argv) != 5:
        print("usage: test-secure-boot.py USB_IMAGE WORK_PREFIX OVMF_CODE OVMF_VARS", file=sys.stderr)
        return 2
    image = Path(sys.argv[1]).absolute()
    prefix = Path(sys.argv[2]).absolute()
    code = Path(sys.argv[3]).absolute()
    variables = Path(sys.argv[4]).absolute()
    require_file(image, "USB image")
    require_file(code, "OVMF Secure Boot code")
    require_file(variables, "OVMF variable store")
    qemu = os.environ.get("QEMU", "qemu-system-x86_64")
    for tool in ("openssl", "sbsign", "virt-fw-vars", "mcopy", qemu):
        if shutil.which(tool) is None:
            raise RuntimeError(f"required tool not found: {tool}")
    prefix.parent.mkdir(parents=True, exist_ok=True)
    signed_image = Path(str(prefix) + "-signed.img")
    if image.resolve() == signed_image.resolve():
        raise RuntimeError("signed output must differ from the input image")
    prepare_output(signed_image)
    signed_variables = Path(str(prefix) + "-signed-vars.fd")
    unsigned_variables = Path(str(prefix) + "-unsigned-vars.fd")
    base_variables = Path(str(prefix) + "-vars.fd")
    signed_log = Path(str(prefix) + "-signed.log")
    unsigned_log = Path(str(prefix) + "-unsigned.log")
    for path in (signed_variables, unsigned_variables, base_variables):
        prepare_output(path)

    with tempfile.TemporaryDirectory(prefix="lumos-secure-boot-") as temporary:
        work = Path(temporary)
        key = work / "key.pem"
        certificate = work / "cert.pem"
        unsigned_efi = work / "unsigned.efi"
        signed_efi = work / "signed.efi"
        subprocess.run(
            [
                "openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
                "-days", "1", "-subj", "/CN=Lumos QEMU Test Key",
                "-keyout", str(key), "-out", str(certificate),
            ],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            check=True,
        )
        run(["mcopy", "-i", f"{image}@@{OFFSET}", "::/EFI/BOOT/BOOTX64.EFI", str(unsigned_efi)])
        run(["sbsign", "--key", str(key), "--cert", str(certificate),
             "--output", str(signed_efi), str(unsigned_efi)])
        shutil.copyfile(image, signed_image)
        run(["mcopy", "-o", "-i", f"{signed_image}@@{OFFSET}", str(signed_efi),
             "::/EFI/BOOT/BOOTX64.EFI"])
        shutil.copyfile(variables, base_variables)
        run([
            "virt-fw-vars", "--inplace", str(base_variables),
            "--set-pk", OWNER_GUID, str(certificate),
            "--add-kek", OWNER_GUID, str(certificate),
            "--add-db", OWNER_GUID, str(certificate),
            "--sb",
        ])
        shutil.copyfile(base_variables, signed_variables)
        shutil.copyfile(base_variables, unsigned_variables)

    signed_text, signed_error = run_qemu(qemu, code, signed_variables, signed_image, signed_log)
    require_log(signed_text, "LUMOS boot:", "signed Secure Boot boot", signed_error)
    require_log(signed_text, "GUI: OK", "signed Secure Boot GUI", signed_error)
    require_log(signed_text, "lumos> ", "signed Secure Boot shell", signed_error)
    print("Secure Boot signed image: OK")

    unsigned_text, unsigned_error = run_qemu(qemu, code, unsigned_variables, image, unsigned_log)
    require_log(unsigned_text, "Access Denied", "unsigned Secure Boot rejection", unsigned_error)
    require_log(unsigned_text, "No bootable option or device was found",
                "unsigned Secure Boot rejection", unsigned_error)
    if "LUMOS boot:" in unsigned_text:
        raise RuntimeError("unsigned image reached the Lumos kernel")
    print("Secure Boot unsigned rejection: OK")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as error:
        print(f"Secure Boot test failed: {error}", file=sys.stderr)
        sys.exit(1)
