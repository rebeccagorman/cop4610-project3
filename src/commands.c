#include "commands.h"

#include <stdio.h>
#include <string.h>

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

typedef void (*cmd_handler)(fat32_fs *, const tokenlist *);

static void cmd_todo(fat32_fs *fs, const tokenlist *tokens) {
	(void)fs;
	printf("Error: '%s' is not implemented yet\n", tokens->items[0]);
}

static const struct {
	const char *name;
	cmd_handler handler;
} command_table[] = {
	{ "info",  cmd_info },
	{ "cd",    cmd_cd },
	{ "ls",    cmd_ls },
	{ "mkdir", cmd_todo },   
	{ "creat", cmd_todo },   
	{ "open",  cmd_todo },   
	{ "close", cmd_todo },   
	{ "lsof",  cmd_todo },   
	{ "lseek", cmd_todo },   
	{ "read",  cmd_todo },   
	{ "write", cmd_todo },  
	{ "mv",    cmd_todo }, 
	{ "rm",    cmd_todo },  
	{ "rmdir", cmd_todo }, 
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
