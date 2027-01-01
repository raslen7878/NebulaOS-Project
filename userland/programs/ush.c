/* ush: a small shell running in ring 3 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAXARGS 16

extern char **environ;

#define MAXSTAGES 4

typedef struct {
    char *argv[MAXARGS];
    int argc;
    char *in, *out;
    int append;
} stage_t;

/* Splits the line into pipeline stages; words go into buf. Returns the number
 * of stages, 0 for an empty line, -1 on a syntax error. */
static int parse(const char *line, char *buf, stage_t *st)
{
    int n = 0, redirect = 0;       /* '<' or '>' waiting for its file name */

    memset(st, 0, sizeof(*st) * MAXSTAGES);
    while (*line) {
        if (*line == ' ') {
            line++;
        } else if (*line == '|') {
            if (redirect || !st[n].argc || n == MAXSTAGES - 1)
                return -1;
            n++;
            line++;
        } else if (*line == '<' || *line == '>') {
            if (redirect)
                return -1;
            redirect = *line++;
            if (redirect == '>') {
                st[n].append = *line == '>';
                line += st[n].append;
            }
        } else {
            char *word = buf;
            while (*line && !strchr(" |<>", *line))
                *buf++ = *line++;
            *buf++ = '\0';
            if (redirect == '<')
                st[n].in = word;
            else if (redirect == '>')
                st[n].out = word;
            else if (st[n].argc < MAXARGS - 1)
                st[n].argv[st[n].argc++] = word;
            else
                return -1;
            redirect = 0;
        }
    }
    if (redirect || (!st[n].argc && (n || st[n].in || st[n].out)))
        return -1;
    return st[n].argc ? n + 1 : 0;
}

/* in the child: point fd `to` at a file */
static void redirect_to(const char *path, int flags, int to)
{
    int fd = open_flags(path, flags);

    if (fd < 0 || dup2(fd, to) < 0) {
        printf("ush: cannot open %s\n", path);
        exit(1);
    }
    close(fd);
}

static void child(stage_t *s)
{
    char path[128];

    if (s->in)
        redirect_to(s->in, O_RDONLY, 0);
    if (s->out)
        redirect_to(s->out, O_WRONLY | O_CREAT | (s->append ? O_APPEND : O_TRUNC), 1);
    snprintf(path, sizeof(path), s->argv[0][0] == '/' ? "%s" : "/bin/%s", s->argv[0]);
    execve(path, s->argv, environ);
    dup2(2, 1);                     /* say it on the screen, not in the file */
    printf("ush: %s: command not found\n", s->argv[0]);
    exit(127);
}

static void run(stage_t *st, int n)
{
    int pids[MAXSTAGES], fds[2], in = -1, i, status;

    for (i = 0; i < n; i++) {
        int last = i == n - 1;

        if (!last && pipe(fds) < 0) {
            puts("ush: cannot create a pipe");
            break;
        }
        pids[i] = fork();
        if (pids[i] == 0) {
            if (in >= 0) {
                dup2(in, 0);
                close(in);
            }
            if (!last) {
                dup2(fds[1], 1);
                close(fds[0]);
                close(fds[1]);
            }
            child(&st[i]);
        }
        /* the shell keeps no write end, so readers can see the end */
        if (in >= 0)
            close(in);
        in = -1;
        if (!last) {
            close(fds[1]);
            in = fds[0];
        }
        if (pids[i] < 0) {
            puts("ush: cannot start a new process");
            break;
        }
    }
    if (in >= 0)
        close(in);
    n = i;
    for (i = 0; i < n; i++)
        if (waitpid(pids[i], &status, 0) == pids[i] && i == n - 1 &&
            status && status != 127)
            printf("[exit status %d]\n", status);
}

int main(void)
{
    static stage_t st[MAXSTAGES];
    static char words[256];
    char line[128], cwd[112], **argv;
    int argc, n;

    puts("ush: type 'help' for help, 'exit' to leave");
    for (;;) {
        printf("ush:%s$ ", getcwd(cwd, sizeof(cwd)) ? cwd : "?");
        if (!readline(line, sizeof(line)))
            break;
        n = parse(line, words, st);
        if (n < 0)
            puts("ush: syntax error");
        if (n <= 0)
            continue;
        argv = st[0].argv;
        argc = st[0].argc;
        if (n > 1 || st[0].in || st[0].out) {
            run(st, n);             /* built-ins work only on their own */
            continue;
        }
        if (!strcmp(argv[0], "exit"))
            return argc > 1 ? atoi(argv[1]) : 0;
        if (!strcmp(argv[0], "cd")) {
            const char *to = argc > 1 ? argv[1] : "/home";
            if (chdir(to) < 0)
                printf("cd: cannot enter %s\n", to);
        } else if (!strcmp(argv[0], "pwd")) {
            puts(cwd);
        } else if (!strcmp(argv[0], "help")) {
            puts("built in: cd pwd help exit\nprograms from /bin: uls ucat echo uwc ask ...\nalso: cmd | cmd, > file, >> file, < file");
        } else {
            run(st, 1);
        }
    }
    return 0;
}
