#include "commands.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define EOC        0x0FFFFFFF
#define EOC_MIN    0x0FFFFFF8
#define ATTR_DIR   0x10
#define ATTR_LFN   0x0F

#pragma pack(push, 1)
typedef struct {
	uint8_t  name[11];
	uint8_t  attr;
	uint8_t  ntres;
	uint8_t  crt_time_tenth;
	uint16_t crt_time;
	uint16_t crt_date;
	uint16_t lst_acc_date;
	uint16_t fst_clus_hi;
	uint16_t wrt_time;
	uint16_t wrt_date;
	uint16_t fst_clus_lo;
	uint32_t file_size;
} DirEntry;
#pragma pack(pop)

#define MAX_OPEN_FILES 10
#define OPEN_PATH_MAX  1100
#define MODE_R 0x1
#define MODE_W 0x2

typedef struct {
	bool     in_use;
	char     path[OPEN_PATH_MAX];   
	char     name[FAT32_DISPLAY_NAME_MAX];
	uint32_t first_cluster;
	uint32_t size;
	uint32_t offset;
	uint8_t  mode;                  
} open_file;

static open_file open_table[MAX_OPEN_FILES];   


static bool cwd_is_root(const fat32_fs *fs) {
	return fs->cwd_cluster == fs->root_cluster;
}

static void path_pop(fat32_fs *fs) {
	char *slash = strrchr(fs->cwd_path, '/');
	if (slash != NULL)
		*slash = '\0';
	else
		fs->cwd_path[0] = '\0';
}

static void build_path(const fat32_fs *fs, const char *disp, char *out, size_t n) {
	if (fs->cwd_path[0] != '\0')
		snprintf(out, n, "%s/%s", fs->cwd_path, disp);
	else
		snprintf(out, n, "%s", disp);
}


static bool parse_mode(const char *flag, uint8_t *mode) {
	if (strcmp(flag, "-r")  == 0) { *mode = MODE_R;          return true; }
	if (strcmp(flag, "-w")  == 0) { *mode = MODE_W;          return true; }
	if (strcmp(flag, "-rw") == 0 ||
	    strcmp(flag, "-wr") == 0) { *mode = MODE_R | MODE_W; return true; }
	return false;
}

static bool parse_u32(const char *s, uint32_t *out) {
	uint64_t v = 0;
	if (*s == '\0')
		return false;
	for (; *s != '\0'; s++) {
		if (*s < '0' || *s > '9')
			return false;
		v = v * 10 + (uint64_t)(*s - '0');
		if (v > 0xFFFFFFFFu)
			return false;
	}
	*out = (uint32_t)v;
	return true;
}

static bool make_short_name(const char *arg, uint8_t out[11]) {
	const char *dot = strchr(arg, '.');
	size_t base_len = dot ? (size_t)(dot - arg) : strlen(arg);
	size_t ext_len  = dot ? strlen(dot + 1) : 0;

	if (base_len == 0 || base_len > 8 || ext_len > 3)
		return false;
	if (dot && strchr(dot + 1, '.') != NULL)    /* only one dot allowed */
		return false;

	memset(out, ' ', 11);
	for (size_t i = 0; arg[i] != '\0'; i++) {
		char c = arg[i];
		if (c == '/' || c == ' ')
			return false;
		if (c >= 'a' && c <= 'z')
			c = (char)(c - 'a' + 'A');
		if (dot && i == base_len)       /* the dot itself */
			continue;
		if (!dot || i < base_len)
			out[i] = (uint8_t)c;
		else
			out[8 + (i - base_len - 1)] = (uint8_t)c;
	}
	return true;
}

 // Helper: open file table

static int find_open(const char *path) {
	for (int i = 0; i < MAX_OPEN_FILES; i++)
		if (open_table[i].in_use && strcmp(open_table[i].path, path) == 0)
			return i;
	return -1;
}

static const char *mode_str(uint8_t m) {
	switch (m) {
	case MODE_R:          return "r";
	case MODE_W:          return "w";
	case MODE_R | MODE_W: return "rw";
	default:              return "?";
	}
}

