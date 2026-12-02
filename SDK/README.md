# Cupid16 console SDK

From the Cupid16 source checkout, run `make sdk` and extract `out/sdk/cupid16-sdk.zip`. Build native 16-bit programs on the host with GNU Make, GCC-IA16, IA16 binutils and Python 3.9 or later. Put `ia16-elf-gcc` and `ia16-elf-ld` on your path, then build the example from the extracted `cupid16-sdk` directory.

```sh
make -C examples/hello
```

The guest executable is `examples/hello/hello`. Copy it to a Cupid16 MINIX image as an executable and run it from the native shell. It writes `Hello from Cupid16.` to standard output and exits with status zero. Set `CC16`, `LD16` or `PYTHON` when the tools have different names on your host.

`VERSION` identifies the SDK release. To use the same compiler and linker as CI on Ubuntu 24.04 x86-64, run these commands from the extracted kit. The installer checks the package digests before extracting the tools.

```sh
toolchain="$HOME/cupid16-ia16"
sh tools/install-ia16.sh "$toolchain"
export PATH="$toolchain/usr/bin:$PATH"
export LD_LIBRARY_PATH="$toolchain/usr/x86_64-linux-gnu/ia16-elf/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
make -C examples/hello
```

To start an application, copy the example directory, rename `hello.c` and pass the new program name in `APP`. Set `SDK_ROOT` to the extracted SDK directory when building outside the kit.

```sh
make APP=notes SDK_ROOT="/path/to/cupid16-sdk"
```

The template compiles for the 80286 small memory model with near cdecl calls. The linker script places code and data in separate segments. The startup object calls `main`, and the packer produces the split-I/D executable. Keep the final ELF file for inspecting symbols on the host.

The headers in `include` document the available calls for files, processes, heap allocation, directories and time. To read their contracts offline, run `doxygen Doxyfile` here and open `docs/html/index.html`.

Use `fcntl(fd, F_DUPFD, minimum)` to duplicate an open descriptor at or above a chosen number. The descriptors share the file position. Each has its own close-on-exec flag, which can be read with `F_GETFD` and set with `F_SETFD`. A new duplicate starts with the flag clear. Fork copies the flags into the child.

Pipe endpoints start in blocking mode. Use `fcntl(fd, F_SETFL, O_NONBLOCK)` to make a pipe operation return `EAGAIN` when no bytes can be transferred. `F_GETFL` reports the access mode and the nonblocking setting. All descriptors for the same end share that setting. A large write can return a partial count. A small write still requires room for the whole record.

## Timer events

Include `<sys/event_timer.h>` and use `event_timer_start(delay, interval)` for elapsed time. A tick lasts about 55 ms. An interval of zero fires once. Use `event_timer_at(when)` for a one-shot appointment in UTC seconds since 1970. The kernel checks the RTC about once per second and queues a past appointment immediately.

Read events with `event_timer_read(&event, 0)` to wait, or pass `EVENT_TIMER_NONBLOCK` to return zero when nothing is ready. The event carries the timer handle, its latest expiration tick and the number of expirations since the last read. Repeating timers keep their cadence across delayed reads and tick wraparound. Missed expirations share one event per timer, with the count capped at 65535.

Each process can reserve four timers. Starting another returns `EAGAIN`. Reading a one-shot event frees its slot. `event_timer_cancel(id)` frees the slot and removes any queued event. Cancel the handle before closing or reusing its window. Fork gives the child an empty queue. Exec and exit release the departing image's timers.

## Desktop windows

Include `<desktop.h>` for a windowed application. Build the two programs in `examples/windows` with `make`. Install the executables under `/bin` and their matching registrations under `/usr/share/apps`. A window registration uses version `1`, a menu label, an absolute executable path, `window`, and `-` in place of an extension list. Open the app from Cupid16 → Applications. Its standard input and output carry private desktop replies and requests.

Call `desktop_open` with a caption and initial body dimensions. Each connection can open one main window and one modal child. Give a modal child its main window's handle as the owner. The modal stays above the owner and receives its input until it closes. The user can still switch to another application. Handles are scoped to one connection and expire as soon as the desktop closes their window.

Submit an opaque body with `desktop_present`. The desktop retains the latest complete frame and clips it to the visible body. Fill and label coordinates start at the body's upper left. A rejected presentation keeps the previous frame. The default system font uses six pixels per character cell. The background and commands use the desktop's 16-color palette.

