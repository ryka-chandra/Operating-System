/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Implementation of system-level process management functions.
 *          Handles process spawning with file descriptor redirection, process
 *          waiting and state queries, signal delivery, process exit, priority
 *          adjustment, sleep operations, and process listing. Manages the
 *          interaction between user-space processes and the kernel scheduler.
 */

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../kernel/kprocess.h"
#include "../kernel/scheduler.h"
#include "../logger.h"
#include "../util/spthread.h"
#include "p_errno.h"
#include "s_fs.h"
#include "sprocess.h"

// Local helper to convert proc_state_t into the single-character string
// representation expected by ps and other user-level tools.
static const char* state_char_local(proc_state_t st) {
  switch (st) {
    case RUNNING:
      return "R";
    case BLOCKED:
      return "B";
    case ZOMBIED:
      return "Z";
    case STOPPED:
      return "S";
    default:
      return "?";
  }
}

// ---------------------------------------------------------------------------
// SPAWN
// ---------------------------------------------------------------------------

int s_listprocs(procinfo_t** out) {
  if (!out) {
    P_ERRNO = P_EINVAL;
    return -1;
  }

  pcb_t** klist;

  // Take a consistent snapshot of the kernel process list by holding proc_lock
  // while we build the pcb_t* array and copy out the fields we care about.
  pthread_mutex_lock(&proc_lock);
  int count = k_proc_list(&klist);

  procinfo_t* ulist = malloc(sizeof(procinfo_t) * count);
  if (!ulist) {
    pthread_mutex_unlock(&proc_lock);
    free(klist);
    perror("malloc");  // Host OS error - use perror
    P_ERRNO = P_ENOMEM;
    return -1;
  }

  for (int i = 0; i < count; i++) {
    pcb_t* p = klist[i];
    ulist[i].pid = p->pid;
    ulist[i].ppid = p->ppid;
    ulist[i].priority = p->priority;
    strcpy(ulist[i].state, state_char_local(p->state));
    // Handle NULL cmd pointer - p->cmd can be NULL if process was created
    // without a command
    if (p->cmd) {
      strncpy(ulist[i].cmd, p->cmd, sizeof(ulist[i].cmd) - 1);
      ulist[i].cmd[sizeof(ulist[i].cmd) - 1] = '\0';  // Ensure null termination
    } else {
      ulist[i].cmd[0] = '\0';  // Empty string if cmd is NULL
    }
  }

  pthread_mutex_unlock(&proc_lock);
  free(klist);

  *out = ulist;
  P_ERRNO = P_OK;
  return count;
}

// Wrapper structure to pass function, argv, and file descriptors
typedef struct {
  void* (*func)(void*);
  char** argv;
  int fd0;
  int fd1;
  bool close_fd0;
  bool close_fd1;
} spawn_wrapper_t;

// Wrapper function that sets up file descriptors and calls the actual function
static void* spawn_wrapper(void* arg) {
  spawn_wrapper_t* wrapper = (spawn_wrapper_t*)arg;

  // Store file descriptors in PCB - they will be used by commands
  // Note: We don't use dup2 because it only works on host file descriptors,
  // but PennOS file descriptors (from s_open) are indices into the PennOS
  // open file table, not host file descriptors.
  pcb_t* self = k_proc_get_current();
  if (self) {
    self->fds[0] = wrapper->fd0;
    self->fds[1] = wrapper->fd1;
  }

  // Call the actual function
  void* result = wrapper->func(wrapper->argv);

  // Close redirected file descriptors after the command completes
  if (wrapper->close_fd0 && wrapper->fd0 != STDIN_FILENO &&
      wrapper->fd0 != STDOUT_FILENO && wrapper->fd0 != STDERR_FILENO) {
    s_close(wrapper->fd0);
  }
  if (wrapper->close_fd1 && wrapper->fd1 != STDIN_FILENO &&
      wrapper->fd1 != STDOUT_FILENO && wrapper->fd1 != STDERR_FILENO) {
    s_close(wrapper->fd1);
  }

  // Free the wrapper structure
  free(wrapper);

  return result;
}

