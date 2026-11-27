# Smart Job Queue Manager: Report

## Objective
...

## Approach
Jobs are stored as text files in ~/.jq/queue. The manager loop picks the highest-priority pending job, forks a child, and the child runs the command through /bin/sh -c with output redirected to a log by dup2. The parent reaps children with waitpid(WNOHANG). Timeouts send SIGTERM then SIGKILL to the whole process group (setpgid). The signal handler only sets a flag.

## Testing
7 test cases (priority, parallel limit, retry, timeout, cancel, no zombies, dependency). See test_output.txt.

## Limitations
User-space only, does not replace cron or systemd. One manager at a time. Commands run through the shell, so only run trusted commands.
