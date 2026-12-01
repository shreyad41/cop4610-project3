/*
 * main.c - Part 1 [L]: argument check, mount, shell loop, command dispatch, exit.
 */
#include "fat32.h"

#include <string.h>

/* Calls the handler for tokens->items[0]. Returns false when the user typed exit. */
static bool dispatch(tokenlist *tokens)
{
    const char *cmd = tokens->items[0];

    if (strcmp(cmd, "exit") == 0) {
        if (tokens->size != 1) {
            fs_error("usage: exit");
            return true;
        }
        return false;
    }
    else if (strcmp(cmd, "info")  == 0) cmd_info(tokens);
    else if (strcmp(cmd, "cd")    == 0) cmd_cd(tokens);
    else if (strcmp(cmd, "ls")    == 0) cmd_ls(tokens);
    else if (strcmp(cmd, "mkdir") == 0) cmd_mkdir(tokens);
    else if (strcmp(cmd, "creat") == 0) cmd_creat(tokens);
    else if (strcmp(cmd, "open")  == 0) cmd_open(tokens);
    else if (strcmp(cmd, "close") == 0) cmd_close(tokens);
    else if (strcmp(cmd, "lsof")  == 0) cmd_lsof(tokens);
    else if (strcmp(cmd, "lseek") == 0) cmd_lseek(tokens);
    else if (strcmp(cmd, "read")  == 0) cmd_read(tokens);
    else if (strcmp(cmd, "write") == 0) cmd_write(tokens);
    else if (strcmp(cmd, "mv")    == 0) cmd_mv(tokens);
    else if (strcmp(cmd, "rm")    == 0) cmd_rm(tokens);
    else if (strcmp(cmd, "rmdir") == 0) cmd_rmdir(tokens);
    else fs_error("unknown command '%s'", cmd);

    return true;
}

int main(int argc, char *argv[])
{
    if (argc != 2) {
        fs_error("usage: ./filesys [FAT32 IMAGE]");
        return 1;
    }
    if (!fs_mount(argv[1]))
        return 1;

    bool running = true;
    while (running) {
        fs_print_prompt();
        char *input = get_input();

        /* Ctrl-D (end of input) with nothing typed: leave like exit. */
        if (input[0] == '\0' && feof(stdin)) {
            printf("\n");
            free(input);
            break;
        }

        tokenlist *tokens = get_tokens(input);
        if (tokens->size > 0)
            running = dispatch(tokens);

        free(input);
        free_tokens(tokens);
    }

    fs_unmount();       /* exit: close the image and clear the open-file table */
    return 0;
}