# Performance Progress

## Current Status

The current stable branch state keeps three performance directions:

- machine-specific build via `make BWA_NATIVE=1 bwa`
- `ksw_extend2` backend dispatch
- an `sse2dp` backend prototype that currently remains opt-in only

The `ksw_extend2` backend set is now:

- `scalar`
- `avx2`
- `sse2dp`

Exact-output differential coverage for the retained backends is in
`tests/ksw_extend_test.c`.

Important current status:

- `scalar` and `avx2` are part of the stable retained path
- `sse2dp` direct kernel is implemented as an experimental path only
- the direct kernel remains opt-in only through `BWA_KSW_BACKEND=sse2dp`
  plus `BWA_KSW_EXPERIMENTAL_SSE2DP=1`

## Latest End-to-End Benchmarks

All comparisons are against `/usr/local/bin/bwa`.

Correctness rule used for every benchmark:

- compare candidate and baseline SAM after removing `@PG`
- candidate and baseline were identical after that normalization

### PE16

Command:

```bash
TMPDIR=/dev/shm ./scripts/machine_opt_bench.sh \
  --candidate ./bwa \
  --baseline /usr/local/bin/bwa \
  --preset ath-pe16 \
  --cpuset 0-15 \
  --keep-temp
```

Result:

- candidate: `22.24s`
- baseline: `22.90s`
- speedup: `+2.88%`

### PE1

Command:

```bash
TMPDIR=/dev/shm ./scripts/machine_opt_bench.sh \
  --candidate ./bwa \
  --baseline /usr/local/bin/bwa \
  --preset ath-pe1 \
  --cpuset 0 \
  --keep-temp
```

Result:

- candidate: `263.46s`
- baseline: `271.44s`
- speedup: `+2.94%`

## Retained Code Changes

- `Makefile`
  Added `BWA_NATIVE=1`, `emit-asm`, and `test-ksw-extend` support.
- `ksw.c`
  Added backend dispatch for `ksw_extend2`.
  Added the `avx2` query-profile backend.
  Added the `sse2dp` backend dispatch hook.
- `ksw.h`
  Added backend helper declarations.
- `ksw_sse2dp.c`
  Added the current direct-kernel `sse2dp` prototype.
- `ksw2.h`, `ksw2_extz2_sse.c`
  Imported upstream kernel support code.
- `tests/ksw_extend_test.c`
  Added exact-output differential checks for backend selection.
- `scripts/machine_opt_bench.sh`
  Added paired benchmark and correctness automation.

## Rejected Directions In This Worktree

These were implemented and tested, but are not part of the retained version:

- `ksw_extend2` scratch-buffer reuse
- `ksw_extend2` backend caching
- `ksw_extend2` query-profile buffer reuse
- `avx2-compact`
- several BWT-side low-level experiments

The reason they were rejected is the same in each case:

- they either regressed paired benchmark results
- or produced unstable, noisy results that were not strong enough to carry
  forward

## Direct-Kernel Prototype Status

The direct `sse2dp` kernel now passes the current exact-output differential
test, but it is still slower than the stable retained version in preliminary
end-to-end measurement.

Current engineering status:

- direct kernel: implemented
- exact-output differential test: passing
- default auto-path: disabled
- benchmark status: still under investigation

Current finding:

- the direct kernel is not ready for retained use yet
- it can still be forced for investigation, but it must not be selected by
  default or by accident

Stage-level instrumentation result from a forced `sse2dp` `PE16` run:

```text
[ksw_sse2dp] calls=6107735 rows=1831483469 setup=3.402 score=43.404 dp=48.548 exact=100.286 total=1905.571 sec
```

Interpretation:

- `exact-max` tracking is the single largest measured stage
- `dp-core` and score-profile generation are both significant, but smaller
- setup/prefix handling is not the dominant problem

This means the next meaningful optimization target inside the direct kernel is
the 32-bit exact-max path, not the front-end prefix preparation.

Bucketed instrumentation from the same forced `sse2dp` `PE16` run:

```text
[ksw_sse2dp] span<=128 calls=1379399 total=307.824 sec | <=256 calls=3157798 total=1096.734 sec | <=512 calls=1569041 total=565.048 sec | >512 calls=1497 total=0.587 sec
```

Interpretation:

- the direct kernel is not primarily a "very long extension" problem
- the dominant cost sits in the `span<=256` region, especially `<=256`
- this strongly suggests that any future direct-kernel optimization should
  focus on reducing exact-max overhead for short and mid-sized spans
- raising the auto-selection threshold alone is not a durable solution; it just
  hides the problem

## Backend Bucket Comparison

To remove some of the guesswork around thresholding, the current worktree also
collected low-overhead bucketed backend timing for forced `avx2` and forced
`sse2dp` on the same `PE16` workload.

Forced `avx2`:

```text
[ksw_extend2_profile] backend=avx2 bucket0_calls=1379944 bucket0_total=2.909 bucket1_calls=3159686 bucket1_total=25.123 bucket2_calls=1570258 bucket2_total=23.490 bucket3_calls=1496 bucket3_total=0.018
```

Forced `sse2dp`:

```text
[ksw_extend2_profile] backend=sse2dp bucket0_calls=1379399 bucket0_total=15.193 bucket1_calls=3157798 bucket1_total=55.653 bucket2_calls=1569041 bucket2_total=30.713 bucket3_calls=1497 bucket3_total=0.024
```

Interpretation:

- `sse2dp` is slower than `avx2` in every bucket that materially matters
- the biggest absolute gap is still the `<=256` bucket
- `>512` is too rare to justify routing based on it
- this means a simple span threshold is not enough to make the direct kernel
  competitive

Additional correctness finding:

- once the direct kernel was expanded beyond the bridge and fuzzed with fixed
  random cases, it diverged from scalar semantics on `gscore/gtle`
- bridge-style use of upstream `ksw2_extz2_sse` can also diverge from current
  `ksw_extend2` semantics on some `end_bonus`/banding cases

The direct kernel remains useful as an experimental prototype, but it is not
ready for automatic selection or retained benchmark claims.

The next step is not another blind benchmark. The next step is finer-grained
instrumentation inside `ksw_sse2dp.c` to separate performance by call-size
bucket and confirm which span ranges, if any, are worth sending to the direct
kernel before re-enabling any automatic selection.

## Next Step

The next real step is no longer builder-level or dispatch-level tuning.

The next step is to profile the direct `sse2dp` kernel internally and remove
its dominant overhead so it can replace the stable `avx2` query-profile backend
instead of staying opt-in only.
