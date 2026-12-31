/* ush: a small shell running in ring 3 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAXARGS 16

extern char **environ;

static int split(char *line, char **argv)
{
    int n = 0;

    while (*line && n < MAXARGS - 1) {
        while (*line == ' ')
            *line++ = '\0';
        if (!*line)
            break;
        argv[n++] = line;
        while (*line && *line != ' ')
            line++;
    }
    if (*line)
        *line = '\0';
    argv[n] = NULL;
    return n;
}

static void run(char **argv)
{
    char path[128];
    int pid, status = 0;

    if (argv[0][0] == '/')
        snprintf(path, sizeof(path), "%s", argv[0]);
    else
        snprintf(path, sizeof(path), "/bin/%s", argv[0]);

    pid = fork();
    if (pid == 0) {
        execve(path, argv, environ);
        printf("ush: %s: command not found\n", argv[0]);
        exit(127);
    }
    if (pid < 0) {
        puts("ush: cannot start a new process");
        return;
    }
    if (waitpid(pid, &status, 0) == pid && status && status != 127)
        printf("[exit status %d]\n", status);
}

int main(void)
{
    char line[128], cwd[112], *argv[MAXARGS];
    int argc;

    puts("ush: type 'help' for help, 'exit' to leave");
    for (;;) {
        printf("ush:%s$ ", getcwd(cwd, sizeof(cwd)) ? cwd : "?");
        if (!readline(line, sizeof(line)))
            break;
        argc = split(line, argv);
        if (!argc)
            continue;
        if (!strcmp(argv[0], "exit"))
            return argc > 1 ? atoi(argv[1]) : 0;
        if (!strcmp(argv[0], "cd")) {
            const char *to = argc > 1 ? argv[1] : "/home";
            if (chdir(to) < 0)
                printf("cd: cannot enter %s\n", to);
        } else if (!strcmp(argv[0], "pwd")) {
            puts(cwd);
        } else if (!strcmp(argv[0], "help")) {
            puts("built in: cd pwd help exit\nprograms from /bin: uls ucat ask fstest ...");
        } else {
            run(argv);
        }
    }
    return 0;
}
