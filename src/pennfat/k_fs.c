/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Implementation of the PennFAT filesystem. Provides kernel-level
 *          filesystem operations including formatting, mounting/unmounting,
 *          file open/close, read/write, directory listing, file operations
 *          (touch, mv, chmod), and FAT table management. Manages filesystem
 *          state, file descriptors, and memory-mapped FAT table.
 */

#define _GNU_SOURCE
#define FBLK_COLW 5  /// Width for the firstBlock column for ls

#include "k_fs.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../logger.h"

/* ===========================
   Global FS state (single mount)
   =========================== */
int FS_ERRNO = 0;

static int g_fs_fd = -1;            // host file descriptor for FS binary
static uint16_t* g_fat = NULL;      // mmapped FAT region
static size_t g_fat_bytes = 0;      // size in bytes of FAT
static uint32_t g_block_size = 0;   // 256/512/1024/2048/4096
static uint16_t g_fat_blocks = 0;   // 1..32
static uint32_t g_fat_entries = 0;  // entries == (block_size * fat_blocks / 2)
static off_t g_data_off = 0;        // offset at which data region begins

/* Root directory always uses data block #1 */

/* ===========================
   On-disk structures
   =========================== */

/* Directory entry: 64 bytes on disk */
typedef struct __attribute__((packed)) {
  char name[32];  /* file name. name[0]: 0=end, 1=deleted and file deleted,
                     2=deleted and  file still used. */
  uint32_t size;  // in bytes
  uint16_t firstBlock;  // 1..(2^16-2), 0 if size==0
  uint8_t type;         // 0=unknown, 1=regular, 2=dir
  uint8_t perm;         // 0..7 (read only = 4, write only = 2)
  time_t mtime;         // file's creation/modification time
  char _reserved[16];   // reserved
} DirEnt;
_Static_assert(sizeof(DirEnt) == 64, "DirEnt must be 64 bytes");

/* ===========================
   System wide open file table
   =========================== */
#define MAX_OPEN 1024

typedef struct {
  int used;             // slot in use
  char name[32];        // name
  int mode;             // can be F_READ/F_WRITE/F_APPEND
  uint32_t offset;      // current offset in bytes from beginning of file
  uint32_t size;        // cached size
  uint16_t firstBlock;  // cached first block
  int writer;           // 1 if this slot owns the single-writer lock
} OpenFile;

static OpenFile g_open[MAX_OPEN];

/* ===========================
   Utilities
   =========================== */

int k_is_mounted(void) {
  return g_fs_fd >= 0 && g_fat != NULL;
}

/* Map data block index (1-based) to byte offset in FS binary file */
static inline off_t block_to_off(uint16_t block_index) {
  return g_data_off +
         (off_t)(block_index - 1) *
             (off_t)g_block_size;  // subtract 1 since block index is 1-based
}

/*
Calls pread until it has read up to n bytes;
returns the total bytes read (n bytes, less than n if EOF reaches, -1 on error)
*/
static inline ssize_t pread_all(int fd, void* buf, size_t n, off_t off) {
  size_t done = 0;
  while (done < n) {
    ssize_t r = pread(fd, (char*)buf + done, n - done, off + done);
    if (r < 0) {
      if (errno == EINTR)
        continue;
      return -1;
    }
    if (r == 0)
      break;
    done += (size_t)r;
  }
  return (ssize_t)done;
}

/*
Calls pwrite until all n bytes from buf have been written starting at file
offset off Robust helper to guarantee we write exactly n bytes or fail.
Returns num bytes written or -1 on failure
*/
static inline ssize_t pwrite_all(int fd, const void* buf, size_t n, off_t off) {
  size_t done = 0;
  while (done < n) {
    ssize_t r = pwrite(fd, (const char*)buf + done, n - done, off + done);
    if (r < 0) {
      if (errno == EINTR)
        continue;
      return -1;
    }
    done += (size_t)r;
  }
  return (ssize_t)done;
}

/* Get block_size from 0..4 */
static inline uint32_t config_to_block_size(int config) {
  switch (config) {
    case 0:
      return 256;
    case 1:
      return 512;
    case 2:
      return 1024;
    case 3:
      return 2048;
    case 4:
      return 4096;
    default:
      return 0;
  }
}

/*
Set time helper: sets de->mtime to the time value t
*/
static inline void de_set_mtime(DirEnt* de, time_t t) {
  memcpy(&de->mtime, &t, sizeof t);
}

/*
Packs the two 8-bit fields into one 16-bit value:
Example: make_fat0(32, 4) == 0x2004
Fat first entry encoding: MSB=num_fat_blocks (1..32), LSB=block_size_cfg (0..4)
 */
static inline uint16_t make_fat0(uint16_t num_fat_blocks, uint16_t cfg) {
  return (uint16_t)((num_fat_blocks << 8) | (cfg & 0xFF));
}

