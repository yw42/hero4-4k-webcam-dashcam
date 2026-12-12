#!/usr/bin/env python3
"""Minimal read-only probe for GoPro HERO4 Amba 4255:0009 on Windows (libusb)."""
import argparse
import ctypes
import datetime
import os
from pathlib import Path
import platform
import struct
import sys
import time


def is_admin():
    if os.name == "nt":
        try:
            return bool(ctypes.windll.shell32.IsUserAnAdmin())
        except Exception:
            return None
    return os.geteuid() == 0


def run_transfer(label, fn):
    t0 = time.monotonic()
    try:
        data = bytes(fn())
        dt_ms = (time.monotonic() - t0) * 1000.0
        print(f"{label}: OK len={len(data)} dt_ms={dt_ms:.1f} hex={data.hex()}", flush=True)
        return True, data
    except Exception as exc:
        dt_ms = (time.monotonic() - t0) * 1000.0
        print(f"{label}: FAIL dt_ms={dt_ms:.1f} err={exc!r}", flush=True)
        return False, b""


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--with-reset", action="store_true", help="Call libusb reset_device before register read")
    parser.add_argument("--with-cfg0", action="store_true", help="Call SET_CONFIGURATION(0) before register read")
    parser.add_argument("--debug", action="store_true", help="Enable LIBUSB_DEBUG=4")
    args = parser.parse_args()

    repo_root = Path(__file__).resolve().parents[1]
    stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%dT%H%M%S%fZ")
    log_path = repo_root / "build" / "logs" / f"windows-usb-probe-{stamp}.log"
    log_path.parent.mkdir(parents=True, exist_ok=True)
    print(f"Log: {log_path}", flush=True)

    if args.debug:
        os.environ["LIBUSB_DEBUG"] = "4"

    import libusb_package
    import usb.backend.libusb1
    import usb.core

    lines = []

    class Tee:
        def __init__(self, f):
            self.f = f

        def write(self, s):
            sys.__stdout__.write(s)
            self.f.write(s)

        def flush(self):
            sys.__stdout__.flush()
            self.f.flush()

    with log_path.open("w", encoding="utf-8") as lf:
        old_out, old_err = sys.stdout, sys.stderr
        sys.stdout = Tee(lf)
        sys.stderr = Tee(lf)
        try:
            print(f"UTC={stamp}", flush=True)
            print(f"Platform={platform.platform()} Python={platform.python_version()} Admin={is_admin()}", flush=True)
            print(f"libusb_path={libusb_package.get_library_path()}", flush=True)
            print(f"Options: with_reset={args.with_reset} with_cfg0={args.with_cfg0}", flush=True)

            backend = usb.backend.libusb1.get_backend(find_library=libusb_package.find_library)
            dev = usb.core.find(idVendor=0x4255, idProduct=0x0009, backend=backend)
            if dev is None:
                print("DEVICE_ABSENT", flush=True)
                return 2

            print(
                f"DEVICE_FOUND bus={getattr(dev, 'bus', None)} addr={getattr(dev, 'address', None)} "
                f"speed={getattr(dev, 'speed', None)}",
                flush=True,
            )

            try:
                dev._ctx.managed_open()
                print("OPEN_HANDLE_OK", flush=True)
            except Exception as exc:
                print(f"OPEN_HANDLE_FAIL: {exc!r}", flush=True)
                return 1

            ok_desc, desc = run_transfer(
                "DEV_DESC",
                lambda: dev.ctrl_transfer(0x80, 6, 0x0100, 0, 18, timeout=3000),
            )
            if not ok_desc or len(desc) != 18 or desc[8:12] != bytes.fromhex("55420900"):
                print("DEV_DESC_INVALID", flush=True)
                return 3

            run_transfer(
                "CFG_DESC_9",
                lambda: dev.ctrl_transfer(0x80, 6, 0x0200, 0, 9, timeout=3000),
            )

            if args.with_reset:
                t0 = time.monotonic()
                try:
                    dev.reset()
                    print(f"RESET: OK dt_ms={(time.monotonic()-t0)*1000:.1f}", flush=True)
                except Exception as exc:
                    print(f"RESET: FAIL dt_ms={(time.monotonic()-t0)*1000:.1f} err={exc!r}", flush=True)

            if args.with_cfg0:
                run_transfer(
                    "SET_CFG_0",
                    lambda: dev.ctrl_transfer(0x00, 9, 0, 0, None, timeout=3000),
                )

            # Fixed read-only DDR clock config register 0x701702B0 (not NAND)
            ok_reg, reg_bytes = run_transfer(
                "VENDOR_READ_0x701702B0",
                lambda: dev.ctrl_transfer(0xC0, 0, 0x7017, 0x02B0, 4, timeout=3000),
            )
            if ok_reg and len(reg_bytes) == 4:
                val = struct.unpack("<I", reg_bytes)[0]
                print(f"REG_0x701702B0=0x{val:08x}", flush=True)
                print("PROBE_PASS", flush=True)
                return 0
            print("PROBE_FAIL_VENDOR_READ", flush=True)
            return 6
        finally:
            sys.stdout, sys.stderr = old_out, old_err


if __name__ == "__main__":
    sys.exit(main())
