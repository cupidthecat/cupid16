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

Include `<sys/video.h>` to acquire a VGA surface with `video_mode(VIDEO_PLANAR)` or `video_mode(VIDEO_INDEXED)`. Use `video_fill` with a signed pixel rectangle and a palette index. The kernel clips the rectangle to the display. Call `video_mode(VIDEO_RESTORE)` when finished. The kernel also restores the text page if the owner exits or starts a different program.

The display owner can call `video_read_key` to wait for a physical key. Other ready processes continue to run. Navigation keys carry a BIOS scan code, and ordinary terminal input from a serial connection remains available to the owner.

Use `opendirat` and `dirlstat` with an open directory stream to resolve a relative path without changing the working directory. `dirlstat` returns the metadata of a final symbolic link. `dirfd` lends the stream's descriptor for operations such as `fstat`. Close the stream with `closedir`.

Use `video_poll_key` to check for a queued key during work such as a file copy. It returns one for a key and zero if the keyboard queue is empty. Pointer events stay in their queue.

Use `video_read_event` to wait for either a key or a serial pointer report. The pointer reports relative motion and the current button levels. The event's tick field wraps at 16 bits. Use `video_wait_event` with a tick count to wake on input or on expiry. Check the event type for `VIDEO_EVENT_TIMEOUT` before reading the input fields.

Include `<graphics.h>` to draw in a canvas initialized for the active mode. Set its origin with `graphics_origin` and its screen clip with `graphics_clip`. Use `graphics_fill`, `graphics_line` and `graphics_blit` to draw local rectangles, lines and indexed bitmaps. An image can contain row padding and one transparent palette index.

Pass an array of local vertices to `graphics_polygon` for an outline or `graphics_fill_polygon` for a solid shape. Both close the last edge automatically. Use `GRAPHICS_EVEN_ODD` to leave a hole where two loops overlap. With `GRAPHICS_NONZERO`, loops in the same direction keep the overlap filled. Reverse the inner loop to cut a hole. Filled shapes include their top and left edges, so adjacent rectangles can share an edge without painting it twice.

Use `graphics_transfer` to scroll or combine a rectangle already on screen. Both positions use canvas coordinates. The source can lie outside the canvas clip. Pixels must exist on screen at the source and inside the clip at the destination. Overlapping rectangles work in every direction. Choose `VIDEO_COPY`, `VIDEO_AND`, `VIDEO_OR` or `VIDEO_XOR` to operate on palette indices.

Use `graphics_capture` to save a tile before drawing over it. Allocate a near buffer with room for the rectangle and its row padding. Clipping leaves the corresponding bytes untouched. Wrap the saved bytes in a `graphics_image` and pass it to `graphics_blit` to restore the tile.

Pass four local points to `graphics_curve` for a cubic Bezier stroke. The first and last points are the endpoints. The two middle points control the tangents. The curve uses the canvas origin, clip and palette.

Use `video_get_palette` and `video_set_palette` with a pixel index and a `video_rgb` triple. Each component ranges from 0 to 63. Changing a color updates pixels already on the screen. A mode switch loads the BIOS palette for the new mode.

Use `graphics_text` and `graphics_measure_text` with `graphics_default_font` to draw or measure fixed-cell labels. The default font covers printable ASCII. Other bytes use its question mark, and LF starts a new line.

To compile a custom font, use `python tools/build_font.py font.glyphs font.c --symbol menu_font`. The first line gives the width, height, character advance, line advance, first and last byte codes, and replacement byte code in decimal. Each glyph line gives the decimal byte code followed by one hexadecimal value per row. The highest bit within the declared width is the leftmost pixel. See `fonts/console.glyphs` for a complete font.
