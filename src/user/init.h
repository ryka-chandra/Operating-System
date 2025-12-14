/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Init process interface. Defines the entry point for the init process
 *          (PID 1), which is the first user-space process that spawns the shell
 *          and reaps orphaned zombie processes.
 */

#ifndef INIT_H
#define INIT_H

void* init_main(void* arg);

#endif  // INIT_H