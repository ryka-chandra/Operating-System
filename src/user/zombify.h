/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Zombify test utility interface. Defines a test command that creates
 *          a child process which becomes a zombie, demonstrating zombie process
 *          behavior and parent-child process relationships.
 */

#ifndef ZOMBIFY_H
#define ZOMBIFY_H

void* zombify_main(void* arg);
void* zombie_child_main(void* arg);

#endif  // ZOMBIFY_H

