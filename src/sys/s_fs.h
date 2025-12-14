/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: System-level filesystem interface. Provides user-space APIs for
 *          file operations including open, read, write, close, seek, and
 *          directory operations. Defines file access modes and lseek constants
 *          for the PennOS filesystem.
 */

#ifndef S_FS_H
#define S_FS_H

#include <sys/types.h>

/* -------- Public flags -------- */
#define F_READ 4   /* read only */
#define F_WRITE 6  /* read+write, truncate if exists, create if not */
#define F_APPEND 5 /* read+append (end), create if not */

/* lseek whence */
#define F_SEEK_SET 0
#define F_SEEK_CUR 1
#define F_SEEK_END 2

/**
 * @brief Open a file with the specified mode
 * @param fname The name of the file to open
 * @param mode The file access mode (F_READ, F_WRITE, or F_APPEND)
 * @return File descriptor on success, -1 on error
 */
int s_open(const char* fname, int mode);

/**
 * @brief Read data from an open file
 * @param fd The file descriptor returned by s_open()
 * @param n The number of bytes to read
 * @param buf Buffer to store the read data
 * @return Number of bytes read on success, -1 on error
 */
int s_read(int fd, int n, char* buf);

/**
 * @brief Write data to an open file
 * @param fd The file descriptor returned by s_open()
 * @param buf Buffer containing the data to write
 * @param n The number of bytes to write
 * @return Number of bytes written on success, -1 on error
 */
int s_write(int fd, const char* buf, int n);

/**
 * @brief Close an open file
 * @param fd The file descriptor returned by s_open()
 * @return 0 on success, -1 on error
 */
int s_close(int fd);

/**
 * @brief Delete a file from the filesystem
 * @param fname The name of the file to delete
 * @return 0 on success, -1 on error
 */
int s_unlink(const char* fname);

/**
 * @brief Change the file position indicator
 * @param fd The file descriptor returned by s_open()
 * @param offset The offset in bytes
 * @param whence The reference point (F_SEEK_SET, F_SEEK_CUR, or F_SEEK_END)
 * @return New file position on success, -1 on error
 */
int s_lseek(int fd, int offset, int whence);

/**
 * @brief List directory contents or file information
 * @param filename The name of the file or directory to list
 * @return 0 on success, -1 on error
 */
int s_ls(const char* filename);

/**
 * @brief Move or rename a file
 * @param src The source file path
 * @param dst The destination file path
 * @return 0 on success, -1 on error
 */
int s_mv(const char* src, const char* dst);

/**
 * @brief Change file permissions
 * @param fname The name of the file
 * @param permstr Permission string (e.g., "rwx", "r--")
 * @return 0 on success, -1 on error
 */
int s_chmod(const char* fname, const char* permstr);

/**
 * @brief Get file permissions
 * @param fname The name of the file
 * @param out_perm Output buffer to store the permission bits
 * @return 0 on success, -1 on error
 */
int s_getperm(const char* fname, unsigned char* out_perm);

/**
 * @brief Mount a filesystem
 * @param fs_name The name of the filesystem to mount
 * @return 0 on success, -1 on error
 */
int s_mount(const char* fs_name);

/**
 * @brief Unmount the currently mounted filesystem
 * @return 0 on success, -1 on error
 */
int s_unmount(void);

/**
 * @brief Check if a filesystem is currently mounted
 * @return Non-zero if a filesystem is mounted, 0 otherwise
 */
int s_is_mounted(void);

#endif /* S_FS_H */
