#!/usr/bin/env python3
"""Settle sweep: how much signal each row loses when the settle after EN is shorter.

  python3 thirzy/tools/settle_sweep.py build left|right    firmware/settle_sweep_<half>.uf2
  python3 thirzy/tools/settle_sweep.py read LOG [CAL_LOG]  per-row table and a start-up fit

The build patches a copy of the module, so the working tree stays as it is. Every
other scan settles for REF_US; the scans between step through SETTLES_US, and each
is compared with the mean of the reference scans around it while the key sits
still. Only reference scans reach the keys, so they work at half rate.

On the keyboard, logging with tio: hands off for a minute, then hold about ten keys
fully down for ~3 s each, one at a time. `read` takes each key's rest from the
same log; CAL_LOG is for an older sweep log without calibration lines.

The patch is written against kscan_hall_matrix.c on the nRF52 (TIMER2 times the
settle). If the driver has changed, the build stops at the text it couldn't find.
"""

import math
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

REF_US = 100  # a scan of 6 columns at this settle still fits in the 1 ms period
SETTLES_US = [50, 40, 30, 25, 20, 15, 10, 5]
ZERO_FIELD = 2048
REPO = Path(__file__).resolve().parents[2]


def patch(src):
    def sub(old, new):
        nonlocal src
        if src.count(old) != 1:
            sys.exit(f"kscan_hall_matrix.c changed, update the patch: can't find\n{old}")
        src = src.replace(old, new)

    sub("""    uint32_t scan_start;
""", """    uint32_t scan_start;
    uint32_t scan_seq, ready_seq, raw_seq;
    uint16_t scan_settle, ready_settle, raw_settle;
""")

    sub("""/* Hands a finished scan to the thread. In interrupt context */""", f"""#define SWEEP_REF_US {REF_US}
static const uint16_t sweep_us[] = {{{", ".join(map(str, SETTLES_US))}}};
#define SWEEP_N ARRAY_SIZE(sweep_us)

/* Hands a finished scan to the thread. In interrupt context */""")

    sub("""        hall.fresh = true;
""", """        hall.fresh = true;
        hall.ready_seq = hall.scan_seq;
        hall.ready_settle = hall.scan_settle;
""")

    # Odd scans are tests, even ones references
    sub("""    hall.scan_start = k_cycle_get_32();
""", """    hall.scan_seq++;
    hall.scan_settle =
        (hall.scan_seq & 1) ? sweep_us[(hall.scan_seq >> 1) % SWEEP_N] : SWEEP_REF_US;
    nrf_timer_cc_set(SCAN_TIMER, NRF_TIMER_CC_CHANNEL0, hall.scan_settle);
    hall.scan_start = k_cycle_get_32();
""")

    sub("""                hall.fresh = false;
                scan_us = hall.scan_us;""", """                hall.fresh = false;
                hall.raw_seq = hall.ready_seq;
                hall.raw_settle = hall.ready_settle;
                scan_us = hall.scan_us;""")

    # Rest from reference scans only
    sub("""        int err = next_scan();
        k_mutex_unlock(&hall.lock);

        if (err) {
            return err;
        }
""", """        int err = next_scan();
        k_mutex_unlock(&hall.lock);

        if (err) {
            return err;
        }
        if (hall.raw_settle != SWEEP_REF_US) {
            i--;
            continue;
        }
""")

    sub("""static void scan_thread(void *p1, void *p2, void *p3) {""", """static uint16_t sweep_test[KEYS], sweep_ref[KEYS];
static uint32_t sweep_test_seq, sweep_ref_seq;
static uint16_t sweep_test_settle;
static int64_t sweep_next_log;
/* Differences in half counts: test minus the mean of the references around it */
static struct {
    uint32_t n;
    int64_t sum, sq;
} sweep_lo[SWEEP_N][KEYS];
static struct {
    uint32_t n;
    int64_t sum, sq;
    int32_t min, max;
} sweep_hi[SWEEP_N];
static int32_t sweep_lo_min[SWEEP_N], sweep_lo_max[SWEEP_N];

static int64_t isqrt64(int64_t v) {
    int64_t lo = 0, hi = 3037000499;
    while (lo < hi) {
        int64_t mid = (lo + hi + 1) / 2;
        if (mid * mid <= v) {
            lo = mid;
        } else {
            hi = mid - 1;
        }
    }
    return lo;
}

static void sweep_reset(void) {
    memset(sweep_lo, 0, sizeof(sweep_lo));
    memset(sweep_hi, 0, sizeof(sweep_hi));
    for (int s = 0; s < SWEEP_N; s++) {
        sweep_lo_min[s] = sweep_hi[s].min = INT32_MAX;
        sweep_lo_max[s] = sweep_hi[s].max = INT32_MIN;
    }
}

/* Per settle: keys at rest (offset and spread per row), and keys held down */
static void sweep_log(void) {
    for (int s = 0; s < SWEEP_N; s++) {
        int32_t off10[ROWS], sd10[ROWS];
        uint32_t n = 0;

        for (int r = 0; r < ROWS; r++) {
            int64_t mean10 = 0, within = 0, within_n = 0;
            int keys = 0;
            for (int k = 0; k < KEYS; k++) {
                if (KEY_ROW(k) != r || sweep_lo[s][k].n == 0) {
                    continue;
                }
                int64_t kn = sweep_lo[s][k].n, ks = sweep_lo[s][k].sum;
                mean10 += ks * 5 / kn;
                within += sweep_lo[s][k].sq - ks * ks / kn;
                within_n += kn;
                keys++;
            }
            off10[r] = keys ? mean10 / keys : 0;
            sd10[r] = within_n ? isqrt64(within * 25 / within_n) : 0;
            n += within_n;
        }

        char line[160];
        int len = snprintk(line, sizeof(line), "sweep %2u us low  n %u offset10", sweep_us[s], n);
        for (int r = 0; r < ROWS && len < (int)sizeof(line); r++) {
            len += snprintk(line + len, sizeof(line) - len, " %d", off10[r]);
        }
        len += snprintk(line + len, sizeof(line) - len, " sd10");
        for (int r = 0; r < ROWS && len < (int)sizeof(line); r++) {
            len += snprintk(line + len, sizeof(line) - len, " %d", sd10[r]);
        }
        LOG_INF("%s d %d..%d", line, n ? sweep_lo_min[s] / 2 : 0, n ? sweep_lo_max[s] / 2 : 0);

        int64_t hn = sweep_hi[s].n, hs = sweep_hi[s].sum;
        LOG_INF("sweep %2u us high n %u offset10 %d sd10 %d d %d..%d", sweep_us[s], (uint32_t)hn,
                hn ? (int32_t)(hs * 5 / hn) : 0,
                hn ? (int32_t)isqrt64((sweep_hi[s].sq - hs * hs / hn) * 25 / hn) : 0,
                hn ? sweep_hi[s].min / 2 : 0, hn ? sweep_hi[s].max / 2 : 0);
    }
    sweep_reset();
}

/* Keeps a test scan for comparison and returns true; a reference scan goes on to the keys */
static bool sweep_scan(int64_t now) {
    if (hall.raw_settle != SWEEP_REF_US) {
        memcpy(sweep_test, hall.raw, sizeof(sweep_test));
        sweep_test_seq = hall.raw_seq;
        sweep_test_settle = hall.raw_settle;
        return true;
    }

    int s = -1;
    for (int i = 0; i < SWEEP_N; i++) {
        if (sweep_us[i] == sweep_test_settle) {
            s = i;
        }
    }

    if (s >= 0 && sweep_test_seq == hall.raw_seq - 1 && sweep_ref_seq == hall.raw_seq - 2) {
        for (int k = 0; k < KEYS; k++) {
            int32_t a = sweep_ref[k], b = hall.raw[k];
            int32_t moved = b - a;
            if (moved >= 10 || moved <= -10 || key_state[k].dead || key_state[k].no_switch) {
                continue;
            }
            int32_t d2 = 2 * sweep_test[k] - (a + b);
            int32_t from_rest = (a + b) / 2 - key_state[k].rest;

            if (from_rest > 200 || from_rest < -200) {
                sweep_hi[s].n++;
                sweep_hi[s].sum += d2;
                sweep_hi[s].sq += (int64_t)d2 * d2;
                sweep_hi[s].min = MIN(sweep_hi[s].min, d2);
                sweep_hi[s].max = MAX(sweep_hi[s].max, d2);
            } else {
                sweep_lo[s][k].n++;
                sweep_lo[s][k].sum += d2;
                sweep_lo[s][k].sq += (int64_t)d2 * d2;
                sweep_lo_min[s] = MIN(sweep_lo_min[s], d2);
                sweep_lo_max[s] = MAX(sweep_lo_max[s], d2);
            }
        }
    }

    memcpy(sweep_ref, hall.raw, sizeof(sweep_ref));
    sweep_ref_seq = hall.raw_seq;

    if (now >= sweep_next_log) {
        if (sweep_next_log) {
            sweep_log();
        } else {
            sweep_reset();
        }
        sweep_next_log = now + 20000;
    }
    return false;
}

static void scan_thread(void *p1, void *p2, void *p3) {""")

    sub("""        if (!err) {
            update_depths();""", """        if (!err && sweep_scan(now)) {
            k_mutex_unlock(&hall.lock);
            continue;
        }

        if (!err) {
            update_depths();""")
    return src