pid_t s_spawn(void* (*func)(void*), char* argv[], int fd0, int fd1) {
  if (!func || !argv || !argv[0]) {
    P_ERRNO = P_EINVAL;
    return -1;
  }

  pcb_t* parent = k_proc_get_current();
  pcb_t* child = k_proc_create(parent);

  if (!child) {
    P_ERRNO = P_ENOMEM;
    return -1;
  }

  child->cmd = strdup(argv[0]);
  if (!child->cmd) {
    // Host OS error - use perror
    perror("strdup");
    P_ERRNO = P_ENOMEM;
    return -1;
  }

  if (strcmp(argv[0], "init") == 0 || strcmp(argv[0], "shell") == 0) {
    child->priority = 0;  // init or shell
  }

  // Store file descriptors in PCB
  child->fds[0] = fd0;
  child->fds[1] = fd1;

  // Create wrapper structure for file descriptor redirection
  spawn_wrapper_t* wrapper = malloc(sizeof(spawn_wrapper_t));
  if (!wrapper) {
    // Host OS error - use perror
    perror("malloc");
    P_ERRNO = P_ENOMEM;
    return -1;
  }
  wrapper->func = func;
  wrapper->argv = argv;
  wrapper->fd0 = fd0;
  wrapper->fd1 = fd1;
  wrapper->close_fd0 = true;
  wrapper->close_fd1 = true;

  // Create thread (initially suspended)
  // Use wrapper function that sets up file descriptors before calling func
  int r = spthread_create(&child->thread, NULL, spawn_wrapper, wrapper);
  if (r != 0) {
    free(wrapper);
    P_ERRNO = P_EAGAIN;  // Thread creation failed
    return -1;
  }

  // Add to scheduler - the scheduler will continue the thread when it's ready
  // to run
  scheduler_add_process(child);
  P_ERRNO = P_OK;
  return child->pid;
}

// Variant of s_spawn that preserves the provided file descriptors; the child
// process may use them, but spawn_wrapper will not close them when the
// command completes. The caller (e.g., the shell running a script) is
// responsible for closing these fds when appropriate.
pid_t s_spawn_noclose(void* (*func)(void*), char* argv[], int fd0, int fd1) {
  if (!func || !argv || !argv[0]) {
    P_ERRNO = P_EINVAL;
    return -1;
  }

  pcb_t* parent = k_proc_get_current();
  pcb_t* child = k_proc_create(parent);

  if (!child) {
    P_ERRNO = P_ENOMEM;
    return -1;
  }

  child->cmd = strdup(argv[0]);
  if (!child->cmd) {
    // Host OS error - use perror
    perror("strdup");
    P_ERRNO = P_ENOMEM;
    return -1;
  }

  if (strcmp(argv[0], "init") == 0 || strcmp(argv[0], "shell") == 0) {
    child->priority = 0;  // init or shell
  }

  child->fds[0] = fd0;
  child->fds[1] = fd1;

  spawn_wrapper_t* wrapper = malloc(sizeof(spawn_wrapper_t));
  if (!wrapper) {
    // Host OS error - use perror
    perror("malloc");
    P_ERRNO = P_ENOMEM;
    return -1;
  }
  wrapper->func = func;
  wrapper->argv = argv;
  wrapper->fd0 = fd0;
  wrapper->fd1 = fd1;
  wrapper->close_fd0 = false;
  wrapper->close_fd1 = false;

  int r = spthread_create(&child->thread, NULL, spawn_wrapper, wrapper);
  if (r != 0) {
    free(wrapper);
    P_ERRNO = P_EAGAIN;
    return -1;
  }

  scheduler_add_process(child);
  P_ERRNO = P_OK;
  return child->pid;
}

// ---------------------------------------------------------------------------
// WAITPID
// ---------------------------------------------------------------------------

/**
 * @brief Helper function to encode exit_status into waitpid status format.
 *
 * @param exit_status The exit_status from the PCB
 * @return Encoded status value for waitpid
 */
static int encode_waitpid_status(int exit_status) {
  // If exit_status >= P_EXIT_STATUS_SIGNAL_BASE, it was killed by signal
  // (exit_status = P_EXIT_STATUS_SIGNAL_BASE + signal_number)
  // Otherwise, it's a normal exit
  if (exit_status >= P_EXIT_STATUS_SIGNAL_BASE) {
    // Killed by signal: extract signal number
    int signal_num = exit_status - P_EXIT_STATUS_SIGNAL_BASE;
    return P_STATUS_SIGNALED_BIT |
           (signal_num &
            0xFF);  // Bit 9 = 1 (signaled), lower 8 bits = signal number
  } else {
    // Normal exit: status = exit_status (bits 8-9 are 0)
    return exit_status & 0xFF;  // Ensure only lower 8 bits
  }
}

