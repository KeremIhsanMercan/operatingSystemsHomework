#include "fs.h"

#define ENTRY_SIZE 32

void mkfs(const char *diskfile) {
    // Initialize the filesystem by creating a disk file and writing the superblock
    FILE *fp = fopen(diskfile, "wb+");
    if (!fp) {
        fprintf(stderr, "Error: Could not create disk file %s\n", diskfile);
        return;
    }

    char zero_block[BLOCK_SIZE] = {0};

    // fill the disk with zero blocks
    for (int i = 0; i < BLOCK_COUNT; i++) {
        fwrite(zero_block, 1, BLOCK_SIZE, fp);
    }

    SuperBlock sb = {
        .magic_number = 0x12345678, // example magic number
        .num_blocks = BLOCK_COUNT,
        .num_inodes = 384, // (9*1024) / (16 + (42 mod 4)*4)
        .bitmap_start = 1,
        .inode_start = 2,
        .data_start = 11
    };

    fseek(fp, 0, SEEK_SET);
    fwrite(&sb, sizeof(SuperBlock), 1, fp);

    // Initializing free-block bitmap and inode table with zeros is not necessary because the disk is already filled with zero blocks.

    // Root inode initialization
    Inode root_inode = {
        .is_valid = 1, // initially not used
        .size = 0, // no entries yet
        .direct_blocks = {-1, -1, -1, -1}, // no blocks yet
        .is_directory = 1, // root is a directory
        .owner_id = 150210042 // my student ID
    };

    fseek(fp, BLOCK_SIZE * 2, SEEK_SET); // inode 0 is at start of block 2
    fwrite(&root_inode, sizeof(Inode), 1, fp);

    fclose(fp);

    printf("Filesystem created successfully in %s\n", diskfile);

}

int tokenize_path(const char *path, char components[][28], int max_tokens) {
    int count = 0;
    const char *start = path;

    start++; // skip leading '/'

    while (*start && count < max_tokens) {
        const char *slash = strchr(start, '/');
        int len = slash ? (int)(slash - start) : (int)strlen(start);
        if (len > 27) {
            fprintf(stderr, "Error: Component name too long: %.*s\n", len, start);
            return -1; // failure due to name too long
        }
            
        strncpy(components[count], start, len);
        components[count][len] = '\0';
        count++;

        start = slash ? slash + 1 : NULL;
        if (start && *start == '\0') {
            break; // end of path
        }
        if (start == NULL) {
            break; // no more components
        }
        if (count >= max_tokens) {
            fprintf(stderr, "Error: Too many components in path\n");
            return -1; // too many components
        }
        
    }

    return count; // number of tokens
}

int get_inode_by_path(const char *path, FILE *fp, SuperBlock *sb, Inode *out_inode) {
    if (strcmp(path, "/") == 0) {
        fseek(fp, BLOCK_SIZE * sb->inode_start, SEEK_SET);
        fread(out_inode, sizeof(Inode), 1, fp);
        return 0; // root inode
    }

    char parts[10][28];
    int count = tokenize_path(path, parts, 10);
    if (count < 1) return -1;

    int curr_inode_num = 0;
    Inode curr_inode;

    fseek(fp, BLOCK_SIZE * sb->inode_start, SEEK_SET);
    fread(&curr_inode, sizeof(Inode), 1, fp);

    for (int i = 0; i < count; i++) {
        if (!curr_inode.is_directory) return -1;

        int found = 0;
        for (int b = 0; b < 4; b++) {
            if (curr_inode.direct_blocks[b] == -1) continue;

            fseek(fp, BLOCK_SIZE * curr_inode.direct_blocks[b], SEEK_SET);
            for (int j = 0; j < (int)(BLOCK_SIZE / sizeof(DirectoryEntry)); j++) {
                DirectoryEntry entry;
                fread(&entry, sizeof(DirectoryEntry), 1, fp);
                if (strcmp(entry.name, parts[i]) == 0) {
                    curr_inode_num = entry.inode_number;
                    fseek(fp, BLOCK_SIZE * sb->inode_start + sizeof(Inode) * curr_inode_num, SEEK_SET);
                    fread(&curr_inode, sizeof(Inode), 1, fp);
                    found = 1;
                    break;
                }
            }
            if (found) break;
        }

        if (!found) return -1;
    }

    *out_inode = curr_inode;
    return curr_inode_num;
}

