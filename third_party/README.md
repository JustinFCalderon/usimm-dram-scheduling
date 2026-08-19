# Third-party code: USIMM v1.3

This directory contains **no copy of USIMM**. `fetch-usimm.sh` downloads it
from the authors and verifies it against a pinned hash.

## What USIMM is

USIMM — the **U**tah **SI**mulated **M**emory **M**odule — is a trace-driven
DRAM main-memory simulator built for the 2012 JWAC Memory Scheduling
Championship. It models a full DDR3 timing and power stack (tRCD, tRP, tRC,
tFAW, refresh, power-down states) and calls a user-supplied `schedule()`
function once per DRAM cycle per channel. The scheduler is the only thing a
user is meant to write.

Developed by the Utah Arch group: Niladrish Chatterjee, Rajeev
Balasubramonian, Manjunath Shevgoor, Seth H. Pugsley, Aniruddha N. Udipi, Ali
Shafiee, Kshitij Sudan, Manu Awasthi — with traces and suggestions from other
JWAC MSC organizers at Intel and NC State.

- Tech report: <http://www.cs.utah.edu/~rajeev/pubs/usimm.pdf>
- Distribution: <http://www.cs.utah.edu/~rajeev/usimm-v1.3.tar.gz>
- JWAC MSC: <http://www.cs.utah.edu/~rajeev/jwac12/>

## Why this repository does not vendor it

USIMM ships under the **CRAPL v0 beta 1**. The CRAPL is written as a joke, but
its terms are terms. Read in full, its permissions section grants exactly one
thing:

> You are permitted to use the Program to validate published scientific claims.

and its terms section reserves everything else:

> The Author reserves all rights to the Program, except for any rights granted
> under any additional licenses attached to the Program.

There is no grant to copy, modify, or redistribute. `README.txt` in the
distribution attaches no additional licence — it names the CRAPL and adds a
support promise. The one carve-out is `src/utlist.h`, which is BSD-licensed
(Troy D. Hanson, uthash) and is redistributable with its notice.

So this repository takes the conservative position: **we redistribute nothing
that is not ours.** The upstream tree is fetched, verified, and gitignored. Our
own scheduler, harness, tests and results are MIT-licensed and contain no
upstream code.

This is a posture, not a legal opinion. If you are reusing this repository and
need certainty about the CRAPL, read `CRAPL-LICENSE.txt` in the fetched tree
yourself and reach your own conclusion.

## The traces are not here either

The upstream tarball is ~378 MiB and carries thirteen trace files totalling
roughly 815 MB uncompressed. They are inputs to the Program, they are not ours,
and they would dominate this repository. The fetch script retrieves them along
with the code, so a stranger can still reproduce every number in `results/`
without us redistributing anything.

## What is pinned

`checksums.txt` records the sha256 of the tarball as fetched:

```
f4e1399e9fc00d869e3b8dfa3c612b93ad1c538b13c6653c11d485bc09e230ef  usimm-v1.3.tar.gz
396108783 bytes
```

`tree-sha256.txt` records a per-file hash of all 46 extracted files, written at
extraction time. `fetch-usimm.sh` without `--record` verifies the tarball
against the pin and refuses to proceed on a mismatch.

**The weakness in this chain, stated plainly:** that pin was recorded from our
own download. If the upstream tarball had been altered before we fetched it, we
would have faithfully pinned the altered version. The defence is independent
corroboration, not the pin itself — see below.

## Independent corroboration

The fetched tree was cross-checked file by file against a copy downloaded
months earlier from the ECE 209AS course distribution link. **Every `.c`, `.h`,
`Makefile`, `.cfg`, `.vi` and trace file is byte-identical across the two.**

The nine differences are all harness, not simulator:

| path | difference |
|---|---|
| `runsim` | course rewrote it to the two assignment workloads |
| `runsim2` | added by the course; absent upstream |
| `bin/usimm`, `obj/*.o` | course shipped its own build |
| `input/MT*-canneal` (×4) | removed by the course |
| `output/` | course replaced 18 upstream reference files with 4 of its own |

Two independently obtained copies agreeing byte for byte is the strongest
guarantee available without a signed release.

**A caution about `output/`.** The four files in the course distribution's
`output/` are *not* stock-FCFS output — a build of the unmodified skeleton
disagrees with them (see the main README). They are not used as gates anywhere
in this repository. The baseline here is defined as *what the unmodified
skeleton produces, measured*, and it is measured in `results/edp.csv`.

## What we change, and what we do not

The assignment says: *"Write your code by editing the `scheduler.c`."*
That is the only file this project ever modifies.

Stock USIMM v1.3 does not link on GCC 10 or later, because GCC 10 flipped the
default from `-fcommon` to `-fno-common` and USIMM places tentative definitions
in headers included by several translation units. The usual workaround is to
edit `params.h` and `memory_controller.h/.c` to add `extern`. **We do not.** We
pass `-fcommon` on the command line instead:

```sh
make CFLAGS="-std=c99 -Wall -c -g -fcommon"
```

Not one byte of the upstream tree changes — not even the `Makefile`. Verified:
41 of 46 files still match `tree-sha256.txt` after a full build, the five
exceptions being `scheduler.c` and the four build products.

## Reproducing

```sh
cd third_party
./fetch-usimm.sh                       # fetch, verify the pin, extract
./fetch-usimm.sh --crosscheck /path/to/another/copy   # optional corroboration
```

`fetch-usimm.sh` refuses to run if `third_party/usimm-v1.3/` is not gitignored,
so upstream code cannot enter this repository's history by accident.
