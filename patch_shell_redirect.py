#!/usr/bin/env python3
"""Add `echo` and output redirection (> and >>) to the NebulaOS shell.

Run from the NebulaOS folder:   python3 patch_shell_redirect.py
Patches core/shell.c and drivers/vgacon.c (backups: *.bak). Nothing is written
unless every anchor is found exactly once.
"""
import shutil, sys

SHELL = sys.argv[1] if len(sys.argv) > 1 else 'core/shell.c'
VGA   = sys.argv[2] if len(sys.argv) > 2 else 'drivers/vgacon.c'

def read(p):
    return open(p, encoding='utf-8').read()

def replace_once(text, old, new, what):
    n = text.count(old)
    if n != 1:
        sys.exit(f'ABORT: anchor for "{what}" found {n} times (expected 1). Nothing was changed.')
    return text.replace(old, new)

# ------------------------------------------------------------------ vgacon.c
vga = read(VGA)
if 'vgacon_capture_begin' in vga:
    sys.exit('vgacon.c already patched.')

capture_code = '''/* ============================================================
   Output capture: while active, vgacon_putchar() stores characters in a
   buffer instead of drawing them (used by the shell for "cmd > file").
   ============================================================ */
static char *capture_buf = 0;
static int capture_size = 0;
static int capture_len = 0;

void vgacon_capture_begin(char *buf, int size)
{
    capture_buf = buf;
    capture_size = size;
    capture_len = 0;
    if (buf && size > 0)
        buf[0] = '\\0';
}

int vgacon_capture_end(void)
{
    int len = capture_len;
    capture_buf = 0;
    capture_size = 0;
    capture_len = 0;
    return len;
}

int vgacon_putchar(char c)
{'''
vga = replace_once(vga, 'int vgacon_putchar(char c)\n{', capture_code, 'vgacon_putchar definition')

vga = replace_once(
    vga,
    '''    unsigned short cell;

    if (serial_mirror_enabled && serial_is_ready()) {
        serial_putchar(c);
    }
''',
    '''    unsigned short cell;

    if (capture_buf) {
        if (capture_len < capture_size - 1) {
            capture_buf[capture_len++] = c;
            capture_buf[capture_len] = '\\0';
        }
        return c;
    }

    if (serial_mirror_enabled && serial_is_ready()) {
        serial_putchar(c);
    }
''',
    'serial mirror block in vgacon_putchar')

# ------------------------------------------------------------------ shell.c
sh = read(SHELL)
if 'shell_dispatch' in sh:
    sys.exit('shell.c already patched.')

sh = replace_once(
    sh,
    'static char g_current_dir[256] = "/";\n',
    '''static char g_current_dir[256] = "/";

/* output capture, implemented in drivers/vgacon.c */
extern void vgacon_capture_begin(char *buf, int size);
extern int vgacon_capture_end(void);
''',
    'g_current_dir declaration')

sh = replace_once(
    sh,
    'vgacon_print("help clear ls cd pwd cat mkdir touch write rm cp mv ping diskinfo diskls uptime schedtest\\n");',
    'vgacon_print("help clear ls cd pwd cat echo mkdir touch write rm cp mv ping diskinfo diskls uptime schedtest\\n");\n'
    '    vgacon_print("redirect output with:  command > file   or   command >> file\\n");',
    'help text')

redirect_code = '''/* --- redirection support: begin --- */
static char g_capture_buf[1024];
static char g_file_buf[2048];

static int cmd_echo(int argc, char **argv)
{
    int index;

    for (index = 1; index < argc; index++) {
        if (index > 1) vgacon_print(" ");
        vgacon_print(argv[index]);
    }
    vgacon_print("\\n");
    return 0;
}

static int shell_write_file(const char *path, const char *data, int append)
{
    int fd = fs_open(path);
    int old_length = 0;

    g_file_buf[0] = '\\0';
    if (fd < 0) {
        if (fs_create(path, "") < 0) return -1;
    } else if (append) {
        old_length = fs_read(fd, g_file_buf, sizeof(g_file_buf) / 2 - 1);
        if (old_length < 0) old_length = 0;
        g_file_buf[old_length] = '\\0';
    }
    shell_append(g_file_buf, sizeof(g_file_buf), data);
    return fs_write(path, g_file_buf);
}
/* --- redirection support: end --- */

static int shell_dispatch(shell_cmd_t *cmd)
{
    if (strcmp(cmd->cmd, "echo") == 0) return cmd_echo(cmd->argc, cmd->args);
'''
sh = replace_once(sh, 'int shell_execute(shell_cmd_t *cmd)\n{\n', redirect_code, 'shell_execute definition')

execute_code = '''int shell_execute(shell_cmd_t *cmd)
{
    int index;
    int append = 0;
    int result;
    const char *target = 0;
    char path[256];

    for (index = 1; index < cmd->argc; index++) {
        if (strcmp(cmd->args[index], ">") == 0 || strcmp(cmd->args[index], ">>") == 0) {
            append = cmd->args[index][1] == '>';
            if (index + 1 >= cmd->argc) {
                vgacon_print("syntax error: missing file name after redirection\\n");
                return -1;
            }
            target = cmd->args[index + 1];
            cmd->argc = index;
            cmd->args[index] = 0;
            break;
        }
    }
    if (!target) return shell_dispatch(cmd);

    shell_path(target, path, sizeof(path));
    vgacon_capture_begin(g_capture_buf, sizeof(g_capture_buf));
    result = shell_dispatch(cmd);
    vgacon_capture_end();

    if (result < 0) {
        /* the command failed: show its message and leave the file untouched */
        vgacon_print(g_capture_buf);
        return result;
    }
    if (shell_write_file(path, g_capture_buf, append) < 0) {
        vgacon_print("redirect: cannot write file\\n");
        return -1;
    }
    return result;
}

void shell_run(void)
{'''
sh = replace_once(sh, 'void shell_run(void)\n{', execute_code, 'shell_run definition')

# all anchors found: now write both files
shutil.copy(VGA, VGA + '.bak')
shutil.copy(SHELL, SHELL + '.bak')
open(VGA, 'w', encoding='utf-8').write(vga)
open(SHELL, 'w', encoding='utf-8').write(sh)
print('OK: patched', SHELL, 'and', VGA, '(backups: .bak)')
