#ifndef JOB_H
#define JOB_H

#include <time.h>

#define MAX_CMD 512

#define STATE_PENDING "pending"
#define STATE_RUNNING "running"
#define STATE_DONE    "done"
#define STATE_FAILED  "failed"

typedef struct {
    int    id;
    char   command[MAX_CMD];
    int    priority;      /* 0 = low, 1 = medium, 2 = high */
    int    retries;       /* how many retries are allowed */
    int    attempts;      /* how many times it has been run */
    int    timeout;       /* seconds, 0 = no timeout */
    char   state[16];
    time_t created;
} Job;

int         job_init(void);                 /* create ~/.jq folders */
int         job_next_id(void);              /* next free job id, -1 on error */
int         job_save(const Job *j);         /* 0 on success */
int         job_load(int id, Job *j);       /* 0 on success */
int        *job_all_ids(int *count);        /* sorted array, caller must free() */
const char *prio_name(int p);
int         prio_parse(const char *s);      /* -1 if invalid */
const char *job_logs_dir(void);
#endif