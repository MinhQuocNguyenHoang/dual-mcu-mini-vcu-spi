#!/usr/bin/env python3
"""
Dual-MCU HIL Serial Console Monitor & Log Recorder.
Displays ESP32 (MCU1) and STM32 (MCU2) logs side-by-side with timestamps,
and optionally saves a session log file for demo/report evidence.

Usage:
    python3 tests/hil/hil_test_runner.py --esp /dev/ttyUSB0 --stm /dev/ttyUSB1
    python3 tests/hil/hil_test_runner.py --esp /dev/ttyUSB0 --log demo_log.txt
"""
import argparse
import datetime
import sys
import threading
import time

try:
    import serial
except ImportError:
    print("Missing pyserial. Install with: pip install -r tests/hil/requirements.txt")
    sys.exit(1)


def reader_thread(port: str, baud: int, tag: str, stop_evt: threading.Event,
                  log_lock: threading.Lock, log_fp):
    try:
        ser = serial.Serial(port, baud, timeout=0.2)
    except serial.SerialException as exc:
        print(f"[{tag}] Failed to open {port}: {exc}")
        return

    with ser:
        print(f"[{tag}] Connected on {port} @ {baud} bps")
        while not stop_evt.is_set():
            raw = ser.readline()
            if not raw:
                continue
            text = raw.decode("utf-8", errors="replace").rstrip()
            ts = datetime.datetime.now().strftime("%H:%M:%S.%f")[:-3]
            line = f"{ts} [{tag}] {text}"
            with log_lock:
                print(line, flush=True)
                if log_fp is not None:
                    log_fp.write(line + "\n")
                    log_fp.flush()


def main():
    parser = argparse.ArgumentParser(description="Dual-MCU SPI/BLE HIL Console Monitor")
    parser.add_argument("--esp", required=True, help="ESP32 serial port (e.g. /dev/ttyUSB0 or COM3)")
    parser.add_argument("--stm", default=None, help="STM32 USB-TTL serial port (optional)")
    parser.add_argument("--baud", type=int, default=115200, help="Baud rate (default: 115200)")
    parser.add_argument("--log", default=None, help="Save combined log to file")
    args = parser.parse_args()

    stop_evt = threading.Event()
    log_lock = threading.Lock()
    log_fp = open(args.log, "a", encoding="utf-8") if args.log else None

    threads = [
        threading.Thread(
            target=reader_thread,
            args=(args.esp, args.baud, "ESP32", stop_evt, log_lock, log_fp),
            daemon=True,
        )
    ]
    if args.stm:
        threads.append(
            threading.Thread(
                target=reader_thread,
                args=(args.stm, args.baud, "STM32", stop_evt, log_lock, log_fp),
                daemon=True,
            )
        )

    for t in threads:
        t.start()

    print("Monitoring Dual-MCU consoles. Send BLE commands via Simplicity Connect (Ctrl+C to stop)...")
    try:
        while any(t.is_alive() for t in threads):
            time.sleep(0.2)
    except KeyboardInterrupt:
        print("\nStopping monitor...")
        stop_evt.set()
        for t in threads:
            t.join(timeout=1.0)
    finally:
        if log_fp:
            log_fp.close()


if __name__ == "__main__":
    main()