Read events with `desktop_next_event`. The desktop queues focus loss before activation, and activation before input from the activating gesture. An exposure reports the current body size after opening, changing its bounds or revealing it. The retained frame keeps the window painted while the client prepares an update. Tab reaches the active application's controls. The desktop keeps the launcher, window commands and window switching shortcuts.

A primary press in the body captures the pointer until release. Coordinates can leave the window during capture. Escape or loss of focus sends `DESKTOP_CANCEL` and suppresses the eventual release. `DESKTOP_CLOSED` follows any focus loss or capture cancellation for that handle. Closing the owner also closes its modal child first. Each connection holds up to eight events, combining consecutive compatible motion and exposure reports. When a queue fills or a connection stalls with work pending, the desktop removes its windows and collects its process slot.

`terminate_child` in `<sys/wait.h>` lets a parent end and collect one direct child. A different process's PID yields `ECHILD`.

## Graphical controls and dialogs

Include `<ui.h>` to build a form from a caller-owned array of `ui_control` descriptors. Give interactive controls stable IDs and initialize the form with an open desktop handle. Bind a writable buffer to each field and editor with `ui_bind_text`. Choice controls borrow their item arrays, and trees can update those arrays to remember which branches are folded. Radio controls that share a group ID are mutually exclusive.

Feed the events from `desktop_next_event` into `ui_dispatch`. `UI_ACTIVATE` invokes a command and `UI_CHANGE` reports a change the toolkit already applied to the descriptor or bound data. Repaint after either result or `UI_REDRAW`. Handle `UI_CANCEL` by dismissing the form. An Escape event leaves the handle open for the caller to close, while a desktop close sets the form's handle to zero.

Tab and Shift+Tab move focus in declaration order. Prefix a mnemonic letter with `&` to give the control an Alt shortcut, and write `&&` for a literal ampersand. Use the arrow keys to navigate lists, trees, tabs and ranges. Use Enter or Space to invoke a focused command. In a tree, Left and Right fold and expand branches. Disabled and hidden controls are skipped during navigation and hit testing.

The layout measures captions in system-font cells. `UI_INLINE` places a control beside the preceding one when there is room. `UI_EXPAND` shares the row's unused space. Resize exposures recalculate geometry. Call `ui_layout` after replacing captions, setting visibility or changing the current definition. `ui_present` uses the same limit as a raw desktop frame, 16 draw commands and 144 label bytes. Keep forms within that budget by paging larger views or grouping related controls on tabs. An over-budget build returns `ENOSPC` and keeps the last frame.

`ui_message_dialog`, `ui_file_dialog` and `ui_color_dialog` open a modal child of the supplied window and run its input loop. Results are one for acceptance, zero for cancellation and negative on error. The file and color pickers update their output only on acceptance. File picking supports an existing file for Open and an existing file or a new filename for Save. The caller owns the actual file open, write or replacement.

Build `examples/controls` with `make`. Install `deskcontrols` in `/bin`, `window-widgets` in `/usr/share/apps`, and `controls.c16r` in `/usr/share`. Open **Controls** from the Applications menu. Its four tabs demonstrate commands, editing, lists and trees, ranges, and dialogs. The German button loads a longer caption from the string bundle and reflows the form.

## Clipboard and drop targets

Include `<sys/clipboard.h>` to publish or read one item of up to 2,048 bytes. Publish with `clipboard_write` and a zero revision to replace the previous snapshot. The kernel keeps its own copy in movable conventional memory. The publishing process can reuse its buffer or exit. The data persists until the next replacement, an explicit clear, or reboot.

Read with `clipboard_read`. A zero capacity requests only the format, length and revision. A sufficient buffer receives the metadata and payload from the same snapshot, and a short buffer returns `ERANGE` before writing either. For a conditional replacement or clear, pass the revision from that read to `clipboard_write`. It returns `EAGAIN` if another client already changed the item. A clear uses the empty format with zero bytes.

The built-in text format uses printable ASCII, tabs and LF line breaks. The file-list format starts with a four-byte `clipboard_file_list` header, followed by a 20-byte `clipboard_file` and NUL-terminated absolute path for each item. Record lengths include that terminator and all integer fields use little endian. The identity fields let the recipient detect changes before acting. Applications can agree on opaque formats using IDs starting at `CLIPBOARD_PRIVATE`.

