# COP4610 Project 3 — FAT32 File System

A custom shell implementation supporting prompt display, environment variables,
and tilde expansion, PATH search, external command execution, I/O redirection,
piping, background processing, and internal built-in commands.

## Group Members
- **Shreya Dangol**: spd23@fsu.edu
- **Leyla Dibra**: lsd23a@fsu.edu
- **Sophia Arenas**: sa23h@fsu.edu

## Division of Labor (After)
*we stuck to initial assignments and did our own parts*

| Part | Description                     | Completed By     | Notes     |
|------|---------------------------------|------------------|-----------|
| 1    | Mounting Image File             | Leyla Dibra      | Completed |
| 2    | Navigation                      | Sophia Arenas    | Completed |
| 3    | Create                          | Shreya Dangol    | Completed |
| 4    | Read                            | Leyla Dibra      | Completed |
| 5    | Update                          | Sophia Arenas    | Completed |
| 6    | Delete                          | Shreya Dangol    | Completed |

### Extra Credit
- N/A

## File Listing

```
project3/
├── Makefile
├── README.md
├── .gitignore
├── include/
    ├── create.h
    ├── delete.h
    ├── fat32.h
    ├── filesystem.h
    ├── navigation.h
    ├── read.h
    └── update.h
├── src/
    ├── alloc.c
    ├── main.c
    ├── create.c
    ├── delete.c
    ├── fat32.c
    ├── filesystem.c
    ├── navigation.c
    ├── read.c
    └── update.c
└── bin/

```
## How to Compile & Execute
Requirements:
- **Compiler**: `gcc` (C99) and `make`
- **Environment**: linprog 
- **Image**: a FAT32 image file, e.g. `fat32.img`

### Compile
```bash
make
```

### Execute
```bash
./bin/filesys fat32.img
```
The shell starts at the image's root with the prompt `fat32.img/>`. Example session:
```bash
fat32.img/> open HELLO -r
fat32.img/> read HELLO 10
fat32.img/> lsof
fat32.img/> close HELLO
fat32.img/> exit
```

### Clean up
```bash
make clean
```

## Development Log

### Shreya Dangol


### Sophia Arenas


### Leyla Dibra
Developed Parts 1 and 4 by implementing fat32.h, fat32.c, filesystem.c, main.c, and read.c, and adding the missing lexer. Wrote the shared fat32.h structs and helper signatures, and filesystem.c with image mounting, cluster offset helpers, and info (Part 1). Wrote main.c with the shell prompt, command dispatch, and clean exit (Part 1). Wrote read.c with the open-file table, open/close/lsof/lseek, and a read that follows FAT cluster chains (Part 4). Tested all commands and error cases on fat32.img, including a full read of LONGFILE; 0 warnings under gcc -Wall and 0 leaks under valgrind.

## Description of Group Meetings
**Meeting 1 — Task division:** The group met to divide the nine project
parts among the three members, assigning each person parts based on
availability and interest (see Division of Labor table above).

**Meeting 2 — Integration check:** The group met again to compare each
member's implementation and confirm that individual pieces of code were compatible with one another
before merging everything into a single shared codebase.

**Meeting 3 - Finalization and Testing:** The group met to confirm that merged code parts
ran smoothly with one another and minor errors were corrected. Code was run on linprog
on individual computers to ensure execution was seamless across devices. 
