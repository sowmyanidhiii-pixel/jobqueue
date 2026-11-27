#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "job.h"
#include "runner.h"
static void usage(void)
{
    puts("Usage:");
    puts("  jq add \"<command>\" [--priority high|medium|low] [--retries N] [--timeout SECONDS]");
    puts("  jq list");
    puts("  jq run <id>");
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
    j.priority = 1;                          /* default: medium */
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
        } else {
            fprintf(stderr, "jq: unknown or incomplete option '%s'\n", argv[i]);
            return 1;
        }
    }

    if (job_init() != 0)
        return 1;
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

    printf("%-4s %-9s %-9s %-8s %-8s %s\n",
           "ID", "PRIORITY", "STATE", "RETRIES", "TIMEOUT", "COMMAND");
    for (int i = 0; i < n; i++) {
        Job j;
        if (job_load(ids[i], &j) != 0)
            continue;
        printf("%-4d %-9s %-9s %-8d %-8d %s\n",
               j.id, prio_name(j.priority), j.state, j.retries, j.timeout, j.command);
    }
    free(ids);
    return 0;
}

static int cmd_run(int argc, char **argv)
{
    if (argc < 3) {
        usage();
        return 1;
    }
    char *end;
    long id = strtol(argv[2], &end, 10);
    if (*argv[2] == '\0' || *end != '\0' || id <= 0) {
        fprintf(stderr, "jq: job id must be a positive number\n");
        return 1;
    }
    if (job_init() != 0)
        return 1;

    Job j;
    if (job_load((int)id, &j) != 0) {
        fprintf(stderr, "jq: job %ld not found\n", id);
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

int main(int argc, char **argv)
{
    if (argc < 2) {
        usage();
        return 1;
    }
    if (strcmp(argv[1], "add") == 0)
        return cmd_add(argc, argv);
    if (strcmp(argv[1], "list") == 0)
        return cmd_list();
    if (strcmp(argv[1], "run") == 0)
        return cmd_run(argc, argv);
    if (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0) {
        usage();
        return 0;
    }
    fprintf(stderr, "jq: unknown command '%s'\n", argv[1]);
    usage();
    return 1;
}