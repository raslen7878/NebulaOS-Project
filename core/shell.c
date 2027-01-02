/* NebulaOS interactive shell: serial and keyboard console. */

#include "../apps/web/web.h"
#include "../apps/web/dom.h"
#include "../apps/web/js.h"
#include "../apps/web/tls.h"
#include "../include/sysstat.h"
#include "../include/shell.h"
#include "../include/vgacon.h"
#include "../include/keyboard.h"
#include "../include/serial.h"
#include "../include/string.h"
#include "../include/fs.h"
#include "../include/user.h"
#include "../include/stdio.h"
#include "../include/network.h"
#include "../include/nic.h"
#include "../include/disk_fs.h"
#include "../include/pit.h"
#include "../include/sched/scheduler_test.h"
#include "../include/desktop.h"
#include "../include/acpi_driver.h"
#include "../include/process.h"
#include "../include/process_ext.h"
#include "../include/user_exec.h"
#include "../include/hda.h"

static char g_current_dir[256] = "/";

const char *shell_get_current_dir(void)
{
    return g_current_dir;
}

int shell_set_current_dir(const char *path)
{
    fs_stat_t stat;
    if (!path || path[0] != '/' || strlen(path) >= sizeof(g_current_dir) ||
        fs_stat(path, &stat) < 0 || !(stat.st_mode & S_IFDIR))
        return -1;
    strcpy(g_current_dir, path);
    session_set_current_dir(g_current_dir);
    return 0;
}

/* output capture, implemented in drivers/vgacon.c */
extern void vgacon_capture_begin(char *buf, int size);
extern int vgacon_capture_end(void);

static int shell_read_char(char *ch)
{
    if (kbd_getchar_nonblock(ch)) {
        return 1;
    }
    return serial_getchar_nonblock(ch);
}

static void shell_append(char *destination, int destination_size, const char *source)
{
    int destination_length = strlen(destination);
    int source_index = 0;

    while (source[source_index] && destination_length < destination_size - 1) {
        destination[destination_length++] = source[source_index++];
    }
    destination[destination_length] = '\0';
}

static void shell_path(const char *input, char *output, int output_size)
{
    int length;

    if (!input || !output || output_size <= 0) {
        return;
    }

    if (input[0] == '/') {
        strncpy(output, input, output_size - 1);
        output[output_size - 1] = '\0';
        return;
    }

    strncpy(output, g_current_dir, output_size - 1);
    output[output_size - 1] = '\0';
    length = strlen(output);
    if (length > 1 && output[length - 1] != '/') {
        output[length++] = '/';
        output[length] = '\0';
    }
    strncpy(output + length, input, output_size - length - 1);
    output[output_size - 1] = '\0';
}

static int shell_copy_file(const char *source, const char *destination)
{
    char buffer[1024];
    int fd = fs_open(source);
    int length;

    if (fd < 0) {
        return -1;
    }
    length = fs_read(fd, buffer, sizeof(buffer) - 1);
    if (length < 0) {
        return -1;
    }
    buffer[length] = '\0';
    return fs_write(destination, buffer);
}

static int shell_remove_tree(const char *path)
{
    fs_stat_t stat;
    fs_dirent_t entries[FS_DIRENT_MAX];
    int count;
    int index;

    if (fs_stat(path, &stat) < 0) {
        return -1;
    }
    if (!(stat.st_mode & S_IFDIR)) {
        return fs_delete(path);
    }

    count = fs_readdir(path, entries, FS_DIRENT_MAX);
    if (count < 0) {
        return -1;
    }
    for (index = 0; index < count; index++) {
        char child[256];
        if (strcmp(entries[index].name, ".") == 0 || strcmp(entries[index].name, "..") == 0) {
            continue;
        }
        if (strcmp(path, "/") == 0) {
            snprintf(child, sizeof(child), "/%s", entries[index].name);
        } else {
            snprintf(child, sizeof(child), "%s/%s", path, entries[index].name);
        }
        if (shell_remove_tree(child) < 0) {
            return -1;
        }
    }
    return fs_delete(path);
}

void shell_prompt(void)
{
    session_t session;
    user_t user;

    vgacon_print("nebula");
    if (session_get_current(&session) == 0 && user_get_info(session.uid, &user) == 0) {
        vgacon_print("(");
        vgacon_print(user.username);
        vgacon_print(")");
    }
    vgacon_print(":");
    vgacon_print(g_current_dir);
    vgacon_print("$ ");
}

int shell_init(void)
{
    session_t session;

    if (session_get_current(&session) == 0) {
        strncpy(g_current_dir, session.current_dir, sizeof(g_current_dir) - 1);
        g_current_dir[sizeof(g_current_dir) - 1] = '\0';
    }
    vgacon_clear();
    vgacon_print("NebulaOS Shell v1.0\n");
    vgacon_print("Type 'help' for available commands\n\n");
    return 0;
}

int shell_parse(const char *input, shell_cmd_t *cmd)
{
    int input_index = 0;
    int arg_index = 0;
    int char_index;

    if (!input || !cmd) {
        return -1;
    }
    memset(cmd, 0, sizeof(*cmd));

    while (input[input_index] == ' ' || input[input_index] == '\t') {
        input_index++;
    }
    while (input[input_index] && arg_index < SHELL_MAX_ARGS - 1) {
        char_index = 0;
        while (input[input_index] && input[input_index] != ' ' && input[input_index] != '\t' &&
               char_index < SHELL_MAX_CMD_LEN - 1) {
            cmd->arg_storage[arg_index][char_index++] = input[input_index++];
        }
        cmd->arg_storage[arg_index][char_index] = '\0';
        cmd->args[arg_index] = cmd->arg_storage[arg_index];
        arg_index++;
        while (input[input_index] == ' ' || input[input_index] == '\t') {
            input_index++;
        }
    }
    if (arg_index == 0) {
        return -1;
    }
    strncpy(cmd->cmd, cmd->args[0], sizeof(cmd->cmd) - 1);
    cmd->argc = arg_index;
    cmd->args[arg_index] = 0;
    return 0;
}

