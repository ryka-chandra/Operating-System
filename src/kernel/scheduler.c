/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Implementation of a weighted priority scheduler using a 1.5x
 * priority ratio (weights: 225, 150, 100 for priorities 0, 1, 2 respectively).
 *          Implements preemptive round-robin scheduling with 100ms time slices,
 *          manages three priority queues, handles process
 * suspension/resumption, and coordinates with the process management system for
 * state transitions.
 */

#include "scheduler.h"
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>
#include "../logger.h"
#include "../sys/sprocess.h"
#include "../user/shell.h"
#include "kprocess.h"

// Global shutdown flag set by the shell (Ctrl+D / logout)
extern volatile sig_atomic_t shutdown_flag;

// Current process pointer from kprocess.c - cleared when process is destroyed
extern pcb_t* current_proc;

/*
 Weighted priority scheduler implementing the required 1.5x rule.
 Relative weights (float):  priority 0 = 2.25, priority 1 = 1.5, priority 2
 = 1.0 Scaled integer weights (×100): 225, 150, 100
*/

static pcb_t* q_head[3] = {NULL, NULL, NULL};
static pcb_t* q_tail[3] = {NULL, NULL, NULL};

static long long acc[3] = {0, 0, 0};
static const int weights[3] = {225, 150, 100};
// static const int total_weight = 225 + 150 + 100;

static sigset_t suspend_mask;
static volatile sig_atomic_t tick_flag = 0;
static pthread_mutex_t tick_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned long tick_count = 0;

static int last_pid = -1;

// empty alarm handler (we only use it to wake up sigsuspend)
static void alarm_handler(int sig) {
  (void)sig;
  tick_flag = 1;
}

// Helper: append process p to the tail of priority queue p->priority
static void enqueue_proc(pcb_t* p) {
  int pr = p->priority;
  p->sched_next = NULL;
  if (q_tail[pr] == NULL) {
    q_head[pr] = q_tail[pr] = p;
  } else {
    q_tail[pr]->sched_next = p;
    q_tail[pr] = p;
  }
}

// Helper: pop head of priority queue `pr`; returns NULL if empty
static pcb_t* dequeue_head_pr(int pr) {
  pcb_t* h = q_head[pr];
  if (!h)
    return NULL;
  q_head[pr] = h->sched_next;
  if (q_head[pr] == NULL)
    q_tail[pr] = NULL;
  h->sched_next = NULL;
  return h;
}

// Peek the tick value the next scheduled process will run on
static int next_tick_value(void) {
  pthread_mutex_lock(&tick_lock);
  int next = (int)(tick_count + 1);
  pthread_mutex_unlock(&tick_lock);
  return next;
}

// Update global tick counter and wake sleepers once a tick elapses
static void mark_tick_elapsed(void) {
  pthread_mutex_lock(&tick_lock);
  tick_count++;
  pthread_mutex_unlock(&tick_lock);
  pthread_cond_broadcast(&sleep_cond);
}

// Initialize the scheduler: set the timer and SIGALRM handler
void scheduler_init(void) {
  // set SIGALRM handler
  // NOTE: Do NOT use SA_RESTART - we want system calls like read() to be
  // interrupted by SIGALRM so the scheduler can suspend processes
  struct sigaction sa;
  sa.sa_handler = alarm_handler;
  sigemptyset(&sa.sa_mask);
  sa.sa_flags = 0;  // No SA_RESTART - allow interrupts
  if (sigaction(SIGALRM, &sa, NULL) < 0) {
    perror("sigaction");
    exit(1);
  }

  // ensure SIGALRM is not blocked by default in this thread
  sigset_t alarmset;
  sigemptyset(&alarmset);
  sigaddset(&alarmset, SIGALRM);
  pthread_sigmask(SIG_UNBLOCK, &alarmset, NULL);

  // prepare mask for sigsuspend: block everything except SIGALRM
  sigfillset(&suspend_mask);
  sigdelset(&suspend_mask, SIGALRM);

  // set 100ms timer
  struct itimerval it;
  it.it_interval.tv_sec = 0;
  it.it_interval.tv_usec = 100000;  // 100 ms
  it.it_value = it.it_interval;
  if (setitimer(ITIMER_REAL, &it, NULL) < 0) {
    perror("setitimer");
    exit(1);
  }
}

/**
 * Add a process to the scheduler's run queues.
 * 
 * To maintain the invariant that each runnable process is in at most one
 * queue, we always detach it from any existing queue first.
 */
void scheduler_add_process(pcb_t* p) {
  if (!p) {
    return;
  }
  if (p->priority < 0 || p->priority > 2) {
    p->priority = 1;
  }

  scheduler_remove_process(p);
  enqueue_proc(p);
}


/**
 * Remove a process from whichever run queue it is currently in.
 * 
 * We cannot trust p->priority here, because callers like s_nice()
 * may have already changed the priority field before requeuing.
 * So we scan all three queues and unlink p if found.
 */
void scheduler_remove_process(pcb_t* p) {
  if (!p) return;

  for (int pr = 0; pr < 3; pr++) {
    pcb_t *it = q_head[pr], *prev = NULL;
    while (it) {
      if (it == p) {
        if (prev) {
          prev->sched_next = it->sched_next;
        } else {
          q_head[pr] = it->sched_next;
        }
        if (q_tail[pr] == it) {
          q_tail[pr] = prev;
        }
        it->sched_next = NULL;
        return;
      }
      prev = it;
      it = it->sched_next;
    }
  }
}

