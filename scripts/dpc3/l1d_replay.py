"""Hardware-exact replay of an L1 D$ access log (Rocket 32 sets x 8 ways).

The per-way counters follow RegReplacement.scala's update rules exactly:
every touch (a hit, or the insertion after a miss) is one set access.
  recency       0-255  set accesses since the line was last touched   (idle)
  frequency     0-15   hits since the line was loaded
  age           0-255  set accesses since the line was loaded
  lru_rank      0..7   0 = most recently used
  last_reuse    0-255  set accesses between the line's last two touches; 255 on load
  set_pressure  0-15   per set: misses in the current 256-access tumbling window
Empty ways are filled first (lowest index); otherwise the policy picks a victim
(ties go to the lower way). A miss is inserted immediately (no MSHR timing).

Used two ways:
  load_trace() + simulate()  -> miss counts for LRU / Random / Belady / a model
  decisions()                -> training rows (8 per full-set miss) under a policy
Labels: future_reuse = set accesses until the candidate line is next accessed
(inf if never); target = log2(1 + min(future_reuse, cap)).
"""
import math

import numpy as np
import pandas as pd
from numba import njit

FEATURES = ["recency", "frequency", "age", "lru_rank", "last_reuse", "set_pressure"]
POLICIES = {"lru": 0, "random": 1, "belady": 2, "model": 3, "table": 4}
NEVER = np.iinfo(np.int64).max


def load_trace(csv_path, sets=32):
    """Read a cache_logger CSV; return (line, set, next_use, set_ord) arrays."""
    line = pd.read_csv(csv_path, usecols=["line_addr"], dtype={"line_addr": np.uint64})["line_addr"].to_numpy()
    return trace_from_lines(line, sets)


def trace_from_lines(line, sets=32):
    """(line, set, next_use, set_ord) from an array of cache line numbers."""
    line = np.asarray(line).astype(np.int64)
    s = (line % sets).astype(np.int64)
    return (line, s) + _prep(line, s, sets)


@njit(cache=True)
def _prep(line, s, sets):
    n = len(line)
    next_use = np.full(n, NEVER, np.int64)
    set_ord = np.empty(n, np.int64)
    count = np.zeros(sets, np.int64)
    for i in range(n):
        set_ord[i] = count[s[i]]
        count[s[i]] += 1
    last = dict()
    for i in range(n - 1, -1, -1):
        k = line[i]
        if k in last:
            next_use[i] = last[k]
        last[k] = i
    return next_use, set_ord


def model_arrays(terms, int8=False):
    """terms: [("frequency", w), ("frequency lru_rank", w), ("age^2", w), ...].
    Returns (f1, f2, w) arrays; f2 = -1 for single-feature terms. int8 weights are
    scaled so the largest |w| over victim-changing terms is 127, as in hardware."""
    f1, f2, ws = [], [], []
    for term, w in terms:
        parts = term.replace("^2", f" {term.split('^')[0]}").split() if "^2" in term else term.split()
        if all(p == "set_pressure" for p in parts) or w == 0:
            continue  # constant across ways: cannot change the victim
        f1.append(FEATURES.index(parts[0]))
        f2.append(FEATURES.index(parts[1]) if len(parts) > 1 else -1)
        ws.append(w)
    ws = np.array(ws, np.float64)
    if int8:
        ws = np.round(ws * 127 / np.abs(ws).max())
    return np.array(f1, np.int64), np.array(f2, np.int64), ws


