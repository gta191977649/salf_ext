"""Inspect SA physics for the moving convoy in the latest -Probe session."""
import argparse
import json
import math
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def inspect(log):
    session = log.rsplit("HOST attaching pid=", 1)[-1]
    if "FAULT ip=" in session or "HOST FAIL" in session:
        raise ValueError("Engine fault")
    rows = []
    for line in session.splitlines():
        if not line.startswith("WHEELS "):
            continue
        row = tuple(map(float, line.split()[1:]))
        if len(row) != 17 or not all(map(math.isfinite, row)):
            raise ValueError("Incomplete wheel observation")
        if row[8] > 1.0:
            rows.append(row)
    if not rows or rows[-1][0] - rows[0][0] < 25000:
        raise ValueError("Wait for the complete drive before checking wheel physics")
    if len({r[1] for r in rows}) != 1:
        raise ValueError("Multiple vehicles in convoy trace")
    rotation = [max(r[k] for r in rows) - min(r[k] for r in rows) for k in range(13, 17)]
    locked = sum(3 in r[9:13] for r in rows)
    sliding = sum(2 in r[9:13] for r in rows)
    spinning = sum(1 in r[9:13] for r in rows)
    consecutive = worst = 0
    for r in rows:
        consecutive = consecutive + 1 if any(r[9:13]) else 0
        worst = max(worst, consecutive)
    if locked or min(rotation) < 2 * math.pi:
        raise ValueError(f"Locked on {locked}/{len(rows)} samples, rotation spans {rotation}")
    if worst >= 3:
        raise ValueError(f"Slip persists for {worst} consecutive updates")
    return dict(samples=len(rows), locked=locked, sliding=sliding, spinning=spinning,
                consecutiveSlip=worst, rotationSpanRadians=[round(v, 2) for v in rotation])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", type=Path, default=ROOT / "build/sandbox/host.log")
    args = parser.parse_args()
    try:
        print(json.dumps(inspect(args.host.read_text(errors="replace")), indent=2))
    except (ValueError, OSError) as exc:
        parser.error(str(exc))
