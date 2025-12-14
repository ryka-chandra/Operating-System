/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Implementation of stress test utilities for PennOS. Provides test
 *          functions for stress testing process management (hang, nohang),
 *          recursive process creation (recur), and filesystem operations
 *          (crash). Used for system validation and stress testing under
 *          various load conditions.
 */

/******************************************************************************
 *                                                                            *
 *                             Author(s): Travis McGaha & Hannah Pan          *
 *                             Date(s):   04/17/20205 & 04/15/2021            *
 *                                                                            *
 ******************************************************************************/

#include "stress.h"

#include <signal.h>  // for kill(SIGKILL) to mimic crashing for one of the tests
#include <stdbool.h>
#include <stdio.h>
#include <stdio.h>   // just for snprintf
#include <stdlib.h>  // for malloc
#include <string.h>  // for memcpy and strlen
#include <time.h>    // for time()
#include <unistd.h>
#include "logger.h"   // Include logger.h first so PCB_H is defined before sprocess.h
#include "builtins.h" // for write_all

/******************************************************************************
 *                                                                            *
 * Replace syscalls.h with your own header file(s) for s_spawn and s_waitpid. *
 *                                                                            *
 ******************************************************************************/

#include "sys/s_fs.h"
#include "sys/sprocess.h"

// You can tweak the function signature to make it work.
static void* nap(void* arg) {
  s_sleep(1);  // sleep for 1 tick
  return NULL;
}

/*
 * The function below spawns 10 nappers named child_0 through child_9 and waits
 * on them. The wait is non-blocking if nohang is true, or blocking otherwise.
 *
 * You can tweak the function signature to make it work.
 */

static void* spawn(bool nohang) {
  char name[] = "child_0";
  char* argv[] = {name, NULL};
  int pid = 0;
  const int total = 10;
  int reaped = 0;

  // Spawn 10 nappers named child_0 through child_9.
  for (int i = 0; i < total; i++) {
    argv[0][sizeof name - 2] = '0' + i;

    const int id = s_spawn(nap, argv, STDIN_FILENO, STDOUT_FILENO);

    if (i == 0)
      pid = id;

    // can use dprintf to test without integrating fat
    dprintf(STDERR_FILENO, "%s was spawned\n", *argv);
  }

  // Wait on all children.
  while (reaped < total) {
    const int cpid = s_waitpid(-1, NULL, nohang);

    if (cpid < 0)  // no more waitable children (if block-waiting) or error
      break;

    // polling if nonblocking wait and no waitable children yet
    if (nohang && cpid == 0) {
      log_event("no waitable children - sleep for 9 ticks");
      s_sleep(9);  // 9 ticks
      continue;
    }

    // snprintf is ok: it just prints to a string
    char child_num_str[4];
    snprintf(child_num_str, 4, "%d", cpid - pid);

    // can use dprintf to test without integrating fat
    dprintf(STDERR_FILENO, "child_%d was reaped\n", cpid - pid);
    reaped++;
  }
  return NULL;
}

/*
 * The function below recursively spawns itself 26 times and names the spawned
 * processes Gen_A through Gen_Z. Each process is block-waited by its parent.
 *
 * You can tweak the function signature to make it work.
 */

static void* spawn_r(void* arg) {
  static int i = 0;

  int pid = 0;
  char name[] = "Gen_A";
  char* argv[] = {name, NULL};

  if (i < 26) {
    argv[0][sizeof name - 2] = 'A' + i++;

    pid = s_spawn(spawn_r, argv, STDIN_FILENO, STDOUT_FILENO);

    // can use dprintf to test without integrating fat
    dprintf(STDERR_FILENO, "%s was spawned\n", *argv);

    s_sleep(1);  // 1 tick
  }

  if (pid > 0 && pid == s_waitpid(pid, NULL, false)) {
    dprintf(STDERR_FILENO, "%s was reaped\n", *argv);
  }

  return NULL;
}

static char* gen_pattern_str() {
  size_t len = 5480;

  char pattern[9];
  pattern[8] = '\0';

  srand(time(NULL));

  for (size_t i = 0; i < 8; i++) {
    // random ascii printable character
    pattern[i] = (char)((rand() % 95) + 32);
  }

  char* str = malloc((len + 1) * sizeof(char));

  str[5480] = '\0';

  for (size_t i = 0; i < 5480; i += 8) {
    memcpy(&(str[i]), pattern, 8 * sizeof(char));
  }

  return str;
}

// you can change calls to s_write, s_unlink and s_open to match your
// implementation of these functions if needed.
static void crash_main() {
  const char* fname = "CRASHING.txt";
  s_unlink(fname);

  int fd = s_open(fname, F_WRITE);

  char* str = gen_pattern_str();

  const char* msg =
      "writing a string that consists of the following pattern 685 times to "
      "CRASHING.txt: ";
  write_all(STDERR_FILENO, msg, strlen(msg));
  write_all(STDERR_FILENO, str, 8);
  write_all(STDERR_FILENO, "\n", 1);

  // write the str to the file
  write_all(fd, str, 5480);

  msg = "crashing pennos. Our write should be safe in the file system.";
  write_all(STDERR_FILENO, msg, strlen(msg));

  msg = "We should see this file and this message in a hexdump of the fs\n";
  write_all(STDERR_FILENO, msg, strlen(msg));

  // Yes kill and signals are banned in PennOS.
  // The line below is an exception to mimic having pennos "crash"
  kill(0, SIGKILL);

  msg = "ERROR: PENNOS WAS SUPPOSED TO CRASH\n";
  write_all(STDERR_FILENO, msg, strlen(msg));
}

/******************************************************************************
 *                                                                            *
 * Add commands hang, nohang, recur, and crash to the shell as built-in       *
 * subroutines which call the following functions, respectively.              *
 *                                                                            *
 * you can change these function signautures as needed to make it work        *
 *                                                                            *
 ******************************************************************************/

void* hang(void* arg) {
  spawn(false);
  return NULL;
}

void* nohang(void* arg) {
  spawn(true);
  return NULL;
}

void* recur(void* arg) {
  spawn_r(NULL);
  return NULL;
}

void* crash(void* arg) {
  // This one only works on a file system big enough to hold 5480 bytes
  crash_main();
  return NULL;
}
