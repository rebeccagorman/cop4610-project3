#include <stdio.h>
#include <stdlib.h>

#include "commands.h"
#include "fat32.h"
#include "lexer.h"

static void print_prompt(const fat32_fs *fs) {
	if (fs->cwd_path[0] == '\0')
		printf("%s/> ", fs->image_name);
	else
		printf("%s/%s/> ", fs->image_name, fs->cwd_path);
	fflush(stdout);
}

int main(int argc, char **argv) {
	fat32_fs fs;
	bool running = true;

	if (argc != 2) {
		fprintf(stderr, "Usage: %s [FAT32 ISO]\n", argv[0]);
		return EXIT_FAILURE;
	}
	if (!fat32_mount(&fs, argv[1]))
		return EXIT_FAILURE;

	while (running) {
		print_prompt(&fs);

		char *input = get_input();
		if (input == NULL) {        
			printf("\n");
			break;
		}

		tokenlist *tokens = get_tokens(input);
		running = execute_command(&fs, tokens);

		free(input);
		free_tokens(tokens);
	}

	fat32_unmount(&fs);
	return EXIT_SUCCESS;
}
