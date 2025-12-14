/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: PennOS error code definitions and error reporting interface.
 *          Defines error constants for process management, filesystem
 *          operations, and general system errors. Provides a global P_ERRNO
 *          variable and error reporting functions similar to POSIX errno.
 */

#ifndef P_ERRNO_H
#define P_ERRNO_H

/* PennOS Error Codes - similar to <errno.h> */

/* General Errors */
#define P_OK 0          /* No error */
#define P_EINVAL 1      /* Invalid argument */
#define P_ENOMEM 2      /* Out of memory */
#define P_EIO 3         /* Input/output error */

/* Process-Related Errors */
#define P_ESRCH 10      /* No such process */
#define P_ECHILD 11     /* No child processes */
#define P_EAGAIN 12     /* Resource temporarily unavailable */

/* File System Errors */
#define P_ENOENT 20     /* No such file or directory */
#define P_EACCES 21     /* Permission denied */
#define P_EBADF 22      /* Bad file descriptor */
#define P_EBUSY 23      /* Resource busy */
#define P_EEXIST 24     /* File exists */
#define P_EMFILE 25     /* Too many open files */
#define P_ENOSPC 26     /* No space left on device */
#define P_ENODEV 27     /* No such device (filesystem not mounted) */
#define P_EFSMOUNTED 28 /* Filesystem already mounted */
#define P_EFSINVALID 29 /* Invalid filesystem */
#define P_EFSOP 30      /* Invalid filesystem operation */

/* Global error variable - set by PennOS system calls on failure */
extern int P_ERRNO;

/* User-level error reporting function - similar to perror(3) */
void u_perror(const char* s);

#endif /* P_ERRNO_H */

