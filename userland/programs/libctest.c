#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails;
static void check(int ok, const char *name)
{
    printf("%-4s %s\n", ok ? "ok" : "FAIL", name);
    if (!ok) fails++;
}

int main(int argc, char **argv)
{
    char s[64];
    char *a, *b, *big;
    int i, pid, st = -1;

    printf("libctest: argc=%d argv0=%s pid=%d\n", argc, argv[0], getpid());

    snprintf(s, sizeof(s), "%d|%u|%x|%05d|%-4s|%c|%%", -42, 7u, 0xbeefu, -42, "ab", 'Z');
    check(!strcmp(s, "-42|7|beef|-0042|ab  |Z|%"), "printf formats");
    check(snprintf(s, 4, "abcdef") == 6 && !strcmp(s, "abc"), "snprintf truncation");

    a = malloc(100);
    b = malloc(5000);
    check(a && b && a != b, "malloc");
    memset(a, 'a', 100);
    memset(b, 'b', 5000);
    a = realloc(a, 9000);
    for (i = 0; a && i < 100 && a[i] == 'a'; i++) ;
    check(i == 100, "realloc keeps data");
    free(a);
    free(b);
    big = malloc(1024 * 1024);
    check(big != NULL, "malloc 1 MB");
    if (big) { memset(big, 1, 1024 * 1024); check(big[1024 * 1024 - 1] == 1, "heap writable"); }
    check(malloc(64u * 1024 * 1024) == NULL, "huge malloc fails cleanly");

    pid = fork();
    if (pid == 0) {
        exit(big && big[0] == 1 ? 7 : 1);       /* child sees a copy of the heap */
    }
    check(pid > 0 && waitpid(pid, &st, 0) == pid, "fork + waitpid");
    free(big);

    printf("libctest: %d failure(s)\n", fails);
    return fails;
}
