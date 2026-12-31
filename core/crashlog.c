/*
 * Last kernel panic, kept in /var/crash.log.
 * The file is created at boot with a fixed size.  A panic only overwrites those
 * sectors: no allocation, no directory or FAT update while the kernel is broken.
 */
#include "../include/types.h"
#include "../include/string.h"
#include "../include/fatfs.h"
#include "../include/serial.h"
#include "../include/crashlog.h"

#define LOG_BYTES 4096u
#define LOG_PATH  "/var/crash.log"

extern int ata_write_sectors(uint8_t drive, uint32_t lba, uint32_t count,
                             const uint8_t *buffer);
extern int ata_on_image(void);

static uint8_t g_buf[LOG_BYTES];
static char g_old[LOG_BYTES + 1] = "no crash recorded\n";
static uint32_t g_lba, g_secs;          /* g_secs == 0: nothing to write to */

void crashlog_init(void)
{
    fatfs_file_t f;

    if (!fatfs_ready() || fatfs_on_ram() || ata_on_image()) {
        serial_write("[crashlog] no persistent disk, panics stay on screen only\n");
        return;
    }
    (void)fatfs_mkdir("/var");
    memset(g_buf, 0, sizeof(g_buf));
    if ((fatfs_open(LOG_PATH, &f) < 0 || f.size != LOG_BYTES) &&
        (fatfs_put(LOG_PATH, g_buf, LOG_BYTES) < 0 || fatfs_open(LOG_PATH, &f) < 0))
        return;
    if (fatfs_read(&f, 0, g_buf, LOG_BYTES) == (int)LOG_BYTES && g_buf[0]) {
        memcpy(g_old, g_buf, LOG_BYTES);
        g_old[LOG_BYTES] = '\0';
        serial_write("[crashlog] a previous crash is recorded\n");
    }
    if (fatfs_first_extent(&f, &g_lba, &g_secs) < 0)
        g_secs = 0;
    if (g_secs > LOG_BYTES / 512u)      /* only the first cluster: contiguous */
        g_secs = LOG_BYTES / 512u;
}

void crashlog_save(const char (*lines)[80], int n)
{
    uint32_t len = 0, max = g_secs * 512u;
    int i, j;

    if (!g_secs)
        return;
    memset(g_buf, 0, sizeof(g_buf));
    for (i = 0; i < n; i++) {
        for (j = 0; j < 79 && lines[i][j] && len + 2 < max; j++)
            g_buf[len++] = (uint8_t)lines[i][j];
        if (len + 1 < max)
            g_buf[len++] = '\n';
    }
    serial_write(ata_write_sectors(0, g_lba, g_secs, g_buf) == 0
                 ? "[crashlog] saved\n" : "[crashlog] write failed\n");
}

const char *crashlog_text(void) { return g_old; }