/*
Unpacks the 16-bit fat0 into num_fat_blocks and block_size_config
Example: parse_fat0(0x0100) gives fat_blocks=1, cfg=0
*/
static inline void parse_fat0(uint16_t fat0,
                              uint16_t* num_fat_blocks,
                              uint16_t* block_size_cfg) {
  *num_fat_blocks = (fat0 >> 8) & 0xFF;
  *block_size_cfg = fat0 & 0xFF;
}

/*
  Find first free block, mark as last block, zero out block on disk.
  Return its index or -1 on error
 */
static int find_free_block(void) {
  /* Usable data blocks are 1 .. (g_fat_entries - 1)
   */
  for (uint32_t idx = 2; idx < g_fat_entries;
       ++idx) {             // start from 2 because 1 is root dir
    if (g_fat[idx] == 0) {  // free block found
      g_fat[idx] = 0xFFFF;  // set as last block of file
      void* zero = calloc(1, g_block_size);
      if (!zero) {
        FS_ERRNO = FS_NO_SPACE;
        return -1;
      }
      if (pwrite_all(g_fs_fd, zero, g_block_size, block_to_off((uint16_t)idx)) <
          0) {  // zero out the block on disk
        free(zero);
        FS_ERRNO = FS_IO_ERROR;
        return -1;
      }
      free(zero);
      return (int)idx;
    }
  }
  FS_ERRNO = FS_NO_SPACE;
  return -1;
}

/*
Append a new block to an existing chain given last block.
Returns fd of new last block or -1 on failure
 */
static int fat_append_after(uint16_t last_block) {
  int new_block_fd = find_free_block();
  if (new_block_fd < 0)
    return -1;
  g_fat[last_block] = (uint16_t)new_block_fd;
  g_fat[new_block_fd] = 0xFFFF;
  return new_block_fd;
}

/* Free the entire FAT chain starting at first. Sets FAT entries to 0. */
static void fat_free_chain(uint16_t first) {
  uint16_t fat_link = first;
  while (fat_link != 0 && fat_link != 0xFFFF) {
    uint16_t next = g_fat[fat_link];
    g_fat[fat_link] = 0;  // free the FAT entry
    fat_link = next;
  }
}

/* Get block index for the block covering the nth byte
   (0-based) starting from first. Returns block index and *offset_in_block. */
static uint16_t chain_seek(uint16_t first_block_idx,
                           uint32_t nbyte,
                           uint32_t* off_in_block) {
  if (first_block_idx == 0) { /* no blocks yet */
    *off_in_block = nbyte % g_block_size;
    return 0;
  }
  uint32_t remain = nbyte;
  uint16_t block_idx = first_block_idx;
  while (remain >= g_block_size &&
         block_idx != 0xFFFF) { /* advance to next block of file */
    remain -= g_block_size;
    uint16_t next = g_fat[block_idx];
    if (next == 0xFFFF) { /* reached tail */
      *off_in_block = remain;
      return block_idx;
    }
    block_idx = next;
  }
  *off_in_block = remain;
  return block_idx;
}

/* ===========================
   Directory (root only)
   =========================== */

/*
Reads directory entry from the on-disk root directory into memory
given its index in the directory.
*/
static int dir_read_entry(uint32_t idx, DirEnt* out) {
  uint32_t bytes_off = idx * sizeof(DirEnt);
  uint32_t dir_block_num =
      bytes_off /
      g_block_size;  // which block # of the root dir it is (1,2,...)
  uint32_t byte_pos_within_block =
      bytes_off % g_block_size;  // byte within block

  // get data block index by walking the FAT
  uint16_t block_idx = 1;
  for (uint32_t i = 0; i < dir_block_num; ++i) {
    if (g_fat[block_idx] == 0xFFFF) {
      // if too short, need to expand directory by appending a block
      int nb = fat_append_after(block_idx);
      if (nb < 0)
        return -1;
    }
    block_idx = g_fat[block_idx];
  }
  off_t offset =
      block_to_off(block_idx) +
      byte_pos_within_block;  // absolute byte position in the FS binary file

  // reads sizeof(DirEnt) bytes from offset off into *out
  if (pread_all(g_fs_fd, out, sizeof(DirEnt), offset) !=
      (ssize_t)sizeof(DirEnt)) {
    FS_ERRNO = FS_IO_ERROR;
    return -1;
  }
  return 0;
}

/*
Writes the dirent in onto disk at the idx indexed directory entry.
*/
static int dir_write_entry(uint32_t idx, const DirEnt* in) {
  uint32_t bytes_off = idx * sizeof(DirEnt);
  uint32_t dir_block_num =
      bytes_off / g_block_size;  // which block of the directory it is
  uint32_t byte_pos_within_block =
      bytes_off % g_block_size;  // byte within block

  /*
  Walk fat to find the actual block index starting from first block of root
  directory
  */
  uint16_t block_idx = 1;
  for (uint32_t i = 0; i < dir_block_num; ++i) {
    if (g_fat[block_idx] == 0xFFFF) {
      int new_block_fd = fat_append_after(block_idx);
      if (new_block_fd < 0)
        return -1;
    }
    block_idx = g_fat[block_idx];
  }
  off_t byte_offset = block_to_off(block_idx) + byte_pos_within_block;
  if (pwrite_all(g_fs_fd, in, sizeof(DirEnt), byte_offset) !=
      (ssize_t)sizeof(DirEnt)) {
    FS_ERRNO = FS_IO_ERROR;
    return -1;
  }
  return 0;
}

