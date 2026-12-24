/*
 *  NebulaOS ELF programs in ring 3 (step 6)
 *
 *  Supported: ELF32, little endian, ET_EXEC, EM_386, statically linked, with
 *  PT_LOAD segments inside 0x40000000 - 0x4FFFFFFF (link with -Ttext=0x40000000
 *  or a linker script). The loader maps every segment with the permissions of
 *  its flags (code is read-only), builds the System V initial stack
 *  [argc][argv...][NULL][envp...][NULL] and starts at e_entry.
 */
#ifndef NEBULA_USER_EXEC_H
#define NEBULA_USER_EXEC_H

#include "types.h"

#define UEXEC_MAX_STRINGS   32u        /* argc + envc */
#define UEXEC_MAX_BYTES     8192u      /* all argument + environment strings */
#define UEXEC_PATH_MAX      256u
#define UEXEC_FILE_MAX      (16u * 1024u * 1024u)
#define UEXEC_MAX_PHDRS     16u

/* Start a new user process from an ELF file (kernel pointers; argv/envp are
   NULL-terminated arrays or NULL). argv[0] defaults to the path.
   Returns the PID, or -1. */
int user_process_create_elf(const char *path, char *const argv[], char *const envp[]);

/* Same, but fd 1 and 2 of the program go to the console ring (user_console.h)
   instead of the VGA text screen. Used by the GUI terminal. */
int user_process_create_elf_console(const char *path, char *const argv[], char *const envp[]);

/* execve for the calling user process (arguments are USER pointers, checked
   against the page tables). The process keeps its PID and file descriptors;
   on success the syscall "returns" into the new program. Returns 0 or -1
   (the old program keeps running on -1). */
int user_exec(uint32_t user_path, uint32_t user_argv, uint32_t user_envp);

/* Copy a NUL-terminated string out of user memory. Returns its length,
   or -1 when it is not mapped or does not fit in max bytes (incl. the NUL). */
int user_copy_string(char *dst, uint32_t max, uint32_t user_src);

#endif