static bool write_fat_all(fat32_fs *fs, uint32_t cluster, uint32_t value) {
	for (uint32_t f = 0; f < fs->num_fats; f++) {
		uint64_t off = fs->fat_start +
		               (uint64_t)f * fs->fat_size_sectors * fs->bytes_per_sector +
		               (uint64_t)cluster * 4;
		uint8_t b[4];
		if (!fat32_read_bytes(fs, off, b, 4))
			return false;
		uint32_t v = (value & 0x0FFFFFFF) | ((uint32_t)b[3] & 0xF0) << 24;
		b[0] = (uint8_t)v;         b[1] = (uint8_t)(v >> 8);
		b[2] = (uint8_t)(v >> 16); b[3] = (uint8_t)(v >> 24);
		if (fseek(fs->img, (long)off, SEEK_SET) != 0 ||
		    fwrite(b, 1, 4, fs->img) != 4)
			return false;
	}
	return true;
}
//free clusters belonging to a file
static bool free_cluster_chain(fat32_fs *fs, uint32_t cluster){
	uint32_t next;
	uint32_t hops = 0;
	uint32_t current = cluster;

	//empty files no alloc clusters
	if (cluster==0)
		return true;
	//validate chain
	while (true){
		if (!fat32_valid_cluster(fs, current) || hops++ >= fs->total_clusters ||
		    !fat32_read_fat_entry(fs, current, &next))
		{
			printf("error: corrupt cluster chain\n");
			return false;
		}
		if (fat32_is_eoc(next))
			break;
		current = next;
	}
	//release cluster
	while (true){
		if(!fat32_read_fat_entry(fs,cluster,&next))
			return false;
		if(!write_fat_all(fs,cluster,0))
			return false;
		if(fat32_is_eoc(next))
			return true;
		cluster = next;
	}
}
static uint32_t find_free_cluster(fat32_fs *fs){
	uint32_t value;

	for(uint32_t c=2;c<fs->total_clusters+2;c++){
		if(!fat32_read_fat_entry(fs,c,&value))
			return 0;
		if(value==0)
			return c;
	}
	return 0;
}
static uint64_t alloc_dir_slot(fat32_fs *fs) {
	uint32_t c = fs->cwd_cluster, last = c, hops = 0;

	while (fat32_valid_cluster(fs, c) && hops++ <= fs->total_clusters) {
		last = c;
		for (uint32_t off = 0; off + 32 <= fs->cluster_size; off += 32) {
			uint8_t first;
			uint64_t pos = fat32_cluster_offset(fs, c) + off;
			if (!fat32_read_bytes(fs, pos, &first, 1)) {
				printf("Error: failed to read directory\n");
				return 0;
			}
			if (first == 0x00 || first == 0xE5)
				return pos;
		}
		uint32_t next;
		if (!fat32_read_fat_entry(fs, c, &next) || fat32_is_eoc(next))
			break;
		c = next;
	}

	uint32_t ext = 0;
	for (uint32_t n = 2; n < fs->total_clusters + 2; n++) {
		uint32_t v;
		if (fat32_read_fat_entry(fs, n, &v) && v == 0) { ext = n; break; }
	}
	if (ext == 0) {
		printf("Error: disk full\n");
		return 0;
	}

	uint8_t zeros[512] = {0};
	uint64_t base = fat32_cluster_offset(fs, ext);
	for (uint32_t off = 0; off < fs->cluster_size; off += sizeof(zeros)) {
		if (fseek(fs->img, (long)(base + off), SEEK_SET) != 0 ||
		    fwrite(zeros, 1, sizeof(zeros), fs->img) != sizeof(zeros)) {
			printf("Error: failed to write to image\n");
			return 0;
		}
	}
	/* zero the cluster first, then link it, so a failure never leaves a chain to garbage */
	if (!write_fat_all(fs, ext, 0x0FFFFFFF) || !write_fat_all(fs, last, ext)) {
		printf("Error: failed to write FAT\n");
		return 0;
	}
	return base;
}


void cmd_info(fat32_fs *fs, const tokenlist *tokens) {
	if (tokens->size != 1) {
		printf("Error: usage: info\n");
		return;
	}
	printf("position of root cluster: %u\n", (unsigned)fs->root_cluster);
	printf("bytes per sector: %u\n", (unsigned)fs->bytes_per_sector);
	printf("sectors per cluster: %u\n", (unsigned)fs->sectors_per_cluster);
	printf("total # of clusters in data region: %u\n", (unsigned)fs->total_clusters);
	printf("# of entries in one FAT: %u\n", (unsigned)fs->fat_entries);
	printf("size of image (in bytes): %llu\n", (unsigned long long)fs->image_size);
}


void cmd_cd(fat32_fs *fs, const tokenlist *tokens) {
	const char *name;
	fat32_dirlist list;
	const fat32_dirent *e;
	char disp[FAT32_DISPLAY_NAME_MAX];
	uint32_t target;

	if (tokens->size != 2) {
		printf("Error: usage: cd [DIRNAME]\n");
		return;
	}
	name = tokens->items[1];

	if (strcmp(name, ".") == 0)
		return;
	/* The root directory has no ".." entry on disk; stay at the root. */
	if (strcmp(name, "..") == 0 && cwd_is_root(fs))
		return;

	if (!fat32_read_dir(fs, fs->cwd_cluster, &list))
		return;

	e = fat32_find_entry(&list, name);
	if (e == NULL) {
		printf("Error: '%s' does not exist\n", name);
		goto out;
	}
	if (!fat32_is_dir(e)) {
		printf("Error: '%s' is not a directory\n", name);
		goto out;
	}

	/* A first cluster of 0 in a ".." entry means "the root directory". */
	target = e->first_cluster == 0 ? fs->root_cluster : e->first_cluster;
	if (!fat32_valid_cluster(fs, target)) {
		printf("Error: directory '%s' has an invalid cluster\n", name);
		goto out;
	}

	if (strcmp(name, "..") == 0) {
		path_pop(fs);
	} else {
		fat32_format_name(e, disp);
		/* +2 for the '/' separator and the terminator */
		if (strlen(fs->cwd_path) + strlen(disp) + 2 > sizeof(fs->cwd_path)) {
			printf("Error: path too long\n");
			goto out;
		}
		if (fs->cwd_path[0] != '\0')
			strcat(fs->cwd_path, "/");
		strcat(fs->cwd_path, disp);
	}
	fs->cwd_cluster = target;

out:
	fat32_free_dirlist(&list);
}

