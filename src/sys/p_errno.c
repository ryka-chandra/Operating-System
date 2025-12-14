/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Implementation of PennOS error code handling and reporting.
 *          Defines the global P_ERRNO variable and provides functions to
 *          convert error codes to human-readable error messages and print
 *          them to stderr, similar to POSIX perror().
 */

#include "p_errno.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* Global error variable */
int P_ERRNO = P_OK;

/* Get error message string for a given P_ERRNO value */
static const char* p_errno_str(int err) {
  switch (err) {
    case P_OK:
      return "Success";
    case P_EINVAL:
      return "Invalid argument";
    case P_ENOMEM:
      return "Out of memory";
    case P_EIO:
      return "Input/output error";
    case P_ESRCH:
      return "No such process";
    case P_ECHILD:
      return "No child processes";
    case P_EAGAIN:
      return "Resource temporarily unavailable";
    case P_ENOENT:
      return "No such file or directory";
    case P_EACCES:
      return "Permission denied";
    case P_EBADF:
      return "Bad file descriptor";
    case P_EBUSY:
      return "Resource busy";
    case P_EEXIST:
      return "File exists";
    case P_EMFILE:
      return "Too many open files";
    case P_ENOSPC:
      return "No space left on device";
    case P_ENODEV:
      return "No such device";
    case P_EFSMOUNTED:
      return "Filesystem already mounted";
    case P_EFSINVALID:
      return "Invalid filesystem";
    case P_EFSOP:
      return "Invalid filesystem operation";
    default:
      return "Unknown error";
  }
}

/* User-level error reporting function - similar to perror(3) */
void u_perror(const char* s) {
  const char* err_msg = p_errno_str(P_ERRNO);
  size_t len;

  if (s && *s) {
    /* Print: "s: err_msg\n" */
    len = strlen(s);
    write(STDERR_FILENO, s, len);
    write(STDERR_FILENO, ": ", 2);
    len = strlen(err_msg);
    write(STDERR_FILENO, err_msg, len);
    write(STDERR_FILENO, "\n", 1);
  } else {
    /* Print: "err_msg\n" */
    len = strlen(err_msg);
    write(STDERR_FILENO, err_msg, len);
    write(STDERR_FILENO, "\n", 1);
  }
}

