#include <stdio.h>
#include <unistd.h>

static int list(const char *path)
{
    struct stat st;
    struct dirent e;
    int r = 0;
    unsigned i;

    if (stat(path, &st) < 0) {
        printf("uls: cannot open %s\n", path);
        return 1;
    }
    if (!st.is_dir) {
        printf("%8u  %s\n", st.size, path);
        return 0;
    }
    for (i = 0; (r = readdir(path, i, &e)) == 1; i++) {
        if (e.is_dir)
            printf("   <dir>  %s/\n", e.name);
        else
            printf("%8u  %s\n", e.size, e.name);
    }
    return r < 0;
}

int main(int argc, char **argv)
{
    int i, rc = 0;

    if (argc < 2)
        return list(".");
    for (i = 1; i < argc; i++)
        rc |= list(argv[i]);
    return rc;
}
