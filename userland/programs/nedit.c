/* nedit: a small text editor. Usage: nedit [file] */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <gui.h>

static char text[GUI_AREA_MAX];
static int win, path_box, area, status;

static void say(const char *message)
{
    gui_set_text(win, status, message);
    printf("nedit: %s\n", message);
}

/* a file that does not fit, or is not text, is refused: saving a cut copy
 * of it would destroy the original */
static int load(const char *path)
{
    static char data[GUI_AREA_MAX];
    int fd = open(path), n = 0, got = 0;

    if (fd < 0) {
        say("Cannot open that file");
        return 0;
    }
    while (n < GUI_AREA_MAX && (got = read(fd, data + n, GUI_AREA_MAX - n)) > 0)
        n += got;
    close(fd);
    if (got < 0 || n >= GUI_AREA_MAX) {
        say(got < 0 ? "Read error" : "File too big (32 KB at most)");
        return 0;
    }
    data[n] = 0;
    if ((int)strlen(data) != n) {
        say("Not a text file");
        return 0;
    }
    if (gui_set_text(win, area, data) < 0) {
        say("Cannot show that file");
        return 0;
    }
    say("Opened");
    return 1;
}

/* written next to the file first, so a failed save keeps the old one */
static int save(const char *path)
{
    static char temp[GUI_TEXT_MAX + 8];
    struct stat st;
    int length = gui_get_text(win, area, text, sizeof(text));
    int fd, n, got, size = (int)strlen(path);

    if (length < 0 || !size) {
        say("Type a file name first");
        return 0;
    }
    if (stat(path, &st) == 0 && st.is_dir) {
        say("That is a folder");
        return 0;
    }
    memcpy(temp, path, size);
    memcpy(temp + size, ".new", 5);
    fd = open_flags(temp, O_WRONLY | O_CREAT | O_TRUNC);
    if (fd < 0) {
        say("Cannot save there (use /home or /tmp)");
        return 0;
    }
    for (n = 0; n < length; n += got)
        if ((got = write(fd, text + n, length - n)) <= 0)
            break;
    close(fd);
    if (n != length) {
        unlink(temp);
        say("Save failed: is the disk full?");
        return 0;
    }
    unlink(path);                       /* may not exist yet */
    if (rename(temp, path) < 0) {
        say("Save failed: the text is in the .new file");
        return 0;
    }
    printf("nedit: %d bytes\n", length);
    say("Saved");
    return 1;
}

int main(int argc, char **argv)
{
    char path[GUI_TEXT_MAX];
    int file, event, changed = 0, asked = 0;

    win = gui_window("Editor", 560, 420);
    if (win < 0)
        return 1;
    file = gui_menu(win, "File|New|Open|Save|-|Quit");
    path_box = gui_input(win, 16, 76, 528, 30);
    area = gui_textarea(win, 16, 116, 528, 264);
    status = gui_label(win, "", 16, 392);
    if (file < 0 || path_box < 0 || area < 0 || status < 0) {
        printf("nedit: cannot build the window\n");
        return 1;
    }
    gui_set_text(win, path_box, argc > 1 ? argv[1] : "/home/note.txt");
    if (argc > 1)
        load(argv[1]);

    while ((event = gui_wait(win)) > 0) {
        int discard = event == GUI_ITEM(file, 0) || event == GUI_ITEM(file, 1) ||
                      event == GUI_ITEM(file, 4);
        if (event == area) {
            changed = 1;
            asked = 0;
            continue;
        }
        if (discard && changed && asked != event) {
            asked = event;              /* the same choice again confirms */
            say("Not saved! Choose it again to discard");
            continue;
        }
        asked = 0;
        gui_get_text(win, path_box, path, sizeof(path));
        if (event == GUI_ITEM(file, 0)) {
            gui_set_text(win, area, "");
            changed = 0;
            say("New file");
        } else if (event == GUI_ITEM(file, 1)) {
            if (load(path))
                changed = 0;
        } else if (event == GUI_ITEM(file, 2)) {
            if (save(path))
                changed = 0;
        } else if (event == GUI_ITEM(file, 4)) {
            break;
        }
    }
    gui_close(win);
    return 0;
}
