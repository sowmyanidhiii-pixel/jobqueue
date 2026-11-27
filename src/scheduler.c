#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "job.h"
#include "scheduler.h"

#define RETRY_DELAY 2     /* seconds before a failed job is retried */
#define KILL_GRACE  2     /* seconds between SIGTERM and SIGKILL */
#define MAX_WORKERS 64

typedef struct {
    pid_t  pid;
    int    job_id;
    time_t started;
    time_t term_sent;
    int    timed_out;
    int    timeout;
} Worker;

static Worker workers[MAX_WORKERS];
static int nworkers = 0;
static volatile sig_atomic_t stop_flag = 0;

static void on_signal(int sig)
{
    (void)sig;
    stop_flag = 1;              /* only set a flag; the main loop does the work */
}

static void say(const char *fmt, ...)
{
    char ts[16];
    time_t t = time(NULL);
    struct tm tmv;
    localtime_r(&t, &tmv);
    strftime(ts, sizeof ts, "%H:%M:%S", &tmv);
    printf("[%s] ", ts);

    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    putchar('\n');
    fflush(stdout);
}

static void log_line(int id, const char *msg)
{
    char path[700];
    snprintf(path, sizeof path, "%s/job_%d.log", job_logs_dir(), id);
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    fprintf(f, "[jq] %s\n", msg);
    fclose(f);
}

static double load1(void)
{
    double v = 0;
    FILE *f = fopen("/proc/loadavg", "r");
    if (f) {
        if (fscanf(f, "%lf", &v) != 1)
            v = 0;
        fclose(f);
    }
    return v;
}

static void set_state(Job *j, const char *state)
{
    snprintf(j->state, sizeof j->state, "%s", state);
}

/* Highest-priority pending job that is allowed to start now (lowest id wins ties). */
static int pick_job(Job *best, time_t now)
{
    int n, found = 0;
    int *ids = job_all_ids(&n);
    if (!ids)
        return 0;

    for (int i = 0; i < n; i++) {
        Job j;
        if (job_load(ids[i], &j) != 0 || strcmp(j.state, STATE_PENDING) != 0)
            continue;
        if (j.next_try > now)
            continue;

        if (j.after > 0) {
            Job d;
            if (job_load(j.after, &d) != 0 ||
                strcmp(d.state, STATE_FAILED) == 0 ||
                strcmp(d.state, STATE_CANCELLED) == 0) {
                set_state(&j, STATE_FAILED);
                job_save(&j);
                log_line(j.id, "not run: the job it depends on failed or is missing");
                say("Job %d FAILED (dependency %d failed or missing)", j.id, j.after);
                continue;
            }
            if (strcmp(d.state, STATE_DONE) != 0)
                continue;               /* dependency still pending or running */
        }
        if (!found || j.priority > best->priority) {
            *best = j;
            found = 1;
        }
    }
    free(ids);
    return found;
}

static int count_pending(void)
{
    int n, count = 0;
    int *ids = job_all_ids(&n);
    if (!ids)
        return 0;
    for (int i = 0; i < n; i++) {
        Job j;
        if (job_load(ids[i], &j) == 0 && strcmp(j.state, STATE_PENDING) == 0)
            count++;
    }
    free(ids);
    return count;
}

/* A manager that crashed may have left jobs marked running. */
static void reset_stale(void)
{
    int n;
    int *ids = job_all_ids(&n);
    if (!ids)
        return;
    for (int i = 0; i < n; i++) {
        Job j;
        if (job_load(ids[i], &j) == 0 && strcmp(j.state, STATE_RUNNING) == 0) {
            set_state(&j, STATE_PENDING);
            job_save(&j);
        }
    }
    free(ids);
}

static int start_job(Job *j)
{
    char msg[64];
    j->attempts++;
    set_state(j, STATE_RUNNING);
    job_save(j);
    snprintf(msg, sizeof msg, "attempt %d started", j->attempts);
    log_line(j->id, msg);

    char logpath[700];
    snprintf(logpath, sizeof logpath, "%s/job_%d.log", job_logs_dir(), j->id);

    pid_t pid = fork();
    if (pid < 0) {
        perror("jq: fork failed");
        j->attempts--;
        set_state(j, STATE_PENDING);
        j->next_try = time(NULL) + RETRY_DELAY;
        job_save(j);
        return -1;
    }
    if (pid == 0) {
        setpgid(0, 0);              /* own process group, so a timeout can kill everything */
        int fd = open(logpath, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd < 0)
            _exit(126);
        dup2(fd, STDOUT_FILENO);
        dup2(fd, STDERR_FILENO);
        close(fd);
        execl("/bin/sh", "sh", "-c", j->command, (char *)NULL);
        _exit(127);
    }
    setpgid(pid, pid);              /* set it from the parent too, to avoid a race */

    workers[nworkers].pid = pid;
    workers[nworkers].job_id = j->id;
    workers[nworkers].started = time(NULL);
    workers[nworkers].term_sent = 0;
    workers[nworkers].timed_out = 0;
    workers[nworkers].timeout = j->timeout;
    nworkers++;

    say("Started job %d (attempt %d, priority %s): %s",
        j->id, j->attempts, prio_name(j->priority), j->command);
    return 0;
}