void cmd_ls(fat32_fs *fs, const tokenlist *tokens) {
	fat32_dirlist list;
	char disp[FAT32_DISPLAY_NAME_MAX];

	if (tokens->size != 1) {
		printf("Error: usage: ls\n");
		return;
	}
	if (!fat32_read_dir(fs, fs->cwd_cluster, &list))
		return;

	if (cwd_is_root(fs)) {
		if (fat32_find_entry(&list, ".") == NULL)
			printf(".\n");
		if (fat32_find_entry(&list, "..") == NULL)
			printf("..\n");
	}

	for (size_t i = 0; i < list.count; i++) {
		fat32_format_name(&list.entries[i], disp);
		printf("%s\n", disp);
	}
	fat32_free_dirlist(&list);
}


void cmd_mkdir(fat32_fs *fs, const tokenlist *tokens) {
	fat32_dirlist list;
	uint8_t name[11];
	const char *arg;
	size_t len;

	if (tokens->size != 2) {
		printf("Error: usage: mkdir [DIRNAME]\n");
		return;
	}
	arg = tokens->items[1];
	len = strlen(arg);

	if (len == 0 || len > 8) {
		printf("Error: invalid directory name '%s'\n", arg);
		return;
	}

	memset(name, ' ', 11);
	for (size_t i = 0; i < len; i++) {
		char c = arg[i];
		if (c == '.' || c == '/' || c == ' ') {
			printf("Error: invalid directory name '%s'\n", arg);
			return;
		}
		if (c >= 'a' && c <= 'z')
			c = (char)(c - 'a' + 'A');
		name[i] = (uint8_t)c;
	}

	if (!fat32_read_dir(fs, fs->cwd_cluster, &list))
		return;
	bool exists = fat32_find_entry(&list, arg) != NULL;
	fat32_free_dirlist(&list);
	if (exists) {
		printf("Error: '%s' already exists\n", arg);
		return;
	}

	/* ---- find a free slotin the current directory ---- */
	uint64_t slot = 0;
	uint32_t last = fs->cwd_cluster;
	{
		uint32_t c = fs->cwd_cluster, hops = 0;
		while (slot == 0 && fat32_valid_cluster(fs, c) && hops++ <= fs->total_clusters) {
			last = c;
			for (uint32_t off = 0; off + 32 <= fs->cluster_size; off += 32) {
				uint8_t first;
				uint64_t pos = fat32_cluster_offset(fs, c) + off;
				if (!fat32_read_bytes(fs, pos, &first, 1)) {
					printf("Error: failed to read directory\n");
					return;
				}
				if (first == 0x00 || first == 0xE5) {
					slot = pos;
					break;
				}
			}
			if (slot != 0)
				break;
			uint32_t next;
			if (!fat32_read_fat_entry(fs, c, &next) || fat32_is_eoc(next))
				break;
			c = next;
		}
	}

	uint32_t new_clus = 0, ext_clus = 0;
	for (uint32_t n = 2; n < fs->total_clusters + 2; n++) {
		uint32_t v;
		if (fat32_read_fat_entry(fs, n, &v) && v == 0) {
			if (new_clus == 0) {
				new_clus = n;
				if (slot != 0)
					break;
			} else {
				ext_clus = n;
				break;
			}
		}
	}
	if (new_clus == 0 || (slot == 0 && ext_clus == 0)) {
		printf("Error: disk full\n");
		return;
	}

	uint8_t zeros[512];
	memset(zeros, 0, sizeof(zeros));
	uint32_t zero_list[2] = { new_clus, ext_clus };
	for (int z = 0; z < 2; z++) {
		if (zero_list[z] == 0)
			continue;
		uint64_t base = fat32_cluster_offset(fs, zero_list[z]);
		for (uint32_t off = 0; off < fs->cluster_size; off += sizeof(zeros)) {
			if (fseek(fs->img, (long)(base + off), SEEK_SET) != 0 ||
			    fwrite(zeros, 1, sizeof(zeros), fs->img) != sizeof(zeros)) {
				printf("Error: failed to write to image\n");
				return;
			}
		}
	}

	uint8_t de[64];
	memset(de, 0, sizeof(de));
	uint32_t parent = (fs->cwd_cluster == fs->root_cluster) ? 0 : fs->cwd_cluster;
	memcpy(de, ".          ", 11);
	de[11] = 0x10;
	de[20] = (uint8_t)(new_clus >> 16); de[21] = (uint8_t)(new_clus >> 24);
	de[26] = (uint8_t)new_clus;         de[27] = (uint8_t)(new_clus >> 8);
	memcpy(de + 32, "..         ", 11);
	de[32 + 11] = 0x10;
	de[32 + 20] = (uint8_t)(parent >> 16); de[32 + 21] = (uint8_t)(parent >> 24);
	de[32 + 26] = (uint8_t)parent;         de[32 + 27] = (uint8_t)(parent >> 8);
	if (fseek(fs->img, (long)fat32_cluster_offset(fs, new_clus), SEEK_SET) != 0 ||
	    fwrite(de, 1, 64, fs->img) != 64) {
		printf("Error: failed to write to image\n");
		return;
	}

	/* FAT updates, written to EVERY FAT copy */
	struct { uint32_t cluster, value; } upd[3];
	int nupd = 0;
	upd[nupd].cluster = new_clus; upd[nupd++].value = 0x0FFFFFFF;
	if (slot == 0) {
		upd[nupd].cluster = ext_clus; upd[nupd++].value = 0x0FFFFFFF;
		upd[nupd].cluster = last;     upd[nupd++].value = ext_clus;
	}
	for (int u = 0; u < nupd; u++) {
		for (uint32_t f = 0; f < fs->num_fats; f++) {
			uint64_t off = fs->fat_start +
			               (uint64_t)f * fs->fat_size_sectors * fs->bytes_per_sector +
			               (uint64_t)upd[u].cluster * 4;
			uint8_t b[4];
			if (!fat32_read_bytes(fs, off, b, 4)) {
				printf("Error: failed to read FAT\n");
				return;
			}
			uint32_t v = (upd[u].value & 0x0FFFFFFF) | ((uint32_t)b[3] & 0xF0) << 24;
			b[0] = (uint8_t)v;         b[1] = (uint8_t)(v >> 8);
			b[2] = (uint8_t)(v >> 16); b[3] = (uint8_t)(v >> 24);
			if (fseek(fs->img, (long)off, SEEK_SET) != 0 ||
			    fwrite(b, 1, 4, fs->img) != 4) {
				printf("Error: failed to write FAT\n");
				return;
			}
		}
	}

	if (slot == 0)
		slot = fat32_cluster_offset(fs, ext_clus);

	uint8_t ent[32];
	memset(ent, 0, sizeof(ent));
	memcpy(ent, name, 11);
	ent[11] = 0x10;
	ent[20] = (uint8_t)(new_clus >> 16); ent[21] = (uint8_t)(new_clus >> 24);
	ent[26] = (uint8_t)new_clus;         ent[27] = (uint8_t)(new_clus >> 8);
	if (fseek(fs->img, (long)slot, SEEK_SET) != 0 ||
	    fwrite(ent, 1, 32, fs->img) != 32) {
		printf("Error: failed to write directory entry\n");
		return;
	}
	fflush(fs->img);
}

