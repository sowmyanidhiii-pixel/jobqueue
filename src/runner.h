#ifndef RUNNER_H
#define RUNNER_H

#include "job.h"

/* Run one job to completion. Updates state/attempts and saves it.
   Returns the job's exit code, or -1 if it could not be started. */
int run_job(Job *j);

#endif