`CLIPBOARD_BITMAP` starts with one byte each for width and height, from 1 through 32. The following `width * height` bytes hold pixels in top-down row order. Use indices 0 through 15 from the default VGA palette and 255 for transparency. Call `clipboard_bitmap_valid` before drawing or editing received data. Icon Editor and Clip Book both use this format.

Use `clipboard_negotiate` with the formats and actions supported by a drop site. It returns an agreed copy or move, or zero for refusal. A move authorizes removal only after the target publishes its result. Files leaves refused entries in a pending move list and consumes completed ones using a conditional update. The desktop tracks pointer drags separately from the system clipboard so a drop can be rejected or canceled while the earlier item stays available.

## Resource bundles

Build the sample font bundle from the extracted SDK.

```sh
python tools/build_resources.py examples/resources/font.json console.c16r
```

Each manifest entry gives a nonzero 16-bit `id`, a `type`, and a `file` relative to the manifest. A bundle holds up to 255 assets. The supported types are `font`, `icon`, `pointer`, `string`, `bitmap` and `layout`. The packer converts a font's `.glyphs` source to seven metric bytes followed by glyph scanlines in byte-code order. For icon and pointer entries it converts JSON sources and validates C16I images. Other payloads are copied byte for byte.

Version 1 begins with the four bytes `C16R`, a 16-bit version and a 16-bit entry count. Each 16-byte directory record contains a 16-bit ID, a 16-bit kind, a 32-bit absolute file offset, a 32-bit size and the payload's CRC-32. Integers are little-endian. Records are sorted by ID, and payloads follow the directory in that same order without gaps. Each payload holds 1 to 65535 bytes.

Include `<sys/resource.h>` and call `resource_open(path, id, &info)` to retain an asset. The returned handle belongs to your process. Open handles to the same file and payload share one conventional-memory block. The kernel loads it at the first `resource_lock`. The borrowed view starts at offset zero in one far segment. Use `resource_copy` for bounded copies to near buffers, or use the segment directly through a far pointer. Treat the view as read-only and keep a lock for every access. Real mode relies on the caller to honor that contract.

Call `resource_unlock` for each successful lock and `resource_close` when you are done. Fork gives the child its own set of handles, initially empty. Exec and exit release the old image's claims and pins. An unlocked block can move during compaction. `resource_discard` releases an unlocked payload and keeps its handle open. The next lock reads and checks the payload from the original open file. The kernel can also discard unlocked payloads to make room for an allocation. The cache holds eight assets and sixteen handles across the foreground group. A full cache reports an error.

Install a changed bundle by replacing the file. Existing handles retain the old file description. Changing bytes in place can make an existing handle's checksum fail when it next reloads.

### Icons and pointers

```sh
python tools/build_resources.py examples/resources/icons.json icons.c16r
```

In the manifest, point an `icon` or `pointer` entry at the `.c16i` file saved by Icon Editor. You can also use a JSON source like the examples. Each `colors` row contains one hexadecimal digit per pixel. Each `mask` row contains `#` for visible pixels and `.` for hidden pixels. A pointer can give its zero-based anchor as `"hotspot": [x, y]`. The default is the upper-left corner.

A C16I payload starts with the magic `C16I` and eight one-byte fields in order: version (1), kind (1 for icon or 2 for pointer), width, height, hotspot X, hotspot Y, and two reserved zero bytes. Each side is 1 through 32 pixels. An icon's hotspot is zero in both fields. A pointer's hotspot falls inside the image. Palette indices follow in row order, high nibble first. Opacity bits follow the entire color plane, most significant bit first. Both planes continue across row boundaries and pad the last byte with zero bits when needed.

Include `<graphics_sprite.h>` and call `graphics_sprite_load` with the bundle path and resource ID. Draw the result using `graphics_sprite_draw` and a planar canvas. The supplied position is the icon's top-left corner or the pointer's hotspot. Transparent pixels leave the destination intact. The same header exposes encode and decode functions for editable files.

## Document filters

Include `<document_filter.h>` to register the formats an application understands. Each entry has a picker label, an extension, and callbacks for its supported directions. A reader also supplies a content probe. Keep an application-specific table of filter pointers and use `document_filter_at` to list import or export formats in picker order. Import can use the selected filter or identify the input from the registered probes. File names help users find a format, while probes identify the file by its contents.

