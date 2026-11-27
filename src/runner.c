#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "runner.h"

int run_job(Job *j)
{
    char logpath[700];
    snprintf(logpath, sizeof logpath, "%s/job_%d.log", job_logs_dir(), j->id);

    j->attempts++;
    snprintf(j->state, sizeof j->state, "%s", STATE_RUNNING);
    job_save(j);

    pid_t pid = fork();
    if (pid < 0) {
        perror("jq: fork failed");
        snprintf(j->state, sizeof j->state, "%s", STATE_FAILED);
        job_save(j);
        return -1;
    }

    if (pid == 0) {
        /* child: send stdout and stderr to the log file, then run the command */
        int fd = open(logpath, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd < 0)
            _exit(126);
        dup2(fd, STDOUT_FILENO);
        dup2(fd, STDERR_FILENO);
        close(fd);

        execl("/bin/sh", "sh", "-c", j->command, (char *)NULL);
        _exit(127);                 /* exec failed */
    }

    /* parent: wait for the child and read how it ended */
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            perror("jq: waitpid failed");
            return -1;
        }
    }

    int code;
    if (WIFEXITED(status))
        code = WEXITSTATUS(status);
    else if (WIFSIGNALED(status))
        code = 128 + WTERMSIG(status);
    else
        code = 1;

    snprintf(j->state, sizeof j->state, "%s", code == 0 ? STATE_DONE : STATE_FAILED);
    job_save(j);
    return code;
}
