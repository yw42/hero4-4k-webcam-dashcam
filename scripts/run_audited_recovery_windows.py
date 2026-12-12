#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Host driver for audited HERO4 Black NAND recovery over USB Ethernet (10.9.9.1)."""
import datetime
import hashlib
import json
import pathlib
import socket
import sys
import time

CAMERA_IP = "10.9.9.1"
EXPECTED_TGZ_SHA256 = "c92c3c58049abdea33d087d95c0fd396c031ca658a586a02f0b502b6918952a1"
EXPECTED_MTD1_SIZE = 0x010E0000  # 17,694,720 bytes


def read_log():
    with socket.create_connection((CAMERA_IP, 2324), timeout=10) as s:
        chunks = []
        while True:
            b = s.recv(65536)
            if not b:
                break
            chunks.append(b)
        return b"".join(chunks).decode("utf-8", errors="replace")


def wait_for_marker(marker, log_file, seen_lines, timeout_s=300):
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        try:
            text = read_log()
            lines = text.splitlines()
            if len(lines) > seen_lines[0]:
                for line in lines[seen_lines[0]:]:
                    print(f"[CAM] {line}", flush=True)
                seen_lines[0] = len(lines)
                log_file.write_text(text, encoding="utf-8")
            for line in lines:
                if line.startswith("FAIL:"):
                    raise RuntimeError(f"Camera reported failure: {line}")
            if any(marker in line for line in lines):
                return text
        except OSError:
            pass
        time.sleep(1.5)
    raise TimeoutError(f"Timed out waiting for marker {marker!r}")


def main():
    repo = pathlib.Path(__file__).resolve().parents[1]
    tgz_path = repo / "build/recovery-audit/h4-recovery.tgz"
    tgz_bytes = tgz_path.read_bytes()
    tgz_sha = hashlib.sha256(tgz_bytes).hexdigest()
    if tgz_sha != EXPECTED_TGZ_SHA256:
        raise RuntimeError(f"Local h4-recovery.tgz SHA256 mismatch: {tgz_sha}")
    print(f"Verified local h4-recovery.tgz ({len(tgz_bytes)} bytes, sha256={tgz_sha[:16]}...)", flush=True)

    stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%dT%H%M%SZ")
    out_dir = repo / "build/logs" / f"windows-recovery-{stamp}"
    out_dir.mkdir(parents=True, exist_ok=False)
    cam_log = out_dir / "camera-recovery.log"
    seen = [0]

    print(f"Output dir: {out_dir}", flush=True)
    print("Waiting for camera audited recovery init on 10.9.9.1:2324 ...", flush=True)
    wait_for_marker("R01 READY_CAL_DUMP", cam_log, seen, timeout_s=120)

    # Step 1: Receive read-only mtd1 calibration_data snapshot
    print("Downloading read-only mtd1 calibration_data from 10.9.9.1:2327 ...", flush=True)
    cal_path = out_dir / "mtd1-calibration.bin"
    h = hashlib.sha256()
    total = 0
    with socket.create_connection((CAMERA_IP, 2327), timeout=30) as s, cal_path.open("wb") as f:
        s.settimeout(60)
        while True:
            buf = s.recv(65536)
            if not buf:
                break
            f.write(buf)
            h.update(buf)
            total += len(buf)
    cal_sha = h.hexdigest()
    print(f"Saved mtd1 calibration_data: {total} bytes (expected {EXPECTED_MTD1_SIZE}), sha256={cal_sha}", flush=True)
    if total != EXPECTED_MTD1_SIZE:
        raise RuntimeError(f"Unexpected mtd1 size: got {total}, expected {EXPECTED_MTD1_SIZE}")

    wait_for_marker("R03 READY_PAYLOAD_UPLOAD", cam_log, seen, timeout_s=60)

    # Step 2: Upload verified h4-recovery.tgz
    print("Uploading verified h4-recovery.tgz to 10.9.9.1:2326 ...", flush=True)
    t0 = time.monotonic()
    with socket.create_connection((CAMERA_IP, 2326), timeout=30) as s:
        s.settimeout(120)
        s.sendall(tgz_bytes)
        s.shutdown(socket.SHUT_WR)
    dt = time.monotonic() - t0
    print(f"Upload complete in {dt:.1f}s ({len(tgz_bytes)/max(dt,0.001)/1024/1024:.2f} MiB/s)", flush=True)

    # Step 3: Stream live progress until all 9 sections are written AND readback-verified
    final_log = wait_for_marker("R99 RECOVERY_COMPLETE_ALL_9_VERIFIED", cam_log, seen, timeout_s=360)
    summary = {
        "utc": stamp,
        "status": "RECOVERY_COMPLETE_ALL_9_VERIFIED",
        "tgz_sha256": tgz_sha,
        "mtd1_calibration_bytes": total,
        "mtd1_calibration_sha256": cal_sha,
        "camera_log_lines": len(final_log.splitlines()),
    }
    (out_dir / "recovery-summary.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(summary, indent=2), flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