int cmd_help(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    vgacon_print("help clear ls cd pwd cat echo mkdir touch write rm cp mv ping ifconfig dhcp diskinfo diskls uptime schedtest reboot shutdown\n");
    vgacon_print("run <file.elf> [args]   (or just the file name)  start a program, Ctrl+C stops it\n");
    vgacon_print("redirect output with:  command > file   or   command >> file\n");
    vgacon_print("whoami id login logout su useradd groupadd groups\n");
    return 0;
}

int cmd_schedtest(int argc, char **argv)
{
    (void)argc;

    if (argc < 2) {
        vgacon_print("Usage: schedtest [start|stop|status]\n");
        return -1;
    }

    if (strcmp(argv[1], "start") == 0) {
        int pid = scheduler_test_start();
        if (pid < 0) {
            vgacon_print("schedtest: failed to start\n");
            return -1;
        }
        vgacon_print("schedtest: started with PID ");
        vgacon_print_int(pid);
        vgacon_print("\n");
        return 0;
    }

    if (strcmp(argv[1], "stop") == 0) {
        if (scheduler_test_stop() < 0) {
            vgacon_print("schedtest: not running\n");
            return -1;
        }
        vgacon_print("schedtest: stopped\n");
        return 0;
    }

    if (strcmp(argv[1], "status") == 0) {
        if (scheduler_test_is_running()) {
            vgacon_print("schedtest: running with ");
            vgacon_print_int((int)scheduler_test_get_ticks());
            vgacon_print(" ticks\n");
        } else {
            vgacon_print("schedtest: not running\n");
        }
        return 0;
    }

    vgacon_print("schedtest: unknown command\n");
    return -1;
}

int cmd_uptime(int argc, char **argv)
{
    uint32_t ticks = pit_get_ticks();
    uint32_t seconds = pit_get_seconds();
    (void)argc;
    (void)argv;

    vgacon_print("uptime: ");
    vgacon_print_int((int)seconds);
    vgacon_print("s (ticks=");
    vgacon_print_int((int)ticks);
    vgacon_print(")\n");
    return 0;
}

int cmd_diskinfo(int argc, char **argv)
{
    char label[32];
    char root[256];
    int length;
    (void)argc;
    (void)argv;

    vgacon_print("Disk filesystem: FAT32\n");
    if (disk_fs_get_volume_label(label, sizeof(label)) == 0) {
        vgacon_print("Volume label: ");
        vgacon_print(label);
        vgacon_print("\n");
    } else {
        vgacon_print("Volume label: unknown\n");
    }

    length = disk_fs_list_root(root, sizeof(root));
    vgacon_print("Root entries: ");
    if (length > 0) {
        vgacon_print(root);
    } else {
        vgacon_print("(empty)");
    }
    vgacon_print("\n");
    return 0;
}

int cmd_diskls(int argc, char **argv)
{
    char root[256];
    int length;
    (void)argc;
    (void)argv;

    length = disk_fs_list_root(root, sizeof(root));
    if (length < 0) {
        vgacon_print("diskls: FAT32 not ready\n");
        return -1;
    }
    vgacon_print(root);
    vgacon_print("\n");
    return 0;
}

int cmd_clear(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return vgacon_clear();
}

int cmd_pwd(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    vgacon_print(g_current_dir);
    vgacon_print("\n");
    return 0;
}

int cmd_ls(int argc, char **argv)
{
    fs_dirent_t entries[FS_DIRENT_MAX];
    char path[256];
    int count;
    int index;
    int long_format = argc > 1 && strcmp(argv[1], "-l") == 0;
    int path_index = 1 + long_format;

    shell_path(argc > path_index ? argv[path_index] : g_current_dir, path, sizeof(path));
    count = fs_readdir(path, entries, FS_DIRENT_MAX);
    if (count < 0) {
        vgacon_print("ls: directory not found\n");
        return -1;
    }
    for (index = 0; index < count; index++) {
        if (long_format) {
            vgacon_print(entries[index].type == FS_TYPE_DIR ? "d " : "- ");
            vgacon_print_int((int)entries[index].size);
            vgacon_print(" ");
        }
        vgacon_print(entries[index].name);
        if (entries[index].type == FS_TYPE_DIR) {
            vgacon_print("/");
        }
        vgacon_print("\n");
    }
    return 0;
}

int cmd_cd(int argc, char **argv)
{
    char path[256];

    if (argc < 2) {
        strcpy(path, "/");
    } else {
        shell_path(argv[1], path, sizeof(path));
    }
    if (shell_set_current_dir(path) < 0) {
        vgacon_print("cd: directory not found\n");
        return -1;
    }
    return 0;
}

int cmd_cat(int argc, char **argv)
{
    char path[256];
    char content[1024];
    int fd;
    int length;

    if (argc < 2) {
        vgacon_print("Usage: cat <file>\n");
        return -1;
    }
    shell_path(argv[1], path, sizeof(path));
    fd = fs_open(path);
    length = fd < 0 ? -1 : fs_read(fd, content, sizeof(content) - 1);
    if (length < 0) {
        vgacon_print("cat: file not found\n");
        return -1;
    }
    content[length] = '\0';
    vgacon_print(content);
    if (length == 0 || content[length - 1] != '\n') {
        vgacon_print("\n");
    }
    return 0;
}

int cmd_mkdir(int argc, char **argv)
{
    char path[256];
    if (argc < 2) return -1;
    shell_path(argv[1], path, sizeof(path));
    return fs_mkdir(path);
}

int cmd_touch(int argc, char **argv)
{
    char path[256];
    if (argc < 2) return -1;
    shell_path(argv[1], path, sizeof(path));
    return fs_create(path, "");
}

int cmd_writefile(int argc, char **argv)
{
    char path[256];
    char content[512];
    int index;

    if (argc < 3) return -1;
    content[0] = '\0';
    for (index = 2; index < argc; index++) {
        if (index > 2) shell_append(content, sizeof(content), " ");
        shell_append(content, sizeof(content), argv[index]);
    }
    shell_path(argv[1], path, sizeof(path));
    return fs_write(path, content);
}

