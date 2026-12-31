/* fstest: checks the file syscalls; run it, reboot, run it again. */
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define KEEP "/home/persist.txt"
static int bad;
static void check(const char *what, int ok)
{
    printf("fstest: %s %s\n", ok ? "ok  " : "FAIL", what);
    bad += !ok;
}

static int write_all(int fd, const char *data, int length)
{
    int n, got;
    for (n = 0; n < length; n += got)
        if ((got = write(fd, data + n, length - n)) <= 0)
            break;
    return n;
}

int main(void)
{
    static char big[6000], back[6000];
    struct stat st;
    struct dirent e;
    int fd, i, seen = 0;

    for (i = 0; i < 6000; i++) big[i] = (char)('a' + i % 26);

    fd = open(KEEP);
    if (fd >= 0) {
        int n = 0, got;
        while (n < 6000 && (got = read(fd, back + n, 6000 - n)) > 0) n += got;
        close(fd);
        check("PERSISTED file from an earlier boot", n == 6000 && !memcmp(back, big, 6000));
    } else {
        printf("fstest: first run\n");
    }

    mkdir("/tmp/fsd");
    fd = open_flags("/tmp/fsd/a.txt", O_WRONLY | O_CREAT | O_TRUNC);
    check("create", fd >= 0);
    check("write 6000 bytes", write_all(fd, big, 6000) == 6000);
    close(fd);
    check("stat size", stat("/tmp/fsd/a.txt", &st) == 0 && st.size == 6000 && !st.is_dir);
    for (i = 0; readdir("/tmp/fsd", i, &e) == 1; i++)
        seen |= !strcmp(e.name, "a.txt");
    check("readdir", seen);
    check("rmdir of a non-empty folder refused", rmdir("/tmp/fsd") < 0);
    check("rename", rename("/tmp/fsd/a.txt", "/tmp/fsd/b.txt") == 0);
    check("unlink", unlink("/tmp/fsd/b.txt") == 0);
    check("rmdir", rmdir("/tmp/fsd") == 0);
    check("write outside /home refused", open_flags("/bin/x", O_WRONLY | O_CREAT) < 0);
    check("dot-dot refused", unlink("/tmp/../bin/hello") < 0);

    fd = open_flags(KEEP, O_WRONLY | O_CREAT | O_TRUNC);
    check("saved " KEEP, fd >= 0 && write_all(fd, big, 6000) == 6000);
    close(fd);
    printf("fstest: done, %d failed\n", bad);
    return bad != 0;
}
