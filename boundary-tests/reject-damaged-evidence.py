"""Run negative controls on disposable copies of observations from two QNX trials."""
import csv
import json
import runpy
import sys
import tempfile
from pathlib import Path

AUDIT = runpy.run_path(str(Path(__file__).with_name("verify-boundary.py")))["audit_pair"]
FILES = ("controller.csv", "reader.csv", "runs.csv", "confirmation.csv")


def load_rows(path):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        return list(csv.DictReader(stream))


def change(name, data):
    if name == "shared_duplicate_event":
        for row in data["reader.csv"]:
            if row["first"] == "5":
                row["first"] = row["last"] = "4"
    elif name == "shared_wrong_event_value":
        for row in data["reader.csv"]:
            if row["first"] == "3":
                row["sample"] = str(int(row["sample"]) ^ 2)
    elif name == "wrong_trial_number":
        data["confirmation.csv"][1]["repeat"] = "2"
    elif name == "missing_pressure_window":
        data["confirmation.csv"].pop()
    elif name == "flipped_pressure_reading":
        data["confirmation.csv"][1]["pressure"] = "0000"
    elif name == "explicit_reader_gap":
        data["reader.csv"][1]["kind"] = "gap"
    elif name == "invalid_restart_pid":
        data["runs.csv"][0]["first_pid"] = "-1"
    else:
        raise ValueError(name)


def main(root):
    AUDIT(root)
    cases = ("shared_duplicate_event", "shared_wrong_event_value", "wrong_trial_number",
             "missing_pressure_window", "flipped_pressure_reading", "explicit_reader_gap",
             "invalid_restart_pid")
    outcomes = {}
    for name in cases:
        with tempfile.TemporaryDirectory(prefix="qnx-evidence-") as tmp:
            copy = Path(tmp)
            data = {file: load_rows(root / file) for file in FILES}
            change(name, data)
            for file, rows in data.items():
                with (copy / file).open("w", newline="", encoding="utf-8") as stream:
                    writer = csv.DictWriter(stream, fieldnames=rows[0].keys())
                    writer.writeheader()
                    writer.writerows(rows)
            try:
                AUDIT(copy)
            except ValueError as exc:
                outcomes[name] = {"rejected": True, "check": str(exc)}
            else:
                outcomes[name] = {"rejected": False}
    print(json.dumps(outcomes))
    if not all(case["rejected"] for case in outcomes.values()):
        raise SystemExit(1)
    (root / "negative-controls.json").write_text(json.dumps(outcomes, indent=2), encoding="utf-8")


if __name__ == "__main__":
    main(Path(sys.argv[1]))
