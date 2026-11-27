#!/usr/bin/env bash
# Tests for jq. Uses a temporary sandbox and never touches ~/.jq

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
JQ="$ROOT/jq"
SANDBOX="$(mktemp -d)"
export JQ_HOME="$SANDBOX/home"
F="$SANDBOX/out.txt"

pass=0; fail=0
check() {
    local name="$1"; shift
    if "$@"; then echo "PASS: $name"; pass=$((pass + 1))
    else echo "FAIL: $name"; fail=$((fail + 1)); fi
}
reset()    { rm -rf "$JQ_HOME" "$F"; : > "$F"; }
state_of() { "$JQ" list | awk -v id="$1" '$1==id {print $3}'; }

# 1. Priority order
reset
"$JQ" add "echo low >> $F" --priority low > /dev/null
"$JQ" add "echo high >> $F" --priority high > /dev/null
"$JQ" add "echo medium >> $F" --priority medium > /dev/null
"$JQ" start --max 1 > /dev/null
check "1 priority order is high, medium, low" test "$(paste -sd, "$F")" = "high,medium,low"

# 2. Concurrency limit
reset
for _ in 1 2 3 4 5; do "$JQ" add "echo S >> $F; sleep 1; echo E >> $F" > /dev/null; done
"$JQ" start --max 2 > /dev/null
peak=$(awk '$1=="S"{c++; if(c>m)m=c} $1=="E"{c--} END{print m+0}' "$F")
check "2 never more than 2 jobs at once (peak=$peak)" test "$peak" -eq 2

# 3. Retry
reset
"$JQ" add "echo try >> $F; exit 1" --retries 2 > /dev/null
"$JQ" start > /dev/null
check "3a failing job ran 3 times (1 + 2 retries)" test "$(wc -l < "$F")" -eq 3
check "3b final state is failed" test "$(state_of 1)" = "failed"

# 4. Timeout
reset
"$JQ" add "sleep 30" --timeout 2 > /dev/null
t0=$(date +%s); "$JQ" start > /dev/null; t1=$(date +%s)
check "4a job killed by timeout (took $((t1 - t0)) s)" test $((t1 - t0)) -lt 10
check "4b state is failed" test "$(state_of 1)" = "failed"
check "4c log mentions the timeout" grep -q "timed out" "$JQ_HOME/logs/job_1.log"

# 5. Cancel
reset
"$JQ" add "echo ran >> $F" > /dev/null
"$JQ" cancel 1 > /dev/null
"$JQ" start > /dev/null
check "5a cancelled job has state cancelled" test "$(state_of 1)" = "cancelled"
check "5b cancelled job never ran" test ! -s "$F"

# 6. No zombies while the manager is still running
reset
for _ in 1 2 3; do "$JQ" add "echo quick" > /dev/null; done
"$JQ" add "sleep 4" > /dev/null
"$JQ" start --max 4 > /dev/null &
mpid=$!
sleep 2
zombies=$(ps --ppid "$mpid" -o stat= | grep -c '^Z')
wait "$mpid"
check "6 no zombie processes (found $zombies)" test "$zombies" -eq 0

# 7. Dependency
reset
"$JQ" add "echo A >> $F; sleep 1" --priority low > /dev/null
"$JQ" add "echo B >> $F" --priority high --after 1 > /dev/null
"$JQ" start --max 2 > /dev/null
check "7 dependent job waits for its parent (A then B)" test "$(paste -sd, "$F")" = "A,B"

echo "-----"
echo "Passed: $pass   Failed: $fail"
rm -rf "$SANDBOX"
[[ $fail -eq 0 ]]
