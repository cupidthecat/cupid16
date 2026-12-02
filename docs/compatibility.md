# External binary compatibility

The debug and release diagnostic floppies ran eleven unchanged programs from the ELKS v0.9.2 release in QEMU with 4 MiB. The test extracts the executables from the release floppy, installs their original bytes on a temporary MINIX volume, and boots Cupid16 from drive A. Each kernel gets a fresh copy of the data volume.

| Program or probe | Operation | Observed result |
| --- | --- | --- |
| `sh`, `printenv` | Read a script, export `CUPID=compat`, start an external command and wait for it | The child printed `compat`. A direct monitor launch had an empty environment. The script returned 17. |
| `echo`, `cat` | Pipe an external command into another, then redirect output to disk | The pipe produced `pipeline`. After a fresh boot, `cat /tmp/fromsh` printed `saved`. |
| `cat` on the terminal | Submit a line and send Ctrl+D on an empty line | The terminal echoed the line, the program wrote it once, then exited zero at EOF. |
| `basename`, `dirname` | Pass `/var/state` to each | The programs returned `state` and `/var` respectively, both with status zero. |
| `ls` | List directories through the legacy directory-entry interface | Listings included a 25-byte name intact. The legacy ABI uses a 26-byte name field. |
| `cat` on a missing path | Translate the open failure in external libc | The program printed error 2 (ENOENT) and exited 1. |
| `date`, `touch`, `sync` | Read the leap-day RTC, timestamp an existing file, create another, and issue the sync syscall | All exited zero. The host decoded the saved inodes. The original 18 bytes survived, the new file was empty, and the timestamps fell between guest clock readings. Both files reopened after reboot. |
| `kill 30000` | Request signal delivery | The kernel returned ENOSYS. The utility printed error 38 and exited zero. The test checks both the diagnostic and the exit status. |
| Cupid16 startup probe | Inspect the entry frame and exercise raw `INT 80h` calls | CS differed from DS, ES and SS matched DS, DX held the reserved stack size, BSS was zero and the argument vectors were terminated. The program wrote its argument and exited 37. |
| Cupid16 relocation probe | Call far text, fork, wait, attempt an invalid replacement and then exec relocated near text | The parent returned from far text and exited 42 after collecting the child's status. A separate launch of a plain text file produced the loader's invalid-image diagnostic. |

The release diagnostic image in the recorded run had SHA-256 `c636541732499ebfa271a8d546eff798819d3de39ba19a12bf25b1a20e00553c`. The debug image had SHA-256 `a89108c1768785abb880c4817f2c6cc9169f73ddf1edd059e10e4b8d17767a14`. An additional 640 KiB, 6 MHz 80286 run in 86Box used a release test disk with the descriptor probe as its startup program. The probe forked, passed input through a pipe to the unchanged `cat`, received EOF and returned to the monitor with status zero.

## Repeat the run

Download `fd1440-minix.img` from the fixture release. The runner checks SHA-256 `36e7cb1e6d8619a766ffadaf840a917ebf6e6237ae124ff2ac4b949580701e04` before extracting any files. A cached copy works offline. [ELKS v0.9.2 assets](https://github.com/ghaerr/elks/releases/tag/v0.9.2).

```sh
make -j2 release debug
python3 Tests/Compatibility/release.py /path/to/fd1440-minix.img \
  out/release/cupid16.img out/debug/cupid16.img --report out/compatibility.json
```

The JSON report identifies every external executable and boot image by SHA-256 and records the output, exit status, loader results and saved file sizes and timestamps. The boot workflow publishes it as the `binary-compatibility` artifact. The regular `make test` suite also exercises raw register errors, relocated and compressed images, invalid headers and the native descriptor operations used by the external shell.
