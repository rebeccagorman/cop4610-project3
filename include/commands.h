#pragma once

#include <stdbool.h>
#include "fat32.h"
#include "lexer.h"

bool execute_command(fat32_fs *fs, const tokenlist *tokens);

/* Part 1 */
void cmd_info(fat32_fs *fs, const tokenlist *tokens);
/* Part 2 */
void cmd_cd(fat32_fs *fs, const tokenlist *tokens);
void cmd_ls(fat32_fs *fs, const tokenlist *tokens);