int find_free_inode(FILE *fp, SuperBlock *sb) {
    for (int i = 0; i < sb->num_inodes; i++) {
        Inode temp;
        fseek(fp, BLOCK_SIZE * sb->inode_start + sizeof(Inode) * i, SEEK_SET);
        fread(&temp, sizeof(Inode), 1, fp);
        if (!temp.is_valid) return i;
    }
    return -1;
}

int allocate_data_block(FILE *fp, SuperBlock *sb) {
    unsigned char bitmap[BLOCK_SIZE];
    fseek(fp, BLOCK_SIZE * sb->bitmap_start, SEEK_SET);
    fread(bitmap, 1, BLOCK_SIZE, fp);

    for (int i = sb->data_start; i < sb->num_blocks; i++) {
        int byte = i / 8;
        int bit = i % 8;
        if (!(bitmap[byte] & (1 << bit))) {
            bitmap[byte] |= (1 << bit); // mark as used
            fseek(fp, BLOCK_SIZE * sb->bitmap_start, SEEK_SET);
            fwrite(bitmap, 1, BLOCK_SIZE, fp);
            return i;
        }
    }

    return -1; // no free block
}


int mkdir_fs(const char *path) {

    if (path == NULL || path[0] != '/' || strlen(path) < 2 || path[strlen(path) - 1] == '/') {
        fprintf(stderr, "Error: Invalid path %s\n", path);
        return -1; // failure
    }

    FILE *fp = fopen("disk.img", "rb+");
    if (!fp) {
        fprintf(stderr, "Error: Could not open disk file\n");
        return -1; // failure
    }

    SuperBlock sb;
    fseek(fp, 0, SEEK_SET);
    fread(&sb, sizeof(SuperBlock), 1, fp);

    char parts[10][28];
    int count = tokenize_path(path, parts, 10);
    if (count < 1) {
        fclose(fp);
        return -1; // failure
    }

    char parent_path[256] = "/";
    for (int i = 0; i < count - 1; i++) {
        strcat(parent_path, parts[i]);
        if (i < count - 2) {
            strcat(parent_path, "/");
        }
    }

    const char *new_dir_name = parts[count - 1];

    Inode parent_inode;
    int parent_inode_num = get_inode_by_path(parent_path, fp, &sb, &parent_inode);
    if (parent_inode_num < 0 || !parent_inode.is_directory) {
        fclose(fp);
        fprintf(stderr, "Error: Parent directory %s not found\n", parent_path);
        return -1; // failure
    }

    if (parent_inode.size >= sb.num_inodes) {
        fprintf(stderr, "Error: Parent directory is full\n");
        fclose(fp);
        return -1;
    }

    int new_inode_num = find_free_inode(fp, &sb);
    if (new_inode_num < 0) {
        fclose(fp);
        fprintf(stderr, "Error: No free inodes available\n");
        return -1; // failure
    }

    // find or allocate data block for parent directory entries
    int target_block = -1;
    for (int i = 0; i < 4; i++) {
        if (parent_inode.direct_blocks[i] != -1) {

            if (parent_inode.size >= (i+1)*ENTRY_SIZE) {
                // this block is full, continue to next
                continue;
            }

            target_block = parent_inode.direct_blocks[i];
            break;
        }
    }

    if (target_block == -1) {
        int new_block = allocate_data_block(fp, &sb);
        if (new_block == -1) {
            fprintf(stderr, "Error: No free blocks for directory\n");
            fclose(fp);
            return -1;
        }
        parent_inode.direct_blocks[parent_inode.size % (ENTRY_SIZE-1)] = new_block; // add to first available slot
        target_block = new_block;
    }

    // check for duplicate name in parent directory
    for (int i = 0; i < 4; i++) {
        if (parent_inode.direct_blocks[i] == -1) continue;

        fseek(fp, BLOCK_SIZE * parent_inode.direct_blocks[i], SEEK_SET);
        for (int j = 0; j < BLOCK_SIZE / sizeof(DirectoryEntry); j++) {
            DirectoryEntry entry;
            fread(&entry, sizeof(DirectoryEntry), 1, fp);
            if (entry.inode_number != 0 && strcmp(entry.name, new_dir_name) == 0) {
                fprintf(stderr, "Error: Name '%s' already exists\n", new_dir_name);
                fclose(fp);
                return -1;
            }
        }
    }


    // add DirectoryEntry for the new directory
    int written = 0;
    for (int i = 0; i < 4; i++) {
        if (parent_inode.direct_blocks[i] == -1) continue;

        fseek(fp, BLOCK_SIZE * parent_inode.direct_blocks[i], SEEK_SET);
        for (int j = 0; j < BLOCK_SIZE / sizeof(DirectoryEntry); j++) {
            DirectoryEntry entry;
            fread(&entry, sizeof(DirectoryEntry), 1, fp);
            if (entry.inode_number == 0) {
                fseek(fp, -sizeof(DirectoryEntry), SEEK_CUR);
                entry.inode_number = new_inode_num;
                strncpy(entry.name, new_dir_name, 27);
                entry.name[27] = '\0';
                fwrite(&entry, sizeof(DirectoryEntry), 1, fp);
                written = 1;
                break;
            }
        }
        if (written) break;
    }

    if (written == 0) { // if no entry was written, it means the block was full
        fprintf(stderr, "Error: No space to write new directory entry\n");
        fclose(fp);
        return -1;
    }


    // update parent inode size
    parent_inode.size++;
    fseek(fp, BLOCK_SIZE * sb.inode_start + sizeof(Inode) * parent_inode_num, SEEK_SET);
    fwrite(&parent_inode, sizeof(Inode), 1, fp);

    // write new directory inode
    Inode new_dir = {
        .is_valid = 1,
        .size = 0, // initially no entries
        .direct_blocks = {-1, -1, -1, -1}, // no blocks yet
        .is_directory = 1,
        .owner_id = 150210042 // my student ID
    };
    

    fseek(fp, BLOCK_SIZE * sb.inode_start + sizeof(Inode) * new_inode_num, SEEK_SET);
    fwrite(&new_dir, sizeof(Inode), 1, fp);

    fclose(fp);

    printf("Directory %s created successfully\n", path);
    return 0;
}

