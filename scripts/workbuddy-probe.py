"""Run one ESP-Claw model probe over USB using an authenticated CodeBuddy CLI."""
import argparse
import json
import subprocess
import tempfile
import time

import serial


def infer(cli, model, messages):
    prompt = messages[-1]["content"]
    if not isinstance(prompt, str) or messages[-1]["role"] != "user":
        raise ValueError("Unsupported request")
    with tempfile.TemporaryDirectory() as directory:
        result = subprocess.run(
            [cli, "-p", prompt, "--model", model, "--tools", "", "--strict-mcp-config",
             "--no-session-persistence", "--output-format", "stream-json", "--verbose"],
            cwd=directory, capture_output=True, text=True, timeout=75,
        )
    if result.returncode:
        raise RuntimeError("CodeBuddy failed. Check /login and model availability.")
    credits, actual, answer = None, None, None
    for line in result.stdout.splitlines():
        event = json.loads(line)
        usage = event.get("_meta", {}).get("codebuddy.ai/turnUsage", {})
        if usage.get("kind") == "snapshot":
            credits = usage["total"].get("credits")
            actual = [s.get("model") for s in usage["stages"] if s.get("source") == "model"]
        if event.get("type") == "result" and not event.get("is_error"):
            answer = event.get("result")
    if not isinstance(answer, str) or len(answer.encode()) > 512:
        raise ValueError("Missing or oversized model reply")
    print(f"Model={actual}, credits={credits}, reply={answer}", flush=True)
    return answer


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port")
    parser.add_argument("--cli", default="codebuddy")
    parser.add_argument("--model", default="glm-5.3")
    args = parser.parse_args()
    with serial.Serial(args.port, 115200, timeout=0.5) as port:
        port.reset_input_buffer()
        deadline = time.monotonic() + 110
        next_start = 0
        received = False
        while time.monotonic() < deadline:
            if not received and time.monotonic() >= next_start:
                port.write(b"?")
                next_start = time.monotonic() + 4
            line = port.readline(8192).decode(errors="replace").strip()
            if line.startswith("XD_REQUEST ") and not received:
                received = True
                packet = json.loads(line.removeprefix("XD_REQUEST "))
                print("ESP-Claw request:", packet["messages"][-1]["content"], flush=True)
                try:
                    text = infer(args.cli, args.model, packet["messages"])
                except Exception:
                    port.write((json.dumps({"id": packet["id"], "error": True})+"\n").encode())
                    raise
                port.write((json.dumps({"id": packet["id"], "text": text})+"\n").encode())
            elif received and line == "XD_RESULT PASS":
                print("ESP-Claw verified the model response on device.")
                return
            elif received and line == "XD_RESULT FAIL":
                raise RuntimeError("On-device check failed")
        raise TimeoutError("No completed on-device probe")


if __name__ == "__main__":
    main()