def build(half):
    out = REPO / "build" / f"settle_sweep_{half}"
    with tempfile.TemporaryDirectory() as tmp:
        module = Path(tmp) / "thirzy"
        shutil.copytree(REPO / "thirzy", module, ignore=shutil.ignore_patterns("tests", "tools"))
        driver = module / "drivers" / "kscan_hall_matrix.c"
        driver.write_text(patch(driver.read_text()))
        subprocess.run(
            ["west", "build", "-p", "-s", "zmk/app", "-d", str(out), "-b", "xiao_ble//zmk",
             "-S", "zmk-usb-logging", "--", f"-DSHIELD=thirzy_{half}",
             f"-DZMK_CONFIG={REPO / 'config'}", f"-DZMK_EXTRA_MODULES={module}",
             "-DZEPHYR_TOOLCHAIN_VARIANT=zephyr", "-DCONFIG_ZMK_LOGGING_MINIMAL=y",
             "-DCONFIG_KSCAN_HALL_MATRIX_RAW_DUMP_MS=10000"],
            cwd=REPO, check=True)
    uf2 = REPO / "firmware" / f"settle_sweep_{half}.uf2"
    shutil.copy(out / "zephyr" / "zmk.uf2", uf2)
    print(f"Flash with: ./flash.sh {uf2.relative_to(REPO)}")


