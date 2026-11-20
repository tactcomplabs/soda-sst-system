# judge.sh: sourced by the scripts that show a run's output through a filter, so that their exit status says
# whether every run passed (a filter alone exits 0 on a FAILED line).
#
#   ( run ... ) | judged "label" || true    show the output; a run that printed no PASSED, or printed FAILED,
#                                          FATAL or MISMATCH, counts as failed, and the script goes on
#   judged_exit                            at the end: exit 1, naming the runs that failed, if any did
#
# The failures go to a file, since judged runs in the pipeline's subshell.

_JUDGED="$(mktemp "${TMPDIR:-/tmp}/judged.XXXXXX")"

judged() {
  local out
  out="$(cat)"
  if [ -n "$out" ]; then printf '%s\n' "$out"; fi
  if ! grep -q "PASSED" <<< "$out" || grep -qE "FAILED|FATAL|MISMATCH" <<< "$out"; then
    echo "${1:-a run}" >> "$_JUDGED"
  fi
  return 0
}

judged_exit() {
  if [ -s "$_JUDGED" ]; then
    echo "NOT OK: did not pass: $(paste -sd ',' - < "$_JUDGED" | sed 's/,/, /g')" >&2
    rm -f "$_JUDGED"
    exit 1
  fi
  rm -f "$_JUDGED"
}
