#!/usr/bin/env python3
"""Turns a Thirzy debug log (./build.sh debug, saved with tio -L) into a table
per key and a list of events, for each start-up in the log.

  thirzy/tools/hall_log.py left.log
  thirzy/tools/hall_log.py --compare before.log after.log
"""

import argparse
import re
import statistics

ZERO_FIELD = 2048  # kscan binding defaults
TRAVEL_MM = 3.5

# MAIN layer of config/thirzy.keymap by key number, K1-K18
NAMES = {
    "left": "Q A Z W R X F S C P T D B G V Ent Sym Spc".split(),
    "right": "; O / Y I . U E , L N H J M K ' Fn Bsp".split(),
}

# Flagged when this far from the half's median (sigma: this many times it)
REST_OFF, RANGE_OFF, SIGMA_TIMES = 0.20, 0.12, 1.5
# A sensor's own zero field flagged when this far from ZERO_FIELD (~0.1 mm of actuation)
ZERO_OFF = 20

LINE = re.compile(r"\[(\d+):(\d+):(\d+)\.(\d+),\d+\] <(\w+)> (\w+): (.*)")
ANSI = re.compile(r"\x1b\[[0-9;]*m")
TABLE = ("rest", "bott", "range", "sigma", "zero")
READINGS = ("raw", "p-p", "depth", "um", "avg10", "dep10", "act", "rapid")


def new_session(t):
    return {"start": t, "end": t, "tables": [], "pp": [], "events": [], "scan": [], "usb": False}


def parse(path):
    """One dict per start-up: its calibration tables, noise lines and events."""
    sessions, session, last_t = [], None, None

    for line in open(path, errors="replace"):
        text = ANSI.sub("", line).rstrip()
        if "Booting Zephyr" in text:
            session = None
        # A cut-off message can run into the next one on the same line
        for m in LINE.finditer(text):
            h, mi, s, ms, level, module, msg = m.groups()
            msg = LINE.split(msg)[0] if LINE.search(msg) else msg
            t = int(h) * 3600 + int(mi) * 60 + int(s) + int(ms) / 1000
            if session is None or t < last_t - 1:  # no boot banner when the log caught it late
                session = new_session(t)
                sessions.append(session)
            session["end"] = last_t = t
            session["usb"] |= module == "usb_hid"
            add_message(session, t, level, module, msg)

    return sessions


def add_message(session, t, level, module, msg):
    word, _, values = msg.partition(" ")
    numbers = values.replace("|", " ").split()

    if module == "kscan_hall_matrix" and word in TABLE + READINGS:
        if len(numbers) != 18 or not all(v.lstrip("-").isdigit() for v in numbers):
            return  # cut off
        numbers = [int(v) for v in numbers]
        if word == "p-p":
            session["pp"].append(numbers)
        elif word == "rest":
            session["tables"].append({"rest": numbers})
        elif word in TABLE and session["tables"]:
            session["tables"][-1][word] = numbers
    elif module == "kscan_hall_matrix" and word == "scan":
        session["scan"].append(values.strip())
    elif module == "kscan_hall_matrix" and word in ("down", "stroke"):
        pass  # depth or readings of pressed keys: read the log itself
    elif module in ("kscan_hall_matrix", "thirzy_hall_cal") or level in ("wrn", "err"):
        session["events"].append((t, module, msg))


def last_table(session):
    """The last table that came out whole"""
    whole = [t for t in session["tables"] if "range" in t and "bott" in t]
    return whole[-1] if whole else None


def scan_summary(lines):
    """Worst figures over all the scan lines of a start-up"""
    def numbers(pattern):
        return [int(m[1]) for line in lines for m in [re.search(pattern, line)] if m]

    average, longest = numbers(r"average (\d+) us"), numbers(r"longest (\d+) us")
    woke, late = numbers(r"woke up to (\d+) us late"), numbers(r"(\d+) late$")
    after, missed = numbers(r"processed up to (\d+) us after"), numbers(r"(\d+) missed$")
    parts = []
    if average:
        parts.append(f"average {min(average)}-{max(average)} us")
    if longest:
        parts.append(f"longest up to {max(longest)} us")
    if woke:
        parts.append(f"woke up to {max(woke)} us late")
    if late:
        parts.append(f"{sum(late)} late in {len(late)} reports (up to {max(late)} in one)")
    if after:
        parts.append(f"processed up to {max(after)} us after")
    if missed:
        parts.append(f"{sum(missed)} missed in {len(missed)} reports (up to {max(missed)} in one)")
    return ", ".join(parts)


def keys_of(table, pp):
    """Per key: None (no switch or sensor), else its numbers from one table."""
    keys = []
    for k in range(18):
        rest, bott = table["rest"][k], table.get("bott", [0] * 18)[k]
        if rest == -1 or bott == -1:
            keys.append(None)
            continue
        zero = table.get("zero", [0] * 18)[k] or ZERO_FIELD  # the sensor's own, once measured
        key = {"rest": rest - zero, "bott": None, "range": None, "r": None, "d0": None,
               "zero": zero - ZERO_FIELD if table.get("zero", [0] * 18)[k] else None}
        if bott > 0:
            key["bott"] = bott - zero
            key["range"] = abs(table["range"][k])
            ratio = key["bott"] / key["rest"] if key["rest"] else 0
            if ratio > 1:
                key["r"] = ratio ** (1 / 3)
                key["d0"] = TRAVEL_MM * key["r"] / (key["r"] - 1)
        sigma = table.get("sigma", [0] * 18)[k]
        key["sigma"] = sigma / 10 if sigma > 0 else None
        key["pp"] = statistics.median(p[k] for p in pp) if pp else None
        keys.append(key)
    return keys