ANSI = re.compile(r"\x1b\[[0-9;]*m")
LOW = re.compile(r"sweep +(\d+) us low +n (\d+) offset10 ([-\d ]+) sd10 ([\d ]+) d ")
KEYS_LINE = re.compile(r"kscan_hall_matrix: (rest|zero) +(.*)")


def lines(path):
    for line in open(path, errors="replace"):
        yield ANSI.sub("", line)


def fields(path):
    """Each row's mean field at rest, from the last calibration lines of a log"""
    last = {}
    for line in lines(path):
        m = KEYS_LINE.search(line)
        if m:
            last[m[1]] = [int(v) for v in m[2].replace("|", " ").split()]
    if "rest" not in last:
        return None
    zero = last.get("zero", [0] * len(last["rest"]))
    return [r - (z or ZERO_FIELD) for r, z in zip(last["rest"], zero)]


def read(path, cal_path):
    sums = {}  # settle -> [n, n * offset per row, n * sd^2 per row]
    for line in lines(path):
        m = LOW.search(line)
        if not m or int(m[2]) == 0:
            continue
        us, n = int(m[1]), int(m[2])
        off = [int(v) / 10 for v in m[3].split()]
        sd = [int(v) / 10 for v in m[4].split()]
        s = sums.setdefault(us, [0, [0.0] * len(off), [0.0] * len(off)])
        s[0] += n
        for r in range(len(off)):
            s[1][r] += n * off[r]
            s[2][r] += n * sd[r] ** 2
    if not sums:
        sys.exit("No sweep lines in the log")

    keys = fields(cal_path or path)
    if keys is None:
        sys.exit("No calibration lines in the log: pass a log of the same half as CAL_LOG")
    rows = len(next(iter(sums.values()))[1])
    field = [sum(f for k, f in enumerate(keys) if k % rows == r and f > 0) /
             max(1, sum(1 for k, f in enumerate(keys) if k % rows == r and f > 0))
             for r in range(rows)]

    settles = sorted(sums, reverse=True)
    short = {us: [-sums[us][1][r] / sums[us][0] for r in range(rows)] for us in settles}
    sd = {us: [math.sqrt(sums[us][2][r] / sums[us][0]) for r in range(rows)] for us in settles}
    # The longest test settle stands in for the reference's own noise
    ref_noise = [sd[settles[0]][r] / math.sqrt(1.5) for r in range(rows)]

    print("Rest field per row (counts above zero field): "
          + ", ".join(f"row {r + 1} {field[r]:.0f}" for r in range(rows)))
    print("Per row: shortfall at rest (counts), share of the signal kept, and noise at full")
    print("signal (counts; the reading's own noise divided by the share kept)")
    print("settle " + "".join(f"  | row {r + 1}: short  kept  noise" for r in range(rows)))
    for us in settles:
        cells = []
        for r in range(rows):
            kept = 1 - short[us][r] / field[r]
            own = math.sqrt(max(sd[us][r] ** 2 - ref_noise[r] ** 2 / 2, 0))
            share = f"{kept:4.0%}" if kept > 0 else "   -"
            noise = f"{own / kept:5.1f}" if kept > 0.05 else "    -"
            cells.append(f"  |   {short[us][r]:7.1f}  {share}  {noise}")
        print(f"{us:3d} us" + "".join(cells))
    print("-: still below zero field, the output hasn't finished powering up")

    # Shortfall ~ exp(-(t - start) / tau); fitted where it's between 1% and 50% of the field
    starts = []
    for r in range(rows):
        pts = [(us, math.log(short[us][r] / field[r])) for us in settles
               if 0.01 < short[us][r] / field[r] < 0.5]
        if len(pts) < 2:
            print(f"row {r + 1}: too few points for a fit")
            starts.append(None)
            continue
        mx = sum(x for x, _ in pts) / len(pts)
        my = sum(y for _, y in pts) / len(pts)
        slope = sum((x - mx) * (y - my) for x, y in pts) / sum((x - mx) ** 2 for x, _ in pts)
        tau = -1 / slope
        starts.append(sum(x + tau * y for x, y in pts) / len(pts))
        if r == 0:
            print(f"row 1: output starts moving ~{starts[0]:.0f} us after EN, then settles with a "
                  f"~{tau:.1f} us time constant (with averaging, the start comes out a little early)")
        elif starts[0] is not None:
            print(f"row {r + 1}: ~{tau:.1f} us time constant, like row 1 read "
                  f"{starts[0] - starts[r]:.1f} us later (rows are read in turn)")


def main():
    if len(sys.argv) == 3 and sys.argv[1] == "build" and sys.argv[2] in ("left", "right"):
        build(sys.argv[2])
    elif len(sys.argv) in (3, 4) and sys.argv[1] == "read":
        read(sys.argv[2], sys.argv[3] if len(sys.argv) == 4 else None)
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
