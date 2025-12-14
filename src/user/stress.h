/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Stress test utilities interface. Declares test functions for
 *          stress testing various system components including process waiting
 *          (hang, nohang), recursive process creation (recur), and filesystem
 *          operations (crash).
 */

#ifndef STRESS_H_
#define STRESS_H_

void* hang(void*);
void* nohang(void*);
void* recur(void*);

// this one requires the fs to hold at least 5480 bytes for a file.
void* crash(void*);

#endif