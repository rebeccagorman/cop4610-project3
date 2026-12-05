#include "fat32.h"

#include <ctype.h>
#include <limits.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

static uint16_t le16(const uint8_t *p) {
	return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t le32(const uint8_t *p) {
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	       ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool is_power_of_two(uint32_t v) {
	return v != 0 && (v & (v - 1)) == 0;
}

bool fat32_read_bytes(fat32_fs *fs, uint64_t offset, void *buf, size_t len) {
	if (fs->img == NULL || offset > (uint64_t)LONG_MAX)
		return false;
	if (fseek(fs->img, (long)offset, SEEK_SET) != 0)
		return false;
	return fread(buf, 1, len, fs->img) == len;
}

bool fat32_mount(fat32_fs *fs, const char *path) {
	uint8_t bs[512];
	const char *base, *slash;
	long size;

	memset(fs, 0, sizeof(*fs));

	fs->img = fopen(path, "r+b");
	if (fs->img == NULL) {
		fprintf(stderr, "Error: cannot open image '%s': %s\n", path, strerror(errno));
		return false;
	}

	if (fseek(fs->img, 0, SEEK_END) != 0 || (size = ftell(fs->img)) < 0) {
		fprintf(stderr, "Error: cannot determine size of '%s'\n", path);
		goto fail;
	}
	fs->image_size = (uint64_t)size;

	if (fs->image_size < sizeof(bs) ||
	    fseek(fs->img, 0, SEEK_SET) != 0 ||
	    fread(bs, 1, sizeof(bs), fs->img) != sizeof(bs)) {
		fprintf(stderr, "Error: '%s' is too small to contain a boot sector\n", path);
		goto fail;
	}

	if (bs[510] != 0x55 || bs[511] != 0xAA) {
		fprintf(stderr, "Error: '%s' has no valid boot sector signature\n", path);
		goto fail;
	}

	fs->bytes_per_sector     = le16(bs + 11);
	fs->sectors_per_cluster  = bs[13];
	fs->reserved_sectors     = le16(bs + 14);
	fs->num_fats             = bs[16];
	fs->fat_size_sectors     = le32(bs + 36);
	fs->root_cluster         = le32(bs + 44);
	fs->total_sectors        = le16(bs + 19) ? le16(bs + 19) : le32(bs + 32);

	if (le16(bs + 17) != 0 || le16(bs + 22) != 0 || fs->fat_size_sectors == 0) {
		fprintf(stderr, "Error: '%s' is not a FAT32 image\n", path);
		goto fail;
	}
	if (!is_power_of_two(fs->bytes_per_sector) ||
	    fs->bytes_per_sector < 512 || fs->bytes_per_sector > 4096 ||
	    !is_power_of_two(fs->sectors_per_cluster) || fs->sectors_per_cluster > 128 ||
	    fs->reserved_sectors == 0 || fs->num_fats == 0 ||
	    fs->total_sectors == 0 || fs->root_cluster < 2) {
		fprintf(stderr, "Error: '%s' has a corrupt FAT32 boot sector\n", path);
		goto fail;
	}

	fs->cluster_size = fs->bytes_per_sector * fs->sectors_per_cluster;
	fs->fat_entries  = (uint32_t)(((uint64_t)fs->fat_size_sectors * fs->bytes_per_sector) / 4);
	fs->fat_start    = (uint64_t)fs->reserved_sectors * fs->bytes_per_sector;
	{
		uint64_t meta_sectors = (uint64_t)fs->reserved_sectors +
		                        (uint64_t)fs->num_fats * fs->fat_size_sectors;
		if (meta_sectors >= fs->total_sectors) {
			fprintf(stderr, "Error: '%s' has a corrupt FAT32 boot sector\n", path);
			goto fail;
		}
		fs->data_start     = meta_sectors * fs->bytes_per_sector;
		fs->total_clusters = (uint32_t)((fs->total_sectors - meta_sectors) /
		                                fs->sectors_per_cluster);
	}
	if (fs->total_clusters + 2 > fs->fat_entries)
		fs->total_clusters = fs->fat_entries > 2 ? fs->fat_entries - 2 : 0;

	if (!fat32_valid_cluster(fs, fs->root_cluster)) {
		fprintf(stderr, "Error: '%s' has an invalid root cluster\n", path);
		goto fail;
	}

	base = path;
	for (slash = path; *slash; slash++)
		if (*slash == '/' || *slash == '\\')
			base = slash + 1;
	strncpy(fs->image_name, base, FAT32_IMAGE_NAME_MAX - 1);
	fs->image_name[FAT32_IMAGE_NAME_MAX - 1] = '\0';

	fs->cwd_cluster = fs->root_cluster;
	fs->cwd_path[0] = '\0';
	return true;

fail:
	fclose(fs->img);
	fs->img = NULL;
	return false;
}

void fat32_unmount(fat32_fs *fs) {
	if (fs->img != NULL) {
		fflush(fs->img);
		fclose(fs->img);
		fs->img = NULL;
	}
}

bool fat32_valid_cluster(const fat32_fs *fs, uint32_t cluster) {
	return cluster >= 2 && cluster - 2 < fs->total_clusters;
}

uint64_t fat32_cluster_offset(const fat32_fs *fs, uint32_t cluster) {
	return fs->data_start + (uint64_t)(cluster - 2) * fs->cluster_size;
}

bool fat32_is_eoc(uint32_t v) {
	return (v & FAT32_CLUSTER_MASK) >= FAT32_EOC_MIN;
}

bool fat32_read_fat_entry(fat32_fs *fs, uint32_t cluster, uint32_t *value) {
	uint8_t b[4];

	if (cluster >= fs->fat_entries)
		return false;
	if (!fat32_read_bytes(fs, fs->fat_start + (uint64_t)cluster * 4, b, 4))
		return false;
	*value = le32(b) & FAT32_CLUSTER_MASK;
	return true;
}

static bool dirlist_push(fat32_dirlist *list, size_t *cap, const fat32_dirent *e) {
	if (list->count == *cap) {
		size_t ncap = *cap ? *cap * 2 : 32;
		fat32_dirent *tmp = (fat32_dirent *)realloc(list->entries, ncap * sizeof(*tmp));
		if (tmp == NULL)
			return false;
		list->entries = tmp;
		*cap = ncap;
	}
	list->entries[list->count++] = *e;
	return true;
}

bool fat32_read_dir(fat32_fs *fs, uint32_t cluster, fat32_dirlist *out) {
	uint8_t *buf;
	size_t cap = 0;
	uint32_t hops = 0;
	bool done = false;

	out->entries = NULL;
	out->count = 0;

	buf = (uint8_t *)malloc(fs->cluster_size);
	if (buf == NULL) {
		printf("Error: out of memory\n");
		return false;
	}

	while (!done) {
		uint32_t next;

		if (!fat32_valid_cluster(fs, cluster) || hops++ > fs->total_clusters) {
			printf("Error: corrupt directory (bad cluster chain)\n");
			goto fail;
		}
		if (!fat32_read_bytes(fs, fat32_cluster_offset(fs, cluster), buf,
		                      fs->cluster_size)) {
			printf("Error: failed to read directory data from image\n");
			goto fail;
		}

		for (uint32_t off = 0; off + FAT32_DIRENT_SIZE <= fs->cluster_size;
		     off += FAT32_DIRENT_SIZE) {
			const uint8_t *p = buf + off;
			fat32_dirent e;

			if (p[0] == 0x00) {       
				done = true;
				break;
			}
			if (p[0] == 0xE5)     
				continue;
			if ((p[11] & 0x3F) == ATTR_LONG_NAME) 
				continue;
			if (p[11] & ATTR_VOLUME_ID) 
				continue;

			memcpy(e.name, p, 11);
			if ((uint8_t)e.name[0] == 0x05)
				e.name[0] = (char)0xE5;
			e.attr          = p[11];
			e.first_cluster = ((uint32_t)le16(p + 20) << 16) | le16(p + 26);
			e.file_size     = le32(p + 28);
			e.entry_offset  = fat32_cluster_offset(fs, cluster) + off;
			memcpy(e.raw, p, FAT32_DIRENT_SIZE);

			if (!dirlist_push(out, &cap, &e)) {
				printf("Error: out of memory\n");
				goto fail;
			}
		}
		if (done)
			break;

		if (!fat32_read_fat_entry(fs, cluster, &next)) {
			printf("Error: failed to read FAT\n");
			goto fail;
		}
		if (fat32_is_eoc(next))
			break;
		cluster = next; 
	}

	free(buf);
	return true;

fail:
	free(buf);
	fat32_free_dirlist(out);
	return false;
}

void fat32_free_dirlist(fat32_dirlist *list) {
	free(list->entries);
	list->entries = NULL;
	list->count = 0;
}

void fat32_format_name(const fat32_dirent *e, char out[FAT32_DISPLAY_NAME_MAX]) {
	int n = 0, base_len = 8, ext_len = 3;

	while (base_len > 0 && e->name[base_len - 1] == ' ')
		base_len--;
	while (ext_len > 0 && e->name[8 + ext_len - 1] == ' ')
		ext_len--;

	for (int i = 0; i < base_len; i++)
		out[n++] = e->name[i];
	if (ext_len > 0) {
		out[n++] = '.';
		for (int i = 0; i < ext_len; i++)
			out[n++] = e->name[8 + i];
	}
	out[n] = '\0';
}

const fat32_dirent *fat32_find_entry(const fat32_dirlist *list, const char *name) {
	char disp[FAT32_DISPLAY_NAME_MAX];

	for (size_t i = 0; i < list->count; i++) {
		const char *a, *b;
		fat32_format_name(&list->entries[i], disp);
		for (a = disp, b = name; *a && *b; a++, b++)
			if (toupper((unsigned char)*a) != toupper((unsigned char)*b))
				break;
		if (*a == '\0' && *b == '\0')
			return &list->entries[i];
	}
	return NULL;
}

bool fat32_is_dir(const fat32_dirent *e) {
	return (e->attr & ATTR_DIRECTORY) != 0;
}
