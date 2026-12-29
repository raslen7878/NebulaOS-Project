#ifndef NEBULA_NVME_H
#define NEBULA_NVME_H

/* Identifies the first NVMe disk. No data is read or written. 0 = ok */
int nvme_init(void);
const char *nvme_report(void);
#endif
