"""Linux PTY integration test: split frames, CRC failure, timeout and recovery."""
import json
import os
import pty
import select
import subprocess
import sys
import termios
import tempfile
import time
from pathlib import Path


def frame(payload):
    crc = 0xFFFF
    for byte in payload:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ (0xA001 if crc & 1 else 0)
    return bytes(payload) + crc.to_bytes(2, "little")


def request(master):
    data = b""
    deadline = time.monotonic() + 10
    while len(data) < 8:
        remaining = max(0, deadline - time.monotonic())
        assert select.select([master], [], [], remaining)[0], "request timed out"
        data += os.read(master, 8 - len(data))
    assert data == frame([1, 3, 0, 0, 0, 2]), data.hex()


def snapshot(path, predicate):
    deadline = time.monotonic() + 8
    while time.monotonic() < deadline:
        if path.exists():
            data = json.loads(path.read_text())
            if predicate(data):
                return data
        time.sleep(0.02)
    raise AssertionError("expected snapshot missing")


def main():
    master, slave = pty.openpty()
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / "snapshot.json"
        args = [sys.argv[1], os.ttyname(slave), "1", "0", "2", str(path)]
        for option in ("--baud=12345", "--timeout-ms=99", "--unknown"):
            assert subprocess.run(args + [option], timeout=3).returncode == 2
        process = subprocess.Popen(args + ["--baud=19200", "--timeout-ms=500"])
        try:
            request(master)
            assert termios.tcgetattr(slave)[4:6] == [termios.B19200, termios.B19200]
            reply = frame([1, 3, 4, 0, 42, 1, 0])
            os.write(master, reply[:3])
            time.sleep(0.03)
            os.write(master, reply[3:])
            data = snapshot(path, lambda x: x["successes"] == 1)
            assert data["online"] and data["registers"] == [42, 256]
            request(master)
            os.write(master, reply[:-1] + bytes([reply[-1] ^ 1]))
            data = snapshot(path, lambda x: x["failures"] == 1)
            assert not data["online"] and data["registers"] == []
            request(master)  # no reply, exercise the absolute deadline
            snapshot(path, lambda x: x["failures"] == 2)
            request(master)
            os.write(master, frame([1, 0x83, 2]))
            data = snapshot(path, lambda x: x["failures"] == 3)
            assert data["exception"] == 2
            request(master)
            os.write(master, reply)
            data = snapshot(path, lambda x: x["successes"] == 2)
            assert data["online"] and data["failures"] == 3
        finally:
            process.terminate()
            try:
                process.wait(timeout=3)
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait()
                os.close(master)
                os.close(slave)
        assert process.returncode == 0
    print("PTY integration passed")



def test_hotplug(binary):
    """A stable device symlink reappears when a disconnected USB UART returns."""
    master, slave = pty.openpty()
    next_master, next_slave = pty.openpty()
    with tempfile.TemporaryDirectory() as directory:
        device = Path(directory) / "serial"
        path = Path(directory) / "snapshot.json"
        process = subprocess.Popen(
            [binary, str(device), "1", "0", "2", str(path), "--timeout-ms=500"]
        )
        try:
            data = snapshot(path, lambda x: x["failures"] >= 1)
            assert not data["online"]
            device.symlink_to(os.ttyname(slave))
            request(master)
            os.write(master, frame([1, 3, 4, 0, 42, 1, 0]))
            data = snapshot(path, lambda x: x["successes"] == 1)
            assert data["online"]
            failure_count = data["failures"]

            os.close(master)
            master = None
            device.unlink()
            data = snapshot(path, lambda x: x["failures"] > failure_count)
            assert not data["online"] and data["registers"] == []

            device.symlink_to(os.ttyname(next_slave))
            request(next_master)
            os.write(next_master, frame([1, 3, 4, 0, 99, 0, 100]))
            data = snapshot(path, lambda x: x["successes"] == 2)
            assert data["online"] and data["registers"] == [99, 100]
        finally:
            process.terminate()
            try:
                process.wait(timeout=3)
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait()
                for fd in (master, slave, next_master, next_slave):
                    if fd is not None:
                        os.close(fd)
        assert process.returncode == 0
    print("PTY hotplug recovery passed")


if __name__ == "__main__":
    main()
    test_hotplug(sys.argv[1])
