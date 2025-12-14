/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Kernel-level filesystem interface for PennFAT. Provides functions
 *          for filesystem formatting (mkfs), mounting/unmounting, and core file
 *          operations (open, read, write, close, unlink, lseek, ls). Defines
 *          file access modes, lseek constants, and filesystem error codes.
 */

#ifndef K_FS_H
#define K_FS_H

#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>
#include <time.h>

/* -------- Public flags -------- */
#define F_READ 4   /* read only */
#define F_WRITE 6  /* read+write, truncate if exists, create if not */
#define F_APPEND 5 /* read+append (end), create if not */

/* lseek */
#define F_SEEK_SET 0  // file offset is set to offset bytes
#define F_SEEK_CUR 1  // file offset is set to current location + offset
#define F_SEEK_END 2  // file offset is set to file size + offset

/* -------- Error handling for standalone PennFAT -------- */
typedef enum {
  FS_OK = 0,
  FS_NOT_MOUNTED = 1,
  FS_ALREADY_MOUNTED = 2,
  FS_BAD_ARGS = 3,
  FS_IO_ERROR = 4,
  FS_INVALID_FS = 5,
  FS_NO_SPACE = 6,
  FS_FILE_EXISTS = 7,
  FS_FILE_NOT_FOUND = 8,
  FS_PERM = 9,
  FS_OPEN_TABLE_FULL = 10,
  FS_BUSY = 11,
  FS_BAD_FD = 12,
  FS_INVALID_OPERATION = 13
} fs_errno_t;

/* Global error set by k_* on failure */
extern int FS_ERRNO;

/* --------- API ---------- */

/* Formatting / mount lifecycle */
int k_mkfs(const char* fs_name, int blocks_in_fat, int block_size_cfg);
/* block_size_cfg: 0->256, 1->512, 2->1024, 3->2048, 4->4096;
 * blocks_in_fat: 1..32 */

int k_fat_mount(const char* fs_name);
int k_fat_unmount(void);
int k_is_mounted(void);

/* Core file ops on the mounted PennFAT */

int k_open(const char* fname, int mode); /* returns fd >=3 */
int k_read(int fd, int n, char* buf);    /* returns bytes read or 0 on EOF */
int k_write(int fd, const char* buf, int n); /* returns bytes written */
int k_close(int fd);                         /* 0 on success */
int k_unlink(const char* fname);             /* 0 on success */
int k_lseek(int fd, int offset, int whence); /* returns new offset or <0 */
int k_ls(const char* fname);                 /* prints to fd=1 */

/* Convenience helpers used by CLI */
int k_touch(const char* fname);
int k_mv(const char* src, const char* dst);
int k_getperm(const char* fname, uint8_t* out_perm);
int k_chmod(const char* fname, uint8_t perm);

#endif /* K_FS_H */