The library owns the input and temporary output descriptors. A callback borrows its stream and may read, write, or seek as appropriate until it returns. Read and write helpers handle short transfers. Report progress at a row, record or other natural boundary so a caller can cancel. A reader keeps the current object intact until conversion succeeds. An export writes to a sibling temporary file and publishes after the writer completes. Pass an open descriptor to a confirmed replacement to guard against another writer changing the destination. Otherwise use `-1` to reserve a new name.

The API reports unsupported formats as `ENOSYS`, invalid or truncated data as `EINVAL`, and cancellation as `EINTR`. It also propagates filesystem errors, including `ENOSPC` for a full volume and `EAGAIN` for a destination that changed after approval.

`graphics_bmp_filter` in `<graphics_bmp.h>` imports uncompressed Windows BMP images with 1, 4, 8, 24, or 32 bits per pixel. It accepts top-down and bottom-up rows and dimensions from 1 through 32 pixels per side. It preserves dimensions and maps colors to the nearest of the 16 VGA palette entries. Imported pixels start opaque. Export writes a bottom-up 24-bit BMP with hidden pixels filled with white. Save the editable C16I file to retain transparency, hidden colors and the pointer hotspot. [Microsoft BMP format reference](https://learn.microsoft.com/en-us/windows/win32/gdi/bitmap-storage)

## Large documents

Include `<document_store.h>` to create or open a block store. Assign a nonzero 16-bit ID to each page, row group or other record you want to load on its own. An open store reserves its near-memory index for up to 128 live IDs. Each block can hold 1 through 4,096 bytes, for up to 512 KiB of payload in one file. Use `document_store_entry` to walk the IDs and see their sizes and dirty flags.

Call `document_store_lock` with an ID, copy the needed bytes with `resource_copy`, then unlock the ID. The view lasts through the matching unlock. The store keeps at most three resource handles, and unlocked blocks can be evicted. A bad block reports `EIO` when requested. Other intact blocks can still be read. Open a fresh store in a child process after fork.

Use `document_store_put` to stage bytes under a new or existing ID. Changing a block's length leaves its ID intact. Unlock a block before replacing, removing or evicting it. Eviction frees the cached copy while keeping the working version on disk. Appending the staged data must succeed before the in-memory index changes. Closing the store discards pending edits.

Save builds a complete sibling file. It writes the header and directory, streams every block through a bounded buffer, then publishes the completed file with a rename. A callback can update progress or cancel before publication. Save requires room for the staged edits and the replacement while the last saved version still exists. Cancellation and write errors leave pending edits available for retry. A save from an older open snapshot returns `EAGAIN` if another writer replaced or removed the destination. A newly created store uses an unused destination name and reports `EEXIST` if it was taken before Save.

A process or power failure can leave temporary names beginning with `.ds` or `.dc` beside the document. Once the editor has exited, those files can be removed. If the filesystem reports an error during the final rename, reopen the document to determine which complete version is visible.

### C16D version 1

The little-endian header is 16 bytes. Its fields are the four-byte magic `C16D`, the 16-bit version (1), the 16-bit entry count, the 32-bit CRC-32 of the complete directory, and a reserved 32-bit zero. The directory starts immediately after the header. Each 12-byte record contains a 16-bit ID, a 16-bit length, a 32-bit absolute file offset and a 32-bit CRC-32 of the block.

IDs are strictly increasing, and payloads immediately follow the directory in that order. The last payload ends at EOF. An empty document has zero entries and an empty-directory CRC of zero. The open call rejects invalid lengths, gaps, duplicate IDs and truncated or damaged directories. The resource cache checks each payload's CRC on load.

## Desktop document handlers

Install the native executable with execute permission. Add a registration with a unique filename of up to 14 bytes under `/usr/share/apps`. Remove the registration to remove the handler from Files and the launcher. Files reads the registrations when opening a document. The launcher also reloads them when its menu opens.

A version 1 registration has five lines, each ending with a newline.

```text
1
Text Editor
/bin/textedit
reuse
txt md log
```

The second line is the display label of up to 24 bytes. The third is the executable's absolute path. The fourth is `reuse` for one application window or `document` for one window per file. The last line lists lowercase extensions separated by spaces, without leading dots. Use an empty line for a launcher-only application. The desktop offers up to six applicable registrations in filename order.

Include `<sys/document.h>` for the request and reply formats. The desktop starts the handler with its executable path as `argv[0]`. Read requests from standard input and send replies on standard output. The desktop sends the complete request header, then the path including its NUL terminator, then any data bytes. Return a reply header followed by its display bytes. Check `fstat` after opening the path and verify its device and inode against the request. Return the file's metadata for a successful open or save. A handler can serve several sequential requests before standard input reaches EOF. Keep ordinary text out of the protocol streams.

The desktop draws the returned text using LF line separators. It allows up to three document windows backed by up to two handler processes. If a handler exits or stops responding, Files reports the failed request and remains usable.

## Graphics and input

Include `<sys/video.h>` to acquire a VGA surface with `video_mode(VIDEO_PLANAR)` or `video_mode(VIDEO_INDEXED)`. Use `video_fill` with a signed pixel rectangle and a palette index. The kernel clips the rectangle to the display. Call `video_mode(VIDEO_RESTORE)` when finished. The kernel also restores the text page if the owner exits or starts a different program.

The display owner can call `video_read_key` to wait for a physical key. Other ready processes continue to run. Navigation keys carry a BIOS scan code, and ordinary terminal input from a serial connection remains available to the owner.

Use `opendirat` and `dirlstat` with an open directory stream to resolve a relative path without changing the working directory. `dirlstat` returns the metadata of a final symbolic link. `dirfd` lends the stream's descriptor for operations such as `fstat`. Close the stream with `closedir`.

Use `video_poll_key` to check for a queued key during work such as a file copy. It returns one for a key and zero if the keyboard queue is empty. Pointer events stay in their queue.

Use `video_read_event` to wait for a key, a pointer report or an owned timer. The pointer reports relative motion and current button levels. A `VIDEO_EVENT_TIMER` carries the handle and expiration count in `event.data.timer`. The event's tick field is its delivery tick modulo 65536. `video_wait_event` also accepts a timeout in ticks and returns `VIDEO_EVENT_TIMEOUT` when the wait itself expires.

Include `<graphics.h>` to draw in a canvas initialized for the active mode. Set its origin with `graphics_origin` and its screen clip with `graphics_clip`. Use `graphics_fill`, `graphics_line` and `graphics_blit` to draw local rectangles, lines and indexed bitmaps. An image can contain row padding and one transparent palette index.

Pass an array of local vertices to `graphics_polygon` for an outline or `graphics_fill_polygon` for a solid shape. Both close the last edge automatically. Use `GRAPHICS_EVEN_ODD` to leave a hole where two loops overlap. With `GRAPHICS_NONZERO`, loops in the same direction keep the overlap filled. Reverse the inner loop to cut a hole. Filled shapes include their top and left edges, so adjacent rectangles can share an edge without painting it twice.

Use `graphics_transfer` to scroll or combine a rectangle already on screen. Both positions use canvas coordinates. The source can lie outside the canvas clip. Pixels must exist on screen at the source and inside the clip at the destination. Overlapping rectangles work in every direction. Choose `VIDEO_COPY`, `VIDEO_AND`, `VIDEO_OR` or `VIDEO_XOR` to operate on palette indices.

Use `graphics_capture` to save a tile before drawing over it. Allocate a near buffer with room for the rectangle and its row padding. Clipping leaves the corresponding bytes untouched. Wrap the saved bytes in a `graphics_image` and pass it to `graphics_blit` to restore the tile.

Pass four local points to `graphics_curve` for a cubic Bezier stroke. The first and last points are the endpoints. The two middle points control the tangents. The curve uses the canvas origin, clip and palette.

Use `video_get_palette` and `video_set_palette` with a pixel index and a `video_rgb` triple. Each component ranges from 0 to 63. Changing a color updates pixels already on the screen. A mode switch loads the BIOS palette for the new mode.

Use `graphics_text` and `graphics_measure_text` with `graphics_default_font` to draw or measure fixed-cell labels. The default font covers printable ASCII. Other bytes use its question mark, and LF starts a new line.

To compile a custom font, use `python tools/build_font.py font.glyphs font.c --symbol menu_font`. The first line gives the width, height, character advance, line advance, first and last byte codes, and replacement byte code in decimal. Each glyph line gives the decimal byte code followed by one hexadecimal value per row. The highest bit within the declared width is the leftmost pixel. See `fonts/console.glyphs` for a complete font.