def outliers(keys):
    """Key number -> what's off, against the half's medians."""
    def median(name):
        values = [abs(k[name]) for k in keys if k and k[name]]
        return statistics.median(values) if values else None

    found = {}
    med = {name: median(name) for name in ("rest", "range", "sigma")}
    for n, key in enumerate(keys):
        if not key:
            continue
        notes = []
        for name, off in (("rest", REST_OFF), ("range", RANGE_OFF)):
            if key[name] and med[name] and abs(abs(key[name]) / med[name] - 1) > off:
                notes.append(f"{name} {abs(key[name]) / med[name] - 1:+.0%}")
        if key["sigma"] and med["sigma"] and key["sigma"] > SIGMA_TIMES * med["sigma"]:
            notes.append(f"sigma x{key['sigma'] / med['sigma']:.1f}")
        if key["zero"] is not None and abs(key["zero"]) > ZERO_OFF:
            notes.append(f"zero field {key['zero']:+d}")
        if notes:
            found[n] = ", ".join(notes)
    return found, med


def fmt(value, spec):
    return format(value, spec) if value is not None else "-".rjust(len(format(0, spec)))


def print_session(path, number, session, names):
    print(f"== {path}, start-up {number}: {session['start']:.1f}-{session['end']:.1f} s ==")
    table = last_table(session)
    if not table:
        print("no calibration table\n")
        return

    keys = keys_of(table, session["pp"])
    flagged, med = outliers(keys)
    zeros = table.get("zero", [0] * 18)
    print("key       rest  bott range     r    d0 sigma  p-p  zero    "
          f"(rest and bott above zero field; zero: own one, from {ZERO_FIELD})")
    for n, key in enumerate(keys):
        label = f"K{n + 1:<3}{names[n]:<4}"
        if not key:
            own = f", zero field {zeros[n] - ZERO_FIELD:+d}" if zeros[n] > 0 else ""
            print(f"{label}   no switch or no sensor{own}")
            continue
        print(f"{label}{fmt(key['rest'], '5d')} {fmt(key['bott'], '5d')} {fmt(key['range'], '5d')} "
              f"{fmt(key['r'], '5.2f')} {fmt(key['d0'], '5.1f')} {fmt(key['sigma'], '5.1f')} "
              f"{fmt(key['pp'], '4.0f')} {fmt(key['zero'], '+5d')}{'  !' if n in flagged else ''}")
    print("median     " + "  ".join(f"{name} {value:.1f}" for name, value in med.items() if value))
    for n, note in flagged.items():
        print(f"  ! K{n + 1} {names[n]}: {note}")
    if session["scan"]:
        print(f"scan: {scan_summary(session['scan'])}")

    print("events:")
    for t, module, msg in session["events"]:
        msg = re.sub(r"^K(\d+):", lambda m: f"K{m[1]} {names[int(m[1]) - 1]}:", msg)
        m = re.search(r"reads (\d+), zero field", msg)
        if m:
            msg += f" ({int(m[1]) - ZERO_FIELD:+d})"
        print(f"  {t:7.1f} s  {msg if module == 'kscan_hall_matrix' else module + ': ' + msg}")
    print()


def last_keys(path):
    sessions = [s for s in parse(path) if last_table(s)]
    return keys_of(last_table(sessions[-1]), sessions[-1]["pp"]) if sessions else None


def compare(a, b, names):
    ka, kb = last_keys(a), last_keys(b)
    if not ka or not kb:
        print("no calibration table in one of the logs")
        return
    print(f"last table of {a} -> {b}")
    print("key        rest field    range          r          sigma")
    for n in range(18):
        x, y = ka[n], kb[n]
        if not x or not y:
            print(f"K{n + 1:<3}{names[n]:<4}  no switch in one of them")
            continue
        print(f"K{n + 1:<3}{names[n]:<4}  {x['rest']:4d} -> {y['rest']:4d}  "
              f"{fmt(x['range'], '4d')} -> {fmt(y['range'], '4d')}  "
              f"{fmt(x['r'], '4.2f')} -> {fmt(y['r'], '4.2f')}  "
              f"{fmt(x['sigma'], '4.1f')} -> {fmt(y['sigma'], '4.1f')}")


def main():
    global ZERO_FIELD
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("logs", nargs="+")
    parser.add_argument("--compare", action="store_true", help="compare the last tables of two logs")
    parser.add_argument("--half", choices=NAMES, help="default: right if the log has USB HID lines")
    parser.add_argument("--zero", type=int, default=ZERO_FIELD,
                        help="the board's zero-field (2517 on the nRF54, default %(default)s)")
    args = parser.parse_args()
    ZERO_FIELD = args.zero

    if args.compare:
        if len(args.logs) != 2:
            parser.error("--compare takes two logs")
        sessions = parse(args.logs[0])
        half = args.half or ("right" if any(s["usb"] for s in sessions) else "left")
        compare(*args.logs, NAMES[half])
        return

    for path in args.logs:
        sessions = parse(path)
        half = args.half or ("right" if any(s["usb"] for s in sessions) else "left")
        for number, session in enumerate(sessions, 1):
            print_session(path, number, session, NAMES[half])


if __name__ == "__main__":
    main()
