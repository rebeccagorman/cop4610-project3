#include "lexer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

char *get_input(void) {
	size_t cap = 64, len = 0;
	char *buffer = (char *)malloc(cap);
	int c;

	if (buffer == NULL)
		return NULL;

	while ((c = fgetc(stdin)) != EOF && c != '\n') {
		if (c == '\r')
			continue;
		if (len + 1 >= cap) {
			char *tmp;
			cap *= 2;
			tmp = (char *)realloc(buffer, cap);
			if (tmp == NULL) {
				free(buffer);
				return NULL;
			}
			buffer = tmp;
		}
		buffer[len++] = (char)c;
	}

	if (c == EOF && len == 0) {
		free(buffer);
		return NULL;
	}

	buffer[len] = '\0';
	return buffer;
}

tokenlist *new_tokenlist(void) {
	tokenlist *tokens = (tokenlist *)malloc(sizeof(tokenlist));
	tokens->size = 0;
	tokens->items = (char **)malloc(sizeof(char *));
	tokens->items[0] = NULL; /* make NULL terminated */
	return tokens;
}

void add_token(tokenlist *tokens, char *item) {
	size_t i = tokens->size;

	tokens->items = (char **)realloc(tokens->items, (i + 2) * sizeof(char *));
	tokens->items[i] = (char *)malloc(strlen(item) + 1);
	tokens->items[i + 1] = NULL;
	strcpy(tokens->items[i], item);

	tokens->size += 1;
}

tokenlist *get_tokens(char *input) {
	char *buf = (char *)malloc(strlen(input) + 1);
	strcpy(buf, input);
	tokenlist *tokens = new_tokenlist();
	char *tok = buf;
	char *start;

	while (*tok != '\0')
	{
		// Skip spaces and tabs
		while (*tok == ' ' || *tok == '\t')
			tok++;

		if (*tok == '\0')
			break;

		start = tok;

		// Keep quoted strings together
		if (*tok == '"') {
			tok++;

			while (*tok != '\0' && *tok != '"')
				tok++;

			if (*tok == '"')
				tok++;
		}
		else {
			while (*tok != '\0' && *tok != ' ' && *tok != '\t')
				tok++;
		}

		if (*tok != '\0') {
			*tok = '\0';
			tok++;
		}

		add_token(tokens, start);
	}
	free(buf);
	return tokens;
}

void free_tokens(tokenlist *tokens) {
	for (size_t i = 0; i < tokens->size; i++)
		free(tokens->items[i]);
	free(tokens->items);
	free(tokens);
}
