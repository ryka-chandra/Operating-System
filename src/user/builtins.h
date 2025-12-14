/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Built-in shell commands interface. Declares functions for all
 *          built-in commands available in the shell, including filesystem
 *          operations (cat, ls, touch, mv, cp, rm, chmod), process management
 *          (ps, kill0, nice0, jobs, bg, fg), system utilities (echo, sleep0,
 *          busy, hang, nohang, recur), and helper functions.
 */

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

#ifndef BUILTINS_H
#define BUILTINS_H

void* cat(void* arg);
void* sleep0(void* arg);
void* busy(void* arg);
void* echo(void* arg);
void* ls(void* arg);
void* touch(void* arg);
void* mv(void* arg);
void* cp(void* arg);
void* rm(void* arg);
void* chmod(void* arg);
void* ps(void* arg);
void* kill0(void* arg);
void* zombify_main(void* arg);
void* nice0(void* arg);
void* nice_pid(void* arg);
void* hang(void* arg);
void* nohang(void* arg);
void* recur(void* arg);
void* jobs(void* arg);
void* bg(void* arg);
void* fg(void* arg);
void* man(void* arg);
int write_all(int fd, const char* buf, int n);

#endif
