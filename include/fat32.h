#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define FAT32_DIRENT_SIZE   32
#define FAT32_CLUSTER_MASK  0x0FFFFFFFu   
#define FAT32_EOC_MIN       0x0FFFFFF8u   
#define FAT32_BAD_CLUSTER   0x0FFFFFF7u
#define ATTR_READ_ONLY 0x01
#define ATTR_HIDDEN    0x02
#define ATTR_SYSTEM    0x04
#define ATTR_VOLUME_ID 0x08
#define ATTR_DIRECTORY 0x10
#define ATTR_ARCHIVE   0x20
#define ATTR_LONG_NAME 0x0F

#define FAT32_DISPLAY_NAME_MAX 13   
#define FAT32_IMAGE_NAME_MAX   256
#define FAT32_CWD_PATH_MAX     1024

typedef struct {
    char     name[11];       
    uint8_t  attr;
    uint32_t first_cluster; 
    uint32_t file_size;
    uint64_t entry_offset;   
    uint8_t  raw[FAT32_DIRENT_SIZE]; 
} fat32_dirent;

typedef struct {
    fat32_dirent *entries;
    size_t        count;
} fat32_dirlist;

typedef struct {
    FILE    *img;
    char     image_name[FAT32_IMAGE_NAME_MAX]; 

    uint32_t bytes_per_sector;
    uint32_t sectors_per_cluster;
    uint32_t reserved_sectors;
    uint32_t num_fats;
    uint32_t fat_size_sectors;   
    uint32_t root_cluster;
    uint32_t total_sectors;

    uint32_t cluster_size;      
    uint32_t fat_entries;      
    uint32_t total_clusters;    
    uint64_t fat_start;       
    uint64_t data_start;       
    uint64_t image_size;     

    uint32_t cwd_cluster;
    char     cwd_path[FAT32_CWD_PATH_MAX]; 
} fat32_fs;

/* ---- Mounting ---- */
bool fat32_mount(fat32_fs *fs, const char *path);   /* prints error on failure */
void fat32_unmount(fat32_fs *fs);

/* ---- Low level access ---- */
bool     fat32_read_bytes(fat32_fs *fs, uint64_t offset, void *buf, size_t len);
bool     fat32_valid_cluster(const fat32_fs *fs, uint32_t cluster);
uint64_t fat32_cluster_offset(const fat32_fs *fs, uint32_t cluster);
bool     fat32_read_fat_entry(fat32_fs *fs, uint32_t cluster, uint32_t *value);
bool     fat32_is_eoc(uint32_t fat_value);

/* ---- Directories ---- */
bool fat32_read_dir(fat32_fs *fs, uint32_t cluster, fat32_dirlist *out);
void fat32_free_dirlist(fat32_dirlist *list);
const fat32_dirent *fat32_find_entry(const fat32_dirlist *list, const char *name);

/* ---- Entry helpers ---- */
void fat32_format_name(const fat32_dirent *e, char out[FAT32_DISPLAY_NAME_MAX]);
bool fat32_is_dir(const fat32_dirent *e);
