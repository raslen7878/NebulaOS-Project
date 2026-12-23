#ifndef NEBULA_SNAPSHOT_PAGING_H
#define NEBULA_SNAPSHOT_PAGING_H

#include "vmm.h"

#define PAGING_USER VMM_FLAG_USER
#define PAGING_RW VMM_FLAG_RW
#define USER_SPACE_END 0x80000000u

int paging_enabled(void);
page_directory_t *paging_current_directory(void);
int paging_map(page_directory_t *directory, uint32_t virtual_address,
               uint32_t physical_address, uint32_t flags);
uint32_t paging_translate(page_directory_t *directory, uint32_t virtual_address);
uint32_t paging_get_flags(page_directory_t *directory, uint32_t virtual_address);
int paging_user_range_ok(page_directory_t *directory, uint32_t address,
                         uint32_t length, int write_access);

#endif
