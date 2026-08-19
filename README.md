# usimm-dram-scheduling

A DRAM memory scheduler for [USIMM](http://www.cs.utah.edu/~rajeev/jwac12/)
that cuts mean energy-delay product by **0.686%** against a measured baseline,
by declining to close a row that still has customers.

Along the way it establishes that the 2025 course submission it replaces —
which reported a **6.1%** improvement — actually achieved **0.012%**, because
the baseline column in its report was the submission's own output.

Everything below is produced by a committed file. `results/edp.csv` holds every
number, each row stamped with the commit, the tree state, the scheduler source
sha256 and the binary sha256.

---

## Results

Three policies, two workloads, `1channel.cfg`, dual-core — the exact
configuration the ECE 209AS CA4 assignment specifies.

| scheduler | black+freq | comm1+comm2 | mean EDP (J·s) | vs baseline |
|---|---|---|---|---|
| **stock FCFS** (unmodified skeleton) | 0.249220297 | 0.559652746 | 0.404436522 | — |
| page-hit priority | 0.249485716 | 0.559293687 | 0.404389702 | −0.0116% |
| **deferred precharge** | **0.248632967** | **0.554691851** | **0.401662409** | **−0.6859%** |

```sh
awk -F, 'NR>1{s[$3]+=$12; n[$3]++} END{for(p in s) printf "%-10s %.9f\n", p, s[p]/n[p]}' results/edp.csv
```

## The scheduler

One rule, added to a page-hit scheduler, in `scheduler/probe3.c` under
`-DPOLICY=2`:

> **Do not issue a precharge that would close a bank whose currently-open row
> still has a pending read in the queue.**

Serving a read from an open row costs one column command. Serving one from a
different row costs a precharge, an activate, and then the column command —
paying t_RP + t_RCD of latency and the activate energy on top:

```
row already open   |  COL_RD |
different row      |  PRE  |  ACT  |  COL_RD |
                    <- t_RP -><- t_RCD ->
```

A page-hit policy already serves every *issuable* read on an open row before
precharging. What it does not protect is a queued read to that open row which
is merely **not issuable this cycle** — timing, not intent. The row gets
closed, and has to be activated all over again when that read comes free.

Storage overhead: **none.** The open-row identity is already maintained by the
framework in `dram_state[][][].active_row`; the scheduler reads it and holds no
state of its own.

## Mechanism, measured end to end

The rule attacks activates. Activates drive cycles. Cycles drive EDP:

| | activates | cycles | EDP |
|---|---|---|---|
| black + freq | −0.520% | −0.128% | −0.236% |
| comm1 + comm2 | −0.553% | −0.500% | −0.886% |

EDP falls roughly **twice as fast as cycles do**, which is exactly what the
metric requires — see below. Total system power actually rises slightly while
energy falls, because power is energy over time and time shrank faster. **The
entire win is delay.**

The cost is real and bounded. On black+freq the policy deferred 452,422
precharges, of which only **15,410 (3.4%)** avoided an activate; the rest
delayed a precharge that happened anyway. 167,828 cycles idled as a result —
**0.58%** of read-mode cycles. Mean read latency improved on both workloads;
tail latency (`max_read_wait`) worsened by 30% on black+freq and was flat on
comm1+comm2.

## The metric is not what it looks like

USIMM prints an Energy-Delay Product. Reverse-engineered from the outputs and
verified to eight significant figures:

```
EDP = P · T²        T = cycles / 3.2 GHz

P = 10.000 W  miscellaneous system power   FIXED
  +  9.776 W  processor cores              activity-weighted
  +  3.238 W  memory system                <- 14.1%, the only part a scheduler touches
  ─────────
    23.014 W
```

Time enters **squared**. Memory power enters linearly and is diluted 7:1 before
it arrives. So:

```
1% less execution time  ->  2.00% better EDP
1% less DRAM power      ->  0.14% better EDP      LEVERAGE 14.2 : 1
```

**EDP here is a delay metric with an energy garnish.** The assignment says you
may "improve either power or performance"; that choice is 14:1 loaded, and
nothing says so. Optimising DRAM energy on this benchmark is close to pointless.

Decomposition of the page-hit run against the baseline, as a check on the model:

| term | change | contribution to EDP |
|---|---|---|
| total system power | −0.0109% | −0.0109% |
| execution time | +0.0587% | ×2 → +0.1173% |
| | | **sum +0.1065%** |
| | | **printed +0.1065%** |

## Why the ceiling is low

![Issuable reads per cycle under stock FCFS](figures/decision-space.svg)

Before writing a better policy, we measured how often the scheduler is offered
a choice at all. `scheduler/probe2.c` censuses every cycle.

```
                                  black+freq    comm1+comm2
mean read queue length                  2.32           2.67
mean ISSUABLE reads per cycle           0.67           0.45
cycles with <=1 issuable read          92.0%          90.1%
cycles with a genuine reordering
  choice (>=2 issuable, >=2 rows)       2.87%          3.28%
```

**In roughly 92% of read-mode cycles the scheduler has nothing to decide.** Not
because the queue is empty — it averages 2.3–2.7 requests and reaches 107 deep
— but because **DRAM timing has already eliminated every option but one.**
The controller is not choosing between requests; it is waiting for the device.

That figure is a property of the workload, not the policy: it moves from 2.875%
to 2.899% between the two schedulers. A different policy does not get offered
more choices.

This is the honest ceiling on the whole exercise, and it reframes the
leaderboard the assignment was graded against: on these two workloads, a memory
scheduler has very little to work with.

## Two findings about the framework

**1. The "page hit" predicate every write-up describes is a tautology.**
Selecting a request whose row is already open is *identically* selecting a
request whose `next_command == COL_READ_CMD`. Measured, both workloads, exact:

```
black+freq       read_issued_hit  3,097,405 == read_cmd_COL_RD  3,097,405
                 read_issued_fcfs 1,989,876 == ACT 1,063,086 + PRE 926,790
comm1+comm2      read_issued_hit  8,200,126 == read_cmd_COL_RD  8,200,126
                 read_issued_fcfs 6,519,281 == ACT 3,509,678 + PRE 3,009,603
```

So "page-hit priority" in USIMM reduces to *"issue column reads before
activates and precharges."* It never chooses which row to open. That is why it
moves EDP by 0.01%, and why it is not the FR-FCFS policy the reports describe.

**2. USIMM never counts row-buffer hits. It infers them.**

```c
memory_controller.c:1519
  printf("Read Page Hit Rate : %7.5f\n",
         ((double)(read_cmds - activates_for_reads - activates_for_spec)/read_cmds));
```

`stats_page_hits` and `stats_read_row_hit_rate` appear exactly twice in the
codebase each — once being zeroed, once being declared. They are dead. The
printed rate is `1 − (read activates ÷ read column reads)`, which is also why
the **Write Page Hit Rate can print negative** on unmodified code.

## Reproduced exactly

- **`c2-1` is byte-identical to a reference output generated in April 2012.**
  164 lines, nine-decimal floats, exact — across a fourteen-year toolchain gap
  (gcc 13.3 with `-fcommon` vs the original build). USIMM is deterministic and
  this build is faithful.
- **Independent re-runs reproduce every EDP to nine decimals.**
- **The instrumentation is proven inert.** Every probe build's stdout is
  byte-identical to the uninstrumented build's, on both policies and both
  workloads, before any probe number is believed. All probe output goes to
  stderr; stdout is where the graded result is parsed from.
- **`probe3.c` at `POLICY=0` reproduces the untouched skeleton byte for byte**,
  so all three arms differ only by a `-D` flag on one source file.

## What the audit found

The 2025 submission this replaces reported `EDP 0.4044 → 0.3797`, a −6.1%
improvement. Measured:

| | 2025 report | measured |
|---|---|---|
| baseline mean | 0.4044 | 0.404437 — right number, wrong derivation |
| "page-hit" mean | 0.3797 | 0.404390 |
| improvement | **−6.11%** | **−0.0116%** |
| black+freq | −5.69% | **+0.107% (worse)** |
| comm1+comm2 | −6.29% | −0.064% |

- **The report's baseline column is the submission's own output**, rounded — a
  four-decimal match on both workloads independently. The stock-FCFS baseline
  appears nowhere in it.
- Its headline `0.4044` is numerically correct **by accident**: the true
  stock-FCFS mean, 0.404437, also rounds to 0.4044.
- The report's code listing calls `is_row_hit()`, **a function that does not
  exist in the submitted source**.
- The submission changed **six** things. A one-mechanism reimplementation
  reproduces its output **byte for byte on all 166 lines, both workloads** —
  so the other five (a reentrant `update_memory()`, a full-queue write drain,
  a write fallback, aggressive all-bank precharge, voluntary refresh) are
  behaviourally inert here.
- Its `0.5241 / 0.2353` figures match no output any known source produces.
  **Unreproducible** — see limits.

## Honest limits

- **0.686% is small.** It is a real, mechanism-explained improvement against a
  measured baseline, and it is still under one percent. The census above says
  why, and no policy in this family will do much better.
- **Two workloads, one configuration.** Exactly what the assignment specifies,
  and not enough to generalise from. `realchoice_pct` near 3% may be specific
  to these traces; the *mechanism* generalises, the number does not.
- **58.4% of precharges are untouched.** On black+freq the write drain issues
  1,302,411 precharges against the read path's 926,086, and they close rows
  reads still want. The same rule applied there was scoped out: `max_write_qlen`
  already reaches `WQ_CAPACITY` (64), and `main.c` treats a full write queue as
  a fetch stall, so it could cost more than it saves. Untested either way.
- **Tail latency regresses on one workload.** `max_read_wait` 10,362 → 13,477
  on black+freq. Mean latency improves on both. There is no starvation bound;
  measurement showed one was not needed for the mean, not that the tail is fine.
- **The course distribution's `output/` files are not stock-FCFS output** and
  are not used as gates here. Their provenance is unknown.
- **`0.5241 / 0.2353` remain unexplained.** No build in our possession produces
  them. Stated rather than reconciled.
- **The upstream pin came from our own download.** The real guarantee is that
  two independently obtained copies agree byte for byte, not the pin.
- **A simulator, not silicon.** Trace-driven, no RTL, no measured hardware.

## Method

- **Nothing upstream is modified.** GCC 10+ cannot link stock USIMM v1.3; the
  usual fix edits three source files. We pass `-fcommon` instead, so
  `scheduler.c` is the only file this project ever touches — as the assignment
  specifies. 41 of 46 files still match their extraction hashes after a build.
- **Tests are written from the exit criterion, before the implementation, and
  their first run must fail for the right reason.** `tests/t1_rowhit.sh` and
  `tests/t2_activates.sh` were both run against self-comparisons first, and
  against data whose answer was already known, to prove they can report both
  outcomes.
- **A bound check, established before it was trusted.**
  `reads_serviced + reads_merged` is invariant across policies;
  `reads_serviced` **alone is not**, because timing moves requests between the
  two buckets. `tests/t0_invariants.sh` audits it across every row.
- **No result from a dirty tree.** `tools/measure.sh` refuses to record a row
  unless the source is committed, the output file is non-empty and contains a
  parseable EDP line, and the binary matches its own provenance sidecar.
- **A falsifiable prediction was registered before every measurement, and
  scored afterwards.** Roughly a third were wrong, and the wrong ones produced
  the findings: predicting the row-hit rate would rise (it fell) is what
  exposed the tautology; predicting the course reference would reproduce (it
  did not) is what produced the real baseline.

## Reproducing

```sh
git clone https://github.com/JustinFCalderon/usimm-dram-scheduling
cd usimm-dram-scheduling

third_party/fetch-usimm.sh          # ~378 MiB, verifies the pinned sha256

tools/build.sh scheduler/probe3.c 0 r-fcfs
tools/build.sh scheduler/probe3.c 1 r-rowhit
tools/build.sh scheduler/probe3.c 2 r-defer

tools/measure.sh r-fcfs  bl-fr-1    # ~4 min each; safe to background
tools/measure.sh r-defer bl-fr-1

tests/t0_invariants.sh              # audit every row in results/edp.csv
tests/t2_activates.sh r-defer r-rowhit bl-fr-1
```

Requires gcc, make, curl and about 1 GB of disk. Runs are 3–7 minutes each and
peak at ~10 MB RSS, so they parallelise freely.

## Layout

```
scheduler/     rowhit.c, probe.c, probe2.c, probe3.c  -- the only files that
               ever become USIMM's scheduler.c
tools/         build.sh (build + provenance), measure.sh (run + record)
tests/         t0 invariant audit, t1 row-hit gate, t2 activate gate
results/       edp.csv -- every measurement, fully stamped
runs/          raw simulator output and probe output for every row
reference/     output files shipped in the upstream and course distributions
third_party/   fetch script, pinned hashes, licensing position. No USIMM here.
```

## Licensing

Our code is MIT — see `LICENSE`. **USIMM is not distributed here.** It ships
under the CRAPL v0 beta 1, which grants only a licence to *use* the program and
reserves all other rights, so it is fetched and hash-verified at build time
rather than vendored. `third_party/README.md` has the full position.

## Acknowledgements

USIMM was written by the Utah Arch group — Niladrish Chatterjee, Rajeev
Balasubramonian, Manjunath Shevgoor, Seth H. Pugsley, Aniruddha N. Udipi, Ali
Shafiee, Kshitij Sudan and Manu Awasthi — for the 2012 JWAC Memory Scheduling
Championship, with traces and suggestions from organizers at Intel and NC
State. Every finding here about the framework is a finding about a tool that
was generously released in the first place.