void cmd_creat(fat32_fs *fs, const tokenlist *tokens) {
	fat32_dirlist list;
	uint8_t name[11];
	char upper[16];
	const char *arg;

	if (tokens->size != 2) {
		printf("Error: usage: creat [FILENAME]\n");
		return;
	}
	arg = tokens->items[1];

	if (!make_short_name(arg, name)) {
		printf("Error: invalid file name '%s'\n", arg);
		return;
	}

	size_t i = 0;
	for (; arg[i] != '\0' && i < sizeof(upper) - 1; i++)
		upper[i] = (arg[i] >= 'a' && arg[i] <= 'z') ? (char)(arg[i] - 'a' + 'A') : arg[i];
	upper[i] = '\0';

	if (!fat32_read_dir(fs, fs->cwd_cluster, &list))
		return;
	bool exists = fat32_find_entry(&list, arg) != NULL ||
	              fat32_find_entry(&list, upper) != NULL;
	fat32_free_dirlist(&list);
	if (exists) {
		printf("Error: '%s' already exists\n", arg);
		return;
	}

	uint64_t slot = alloc_dir_slot(fs);
	if (slot == 0)
		return;

	uint8_t ent[32];
	memset(ent, 0, sizeof(ent));
	memcpy(ent, name, 11);
	ent[11] = 0x20;                 /* ATTR_ARCHIVE; first cluster and size stay 0 */

	if (fseek(fs->img, (long)slot, SEEK_SET) != 0 ||
	    fwrite(ent, 1, 32, fs->img) != 32) {
		printf("Error: failed to write directory entry\n");
		return;
	}
	fflush(fs->img);
}

void cmd_open(fat32_fs *fs, const tokenlist *tokens) {
	fat32_dirlist list;
	const fat32_dirent *e;
	char disp[FAT32_DISPLAY_NAME_MAX];
	char path[OPEN_PATH_MAX];
	uint8_t mode;
	int free_slot = -1;
	open_file *f;

	if (tokens->size != 3) {
		printf("Error: usage: open [FILENAME] [FLAGS]\n");
		return;
	}
	if (!parse_mode(tokens->items[2], &mode)) {
		printf("Error: invalid mode '%s'\n", tokens->items[2]);
		return;
	}

	if (!fat32_read_dir(fs, fs->cwd_cluster, &list))
		return;

	e = fat32_find_entry(&list, tokens->items[1]);
	if (e == NULL) {
		printf("Error: '%s' does not exist\n", tokens->items[1]);
		goto out;
	}
	if (fat32_is_dir(e)) {
		printf("Error: '%s' is a directory\n", tokens->items[1]);
		goto out;
	}

	/* Build canonical full path from the on-disk name, not the user's casing */
	fat32_format_name(e, disp);
	build_path(fs, disp, path, sizeof(path));

	for (int i = 0; i < MAX_OPEN_FILES; i++) {
		if (open_table[i].in_use) {
			if (strcmp(open_table[i].path, path) == 0) {
				printf("Error: '%s' is already opened\n", tokens->items[1]);
				goto out;
			}
		} else if (free_slot < 0) {
			free_slot = i;
		}
	}
	if (free_slot < 0) {
		printf("Error: too many open files\n");
		goto out;
	}

	f = &open_table[free_slot];
	f->in_use        = true;
	f->mode          = mode;
	f->offset        = 0;
	f->first_cluster = e->first_cluster;
	f->size          = e->file_size;
	snprintf(f->path, sizeof(f->path), "%s", path);
	snprintf(f->name, sizeof(f->name), "%s", disp);

out:
	fat32_free_dirlist(&list);
}

