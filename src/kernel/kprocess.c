/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Implementation of kernel-level process management functions.
 *          Handles process creation, destruction, PID allocation, process
 *          lookup, zombie state management, child reparenting to INIT, and
 *          global process list operations. Maintains parent-child relationships
 *          and synchronization primitives for process coordination.
 */

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../logger.h"
#include "../util/spthread.h"
#include "kprocess.h"
#include "pcb.h"
#include "scheduler.h"

// ---------------------------------------------------------------------------
// GLOBAL PROCESS LIST + LOCK
// ---------------------------------------------------------------------------

static pcb_t* proc_head = NULL;
pthread_mutex_t proc_lock = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t sleep_cond = PTHREAD_COND_INITIALIZER;

// Current process pointer - must be cleared when process is destroyed
// to prevent scheduler from accessing freed memory
// Exported (non-static) so scheduler can check if process was destroyed
pcb_t* current_proc = NULL;

// ---------------------------------------------------------------------------
// HELPER FUNCTIONS
// ---------------------------------------------------------------------------

/*
Allocates pid in ascending order (1,2,3,4...)
*/
static pid_t allocate_pid(void) {
  static pid_t next = 1;
  return next++;
}

/*
Traverses global process linked list to find number of processes
*/
static int k_proc_count(void) {
  int c = 0;
  pcb_t* p = proc_head;
  while (p) {
    c++;
    p = p->next;
  }
  return c;
}

// ---------------------------------------------------------------------------
// GLOBAL LIST MANAGEMENT
// ---------------------------------------------------------------------------

static void k_proc_add(pcb_t* p) {
  p->next = proc_head;
  proc_head = p;
}

static void k_proc_remove(pcb_t* p) {
  pcb_t** it = &proc_head;

  while (*it) {
    if (*it == p) {
      *it = p->next;
      return;
    }
    it = &(*it)->next;
  }
}

// ---------------------------------------------------------------------------
// LOOKUP FUNCTIONS
// ---------------------------------------------------------------------------

/*
Returns a heap-allocated array of pcb_t*
*/
int k_proc_list(pcb_t*** out) {
  int count = k_proc_count();
  pcb_t** arr = malloc(sizeof(pcb_t*) * count);

  pcb_t* proc = proc_head;
  int i = 0;

  while (proc && i < count) {
    arr[i++] = proc;
    proc = proc->next;
  }

  *out = arr;
  return count;
}

/*
Traverse global process list to find process with given pid; return pcb
*/
pcb_t* k_proc_lookup(pid_t pid) {
  pcb_t* it = proc_head;
  while (it) {
    if (it->pid == pid)
      return it;
    it = it->next;
  }
  return NULL;
}

/*
  Look up the PCB by finding which process's thread matches the current
  pthread This avoids race conditions where current_proc is overwritten by
  other threads
*/
pcb_t* k_proc_get_current(void) {
  pthread_t current_thread = pthread_self();

  pthread_mutex_lock(&proc_lock);
  pcb_t* p = proc_head;
  while (p) {
    if (pthread_equal(p->thread.thread, current_thread)) {
      pthread_mutex_unlock(&proc_lock);
      return p;
    }
    p = p->next;
  }
  pthread_mutex_unlock(&proc_lock);

  // Fallback to global current_proc if thread lookup fails
  return current_proc;
}

void k_proc_set_current(pcb_t* p) {
  current_proc = p;
}

// ---------------------------------------------------------------------------
// PROCESS CREATION AND DESTRUCTION
// ---------------------------------------------------------------------------

