/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Shell process interface. Defines the entry point for the interactive
 *          shell process and global variables for foreground process tracking.
 *          The shell provides command-line interface for executing commands,
 *          managing jobs, and interacting with the PennOS system.
 */

#ifndef SHELL_H_
#define SHELL_H_

#include <signal.h>

// Entry point for the shell process
// Used as the start_routine for the shell PCB
void* shell_main(void* arg);

// Global variable to track foreground process PID for signal handling
// Accessible from main process to handle SIGINT
extern volatile pid_t shell_foreground_pid;

#endif  // SHELL_H_