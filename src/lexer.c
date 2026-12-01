#define _POSIX_C_SOURCE 200809L
#include "lexer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

/* Starter lexer interface, with EOF and allocation failure handling. */
char *get_input(void)
{
    char *buffer = NULL;
    size_t capacity = 0;
    if (getline(&buffer, &capacity, stdin) < 0) {
        free(buffer);
        return NULL;
    }
    return buffer;
}

tokenlist *new_tokenlist(void)
{
    tokenlist *tokens = malloc(sizeof *tokens);
    if (!tokens) return NULL;
    tokens->size = 0;
    tokens->items = malloc(sizeof *tokens->items);
    if (!tokens->items) { free(tokens); return NULL; }
    tokens->items[0] = NULL;
    return tokens;
}

/* On failure, leave the list unchanged; get_tokens detects this. */
void add_token(tokenlist *tokens, char *item)
{
    char *copy = malloc(strlen(item) + 1);
    if (!copy) return;
    strcpy(copy, item);
    char **items = realloc(tokens->items, (tokens->size + 2) * sizeof *items);
    if (!items) { free(copy); return; }
    tokens->items = items;
    tokens->items[tokens->size++] = copy;
    tokens->items[tokens->size] = NULL;
}

tokenlist *get_tokens(char *input)
{
    char *buf = malloc(strlen(input) + 1);
    if (!buf) return NULL;
    strcpy(buf, input);
    tokenlist *tokens = new_tokenlist();
    if (!tokens) { free(buf); return NULL; }
    char *tok = strtok(buf, " \t\r\n");
    while (tok) {
        size_t previous = tokens->size;
        add_token(tokens, tok);
        if (tokens->size == previous) {
            free(buf);
            free_tokens(tokens);
            return NULL;
        }
        tok = strtok(NULL, " \t\r\n");
    }
    free(buf);
    return tokens;
}

void free_tokens(tokenlist *tokens)
{
    if (!tokens) return;
    for (size_t i = 0; i < tokens->size; ++i) free(tokens->items[i]);
    free(tokens->items);
    free(tokens);
}
