#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "job.h"
#include "runner.h"
#include "scheduler.h"

static void usage(void)
{
    puts("Usage:");
    puts("  jq add \"<command>\" [--priority high|medium|low] [--retries N] [--timeout SEC] [--after ID]");
    puts("  jq list");
    puts("  jq status");
    puts("  jq cancel <id>");
    puts("  jq run <id>                        run one job right now");
    puts("  jq start [--max N] [--maxload L]   run all pending jobs");
}

static int parse_nonneg(const char *s, int *out)
{
    char *end;
    long v = strtol(s, &end, 10);
    if (*s == '\0' || *end != '\0' || v < 0 || v > 100000)
        return -1;
    *out = (int)v;
    return 0;
}

static int parse_id(const char *s)
{
    char *end;
    long v = strtol(s, &end, 10);
    if (*s == '\0' || *end != '\0' || v <= 0 || v > 1000000)
        return -1;
    return (int)v;
}

static int cmd_add(int argc, char **argv)
{
    if (argc < 3) {
        usage();
        return 1;
    }
    const char *command = argv[2];
    if (*command == '\0' || strlen(command) >= MAX_CMD || strchr(command, '\n')) {
        fprintf(stderr, "jq: command is empty, too long, or has a newline\n");
        return 1;
    }

    Job j;
    memset(&j, 0, sizeof j);
    snprintf(j.command, sizeof j.command, "%s", command);
    j.priority = 1;
    snprintf(j.state, sizeof j.state, "%s", STATE_PENDING);
    j.created = time(NULL);

    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--priority") == 0 && i + 1 < argc) {
            j.priority = prio_parse(argv[++i]);
            if (j.priority < 0) {
                fprintf(stderr, "jq: priority must be high, medium or low\n");
                return 1;
            }
        } else if (strcmp(argv[i], "--retries") == 0 && i + 1 < argc) {
            if (parse_nonneg(argv[++i], &j.retries) != 0) {
                fprintf(stderr, "jq: --retries needs a number like 3\n");
                return 1;
            }
        } else if (strcmp(argv[i], "--timeout") == 0 && i + 1 < argc) {
            if (parse_nonneg(argv[++i], &j.timeout) != 0) {
                fprintf(stderr, "jq: --timeout needs a number of seconds\n");
                return 1;
            }
        } else if (strcmp(argv[i], "--after") == 0 && i + 1 < argc) {
            j.after = parse_id(argv[++i]);
            if (j.after < 0) {
                fprintf(stderr, "jq: --after needs a job id\n");
                return 1;
            }
        } else {
            fprintf(stderr, "jq: unknown or incomplete option '%s'\n", argv[i]);
            return 1;
        }
    }

    if (job_init() != 0)
        return 1;
    if (j.after > 0) {
        Job d;
        if (job_load(j.after, &d) != 0) {
            fprintf(stderr, "jq: job %d (given to --after) does not exist\n", j.after);
            return 1;
        }
    }
    j.id = job_next_id();
    if (j.id < 0) {
        fprintf(stderr, "jq: cannot read the queue folder\n");
        return 1;
    }
    if (job_save(&j) != 0)
        return 1;

    printf("Added job %d: %s (priority %s)\n", j.id, j.command, prio_name(j.priority));
    return 0;
}

static int cmd_list(void)
{
    if (job_init() != 0)
        return 1;

    int n;
    int *ids = job_all_ids(&n);
    if (!ids) {
        fprintf(stderr, "jq: cannot read the queue folder\n");
        return 1;
    }
    if (n == 0) {
        puts("No jobs in the queue.");
        free(ids);
        return 0;
    }

    printf("%-4s %-9s %-10s %-4s %-8s %-8s %-6s %s\n",
           "ID", "PRIORITY", "STATE", "TRY", "RETRIES", "TIMEOUT", "AFTER", "COMMAND");
    for (int i = 0; i < n; i++) {
        Job j;
        if (job_load(ids[i], &j) != 0)
            continue;
        printf("%-4d %-9s %-10s %-4d %-8d %-8d %-6d %s\n",
               j.id, prio_name(j.priority), j.state, j.attempts,
               j.retries, j.timeout, j.after, j.command);
    }
    free(ids);
    return 0;
}