void cmd_close(fat32_fs *fs, const tokenlist *tokens) {
	fat32_dirlist list;
	const fat32_dirent *e;
	char disp[FAT32_DISPLAY_NAME_MAX];
	char path[OPEN_PATH_MAX];
	int idx;

	if (tokens->size != 2) {
		printf("Error: usage: close [FILENAME]\n");
		return;
	}
	if (!fat32_read_dir(fs, fs->cwd_cluster, &list))
		return;

	e = fat32_find_entry(&list, tokens->items[1]);
	if (e == NULL) {
		printf("Error: '%s' does not exist\n", tokens->items[1]);
		goto out;
	}
	if (fat32_is_dir(e)) {
		printf("Error: '%s' is a directory\n", tokens->items[1]);
		goto out;
	}

	fat32_format_name(e, disp);
	build_path(fs, disp, path, sizeof(path));

	idx = find_open(path);
	if (idx < 0) {
		printf("Error: '%s' is not opened\n", tokens->items[1]);
		goto out;
	}
	memset(&open_table[idx], 0, sizeof(open_table[idx]));

out:
	fat32_free_dirlist(&list);
}

void cmd_lsof(fat32_fs *fs, const tokenlist *tokens) {
	(void)fs;
	if (tokens->size != 1) {
		printf("Error: usage: lsof\n");
		return;
	}

	bool any = false;
	for (int i = 0; i < MAX_OPEN_FILES; i++) {
		if (!open_table[i].in_use)
			continue;
		if (!any) {
			printf("%-5s %-14s %-5s %-10s %s\n",
			       "INDEX", "NAME", "MODE", "OFFSET", "PATH");
			any = true;
		}
		printf("%-5d %-14s %-5s %-10u %s\n", i, open_table[i].name,
		       mode_str(open_table[i].mode), (unsigned)open_table[i].offset,
		       open_table[i].path);
	}
	if (!any)
		printf("No files opened.\n");
}


void cmd_lseek(fat32_fs *fs, const tokenlist *tokens) {
	fat32_dirlist list;
	const fat32_dirent *e;
	char disp[FAT32_DISPLAY_NAME_MAX];
	char path[OPEN_PATH_MAX];
	uint32_t off;
	int idx;

	if (tokens->size != 3) {
		printf("Error: usage: lseek [FILENAME] [OFFSET]\n");
		return;
	}
	if (!parse_u32(tokens->items[2], &off)) {
		printf("Error: invalid offset '%s'\n", tokens->items[2]);
		return;
	}
	if (!fat32_read_dir(fs, fs->cwd_cluster, &list))
		return;

	e = fat32_find_entry(&list, tokens->items[1]);
	if (e == NULL) {
		printf("Error: '%s' does not exist\n", tokens->items[1]);
		goto out;
	}
	if (fat32_is_dir(e)) {
		printf("Error: '%s' is a directory\n", tokens->items[1]);
		goto out;
	}

	fat32_format_name(e, disp);
	build_path(fs, disp, path, sizeof(path));
	idx = find_open(path);
	if (idx < 0) {
		printf("Error: '%s' is not opened\n", tokens->items[1]);
		goto out;
	}
	if (off > open_table[idx].size) {
		printf("Error: offset %u is larger than file size %u\n",
		       (unsigned)off, (unsigned)open_table[idx].size);
		goto out;
	}
	open_table[idx].offset = off;

out:
	fat32_free_dirlist(&list);
}

void cmd_read(fat32_fs *fs, const tokenlist *tokens) {
	fat32_dirlist list;
	const fat32_dirent *e;
	char disp[FAT32_DISPLAY_NAME_MAX];
	char path[OPEN_PATH_MAX];
	uint32_t want, n, clus, in_off, skip, remaining, next;
	uint8_t buf[4096];
	int idx;
	open_file *f;

	if (tokens->size != 3) {
		printf("Error: usage: read [FILENAME] [SIZE]\n");
		return;
	}
	if (!parse_u32(tokens->items[2], &want)) {
		printf("Error: invalid size '%s'\n", tokens->items[2]);
		return;
	}
	if (!fat32_read_dir(fs, fs->cwd_cluster, &list))
		return;

	e = fat32_find_entry(&list, tokens->items[1]);
	if (e == NULL) {
		printf("Error: '%s' does not exist\n", tokens->items[1]);
		goto out;
	}
	if (fat32_is_dir(e)) {
		printf("Error: '%s' is a directory\n", tokens->items[1]);
		goto out;
	}

	fat32_format_name(e, disp);
	build_path(fs, disp, path, sizeof(path));
	idx = find_open(path);
	if (idx < 0) {
		printf("Error: '%s' is not opened\n", tokens->items[1]);
		goto out;
	}
	f = &open_table[idx];
	if (!(f->mode & MODE_R)) {
		printf("Error: '%s' is not opened for reading\n", tokens->items[1]);
		goto out;
	}

	n = want;
	if (f->offset >= f->size)
		n = 0;
	else if (n > f->size - f->offset)
		n = f->size - f->offset;
	if (n == 0)
		goto out;              

	clus = f->first_cluster;
	for (skip = f->offset / fs->cluster_size; skip > 0; skip--) {
		if (!fat32_valid_cluster(fs, clus) ||
		    !fat32_read_fat_entry(fs, clus, &next) || fat32_is_eoc(next)) {
			printf("Error: corrupt cluster chain\n");
			goto out;
		}
		clus = next;
	}

	in_off = f->offset % fs->cluster_size;
	remaining = n;
	while (remaining > 0) {
		uint32_t chunk = fs->cluster_size - in_off;
		if (chunk > remaining)
			chunk = remaining;
		if (!fat32_valid_cluster(fs, clus)) {
			printf("\nError: corrupt cluster chain\n");
			goto out;
		}
		uint64_t pos = fat32_cluster_offset(fs, clus) + in_off;
		for (uint32_t done = 0; done < chunk; ) {
			uint32_t part = chunk - done;
			if (part > sizeof(buf))
				part = sizeof(buf);
			if (!fat32_read_bytes(fs, pos + done, buf, part)) {
				printf("\nError: failed to read file data\n");
				goto out;
			}
			fwrite(buf, 1, part, stdout);
			done += part;
		}
		remaining -= chunk;
		in_off = 0;
		if (remaining > 0) {
			if (!fat32_read_fat_entry(fs, clus, &next) || fat32_is_eoc(next)) {
				printf("\nError: corrupt cluster chain\n");
				goto out;
			}
			clus = next;
		}
	}
	printf("\n");
	f->offset += n;

out:
	fat32_free_dirlist(&list);
}

