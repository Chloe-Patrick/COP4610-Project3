# FAT32 File System Utility — Parts 1 and 2

A user-space C shell that reads a raw FAT32 volume image. It implements mounting, boot-sector information, directory navigation and listing, and safe shutdown. The image is opened read-only; none of these commands writes to it.

## Group members and division of labor

Complete the group names, FSU emails and actual assignments before submission. This implementation covers Part 1 (mounting, `info`, `exit`) and Part 2 (`cd`, `ls`). Parts 3–6 and extra credit are not included.

## Files

- `src/main.c`: command loop, prompt, argument validation and exit.
- `src/fat32.c`: mount, BPB parsing, cluster offsets, FAT traversal and image reads.
- `src/directory.c`: directory entries, lookup, `cd` and `ls`.
- `src/lexer.c`: starter lexer interface, updated for safe EOF and allocation handling.
- `include/fat32.h`, `include/lexer.h`: shared structures and declarations.
- `Makefile`: builds using GCC and make.

## Build and run (Linux)

Extract the supplied `fat32.img.tar.gz` and place `fat32.img` in the project directory (or provide its path).

```sh
make
./filesys fat32.img
# Alternatively:
./bin/filesys fat32.img
make run IMAGE=fat32.img
```

`make clean` removes build outputs.

## Commands

- `info`: prints the six requested boot-sector/image statistics.
- `ls`: lists live short-name file and directory entries, following all directory clusters. Deleted entries, volume labels and long-name metadata are skipped. The FAT32 root has no physical dot entries; subdirectories list `.` and `..`.
- `cd DIRNAME`: changes to a child directory (case-insensitive); also supports `.`, `..` and `/`. A failed lookup does not change the current directory.
- `exit`: closes the image and frees resources. End-of-input also exits safely.

## Considerations

Only short 8.3 names are supported; long-name aliases are displayed using their short names. `cd` accepts a single directory name, not a multi-component path. The input image is assumed to be a raw FAT32 volume, rather than a partitioned disk image. `info` reports the physical image length and the number of 4-byte entry slots in one FAT, including reserved and padding slots. Later write commands will need a writable mount and their own validated write helpers.

Tested with GCC on Linux and the supplied FAT32 image; not tested on FSU's linprog server.