int cmp_entries(const void *a, const void *b) {
    const DirectoryEntry *ea = (const DirectoryEntry *)a;
    const DirectoryEntry *eb = (const DirectoryEntry *)b;
    return strcmp(ea->name, eb->name);
}

int ls_fs(const char *path, DirectoryEntry *entries, int max_entries) {
    if (path == NULL || path[0] != '/') {
        fprintf(stderr, "Error: Invalid path %s\n", path);
        return -1; // failure
    }

    FILE *fp = fopen("disk.img", "rb");
    if (!fp) {
        fprintf(stderr, "Error: Could not open disk file\n");
        return -1; // failure
    }

    SuperBlock sb;
    fseek(fp, 0, SEEK_SET);
    fread(&sb, sizeof(SuperBlock), 1, fp);

    Inode directory_inode;
    int inode_num = get_inode_by_path(path, fp, &sb, &directory_inode);
    if (inode_num < 0 || !directory_inode.is_directory) {
        fclose(fp);
        fprintf(stderr, "Error: Directory %s not found\n", path);
        return -1; // failure
    }

    int count = 0;
    
    for (int i = 0; i < 4 && count < max_entries; i++) {
        if (directory_inode.direct_blocks[i] == -1) continue;

        fseek(fp, BLOCK_SIZE * directory_inode.direct_blocks[i], SEEK_SET);
        for (int j = 0; j < BLOCK_SIZE / sizeof(DirectoryEntry) && count < max_entries; j++) {
            DirectoryEntry entry;
            fread(&entry, sizeof(DirectoryEntry), 1, fp);
            if (entry.inode_number != 0) {
                entries[count] = entry;
                count++;
            }
        }
    }

    qsort(entries, count, sizeof(DirectoryEntry), cmp_entries);

    printf("Contents of directory %s:\n", path);
    for (int i = 0; i < count; i++)
    {
        printf("%s", entries[i].name);
        
        Inode entry_inode;
        fseek(fp, BLOCK_SIZE * sb.inode_start + sizeof(Inode) * entries[i].inode_number, SEEK_SET);
        fread(&entry_inode, sizeof(Inode), 1, fp);
        if (entry_inode.is_directory) {
            printf("/");
        }

        printf("\n");
    }
    

    fclose(fp);
    return count; // return number of entries listed
}

