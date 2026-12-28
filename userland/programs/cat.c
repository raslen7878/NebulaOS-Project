#include <stdio.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    char buf[512];
    int i, fd, n, rc = 0;

    for (i = 1; i < argc; i++) {
        fd = open(argv[i]);
        if (fd < 0) {
            printf("cat: cannot open %s\n", argv[i]);
            rc = 1;
            continue;
        }
        while ((n = read(fd, buf, sizeof(buf))) > 0)
            write(1, buf, (size_t)n);
        close(fd);
    }
    return rc;
}