int cmd_rm(int argc, char **argv)
{
    char path[256];
    int recursive = argc > 2 && strcmp(argv[1], "-r") == 0;
    int index = recursive ? 2 : 1;
    if (argc <= index) return -1;
    shell_path(argv[index], path, sizeof(path));
    return recursive ? shell_remove_tree(path) : fs_delete(path);
}

int cmd_cp(int argc, char **argv)
{
    char source[256];
    char destination[256];
    if (argc < 3) return -1;
    shell_path(argv[1], source, sizeof(source));
    shell_path(argv[2], destination, sizeof(destination));
    return shell_copy_file(source, destination);
}

int cmd_mv(int argc, char **argv)
{
    char source[256];
    char destination[256];
    if (argc < 3) return -1;
    shell_path(argv[1], source, sizeof(source));
    shell_path(argv[2], destination, sizeof(destination));
    if (shell_copy_file(source, destination) < 0) return -1;
    return fs_delete(source);
}

int cmd_whoami(int argc, char **argv)
{
    session_t session;
    user_t user;
    (void)argc;
    (void)argv;
    if (session_get_current(&session) == 0 && user_get_info(session.uid, &user) == 0) {
        vgacon_print(user.username);
    } else {
        vgacon_print("unknown");
    }
    vgacon_print("\n");
    return 0;
}

int cmd_id(int argc, char **argv)
{
    session_t session;
    (void)argc;
    (void)argv;
    if (session_get_current(&session) != 0) return -1;
    vgacon_print("uid=");
    vgacon_print_int((int)session.uid);
    vgacon_print(" gid=");
    vgacon_print_int((int)session.gid);
    vgacon_print("\n");
    return 0;
}

int cmd_login(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return user_login_prompt();
}

int cmd_logout(int argc, char **argv)
{
    session_t session;
    (void)argc;
    (void)argv;
    if (session_get_current(&session) != 0) return -1;
    session_destroy(&session);
    return session_set_user(0);
}

int cmd_su(int argc, char **argv)
{
    uint32_t uid;
    if (argc < 3) return -1;
    if (user_authenticate(argv[1], argv[2], &uid) != 0) return -1;
    if (session_set_user(uid) != 0) return -1;
    return shell_init();
}

int cmd_useradd(int argc, char **argv)
{
    int gid;
    int uid;
    if (argc < 3 || check_system_permission(PERM_ADMIN) != 0) return -1;
    gid = group_create(argv[1], 0xFFFFFFFF);
    uid = gid < 0 ? -1 : user_create(argv[1], argv[2], 0xFFFFFFFF, (uint32_t)gid);
    if (uid >= 0) group_add_member((uint32_t)gid, (uint32_t)uid);
    return uid < 0 ? -1 : 0;
}

int cmd_groupadd(int argc, char **argv)
{
    if (argc < 2 || check_system_permission(PERM_ADMIN) != 0) return -1;
    return group_create(argv[1], 0xFFFFFFFF) < 0 ? -1 : 0;
}

int cmd_groups(int argc, char **argv)
{
    session_t session;
    user_t user;
    group_t groups[MAX_GROUPS];
    int count;
    int index;
    int printed = 0;
    if (argc > 1) {
        if (user_get_by_name(argv[1], &user) != 0) return -1;
    } else {
        if (session_get_current(&session) != 0 || user_get_info(session.uid, &user) != 0) return -1;
    }
    count = group_list(groups, MAX_GROUPS);
    for (index = 0; index < count; index++) {
        if (group_has_member(groups[index].gid, user.uid)) {
            if (printed) vgacon_print(",");
            vgacon_print(groups[index].name);
            printed = 1;
        }
    }
    vgacon_print("\n");
    return 0;
}

static void net_print_address(const char *name, uint32_t ip)
{
    char text[16];
    net_ntoa(ip, text);
    vgacon_print(name);
    vgacon_print(text);
    vgacon_print("\n");
}

/* starts the card and waits for the cable to come up */
static int net_ready(void)
{
    uint32_t start;
    if (net_init() < 0) {
        vgacon_print("network: no supported card (RTL8111/8168 or RTL8139)\n");
        return -1;
    }
    start = pit_get_ticks();
    while (nic_link_speed() == 0 && pit_get_ticks() - start < 400u)
        ;
    if (nic_link_speed() == 0) {
        vgacon_print("network: the cable is unplugged\n");
        return -1;
    }
    return 0;
}

static int cmd_ifconfig(void)
{
    const net_interface_t *net;
    static const char hex[] = "0123456789abcdef";
    char mac[18];
    int i;

    if (net_ready() < 0)
        return -1;
    net = net_state();
    for (i = 0; i < 6; ++i) {
        mac[i * 3] = hex[net->mac[i] >> 4];
        mac[i * 3 + 1] = hex[net->mac[i] & 15];
        mac[i * 3 + 2] = i < 5 ? ':' : '\0';
    }
    vgacon_print("card     ");
    vgacon_print(nic_get()->name);
    vgacon_print("\nMAC      ");
    vgacon_print(mac);
    vgacon_print("\nlink     ");
    vgacon_print_int(nic_link_speed());
    vgacon_print(" Mb/s\n");
    net_print_address("address  ", net->ip);
    net_print_address("netmask  ", net->netmask);
    net_print_address("gateway  ", net->gateway);
    net_print_address("dns      ", net->dns);
    return 0;
}

static int cmd_dhcp(void)
{
    if (net_ready() < 0)
        return -1;
    if (net_dhcp() < 0) {
        vgacon_print("dhcp: no answer\n");
        return -1;
    }
    net_print_address("address  ", net_state()->ip);
    net_print_address("gateway  ", net_state()->gateway);
    return 0;
}