int rmdir_fs(const char *path) {
    if (path == NULL || path[0] != '/' || strlen(path) < 2 || path[strlen(path) - 1] == '/') {
        fprintf(stderr, "Error: Invalid path %s\n", path);
        return -1; // failure
    }

    FILE *fp = fopen("disk.img", "rb+");
    if (!fp) {
        fprintf(stderr, "Error: Could not open disk file\n");
        return -1; // failure
    }

    SuperBlock sb;
    fseek(fp, 0, SEEK_SET);
    fread(&sb, sizeof(SuperBlock), 1, fp);

    if (strcmp(path, "/") == 0) {
        fclose(fp);
        fprintf(stderr, "Error: Cannot remove root directory\n");
        return -1; // failure
    }

    char parts[10][28];
    int count = tokenize_path(path, parts, 10);
    if (count < 1) {
        fprintf(stderr, "Error: Invalid path %s\n", path);
        fclose(fp);
        return -1; // failure
    }

    char parent_path[256] = "/";
    for (int i = 0; i < count - 1; i++) {
        strcat(parent_path, parts[i]);
        if (i < count - 2) {
            strcat(parent_path, "/");
        }
    }

    const char *target_name = parts[count - 1];
    
    Inode parent_inode;
    int parent_inode_num = get_inode_by_path(parent_path, fp, &sb, &parent_inode);
    if (parent_inode_num < 0 || !parent_inode.is_directory) {
        fclose(fp);
        fprintf(stderr, "Error: Parent directory %s not found\n", parent_path);
        return -1; // failure
    }

    int found = 0;
    int target_inode_num = -1;
    int block_index = -1;
    int entry_offset = -1;

    for (int i = 0; i < 4; i++) {
        if (parent_inode.direct_blocks[i] == -1) {
            continue;
        }

        fseek(fp, BLOCK_SIZE * parent_inode.direct_blocks[i], SEEK_SET);
        for (int j = 0; j < BLOCK_SIZE / sizeof(DirectoryEntry); j++) {
            DirectoryEntry entry;
            fread(&entry, sizeof(DirectoryEntry), 1, fp);
            if (strcmp(entry.name, target_name) == 0) {
                target_inode_num = entry.inode_number;
                block_index = parent_inode.direct_blocks[i];
                entry_offset = j;
                found = 1;
                break;
            }
        }
        if (found) break;
    }

    if (!found) {
        fprintf(stderr, "Error: Target directory not found\n");
        fclose(fp);
        return -1;
    }

    // read the target inode
    Inode target_inode;
    fseek(fp, BLOCK_SIZE * sb.inode_start + sizeof(Inode) * target_inode_num, SEEK_SET);
    fread(&target_inode, sizeof(Inode), 1, fp);

    if (!target_inode.is_directory) {
        fprintf(stderr, "Error: Not a directory\n");
        fclose(fp);
        return -1;
    }

    if (target_inode.size > 0) {
        fprintf(stderr, "Error: Directory not empty\n");
        fclose(fp);
        return -1;
    }

    // clear the target inode
    target_inode.is_valid = 0;
    fseek(fp, BLOCK_SIZE * sb.inode_start + sizeof(Inode) * target_inode_num, SEEK_SET);
    fwrite(&target_inode, sizeof(Inode), 1, fp);

    // remove entry from parent directory
    fseek(fp, BLOCK_SIZE * block_index + sizeof(DirectoryEntry) * entry_offset, SEEK_SET);
    DirectoryEntry empty_entry = {0};
    fwrite(&empty_entry, sizeof(DirectoryEntry), 1, fp);

    // update parent inode size
    parent_inode.size--;

    // check if that block is now empty
    int is_empty = 1;
    fseek(fp, BLOCK_SIZE * block_index, SEEK_SET);
    for (int i = 0; i < BLOCK_SIZE / sizeof(DirectoryEntry); i++) {
        DirectoryEntry check;
        fread(&check, sizeof(DirectoryEntry), 1, fp);
        if (check.inode_number != 0) {
            is_empty = 0;
            break;
        }
    }

    if (is_empty) {
        // free block in bitmap
        unsigned char bitmap[BLOCK_SIZE];
        fseek(fp, BLOCK_SIZE * sb.bitmap_start, SEEK_SET);
        fread(bitmap, 1, BLOCK_SIZE, fp);
        int byte = block_index / 8;
        int bit = block_index % 8;
        bitmap[byte] &= ~(1 << bit);
        fseek(fp, BLOCK_SIZE * sb.bitmap_start, SEEK_SET);
        fwrite(bitmap, 1, BLOCK_SIZE, fp);

        // remove from parent inode
        for (int i = 0; i < 4; i++) {
            if (parent_inode.direct_blocks[i] == block_index) {
                parent_inode.direct_blocks[i] = -1;
                break;
            }
        }
    }

    fseek(fp, BLOCK_SIZE * sb.inode_start + sizeof(Inode) * parent_inode_num, SEEK_SET);
    fwrite(&parent_inode, sizeof(Inode), 1, fp);

    fclose(fp);

    printf("Directory %s removed successfully\n", path);
    return 0;
}