pid_t s_waitpid(pid_t pid, int* status, bool nohang) {
  pcb_t* self = k_proc_get_current();
  if (!self) {
    P_ERRNO = P_ESRCH;
    return -1;
  }

  while (1) {
    pthread_mutex_lock(&proc_lock);

    pcb_t* child = NULL;

    if (pid == -1) {
      // Wait for any direct child that is a zombie (search child list)
      pcb_t* current_child = self->child_head;
      while (current_child) {
        if (current_child->state == ZOMBIED) {
          child = current_child;
          break;
        }
        current_child = current_child->child_next;
      }
    } else {
      // Wait for specific child
      child = k_proc_lookup(pid);
      // Verify it's actually a direct child
      if (child && child->ppid != self->pid) {
        child = NULL;  // Not our child
      }
    }

    // If found a zombie child, reap it immediately
    if (child && child->state == ZOMBIED) {
      pid_t reaped_pid = child->pid;
      int exit_status = child->exit_status;
      if (status) {
        *status = encode_waitpid_status(exit_status);
      }

      // Log WAITED event - successfully reaped a zombie
      logger_event_waited(scheduler_get_tick(), child, self->pid);

      // Unlock before destroying - k_proc_destroy will lock the mutex itself
      pthread_mutex_unlock(&proc_lock);
      k_proc_destroy(child);

      P_ERRNO = P_OK;
      return reaped_pid;
    }

    // Non-blocking (nohang) handling: no zombie found above
    //  - If there are still children, return 0 (no state change yet)
    //  - If there are no children at all, return -1 with ECHILD
    if (nohang) {
      if (pid == -1) {
        // Check if the calling process still has any children
        // Use child_head list for efficiency
        bool has_child = (self->child_head != NULL);

        if (!has_child) {
          // No children at all
          pthread_mutex_unlock(&proc_lock);
          P_ERRNO = P_ECHILD;
          return -1;
        }
      } else {
        // Waiting on a specific child: if it doesn't exist or is not our child,
        // report ECHILD
        if (!child) {
          pthread_mutex_unlock(&proc_lock);
          P_ERRNO = P_ECHILD;
          return -1;
        }
      }

      // We have at least one child, but none is a zombie yet

      // 1. maybe error is it was not able to find zombied children?
      pthread_mutex_unlock(&proc_lock);
      P_ERRNO = P_OK;  // No error, just no state change yet
      return 0;        // Don't log WAITED
    }

    // Blocking wait and no zombie ready: if waiting on a specific child
    // that is STOPPED (e.g., due to Ctrl-Z), report this state change
    // without reaping it.
    if (pid != -1 && child && child->state == STOPPED) {
      pid_t stopped_pid = child->pid;
      if (status)
        *status = P_STATUS_STOPPED_BIT;  // Bit 8 = 1 (stopped)
      pthread_mutex_unlock(&proc_lock);
      P_ERRNO = P_OK;
      return stopped_pid;
    }

    // Check if we have a child that is RUNNING/READY (not zombie)
    // If so, we need to block
    if (pid == -1) {
      // Check if any direct child is still running
      // Use child_head list for efficiency
      bool has_running_child = false;
      pcb_t* current_child = self->child_head;
      while (current_child) {
        if (current_child->state != ZOMBIED) {
          has_running_child = true;
          break;
        }
        current_child = current_child->child_next;
      }
      if (!has_running_child) {
        // No children to wait for
        // Special case: INIT (PID 1) should keep waiting for orphans that might
        // be reparented
        if (self->pid == 1) {
          // INIT should block and wait for children (including orphans that
          // will be reparented) Don't return ECHILD - just block and wait
        } else {
          // Other processes: no children means error
          pthread_mutex_unlock(&proc_lock);
          P_ERRNO = P_ECHILD;
          return -1;  // Error - don't log WAITED
        }
      }
    } else {
      // Check if specific child exists and is not a zombie
      if (!child) {
        // Child doesn't exist or is not our child
        pthread_mutex_unlock(&proc_lock);
        P_ERRNO = P_ECHILD;
        return -1;  // Error - don't log WAITED
      }
      if (child->state == ZOMBIED) {
        // Should have been handled above, but just in case - reap it now
        pid_t reaped_pid = child->pid;
        int exit_status = child->exit_status;
        if (status) {
          *status = encode_waitpid_status(exit_status);
        }
        logger_event_waited(scheduler_get_tick(), child, self->pid);

        // Unlock before destroying - k_proc_destroy will lock the mutex itself
        pthread_mutex_unlock(&proc_lock);
        k_proc_destroy(child);

        P_ERRNO = P_OK;
        return reaped_pid;
      }
      // Child exists and is RUNNING/READY, so we block
    }

    // Block until child state changes (no zombie ready yet - don't log WAITED)
    self->state = BLOCKED;
    scheduler_remove_process(self);  // Remove from run queue while blocked

    // Wait on this process's own child_changed condition variable.
    // pthread_cond_wait atomically unlocks proc_lock, waits, then re-locks
    // it before returning. This prevents races between state updates in
    // k_proc_mark_zombie / k_proc_cleanup and our checks above.
    pthread_cond_wait(&self->child_changed, &proc_lock);

    // We've been woken up - set state back to RUNNING and re-queue
    self->state = RUNNING;
    scheduler_add_process(self);  // Add back to run queue when woken up

    // After waking up, check if waiting for a specific child that is now
    // STOPPED (This handles the case where a child becomes STOPPED while we
    // were blocked)
    if (pid != -1 && child && child->state == STOPPED) {
      pid_t stopped_pid = child->pid;
      if (status)
        *status = P_STATUS_STOPPED_BIT;  // Bit 8 = 1 (stopped)
      pthread_mutex_unlock(&proc_lock);
      P_ERRNO = P_OK;
      return stopped_pid;
    }

    pthread_mutex_unlock(&proc_lock);

    // Yield to scheduler so it can continue its loop
    spthread_suspend_self();

    // Loop back to check for zombies again
    // The scheduler will schedule us again when we're in the run queue
  }
}

