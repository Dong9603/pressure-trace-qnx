# Reproduce the oil-pressure incident on QNX

**What to look for.** The simulated pump reports that its motor is running in both incidents. Does that tell you whether the oil reached the required pressure? Open the final HTML replay. Compare incident A and B in the four samples before the drive is switched off. Switch between the events-only view and the captured sensor window. English and Traditional Chinese are available offline.

## What you need

- Windows with a licensed QNX SDP 8.0 installation and the x86_64 compiler target `gcc_ntox86_64`.
- An x86_64 QNX 8.0 guest with SSH and legacy SCP enabled. The guest account needs to create and execute files under `/tmp` and signal its own child processes. The reference environment is VirtualBox.
- Python 3.8 or later, Windows OpenSSH `ssh` and `scp` (with `-O`) on PATH. The Python scripts use the standard library.
- A verified SSH host key registered with OpenSSH and a working non-interactive login. Keep your SSH identity outside this source directory.

## Run on Windows

Unzip the source kit to a writable directory. From PowerShell in that directory, use your own paths and guest SSH address:

```powershell
python .\run-demo.py --qnx-env "C:\path to SDP\qnxsdp-env.bat" --target "user@guest"
```

If your guest uses separate credentials, append `--identity-file "C:\your folder\qnx_key" --known-hosts "C:\your folder\known_hosts"`. For the reference VM use `--vm-ssh-compat`, which selects its verified AES128-CTR / HMAC-SHA2-256 combination. The runner creates a new `results/<run-id>/` locally and `/tmp/pump-proof-<run-id>/` on the guest. Every run rebuilds both programs with warnings as errors and checks the guest OS before the experiment. Compiling takes place on Windows and the two compiled programs execute in the QNX guest. SSH, compiler, and verifier failures return a non-zero exit status.

## Read the results

1. Open `QNX-Pressure-Pulse-Replay.html` in the results directory. At sample 4, pressure briefly reaches the threshold in B. In A it stays low. Motor feedback stays on throughout both four-sample windows. The rule requires two consecutive samples with both conditions true. At sample 6, the simulation cuts drive power and keeps auxiliary lubrication on in both incidents.
2. Open `qnx-log.txt` for the guest identification and trial totals. `sweep.csv` contains 4,096 six-sample patterns for each of two phases. An independent Python reference checks all 49,152 resulting sample steps and records the counts in `verified.json`.
3. Compare `reader.csv` with `controller.csv`. In both incident trials the event-reader process is terminated after the first event and a replacement reads the stored history. `runs.csv` tracks the two process IDs, and `confirmation.csv` records what the reader recovered about the pressure window.
4. Open `negative-controls.json` for the evidence checks. Seven temporary, deliberately altered copies cover a repeated event, a changed drive bit, a mislabeled trial, a missing time window, a flipped reading, an explicit gap, and an invalid process identifier. The original QNX output files are preserved. Each alteration must be rejected before the runner renders a replay.

The ZIP includes `source-sha256.txt`. The run writes `result-sha256.txt` for its binary, data, and replay files. Process IDs and elapsed times can vary between fresh runs.

## Scope

All plant inputs and outputs are simulated. These tests cover the stated finite patterns and two incident replays. They do not measure real oil pressure, establish machine safety, diagnose a failed component, or certify a real-time deadline. The first paired trial and the second use the same protection function. The demo runs without AI. An operator could use the recovered window to decide what to inspect after an incident.