/* Find entry by name and returns its index or -1. Also returns first free slot
 * through free_idx. */
static int dir_find(const char* name, int* free_idx) {
  if (free_idx)
    *free_idx = -1;
  DirEnt de;
  for (uint32_t idx = 0; true; ++idx) {
    if (dir_read_entry(idx, &de) < 0)  // stores ith dirent in de
      return -1;
    if (de.name[0] == 0) {  // end marker - free slot here if none found
      if (free_idx && *free_idx < 0)
        *free_idx = (int)idx;
      return -1;
    }
    if (de.name[0] == 1 || de.name[0] == 2) {  // found deleted entry
      if (free_idx && *free_idx < 0)
        *free_idx = (int)idx;
      continue;
    }
    if (strncmp(de.name, name, sizeof(de.name)) == 0) {
      return (int)idx;
    }
  }
}

/* ===========================
   Open table helpers
   =========================== */
static int open_slot_new(void) {
  for (int i = 3; i < MAX_OPEN;
       ++i) {               // 0/1/2 are reserved for STDIN/STDOUT/STDERR
    if (!g_open[i].used) {  // traverses global fd table
      g_open[i].used = 1;   // set to used
      return i;             // returns smallest available index (fd)
    }
  }
  FS_ERRNO = FS_OPEN_TABLE_FULL;
  return -1;
}

static void open_slot_clear(int fd) {
  if (fd >= 0 && fd < MAX_OPEN)
    memset(&g_open[fd], 0, sizeof(g_open[fd]));  // zeroes out g_open[fd]
}

/* Enforces that only one writer/append is allowed. Returns 1 if writer exists,
 * 0 otherwise */
static int writer_exists_for(const char* name) {
  for (int i = 3; i < MAX_OPEN; ++i) {
    // traverses open file table and checks if any open entry for this file has
    // writer == 1
    if (g_open[i].used &&
        strncmp(g_open[i].name, name, sizeof(g_open[i].name)) == 0 &&
        g_open[i].writer)
      return 1;
  }
  return 0;
}

/* ===========================
   Kernel Level Functions
   =========================== */

int k_mkfs(const char* fs_name, int blocks_in_fat, int block_config) {
  if (!fs_name || blocks_in_fat < 1 || blocks_in_fat > 32) {
    FS_ERRNO = FS_BAD_ARGS;
    return -1;
  }
  uint32_t block_size = config_to_block_size(block_config);
  if (block_size == 0) {
    FS_ERRNO = FS_BAD_ARGS;
    return -1;
  }

  int fs_binary_fd = open(fs_name, O_RDWR | O_CREAT | O_TRUNC,
                          0644);  // truncate to size 0 if already exists
  if (fs_binary_fd < 0) {
    FS_ERRNO = FS_IO_ERROR;
    return -1;
  }

  uint32_t num_fat_entries =
      (block_size * (uint32_t)blocks_in_fat) / 2;  // each entry is 2 bytes
  size_t fat_bytes = block_size * (size_t)blocks_in_fat;

  const uint32_t MAX_BLOCK_NUM =
      0xFFFEu; /* unsigned integer 65534; range is 0x0000–0xFFFF (0–65535) but
                  0xFFFF is reserved as last block marker */
  uint32_t max_by_fat =
      (num_fat_entries >= 1)
          ? (num_fat_entries - 1)
          : 0; /* subtract 1 since first FAT entry is metadata */
  uint32_t num_data_blocks =
      (max_by_fat > MAX_BLOCK_NUM) ? MAX_BLOCK_NUM : max_by_fat;

  /* Total file size = FAT region + data region */
  off_t total = (off_t)fat_bytes + (off_t)block_size * (off_t)num_data_blocks;

  if (ftruncate(fs_binary_fd, total) <
      0) {  // truncate image file size to total file size
    FS_ERRNO = FS_IO_ERROR;
    close(fs_binary_fd);
    return -1;
  }

  /* Initialize FAT: zero, set fat[0], root dir at block 1 -> 0xFFFF */
  void* zero = calloc(1, fat_bytes);
  if (!zero) {
    FS_ERRNO = FS_NO_SPACE;
    close(fs_binary_fd);
    return -1;
  }
  if (pwrite_all(fs_binary_fd, zero, fat_bytes, 0) != (ssize_t)fat_bytes) {
    free(zero);
    FS_ERRNO = FS_IO_ERROR;
    close(fs_binary_fd);
    return -1;
  }
  free(zero);

  /*
  map the first fat_bytes of the filesystem binary file into memory
  and treat it as an array of FAT entries (fat)
  */
  uint16_t* fat = mmap(NULL, fat_bytes, PROT_READ | PROT_WRITE, MAP_SHARED,
                       fs_binary_fd, 0);
  if (fat == MAP_FAILED) {
    FS_ERRNO = FS_IO_ERROR;
    close(fs_binary_fd);
    return -1;
  }

  fat[0] = make_fat0((uint16_t)blocks_in_fat, (uint16_t)block_config);
  fat[1] = 0xFFFF; /* root dir initialized as 1 block */

  /* zero the root directory data block */
  void* root_dir_zero = calloc(1, block_size);
  if (!root_dir_zero) {
    munmap(fat, fat_bytes);
    FS_ERRNO = FS_NO_SPACE;
    close(fs_binary_fd);
    return -1;
  }
  off_t data_offset = (off_t)fat_bytes;
  if (pwrite_all(fs_binary_fd, root_dir_zero, block_size, data_offset) < 0) {
    free(root_dir_zero);
    munmap(fat, fat_bytes);
    FS_ERRNO = FS_IO_ERROR;
    close(fs_binary_fd);
    return -1;
  }
  free(root_dir_zero);

  munmap(fat, fat_bytes);  // write to disk then unmap
  close(fs_binary_fd);
  FS_ERRNO = FS_OK;
  return 0;
}

