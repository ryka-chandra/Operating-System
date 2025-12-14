/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Implementation of system-level filesystem functions. Bridges
 *          user-space file operations with kernel-level filesystem calls.
 *          Translates kernel filesystem error codes (FS_ERRNO) into user-space
 *          error codes (P_ERRNO) for consistent error reporting.
 */

#define _GNU_SOURCE
#include "s_fs.h"
#include "p_errno.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "../logger.h"
#include "../pennfat/k_fs.h"

/* translate FS_ERRNO (from k_fs) into P_ERRNO */
static void map_fs_errno_to_p_errno(void) {
  extern int FS_ERRNO; /* set by kernel-level k_* on failure */
  switch (FS_ERRNO) {
    case 0:
      /* no error */
      P_ERRNO = P_OK;
      break;
    case FS_FILE_NOT_FOUND:
      P_ERRNO = P_ENOENT;
      break;
    case FS_PERM:
      P_ERRNO = P_EACCES;
      break;
    case FS_BAD_FD:
      P_ERRNO = P_EBADF;
      break;
    case FS_BUSY:
      P_ERRNO = P_EBUSY;
      break;
    case FS_FILE_EXISTS:
      P_ERRNO = P_EEXIST;
      break;
    case FS_OPEN_TABLE_FULL:
      P_ERRNO = P_EMFILE;
      break;
    case FS_NO_SPACE:
      P_ERRNO = P_ENOSPC;
      break;
    case FS_IO_ERROR:
      P_ERRNO = P_EIO;
      break;
    case FS_NOT_MOUNTED:
      P_ERRNO = P_ENODEV;
      break;
    case FS_ALREADY_MOUNTED:
      P_ERRNO = P_EFSMOUNTED;
      break;
    case FS_INVALID_FS:
      P_ERRNO = P_EFSINVALID;
      break;
    case FS_BAD_ARGS:
      P_ERRNO = P_EINVAL;
      break;
    case FS_INVALID_OPERATION:
      P_ERRNO = P_EFSOP;
      break;
    default:
      P_ERRNO = P_EIO;
      break;
  }
}

/* s_open: call kernel k_open and propagate errors */
int s_open(const char* fname, int mode) {
  if (!fname) {
    P_ERRNO = P_EINVAL;
    return -1;
  }

  int kfd = k_open(fname, mode);
  if (kfd < 0) {
    /* kernel sets FS_ERRNO */
    map_fs_errno_to_p_errno();
    return -1;
  }

  P_ERRNO = P_OK;
  /*
   * NOTE: this returns the kernel fd directly. If you want a process-local
   * fd mapping (so per-process files start at 0/1/2 etc.), implement a mapping
   * here using pcb_t's fd table and return the process-local fd.
   */
  return kfd;
}

/* s_read: read n bytes via kernel */
int s_read(int fd, int n, char* buf) {
  if (fd < 0 || n < 0 || !buf) {
    log_event("s_read: invalid fd");
    P_ERRNO = P_EINVAL;
    return -1;
  }
  int r = k_read(fd, n, buf);
  if (r < 0) {
    log_event("s_read: invalid k_read");
    map_fs_errno_to_p_errno();
    return -1;
  }
  P_ERRNO = P_OK;
  return r;
}

/* s_write: write n bytes via kernel */
int s_write(int fd, const char* buf, int n) {
  if (fd < 0 || n < 0 || !buf) {
    P_ERRNO = P_EINVAL;
    return -1;
  }
  int r = k_write(fd, buf, n);
  if (r < 0) {
    map_fs_errno_to_p_errno();
    return -1;
  }
  P_ERRNO = P_OK;
  return r;
}

/* s_close */
int s_close(int fd) {
  if (fd < 0) {
    P_ERRNO = P_EBADF;
    return -1;
  }
  int r = k_close(fd);
  if (r < 0) {
    map_fs_errno_to_p_errno();
    return -1;
  }
  P_ERRNO = P_OK;
  return 0;
}

/* s_unlink */
int s_unlink(const char* fname) {
  if (!fname) {
    P_ERRNO = P_EINVAL;
    return -1;
  }
  int r = k_unlink(fname);
  if (r < 0) {
    map_fs_errno_to_p_errno();
    return -1;
  }
  P_ERRNO = P_OK;
  return 0;
}

/* s_lseek: reposition file pointer */
int s_lseek(int fd, int offset, int whence) {
  if (fd < 0) {
    P_ERRNO = P_EBADF;
    return -1;
  }
  int newoff = k_lseek(fd, offset, whence);
  if (newoff < 0) {
    map_fs_errno_to_p_errno();
    return -1;
  }
  P_ERRNO = P_OK;
  return newoff;
}

/* s_ls: wrapper around k_ls (prints to stdout via kernel's k_write) */
int s_ls(const char* filename) {
  int r = k_ls(filename);
  if (r < 0) {
    map_fs_errno_to_p_errno();
    return -1;
  }
  P_ERRNO = P_OK;
  return r;
}

/* s_mv: rename/move a file */
int s_mv(const char* src, const char* dst) {
  if (!src || !dst) {
    P_ERRNO = P_EINVAL;
    return -1;
  }

  int r = k_mv(src, dst);
  if (r < 0) {
    map_fs_errno_to_p_errno();
    return -1;
  }
  P_ERRNO = P_OK;
  return 0;
}

/* s_getperm: fetch current permission bits for a file */
int s_getperm(const char* fname, unsigned char* out_perm) {
  if (!fname || !out_perm) {
    P_ERRNO = P_EINVAL;
    return -1;
  }
  uint8_t perm = 0;
  int r = k_getperm(fname, &perm);
  if (r < 0) {
    map_fs_errno_to_p_errno();
    return -1;
  }
  *out_perm = perm;
  P_ERRNO = P_OK;
  return 0;
}

/* s_chmod: change file permissions */
int s_chmod(const char* fname, const char* permstr) {
  if (!fname || !permstr) {
    P_ERRNO = P_EINVAL;
    return -1;
  }

  /* PennOS expects a numeric permission (0–7) */
  uint8_t perm = (uint8_t)strtol(permstr, NULL, 8);

  int r = k_chmod(fname, perm);
  if (r < 0) {
    map_fs_errno_to_p_errno();
    return -1;
  }
  P_ERRNO = P_OK;
  return 0;
}

/* s_mount: mount a filesystem */
int s_mount(const char* fs_name) {
  if (!fs_name) {
    P_ERRNO = P_EINVAL;
    return -1;
  }

  int r = k_fat_mount(fs_name);
  if (r < 0) {
    map_fs_errno_to_p_errno();
    return -1;
  }
  P_ERRNO = P_OK;
  return 0;
}

/* s_unmount: unmount the filesystem */
int s_unmount(void) {
  int r = k_fat_unmount();
  if (r < 0) {
    map_fs_errno_to_p_errno();
    return -1;
  }
  P_ERRNO = P_OK;
  return 0;
}

/* s_is_mounted: check if filesystem is mounted */
int s_is_mounted(void) {
  return k_is_mounted();
}
