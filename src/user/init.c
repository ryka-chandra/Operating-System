/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Implementation of the init process (PID 1). Spawns the shell process
 *          and continuously waits for and reaps all zombie children, including
 *          orphaned processes that have been reparented to init. Acts as the
 *          root of the process tree and ensures proper cleanup of all terminated
 *          processes.
 */

#define _GNU_SOURCE
#include <unistd.h>
#include "kernel/kprocess.h"
#include "kernel/scheduler.h"
#include "logger.h"
#include "shell.h"
#include "sys/sprocess.h"

void* init_main(void* arg) {
  pcb_t* self = k_proc_get_current();
  if (!self)
    return NULL;

  char* argv[] = {"shell", NULL};

  // spawn shell
  pid_t shell_pid = s_spawn(shell_main, argv, STDIN_FILENO, STDOUT_FILENO);
  logger_event_create(scheduler_get_tick(), k_proc_lookup(shell_pid));

  // ensure shell priority matches expected Demo 0 output (0)
  pcb_t* shell_pcb = k_proc_lookup(shell_pid);
  if (shell_pcb) {
    shell_pcb->priority = 0;
    scheduler_requeue_proc(shell_pcb);
  }

  // INIT waits for all children (including orphans that will be reparented)
  // simple wait loop - INIT must reap orphaned zombies
  while (1) {
    int status = 0;
    s_waitpid(-1, &status, false);
  }

  return NULL;
}
