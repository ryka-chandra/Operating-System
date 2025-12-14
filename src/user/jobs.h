/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Job control interface for the shell. Provides job tracking and
 *          management functionality, allowing the shell to maintain information
 *          about background and foreground processes. Tracks job IDs, PIDs,
 *          commands, and maintains recency ordering for job selection.
 */

#ifndef JOBS_H
#define JOBS_H

#include <stddef.h>
#include <sys/types.h>

/**
 * @brief Simple job tracking structure for the shell.
 *
 * Each job corresponds to a PennOS process PID started by the shell.
 * Jobs are tracked in a linked list and assigned sequential job IDs
 * for user reference (e.g., [1], [2], etc.).
 */
typedef struct job {
  int job_id;      ///< Shell job ID: [1], [2], ... (sequential, starting from 1)
  pid_t pid;       ///< PennOS process ID of the job
  int seq;         ///< Monotonically increasing sequence number for tracking recency
  char cmd[128];   ///< Command string for display in jobs listing
  int stdin_fd;    ///< Stdin file descriptor used when the job was created (for bg/fg semantics)
  struct job* next; ///< Pointer to next job in the linked list
} job_t;

/**
 * @brief Initialize the job table.
 *
 * Must be called once from shell_main before using any other jobs functions.
 * Sets up the internal job tracking data structures.
 */
void jobs_init(void);

/**
 * @brief Add a new job to the job table.
 *
 * Creates a new job entry for the given process ID and command string,
 * assigning it the next available job ID. Remembers the stdin file
 * descriptor in use when the job was created, which is used for bg/fg
 * semantics.
 *
 * @param pid The PennOS process ID of the job
 * @param cmd The command string associated with this job (for display)
 * @param stdin_fd The stdin file descriptor used when the job was created
 * @return The assigned job_id on success, or -1 on failure (e.g., out of memory)
 */
int jobs_add(pid_t pid, const char* cmd, int stdin_fd);

/**
 * @brief Remove a job from the job table by PID.
 *
 * Removes the job with the given PID from the table. If the job is found,
 * its job_id and command string are written to the provided output pointers
 * (if non-NULL), and the function returns 1. Returns 0 if no such job exists.
 *
 * @param pid The PennOS process ID of the job to remove
 * @param out_job_id Output parameter for the job_id of the removed job (can be NULL)
 * @param out_cmd Output buffer for the command string of the removed job (can be NULL)
 * @param cmd_size Size of the out_cmd buffer (ignored if out_cmd is NULL)
 * @return 1 if the job was found and removed, 0 if no such job exists
 */
int jobs_remove(pid_t pid, int* out_job_id, char* out_cmd, size_t cmd_size);

/**
 * @brief Look up a job by its job ID.
 *
 * Searches the job table for a job with the given job_id and returns
 * a pointer to it. The returned pointer is valid until the job is removed
 * or the job table is modified.
 *
 * @param job_id The shell job ID to search for (e.g., 1, 2, ...)
 * @return Pointer to the job_t structure if found, NULL if not found
 */
job_t* jobs_find_by_id(int job_id);

/**
 * @brief Look up a job by its process ID.
 *
 * Searches the job table for a job with the given PID and returns
 * a pointer to it. The returned pointer is valid until the job is removed
 * or the job table is modified.
 *
 * @param pid The PennOS process ID to search for
 * @return Pointer to the job_t structure if found, NULL if not found
 */
job_t* jobs_find_by_pid(pid_t pid);

/**
 * @brief Find the most recently used or created job.
 *
 * Returns the job with the highest sequence number (most recent), which
 * is used for job selection with the '+' marker in job listings.
 *
 * @return Pointer to the most recent job_t structure, or NULL if no jobs exist
 */
job_t* jobs_find_most_recent(void);

/**
 * @brief Mark a job as the most recent job.
 *
 * Updates the sequence number of the job with the given job_id to make
 * it the most recent job. This is used for job selection with '+' and '-'
 * markers in job listings (e.g., `fg` defaults to the most recent job).
 *
 * @param job_id The shell job ID to mark as most recent
 */
void jobs_mark_recent(int job_id);

/**
 * @brief Iterate over all jobs currently in the table.
 *
 * Calls the provided callback function for each job in the table, passing
 * the job pointer and the context pointer. The callback must not modify
 * the job list (e.g., by calling jobs_remove or jobs_add during iteration).
 *
 * @param fn Callback function to call for each job. Receives a pointer to
 *           the job and the context pointer.
 * @param ctx Context pointer passed to each callback invocation (can be NULL)
 */
void jobs_foreach(void (*fn)(const job_t* job, void* ctx), void* ctx);

#endif  // JOBS_H
