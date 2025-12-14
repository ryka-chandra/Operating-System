/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Kernel-level process management functions and definitions. Provides
 *          interfaces for creating, destroying, and managing process control
 *          blocks, including process lookup, zombie marking, child reparenting,
 *          and global process list management.
 */

#ifndef KPROCESS_H
#define KPROCESS_H

#include <pthread.h>
#include <stdbool.h>
#include <sys/types.h>
#include "pcb.h"
#include "signal.h"

/**
 * @file kprocess.h
 * @brief Kernel-level process management functions and definitions.
 */

/**
 * @brief Global mutex protecting the process list and process data structures.
 * 
 * This mutex must be held when accessing or modifying the global process list,
 * individual PCB fields (except thread-local data), or when manipulating
 * parent-child relationships.
 */
extern pthread_mutex_t proc_lock;

/**
 * @brief Condition variable used for process sleep/wake operations.
 * 
 * Processes waiting on s_sleep() block on this condition variable and are
 * awakened when timer ticks elapse.
 */
extern pthread_cond_t sleep_cond;


// ---------------------------------------------------------------------------
// LOOKUP FUNCTIONS
// ---------------------------------------------------------------------------

/**
 * @brief Lookup a process control block by its process ID.
 *
 * @param pid The process ID to search for.
 * @return pcb_t* Pointer to the PCB if found, NULL if no process with the
 *                given PID exists.
 * @note This function must be called while holding proc_lock.
 */
 pcb_t* k_proc_lookup(pid_t pid);

 /**
  * @brief Get the PCB of the currently running process.
  *
  * Determines the current process by matching the calling thread's pthread_t
  * against all process threads. Falls back to a global current_proc variable
  * if thread lookup fails.
  *
  * @return pcb_t* Pointer to the current process's PCB, or NULL if no matching
  *                process is found.
  */
 pcb_t* k_proc_get_current(void);


/**
 * @brief Update the global current process pointer.
 *
 * Called by the scheduler to track which process is currently executing.
 * This is a simple assignment and does not require proc_lock (it's updated
 * atomically by the scheduler thread).
 *
 * @param p Pointer to the PCB that is now the current process. Can be NULL
 *          to clear the current process.
 */
void k_proc_set_current(pcb_t* p);


/**
 * @brief Get a list of all processes currently in the system.
 *
 * @param out Output parameter. On success, points to a dynamically allocated
 *            array of pcb_t* pointers. The caller is responsible for freeing
 *            this memory with free().
 * @return int The number of processes in the returned array. Returns 0 if
 *             no processes exist.
 */
 int k_proc_list(pcb_t*** out);


 // ---------------------------------------------------------------------------
 // CREATE AND DESTROY FUNCTIONS
 // ---------------------------------------------------------------------------

/**
 * @brief Create a new process control block as a child of the specified parent.
 *
 * Allocates and initializes a new PCB with a unique PID. If parent is NULL,
 * creates a process with ppid=0 (typically used for the init process).
 * The new process inherits file descriptors from its parent, or defaults to
 * stdin/stdout/stderr if parent is NULL.
 *
 * @param parent Pointer to the parent PCB, or NULL for init process.
 * @return pcb_t* Pointer to the newly created PCB on success, NULL on failure
 *                (e.g., memory allocation failure).
 */
pcb_t* k_proc_create(pcb_t* parent);

/**
 * @brief Destroy a process control block completely and free all associated memory.
 *
 * This function removes the PCB from the global process list, unlinks it from
 * its parent's child list, calls k_proc_cleanup() to reparent children to INIT,
 * and frees all allocated resources including the PCB structure itself and the
 * command string. Should only be called after the process has been reaped
 * (i.e., after waitpid).
 *
 * @param p Pointer to the PCB to destroy. Must not be NULL.
 */
void k_proc_destroy(pcb_t* p);


/**
 * @brief Mark a process as a zombie and notify its parent.
 *
 * Changes the process state to ZOMBIED, stores the exit status, logs a ZOMBIE
 * event, and signals the parent's child_changed condition variable. Does not
 * reparent children (that's handled by k_proc_cleanup). If the parent is the
 * shell, also sends SIGUSR2 to interrupt blocking I/O operations.
 *
 * @param p Pointer to the PCB to mark as zombie. Must not be NULL.
 * @param status Exit status to store. For normal exits, use 0-255. For signal
 *               termination, use 256 + signal_number (e.g., 256 + P_SIGTERM).
 */
void k_proc_mark_zombie(pcb_t* p, int status);

/**
 * @brief Cleanup function called when a process exits.
 *
 * Reparents all children of the exiting process to INIT (PID 1) and logs
 * ORPHAN events for each reparented child. Signals INIT's child_changed
 * condition variable to wake it up so it can wait for the orphaned children.
 * This is typically called from k_proc_destroy().
 *
 * @param parent Pointer to the PCB of the exiting process. Must not be NULL.
 */
void k_proc_cleanup(pcb_t* parent);


#endif  // KPROCESS_H