// The main scheduling loop: runs forever
void scheduler_run(void) {
  sigset_t wait_mask = suspend_mask;
  while (!shutdown_flag) {
    extern volatile sig_atomic_t sigint_flag;
    extern volatile sig_atomic_t sigtstp_flag;
    extern volatile pid_t shell_foreground_pid;

    if (sigint_flag) {  // ctrl C handling - kill foreground process
      sigint_flag = 0;

      if (shell_foreground_pid > 0) {
        s_kill(shell_foreground_pid, P_SIGTERM);
      }
    }
    if (sigtstp_flag) {  // ctrl Z handling - stop foreground process
      sigtstp_flag = 0;

      if (shell_foreground_pid > 0) {
        s_kill(shell_foreground_pid, P_SIGSTOP);
      }
    }
    // if all queues empty: idle, but keep advancing ticks so sleepers wake up
    if (!(q_head[0] || q_head[1] || q_head[2])) {
      // Wait for the next timer tick
      while (!tick_flag)
        sigsuspend(&wait_mask);

      tick_flag = 0;
      mark_tick_elapsed();
      continue;
    }

    // advance accumulators by weights
    for (int i = 0; i < 3; i++) {
      if (!q_head[i])
        continue;
      acc[i] += weights[i];
    }

    // choose priority with largest acc and non-empty queue
    int chosen = -1;
    long long best = LLONG_MIN;
    int active_total = 0;

    for (int i = 0; i < 3; i++) {
      if (!q_head[i])
        continue;
      active_total += weights[i];
      if (acc[i] > best) {
        best = acc[i];
        chosen = i;
      }
    }
    if (chosen == -1) {
      sigsuspend(&wait_mask);
      continue;
    }

    acc[chosen] -= active_total;

    // pick process from chosen queue (round-robin)
    pcb_t* proc = dequeue_head_pr(chosen);
    if (!proc)
      continue;

    if (proc->state == BLOCKED || proc->state == ZOMBIED ||
        proc->state == STOPPED) {
      // should not happen often (queues should avoid blocked/zombied/stopped),
      // but skip safely
      continue;
    }
    proc->state = RUNNING;

    logger_log_schedule(next_tick_value(), proc, chosen);
    last_pid = proc->pid;

    k_proc_set_current(proc);
    spthread_continue(proc->thread);

    // Wait for next timer tick
    while (!tick_flag)
      sigsuspend(&wait_mask);

    tick_flag = 0;
    mark_tick_elapsed();

    if (current_proc != proc) {
      // Process was destroyed (current_proc was cleared in k_proc_destroy)
      continue;
    }

    // Verify process still exists in the process list by checking its PID
    pthread_mutex_lock(&proc_lock);
    pcb_t* verify = k_proc_lookup(proc->pid);
    pthread_mutex_unlock(&proc_lock);
    
    if (!verify || verify != proc) {
      // Process was destroyed or PID was reused
      continue;
    }

    // on tick return, check if process is still runnable or blocked/stopped. 
    // If not runnable, skip suspend
    if (proc->state == BLOCKED || proc->state == ZOMBIED ||
        proc->state == STOPPED) {
      continue;
    }

    // Process is still running so we can suspend it
    int suspend_ret = spthread_suspend(proc->thread);

    if (current_proc != proc) {
      continue;
    }

    // Check if suspend failed because thread is dead (ESRCH)
    // This can happen when a process function returns without calling s_exit()
    if (suspend_ret == ESRCH && proc->state == RUNNING) {
      scheduler_remove_process(proc);
      k_proc_mark_zombie(proc, 0);
      continue;
    }

    if (proc->state == RUNNING)
      enqueue_proc(proc);
  }
}

int scheduler_get_tick(void) {
  pthread_mutex_lock(&tick_lock);
  int current = (int)tick_count;
  pthread_mutex_unlock(&tick_lock);
  return current;
}

void scheduler_requeue_proc(pcb_t* p) {
  scheduler_remove_process(p);
  enqueue_proc(p);
}

int scheduler_get_last_pid(void) {
  return last_pid;
}

void scheduler_step_one(void) {
  sigset_t wait_mask = suspend_mask;

  if (!(q_head[0] || q_head[1] || q_head[2])) {
    sigsuspend(&wait_mask);
    return;
  }

  for (int i = 0; i < 3; i++)
    acc[i] += weights[i];

  int chosen = -1;
  long long best = LLONG_MIN;
  int active_total = 0;

  for (int i = 0; i < 3; i++) {
    if (!q_head[i]) {
      continue;
    }
    active_total += weights[i];
    if (acc[i] > best) {
      best = acc[i];
      chosen = i;
    }
  }

  if (chosen == -1) {
    sigsuspend(&wait_mask);
    return;
  }

  acc[chosen] -= active_total;

  pcb_t* proc = dequeue_head_pr(chosen);
  if (!proc)
    return;

  if (proc->state != RUNNING)
    return;

  logger_log_schedule(next_tick_value(), proc, chosen);
  last_pid = proc->pid;

  spthread_continue(proc->thread);
  while (!tick_flag)
    sigsuspend(&wait_mask);
  tick_flag = 0;
  mark_tick_elapsed();

  spthread_suspend(proc->thread);

  /* If the process didn’t block, stop, or exit during its quantum,
   * put it at tail of its priority queue*/
  if (proc->state == RUNNING)
    enqueue_proc(proc);
}