int cmd_ping(int argc, char **argv)
{
    uint32_t ip, ms, i, start;
    int got = 0, result;

    if (argc < 2) {
        vgacon_print("Usage: ping <address or name>\n");
        return -1;
    }
    if (net_ready() < 0)
        return -1;
    if (!net_state()->ip && cmd_dhcp() < 0)
        return -1;
    ip = net_aton(argv[1]);
    if (!ip) {
        ip = net_resolve(argv[1]);
        if (!ip) {
            vgacon_print("ping: name not found\n");
            return -1;
        }
        net_print_address("address  ", ip);
    }
    for (i = 0u; i < 4u; ++i) {
        result = net_ping(ip, &ms);
        if (result == 0) {
            ++got;
            vgacon_print("reply in ");
            vgacon_print_int((int)ms);
            vgacon_print(" ms\n");
            start = pit_get_ticks();
            while (i < 3u && pit_get_ticks() - start < 50u)
                net_poll();
        } else {
            vgacon_print(result == -1 ? "unreachable\n" : "no reply\n");
        }
    }
    vgacon_print_int(got);
    vgacon_print(" of 4 answered\n");
    return got ? 0 : -1;
}

static int http_send(const char *text)
{
    return net_tcp_send(text, (uint32_t)strlen(text));
}

/* the whole reply (headers and body) into buf; its length, or -1 */
static int http_fetch(const char *host, const char *path, char *buf, int max)
{
    uint32_t ip;
    int n, len = 0;

    if (net_ready() < 0 || (!net_state()->ip && cmd_dhcp() < 0))
        return -1;
    ip = net_aton(host);
    if (!ip && !(ip = net_resolve(host))) {
        vgacon_print("web: name not found\n");
        return -1;
    }
    if (net_tcp_connect(ip, 80u) < 0) {
        vgacon_print("web: cannot connect\n");
        return -1;
    }
    if (http_send("GET ") < 0 || http_send(path) < 0 ||
        http_send(" HTTP/1.0\r\nHost: ") < 0 || http_send(host) < 0 ||
        http_send("\r\nConnection: close\r\n\r\n") < 0) {
        net_tcp_close();
        return -1;
    }
    while (len < max && (n = net_tcp_recv(buf + len, (uint32_t)(max - len))) > 0)
        len += n;
    net_tcp_close();
    return len;
}

/* like http_fetch, over TLS */
static int https_fetch(const char *host, const char *path, char *buf, int max)
{
    const char *part[5];
    uint32_t ip;
    int i, n, len = 0;

    if (net_ready() < 0 || (!net_state()->ip && cmd_dhcp() < 0))
        return -1;
    ip = net_aton(host);
    if (!ip && !(ip = net_resolve(host))) {
        vgacon_print("web: name not found\n");
        return -1;
    }
    part[0] = "GET "; part[1] = path; part[2] = " HTTP/1.0\r\nHost: ";
    part[3] = host;   part[4] = "\r\nConnection: close\r\n\r\n";
    if (tls_open(ip, host) < 0) {
        vgacon_print("web: cannot start HTTPS\n");
        return -1;
    }
    for (i = 0; i < 5; ++i)
        if (tls_send(part[i], (int)strlen(part[i])) < 0) break;
    if (i == 5 && tls_flush() == 0)
        while (len < max && (n = tls_recv(buf + len, max - len)) > 0)
            len += n;
    if (!len) {
        vgacon_print("web: TLS error ");
        vgacon_print_int(tls_error());
        vgacon_print("\n");
        len = -1;
    }
    tls_close();
    return len;
}

/* http <host> [path] [port]: fetches a page and prints it as it comes */
static int cmd_http(int argc, char **argv)
{
    static char buf[513];
    const char *path = argc > 2 ? argv[2] : "/";
    const char *p;
    uint32_t ip, port = 80u, total = 0u;
    int n, i;

    if (argc < 2) {
        vgacon_print("Usage: http <host> [path] [port]\n");
        return -1;
    }
    if (argc > 3)
        for (port = 0u, p = argv[3]; *p >= '0' && *p <= '9' && port < 65536u; ++p)
            port = port * 10u + (uint32_t)(*p - '0');
    if (net_ready() < 0)
        return -1;
    if (!net_state()->ip && cmd_dhcp() < 0)
        return -1;
    ip = net_aton(argv[1]);
    if (!ip && !(ip = net_resolve(argv[1]))) {
        vgacon_print("http: name not found\n");
        return -1;
    }
    if (net_tcp_connect(ip, (uint16_t)port) < 0) {
        vgacon_print("http: cannot connect\n");
        return -1;
    }
    if (http_send("GET ") < 0 || http_send(path) < 0 ||
        http_send(" HTTP/1.0\r\nHost: ") < 0 || http_send(argv[1]) < 0 ||
        http_send("\r\nConnection: close\r\n\r\n") < 0) {
        vgacon_print("http: send failed\n");
        net_tcp_close();
        return -1;
    }
    while ((n = net_tcp_recv(buf, sizeof(buf) - 1u)) > 0) {
        total += (uint32_t)n;
        for (i = 0; i < n; ++i)
            if (buf[i] != '\n' && (buf[i] < ' ' || buf[i] > '~'))
                buf[i] = ' ';
        buf[n] = '\0';
        vgacon_print(buf);
    }
    net_tcp_close();
    vgacon_print("\n");
    vgacon_print_int((int)total);
    vgacon_print(" bytes\n");
    return n;
}

static char web_host[128], web_path[256];   /* the page on screen */
static int web_secure;                      /* it came over HTTPS */

/* appends s to out; spaces are encoded and control characters dropped, so
 * that a page cannot add its own lines to our HTTP request */
static int url_add(char *out, int n, int max, const char *s, int len)
{
    for (; len-- && *s && n < max - 4; ++s) {
        if (*s == ' ') { out[n++] = '%'; out[n++] = '2'; out[n++] = '0'; }
        else if ((unsigned char)*s > ' ') out[n++] = *s;
    }
    out[n] = '\0';
    return n;
}