int create_fs(const char *path) {
    if (path == NULL || path[0] != '/' || strlen(path) < 2 || path[strlen(path) - 1] == '/') {
        fprintf(stderr, "Error: Invalid path %s\n", path);
        return -1;
    }

    FILE *fp = fopen("disk.img", "rb+");
    if (!fp) {
        fprintf(stderr, "Error: Could not open disk\n");
        return -1;
    }

    SuperBlock sb;
    fseek(fp, 0, SEEK_SET);
    fread(&sb, sizeof(SuperBlock), 1, fp);

    char parts[10][28];
    int count = tokenize_path(path, parts, 10);
    if (count < 1) {
        fclose(fp);
        return -1;
    }

    char parent_path[256] = "/";
    for (int i = 0; i < count - 1; i++) {
        strcat(parent_path, parts[i]);
        if (i < count - 2) {
            strcat(parent_path, "/");
        }
    }

    const char *new_file_name = parts[count - 1];

    Inode parent_inode;
    int parent_inode_num = get_inode_by_path(parent_path, fp, &sb, &parent_inode);
    if (parent_inode_num < 0 || !parent_inode.is_directory) {
        fprintf(stderr, "Error: Parent directory not found\n");
        fclose(fp);
        return -1;
    }

    if (parent_inode.size >= sb.num_inodes) {
        fprintf(stderr, "Error: Parent directory is full\n");
        fclose(fp);
        return -1;
    }

    int new_inode_num = find_free_inode(fp, &sb);
    if (new_inode_num < 0) {
        fprintf(stderr, "Error: No free inodes available\n");
        fclose(fp);
        return -1;
    }

    // find or allocate data block for parent directory entries
    int target_block = -1;
    for (int i = 0; i < 4; i++) {
        if (parent_inode.direct_blocks[i] != -1) {

            if (parent_inode.size >= (i+1)*ENTRY_SIZE) {
                // this block is full, continue to next
                continue;
            }

            target_block = parent_inode.direct_blocks[i];
            break;
        }
    }

    if (target_block == -1) {
        int new_block = allocate_data_block(fp, &sb);
        if (new_block == -1) {
            fprintf(stderr, "Error: No free blocks for directory\n");
            fclose(fp);
            return -1;
        }
        parent_inode.direct_blocks[parent_inode.size % (ENTRY_SIZE-1)] = new_block; // add to first available slot
        target_block = new_block;
    }

    // check for duplicate name in parent directory
    for (int i = 0; i < 4; i++) {
        if (parent_inode.direct_blocks[i] == -1) continue;

        fseek(fp, BLOCK_SIZE * parent_inode.direct_blocks[i], SEEK_SET);
        for (int j = 0; j < BLOCK_SIZE / sizeof(DirectoryEntry); j++) {
            DirectoryEntry entry;
            fread(&entry, sizeof(DirectoryEntry), 1, fp);
            if (entry.inode_number != 0 && strcmp(entry.name, new_file_name) == 0) {
                fprintf(stderr, "Error: Name '%s' already exists\n", new_file_name);
                fclose(fp);
                return -1;
            }
        }
    }


    // write directory entry
    int written = 0;
    for (int i = 0; i < 4; i++) {
        if (parent_inode.direct_blocks[i] == -1) continue;

        fseek(fp, BLOCK_SIZE * parent_inode.direct_blocks[i], SEEK_SET);
        for (int j = 0; j < BLOCK_SIZE / sizeof(DirectoryEntry); j++) {
            DirectoryEntry entry;
            fread(&entry, sizeof(DirectoryEntry), 1, fp);
            if (entry.inode_number == 0) {
                fseek(fp, -sizeof(DirectoryEntry), SEEK_CUR);
                entry.inode_number = new_inode_num;
                strncpy(entry.name, new_file_name, 27);
                entry.name[27] = '\0';
                fwrite(&entry, sizeof(DirectoryEntry), 1, fp);
                written = 1;
                break;
            }
        }
        if (written) break;
    }

    if (written == 0) { // if no entry was written, it means the block was full
        fprintf(stderr, "Error: No space to write new directory entry\n");
        fclose(fp);
        return -1;
    }

    // write file inode
    Inode file_inode = {
        .is_valid = 1,
        .size = 0,
        .is_directory = 0,
        .owner_id = 150210042
    };
    for (int i = 0; i < 4; i++) file_inode.direct_blocks[i] = -1;

    fseek(fp, BLOCK_SIZE * sb.inode_start + sizeof(Inode) * new_inode_num, SEEK_SET);
    fwrite(&file_inode, sizeof(Inode), 1, fp);

    // update parent inode
    parent_inode.size++;
    fseek(fp, BLOCK_SIZE * sb.inode_start + sizeof(Inode) * parent_inode_num, SEEK_SET);
    fwrite(&parent_inode, sizeof(Inode), 1, fp);

    fclose(fp);
    printf("File %s created successfully\n", path);
    return 0;
}

