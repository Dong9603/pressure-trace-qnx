"""Rebuild and run the two QNX incident replays from an extracted source kit."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import subprocess
import sys
from uuid import uuid4


ROOT = Path(__file__).resolve().parent
RESULT_FILES = ("controller.csv", "reader.csv", "confirmation.csv", "runs.csv", "sweep.csv")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qnx-env", type=Path, required=True, help="SDP 8.0 qnxsdp-env.bat")
    parser.add_argument("--target", required=True, help="OpenSSH host or user@host for an x86_64 QNX guest")
    parser.add_argument("--identity-file", type=Path, help="Optional external SSH identity")
    parser.add_argument("--known-hosts", type=Path, help="Optional verified OpenSSH known_hosts file")
    parser.add_argument("--vm-ssh-compat", action="store_true", help="Use AES128-CTR and HMAC-SHA2-256 for the reference image")
    args = parser.parse_args()
    if not re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9@_.-]*", args.target):
        parser.error("Use a hostname, IPv4 address, or SSH alias, optionally prefixed with user@")
    env_batch = args.qnx_env.resolve(strict=True)
    options = ["-o", "BatchMode=yes", "-o", "StrictHostKeyChecking=yes", "-o", "ConnectTimeout=10"]
    if args.vm_ssh_compat:
        options.extend(["-o", "Ciphers=aes128-ctr", "-o", "MACs=hmac-sha2-256"])
    if args.identity_file:
        options.extend(["-i", str(args.identity_file.resolve(strict=True)), "-o", "IdentitiesOnly=yes"])
    if args.known_hosts:
        known = args.known_hosts.resolve(strict=True).as_posix()
        options.extend(["-o", f'UserKnownHostsFile="{known}"'])

    run_id = uuid4().hex[:12]
    out = ROOT / "results" / run_id
    out.mkdir(parents=True)
    guest = "/tmp/pump-proof-" + run_id
    print("Local results:", out, flush=True)
    subprocess.run(["cmd.exe", "/d", "/c", "compile-qnx.cmd"], cwd=ROOT, check=True, timeout=180,
                   env=dict(os.environ, PUMP_QNX_ENV=str(env_batch), PUMP_QNX_OUT=str(out.relative_to(ROOT))))
    ssh = ["ssh", *options, args.target]
    scp = ["scp", "-O", *options]
    guest_os = subprocess.check_output(ssh + ["uname -s; uname -r; uname -m"], text=True, timeout=30)
    system, release, machine = guest_os.strip().splitlines()
    if system != "QNX" or not release.startswith("8.0.") or machine not in ("x86_64", "x86pc"):
        raise RuntimeError(f"Expected QNX 8.0 x86 target, received {system} {release} {machine}")
    subprocess.run(ssh + [f"mkdir -m 700 {guest}"], check=True, timeout=30)
    subprocess.run(scp + ["boundary", "history", f"{args.target}:{guest}/"], cwd=out, check=True, timeout=60)
    with (out / "qnx-log.txt").open("w", encoding="utf-8") as log:
        subprocess.run(ssh + [f"cd {guest} && chmod 700 boundary history && uname -a && ./boundary && ./history --pulse-pair"],
                       stdout=log, stderr=subprocess.STDOUT, check=True, timeout=240)
    print((out / "qnx-log.txt").read_text(encoding="utf-8"), end="", flush=True)
    for file in RESULT_FILES:
        subprocess.run(scp + [f"{args.target}:{guest}/{file}", "."], cwd=out, check=True, timeout=60)
    for script in ("verify-boundary.py", "reject-damaged-evidence.py", "render-pair.py"):
        subprocess.run([sys.executable, str(ROOT / "boundary-tests" / script), str(out)], check=True, timeout=120)
    files = sorted(f for f in out.iterdir() if f.is_file())
    (out / "result-sha256.txt").write_text("".join(
        f"{hashlib.sha256(f.read_bytes()).hexdigest()}  {f.name}\n" for f in files), encoding="utf-8")
    print("Verified replay:", out / "QNX-Pressure-Pulse-Replay.html")


if __name__ == "__main__":
    main()
