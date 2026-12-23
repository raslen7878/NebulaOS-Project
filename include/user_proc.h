/*
 *  NebulaOS user processes (ring 3)
 *
 *  Virtual layout of a user process (inside the 0x40000000-0x7FFFFFFF window):
 *    0x40000000        code/data image (read-only, user)
 *    0x50000000        heap (grows on demand, user_allocate_heap)
 *    0x7FFF0000-0x80000000   stack (64 KB), initial ESP = 0x7FFFFFF0
 */
#ifndef NEBULA_USER_PROC_H
#define NEBULA_USER_PROC_H

#include "types.h"

#define USER_IMAGE_BASE   0x40000000u
#define USER_IMAGE_MAX    (4u * 1024u * 1024u)

/* Create a ring 3 process from a raw image: the bytes are copied to
   USER_IMAGE_BASE and execution starts at USER_IMAGE_BASE + entry_offset.
   Returns the PID, or a negative error. */
int user_process_create_image(const void *image, uint32_t size, uint32_t entry_offset);

#endif