int k_fat_mount(const char* fs_name) {
  if (k_is_mounted()) {
    FS_ERRNO = FS_ALREADY_MOUNTED;
    return -1;
  }
  if (!fs_name) {
    FS_ERRNO = FS_BAD_ARGS;
    return -1;
  }

  int fs_fd = open(fs_name, O_RDWR);
  if (fs_fd < 0) {
    FS_ERRNO = FS_IO_ERROR;
    return -1;
  }

  /* Read fat[0]
  size_t probe = 4096;
  uint16_t* probe_fat =
      mmap(NULL, probe, PROT_READ | PROT_WRITE, MAP_SHARED, fs_fd, 0);
  if (probe_fat == MAP_FAILED) {
    close(fs_fd);
    FS_ERRNO = FS_IO_ERROR;
    return -1;
  }
  uint16_t num_fat_blocks, block_size_cfg;
  parse_fat0(probe_fat[0], &num_fat_blocks, &block_size_cfg);
  uint32_t block_size = config_to_block_size(block_size_cfg);
  if (num_fat_blocks < 1 || num_fat_blocks > 32 || block_size == 0) {
    munmap(probe_fat, probe);
    close(fs_fd);
    FS_ERRNO = FS_INVALID_FS;
    return -1;
  }
  munmap(probe_fat, probe);
  */

  uint16_t fat0;
  ssize_t pr = pread(fs_fd, &fat0, sizeof(fat0), 0);
  if (pr != (ssize_t)sizeof(fat0)) {
    close(fs_fd);
    FS_ERRNO = FS_INVALID_FS;  // couldn't read header
    return -1;
  }

  uint16_t num_fat_blocks, block_size_cfg;
  parse_fat0(fat0, &num_fat_blocks, &block_size_cfg);
  uint32_t block_size = config_to_block_size(block_size_cfg);

  if (num_fat_blocks < 1 || num_fat_blocks > 32 || block_size == 0) {
    close(fs_fd);
    FS_ERRNO = FS_INVALID_FS;
    return -1;
  }

  size_t fat_bytes = (size_t)block_size * (size_t)num_fat_blocks;
  uint16_t* fat =
      mmap(NULL, fat_bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fs_fd, 0);
  if (fat == MAP_FAILED) {
    close(fs_fd);
    FS_ERRNO = FS_IO_ERROR;
    return -1;
  }

  g_fs_fd = fs_fd;
  g_fat = fat;
  g_fat_blocks = num_fat_blocks;
  g_block_size = block_size;
  g_fat_bytes = fat_bytes;
  g_fat_entries = (uint32_t)(fat_bytes / 2);
  g_data_off = (off_t)fat_bytes;

  memset(g_open, 0, sizeof(g_open));  // zero out open file table
  FS_ERRNO = FS_OK;
  return 0;
}

int k_fat_unmount(void) {
  if (!k_is_mounted()) {
    FS_ERRNO = FS_NOT_MOUNTED;
    return -1;
  }
  /* refuse unmount if any file is open for write/append */
  for (int i = 3; i < MAX_OPEN; ++i) {
    if (g_open[i].used && g_open[i].writer) {
      FS_ERRNO = FS_BUSY;
      return -1;
    }
  }
  munmap(g_fat, g_fat_bytes);
  close(g_fs_fd);
  g_fs_fd = -1;
  g_fat = NULL;
  g_fat_bytes = 0;
  g_block_size = 0;
  g_fat_blocks = 0;
  g_fat_entries = 0;
  g_data_off = 0;
  memset(g_open, 0, sizeof(g_open));  // zero out open file table
  FS_ERRNO = FS_OK;
  return 0;
}

/* ============ File operations ============ */

/*
Ensure file name is valid. POSIX portable filename character set is
A–Z, a–z, 0–9, '.', '_', '-'
Returns 0 if not valid, 1 if valid
*/
static int validate_name(const char* name) {
  if (!name)
    return 0;

  // limit to 1–31 characters (32 including terminating '\0')
  size_t length = strnlen(name, 32);
  if (length == 0 || length >= 32)
    return 0;

  for (size_t i = 0; i < length; ++i) {
    unsigned char c = (unsigned char)name[i];
    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
          (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) {
      return 0;
    }
  }

  return 1;
}

