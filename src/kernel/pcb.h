/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Defines the Process Control Block (PCB) structure and process state
 *          enumeration. The PCB contains all kernel-level state for a process,
 *          including identification, scheduling state, parent-child relationships,
 *          and I/O file descriptors.
 */

#ifndef PCB_H
#define PCB_H

#include "../util/spthread.h"

// PID reserved for the init process
#define INIT_PID 1

typedef enum { RUNNING, STOPPED, BLOCKED, ZOMBIED } proc_state_t;

typedef struct pcb {
  // Process Identification & Hierarchy
  pid_t pid;
  pid_t ppid;    // parent process PID
  int priority;  // 0,1,2


  // Scheduling & Execution Control
  proc_state_t state;  // RUNNING, STOPPED, BLOCKED, ZOMBIED
  spthread_t thread;

  // Process Information
  char* cmd;
  int exit_status;

  // Child Process Management
  struct pcb* child_head;  // head of a linked list of all children of this process
  struct pcb* child_next;  // linked list pointer for each child to point to its
                           // next sibling (or NULL if it's the last).
  // Condition variable used by this process to wait for state changes in its
  // children (e.g., exit or stop). Parents block on their own child_changed
  // condvar; children never wait on this.
  pthread_cond_t child_changed;

  // Process List Management
  struct pcb* next;        // master list of all processes, always exists, order
                           // doesn't matter
  struct pcb* sched_next;  // scheduler’s run queues, is in exactly one run
                           // queue only while RUNNABLE.

  // I/O
  int fds[3];
} pcb_t;

#endif  // PCB_H