/* turns a link found on the page on screen into http(s)://host/path */
static void web_resolve(const char *ref, char *out, int max)
{
    int n = 0, i, cut = 0, query = 0, root, from, to;

    if (strncmp(ref, "http://", 7) == 0 || strncmp(ref, "https://", 8) == 0) {
        url_add(out, 0, max, ref, max);
        return;
    }
    n = url_add(out, n, max, web_secure ? "https:" : "http:", max);
    if (ref[0] == '/' && ref[1] == '/') {       /* another host, same scheme */
        url_add(out, n, max, ref, max);
        return;
    }
    n = url_add(out, n, max, "//", 2);
    n = url_add(out, n, max, web_host, max);
    root = n;
    if (ref[0] != '/') {
        for (i = 0; web_path[i] && web_path[i] != '?'; ++i)
            if (web_path[i] == '/') cut = i + 1;
        query = i;
        if (ref[0] == '?') cut = query;         /* same document */
        n = url_add(out, n, max, web_path, cut);
        if (n == root) n = url_add(out, n, max, "/", 1);
    }
    url_add(out, n, max, ref, max);
    /* remove "./" and "segment/../" from the path */
    for (from = to = root; out[from] && out[from] != '?'; ) {
        if (out[from] == '/' && out[from + 1] == '.' &&
            (out[from + 2] == '/' || !out[from + 2])) {
            from += 2;
        } else if (out[from] == '/' && out[from + 1] == '.' && out[from + 2] == '.' &&
                   (out[from + 3] == '/' || !out[from + 3])) {
            from += 3;
            while (to > root && out[--to] != '/') ;
        } else {
            out[to++] = out[from++];
        }
    }
    if (to == root) out[to++] = '/';
    while (out[from]) out[to++] = out[from++];
    out[to] = '\0';
}

/* fetches something the page refers to; the length of its body, or -1.
 * No redirects. An HTTPS page never loads anything over plain HTTP. */
static int web_fetch_part(const char *src, char *buf, int max, char **body)
{
    char url[384], host[128];
    const char *s;
    int i, len, secure;

    if (!web_host[0] || strncmp(src, "data:", 5) == 0)
        return -1;
    web_resolve(src, url, sizeof(url));
    secure = strncmp(url, "https://", 8) == 0;
    if (web_secure && !secure)
        return -1;
    s = url + (secure ? 8 : 7);
    for (i = 0; *s && *s != '/' && i < 127; ++i) host[i] = *s++;
    host[i] = '\0';
    len = secure ? https_fetch(host, *s ? s : "/", buf, max)
                 : http_fetch(host, *s ? s : "/", buf, max);
    if (len < 12 || len >= max ||                       /* failed or cut off */
        strncmp(buf + 9, "200", 3) != 0)
        return -1;
    for (i = 0; i + 4 <= len && strncmp(buf + i, "\r\n\r\n", 4) != 0; ++i) ;
    if (i + 4 > len) return -1;
    *body = buf + i + 4;
    return len - i - 4;
}

/* <img src> of the page on screen, up to 1 MB */
int web_load_image(const char *src, image_t *img)
{
    static char buf[1024 * 1024];
    char *body;
    int len = web_fetch_part(src, buf, sizeof(buf), &body);

    return len < 0 ? -1
                   : image_load_memory((const uint8_t *)body, (uint32_t)len, img);
}

/* <script src>: the text is valid until the next call; -1 if not loaded */
int web_load_script(const char *src, const char **text)
{
    static char buf[256 * 1024];
    char *body;
    int len = web_fetch_part(src, buf, sizeof(buf), &body);

    *text = body;
    return len;
}

/* fetches up to four <link rel="stylesheet"> files and adds them to the page as
 * <style> blocks, where the renderer already looks for CSS */
static void add_stylesheets(char *page, int max, char *body, const char *host,
                            const char *path, int secure)
{
    char rel[24], href[256], other[128], target[256];
    const char *p, *s, *stop = body + strlen(body);
    int used = (int)(stop - page), sheets = 0, n, i, tls, dir;
    char *at, *css;

    for (p = body; p < stop && sheets < 4; ++p) {
        if (*p != '<' || (strncmp(p, "<link", 5) != 0 && strncmp(p, "<LINK", 5) != 0))
            continue;
        if (!html_attr(p, "rel", rel, sizeof(rel)) || strcmp(rel, "stylesheet") != 0 ||
            !html_attr(p, "href", href, sizeof(href)))
            continue;
        s = href; tls = secure;
        strncpy(other, host, sizeof(other) - 1u);
        other[sizeof(other) - 1u] = '\0';
        if (strncmp(s, "http://", 7) == 0) { s += 7; tls = 0; }
        else if (strncmp(s, "https://", 8) == 0) { s += 8; tls = 1; }
        else if (s[0] == '/' && s[1] == '/') s += 2;
        if (s != href) {                        /* another host */
            for (i = 0; s[i] && s[i] != '/' && i < 127; ++i) other[i] = s[i];
            other[i] = '\0';
            s += i;
        }
        for (dir = 0, i = 0; path[i] && path[i] != '?'; ++i)
            if (path[i] == '/') dir = i + 1;
        n = 0;
        if (*s != '/') {                        /* relative to the page */
            for (i = 0; i < dir && n < 254; ++i) target[n++] = path[i];
            if (!n) target[n++] = '/';
        }
        while (*s && n < 255) target[n++] = *s++;
        target[n] = '\0';

        if (max - used < 4096) break;
        at = page + used;
        memcpy(at, "<style>", 7);
        n = tls ? https_fetch(other, target, at + 7, max - used - 16)
                : http_fetch(other, target, at + 7, max - used - 16);
        ++sheets;
        if (n < 13 || at[7 + 9] != '2') { *at = '\0'; continue; }
        at[7 + n] = '\0';
        for (css = at + 7; *css && strncmp(css, "\r\n\r\n", 4) != 0; ++css) ;
        if (!*css) { *at = '\0'; continue; }
        css += 4;
        n = (int)strlen(css);
        memmove(at + 7, css, (unsigned int)n);
        memcpy(at + 7 + n, "</style>", 9);
        used += 7 + n + 8;
    }
}