void cmd_rm(fat32_fs *fs, const tokenlist *tokens){
	fat32_dirlist list;
	const fat32_dirent *e;
	char disp[FAT32_DISPLAY_NAME_MAX];
	char path[OPEN_PATH_MAX];
	uint8_t deleted = 0xE5;

	//check arg count
	if(tokens->size !=2){
		printf("error: usage: rm[FILENAME]\n");
		return;
	}
	if(!fat32_read_dir(fs, fs->cwd_cluster,&list))
		return;
	e = fat32_find_entry(&list, tokens->items[1]);
	if (e==NULL){
		printf("error: '%s' does not exist\n", tokens->items[1]);
		goto out;
	}
	if (fat32_is_dir(e)){
		printf("error: '%s' is a directory\n", tokens->items[1]);
		goto out;
	}
	fat32_format_name(e,disp);
	build_path(fs,disp,path,sizeof(path));
	if(find_open(path)>=0){
		printf("error: '%s' is opened\n", tokens->items[1]);
		goto out;
	}
	if(!free_cluster_chain(fs,e->first_cluster)){
		printf("error: failed to free clusters\n");
		goto out;
	}
	if(fseek(fs->img,(long)e->entry_offset, SEEK_SET)!= 0 || fwrite(&deleted,1,1,fs->img)!=1){
		printf("error:failed to delete directory entry\n");
		goto out;
	}
	fflush(fs->img);

	out:
		fat32_free_dirlist(&list);
}
void cmd_rmdir(fat32_fs *fs, const tokenlist *tokens){
	fat32_dirlist list;
	fat32_dirlist children;
	const fat32_dirent *e;
	char disp[FAT32_DISPLAY_NAME_MAX];
	char path[OPEN_PATH_MAX];
	uint8_t deleted =0xE5;
	size_t len;

	//check arg count
	if(tokens->size !=2){
		printf("error: suage: rmdir [DIRNAME]\n");
		return;
	}

	if(strcmp(tokens->items[1], ".")==0 || strcmp(tokens->items[1],"..")==0){
		printf("error: cannot remove . or ..\n");
		return;
	}
	if(!fat32_read_dir(fs,fs->cwd_cluster,&list))
		return;
	e=fat32_find_entry(&list,tokens->items[1]);
	if (e==NULL){
		printf("error: '%s' does not exist\n", tokens->items[1]);
		goto out;
	}
	if (!fat32_is_dir(e)){
		printf("error: '%s' is not a directory\n", tokens->items[1]);
		goto out;
	}
	fat32_format_name(e,disp);
	build_path(fs,disp,path,sizeof(path));
	len=strlen(path);

	for (int i=0;i<MAX_OPEN_FILES;i++){
		if (open_table[i].in_use &&
		    strncmp(open_table[i].path, path, len) == 0 &&
		    open_table[i].path[len] == '/') {
			printf("error:directory contains open files\n");
			goto out;
		}
	}
	if(!fat32_read_dir(fs,e->first_cluster,&children))
	{
		goto out;
	}
	for(size_t i=0;i<children.count;i++)
	{
		fat32_format_name(&children.entries[i],disp);
		if(strcmp(disp,".")!=0 && strcmp(disp,"..")!=0){
			printf("error:directory is not empty\n");
			fat32_free_dirlist(&children);
			goto out;
		}
	}
	fat32_free_dirlist(&children);

	if(!free_cluster_chain(fs,e->first_cluster)){
		printf("error: failed to free clusters\n");
		goto out;
	}
	if(fseek(fs->img,(long)e->entry_offset, SEEK_SET)!= 0 || fwrite(&deleted,1,1,fs->img)!=1){
		printf("error:failed to delete directory entry\n");
		goto out;
	}
	fflush(fs->img);

	out:
		fat32_free_dirlist(&list);

}
void cmd_mv(fat32_fs *fs, const tokenlist *tokens) {
    fat32_dirlist list;
    fat32_dirlist children;
    const fat32_dirent *src;
    const fat32_dirent *dest;
    char disp[FAT32_DISPLAY_NAME_MAX];
    char path[OPEN_PATH_MAX];
    uint8_t name[11];
    uint8_t raw[32];
    uint8_t deleted = 0xE5;
    uint32_t saved_cluster;
    uint64_t slot;
    size_t len;

    if (tokens->size != 3) {
        printf("Error: usage: mv [SOURCE] [DESTINATION]\n");
        return;
    }

    if (strcmp(tokens->items[1], ".") == 0 || strcmp(tokens->items[1], "..") == 0 || 
		strcmp(tokens->items[2], ".") == 0 || strcmp(tokens->items[2], "..") == 0) {
        printf("Error: cannot move . or ..\n");
        return;
    }

    if (!fat32_read_dir(fs, fs->cwd_cluster, &list))
        return;

    src = fat32_find_entry(&list, tokens->items[1]);
    dest = fat32_find_entry(&list, tokens->items[2]);

    if (src == NULL) {
        printf("Error: source does not exist\n");
        goto out;
    }

    fat32_format_name(src, disp);
    build_path(fs, disp, path, sizeof(path));
    len = strlen(path);

    for (int i = 0; i < MAX_OPEN_FILES; i++) {
        if (!open_table[i].in_use)
            continue;

        if (strcmp(open_table[i].path, path) == 0 || (fat32_is_dir(src) 
			&& strncmp(open_table[i].path, path, len) == 0 && open_table[i].path[len] == '/')) {
            printf("Error: source contains or is an open file\n");
            goto out;
        }
    }

    memcpy(raw, src->raw, sizeof(raw));

    if (dest == NULL) {
        if (!make_short_name(tokens->items[2], name)) {
            printf("Error: invalid destination name\n");
            goto out;
        }

        memcpy(raw, name, 11);

        if (fseek(fs->img, (long)src->entry_offset, SEEK_SET) != 0 ||
            fwrite(raw, 1, sizeof(raw), fs->img) != sizeof(raw)) {
            printf("Error: failed to rename entry\n");
            goto out;
        }

        fflush(fs->img);
        goto out;
    }

    if (!fat32_is_dir(dest)) {
        printf("Error: destination is a file\n");
        goto out;
    }

    if (src->entry_offset == dest->entry_offset) {
        printf("Error: cannot move directory into itself\n");
        goto out;
    }

    if (!fat32_read_dir(fs, dest->first_cluster, &children))
        goto out;

    if (fat32_find_entry(&children, disp) != NULL) {
        printf("Error: entry already exists in destination\n");
        fat32_free_dirlist(&children);
        goto out;
    }

    fat32_free_dirlist(&children);

    saved_cluster = fs->cwd_cluster;
    fs->cwd_cluster = dest->first_cluster;
    slot = alloc_dir_slot(fs);
    fs->cwd_cluster = saved_cluster;

    if (slot == 0)
        goto out;

    if (fseek(fs->img, (long)slot, SEEK_SET) != 0 ||
        fwrite(raw, 1, sizeof(raw), fs->img) != sizeof(raw)) {
        printf("Error: failed to move entry\n");
        goto out;
    }

    if (fat32_is_dir(src)) {
        uint64_t parent_offset =
            fat32_cluster_offset(fs, src->first_cluster) + 32;

        DirEntry parent;

        if (!fat32_read_bytes(fs, parent_offset,
                              &parent, sizeof(parent))) {
            printf("Error: failed to read parent entry\n");
            goto out;
        }

        parent.fst_clus_hi = (uint16_t)(dest->first_cluster >> 16);
        parent.fst_clus_lo = (uint16_t)(dest->first_cluster & 0xFFFF);

        if (fseek(fs->img, (long)parent_offset, SEEK_SET) != 0 ||
            fwrite(&parent, 1, sizeof(parent), fs->img)
                != sizeof(parent)) {
            printf("Error: failed to update parent entry\n");
            goto out;
        }
    }

    if (fseek(fs->img, (long)src->entry_offset, SEEK_SET) != 0 ||
        fwrite(&deleted, 1, 1, fs->img) != 1) {
        printf("Error: failed to remove original entry\n");
        goto out;
    }

    fflush(fs->img);

out:
    fat32_free_dirlist(&list);
}
void cmd_write(fat32_fs *fs, const tokenlist *tokens) {
    fat32_dirlist list;
    const fat32_dirent *e;
    char disp[FAT32_DISPLAY_NAME_MAX];
    char path[OPEN_PATH_MAX];
    const char *str;
    size_t len;
    int idx;
    open_file *f;
    uint32_t clus, next, last, first;
    uint32_t remaining, in_off, skip;
    uint32_t end, new_size;
    uint32_t needed, allocated, extra, available;
    uint32_t value;

    if (tokens->size != 3) {
        printf("Error: usage: write [FILENAME] [STRING]\n");
        return;
    }

    str = tokens->items[2];
    len = strlen(str);

    if (len < 2 || str[0] != '"' || str[len - 1] != '"') {
        printf("Error: string must be enclosed in quotes\n");
        return;
    }

    str++;
    len -= 2;

    if (!fat32_read_dir(fs, fs->cwd_cluster, &list))
        return;

    e = fat32_find_entry(&list, tokens->items[1]);

    if (e == NULL) {
        printf("Error: file does not exist\n");
        goto out;
    }

    if (fat32_is_dir(e)) {
        printf("Error: entry is a directory\n");
        goto out;
    }

    fat32_format_name(e, disp);
    build_path(fs, disp, path, sizeof(path));
    idx = find_open(path);

    if (idx < 0) {
        printf("Error: file is not opened\n");
        goto out;
    }

    f = &open_table[idx];

    if (!(f->mode & MODE_W)) {
        printf("Error: file is not opened for writing\n");
        goto out;
    }

    if (len == 0)
        goto out;

    if (len > UINT32_MAX - f->offset) {
        printf("Error: file size is too large\n");
        goto out;
    }

    end = f->offset + (uint32_t)len;
    new_size = end > f->size ? end : f->size;

    needed = (new_size - 1) / fs->cluster_size + 1;

    first = f->first_cluster;
    clus = first;
    last = 0;
    allocated = 0;

    while (clus != 0) {
        if (!fat32_valid_cluster(fs, clus) ||
            allocated >= fs->total_clusters ||
            !fat32_read_fat_entry(fs, clus, &next)) {
            printf("Error: corrupt cluster chain\n");
            goto out;
        }

        allocated++;
        last = clus;

        if (fat32_is_eoc(next))
            break;

        if (next == 0) {
            printf("Error: corrupt cluster chain\n");
            goto out;
        }

        clus = next;
    }

    extra = needed > allocated ? needed - allocated : 0;
    available = 0;

    for (uint32_t c = 2;
         c < fs->total_clusters + 2 && available < extra;
         c++) {
        if (!fat32_read_fat_entry(fs, c, &value)) {
            printf("Error: failed to read FAT\n");
            goto out;
        }

        if (value == 0)
            available++;
    }

    if (available < extra) {
        printf("Error: disk full\n");
        goto out;
    }

    while (allocated < needed) {
        uint32_t new_cluster = find_free_cluster(fs);

        if (new_cluster == 0 ||
            !write_fat_all(fs, new_cluster, EOC)) {
            printf("Error: failed to allocate cluster\n");
            goto out;
        }

        if (last == 0) {
            first = new_cluster;
        } else if (!write_fat_all(fs, last, new_cluster)) {
            printf("Error: failed to link cluster\n");
            goto out;
        }

        last = new_cluster;
        allocated++;
    }

    clus = first;

    for (skip = f->offset / fs->cluster_size; skip > 0; skip--) {
        if (!fat32_read_fat_entry(fs, clus, &next) ||
            !fat32_valid_cluster(fs, next)) {
            printf("Error: corrupt cluster chain\n");
            goto out;
        }

        clus = next;
    }

    in_off = f->offset % fs->cluster_size;
    remaining = (uint32_t)len;

    while (remaining > 0) {
        uint32_t chunk = fs->cluster_size - in_off;

        if (chunk > remaining)
            chunk = remaining;

        uint64_t pos = fat32_cluster_offset(fs, clus) + in_off;

        if (fseek(fs->img, (long)pos, SEEK_SET) != 0 ||
            fwrite(str, 1, chunk, fs->img) != chunk) {
            printf("Error: failed to write file data\n");
            goto out;
        }

        str += chunk;
        remaining -= chunk;
        in_off = 0;

        if (remaining > 0) {
            if (!fat32_read_fat_entry(fs, clus, &next) ||
                !fat32_valid_cluster(fs, next)) {
                printf("Error: corrupt cluster chain\n");
                goto out;
            }

            clus = next;
        }
    }

    DirEntry entry;
    memcpy(&entry, e->raw, sizeof(entry));

    entry.fst_clus_hi = (uint16_t)(first >> 16);
    entry.fst_clus_lo = (uint16_t)(first & 0xFFFF);
    entry.file_size = new_size;

    if (fseek(fs->img, (long)e->entry_offset, SEEK_SET) != 0 ||
        fwrite(&entry, 1, sizeof(entry), fs->img) != sizeof(entry)) {
        printf("Error: failed to update directory entry\n");
        goto out;
    }

    f->first_cluster = first;
    f->size = new_size;
    f->offset = end;

    fflush(fs->img);

out:
    fat32_free_dirlist(&list);
}
typedef void (*cmd_handler)(fat32_fs *, const tokenlist *);
/*
static void cmd_todo(fat32_fs *fs, const tokenlist *tokens) {
	(void)fs;
	printf("Error: '%s' is not implemented yet\n", tokens->items[0]);
}
*/
static const struct {
	const char *name;
	cmd_handler handler;
} command_table[] = {
	{ "info",  cmd_info },
	{ "cd",    cmd_cd },
	{ "ls",    cmd_ls },
	{ "mkdir", cmd_mkdir },
	{ "creat", cmd_creat },
	{ "open",  cmd_open },
	{ "close", cmd_close },
	{ "lsof",  cmd_lsof },
	{ "lseek", cmd_lseek },
	{ "read",  cmd_read },
	{ "write", cmd_write },
	{ "mv",    cmd_mv },
	{ "rm",    cmd_rm },
	{ "rmdir", cmd_rmdir },
};

bool execute_command(fat32_fs *fs, const tokenlist *tokens) {
	const char *cmd;

	if (tokens->size == 0)
		return true;
	cmd = tokens->items[0];

	if (strcmp(cmd, "exit") == 0) {
		if (tokens->size != 1) {
			printf("Error: usage: exit\n");
			return true;
		}
		return false;
	}

	for (size_t i = 0; i < sizeof(command_table) / sizeof(command_table[0]); i++) {
		if (strcmp(cmd, command_table[i].name) == 0) {
			command_table[i].handler(fs, tokens);
			return true;
		}
	}
	printf("Error: unknown command '%s'\n", cmd);
	return true;
}