int delete_fs(const char *path) {
    if (path == NULL || path[0] != '/' || strlen(path) < 2 || path[strlen(path) - 1] == '/') {
        fprintf(stderr, "Error: Invalid file path %s\n", path);
        return -1;
    }

    FILE *fp = fopen("disk.img", "rb+");
    if (!fp) {
        fprintf(stderr, "Error: Could not open disk\n");
        return -1;
    }

    SuperBlock sb;
    fseek(fp, 0, SEEK_SET);
    fread(&sb, sizeof(SuperBlock), 1, fp);

    // parse path
    char parts[10][28];
    int count = tokenize_path(path, parts, 10);
    if (count < 1) {
        fclose(fp);
        return -1;
    }

    char parent_path[256] = "/";
    for (int i = 0; i < count - 1; i++) {
        strcat(parent_path, parts[i]);
        if (i < count - 2) {
            strcat(parent_path, "/");
        }
    }

    const char *file_name = parts[count - 1];

    // get parent
    Inode parent_inode;
    int parent_inode_num = get_inode_by_path(parent_path, fp, &sb, &parent_inode);
    if (parent_inode_num < 0 || !parent_inode.is_directory) {
        fprintf(stderr, "Error: Parent directory not found\n");
        fclose(fp);
        return -1;
    }

    // find file entry
    int found = 0, file_inode_num = -1;
    int block_index = -1, entry_offset = -1;

    for (int i = 0; i < 4; i++) {
        if (parent_inode.direct_blocks[i] == -1) continue;

        fseek(fp, BLOCK_SIZE * parent_inode.direct_blocks[i], SEEK_SET);
        for (int j = 0; j < BLOCK_SIZE / sizeof(DirectoryEntry); j++) {
            DirectoryEntry entry;
            fread(&entry, sizeof(DirectoryEntry), 1, fp);
            if (strcmp(entry.name, file_name) == 0) {
                file_inode_num = entry.inode_number;
                block_index = parent_inode.direct_blocks[i];
                entry_offset = j;
                found = 1;
                break;
            }
        }
        if (found) break;
    }

    if (!found) {
        fprintf(stderr, "Error: File not found\n");
        fclose(fp);
        return -1;
    }

    // check target is file
    Inode file_inode;
    fseek(fp, BLOCK_SIZE * sb.inode_start + sizeof(Inode) * file_inode_num, SEEK_SET);
    fread(&file_inode, sizeof(Inode), 1, fp);

    if (file_inode.is_directory) {
        fprintf(stderr, "Error: Cannot delete directory using delete_fs\n");
        fclose(fp);
        return -1;
    }

    // free file's data blocks
    unsigned char bitmap[BLOCK_SIZE];
    fseek(fp, BLOCK_SIZE * sb.bitmap_start, SEEK_SET);
    fread(bitmap, 1, BLOCK_SIZE, fp);

    for (int i = 0; i < 4; i++) {
        if (file_inode.direct_blocks[i] != -1) {
            int blk = file_inode.direct_blocks[i];
            int byte = blk / 8;
            int bit = blk % 8;
            bitmap[byte] &= ~(1 << bit); // mark the block as free by clearing its bit in the bitmap
        }
    }

    fseek(fp, BLOCK_SIZE * sb.bitmap_start, SEEK_SET);
    fwrite(bitmap, 1, BLOCK_SIZE, fp);

    // clear file inode
    file_inode.is_valid = 0;
    fseek(fp, BLOCK_SIZE * sb.inode_start + sizeof(Inode) * file_inode_num, SEEK_SET);
    fwrite(&file_inode, sizeof(Inode), 1, fp);

    // remove directory entry
    fseek(fp, BLOCK_SIZE * block_index + sizeof(DirectoryEntry) * entry_offset, SEEK_SET);
    DirectoryEntry empty = {0};
    fwrite(&empty, sizeof(DirectoryEntry), 1, fp);

    // check if block is now empty
    int is_empty = 1;
    fseek(fp, BLOCK_SIZE * block_index, SEEK_SET);
    for (int i = 0; i < BLOCK_SIZE / sizeof(DirectoryEntry); i++) {
        DirectoryEntry check;
        fread(&check, sizeof(DirectoryEntry), 1, fp);
        if (check.inode_number != 0) {
            is_empty = 0;
            break;
        }
    }

    if (is_empty) {
        // free the block
        int byte = block_index / 8;
        int bit = block_index % 8;
        bitmap[byte] &= ~(1 << bit);
        fseek(fp, BLOCK_SIZE * sb.bitmap_start, SEEK_SET);
        fwrite(bitmap, 1, BLOCK_SIZE, fp);

        // remove block from parent inode
        for (int i = 0; i < 4; i++) {
            if (parent_inode.direct_blocks[i] == block_index) {
                parent_inode.direct_blocks[i] = -1;
                break;
            }
        }
    }

    // update parent inode
    parent_inode.size--;
    fseek(fp, BLOCK_SIZE * sb.inode_start + sizeof(Inode) * parent_inode_num, SEEK_SET);
    fwrite(&parent_inode, sizeof(Inode), 1, fp);

    fclose(fp);
    printf("File %s deleted successfully\n", path);
    return 0;
}