int k_open(const char* fname, int mode) {
  if (!k_is_mounted()) {
    FS_ERRNO = FS_NOT_MOUNTED;
    return -1;
  }
  if (!validate_name(fname)) {
    FS_ERRNO = FS_BAD_ARGS;
    return -1;
  }
  if (!(mode == F_READ || mode == F_WRITE || mode == F_APPEND)) {
    FS_ERRNO = FS_BAD_ARGS;
    return -1;
  }

  int free_idx = -1;
  DirEnt de;
  int idx = dir_find(
      fname,
      &free_idx);  // directory index of file if already exists; -1 otherwise

  if (mode == F_READ) {
    if (idx < 0) {  // file not found
      FS_ERRNO = FS_FILE_NOT_FOUND;
      return -1;
    }
    if (dir_read_entry((uint32_t)idx, &de) < 0)  // reads dirent into de
      return -1;
    if (!(de.perm & 4)) {  // if perm is not read only, error
      FS_ERRNO = FS_PERM;
      return -1;
    }
  } else if (mode == F_WRITE) {
    if (writer_exists_for(fname)) {  // at most one writer is allowed for a file
      FS_ERRNO = FS_BUSY;
      return -1;
    }
    if (idx < 0) {  // file does not exist yet
      if (free_idx < 0) {
        FS_ERRNO = FS_NO_SPACE;
        return -1;
      }
      memset(&de, 0, sizeof(de));
      strncpy(de.name, fname, sizeof(de.name) - 1);
      de.type = 1;  // regular
      de.perm = 6;  // read and write
      de.size = 0;
      de.firstBlock = 0;  // will allocate on first write
      de_set_mtime(&de, time(NULL));
      if (dir_write_entry((uint32_t)free_idx, &de) <
          0)  // write entry at the first free dir index
        return -1;
      idx = free_idx;  // set dir index to the free index
    } else {           // file already exists; we need to truncate
      if (dir_read_entry((uint32_t)idx, &de) < 0)
        return -1;
      if (!(de.perm & 2)) {  // must have write permission
        FS_ERRNO = FS_PERM;
        return -1;
      }

      // enforce write permission on existing dst
      if (!(de.perm & 2)) {  // no write bit
        FS_ERRNO = FS_PERM;
        return -1;
      }

      if (de.firstBlock)  // if file has contents, then free chain to truncate
        fat_free_chain(de.firstBlock);
      de.size = 0;
      de.firstBlock = 0;
      de_set_mtime(&de, time(NULL));
      if (dir_write_entry((uint32_t)idx, &de) < 0)
        return -1;
    }
  } else {  // F_APPEND: read and write, but do not truncate before writing
    if (writer_exists_for(fname)) {
      FS_ERRNO = FS_BUSY;
      return -1;
    }
    if (idx < 0) {  // file does not exist
      if (free_idx < 0) {
        FS_ERRNO = FS_NO_SPACE;
        return -1;
      }
      memset(&de, 0, sizeof(de));
      strncpy(de.name, fname, sizeof(de.name) - 1);
      de.type = 1;  // regular file
      de.perm = 6;  // read and write permission
      de.size = 0;  // size is initially 0
      de.firstBlock = 0;
      de_set_mtime(&de, time(NULL));
      if (dir_write_entry((uint32_t)free_idx, &de) < 0)
        return -1;
      idx = free_idx;
    } else {  // file already exists
      if (dir_read_entry((uint32_t)idx, &de) < 0)
        return -1;
      if (!(de.perm & 2)) {  // check has write permission
        FS_ERRNO = FS_PERM;
        return -1;
      }
    }
  }

  int fd = open_slot_new();  // get smallest fd available
  if (fd < 0)
    return -1;
  OpenFile* open_file = &g_open[fd];
  memset(open_file, 0, sizeof(*open_file));
  open_file->used = 1;                                           // set to used
  strncpy(open_file->name, fname, sizeof(open_file->name) - 1);  // set name
  open_file->mode = mode;                                        // set mode
  open_file->size = de.size;                                     // set size
  open_file->firstBlock = de.firstBlock;  // set first block
  open_file->writer =
      (mode != F_READ);  // set to 1 if F_WRITE or F_APPEND; 0 if F_READ

  if (mode == F_APPEND)
    open_file->offset = open_file->size;
  else
    open_file->offset = 0;

  return fd;
}

/*
Writes the given open file's state into the file’s directory entry on disk so
that the on-disk directory entry matches the in-memory OpenFile.
*/
static int flush_dirent_from_of(OpenFile* of) {
  int free_idx = -1;
  DirEnt de;
  int idx = dir_find(of->name, &free_idx);
  if (idx < 0) {
    FS_ERRNO = FS_FILE_NOT_FOUND;
    return -1;
  }
  if (dir_read_entry((uint32_t)idx, &de) < 0)
    return -1;
  de.size = of->size;
  de.firstBlock = of->firstBlock;
  de_set_mtime(&de, time(NULL));
  if (dir_write_entry((uint32_t)idx, &de) < 0)
    return -1;
  return 0;
}

