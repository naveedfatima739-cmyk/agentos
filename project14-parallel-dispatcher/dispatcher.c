/* ============================================================
 * dispatcher — parallel job dispatcher (Project 14)
 *
 * Starts N worker processes, each simulating a job with a random
 * 1–3 second sleep, then waits for all of them and reports.
 *
 * Build:  gcc -Wall -Wextra -std=c11 -O2 -o dispatcher dispatcher.c
 * Run:    ./dispatcher 3
 *         ./dispatcher 6
 * ============================================================ */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/types.h>
#include <time.h>

int main(int argc, char *argv[]) {
    if (argc != 2) {
        fprintf(stderr, "usage: %s <job-count>\n", argv[0]);
        return 1;
    }

    int n = atoi(argv[1]);
    if (n <= 0) {
        fprintf(stderr, "dispatcher: job count must be a positive number\n");
        return 1;
    }

    srand((unsigned int)(time(NULL) ^ getpid()));
    time_t started = time(NULL);

    /* parent keeps looping so every child starts before any wait */
    int spawned = 0;
    for (int i = 1; i <= n; i++) {
        pid_t pid = fork();
        if (pid < 0) {
            perror("fork");
            break;
        }
        if (pid == 0) {
            /* in the child: do the job, report, exit with the job number */
            printf("Job %d started, pid %d\n", i, getpid());
            sleep((unsigned int)(rand() % 3 + 1));
            exit(i);
        }
        spawned++;
    }

    if (spawned == 0) {
        fprintf(stderr, "dispatcher: no jobs could be started\n");
        return 1;
    }

    /* collect results: wait() returns children in *completion* order */
    for (int i = 0; i < spawned; i++) {
        int status;
        pid_t pid = wait(&status);
        if (WIFEXITED(status))
            printf("Child pid %d exited with code %d\n", pid, WEXITSTATUS(status));
        else
            printf("Child pid %d terminated abnormally\n", pid);
    }

    printf("All jobs complete (ran %d job(s) in %ld s)\n",
           spawned, (long)(time(NULL) - started));
    return 0;
}
