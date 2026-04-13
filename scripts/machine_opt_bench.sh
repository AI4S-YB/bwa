#!/usr/bin/env bash
set -euo pipefail

usage() {
  cat <<'EOF'
Usage:
  scripts/machine_opt_bench.sh --candidate <path> --baseline <path> --preset <name> [options]

Options:
  --candidate <path>    Candidate bwa binary
  --baseline <path>     Baseline bwa binary
  --preset <name>       One of: ath-se1, ath-pe1, ath-se16, ath-pe16
  --threads <n>         Override preset thread count
  --cpuset <list>       Override preset CPU set
  --dry-run             Print commands only
  --keep-temp           Keep temporary outputs
  --help                Show this help
EOF
}

candidate=""
baseline=""
preset=""
threads=""
cpuset=""
dry_run=0
keep_temp=0

while [[ $# -gt 0 ]]; do
  case "$1" in
    --candidate) candidate=$2; shift 2 ;;
    --baseline) baseline=$2; shift 2 ;;
    --preset) preset=$2; shift 2 ;;
    --threads) threads=$2; shift 2 ;;
    --cpuset) cpuset=$2; shift 2 ;;
    --dry-run) dry_run=1; shift ;;
    --keep-temp) keep_temp=1; shift ;;
    --help) usage; exit 0 ;;
    *)
      echo "unknown argument: $1" >&2
      usage >&2
      exit 1
      ;;
  esac
done

if [[ -z "$candidate" || -z "$baseline" || -z "$preset" ]]; then
  usage >&2
  exit 1
fi

script_dir=$(cd "$(dirname "$0")" && pwd)
repo_root=$(cd "$script_dir/.." && pwd)
ref="$repo_root/data/ath/genome/Arabidopsis_thaliana.TAIR10.dna.toplevel.fa"

case "$preset" in
  ath-se1)
    reads=("$repo_root/data/ath/se/1M.fq.gz")
    default_threads=1
    default_cpuset=0
    ;;
  ath-pe1)
    reads=("$repo_root/data/ath/pe/1M_R1.fq.gz" "$repo_root/data/ath/pe/1M_R2.fq.gz")
    default_threads=1
    default_cpuset=0
    ;;
  ath-se16)
    reads=("$repo_root/data/ath/se/1M.fq.gz")
    default_threads=16
    default_cpuset=0-15
    ;;
  ath-pe16)
    reads=("$repo_root/data/ath/pe/1M_R1.fq.gz" "$repo_root/data/ath/pe/1M_R2.fq.gz")
    default_threads=16
    default_cpuset=0-15
    ;;
  *)
    echo "unsupported preset: $preset" >&2
    exit 1
    ;;
esac

if [[ -z "$threads" ]]; then
  threads=$default_threads
fi
if [[ -z "$cpuset" ]]; then
  cpuset=$default_cpuset
fi

candidate_cmd=(taskset -c "$cpuset" "$candidate" mem -t "$threads" "$ref" "${reads[@]}")
baseline_cmd=(taskset -c "$cpuset" "$baseline" mem -t "$threads" "$ref" "${reads[@]}")

if [[ $dry_run -eq 1 ]]; then
  printf 'candidate: '
  printf '%q ' "${candidate_cmd[@]}"
  printf '\n'
  printf 'baseline: '
  printf '%q ' "${baseline_cmd[@]}"
  printf '\n'
  echo "correctness: strip @PG before cmp"
  exit 0
fi

tmpdir=$(mktemp -d)
cleanup() {
  if [[ $keep_temp -eq 0 ]]; then
    rm -rf "$tmpdir"
  fi
}
trap cleanup EXIT

candidate_sam="$tmpdir/candidate.sam"
baseline_sam="$tmpdir/baseline.sam"
candidate_log="$tmpdir/candidate.log"
baseline_log="$tmpdir/baseline.log"
candidate_norm="$tmpdir/candidate.norm.sam"
baseline_norm="$tmpdir/baseline.norm.sam"

(cd "$repo_root" && /usr/bin/time -f 'real=%e user=%U sys=%S maxrss=%M' "${candidate_cmd[@]}" > "$candidate_sam" 2> "$candidate_log")
(cd "$repo_root" && /usr/bin/time -f 'real=%e user=%U sys=%S maxrss=%M' "${baseline_cmd[@]}" > "$baseline_sam" 2> "$baseline_log")

grep -v '^@PG' "$candidate_sam" > "$candidate_norm"
grep -v '^@PG' "$baseline_sam" > "$baseline_norm"
cmp -s "$candidate_norm" "$baseline_norm"

candidate_real=$(awk -F'[ =]' '/^real=/{print $2}' "$candidate_log")
baseline_real=$(awk -F'[ =]' '/^real=/{print $2}' "$baseline_log")
delta=$(awk -v c="$candidate_real" -v b="$baseline_real" 'BEGIN { printf("%.2f", (b - c) * 100 / b) }')

echo "candidate_real=${candidate_real}s"
echo "baseline_real=${baseline_real}s"
echo "speedup_vs_baseline=${delta}%"
echo "correctness=identical_after_stripping_@PG"

if [[ $keep_temp -eq 1 ]]; then
  echo "tmpdir=$tmpdir"
fi