static void dom_line(const char *line)
{
    vgacon_print(line);
    vgacon_print("\n");
}

/* dom <host> [path]: shows the tree Lexbor makes of a page */
static int cmd_dom(int argc, char **argv)
{
    static char page[262144];
    char *body;
    int len;

    if (argc < 2) {
        vgacon_print("Usage: dom <host> [path]\n");
        return -1;
    }
    len = http_fetch(argv[1], argc > 2 ? argv[2] : "/", page, sizeof(page) - 1u);
    if (len < 0)
        return -1;
    page[len] = '\0';
    for (body = page; *body && strncmp(body, "\r\n\r\n", 4) != 0; ++body) ;
    if (*body) body += 4;
    if (dom_dump(body, strlen(body), dom_line) < 0) {
        vgacon_print("dom: page too big or parse error\n");
        return -1;
    }
    return 0;
}

/* web [host[/path]]: shows a page; without a host, a built in test page */
static int cmd_web(int argc, char **argv)
{
    static char page[524288], url[256], link[512], next[384], host[128];
    static const char demo[] =
        "<style>body{background:#f4f0ff} h1{color:#5b21b6} h2{color:blue}</style>"
        "<h1>NebulaOS Web</h1><p>This is the first page drawn by NebulaOS.</p>"
        "<h2>A list</h2><ul><li>Headings</li><li>Paragraphs</li><li>Colors</li></ul>"
        "<p>Open <a href=\"http://example.com/\">example.com</a></p>";
    extern void desktop_repaint(void);
    const char *s, *path;
    char *body;
    int i, n, len, jumps = 0, secure = 0;

    if (argc < 2) {
        web_host[0] = '\0';
        web_secure = 0;
        if (web_view(demo, "test page", link) == 0) { desktop_repaint(); return 0; }
    } else {
        strncpy(link, argv[1], sizeof(link) - 1u);
    }
    for (;;) {
        s = link;                               /* "/..." keeps the scheme */
        if (strncmp(link, "http://", 7) == 0) { s = link + 7; secure = 0; }
        if (strncmp(link, "https://", 8) == 0) { s = link + 8; secure = 1; }
        if (*s == '/') {                        /* same host */
            path = s;
        } else {
            for (i = 0; s[i] && s[i] != '/' && i < 127; ++i) host[i] = s[i];
            host[i] = '\0';
            path = s[i] ? s + i : "/";
        }
        strncpy(url, path, sizeof(url) - 1u);
        /* links on this page, and its images and scripts, start from here */
        strncpy(web_host, host, sizeof(web_host) - 1u);
        strncpy(web_path, url, sizeof(web_path) - 1u);
        web_secure = secure;
        len = secure ? https_fetch(host, url, page, sizeof(page) - 1u)
                     : http_fetch(host, url, page, sizeof(page) - 1u);
        if (len < 0) break;
        page[len] = '\0';
        for (body = page; *body && strncmp(body, "\r\n\r\n", 4) != 0; ++body) ;
        if (*body) body += 4;
        /* follow a redirect (status 30x) */
        if (len > 12 && page[9] == '3' && jumps++ < 5) {
            for (s = page; s < body && strncmp(s, "\nLocation: ", 11) != 0; ++s) ;
            if (s < body) {
                s += 11;
                for (n = 0; s[n] && s[n] != '\r' && n < 255; ++n) link[n] = s[n];
                link[n] = '\0';
                web_resolve(link, next, sizeof(next));
                strncpy(link, next, sizeof(link) - 1u);
                continue;
            }
        }
        jumps = 0;
        add_stylesheets(page, sizeof(page) - 1, body, host, url, secure);
        if (web_view(body, host, link) == 0) break;
        if (web_host[0]) {
            web_resolve(link, next, sizeof(next));
            strncpy(link, next, sizeof(link) - 1u);
        }
    }
    desktop_repaint();
    return 0;
}

/* --- redirection support: begin --- */
static char g_capture_buf[1024];
static char g_file_buf[2048];

static int cmd_echo(int argc, char **argv)
{
    int index;

    for (index = 1; index < argc; index++) {
        if (index > 1) vgacon_print(" ");
        vgacon_print(argv[index]);
    }
    vgacon_print("\n");
    return 0;
}

static int shell_write_file(const char *path, const char *data, int append)
{
    int fd = fs_open(path);
    int old_length = 0;

    g_file_buf[0] = '\0';
    if (fd < 0) {
        if (fs_create(path, "") < 0) return -1;
    } else if (append) {
        old_length = fs_read(fd, g_file_buf, sizeof(g_file_buf) / 2 - 1);
        if (old_length < 0) old_length = 0;
        g_file_buf[old_length] = '\0';
    }
    shell_append(g_file_buf, sizeof(g_file_buf), data);
    return fs_write(path, g_file_buf);
}
/* --- redirection support: end --- */

/* --- run: start an ELF program in ring 3 --- */
#define SHELL_ETX 0x03
#define SHELL_ESC 0x1B

static const char *const g_builtin_names[] = {
    "echo", "help", "clear", "ls", "cd", "pwd", "cat", "mkdir", "touch", "write",
    "rm", "cp", "mv", "whoami", "id", "login", "logout", "su", "useradd",
    "groupadd", "groups", "ping", "diskinfo", "diskls", "uptime", "usb", "sata", "lspci", "crashlog", "crashtest", "sysinfo", "nvme",
    "schedtest", "reboot", "shutdown", "play", "stop", "pause", "resume", "player", 0
};

static int shell_is_builtin(const char *name)
{
    int index;

    for (index = 0; g_builtin_names[index]; index++)
        if (strcmp(name, g_builtin_names[index]) == 0)
            return 1;
    return 0;
}

static int shell_is_file(const char *path)
{
    fs_stat_t stat;

    return fs_stat(path, &stat) == 0 && !(stat.st_mode & S_IFDIR);
}

