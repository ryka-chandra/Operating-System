/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Main entry point for the PennOS operating system. Initializes the
 *          scheduler, sets up signal handlers, mounts the filesystem (if
 *          provided), creates the init process, and starts the scheduler loop.
 *          Handles conversion of host OS signals (SIGINT, SIGTSTP) to PennOS
 *          internal signals for process control.
 */

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "./kernel/kprocess.h"
#include "./kernel/scheduler.h"
#include "./logger.h"
#include "./user/shell.h"
#include "./util/spthread.h"
#include "sys/p_errno.h"
#include "sys/s_fs.h"
#include "sys/sprocess.h"
#include "user/init.h"

volatile sig_atomic_t sigint_flag = 0;
volatile sig_atomic_t sigtstp_flag = 0;
volatile sig_atomic_t shutdown_flag = 0;

// Host OS signal handler for SIGINT (Ctrl+C)
// This handles host OS signals and converts them to PennOS internal signals
static void sigint_handler(int sig) {
  (void)sig;  // unused
  const char new_line = '\n';
  write(STDOUT_FILENO, &new_line, 1);
  sigint_flag = 1;
}

// Host OS signal handler for SIGTSTP (Ctrl+Z)
// Convert host SIGTSTP into a PennOS internal stop signal (P_SIGSTOP)
static void sigtstp_handler(int sig) {
  (void)sig;  // unused
  const char new_line = '\n';
  write(STDOUT_FILENO, &new_line, 1);
  sigtstp_flag = 1;
}

// Host OS signal handler for notifications from PennOS processes that a child
// of the shell has exited. This is delivered via SIGUSR2 to the shell thread
// so that blocking read() calls can be interrupted with EINTR.
static void sigusr2_handler(int sig) {
  (void)sig;  // unused
}

int main(int argc, char* argv[]) {
  init_logger("pennos.log");
  scheduler_init();

  // Set up SIGINT handler in main process to kill foreground processes
  struct sigaction sa;
  sa.sa_handler = sigint_handler;
  sigemptyset(&sa.sa_mask);
  sa.sa_flags = 0;  // No SA_RESTART - we want to interrupt system calls
  sigaction(SIGINT, &sa, NULL);

  // Set up SIGTSTP handler (Ctrl+Z) to stop foreground processes
  struct sigaction sa_tstp;
  sa_tstp.sa_handler = sigtstp_handler;
  sigemptyset(&sa_tstp.sa_mask);
  sa_tstp.sa_flags = 0;
  sigaction(SIGTSTP, &sa_tstp, NULL);

  // Set up SIGUSR2 handler used by the kernel to notify the shell when one
  // of its PennOS children exits, so that read() can be interrupted.
  struct sigaction sa_usr2;
  sa_usr2.sa_handler = sigusr2_handler;
  sigemptyset(&sa_usr2.sa_mask);
  sa_usr2.sa_flags = 0;  // No SA_RESTART - we want read() to get EINTR
  sigaction(SIGUSR2, &sa_usr2, NULL);

  // If a filesystem name is provided as argument, mount it
  if (argc > 1) {
    const char* fs_name = argv[1];
    if (s_mount(fs_name) < 0) {
      // If mount fails, print error but continue (user can mount manually)
      fprintf(stderr, "pennos: failed to mount filesystem '%s': ", fs_name);
      u_perror(NULL);
      // Continue anyway - user can mount manually in shell
    }
  }

  // Create the init process (PID 1) using s_spawn(init_main)
  // Note: s_spawn will handle NULL parent (when called from main,
  // k_proc_get_current returns NULL)
  char* init_argv[] = {"init", NULL};
  pid_t init_pid = s_spawn(init_main, init_argv, STDIN_FILENO, STDOUT_FILENO);
  if (init_pid < 0) {
    u_perror("pennos");
    exit(1);
  }

  // Log the creation of init process
  logger_event_create(scheduler_get_tick(), k_proc_lookup(init_pid));

  // Hands control over to the scheduler loop
  // After this point, main() never runs user code directly again
  // Everything is done in spthreads representing "processes"
  scheduler_run();

  close_logger();
  return 0;
}
