/* ============================================================
 * myshell — a tiny command shell (Project 20)
 *
 * Reads a line, splits it into words, runs built-ins in the
 * shell itself, and fork/execs everything else.
 *
 * Build:  gcc -Wall -Wextra -std=c11 -O2 -o myshell myshell.c
 * Run:    ./myshell
 * ============================================================ */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/types.h>

#define LINE_MAX 256
#define ARG_MAX  64

/* Reap any background children that have already exited so they
 * never turn into zombies. Called once per prompt. */
static void reap_background(void) {
    int status;
    while (waitpid(-1, &status, WNOHANG) > 0)
        ;
}

int main(void) {
    char line[LINE_MAX];

    for (;;) {
        char cwd[4096];
        if (getcwd(cwd, sizeof cwd) == NULL) {
            strcpy(cwd, "?");
        }

        reap_background();
        printf("%s myshell> ", cwd);
        fflush(stdout);

        if (fgets(line, sizeof line, stdin) == NULL)
            break;                      /* EOF (Ctrl+D): leave the shell */

        line[strcspn(line, "\n")] = 0;  /* drop the trailing newline    */
        if (line[0] == '\0')           /* empty line                   */
            continue;

        /* split into words on single spaces */
        char *args[ARG_MAX + 1];
        int argc = 0;
        char *tok = strtok(line, " ");
        while (tok != NULL) {
            if (argc >= ARG_MAX) {
                fprintf(stderr, "myshell: too many arguments\n");
                tok = NULL;
                argc = -1;
                break;
            }
            args[argc++] = tok;
            tok = strtok(NULL, " ");
        }
        if (argc <= 0)
            continue;
        args[argc] = NULL;

        /* trailing '&' runs the command in the background */
        int background = 0;
        if (argc > 0 && strcmp(args[argc - 1], "&") == 0) {
            background = 1;
            args[--argc] = NULL;
            if (argc == 0)
                continue;
        }

        /* built-ins */
        if (strcmp(args[0], "exit") == 0)
            break;

        if (strcmp(args[0], "cd") == 0) {
            const char *target = (argc >= 2) ? args[1] : getenv("HOME");
            if (chdir(target) != 0)
                perror("cd");
            continue;
        }

        /* external programs: fork + exec */
        pid_t pid = fork();
        if (pid < 0) {
            perror("fork");
            continue;
        }
        if (pid == 0) {
            execvp(args[0], args);
            /* only reached if execvp failed */
            fprintf(stderr, "command not found: %s\n", args[0]);
            exit(1);
        }

        if (background)
            printf("[background pid %d]\n", pid);
        else
            waitpid(pid, NULL, 0);
    }

    return 0;
}