/* Decides whether the command line names a program.
   1  = yes: *path is its absolute path, the program's arguments start at args[*first_arg]
   0  = no (built-in or unknown command)
   -1 = it was `run` and failed (the message was already printed) */
static int shell_find_program(shell_cmd_t *cmd, char *path, int size, int *first_arg)
{
    char alt[256];

    if (strcmp(cmd->cmd, "run") == 0) {
        if (cmd->argc < 2) {
            vgacon_print("Usage: run <program.elf> [arguments]\n");
            return -1;
        }
        shell_path(cmd->args[1], path, size);
        if (!shell_is_file(path)) {
            vgacon_print("run: file not found\n");
            return -1;
        }
        *first_arg = 2;
        return 1;
    }
    if (shell_is_builtin(cmd->cmd))
        return 0;
    shell_path(cmd->cmd, path, size);
    if (!shell_is_file(path)) {
        if (cmd->cmd[0] == '/' || strlen(cmd->cmd) + 6 > sizeof(alt))
            return 0;
        strcpy(alt, "/bin/");
        strcpy(alt + 5, cmd->cmd);
        if (!shell_is_file(alt))
            return 0;
        strncpy(path, alt, size - 1);
        path[size - 1] = '\0';
    }
    *first_arg = 1;
    return 1;
}

/* Creates the process. console = 1: its output goes to the GUI terminal's ring. */
static int shell_spawn(const char *path, shell_cmd_t *cmd, int first_arg, int console)
{
    char *av[SHELL_MAX_ARGS + 1];
    char pwd[sizeof(g_current_dir) + 8];
    char *envp[3];
    int ac = 0, index, pid;

    av[ac++] = (char *)path;
    for (index = first_arg; index < cmd->argc && ac < SHELL_MAX_ARGS; index++)
        av[ac++] = cmd->args[index];
    av[ac] = 0;

    strcpy(pwd, "PWD=");
    strncpy(pwd + 4, g_current_dir, sizeof(pwd) - 5);
    pwd[sizeof(pwd) - 1] = '\0';
    envp[0] = pwd;
    envp[1] = "HOME=/";
    envp[2] = 0;

    pid = console ? user_process_create_elf_console(path, av, envp)
                  : user_process_create_elf(path, av, envp);
    if (pid < 0) {
        vgacon_print("run: cannot start ");
        vgacon_print(path);
        vgacon_print(" (not a valid ELF32 i386 program, or no memory)\n");
    }
    return pid;
}

/* Starts the program and waits for it (serial console, `cmd > file`).
   Ctrl+C or Esc kills it. */
static int shell_run_program(const char *path, shell_cmd_t *cmd, int first_arg)
{
    int pid, status = 0, waited;
    char ch;

    pid = shell_spawn(path, cmd, first_arg, 0);
    if (pid < 0)
        return -1;

    for (;;) {
        waited = process_wait_status(pid, &status, WNOHANG);
        if (waited != 0)
            break;
        if (shell_read_char(&ch) && (ch == SHELL_ETX || ch == SHELL_ESC)) {
            process_kill(pid, 9);
            vgacon_print("^C\n");
            waited = process_wait_status(pid, &status, 0);
            break;
        }
        __asm__ volatile("sti; hlt");
    }
    if (waited != pid)
        return -1;
    if (status >= 128 && status < 128 + 32) {
        vgacon_print("[killed by exception ");
        vgacon_print_int(status - 128);
        vgacon_print("]\n");
        return -1;
    }
    if (status != 0) {
        vgacon_print("[exit ");
        vgacon_print_int(status);
        vgacon_print("]\n");
    }
    return status == 0 ? 0 : -1;
}

/* For the GUI terminal: start a program WITHOUT waiting for it.
   Returns 1 and the pid when it started, 0 when the command is not a program
   (or uses > redirection: use shell_execute), -1 when it failed (the message
   was printed with vgacon_print). The program's output arrives through
   uconsole_read() (include/user_console.h). */
int shell_start_program(shell_cmd_t *cmd, int *pid_out)
{
    char path[256];
    int index, first_arg = 1, found;

    for (index = 1; index < cmd->argc; index++)
        if (strcmp(cmd->args[index], ">") == 0 || strcmp(cmd->args[index], ">>") == 0)
            return 0;
    found = shell_find_program(cmd, path, sizeof(path), &first_arg);
    if (found <= 0)
        return found;
    *pid_out = shell_spawn(path, cmd, first_arg, 1);
    return *pid_out < 0 ? -1 : 1;
}

/* --- power: begin --- */
static void power_out8(unsigned short port, unsigned char v)
{
    __asm__ volatile("outb %0, %1" :: "a"(v), "Nd"(port));
}

static void power_out16(unsigned short port, unsigned short v)
{
    __asm__ volatile("outw %0, %1" :: "a"(v), "Nd"(port));
}