static void finish_worker(int idx, int status)
{
    Worker w = workers[idx];
    workers[idx] = workers[--nworkers];

    Job j;
    if (job_load(w.job_id, &j) != 0)
        return;

    int code;
    if (WIFEXITED(status))
        code = WEXITSTATUS(status);
    else if (WIFSIGNALED(status))
        code = 128 + WTERMSIG(status);
    else
        code = 1;

    char msg[96];
    if (code == 0 && !w.timed_out) {
        set_state(&j, STATE_DONE);
        log_line(j.id, "finished OK");
        say("Job %d done", j.id);
    } else {
        if (w.timed_out)
            snprintf(msg, sizeof msg, "timed out after %d s and was killed", w.timeout);
        else
            snprintf(msg, sizeof msg, "exit code %d", code);
        log_line(j.id, msg);

        if (j.attempts <= j.retries) {
            set_state(&j, STATE_PENDING);
            j.next_try = time(NULL) + RETRY_DELAY;
            say("Job %d failed (%s), retry %d of %d in %d s",
                j.id, msg, j.attempts, j.retries, RETRY_DELAY);
        } else {
            set_state(&j, STATE_FAILED);
            say("Job %d FAILED (%s)", j.id, msg);
        }
    }
    job_save(&j);
}

/* Collect every finished child without blocking, so no zombies are left. */
static void reap(void)
{
    int status;
    pid_t pid;
    while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
        for (int i = 0; i < nworkers; i++) {
            if (workers[i].pid == pid) {
                finish_worker(i, status);
                break;
            }
        }
    }
}

static void check_timeouts(time_t now)
{
    for (int i = 0; i < nworkers; i++) {
        Worker *w = &workers[i];
        if (w->timeout > 0 && !w->timed_out && now - w->started >= w->timeout) {
            kill(-w->pid, SIGTERM);
            w->timed_out = 1;
            w->term_sent = now;
            say("Job %d exceeded %d s, sending SIGTERM", w->job_id, w->timeout);
        } else if (w->timed_out && now - w->term_sent >= KILL_GRACE) {
            kill(-w->pid, SIGKILL);
            w->term_sent = now;
        }
    }
}

static void shutdown_workers(void)
{
    for (int i = 0; i < nworkers; i++)
        kill(-workers[i].pid, SIGTERM);

    struct timespec ts = { KILL_GRACE, 0 };
    nanosleep(&ts, NULL);

    for (int i = 0; i < nworkers; i++)
        kill(-workers[i].pid, SIGKILL);

    for (int i = 0; i < nworkers; i++) {
        int st;
        waitpid(workers[i].pid, &st, 0);
        Job j;
        if (job_load(workers[i].job_id, &j) == 0) {
            set_state(&j, STATE_PENDING);       /* put it back in the queue */
            if (j.attempts > 0)
                j.attempts--;
            job_save(&j);
            log_line(j.id, "interrupted by manager shutdown");
        }
    }
    nworkers = 0;
}

int scheduler_run(int max_parallel, double max_load)
{
    if (max_parallel < 1)
        max_parallel = 1;
    if (max_parallel > MAX_WORKERS)
        max_parallel = MAX_WORKERS;

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    reset_stale();
    say("Manager started (max %d parallel%s)", max_parallel,
        max_load > 0 ? ", load limit on" : "");

    int was_throttled = 0;
    while (!stop_flag) {
        time_t now = time(NULL);
        reap();
        check_timeouts(now);

        int throttled = (max_load > 0 && load1() > max_load);
        if (throttled && !was_throttled)
            say("System load above %.2f, pausing new jobs", max_load);
        if (!throttled && was_throttled)
            say("Load is back to normal, resuming");
        was_throttled = throttled;

        while (!throttled && nworkers < max_parallel && !stop_flag) {
            Job j;
            if (!pick_job(&j, now))
                break;
            start_job(&j);
        }

        if (nworkers == 0 && count_pending() == 0)
            break;

        struct timespec ts = { 0, 100000000L };     /* 100 ms */
        nanosleep(&ts, NULL);
    }

    if (stop_flag) {
        say("Signal received, stopping running jobs...");
        shutdown_workers();
        return 130;
    }
    say("All jobs finished.");
    return 0;
}
