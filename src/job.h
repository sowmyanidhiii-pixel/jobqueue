#ifndef JOB_H
#define JOB_H

#include <time.h>

#define MAX_CMD 512

#define STATE_PENDING   "pending"
#define STATE_RUNNING   "running"
#define STATE_DONE      "done"
#define STATE_FAILED    "failed"
#define STATE_CANCELLED "cancelled"

typedef struct {
    int    id;
    char   command[MAX_CMD];
    int    priority;      /* 0 = low, 1 = medium, 2 = high */
    int    retries;       /* retries allowed after the first attempt */
    int    attempts;      /* how many times it has been started */
    int    timeout;       /* seconds, 0 = no timeout */
    int    after;         /* id of a job that must finish OK first, 0 = none */
    char   state[16];
    time_t created;
    time_t next_try;      /* do not start before this time (retry delay) */
} Job;

int         job_init(void);
int         job_next_id(void);
int         job_save(const Job *j);
int         job_load(int id, Job *j);
int        *job_all_ids(int *count);
const char *prio_name(int p);
int         prio_parse(const char *s);
const char *job_logs_dir(void);

#endif