// ---------------------------------------------------------------------------
// KILL
// ---------------------------------------------------------------------------
// Handle PennOS internal signals (P_SIGSTOP, P_SIGCONT, P_SIGTERM)
// Note: This is NOT using host OS signals - these are internal PennOS signals
// Host OS signals (like SIGINT) are handled separately and converted to PennOS
// signals

int s_kill(pid_t pid, int sig) {
  pthread_mutex_lock(&proc_lock);

  pcb_t* process = k_proc_lookup(pid);
  if (!process) {
    pthread_mutex_unlock(&proc_lock);
    P_ERRNO = P_ESRCH;
    return -1;
  }

  logger_event_signaled(scheduler_get_tick(), process);

  if (sig == P_SIGSTOP) {
    // Capture the previous state so we can handle RUNNING vs BLOCKED
    // appropriately without racing against our own updates.
    proc_state_t prev_state = process->state;

    // Only act if the process is not already STOPPED or ZOMBIED.
    if (prev_state != STOPPED && prev_state != ZOMBIED) {
      if (prev_state == RUNNING) {
        // safe: thread is not blocked in s_sleep
        process->state = STOPPED;
        scheduler_remove_process(process);
        logger_event_stopped(scheduler_get_tick(), process);

        // Notify this process's parent that its state changed to STOPPED.
        pcb_t* parent = k_proc_lookup(process->ppid);
        if (parent) {
          pthread_cond_signal(&parent->child_changed);
        }
        pthread_mutex_unlock(&proc_lock);

        // suspend only after dropping proc_lock
        spthread_suspend(process->thread);
        P_ERRNO = P_OK;
        return 0;
      } else if (prev_state == BLOCKED) {
        // sleeping in s_sleep
        process->state = STOPPED;
        logger_event_stopped(scheduler_get_tick(), process);

        // Notify this process's parent that its state changed to STOPPED.
        pcb_t* parent = k_proc_lookup(process->ppid);
        if (parent) {
          pthread_cond_signal(&parent->child_changed);
        }
        pthread_mutex_unlock(&proc_lock);
        P_ERRNO = P_OK;
        return 0;
      }
    }
    // Process already STOPPED or ZOMBIED - no action needed
    pthread_mutex_unlock(&proc_lock);
    P_ERRNO = P_OK;
    return 0;
  }

  if (sig == P_SIGCONT) {
    // Continue a stopped process: set state to RUNNING and add to scheduler
    if (process->state == STOPPED) {
      process->state = RUNNING;
      scheduler_add_process(process);
      logger_event_continued(scheduler_get_tick(), process);
      // Resume the thread
      spthread_continue(process->thread);
    }
    pthread_mutex_unlock(&proc_lock);
    P_ERRNO = P_OK;
    return 0;
  }

  if (sig == P_SIGTERM) {
    // Terminate the process: mark as zombie and reparent children to INIT
    // Remove from scheduler queue while holding lock
    scheduler_remove_process(process);

    // Unlock before calling k_proc_mark_zombie (it locks internally)
    pthread_mutex_unlock(&proc_lock);

    // Mark as zombie and reparent children to INIT
    // Use exit_status = P_EXIT_STATUS_SIGNAL_BASE + signal_number to indicate
    // killed by signal. This allows distinguishing from normal exit with
    // status 1. P_SIGTERM = 3, so exit_status = P_EXIT_STATUS_SIGNAL_BASE + 3 =
    // 259
    k_proc_mark_zombie(process, P_EXIT_STATUS_SIGNAL_BASE + P_SIGTERM);

    // Cancel the thread (this will cause it to exit)
    spthread_cancel(process->thread);

    P_ERRNO = P_OK;
    return 0;
  }

  // Unknown signal
  pthread_mutex_unlock(&proc_lock);
  P_ERRNO = P_EINVAL;
  return -1;
}