@njit(cache=True)
def _run(line, s, next_use, set_ord, sets, ways, policy, f1, f2, w, seed,
         collect, cap, X, y, fut, dec, wayo, burst, table, count_from, collect_until, count_to,
         table_b, role, psel_max):
    tag = np.full((sets, ways), -1, np.int64)
    lastidx = np.zeros((sets, ways), np.int64)
    valid = np.zeros((sets, ways), np.bool_)
    rank = np.empty((sets, ways), np.int64)
    for j in range(ways):
        rank[:, j] = j               # reset state decodes to rank = way index
    freq = np.zeros((sets, ways), np.int64)
    age = np.zeros((sets, ways), np.int64)
    idle = np.zeros((sets, ways), np.int64)
    lastr = np.zeros((sets, ways), np.int64)
    press = np.zeros(sets, np.int64)
    acc = np.zeros(sets, np.int64)
    np.random.seed(seed)
    feat = np.zeros(6, np.float64)
    misses = 0
    r = 0
    d = 0
    # set dueling (policy 4 with psel_max > 0): role[set] 1 = leader for `table`,
    # 2 = leader for `table_b`, 0 = follower. A miss in an A leader raises PSEL, a miss
    # in a B leader lowers it; followers use table_b while PSEL is above the midpoint.
    psel = (psel_max + 1) // 2
    mid = psel
    for i in range(len(line)):
        st = s[i]
        me = -1
        for j in range(ways):
            if valid[st, j] and tag[st, j] == line[i]:
                me = j
                break
        insert = me < 0
        if insert:
            if count_from <= i < count_to:
                misses += 1
            if psel_max > 0:
                if role[st] == 1 and psel < psel_max:
                    psel += 1
                elif role[st] == 2 and psel > 0:
                    psel -= 1
            for j in range(ways):
                if not valid[st, j]:
                    me = j
                    break
            if me < 0:
                # full set: a replacement decision
                if collect and i < collect_until:
                    for j in range(ways):
                        X[r, 0] = idle[st, j]; X[r, 1] = freq[st, j]; X[r, 2] = age[st, j]
                        X[r, 3] = rank[st, j]; X[r, 4] = lastr[st, j]; X[r, 5] = press[st]
                        nu = next_use[lastidx[st, j]]
                        if nu == NEVER:
                            fut[r] = -1
                            y[r] = math.log2(1.0 + cap)
                        else:
                            dist = set_ord[nu] - set_ord[i]
                            fut[r] = dist
                            y[r] = math.log2(1.0 + min(dist, cap))
                        dec[r] = d
                        wayo[r] = j
                        r += 1
                if i < collect_until:
                    d += 1
                if policy == 0:
                    best = 0
                    for j in range(1, ways):
                        if rank[st, j] > rank[st, best]:
                            best = j
                    me = best
                elif policy == 1:
                    me = np.random.randint(0, ways)
                elif policy == 2:
                    best = 0
                    bnu = next_use[lastidx[st, 0]]
                    for j in range(1, ways):
                        nu = next_use[lastidx[st, j]]
                        if nu > bnu:
                            best = j
                            bnu = nu
                    me = best
                elif policy == 4:
                    # per-feature lookup tables: score = sum_f table[f, value_f]
                    tb = table
                    if psel_max > 0 and (role[st] == 2 or (role[st] == 0 and psel > mid)):
                        tb = table_b
                    best = 0
                    bscore = -1e300
                    for j in range(ways):
                        sc = (tb[0, idle[st, j]] + tb[1, freq[st, j]] + tb[2, age[st, j]]
                              + tb[3, rank[st, j]] + tb[4, lastr[st, j]])
                        if sc > bscore:
                            best = j
                            bscore = sc
                    me = best
                else:
                    best = 0
                    bscore = -1e300
                    for j in range(ways):
                        feat[0] = idle[st, j]; feat[1] = freq[st, j]; feat[2] = age[st, j]
                        feat[3] = rank[st, j]; feat[4] = lastr[st, j]; feat[5] = press[st]
                        sc = 0.0
                        for t in range(len(w)):
                            v = feat[f1[t]]
                            if f2[t] >= 0:
                                v *= feat[f2[t]]
                            sc += w[t] * v
                        if sc > bscore:     # strict: ties keep the lower way
                            best = j
                            bscore = sc
                    me = best
            tag[st, me] = line[i]
        lastidx[st, me] = i
        # ---- touch: RegReplacement.get_next_state_touch
        trank = rank[st, me]
        for j in range(ways):
            if j == me:
                rank[st, j] = 0
                if insert:
                    freq[st, j] = 0
                    age[st, j] = 0
                    lastr[st, j] = 255
                else:
                    # burst filter: a touch of the line that is already MRU is not a reuse
                    if not (burst and trank == 0):
                        freq[st, j] = min(freq[st, j] + 1, 15)
                        lastr[st, j] = idle[st, j]
                    age[st, j] = min(age[st, j] + 1, 255)
                idle[st, j] = 0
                valid[st, j] = True
            else:
                if rank[st, j] < trank:
                    rank[st, j] += 1
                age[st, j] = min(age[st, j] + 1, 255)
                idle[st, j] = min(idle[st, j] + 1, 255)
        if acc[st] == 255:
            press[st] = 1 if insert else 0
        elif insert:
            press[st] = min(press[st] + 1, 15)
        acc[st] = (acc[st] + 1) & 255
    return misses, r, d


