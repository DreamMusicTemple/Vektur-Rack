#!/bin/bash
# Runs a command and shows its first errors on the GitHub summary page as well as in the log.
set -o pipefail
"$@" 2>&1 | tee /tmp/ci.log
status=$?
if [ $status -ne 0 ]; then
  grep -E "error:|error: -\[|FAIL|differs|ERROR: |undefined reference|SUMMARY" /tmp/ci.log | sort -u | head -9 | cut -c1-600 | sed 's/^/::error::/'
fi
grep -hE "Test Case .*(passed|failed)|tests passed, |^App com" /tmp/ci.log | head -8 | cut -c1-300 | sed 's/^/::notice::/'
exit $status
