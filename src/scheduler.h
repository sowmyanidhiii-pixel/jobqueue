#ifndef SCHEDULER_H
#define SCHEDULER_H

/* Run all pending jobs: priority order, at most max_parallel at once,
   retries, timeouts, dependencies. If max_load > 0, no new job is started
   while the 1-minute load average is above it. Returns 0 on success. */
int scheduler_run(int max_parallel, double max_load);

#endif