/* Ensure the chain covers bytes needed (rounded up). Allocate if necessary. */
static int ensure_capacity(OpenFile* of, uint32_t bytes_needed) {
  if (bytes_needed == 0)
    return 0;
  uint32_t num_blocks_needed =
      (bytes_needed + g_block_size - 1) /
      g_block_size;  // same as ceil(bytes_needed / g_block_size)

  if (of->firstBlock == 0) {  // file has no blocks yet - allocate first block
    int new_block_fd = find_free_block();
    if (new_block_fd < 0)
      return -1;
    of->firstBlock = (uint16_t)new_block_fd;
    // update directory entry on disk
    if (flush_dirent_from_of(of) < 0)
      return -1;
  }

  // Count existing blocks:
  uint32_t num_existing_blocks = 1;
  uint16_t tail = of->firstBlock;
  while (g_fat[tail] != 0xFFFF) {
    tail = g_fat[tail];
    num_existing_blocks++;
  }

  while (num_existing_blocks < num_blocks_needed) {
    int added_block_fd = fat_append_after(tail);
    if (added_block_fd < 0)
      return -1;
    tail = (uint16_t)added_block_fd;
    num_existing_blocks++;
  }
  return 0;
}

/*
Read n bytes from the file referenced by fd.
On return, k_read returns the number of bytes read, 0 if EOF is reached,
or a negative number on error.

Since we have the fd which is used to index, we go to open fd table and get the
file. Figure out how many bytes to read. Then, read in chunks of one block at a
time in a loop.

*/
int k_read(int fd, int n, char* buf) {
  if (!k_is_mounted()) {
    FS_ERRNO = FS_NOT_MOUNTED;
    log_event("fs not mounted");
    return -1;
  }
  if (fd < 0 || fd >= MAX_OPEN || !g_open[fd].used) {
    FS_ERRNO = FS_BAD_FD;
    log_event("bad fd");
    return -1;
  }
  if (n < 0) {
    FS_ERRNO = FS_BAD_ARGS;
    log_event("bad args");

    return -1;
  }
  OpenFile* open_file = &g_open[fd];

  if (open_file->offset >= open_file->size)
    return 0;
  uint32_t to_read =
      open_file->size - open_file->offset;  // bytes to end of file
  if ((uint32_t)n < to_read)
    to_read = (uint32_t)n;
  if (to_read == 0)
    return 0;
  if (open_file->firstBlock == 0)
    return 0;

  uint32_t remaining = to_read;
  uint32_t offset = open_file->offset;

  while (remaining > 0) {
    uint32_t byte_pos_within_block;  // byte position within block
    uint16_t block =
        chain_seek(open_file->firstBlock, offset, &byte_pos_within_block);
    off_t base = block_to_off(block) +
                 (off_t)byte_pos_within_block;  // byte offset in FS file
    uint32_t chunk =
        g_block_size -
        byte_pos_within_block;  // first set to remaining bytes in current block
    if (chunk > remaining)
      chunk = remaining;  // cap chunk size at total remaining bytes
    if (pread_all(g_fs_fd, buf, chunk, base) != (ssize_t)chunk) {  // read chunk
      FS_ERRNO = FS_IO_ERROR;
      log_event("IO error");

      return -1;
    }
    buf += chunk;
    offset += chunk;
    remaining -= chunk;
  }
  open_file->offset += to_read;
  return (int)to_read;
}

int k_write(int fd, const char* str, int n) {
  if (!k_is_mounted()) {
    FS_ERRNO = FS_NOT_MOUNTED;
    return -1;
  }
  if (fd < 0 || fd >= MAX_OPEN || !g_open[fd].used) {
    FS_ERRNO = FS_BAD_FD;
    return -1;
  }
  if (n < 0) {
    FS_ERRNO = FS_BAD_ARGS;
    return -1;
  }
  OpenFile* open_file = &g_open[fd];
  if (open_file->mode == F_READ) {
    FS_ERRNO = FS_PERM;
    return -1;
  }

  uint32_t bytes_needed = open_file->offset + (uint32_t)n;
  if (ensure_capacity(open_file, bytes_needed) <
      0)  // fresh block allocation if needed
    return -1;

  uint32_t remaining = (uint32_t)n;
  uint32_t curr_offset = open_file->offset;

  while (remaining > 0) {
    uint32_t byte_pos_within_block;
    uint16_t block_index =
        chain_seek(open_file->firstBlock, curr_offset, &byte_pos_within_block);
    off_t base = block_to_off(block_index) + (off_t)byte_pos_within_block;
    uint32_t chunk = g_block_size - byte_pos_within_block;
    if (chunk > remaining)
      chunk = remaining;
    if (pwrite_all(g_fs_fd, str, chunk, base) != (ssize_t)chunk) {
      FS_ERRNO = FS_IO_ERROR;
      return -1;
    }
    str += chunk;          // advance str pointer by chunk
    curr_offset += chunk;  // advance offset by chunk
    remaining -= chunk;    // decrease remaining bytes by chunk
  }
  open_file->offset += (uint32_t)n;
  if (open_file->offset > open_file->size)
    open_file->size = open_file->offset;

  // flush header (size/mtime/firstBlock)
  if (flush_dirent_from_of(open_file) < 0)
    return -1;

  return n;
}

