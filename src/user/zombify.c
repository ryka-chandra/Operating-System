/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Implementation of the zombify test utility. Creates a child process
 *          that immediately exits, leaving it as a zombie until the parent
 *          explicitly waits for it (or the parent exits). Used for testing
 *          zombie process handling and waitpid functionality.
 */

#include "zombify.h"
#include "sys/sprocess.h"

#include <stddef.h>  // for NULL

// Child process function that immediately exits to become a zombie
void* zombie_child_main(void* arg) {
  (void)arg;  // argv not used

  s_exit(0);
  
  // Return NULL - the scheduler will handle cleanup
  // The process stays in the process list as a zombie until parent waits
  return NULL;
}

// Main zombify function: creates a child that becomes a zombie
void* zombify_main(void* arg) {
  (void)arg;  // argv not used

  // Create a child process that will become a zombie
  char* child_argv[] = {"zombie_child", NULL};
  pid_t child_pid = s_spawn(zombie_child_main, child_argv, 0, 1);

  if (child_pid < 0) {
    // Failed to create child
    return NULL;
  }

  // Give the child a chance to run and become a zombie
  // by doing a short busy wait (yields to scheduler)
  for (volatile int i = 0; i < 1000000; i++) {
    // Busy wait - allows scheduler to run child
  }

  // Don't call s_waitpid() - this leaves the child as a zombie
  // The parent (zombify) continues running
  // Use a simple busy loop to keep the process alive (like the busy command)
  while (1) {
    // Do nothing - just keep the process alive
  }

  return NULL;
}