int write_fs(const char *path, const char *data) {
    if (path == NULL || path[0] != '/' || strlen(path) < 2 || path[strlen(path) - 1] == '/') {
        fprintf(stderr, "Error: Invalid file path %s\n", path);
        return -1;
    }

    if (data == NULL) {
        fprintf(stderr, "Error: No data to write\n");
        return -1;
    }

    int data_len = strlen(data);
    if (data_len > 4 * BLOCK_SIZE) {
        fprintf(stderr, "Error: Data too large\n");
        return -1;
    }

    FILE *fp = fopen("disk.img", "rb+");
    if (!fp) {
        fprintf(stderr, "Error: Cannot open disk\n");
        return -1;
    }

    SuperBlock sb;
    fseek(fp, 0, SEEK_SET);
    fread(&sb, sizeof(SuperBlock), 1, fp);

    Inode file_inode;
    int inode_num = get_inode_by_path(path, fp, &sb, &file_inode);
    if (inode_num < 0 || file_inode.is_directory) {
        fprintf(stderr, "Error: Invalid file path\n");
        fclose(fp);
        return -1;
    }

    // allocate new blocks if needed
    int blocks_needed = (data_len + BLOCK_SIZE - 1) / BLOCK_SIZE;
    unsigned char bitmap[BLOCK_SIZE];
    fseek(fp, BLOCK_SIZE * sb.bitmap_start, SEEK_SET);
    fread(bitmap, 1, BLOCK_SIZE, fp);

    for (int i = 0; i < blocks_needed; i++) {
        if (file_inode.direct_blocks[i] == -1) {
            // allocate
            for (int j = sb.data_start; j < sb.num_blocks; j++) {
                int byte = j / 8;
                int bit = j % 8;
                if (!(bitmap[byte] & (1 << bit))) {
                    bitmap[byte] |= (1 << bit);
                    file_inode.direct_blocks[i] = j;
                    break;
                }
            }
            if (file_inode.direct_blocks[i] == -1) {
                fprintf(stderr, "Error: Disk is full\n");
                fclose(fp);
                return -1;
            }
        }
    }

    // write updated bitmap
    fseek(fp, BLOCK_SIZE * sb.bitmap_start, SEEK_SET);
    fwrite(bitmap, 1, BLOCK_SIZE, fp);

    // write data to blocks
    for (int i = 0; i < blocks_needed; i++) {
        int block = file_inode.direct_blocks[i];
        fseek(fp, BLOCK_SIZE * block, SEEK_SET);
        fwrite(data + i * BLOCK_SIZE, 1,
               (i == blocks_needed - 1) ? (data_len - i * BLOCK_SIZE) : BLOCK_SIZE,
               fp);
    }

    // update inode
    file_inode.size = data_len;
    fseek(fp, BLOCK_SIZE * sb.inode_start + sizeof(Inode) * inode_num, SEEK_SET);
    fwrite(&file_inode, sizeof(Inode), 1, fp);

    fclose(fp);

    printf("Successfully wrote %d bytes to %s\n", data_len, path);
    return data_len;
}