pcb_t* k_proc_create(pcb_t* parent) {
  pcb_t* new_child_proc = calloc(1, sizeof(pcb_t));
  if (!new_child_proc) {
    return NULL;
  }

  // Initialize per-process child_changed condition variable used by this
  // process when acting as a parent waiting for its children.
  if (pthread_cond_init(&new_child_proc->child_changed, NULL) != 0) {
    free(new_child_proc);
    return NULL;
  }

  new_child_proc->pid = allocate_pid();
  new_child_proc->ppid = parent ? parent->pid : 0;
  new_child_proc->child_head = NULL;
  new_child_proc->child_next = NULL;

  new_child_proc->priority = 1;
  new_child_proc->state = RUNNING;
  new_child_proc->cmd = NULL;
  new_child_proc->sched_next = NULL;

  if (parent) {
    new_child_proc->fds[0] = parent->fds[0];
    new_child_proc->fds[1] = parent->fds[1];
    new_child_proc->fds[2] = parent->fds[2];
  } else {
    new_child_proc->fds[0] = STDIN_FILENO;   // 0
    new_child_proc->fds[1] = STDOUT_FILENO;  // 1
    new_child_proc->fds[2] = STDERR_FILENO;  // 2
  }

  pthread_mutex_lock(&proc_lock);
  if (parent) {
    // Add to parent's child list while holding proc_lock to avoid races with
    // waiters walking child_head.
    new_child_proc->child_next = parent->child_head;
    parent->child_head = new_child_proc;
  } else {
    new_child_proc->ppid = 0;
  }

  // Add to global process list while holding the same lock.
  k_proc_add(new_child_proc);
  pthread_mutex_unlock(&proc_lock);

  return new_child_proc;
}

void k_proc_destroy(pcb_t* p) {
  pthread_mutex_lock(&proc_lock);

  // Before destroying, reparent any children to INIT and log ORPHAN events
  // This happens after the parent has waited (or if there's no parent waiting)
  k_proc_cleanup(p);

  // Unlink this process from its parent's child list
  if (p) {
    pcb_t* parent = k_proc_lookup(p->ppid);
    if (parent) {
      pcb_t** it = &parent->child_head;
      while (*it) {
        if (*it == p) {
          *it = p->child_next;
          p->child_next = NULL;
          break;
        }
        it = &(*it)->child_next;
      }
    }
  }

  k_proc_remove(p);  // modifying global process linked list
  free(p->cmd);
  pthread_cond_destroy(&p->child_changed);
  free(p);
  pthread_mutex_unlock(&proc_lock);
}

// ---------------------------------------------------------------------------
// RE-PARENTING
// ---------------------------------------------------------------------------

// Cleanup function called when a process exits
// Reparents all children to INIT and logs ORPHAN events
// NOTE: Must be called with proc_lock held
void k_proc_cleanup(pcb_t* parent) {
  if (!parent)
    return;

  // Efficiently reparent all children using the child list
  bool reparented_to_init = false;
  pcb_t* init = k_proc_lookup(INIT_PID);  // Get init process

  // Traverse the child list starting from the first child
  pcb_t* child = parent->child_head;
  while (child) {
    // Save next sibling before we modify child->child_next
    pcb_t* next_sibling = child->child_next;

    // Update child's parent PID to init
    child->ppid = 1;
    logger_event_orphan(scheduler_get_tick(), child);
    reparented_to_init = true;

    // Remove child from parent's list
    child->child_next = NULL;

    // Add child to init's child list (if init exists)
    if (init) {
      child->child_next = init->child_head;
      init->child_head = child;
    }

    // Move to next sibling
    child = next_sibling;
  }

  // Clear the dying parent's child list
  parent->child_head = NULL;

  // If we reparented any child to INIT, broadcast to wake INIT up
  // INIT needs to know about new children (including orphans) so it can wait
  // for them (Note: k_proc_mark_zombie will also broadcast, but this ensures
  //  we wake INIT even if called from other contexts)
  if (reparented_to_init) {
    if (init) {
      pthread_cond_signal(&init->child_changed);
    }
  }
}

// ---------------------------------------------------------------------------
// ZOMBIE MARKING AND LOGGING (CALLED BY SCHEDULER OR EXIT PATH)
// ---------------------------------------------------------------------------

void k_proc_mark_zombie(pcb_t* p, int status) {
  pthread_mutex_lock(&proc_lock);

  p->state = ZOMBIED;
  p->exit_status = status;
  logger_event_zombie(scheduler_get_tick(), p);

  // Don't reparent children yet - wait for parent to wait first
  // k_proc_cleanup will be called in k_proc_destroy after parent has waited

  // Notify the real parent (SIGCHLD equivalent) if it exists.
  pcb_t* parent = k_proc_lookup(p->ppid);
  if (parent) {
    pthread_cond_signal(&parent->child_changed);
  }
  pthread_mutex_unlock(&proc_lock);

  // If the parent is the interactive shell, send it a host signal so that
  // a blocking read() on the terminal can be interrupted with EINTR.
  if (parent && parent->cmd && strcmp(parent->cmd, "shell") == 0) {
    pthread_kill(parent->thread.thread, SIGUSR2);
  }
}
