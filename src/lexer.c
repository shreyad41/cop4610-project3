/*
 * lexer.c - Provided input lexer (from Project 1).
 * The demo main() that came with it was removed: src/main.c owns main().
 */
#include "lexer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>

char *get_input(void)
{
	char *buffer = NULL;
	int bufsize = 0;
	char line[5];
	while (fgets(line, 5, stdin) != NULL)
	{
		int addby = 0;
		char *newln = strchr(line, '\n');
		if (newln != NULL)
			addby = newln - line;
		else
			addby = 5 - 1;
		buffer = (char *)realloc(buffer, bufsize + addby);
		memcpy(&buffer[bufsize], line, addby);
		bufsize += addby;
		if (newln != NULL)
			break;
	}
	buffer = (char *)realloc(buffer, bufsize + 1);
	buffer[bufsize] = 0;
	return buffer;
}

tokenlist *new_tokenlist(void)
{
	tokenlist *tokens = (tokenlist *)malloc(sizeof(tokenlist));
	tokens->size = 0;
	tokens->items = (char **)malloc(sizeof(char *));
	tokens->items[0] = NULL; /* make NULL terminated */
	return tokens;
}

void add_token(tokenlist *tokens, char *item)
{
	size_t i = tokens->size;

	tokens->items = (char **)realloc(tokens->items, (i + 2) * sizeof(char *));
	tokens->items[i] = (char *)malloc(strlen(item) + 1);
	tokens->items[i + 1] = NULL;
	strcpy(tokens->items[i], item);

	tokens->size += 1;
}

tokenlist *get_tokens(char *input)
{
	char *buf = (char *)malloc(strlen(input) + 1);
	strcpy(buf, input);
	tokenlist *tokens = new_tokenlist();
	char *tok = buf;

	while (*tok != '\0')
	{
		while (*tok == ' ')
			tok++;

		if (*tok == '\0')
			break;

		char *start;
		size_t len;

		if (*tok == '"')
		{
			start = ++tok;
			while (*tok != '"' && *tok != '\0')
				tok++;

			len = tok - start;

			char *item = (char *)malloc(len + 1);
			memcpy(item, start, len);
			item[len] = '\0';

			add_token(tokens, item);
			free(item);

			if (*tok == '"')
				tok++;
		}
		else
		{
			start = tok;
			while (*tok != ' ' && *tok != '\0')
				tok++;
			len = tok - start;

			char *item = (char *)malloc(len + 1);
			memcpy(item, start, len);
			item[len] = '\0';

			add_token(tokens, item);
			free(item);
		}
	}

	free(buf);
	return tokens;
	/*
	char *tok = strtok(buf, " ");
	while (tok != NULL)
	{
		add_token(tokens, tok);
		tok = strtok(NULL, " ");
	}
	free(buf);
	return tokens;
	*/
}

void free_tokens(tokenlist *tokens)
{
	for (size_t i = 0; i < tokens->size; i++)
		free(tokens->items[i]);
	free(tokens->items);
	free(tokens);
}