int read_fs(const char *path, char *buf, int bufsize) {
    if (!path || !buf || bufsize <= 0) return -1;

    FILE *fp = fopen("disk.img", "rb");
    if (!fp) {
        fprintf(stderr, "Error: cannot open disk\n");
        return -1;
    }

    SuperBlock sb;
    fseek(fp, 0, SEEK_SET);
    fread(&sb, sizeof(SuperBlock), 1, fp);

    Inode file_inode;
    int inode_num = get_inode_by_path(path, fp, &sb, &file_inode);
    if (inode_num < 0 || file_inode.is_directory) {
        fprintf(stderr, "Error: invalid file path\n");
        fclose(fp);
        return -1;
    }

    int to_read = (file_inode.size < bufsize) ? file_inode.size : bufsize;
    int read_total = 0;

    for (int i = 0; i < 4 && read_total < to_read; i++) {
        if (file_inode.direct_blocks[i] == -1) break;

        int remaining = to_read - read_total;
        int chunk = (remaining < BLOCK_SIZE) ? remaining : BLOCK_SIZE;

        fseek(fp, BLOCK_SIZE * file_inode.direct_blocks[i], SEEK_SET);
        fread(buf + read_total, 1, chunk, fp);
        read_total += chunk;
    }

    fclose(fp);

    if (read_total == 0) {
        fprintf(stderr, "Error: File is empty\n");
        return -1;
    }

    printf("Successfully read %d bytes from %s\n", read_total, path);
    
    return read_total;
}
