# jq - Smart Job Queue Manager (C / POSIX)

A small job queue manager for Linux. Jobs are stored as files; a manager
process runs them by priority, in parallel, with retries and timeouts.

## Environment
- Ubuntu 26.04 on WSL2, gcc 15, GNU make

## Build
    make

## Usage
    ./jq add "<command>" [--priority high|medium|low] [--retries N] [--timeout SEC] [--after ID]
    ./jq list
    ./jq status
    ./jq cancel <id>
    ./jq run <id>                       run one job now
    ./jq start [--max N] [--maxload L]  run all pending jobs

Set JQ_HOME to use a different data folder (default ~/.jq), for example for testing.

## Features
- Priority scheduling (high, medium, low; lowest id first on ties)
- Parallel limit (--max, default 3)
- Automatic retries with a 2 s delay
- Timeouts: SIGTERM, then SIGKILL after a 2 s grace period, applied to the whole process group
- Dependencies (--after ID): a job starts only after another finished OK
- Load awareness (--maxload L): no new jobs while /proc/loadavg is above L
- Per-job logs in ~/.jq/logs, graceful shutdown on Ctrl+C (running jobs go back to pending)

## System calls used
fork, execl, waitpid (WNOHANG), kill, setpgid, dup2, open, rename, sigaction, nanosleep

## Tests
    ./tests/run_tests.sh
Seven test cases run in a temporary sandbox. Output: docs/test_output.txt.

## Limitations
- User-space manager only; it does not replace cron or systemd.
- Commands run through /bin/sh -c, so only run commands you trust.
- Job files are plain text; deleting ~/.jq loses the queue.
- One manager at a time is assumed.
