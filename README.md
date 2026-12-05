# FAT32 File System Utility

A user-space, shell-like utility that interprets a FAT32 file system image and lets the user navigate and manipulate it with basic commands, without corrupting the image.

## Group Members
- **Rebecca Gorman**: rkg23a@fsu.edu
- **Maria Arcis Pineda**: mea23a@fsu.edu
- **Nicholas Brion**: npb22c@fsu.edu

## Division of Labor

### Part 1: Mounting the Image
- **Responsibilities**: Open and parse the FAT32 image (boot sector, FAT, root cluster) and implement the `info` command.
- **Assigned to**: Nicholas Brion

### Part 2: Navigation
- **Responsibilities**: Implement `cd` and `ls`, including `.` and `..` handling and tracking the current working directory.
- **Assigned to**: Nicholas Brion

### Part 3: Create
- **Responsibilities**: Implement `mkdir` and `creat`, including finding free directory slots, allocating clusters, and updating every FAT copy.
- **Assigned to**: Maria Arcis Pineda

### Part 4: Read
- **Responsibilities**: Implement the open file table and the `open`, `close`, `lsof`, `lseek`, and `read` commands.
- **Assigned to**: Maria Arcis Pineda

### Part 5: Update
- **Responsibilities**: Implement the `write` and `mv` commands.
- **Assigned to**: Rebecca Gorman

### Part 6: Delete
- **Responsibilities**: Implement the `rm` and `rmdir` commands.
- **Assigned to**: Rebecca Gorman

### Extra Credit
- **Responsibilities**: None attempted.
- **Assigned to**: N/A

## File Listing
```
filesys/
│
├── src/
│   ├── commands.c
│   ├── fat32.c
│   ├── lexer.c
│   └── main.c
│
├── include/
│   ├── commands.h
│   ├── fat32.h
│   └── lexer.h
│
├── README.md
└── Makefile
```

## How to Compile & Execute

### Requirements
- **Compiler**: `gcc` (compiled with `-std=c99`)
- **Dependencies**: C standard library only

### Compilation
```bash
make
```
This builds the `bin/filesys` executable in the project root, with object files in `obj/`.

### Execution
```bash
./bin/filesys fat32_test.img
```
This starts the shell on the given image. The prompt shows the image name and current directory. Type `exit` to quit.

### Supported Commands
| Command | Description |
|---------|-------------|
| `info` | Print file system information |
| `cd [DIRNAME]` | Change the current directory |
| `ls` | List the current directory |
| `mkdir [DIRNAME]` | Create a directory |
| `creat [FILENAME]` | Create an empty file |
| `open [FILENAME] [FLAGS]` | Open a file (`-r`, `-w`, `-rw`, `-wr`) |
| `close [FILENAME]` | Close an opened file |
| `lsof` | List opened files |
| `lseek [FILENAME] [OFFSET]` | Set the offset of an opened file |
| `read [FILENAME] [SIZE]` | Read from an opened file |
| `write [FILENAME] [STRING]` | Write to an opened file |
| `mv [SOURCE] [DEST]` | Move or rename a file or directory |
| `rm [FILENAME]` | Remove a file |
| `rmdir [DIRNAME]` | Remove an empty directory |

## Bugs
 None known.

## Extra Credit
- None attempted.

## Development Log

### [Rebecca Gorman]

| Date       | Work Completed / Notes |
|------------|------------------------|
| 2026-12-03 | Worked on part 5, and testing |
| 2026-12-04 | Worked on part 6, and testing, merged everything to main |


### [Maria Arcis Pineda]

| Date       | Work Completed / Notes |
|------------|------------------------|
| 2026-12-03 | worked on creat and mkdir, testing  |
| 2026-12-04 | worked on 3, and testing  |


### [Nicolas Brion]

| Date       | Work Completed / Notes |
|------------|------------------------|
| 2026-12-02 | worked on part 1, and testing
| 2026-12-03 | worked on part 2, and testing



## Meetings

| Date       | Attendees            | Topics Discussed  
|------------|----------------------|------------------
| 2026-12-01 | Rebecca Maria Nico   | Talked about how to split work, when and how every part will be finished





## Considerations
- Names are stored as uppercase 8.3 short names. `creat` and `mkdir` reject names longer than 8 characters (or extensions longer than 3), and lookups are case-insensitive.
- The open file table lives in memory only, so opened files are not remembered between runs. Files are tracked by full path, so two files with the same name in different directories can be open at the same time.
- Every FAT update is written to all FAT copies so the copies stay in sync.
- The image was checked outside the program with `fsck.vfat -n` and by comparing `read` output against the original files.
