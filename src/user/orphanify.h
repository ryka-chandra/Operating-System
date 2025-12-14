/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Orphanify test utility interface. Defines a test command that
 *          creates a child process and then exits, causing the child to become
 *          an orphan that gets reparented to init (PID 1).
 */

#ifndef ORPHANIFY_H
#define ORPHANIFY_H

void* orphanify_main(void* arg);
void* orphan_child_main(void* arg);

#endif // ORPHANIFY_H

