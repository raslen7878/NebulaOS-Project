#ifndef NEBULA_CRASHLOG_H
#define NEBULA_CRASHLOG_H

void crashlog_init(void);                              /* after fs_init() */
void crashlog_save(const char (*lines)[80], int n);    /* from the panic screen */
const char *crashlog_text(void);                       /* last saved crash */
#endif
