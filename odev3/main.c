#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "fs.c"

#define MAX_DATA 4096
#define MAX_ENTRIES 512

int main(int argc, char *argv[]) {

    if (argc < 2) {
        fprintf(stderr, "Usage: ./mini_fs <command> [args...]\n");
        return EXIT_FAILURE;
    }

    const char *cmd = argv[1];
    char text[MAX_DATA] = {0};

    // Concatenate all arguments after the command into a single string for write_fs (makes " " usage optional)
    if (strcmp(cmd, "write_fs") == 0 && argc >= 4) {

        for (int i = 3; i < argc; i++)
        {
            if (strlen(text) + strlen(argv[i]) + 1 < MAX_DATA) {
                if (strlen(text) > 0) {
                    strcat(text, " ");
                }
                strcat(text, argv[i]);
            } else {
                fprintf(stderr, "Error: Data exceeds maximum size of %d bytes\n", MAX_DATA);
                return EXIT_FAILURE;
            }
        }
    }

    if (strcmp(cmd, "mkfs") == 0) {
        mkfs("disk.img");
    }
    else if (strcmp(cmd, "mkdir_fs") == 0 && argc == 3) {
        mkdir_fs(argv[2]);
        return 0;
    }
    else if (strcmp(cmd, "create_fs") == 0 && argc == 3) {
        create_fs(argv[2]);
        return 0;
    }
    else if (strcmp(cmd, "write_fs") == 0 && argc >= 4) {
        write_fs(argv[2], text);
        return 0;
    }
    else if (strcmp(cmd, "read_fs") == 0 && argc == 3) {
        char buf[MAX_DATA + 1] = {0};
        int read_bytes = read_fs(argv[2], buf, MAX_DATA);
        if (read_bytes > 0) {
            buf[read_bytes] = '\0';
            printf("%s\n", buf);
        }
        return 0;
    }
    else if (strcmp(cmd, "delete_fs") == 0 && argc == 3) {
        delete_fs(argv[2]);
        return 0;
    }
    else if (strcmp(cmd, "rmdir_fs") == 0 && argc == 3) {
        rmdir_fs(argv[2]);
        return 0;
    }
    else if (strcmp(cmd, "ls_fs") == 0 && argc == 3) {
        DirectoryEntry entries[MAX_ENTRIES];
        int count = ls_fs(argv[2], entries, MAX_ENTRIES);
        if (count < 0) return 1;

        return 0;
    }
    else {
        fprintf(stderr, "Unknown or invalid command/arguments. (%s - argc: %d)\n", cmd, argc);
        return 1;
    }
    

    return EXIT_SUCCESS;
}
