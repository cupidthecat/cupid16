# Read files from FAT12 and FAT16

The native `fat` command uses a separate diskette or hard disk while the shell runs on its MINIX volume. On a 1.44 MiB diskette use `fd1` for drive B. A hard disk operand names a BIOS disk and a primary MBR partition number from 1 to 4. Use `hd0:1` for the first partition on the first fixed disk, or `hd1:1` for the first partition on the second. The boot drive and the disk that holds the selected MINIX volume are reserved.

```sh
fat ls fd1
fat ls fd1 /DOCS
fat cat fd1 /DOCS/NOTE.TXT
fat get hd1:1 /DOCS/NOTE.TXT /tmp/note.txt
```

Paths use ASCII 8.3 names with case-insensitive matching. Use the short name shown by `fat ls` to access a file that also has a VFAT long name. The command reads 512-byte sectors through BIOS CHS and supports primary FAT12 and FAT16 partitions. Keep the diskette in the drive until the command finishes.

`fat get` creates a new MINIX file. It completes a staging file in the destination directory before linking it to the destination name, preserving any file already there. A power loss during the copy may leave a file whose name begins with `.fat-` in the destination directory.

FAT writes, FAT32, extended partitions, and VFAT long-name lookup are pending.