static unsigned char power_in8(unsigned short port)
{
    unsigned char v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

int cmd_reboot(int argc, char **argv)
{
    int i;

    (void)argc; (void)argv;
    vgacon_print("Rebooting...\n");
    __asm__ volatile("cli");
    for (i = 0; i < 100000 && (power_in8(0x64) & 2); i++) { }
    power_out8(0x64, 0xFE);             /* reset through the keyboard controller */
    for (;;) __asm__ volatile("hlt");
    return 0;
}

int cmd_halt(int argc, char **argv)
{
    (void)argc; (void)argv;
    vgacon_print("Shutting down...\n");
    __asm__ volatile("cli");
    acpi_poweroff();                    /* real ACPI power off; returns only when it failed */
    power_out16(0x604, 0x2000);         /* QEMU */
    power_out16(0xB004, 0x2000);        /* Bochs, old QEMU */
    power_out16(0x4004, 0x3400);        /* VirtualBox */
    vgacon_print("It is now safe to turn off your computer.\n");
    for (;;) __asm__ volatile("hlt");
    return 0;
}
/* --- power: end --- */

static int shell_dispatch(shell_cmd_t *cmd)
{
    if (strcmp(cmd->cmd, "reboot") == 0) return cmd_reboot(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "shutdown") == 0) return cmd_halt(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "echo") == 0) return cmd_echo(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "help") == 0) return cmd_help(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "clear") == 0) return cmd_clear(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "ls") == 0) return cmd_ls(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "cd") == 0) return cmd_cd(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "pwd") == 0) return cmd_pwd(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "cat") == 0) return cmd_cat(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "mkdir") == 0) return cmd_mkdir(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "touch") == 0) return cmd_touch(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "write") == 0) return cmd_writefile(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "rm") == 0) return cmd_rm(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "cp") == 0) return cmd_cp(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "mv") == 0) return cmd_mv(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "whoami") == 0) return cmd_whoami(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "id") == 0) return cmd_id(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "login") == 0) return cmd_login(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "logout") == 0) return cmd_logout(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "su") == 0) return cmd_su(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "useradd") == 0) return cmd_useradd(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "groupadd") == 0) return cmd_groupadd(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "groups") == 0) return cmd_groups(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "ping") == 0) return cmd_ping(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "ifconfig") == 0) return cmd_ifconfig();
    if (strcmp(cmd->cmd, "dhcp") == 0) return cmd_dhcp();
    if (strcmp(cmd->cmd, "dom") == 0) return cmd_dom(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "web") == 0) return cmd_web(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "http") == 0) return cmd_http(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "diskinfo") == 0) return cmd_diskinfo(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "diskls") == 0) return cmd_diskls(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "uptime") == 0) return cmd_uptime(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "sysinfo") == 0) { extern const char *hw_report(void); vgacon_print(hw_report()); return 0; }
    if (strcmp(cmd->cmd, "nvme") == 0) { extern const char *nvme_report(void); vgacon_print(nvme_report()); return 0; }
    if (strcmp(cmd->cmd, "crashlog") == 0) { extern const char *crashlog_text(void); vgacon_print(crashlog_text()); return 0; }
    if (strcmp(cmd->cmd, "crashtest") == 0) { extern void kernel_panic(const char *); kernel_panic("crashtest: requested from the shell"); }
    if (strcmp(cmd->cmd, "lspci") == 0) { extern const char *pci_report(void); vgacon_print(pci_report()); return 0; }
    if (strcmp(cmd->cmd, "sata") == 0) { extern const char *ahci_report(void); vgacon_print(ahci_report()); return 0; }
    if (strcmp(cmd->cmd, "usb") == 0) { extern const char *xhci_get_log(void); vgacon_print(xhci_get_log()); return 0; }
    if (strcmp(cmd->cmd, "play") == 0) {
        char wav[256];
        if (cmd->argc < 2) {
            vgacon_print("Usage: play <file.wav>\n");
            return -1;
        }
        shell_path(cmd->args[1], wav, sizeof(wav));
        if (wav_play(wav) != 0) {
            vgacon_print("play: cannot play (need 16-bit PCM WAV, 44.1/48 kHz)\n");
            return -1;
        }
        return 0;
    }
    if (strcmp(cmd->cmd, "stop") == 0) { wav_stop(); return 0; }
    if (strcmp(cmd->cmd, "pause") == 0) { hda_pause(); return 0; }
    if (strcmp(cmd->cmd, "resume") == 0) { hda_resume(); return 0; }
    if (strcmp(cmd->cmd, "player") == 0) {
        if (player_run() != 0) vgacon_print("player: needs a 960x600 framebuffer\n");
        return 0;
    }
    if (strcmp(cmd->cmd, "schedtest") == 0) return cmd_schedtest(cmd->argc, cmd->args);
    {
        char path[256];
        int first_arg = 1, found = shell_find_program(cmd, path, sizeof(path), &first_arg);
        if (found < 0)
            return -1;
        if (found > 0)
            return shell_run_program(path, cmd, first_arg);
    }
    vgacon_print("Command not found: ");
    vgacon_print(cmd->cmd);
    vgacon_print("\n");
    return -1;
}

int shell_execute(shell_cmd_t *cmd)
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
                vgacon_print("syntax error: missing file name after redirection\n");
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
        vgacon_print("redirect: cannot write file\n");
        return -1;
    }
    return result;
}

void shell_run(void)
{
    char input[SHELL_MAX_CMD_LEN];
    char ch;
    int input_length;
    shell_cmd_t cmd;

    while (1) {
        shell_prompt();
        input_length = 0;
        input[0] = '\0';
        while (1) {
            desktop_gui_poll();
            if (desktop_gui_wants_keyboard()) {
                if (kbd_getchar_nonblock(&ch)) {
                    desktop_gui_handle_key(ch);
                } else {
                    sysstat_idle();
                }
                continue;
            }
            if (!shell_read_char(&ch)) {
                sysstat_idle();
                continue;
            }
            if (ch == 0x0B ||          /* Ctrl+K / Ctrl+Space: Nebula Search */
                ch == KBD_KEY_SCREENSHOT) {   /* works with no window open */
                desktop_gui_handle_key(ch);
                continue;
            }
            if ((ch == 't' || ch == 'T') && input_length == 0) {
                extern int desktop_gui_open_terminal(void);
                if (desktop_gui_open_terminal())   /* T وحدها تفتح الترمنال */
                    continue;
            }
            if (ch == '\r' || ch == '\n') {
                vgacon_putchar('\n');
                break;
            }
            if (ch == '\b' || ch == 0x7F) {
                if (input_length > 0) {
                    input[--input_length] = '\0';
                    vgacon_putchar('\b');
                    vgacon_putchar(' ');
                    vgacon_putchar('\b');
                }
                continue;
            }
            if (ch >= 0x20 && ch < 0x7F && input_length < SHELL_MAX_CMD_LEN - 1) {
                input[input_length++] = ch;
                input[input_length] = '\0';
                vgacon_putchar(ch);
            }
        }
        if (shell_parse(input, &cmd) == 0) {
            shell_execute(&cmd);
        }
    }
}
