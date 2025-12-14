/**
 * @file scheduler.h
 * @brief Header file for the weighted priority scheduler
 *
 * Provides interface for initializing the scheduler, adding/removing processes,
 * running the scheduling loop, and querying scheduler state.
 *
 * @author Angelina Zheng
 * @author Millie Gu
 * @author Grace Ye
 * @author Ryka Chandra
 */

#ifndef SCHEDULER_H
#define SCHEDULER_H

#include "pcb.h"

/**
 * @brief Initialize the scheduler
 *
 * Sets up the scheduler's internal state and prepares it for use.
 */
void scheduler_init(void);

/**
 * @brief Add a process to the scheduler
 *
 * Adds a process to the scheduler's queue. The process's priority field must
 * be in the range 0..2.
 *
 * @param p Pointer to the process control block to add
 */
void scheduler_add_process(pcb_t* p);

/**
 * @brief Remove a process from the scheduler
 *
 * Removes a process from the scheduler's queue.
 *
 * @param p Pointer to the process control block to remove
 */
void scheduler_remove_process(pcb_t* p);

/**
 * @brief Start the scheduling loop
 *
 * Begins the main scheduling loop. This function does not return and will
 * continuously schedule and run processes.
 */
void scheduler_run(void);

/**
 * @brief Get the current scheduler tick count
 *
 * @return The current tick count
 */
int scheduler_get_tick(void);

/**
 * @brief Get the last assigned process ID
 *
 * @return The last process ID that was assigned
 */
int scheduler_get_last_pid(void);

/**
 * @brief Requeue a process in the scheduler
 *
 * Re-adds a process to the scheduler's queue, typically after it has been
 * temporarily removed or needs to be rescheduled.
 *
 * @param p Pointer to the process control block to requeue
 */
void scheduler_requeue_proc(pcb_t* p);

/**
 * @brief Execute one step of the scheduler
 *
 * This function is provided only for testing purposes. It executes a single
 * scheduling step instead of running the full scheduling loop.
 */
void scheduler_step_one(void);

#endif  // SCHEDULER_H