int k_close(int fd) {
  if (!k_is_mounted()) {
    FS_ERRNO = FS_NOT_MOUNTED;
    return -1;
  }
  if (fd < 0 || fd >= MAX_OPEN || !g_open[fd].used) {
    FS_ERRNO = FS_BAD_FD;
    return -1;
  }
  // nothing else to flush, writes flush header already
  open_slot_clear(fd);
  FS_ERRNO = FS_OK;
  return 0;
}

int k_unlink(const char* fname) {
  if (!k_is_mounted()) {
    FS_ERRNO = FS_NOT_MOUNTED;
    return -1;
  }
  if (!validate_name(fname)) {
    FS_ERRNO = FS_BAD_ARGS;
    return -1;
  }

  // refuse if open by any reader
  for (int i = 3; i < MAX_OPEN; ++i)
    if (g_open[i].used &&
        strncmp(g_open[i].name, fname, sizeof(g_open[i].name)) == 0) {
      FS_ERRNO = FS_BUSY;
      return -1;
    }

  int free_idx = -1;
  DirEnt de;
  int idx = dir_find(fname, &free_idx);
  if (idx < 0) {
    FS_ERRNO = FS_FILE_NOT_FOUND;
    return -1;
  }
  if (dir_read_entry((uint32_t)idx, &de) < 0)
    return -1;

  if (de.firstBlock)
    fat_free_chain(de.firstBlock);  // free fat entries of file in fat table
  de.name[0] = 1;  // mark as deleted entry; the file is also deleted
  if (dir_write_entry((uint32_t)idx, &de) < 0)
    return -1;
  FS_ERRNO = FS_OK;
  return 0;
}

int k_lseek(int fd, int offset, int whence) {
  if (!k_is_mounted()) {
    FS_ERRNO = FS_NOT_MOUNTED;
    return -1;
  }
  if (fd < 0 || fd >= MAX_OPEN || !g_open[fd].used) {
    FS_ERRNO = FS_BAD_FD;
    return -1;
  }
  OpenFile* open_file = &g_open[fd];
  uint32_t baseline_bytes_pos;
  if (whence == F_SEEK_SET)
    baseline_bytes_pos = 0;
  else if (whence == F_SEEK_CUR)
    baseline_bytes_pos = open_file->offset;
  else if (whence == F_SEEK_END)
    baseline_bytes_pos = open_file->size;
  else {
    FS_ERRNO = FS_BAD_ARGS;
    return -1;
  }

  int64_t total_offset = (int64_t)baseline_bytes_pos + (int64_t)offset;
  if (total_offset < 0)
    total_offset = 0;
  open_file->offset = (uint32_t)total_offset;
  return (int)open_file->offset;
}

/* ============ Directory ops ============ */

/*
Prints info about one directory entry in posix style
*/

static void print_dirent_line(const DirEnt* de) {
  char perm[4];
  perm[0] = (de->perm & 4) ? 'r' : '-';
  perm[1] = (de->perm & 2) ? 'w' : '-';
  perm[2] = (de->perm & 1) ? 'x' : '-';
  perm[3] = '\0';

  /* read packed time_t safely */
  time_t tt;
  memcpy(&tt, &de->mtime, sizeof tt);
  struct tm tm;
  localtime_r(&tt, &tm);

  char tbuf[32];
  strftime(tbuf, sizeof tbuf, "%b %d %H:%M:%S %Y", &tm);

  if (de->firstBlock == 0 || de->size == 0) {
    /* print an empty firstBlock column with fixed width */
    dprintf(STDOUT_FILENO, "%*s %-3s %-8u %s %s\n", FBLK_COLW,
            "", /* FBLK column as spaces */
            perm, (unsigned)de->size, tbuf, de->name);
  } else {
    /* print firstBlock right-aligned in the same width */
    dprintf(STDOUT_FILENO, "%*u %-3s %-8u %s %s\n", FBLK_COLW,
            (unsigned)de->firstBlock, perm, (unsigned)de->size, tbuf, de->name);
  }
}