_EMPTY_I = np.zeros(1, np.int64)
_EMPTY_F = np.zeros(1, np.float64)
_EMPTY_T = np.zeros((6, 256), np.float64)
BIG = np.iinfo(np.int64).max
_NO_ROLE = np.zeros(1, np.int64)


def linear_table(terms, int8=False):
    """(6, 256) score table for a linear model (single-feature terms only)."""
    f1, f2, w = model_arrays(terms, int8=int8)
    if (f2 >= 0).any():
        raise ValueError("linear_table: product terms are not supported")
    T = np.zeros((6, 256))
    for f, wt in zip(f1, w):
        T[f, :] += wt * np.arange(256)
    return T


LRU_TABLE = np.zeros((6, 256))
LRU_TABLE[3, :] = np.arange(256)        # evict the highest lru_rank


def duel(trace, table_a, table_b, leaders, psel_bits, sets=32, ways=8, burst=False, count_from=0, count_to=BIG):
    """Misses with set dueling between two score tables. leaders = (sets for A, sets for B)."""
    line, s, next_use, set_ord = trace
    role = np.zeros(sets, np.int64)
    role[list(leaders[0])] = 1
    role[list(leaders[1])] = 2
    m, _, _ = _run(line, s, next_use, set_ord, sets, ways, POLICIES["table"], _EMPTY_I, _EMPTY_I, _EMPTY_F, 1,
                   False, 0, np.zeros((1, 6)), _EMPTY_F, _EMPTY_I, _EMPTY_I, _EMPTY_I,
                   burst, np.ascontiguousarray(table_a), count_from, BIG, count_to,
                   np.ascontiguousarray(table_b), role, (1 << psel_bits) - 1)
    return m


def _policy_args(policy, model):
    """model: (f1, f2, w) for policy 'model', a (6, 256) table for policy 'table'."""
    if policy == "table":
        return _EMPTY_I, _EMPTY_I, _EMPTY_F, np.ascontiguousarray(model, np.float64)
    f1, f2, w = model if model is not None else (_EMPTY_I, _EMPTY_I, _EMPTY_F)
    return f1, f2, w, _EMPTY_T


def simulate(trace, policy, model=None, sets=32, ways=8, seed=1, burst=False, count_from=0, count_to=BIG):
    """Miss count for one policy, counting only accesses with count_from <= index < count_to.
    model = (f1, f2, w) from model_arrays(), or a (6, 256) table for policy 'table'."""
    line, s, next_use, set_ord = trace
    f1, f2, w, tab = _policy_args(policy, model)
    m, _, _ = _run(line, s, next_use, set_ord, sets, ways, POLICIES[policy], f1, f2, w, seed,
                   False, 0, np.zeros((1, 6)), _EMPTY_F, _EMPTY_I, _EMPTY_I, _EMPTY_I,
                   burst, tab, count_from, BIG, count_to, _EMPTY_T, _NO_ROLE, 0)
    return m


def decisions(trace, policy="lru", model=None, cap=1024, sets=32, ways=8, seed=1,
              burst=False, collect_until=BIG):
    """Training rows (one per candidate way of every full-set miss before
    access index collect_until) under `policy`."""
    line, s, next_use, set_ord = trace
    f1, f2, w, tab = _policy_args(policy, model)
    _, _, nd = _run(line, s, next_use, set_ord, sets, ways, POLICIES[policy], f1, f2, w, seed,
                    False, 0, np.zeros((1, 6)), _EMPTY_F, _EMPTY_I, _EMPTY_I, _EMPTY_I,
                    burst, tab, 0, collect_until, BIG, _EMPTY_T, _NO_ROLE, 0)
    n = nd * ways
    X = np.zeros((n, 6), np.float64); y = np.zeros(n); fut = np.zeros(n, np.int64)
    dec = np.zeros(n, np.int64); wayo = np.zeros(n, np.int64)
    m, r, _ = _run(line, s, next_use, set_ord, sets, ways, POLICIES[policy], f1, f2, w, seed,
                   True, cap, X, y, fut, dec, wayo, burst, tab, 0, collect_until, BIG,
                   _EMPTY_T, _NO_ROLE, 0)
    return dict(X=X[:r], y=y[:r], future_reuse=fut[:r], decision=dec[:r], way=wayo[:r], misses=m)


# --------------------------------------------------------------------------
# Sampler-based dueling: shadow tag copies of a few sets run each policy and
# vote; every real set follows the winner (no real set is a leader).

