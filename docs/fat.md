# Copy files between MINIX and FAT

The native `fat` command uses a separate diskette or hard disk while the shell runs on its MINIX volume. On a 1.44 MiB diskette use `fd1` for drive B. A hard disk operand names a BIOS disk and a primary MBR partition number from 1 to 4. Use `hd0:1` for the first partition on the first fixed disk, or `hd1:1` for the first partition on the second. The boot drive and the disk that holds the selected MINIX volume are reserved.

```sh
fat ls fd1
fat ls fd1 /DOCS
fat ls -s hd1:1 "/Project Archive"
fat cat fd1 /DOCS/NOTE.TXT
fat get hd1:1 "/Project Archive/Meeting Notes.txt" /tmp/note.txt
fat put fd1 /tmp/note.txt "/DOCS/Meeting Notes.txt"
```

`fat ls`, `fat cat` and `fat get` read FAT12, FAT16 and FAT32 volumes in 512-byte sectors through BIOS CHS. The fixed disks must expose a primary MBR partition. Keep the diskette in the drive until the command finishes.

### Read through a mounted path

Attach FAT12, FAT16 or FAT32 read-only so the shell and Files can use ordinary paths.

```sh
mkdir /mnt/data
mount -r hd1:1 /mnt/data
ls /mnt/data
cat "/mnt/data/Meeting Notes.txt"
umount /mnt/data
```

Mounted lookups accept valid UTF-8 VFAT names and their DOS code page 437 aliases. ASCII case is ignored. `ls` and Files use a short alias when a long name is invalid or exceeds the native pathname limit of 511 bytes. Older directory interfaces use shorter records and can return the original OEM bytes for an alias. Unmount the drive before using `fat put`.

### Exchange files with the `fat` command

`fat ls` displays valid VFAT long names as UTF-8. It displays the short alias when the long-name records are incomplete, have a bad checksum, or contain invalid UTF-16. Use either name in a path. Lookup folds ASCII case and matches other characters exactly. Short aliases are decoded with DOS code page 437. Quote paths containing spaces. Use `fat ls -s` to see the aliases, which are useful when a name exceeds the terminal's line length or the terminal cannot display UTF-8.

`fat get` creates a new MINIX file. It completes a staging file in the destination directory before linking it to the destination name, preserving any file already there. A power loss during the copy may leave a file whose name begins with `.fat-` in the destination directory.

`fat put device source /file` copies a regular file to a new name on writable FAT12, FAT16 or FAT32 media. The destination directory must already exist. ASCII names that fit 8.3 are stored in uppercase. Other valid UTF-8 names can occupy up to 255 UTF-16 code units, and each gets an unused numbered DOS alias. Names with a trailing space or period are rejected. An existing name or alias is preserved.

The command locks the drive and checks the FAT before writing to free clusters. It publishes the new file after updating the allocation links and any long-name records. FAT32 uses the active table when mirroring is disabled and marks its free-space hints unknown before allocation. Cluster-backed directories can grow. The FAT12 and FAT16 root directory sizes are set at format time.

Writing to drive B requires an AT BIOS that reports the diskette change line. The emulated IBM AT with AMI BIOS supports it. SeaBIOS reports a media change for every query, so the stock QEMU BIOS supports floppy imports and fixed disk exports. Leave the diskette in the drive until the command finishes.

After a power loss or a message to check the volume, use a FAT checker before writing again. An interrupted export can leave allocated clusters or long-name records without a short directory entry. FAT16 and FAT32 exports mark the FAT unclean until the update finishes.

Writable FAT mounts, extended partitions and FAT file removal are pending.
