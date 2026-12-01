# Copy files between MINIX and FAT

The native `fat` command uses a separate diskette or hard disk while the shell runs on its MINIX volume. On a 1.44 MiB diskette use `fd1` for drive B. A hard disk operand names a BIOS disk and a primary MBR partition number from 1 to 4. Use `hd0:1` for the first partition on the first fixed disk, or `hd1:1` for the first partition on the second. The boot drive and the disk that holds the selected MINIX volume are reserved.

```sh
fat ls fd1
fat ls fd1 /DOCS
fat cat fd1 /DOCS/NOTE.TXT
fat get hd1:1 /DOCS/NOTE.TXT /tmp/note.txt
fat put fd1 /tmp/note.txt /DOCS/CUPID.TXT
```

Paths use ASCII 8.3 names with case-insensitive matching. Use the short name shown by `fat ls` to access a file that also has a VFAT long name. The command reads 512-byte sectors through BIOS CHS and supports primary FAT12 and FAT16 partitions. Keep the diskette in the drive until the command finishes.

`fat get` creates a new MINIX file. It completes a staging file in the destination directory before linking it to the destination name, preserving any file already there. A power loss during the copy may leave a file whose name begins with `.fat-` in the destination directory.

`fat put device source /file` copies a regular MINIX file to a new short name on writable media. Its parent directory must exist. The command takes an exclusive drive lock, writes the payload to free clusters, and publishes the directory record after updating the FAT copies. It extends subdirectories when they fill. The fixed FAT12 or FAT16 root has a size set at format time.

Writing to drive B requires an AT BIOS that reports the diskette change line. The emulated IBM AT with AMI BIOS supports it. SeaBIOS reports a media change for every query, so the stock QEMU BIOS supports floppy imports and fixed disk exports. Leave the diskette in the drive until the command finishes.

After a power loss or a message to check the volume, use a FAT checker before writing again. An interrupted export can leave allocated clusters without a directory entry. FAT16 exports record an incomplete update in the FAT clean flag.

FAT32, extended partitions, VFAT long names, and FAT file removal are pending.
