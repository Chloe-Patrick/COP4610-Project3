# COP4610 Project 3: FAT32 File System

## Project Description

This project implements a user-space shell utility in C that interprets and manipulates a FAT32 file system image. The program supports mounting, navigation, creation, reading, updating, and deletion of files and directories. It also implements error handling, open file tracking, and cluster allocation and reclamation.

## Group Members

- Chloe Patrick – cjp22n@fsu.edu
- Santiago Romero - sar22m@fsu.edu

## Division of Labor

| Part | Responsibilities | Group Member |
|---|---|---|
| Part 1: Mounting | Image mounting, info, exit | Santiago Romero |
| Part 2: Navigation | cd, ls | Santiago Romero |
| Part 3: Create | mkdir, creat | Chloe Patrick |
| Part 4: Read | open, close, lsof, lseek, read | Chloe Patrick |
| Part 5: Update | write, mv | Chloe Patrick |
| Part 6: Delete | rm, rmdir | Chloe Patrick |



## File Listing

| File | Description |
|---|---|
| `src/main.c` | Main shell loop, command processing, and argument validation. |
| `src/fat32.c` | FAT32 mounting, boot sector parsing, cluster traversal, and image input/output. |
| `src/directory.c` | Directory traversal, entry lookup, and navigation commands. |
| `src/create.c` | File creation, directory creation, and cluster allocation. |
| `src/file.c` | Open file tracking and implementation of open, close, lsof, lseek, and read. |
| `src/modify.c` | Implementation of write, mv, rm, and rmdir. |
| `src/lexer.c` | Command tokenization and quoted string handling. |
| `include/fat32.h` | FAT32 structures, constants, and function declarations. |
| `include/lexer.h` | Lexer structures and function declarations. |
| `Makefile` | Compiles the source files and generates the filesys executable. |
| `.gitignore` | Excludes specified local and generated files from version control. |
| `README.md` | Project documentation. |

## Compilation

Compile the project using:

    make

The executable is generated in `bin/filesys`.

To remove compiled files, use:

    make clean

## Running the Program

Extract the provided FAT32 image:

    tar -xzf fat32.img.tar.gz

Run the program:

    ./filesys fat32.img

Alternatively, run:

    ./bin/filesys fat32.img

To safely terminate the program, enter:

    exit

## Supported Commands

| Command | Description |
|---|---|
| `info` | Displays FAT32 image information. |
| `exit` | Safely terminates the program. |
| `cd DIRNAME` | Changes the current directory. |
| `ls` | Lists files and directories. |
| `mkdir DIRNAME` | Creates a directory. |
| `creat FILENAME` | Creates an empty file. |
| `open FILENAME FLAGS` | Opens a file with the specified access mode. |
| `close FILENAME` | Closes an open file. |
| `lsof` | Lists all open files. |
| `lseek FILENAME OFFSET` | Changes the current file offset. |
| `read FILENAME SIZE` | Reads data from an open file. |
| `write FILENAME "STRING"` | Writes data to an open file. |
| `mv SOURCE DESTINATION` | Moves or renames a file or directory. |
| `rm FILENAME` | Deletes a closed file and reclaims its clusters. |
| `rmdir DIRNAME` | Deletes an empty directory and reclaims its clusters. |

## Testing

The project was compiled successfully on FSU's linprog8 server without compiler errors or warnings. Testing was performed using a copy of the provided FAT32 image.

Tests included:

- File and directory creation and navigation.
- File reading, writing, and overwriting.
- File extension and offset updates.
- Writing and reading across multiple clusters.
- File and directory movement and renaming.
- File and directory deletion.
- Error handling for invalid operations and access modes.

## Limitations and Assumptions

- A maximum of 10 files may be opened simultaneously.
- Only short FAT32 file and directory names are supported.
- Multi-component path expansion is not supported.
- File and directory names cannot contain spaces.
- Strings passed to the write command must be enclosed in double quotation marks.
