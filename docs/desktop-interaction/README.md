# Desktop interaction at 640 × 480

Start the shell and enter `desktop /etc`. Files opens in front of Clock with `boot.conf` selected. The dark title with white lettering identifies the window that receives keystrokes. Blue marks the selected file, menu row or minimized icon. Selection stays with Files when another window takes focus.

![Files raised over Clock, with motd selected in the Names Only view](files-raised.png)

## Follow a session

For the sequence below, press F3 twice to close the two startup windows. The Files shortcut and Cupid16 launcher remain on the desk. Either supported mouse uses the primary button for every click in the table.

| Step | Keyboard | Pointer | What to look for |
| --- | --- | --- | --- |
| Open Files and select `motd` | F1, then Right | Click the Files shortcut, then the second file | Only the caption under `motd` turns blue. [Icons](icons.png) |
| Change to Names Only | F7, Up twice, Enter | Click Display, then Names Only | Display opens with Icons highlighted. The menu closes after the choice. The second row stays selected and its highlight spans the list. [Display menu](display.png) · [Names Only](names.png) |
| Start creating a folder | F8, Enter | Click File, then Create Folder | The dialog opens over Files with the caret in an empty field. Type `x`, then Tab twice to focus Don't Create. Its black inner border marks the focused button. F2 and a click on the Files shortcut both leave the dialog in front. [Dialog](dialog.png) |
| Cancel | Enter on Don't Create, or Escape | Click Don't Create | The dialog disappears. Files receives input again with the same two rows, selection, size and position. [After cancellation](names.png) |
| Switch to Clock | F2 | Click Cupid16, then Clock | Clock covers the upper-right corner of Files. Both Files' title color and the visible part of its selected row change at the overlap. [Clock in front](clock.png) |
| Raise Files | F1 | Click the Files shortcut | Files repaints the covered part of its toolbar and both rows. The remainder of Clock stays visible. [Files in front](files-raised.png) |
| Minimize and restore Files | F4, then F10, Enter, Enter | Click Minimize, then double-click the Files icon at the bottom | Clock takes focus. Running Applications still lists Files. Restoring Files removes its icon and brings back the same window with `motd` selected. [Minimized](minimized.png) · [Restored](files-raised.png) |
| Cancel a move | Raise and close Clock with F2, F3. In Files press F6, Up twice, Enter. Press Right twice and Down twice, then Escape. | With Clock closed, drag the Files title from (240, 92) to (260, 112). Press Escape before releasing. | The outline moves 20 pixels on each axis while the window stays put. Cancellation erases all four edges. Releasing the mouse after Escape leaves the original bounds intact. [Move outline](outline.png) |
| Maximize and restore | F5 twice | Double-click the title, then double-click it at its maximized position | Files fills the work area. The second double-click restores its original bounds, view and selection. |

## Geometry and input

Coordinates start at the top left. A width of 16 at x = 160 covers pixels 160 through 175. The work area starts at (4, 32) and measures 632 × 440.

| Surface | Initial origin and size in pixels | Hit area or cue |
| --- | --- | --- |
| Files | (156, 80), 300 × 250 | Its minimum size is 292 × 234. Icons use four columns and 52-pixel rows. Names use 12-pixel rows starting at y = 124. Details inserts a 12-pixel column header. |
| Clock and Preview | Clock at (392, 51), 228 × 118. Preview at (244, 164), 342 × 228. | A primary press on an exposed window raises it. Tab cycles the visible windows. |
| Window frame | 22-pixel title and 3-pixel resize border | The three caption buttons are 16 × 14 at y = 5 within the window. At the initial Files width they start at x = 4, 261 and 280. The border takes precedence at a corner. |
| Files toolbar | Up at (164, 105), File at (343, 105), Display at (389, 105) | Buttons are 15 pixels tall. The folder scrollbar is 16 pixels wide. |
| Create Folder or Rename | (133, 144), 346 × 122 for the initial Files window | The dialog centers on its owner and stays in the work area. Its field is 222 × 17, followed in focus order by the action and cancellation buttons. |
| Launcher and minimized Files | Launcher at (13, 9), 150 × 17. Files icon at (18, 432), 80 × 34. | Menu rows are 18 pixels high. A single press selects a minimized icon. Enter or a double-click restores it. |

Up and Down wrap through enabled menu rows. Enter chooses the highlighted row. Right enters Running Applications or Sort By. Left or Escape returns to the parent menu, and Escape at the top dismisses the menu. Pointing at an enabled row highlights it. A press outside dismisses the popup and consumes that press.

Inside a name dialog, Tab and Shift+Tab cycle through enabled controls. Create is unavailable while the field is empty. Rename starts with the current name selected and becomes available when the name changes. Enter applies an eligible name from the field. Escape cancels from any control. An outside press has no effect.

A double-click requires two primary presses on the same target less than nine BIOS ticks apart, within four pixels on each axis. File rows open on the second press. Title bars toggle maximization on the second press and retain their normal bounds. Moving a captured title or pressing a key ends the pending click pair.

## Design choices for the AT

- F1 and F2 raise Files and Clock directly. The desktop can be operated on an AT keyboard before a mouse is installed.
- Move and Size use ten-pixel steps by default. Space selects one-pixel steps because some AT BIOS keyboard paths omit Ctrl+Up. The launcher shows the current step.
- The four-pixel click tolerance lets a hand move slightly between presses while keeping two clicks across a long file row distinct. Timing uses the BIOS tick already carried by each pointer event.
- Dragging draws a one-pixel outline. The compositor clips damaged rectangles against higher windows and repaints exposed pixels directly in planar VGA memory. This avoids allocating a 153,600-byte screen copy for a move.

## Replay and memory checks

From the repository root, build the system volume and replay the sequence. The optional capture directory receives full-size PPM images in `keyboard`, `ps2` and `serial` subdirectories.

```sh
make out/release/system.img
python Tests/desktop_interaction.py --captures out/interaction out/release/system.img
```

The release and debug desktop test targets also run the sequence. Each boots a QEMU PC with 1 MiB installed. The guest reports 639 KiB conventional memory, below the 2–4 MiB desktop target. With Clock closed and the pointer parked, the test compares all 307,200 pixels before and after cancellation and after restoring the window size. With Clock ticking behind Files, it compares all 75,000 pixels of Files, including the former overlap. After exit, the free paragraph count and largest free block must match their values before the shell and desktop ran.

The release image also booted on an emulated 6 MHz 80286 with 640 KiB and ISA VGA. It drew the installed root directory in Files over a running Clock. The ordered input captures above come from QEMU. [80286 startup screen](at-startup.png)
