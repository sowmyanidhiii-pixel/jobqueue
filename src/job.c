#define _POSIX_C_SOURCE 200809L
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "job.h"

static char queue_dir[600];
static char logs_dir[600];

static int make_dir(const char *path)
{
    if (mkdir(path, 0755) != 0 && errno != EEXIST) {
        fprintf(stderr, "jq: cannot create '%s': %s\n", path, strerror(errno));
        return -1;
    }
    return 0;
}

int job_init(void)
{
    char base[512];
    const char *env = getenv("JQ_HOME");   /* lets tests use a separate folder */

    if (env && *env) {
        snprintf(base, sizeof base, "%s", env);
    } else {
        const char *home = getenv("HOME");
        if (!home) {
            fprintf(stderr, "jq: HOME is not set\n");
            return -1;
        }
        snprintf(base, sizeof base, "%s/.jq", home);
    }
    snprintf(queue_dir, sizeof queue_dir, "%s/queue", base);
    snprintf(logs_dir, sizeof logs_dir, "%s/logs", base);

    if (make_dir(base) || make_dir(queue_dir) || make_dir(logs_dir))
        return -1;
    return 0;
}

const char *job_logs_dir(void)
{
    return logs_dir;
}

static void job_path(int id, char *buf, size_t size)
{
    snprintf(buf, size, "%s/job_%d.job", queue_dir, id);
}

int job_save(const Job *j)
{
    char path[700], tmp[710];
    job_path(j->id, path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);

    FILE *f = fopen(tmp, "w");
    if (!f) {
        perror("jq: cannot write job");
        return -1;
    }
    fprintf(f, "command=%s\npriority=%d\nretries=%d\nattempts=%d\n"
               "timeout=%d\nafter=%d\nstate=%s\ncreated=%ld\nnext_try=%ld\n",
            j->command, j->priority, j->retries, j->attempts,
            j->timeout, j->after, j->state, (long)j->created, (long)j->next_try);

    if (fclose(f) != 0) {
        perror("jq: cannot write job");
        remove(tmp);
        return -1;
    }
    /* write to a temp file, then rename: the job file is never half-written */
    if (rename(tmp, path) != 0) {
        perror("jq: cannot save job");
        remove(tmp);
        return -1;
    }
    return 0;
}

int job_load(int id, Job *j)
{
    char path[700], line[MAX_CMD + 32];
    job_path(id, path, sizeof path);

    FILE *f = fopen(path, "r");
    if (!f)
        return -1;

    memset(j, 0, sizeof *j);
    j->id = id;

    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = '\0';
        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = '\0';
        const char *key = line;
        const char *val = eq + 1;

        if      (strcmp(key, "command")  == 0) snprintf(j->command, sizeof j->command, "%s", val);
        else if (strcmp(key, "priority") == 0) j->priority = atoi(val);
        else if (strcmp(key, "retries")  == 0) j->retries  = atoi(val);
        else if (strcmp(key, "attempts") == 0) j->attempts = atoi(val);
        else if (strcmp(key, "timeout")  == 0) j->timeout  = atoi(val);
        else if (strcmp(key, "after")    == 0) j->after    = atoi(val);
        else if (strcmp(key, "state")    == 0) snprintf(j->state, sizeof j->state, "%s", val);
        else if (strcmp(key, "created")  == 0) j->created  = (time_t)atol(val);
        else if (strcmp(key, "next_try") == 0) j->next_try = (time_t)atol(val);
    }
    fclose(f);
    return 0;
}

static int cmp_int(const void *a, const void *b)
{
    int x = *(const int *)a, y = *(const int *)b;
    return (x > y) - (x < y);
}

int *job_all_ids(int *count)
{
    *count = 0;
    DIR *d = opendir(queue_dir);
    if (!d)
        return NULL;

    int cap = 16, n = 0;
    int *ids = malloc((size_t)cap * sizeof *ids);
    if (!ids) {
        closedir(d);
        return NULL;
    }

    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        size_t len = strlen(e->d_name);
        if (len < 9 || strncmp(e->d_name, "job_", 4) != 0 ||
            strcmp(e->d_name + len - 4, ".job") != 0)
            continue;
        int id = atoi(e->d_name + 4);
        if (id <= 0)
            continue;
        if (n == cap) {
            int *bigger = realloc(ids, (size_t)cap * 2 * sizeof *ids);
            if (!bigger)
                break;
            ids = bigger;
            cap *= 2;
        }
        ids[n++] = id;
    }
    closedir(d);

    qsort(ids, (size_t)n, sizeof *ids, cmp_int);
    *count = n;
    return ids;
}

int job_next_id(void)
{
    int n;
    int *ids = job_all_ids(&n);
    if (!ids)
        return -1;
    int next = (n > 0) ? ids[n - 1] + 1 : 1;
    free(ids);
    return next;
}

const char *prio_name(int p)
{
    switch (p) {
    case 2:  return "high";
    case 1:  return "medium";
    default: return "low";
    }
}

int prio_parse(const char *s)
{
    if (strcmp(s, "high") == 0)   return 2;
    if (strcmp(s, "medium") == 0 || strcmp(s, "med") == 0) return 1;
    if (strcmp(s, "low") == 0)    return 0;
    return -1;
}