static int cmd_status(void)
{
    if (job_init() != 0)
        return 1;
    int n, pend = 0, run = 0, done = 0, fail = 0, canc = 0;
    int *ids = job_all_ids(&n);
    if (!ids) {
        fprintf(stderr, "jq: cannot read the queue folder\n");
        return 1;
    }
    for (int i = 0; i < n; i++) {
        Job j;
        if (job_load(ids[i], &j) != 0)
            continue;
        if      (strcmp(j.state, STATE_PENDING)   == 0) pend++;
        else if (strcmp(j.state, STATE_RUNNING)   == 0) run++;
        else if (strcmp(j.state, STATE_DONE)      == 0) done++;
        else if (strcmp(j.state, STATE_FAILED)    == 0) fail++;
        else if (strcmp(j.state, STATE_CANCELLED) == 0) canc++;
    }
    free(ids);
    printf("pending %d | running %d | done %d | failed %d | cancelled %d | total %d\n",
           pend, run, done, fail, canc, n);
    return 0;
}

static int cmd_cancel(int argc, char **argv)
{
    if (argc < 3) {
        usage();
        return 1;
    }
    int id = parse_id(argv[2]);
    if (id < 0) {
        fprintf(stderr, "jq: job id must be a positive number\n");
        return 1;
    }
    if (job_init() != 0)
        return 1;
    Job j;
    if (job_load(id, &j) != 0) {
        fprintf(stderr, "jq: job %d not found\n", id);
        return 1;
    }
    if (strcmp(j.state, STATE_PENDING) != 0) {
        fprintf(stderr, "jq: job %d is %s; only pending jobs can be cancelled\n", id, j.state);
        return 1;
    }
    snprintf(j.state, sizeof j.state, "%s", STATE_CANCELLED);
    if (job_save(&j) != 0)
        return 1;
    printf("Cancelled job %d\n", id);
    return 0;
}

static int cmd_run(int argc, char **argv)
{
    if (argc < 3) {
        usage();
        return 1;
    }
    int id = parse_id(argv[2]);
    if (id < 0) {
        fprintf(stderr, "jq: job id must be a positive number\n");
        return 1;
    }
    if (job_init() != 0)
        return 1;

    Job j;
    if (job_load(id, &j) != 0) {
        fprintf(stderr, "jq: job %d not found\n", id);
        return 1;
    }
    printf("Running job %d: %s\n", j.id, j.command);
    int code = run_job(&j);
    if (code < 0)
        return 1;
    printf("Job %d finished with exit code %d (%s)\n", j.id, code, j.state);
    printf("Log: %s/job_%d.log\n", job_logs_dir(), j.id);
    return code == 0 ? 0 : 1;
}

static int cmd_start(int argc, char **argv)
{
    int max = 3;
    double maxload = 0;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--max") == 0 && i + 1 < argc) {
            if (parse_nonneg(argv[++i], &max) != 0 || max < 1) {
                fprintf(stderr, "jq: --max needs a number of at least 1\n");
                return 1;
            }
        } else if (strcmp(argv[i], "--maxload") == 0 && i + 1 < argc) {
            char *end;
            maxload = strtod(argv[++i], &end);
            if (*end != '\0' || maxload < 0) {
                fprintf(stderr, "jq: --maxload needs a number like 2.5\n");
                return 1;
            }
        } else {
            fprintf(stderr, "jq: unknown or incomplete option '%s'\n", argv[i]);
            return 1;
        }
    }
    if (job_init() != 0)
        return 1;
    return scheduler_run(max, maxload);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        usage();
        return 1;
    }
    if (strcmp(argv[1], "add") == 0)    return cmd_add(argc, argv);
    if (strcmp(argv[1], "list") == 0)   return cmd_list();
    if (strcmp(argv[1], "status") == 0) return cmd_status();
    if (strcmp(argv[1], "cancel") == 0) return cmd_cancel(argc, argv);
    if (strcmp(argv[1], "run") == 0)    return cmd_run(argc, argv);
    if (strcmp(argv[1], "start") == 0)  return cmd_start(argc, argv);
    if (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0) {
        usage();
        return 0;
    }
    fprintf(stderr, "jq: unknown command '%s'\n", argv[1]);
    usage();
    return 1;
}