// ---------------------------------------------------------------------------
// EXIT
// ---------------------------------------------------------------------------

void s_exit(int status) {
  pcb_t* self = k_proc_get_current();
  if (!self)
    return;

  // Unlink from run queues before marking as zombie
  scheduler_remove_process(self);

  // Mark as zombie, store exit status, and notify waiting parents
  k_proc_mark_zombie(self, status);
  logger_event_exited(scheduler_get_tick(), self);

  // voluntarily suspend until scheduler cleans us up
  spthread_suspend_self();

  // never returns
  while (1) {
  }
}

int s_nice(pid_t pid, int prio) {
  pthread_mutex_lock(&proc_lock);

  if (prio < 0 || prio > 2) {
    pthread_mutex_unlock(&proc_lock);
    P_ERRNO = P_EINVAL;
    return -1;
  }

  pcb_t* p = k_proc_lookup(pid);
  if (!p) {
    pthread_mutex_unlock(&proc_lock);
    P_ERRNO = P_ESRCH;
    return -1;
  }

  // Modify only if priority changes
  if (p->priority == prio) {
    pthread_mutex_unlock(&proc_lock);
    P_ERRNO = P_OK;
    return 0;
  }

  // Update priority
  p->priority = prio;

  // Requeue only if RUNNABLE
  if (p->state == RUNNING) {
    scheduler_requeue_proc(p);  // put it into the right priority queue
  }

  pthread_mutex_unlock(&proc_lock);
  P_ERRNO = P_OK;
  return 0;
}

// Cleanup handler for s_sleep to ensure that proc_lock is always released
// even if the sleeping thread is cancelled (e.g., via s_kill +
// spthread_cancel).
static void s_sleep_cleanup(void* arg) {
  (void)arg;
  pthread_mutex_unlock(&proc_lock);
}

void s_sleep(unsigned int ticks) {
  if (ticks == 0)
    return;

  pcb_t* self = k_proc_get_current();

  pthread_mutex_lock(&proc_lock);

  int start = scheduler_get_tick();
  int target = start + ticks;

  self->state = BLOCKED;
  scheduler_remove_process(self);  // Remove from run queue while blocked

  // If this thread is cancelled while waiting, the cleanup handler will run
  // after pthread_cond_wait reacquires proc_lock, ensuring we don't leave
  // proc_lock locked by a dead thread.
  pthread_cleanup_push(s_sleep_cleanup, NULL);
  while (scheduler_get_tick() < target) {
    pthread_cond_wait(&sleep_cond, &proc_lock);
  }
  pthread_cleanup_pop(0);

  self->state = RUNNING;
  pthread_mutex_unlock(&proc_lock);
  scheduler_requeue_proc(self);
}

int s_get_stdin_fd(void) {
  pcb_t* self = k_proc_get_current();
  if (!self) {
    P_ERRNO = P_ESRCH;
    return -1;
  }
  if (self->fds[0] != STDIN_FILENO) {
    return self->fds[0];
  }
  return STDIN_FILENO;
}

int s_get_stdout_fd(void) {
  pcb_t* self = k_proc_get_current();
  if (!self) {
    P_ERRNO = P_ESRCH;
    return -1;
  }
  if (self->fds[1] != STDOUT_FILENO) {
    return self->fds[1];
  }
  return STDOUT_FILENO;
}
