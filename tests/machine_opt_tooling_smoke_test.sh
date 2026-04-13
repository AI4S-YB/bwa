#!/usr/bin/env bash
set -euo pipefail

root_dir=$(cd "$(dirname "$0")/.." && pwd)
asm_out_dir=$(mktemp -d)
cleanup() {
  rm -rf "$asm_out_dir"
}
trap cleanup EXIT

cd "$root_dir"

make BWA_NATIVE=1 emit-asm ASM_SRCS="ksw.c" ASM_OUT_DIR="$asm_out_dir" >/tmp/machine-opt-emit-asm.log 2>&1

test -s "$asm_out_dir/ksw.s"
grep -Eq 'ksw_extend2|ksw_align2' "$asm_out_dir/ksw.s"

bench_preview=$(scripts/machine_opt_bench.sh \
  --candidate ./bwa \
  --baseline /usr/local/bin/bwa \
  --preset ath-se1 \
  --cpuset 0 \
  --dry-run)

printf '%s\n' "$bench_preview" | grep -F "./bwa mem -t 1"
printf '%s\n' "$bench_preview" | grep -F "/usr/local/bin/bwa mem -t 1"
printf '%s\n' "$bench_preview" | grep -F "strip @PG before cmp"
