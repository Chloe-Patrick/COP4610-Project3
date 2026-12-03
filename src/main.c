#include "fat32.h"
#include "lexer.h"
#include <string.h>

static void command_exit(Fat32 *fs)
{
    fat32_close(fs);
}

int main(int argc, char *argv[])
{
    if (argc != 2) {
        fprintf(stderr, "Usage: %s [FAT32 image]\n", argv[0]);
        return EXIT_FAILURE;
    }
    Fat32 fs;
    if (!fat32_mount(&fs, argv[1])) return EXIT_FAILURE;
    const char *image_name = strrchr(argv[1], '/');
    image_name = image_name ? image_name + 1 : argv[1];
    for (;;) {
        printf("%s%s> ", image_name, fs.path);
        fflush(stdout);
        char *input = get_input();
        if (!input) {
            if (ferror(stdin)) fprintf(stderr, "Error: unable to read input.\n");
            break;
        }
        tokenlist *tokens = get_tokens(input);
        free(input);
        if (!tokens) {
            fprintf(stderr, "Error: out of memory.\n");
            continue;
        }
        bool quit = false;
        if (tokens->size) {
            const char *cmd = tokens->items[0];
            if (strcmp(cmd, "cd") == 0) {
                if (tokens->size == 2) command_cd(&fs, tokens->items[1]);
                else fprintf(stderr, "Usage: cd [DIRNAME]\n");
            } else if (strcmp(cmd, "mkdir") == 0 || strcmp(cmd, "creat") == 0 ||
                       strcmp(cmd, "close") == 0) {
                if (tokens->size != 2) fprintf(stderr, "Usage: %s [NAME]\n", cmd);
                else if (strcmp(cmd, "mkdir") == 0) command_mkdir(&fs, tokens->items[1]);
                else if (strcmp(cmd, "creat") == 0) command_creat(&fs, tokens->items[1]);
                else command_close(&fs, tokens->items[1]);
            } else if (strcmp(cmd, "open") == 0 || strcmp(cmd, "lseek") == 0 ||
                       strcmp(cmd, "read") == 0) {
                if (tokens->size != 3) {
                    fprintf(stderr, "Usage: %s [FILENAME] [%s]\n", cmd,
                            strcmp(cmd, "open") == 0 ? "FLAGS" :
                            strcmp(cmd, "lseek") == 0 ? "OFFSET" : "SIZE");
                } else if (strcmp(cmd, "open") == 0) {
                    command_open(&fs, tokens->items[1], tokens->items[2]);
                } else if (strcmp(cmd, "lseek") == 0) {
                    command_lseek(&fs, tokens->items[1], tokens->items[2]);
                } else command_read(&fs, tokens->items[1], tokens->items[2]);
            } else if (strcmp(cmd, "write") == 0 || strcmp(cmd, "mv") == 0) {
                if (tokens->size != 3) {
                    fprintf(stderr, "Usage: %s [NAME] [%s]\n", cmd,
                            strcmp(cmd, "write") == 0 ? "STRING" : "DESTINATION");
                } else if (strcmp(cmd, "write") == 0) {
                    command_write(&fs, tokens->items[1], tokens->items[2]);
                } else command_mv(&fs, tokens->items[1], tokens->items[2]);
            } else if (strcmp(cmd, "rm") == 0 || strcmp(cmd, "rmdir") == 0) {
                if (tokens->size != 2) fprintf(stderr, "Usage: %s [NAME]\n", cmd);
                else if (strcmp(cmd, "rm") == 0) command_rm(&fs, tokens->items[1]);
                else command_rmdir(&fs, tokens->items[1]);
            } else if (strcmp(cmd, "lsof") == 0) {
                if (tokens->size == 1) command_lsof(&fs);
                else fprintf(stderr, "Usage: lsof\n");
            } else if (strcmp(cmd, "info") == 0 || strcmp(cmd, "ls") == 0 || strcmp(cmd, "exit") == 0) {
                if (tokens->size != 1) fprintf(stderr, "Usage: %s\n", cmd);
                else if (strcmp(cmd, "info") == 0) command_info(&fs);
                else if (strcmp(cmd, "ls") == 0) command_ls(&fs);
                else quit = true;
            } else fprintf(stderr, "Error: unknown command '%s'.\n", cmd);
        }
        free_tokens(tokens);
        if (quit) break;
    }
    command_exit(&fs);
    return EXIT_SUCCESS;
}