@njit(cache=True)
def _cache_access(tag, valid, rank, freq, age, idle, lastr, press, acc, st, ln, tb, ways):
    """One access to set `st` of a cache, hardware-exact counters; returns True on a miss."""
    me = -1
    for j in range(ways):
        if valid[st, j] and tag[st, j] == ln:
            me = j
            break
    insert = me < 0
    if insert:
        for j in range(ways):
            if not valid[st, j]:
                me = j
                break
        if me < 0:
            best = 0
            bscore = -1e300
            for j in range(ways):
                sc = (tb[0, idle[st, j]] + tb[1, freq[st, j]] + tb[2, age[st, j]]
                      + tb[3, rank[st, j]] + tb[4, lastr[st, j]])
                if sc > bscore:
                    best = j
                    bscore = sc
            me = best
        tag[st, me] = ln
    trank = rank[st, me]
    for j in range(ways):
        if j == me:
            rank[st, j] = 0
            if insert:
                freq[st, j] = 0
                age[st, j] = 0
                lastr[st, j] = 255
            else:
                freq[st, j] = min(freq[st, j] + 1, 15)
                age[st, j] = min(age[st, j] + 1, 255)
                lastr[st, j] = idle[st, j]
            idle[st, j] = 0
            valid[st, j] = True
        else:
            if rank[st, j] < trank:
                rank[st, j] += 1
            age[st, j] = min(age[st, j] + 1, 255)
            idle[st, j] = min(idle[st, j] + 1, 255)
    if acc[st] == 255:
        press[st] = 1 if insert else 0
    elif insert:
        press[st] = min(press[st] + 1, 15)
    acc[st] = (acc[st] + 1) & 255
    return insert


@njit(cache=True)
def _new_cache(n, ways):
    rank = np.empty((n, ways), np.int64)
    for j in range(ways):
        rank[:, j] = j
    return (np.full((n, ways), -1, np.int64), np.zeros((n, ways), np.bool_), rank,
            np.zeros((n, ways), np.int64), np.zeros((n, ways), np.int64), np.zeros((n, ways), np.int64),
            np.zeros((n, ways), np.int64), np.zeros(n, np.int64), np.zeros(n, np.int64))


@njit(cache=True)
def _sampled_duel(line, s, sets, ways, ta, tb, shadow_of, n_shadow, psel_max, phase, n_phase):
    tg, va, rk, fq, ag, idl, lr, pr, ac = _new_cache(sets, ways)
    atg, ava, ark, afq, aag, aidl, alr, apr, aac = _new_cache(n_shadow, ways)
    btg, bva, brk, bfq, bag, bidl, blr, bpr, bac = _new_cache(n_shadow, ways)
    psel = (psel_max + 1) // 2
    mid = psel
    misses = np.zeros(n_phase, np.int64)
    use_b = 0
    for i in range(len(line)):
        st = s[i]
        k = shadow_of[st]
        if k >= 0:
            ma = _cache_access(atg, ava, ark, afq, aag, aidl, alr, apr, aac, k, line[i], ta, ways)
            mb = _cache_access(btg, bva, brk, bfq, bag, bidl, blr, bpr, bac, k, line[i], tb, ways)
            if ma and not mb and psel < psel_max:
                psel += 1
            elif mb and not ma and psel > 0:
                psel -= 1
        t = tb if psel > mid else ta
        if psel > mid:
            use_b += 1
        if _cache_access(tg, va, rk, fq, ag, idl, lr, pr, ac, st, line[i], t, ways) and phase[i] >= 0:
            misses[phase[i]] += 1
    return misses, use_b


def sampled_duel(trace, table_a, table_b, shadow_sets, psel_bits, phase=None, n_phase=1, sets=32, ways=8):
    """Misses per phase (phase: int array, -1 = not counted) with sampler-based dueling.
    shadow_sets: the set indices that get shadow copies for both policies.
    Returns (misses array, fraction of accesses that ran policy B)."""
    line, s, _, _ = trace
    shadow_of = np.full(sets, -1, np.int64)
    for k, st in enumerate(shadow_sets):
        shadow_of[st] = k
    if phase is None:
        phase = np.zeros(len(line), np.int64)
    m, ub = _sampled_duel(line, s, sets, ways, np.ascontiguousarray(table_a), np.ascontiguousarray(table_b),
                          shadow_of, len(shadow_sets), (1 << psel_bits) - 1, phase, n_phase)
    return m, ub / max(len(line), 1)