int k_ls(const char* fname) {
  if (!k_is_mounted()) {
    FS_ERRNO = FS_NOT_MOUNTED;
    return -1;
  }
  if (fname) {
    int free_idx = -1;
    DirEnt de;
    int idx = dir_find(fname, &free_idx);
    if (idx < 0) {
      FS_ERRNO = FS_FILE_NOT_FOUND;
      return -1;
    }
    if (dir_read_entry((uint32_t)idx, &de) < 0)
      return -1;
    if (de.name[0] == 0 || de.name[0] == 1 || de.name[0] == 2) {
      FS_ERRNO = FS_FILE_NOT_FOUND;
      return -1;
    }
    print_dirent_line(&de);
    return 0;
  }

  // if filename is null, list all files in the current directory
  DirEnt de;
  for (uint32_t i = 0;; ++i) {
    if (dir_read_entry(i, &de) < 0)
      return -1;
    if (de.name[0] == 0)  // reached end of directory
      break;
    if (de.name[0] == 1 || de.name[0] == 2)  // deleted entry - skip
      continue;
    print_dirent_line(&de);  // print this dirent's file info (posix style)
  }
  return 0;
}

/*
If the file doesn’t exist, create an empty regular file.
If it does exist, update its modification time.
*/
int k_touch(const char* fname) {
  if (!k_is_mounted()) {
    FS_ERRNO = FS_NOT_MOUNTED;
    return -1;
  }
  if (!validate_name(fname)) {
    FS_ERRNO = FS_BAD_ARGS;
    return -1;
  }
  int free_idx = -1;
  DirEnt de;
  int idx = dir_find(fname, &free_idx);
  if (idx < 0) {
    if (free_idx < 0) {
      FS_ERRNO = FS_NO_SPACE;
      return -1;
    }
    memset(&de, 0, sizeof(de));
    strncpy(de.name, fname, sizeof(de.name) - 1);  // set name to fname arg
    de.type = 1;                                   // regular file
    de.perm = 6;                                   // read and write
    de.size = 0;                                   // initially size 0
    de.firstBlock = 0;
    de_set_mtime(&de, time(NULL));
    return dir_write_entry((uint32_t)free_idx, &de);
  }
  if (dir_read_entry((uint32_t)idx, &de) < 0)
    return -1;
  de_set_mtime(&de, time(NULL));
  return dir_write_entry((uint32_t)idx, &de);
}

/*
Renames a file from src to dst, optionally overwriting an existing dest
*/
int k_mv(const char* src, const char* dest) {
  if (!k_is_mounted()) {
    FS_ERRNO = FS_NOT_MOUNTED;
    return -1;
  }
  if (!validate_name(src) || !validate_name(dest)) {
    FS_ERRNO = FS_BAD_ARGS;
    return -1;
  }
  if (writer_exists_for(src)) {
    FS_ERRNO = FS_BUSY;
    return -1;
  }
  int free_idx = -1;
  DirEnt de;
  int src_idx = dir_find(src, &free_idx);
  if (src_idx < 0) {
    FS_ERRNO = FS_FILE_NOT_FOUND;
    return -1;
  }
  if (dir_read_entry((uint32_t)src_idx, &de) < 0)
    return -1;
  int free2 = -1;
  int dest_idx = dir_find(dest, &free2);
  if (dest_idx >= 0) {  // overwrite dest if it already exists and check if busy
    DirEnt tmp;
    if (dir_read_entry((uint32_t)dest_idx, &tmp) < 0)
      return -1;
    if (writer_exists_for(tmp.name)) {
      FS_ERRNO = FS_BUSY;
      return -1;
    }
    // delete dest file
    if (tmp.firstBlock)
      fat_free_chain(tmp.firstBlock);
    tmp.name[0] = 1;
    if (dir_write_entry((uint32_t)dest_idx, &tmp) < 0)
      return -1;
  }
  memset(de.name, 0, sizeof(de.name));
  strncpy(de.name, dest, sizeof(de.name) - 1);
  de_set_mtime(&de, time(NULL));
  return dir_write_entry((uint32_t)src_idx, &de);
}

/*
Updates file permission to perm.
Refreshes the modification time and writes the changed entry back to disk.
*/
int k_getperm(const char* fname, uint8_t* out_perm) {
  if (!k_is_mounted()) {
    FS_ERRNO = FS_NOT_MOUNTED;
    return -1;
  }
  if (!fname || !out_perm) {
    FS_ERRNO = FS_BAD_ARGS;
    return -1;
  }

  int free_idx = -1;
  DirEnt de;
  int idx = dir_find(fname, &free_idx);
  if (idx < 0) {
    FS_ERRNO = FS_FILE_NOT_FOUND;
    return -1;
  }
  if (dir_read_entry((uint32_t)idx, &de) < 0)
    return -1;

  *out_perm = de.perm;
  return 0;
}

/*
Updates file permission to perm.
Refreshes the modification time and writes the changed entry back to disk.
*/
int k_chmod(const char* fname, uint8_t perm) {
  if (!k_is_mounted()) {
    FS_ERRNO = FS_NOT_MOUNTED;
    return -1;
  }
  int free_idx = -1;
  DirEnt de;
  int idx = dir_find(fname, &free_idx);
  if (idx < 0) {
    FS_ERRNO = FS_FILE_NOT_FOUND;
    return -1;
  }
  if (dir_read_entry((uint32_t)idx, &de) < 0)
    return -1;
  de.perm = perm;
  de_set_mtime(&de, time(NULL));
  return dir_write_entry((uint32_t)idx, &de);
}
