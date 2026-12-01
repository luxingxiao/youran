"""Provision a TokenHub key or start one on-device GLM probe from the serial console."""
import argparse
import csv
import os
import re
from pathlib import Path
import subprocess
import sys
import tempfile
import time

import serial


def provision(port, key_file):
    key = key_file.read_text().strip()
    if not key or len(key.encode()) >= 512 or any(c.isspace() for c in key):
        raise ValueError("Expected a single TokenHub API key")
    components = Path(os.environ["IDF_PATH"]) / "components"
    with tempfile.TemporaryDirectory() as tmp:
        csv_path = Path(tmp) / "config.csv"
        image = Path(tmp) / "config.bin"
        with csv_path.open("w", newline="") as out:
            writer = csv.writer(out)
            writer.writerows([["key","type","encoding","value"], ["tokenhub","namespace","",""],
                              ["api_key","data","string",key]])
        subprocess.run([sys.executable, str(components / "nvs_flash/nvs_partition_generator/nvs_partition_gen.py"),
                        "generate", str(csv_path), str(image), "0x6000"], check=True)
        subprocess.run([sys.executable, str(components / "partition_table/parttool.py"), "--port", port,
                        "write_partition", "--partition-name", "xd_model", "--input", str(image)], check=True)


def probe(port):
    with serial.Serial(port, 115200, timeout=0.5) as dev:
        dev.reset_input_buffer()
        started = False
        next_try = 0
        deadline = time.monotonic() + 150
        while time.monotonic() < deadline:
            if not started and time.monotonic() >= next_try:
                dev.write(b"?")
                next_try = time.monotonic() + 4
            line = dev.readline(4096).decode(errors="replace").strip()
            if line.startswith("XD_DIRECT "):
                print(line, flush=True)
                started = True
            elif started and line.startswith("XD_RESULT "):
                print(line, flush=True)
                return 0 if line.startswith("XD_RESULT PASS ") else 1
            elif started and ("cert_chain verification failed" in line or "Certificate validated" in line):
                print("TLS certificate:", "valid" if "validated" in line else "invalid", flush=True)
            elif started and "LLM error:" in line:
                code = re.search(r"LLM error: HTTP (\d{3})", line)
                print("Model endpoint HTTP status:", code[1] if code else "unknown", flush=True)
        raise TimeoutError("No on-device result")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port")
    parser.add_argument("--provision", type=Path, metavar="KEY_FILE")
    args = parser.parse_args()
    if args.provision:
        provision(args.port, args.provision)
    else:
        sys.exit(probe(args.port))
