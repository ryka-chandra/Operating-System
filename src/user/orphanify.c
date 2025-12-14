/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Implementation of the orphanify test utility. Creates a child
 *          process that runs indefinitely, then the parent exits immediately.
 *          This causes the child to become an orphan, which gets reparented
 *          to init (PID 1). Used for testing orphan process handling and
 *          reparenting functionality.
 */

#include "orphanify.h"
#include "sys/sprocess.h"

#include <stddef.h>  // for NULL

// Child process that will become an orphan
void* orphan_child_main(void* arg) {
  (void)arg;  // argv not used

  volatile unsigned long x = 0;
  while (1) {
    x++;
  }

  return NULL;
}

// Main orphanify function: creates a child and exits immediately
void* orphanify_main(void* arg) {
  (void)arg;  // argv not used

  // Create a child process that will become an orphan
  char* child_argv[] = {"orphan_child", NULL};
  pid_t child_pid = s_spawn(orphan_child_main, child_argv, 0, 1);

  if (child_pid < 0) {
    // Failed to create child
    return NULL;
  }

  // Give the child a chance to start running
  for (volatile int i = 0; i < 1000000; i++) {
    // Busy wait - allows scheduler to run child
  }

  // Exit immediately - mark process as zombie
  // The child will be reparented to init by k_proc_cleanup when we exit
  s_exit(0);
  
  return NULL;
}
