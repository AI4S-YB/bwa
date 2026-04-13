# BWA Performance Exploration Notes

## Goal

The optimization target is end-to-end performance relative to the baseline
binary:

- `/usr/local/bin/bwa`

All conclusions below come from end-to-end paired benchmarks on the current
machine. Output equality was checked by removing `@PG` from SAM headers before
`cmp`.

## Machine

- Host: `DESKTOP-BE2AE9A`
- CPU: `13th Gen Intel(R) Core(TM) i9-13900K`
- Online CPUs: `0-15`
- ISA of interest: `AVX2`, `BMI2`, `FMA`
- No usable `AVX512BW/VL`

## Benchmark Rules Used

- Start with `1M`
- Single-thread before multi-thread
- Bind CPUs with `taskset`
- Compare against `/usr/local/bin/bwa`
- Use end-to-end `bwa mem`
- Require final output equality for the same input

## Main Workspace: Stable Compile-Level Win

The main workspace added a dedicated-machine build switch in
[`Makefile`](./Makefile):

```bash
make clean
make BWA_NATIVE=1 bwa
```

This build enables:

- `-march=native`
- `-mtune=native`
- `-fno-semantic-interposition`
- no malloc wrapper in the dedicated build

Representative paired results from this line of work:

| Mode | Candidate | Baseline | Delta |
| --- | --- | --- | --- |
| `PE1` | `240.58s` | `269.00s` | `+10.57%` |
| `PE16` | `20.69s` | `21.48s` | `+3.68%` |

This is the first stable direction worth carrying forward on new machines.

## Worktree: KSW Low-Level Exploration

Active worktree:

- `.worktrees/machine-ksw-avx2`
- branch to push: `machine-ksw-avx2`

Purpose:

- keep lower-level kernel work isolated from the main workspace
- experiment on `ksw_extend2()` without mixing in unrelated docs and scripts

### Current Best Stable KSW Version

Current best stable worktree version adds:

- `ksw_extend2()` backend dispatch
- `scalar` backend
- `avx2` backend
- `avx2` accelerates query-profile construction only
- cached CPU AVX2 detection when no explicit `BWA_KSW_BACKEND` override is set

Relevant files:

- [`ksw.c`](./.worktrees/machine-ksw-avx2/ksw.c)
- [`ksw.h`](./.worktrees/machine-ksw-avx2/ksw.h)
- [`tests/ksw_extend_test.c`](./.worktrees/machine-ksw-avx2/tests/ksw_extend_test.c)
- [`scripts/machine_opt_bench.sh`](./.worktrees/machine-ksw-avx2/scripts/machine_opt_bench.sh)

Verification:

```bash
make BWA_NATIVE=1 test-ksw-extend
```

Current paired results for this stable worktree version:

| Mode | Candidate | Baseline | Delta |
| --- | --- | --- | --- |
| `PE16` | `22.24s` | `22.90s` | `+2.88%` |
| `PE1` | `263.46s` | `271.44s` | `+2.94%` |

These numbers are smaller than the compile-level-only win, but they are still
positive and came from the actual current low-level implementation.

### Direct `sse2dp` Prototype Status

The worktree also contains a direct SIMD DP prototype:

- `ksw_sse2dp.c`
- `ksw2.h`
- `ksw2_extz2_sse.c`

Current status:

- it passes the current exact-output differential test base cases
- it is **experimental only**
- it must not be used as the retained default path

Why it is still experimental:

- profiling shows the dominant cost is the 32-bit exact-max path
- bucketed backend timing shows `sse2dp` slower than stable `avx2`
- further randomized testing exposed `gscore/gtle` divergence on some cases

Practical rule:

- stable branch users should rely on the retained `scalar`/`avx2` path
- `sse2dp` should only be enabled deliberately for investigation

## Profiling Findings

`gprof` on single-thread `PE1` showed the biggest hotspots were in the BWT path,
not `ksw`:

1. `bwt_2occ4`
2. `bwt_occ4`
3. `bwt_sa`
4. `ksw_extend2`

Even so, the successful low-level code path so far is on `ksw_extend2`, because
small BWT micro-optimizations did not survive benchmark validation.

## Failed Or Rejected Attempts

### Scheduling

- `kthread.c` scheduling tweaks
- Result: unstable and mode-dependent
- Decision: reject unless re-proven from scratch on a future machine

### KSW Small Tweaks

- thread-local scratch reuse for `ksw_extend2`
- `qp` reuse only
- extra backend/env caching variants
- compact 16-bit DP variant
- Result: either negative or too noisy to trust
- Decision: reject

### BWT Micro-Optimizations

- 16-bit decode table
- `POPCNT` counting helper
- AVX2 block helper for `bwt_occ4/bwt_2occ4`
- Result: exact-output tests could be made to pass, but end-to-end benchmark was
  negative or unstable
- Decision: reject

## Tooling Added During Exploration

Main workspace:

- [`scripts/machine_opt_bench.sh`](./scripts/machine_opt_bench.sh)
- [`tests/machine_opt_tooling_smoke_test.sh`](./tests/machine_opt_tooling_smoke_test.sh)

Worktree:

- [`tests/ksw_extend_test.c`](./.worktrees/machine-ksw-avx2/tests/ksw_extend_test.c)

These provide:

- paired benchmark automation
- exact-output checking after stripping `@PG`
- hotspot assembly emission via `make emit-asm`
- exact-output differential testing for `ksw_extend2` backends

## Current Recommendation

For a new machine, the best known sequence is:

1. Use `BWA_NATIVE=1` first.
2. Re-run paired benchmark against `/usr/local/bin/bwa`.
3. If low-level work is still needed, start from the `ksw_extend2` backend
   scaffold in `.worktrees/machine-ksw-avx2`.

## Next Real Step

The remaining worthwhile step is no longer a micro-optimization.

The next serious target is:

- fixing the direct `sse2dp` kernel until it matches scalar semantics on
  randomized cases and beats the retained stable path

The likely focus areas are:

- exact-max tracking inside the direct kernel
- short and medium span calls (`<=256`)
- direct-kernel semantic alignment for `gscore/gtle`
