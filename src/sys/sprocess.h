/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: System-level process management interface. Provides user-space
 *          APIs for process creation (spawn), waiting (waitpid), signaling
 *          (kill), exiting, priority management (nice), sleeping, and process
 *          listing. Bridges user-level process operations with kernel-level
 *          process management functions.
 */

#ifndef SPROCESS_H
#define SPROCESS_H
#include <stdbool.h>
#include <sys/types.h>
#include "../kernel/signal.h"
#include "wait.h"

// Process state enum - system-level type (matches kernel proc_state_t)
// Only define if not already defined (e.g., by kernel/pcb.h via logger.h)
#ifndef PCB_H
typedef enum { RUNNING, STOPPED, BLOCKED, ZOMBIED } proc_state_t;
#endif

typedef struct procinfo {
  pid_t pid;
  pid_t ppid;
  int priority;
  char state[16];
  char cmd[64];
} procinfo_t;

/**
 * @brief Get a list of all processes currently in the system.
 *
 * @param out Output parameter. On success, points to a dynamically allocated
 *            array of procinfo_t structures containing process information.
 *            The caller is responsible for freeing this memory.
 * @return int The number of processes in the returned array on success,
 *             -1 on error (sets P_ERRNO).
 */
int s_listprocs(procinfo_t** out);

/**
 * @brief Create a child process that executes the function `func`.
 * The child will retain some attributes of the parent.
 *
 * @param func Function to be executed by the child process.
 * @param argv Null-terminated array of args, including the command name as
 * argv[0].
 * @param fd0 Input file descriptor.
 * @param fd1 Output file descriptor.
 * @return pid_t The process ID of the created child process.
 */
pid_t s_spawn(void* (*func)(void*), char* argv[], int fd0, int fd1);

/**
 * @brief Like s_spawn, but spawn_wrapper will NOT close fd0/fd1 when the
 * command completes. The caller is responsible for closing these fds.
 *
 * @param func Function to be executed by the child process.
 * @param argv Null-terminated array of args, including the command name as
 *             argv[0].
 * @param fd0 Input file descriptor.
 * @param fd1 Output file descriptor.
 * @return pid_t The process ID of the created child process.
 */
pid_t s_spawn_noclose(void* (*func)(void*), char* argv[], int fd0, int fd1);

/**
 * @brief Wait on a child of the calling process, until it changes state.
 * If `nohang` is true, this will not block the calling process and return
 * immediately.
 *
 * @param pid Process ID of the child to wait for, or -1 to wait for any child.
 * @param status Pointer to an integer variable where the status will be stored.
 *               Can be NULL if status is not needed.
 * @param nohang If true, return immediately if no child has exited.
 * @return pid_t The process ID of the child which has changed state on success,
 *               -1 on error (sets P_ERRNO).
 */
pid_t s_waitpid(pid_t pid, int* status, bool nohang);

/**
 * @brief Send a signal to a particular process.
 *
 * @param pid Process ID of the target process.
 * @param sig Signal number to be sent (P_SIGSTOP, P_SIGCONT, or P_SIGTERM).
 * @return 0 on success, -1 on error (sets P_ERRNO).
 */
int s_kill(pid_t pid, int sig);

/**
 * @brief Unconditionally exit the calling process.
 *
 * @param status Exit status to be reported to the parent process.
 */
void s_exit(int status);

/**
 * @brief Change the scheduling priority of a process.
 *
 * @param pid Process ID to modify
 * @param prio New priority (0 = highest, 1 = normal, 2 = lowest)
 * @return 0 on success, -1 on failure
 */
int s_nice(pid_t pid, int prio);

/**
 * @brief Number of scheduler ticks per second.
 *
 * This constant represents the scheduler's tick rate. The scheduler uses a
 * 100ms timer interval, resulting in 10 ticks per second (1000ms / 100ms = 10).
 * Use this constant when converting between seconds and ticks for s_sleep().
 */
#define TICKS_PER_SECOND 10

/**
 * @brief Suspends execution of the calling process for a specified number of
 * clock ticks.
 *
 * @param ticks Duration of the sleep in system clock ticks. Must be greater
 *              than 0. Use TICKS_PER_SECOND to convert from seconds to ticks.
 */
void s_sleep(unsigned int ticks);

/**
 * @brief Get the effective stdin file descriptor for the calling process.
 *
 * Returns the file descriptor stored in the PCB (fds[0]) if it has been
 * redirected, otherwise returns STDIN_FILENO. This allows processes to
 * access their redirected input stream.
 *
 * @return int The file descriptor number for stdin on success.
 *             Returns the redirected fd if one is set, otherwise STDIN_FILENO.
 *             Returns -1 on error (sets P_ERRNO = P_ESRCH if current process
 *             cannot be found).
 */
int s_get_stdin_fd(void);

/**
 * @brief Get the effective stdout file descriptor for the calling process.
 *
 * Returns the file descriptor stored in the PCB (fds[1]) if it has been
 * redirected, otherwise returns STDOUT_FILENO. This allows processes to
 * access their redirected output stream.
 *
 * @return int The file descriptor number for stdout on success.
 *             Returns the redirected fd if one is set, otherwise STDOUT_FILENO.
 *             Returns -1 on error (sets P_ERRNO = P_ESRCH if current process
 *             cannot be found).
 */
int s_get_stdout_fd(void);

#endif  // SPROCESS_H
