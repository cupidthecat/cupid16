# Cupid16 desktop

Enter `desktop` at the native shell. Use `desktop /etc` to start the file browser in a specific directory. The desktop uses the VGA 640×480 display and returns to the saved text console when you press Escape.

| Key | Action |
| --- | --- |
| F10 | Open the Cupid16 menu. Use the arrow keys to select and Enter to launch. |
| F1 or F2 | Open or raise Files or Clock. |
| Tab | Bring the next open window to the front. In Find Files, switch between the query and results. |
| W, A, S, D | Move the focused window. |
| Z or X | Shrink or enlarge the focused window. |
| F3 | Close the focused window. |
| F4 | Minimize the focused window. |
| F5 | Maximize the focused window or restore its normal bounds. |
| F6 | Open the focused window's system menu. |
| F7 | Open the Files Display menu when Files has focus. |
| F8 | Open the File menu when Files has focus. |
| Ctrl+F | Open Find Files or select its query for editing. |
| Insert | Open Create Folder when Files has focus. |
| F9 | Rename the selected entry when Files has focus. |
| Delete | Open a confirmation to permanently remove the selected entry. |
| Arrow keys | Move among icons. Up and Down move through lists and scroll the preview. |
| Page Up or Page Down | Move to the previous or next page in Files. |
| Enter or Backspace | In Files, open the selection or go to the parent directory. |
| Ctrl+P | In Files, preview the selected file. |
| Ctrl+A | Select all text in the current document. |
| Ctrl+C, Ctrl+X, Ctrl+V | Copy, cut, or paste in an editable document or in Files. |
| Ctrl+S | Save changes in Text Editor. |
| Ctrl+W | Discard unsaved changes and close the document window. |
| R | Read the hardware clock immediately when Clock has focus. |
| Escape | Dismiss an open menu or return to the shell. |

Clock shows an analog face beside the UTC time and date. The hands and the digital reading advance while you work or leave the desktop idle. Minimizing or closing Clock stops its timer.

Files opens in Icons view, sorted by name. Click Display or press F7 to switch to Names Only or Names and Details. The details view shows file sizes in bytes and UTC modification dates. The view follows you between folders, and changing it keeps the same page and selection.

Use Display → Sort By to order the whole folder by name, extension, modification date and time, size, or directory order. In sorted views, folders appear first. Date and size put the newest or largest entries first within each group. Changing the sort order returns to the first page, and the new order stays in effect when you open another folder.

Choose File → Create Folder to make a folder in the current location. Enter a single name, then press Enter or click Create. Tab moves between the name and buttons. Escape or Don't Create dismisses the dialog. After creation, Files refreshes the first page and selects the new folder if it appears there.

Choose File → Rename or press F9 to edit the selected entry's name. The dialog selects the current name so you can type over it or use an arrow key to place the caret. Press Enter to apply the change or Escape to cancel. If another entry already uses the new name, Files keeps the dialog open for editing.

Choose File → Properties to read the entry's name, folder, type, byte count, UTC modification time, mode, numeric owner and group, and hard-link count. For a symbolic link, Properties describes the link itself, even if its target is missing. Enter, Escape or Close returns to the listing.

Choose File → Delete or press Delete. The confirmation shows the entry and its parent folder with Cancel focused. To confirm, click Delete or press Tab and then Enter. Deleting a folder permanently removes its files and subfolders. Symbolic links are removed by name, and their targets stay in place.

Files checks the tree before deleting anything. Unmount any drives inside the folder before trying again. Press Escape to stop during the check or during deletion. If some contents were already deleted, the dialog says so and Files refreshes the listing. On a read-only disk or after an error, the dialog shows what stopped the operation.

Choose File → Move to Trash to keep an entry recoverable. Files keeps its original name and folder on the same drive, including when you unplug the drive and mount it again. Open Trash from its desktop icon, the File menu, or Ctrl+T. Back or Ctrl+T returns to the previous folder.

Select a Trash entry to see its original folder at the bottom of Files. Press Enter to restore it. The destination starts with its original folder at the current mount point. Enter a different absolute folder on that drive if the original folder is gone or the name is taken. Restore preserves any entry already at the destination.

Choose File → Empty Trash to permanently remove items from mounted drives. Cancel is selected when the confirmation opens. During removal, Escape stops the operation. If it stops, the dialog shows the number of items removed and the entry where it stopped. Use Up and Down to see the removed paths. After each group of 32 items, use Continue to clear the next group.

Click Drives at the bottom of Files or press Ctrl+G to list the system volume and the attached drives. Each row shows the device and its current mount path. RO means the volume is read-only. Select a row with the mouse or arrow keys and Enter to open it. Files uses VFAT long names when they fit in a native pathname.

Use File → Copy To or File → Move To to transfer the selected entry. Enter an existing destination folder as an absolute path or a path relative to the Files window. The entry keeps its name. If that name already exists at the destination, choose a different folder. Moves within one volume use a rename. Moves across writable volumes publish a complete copy before removing any original entries. Use Copy To for entries on read-only media.

Copy To includes nested folders and preserves symbolic links. Press Escape while copying to stop before the new name appears. Files removes the temporary copy after a cancellation or write failure. If the disk stops accepting writes, the dialog reports that a name starting with `.copy-` may remain in the destination folder.

A cross-volume move stops if a source folder contains another mounted drive. Once the destination appears, Files checks regular file contents and symbolic link targets as it removes originals. If you press Escape during removal, an entry changes, or a removal fails, the destination copy stays available and the dialog reports that source removal stopped.

Press Space over the focused entry or right-click an entry to mark it. Files keeps up to 32 marks in one folder as you change pages, views or sort order. Escape clears marks when Files has focus. Opening another folder clears them as well.

Press Ctrl+C or Ctrl+X to copy or cut the marked entries. With no marks, these shortcuts act on the focused entry. Open a destination folder and press Ctrl+V. Files keeps any entry already at the destination. A cut leaves the originals in place until a paste moves them. If a move stops at a conflict, resolve it or choose a different folder and paste the pending entries again.

Drag a file or folder onto a visible folder in Files to make a copy. Drag a regular file onto a compatible document window to open it there. The plus beside the pointer shows that the target accepts the drop. A red minus marks a refusal. Escape cancels the drag, and releasing the button after cancellation leaves the source in place.

Copy To, Move To, Move to Trash and Delete use the marked entries when any are present. Files still asks before moving items to Trash or deleting them. If an operation encounters a conflict or other failure, the dialog shows the completed count and the entry that stopped it. Completed entries lose their marks. The rest stay marked for another attempt. Clear the marks before renaming one entry.

Open File → Find Files or press Ctrl+F. Type part of a filename, then press Enter or click Find Here to search the current folder and its subfolders. Click Find Disk or press Ctrl+D to search from `/`. Name matching ignores ASCII case. Use `*` for any number of characters or `?` for one character. When a query contains either wildcard, it matches the full name. Search lists symbolic links by name and skips their targets.

Results show the entry and its containing folder. Page Up and Page Down or the Previous and Next buttons change pages. Choose a match with the arrow keys or the mouse. Enter, Show in Files, or a double-click opens its folder and selects the match in the current display and sort mode. Tab switches between the query and the results. Escape or Stop ends a scan and keeps the matches already shown. Escape closes the window when the scan is idle.

Click Up beside the path to open the parent folder. The scrollbar arrows move the selection by one entry, and clicking the track above or below the marker changes pages. Navigation starts in the directory you pass or inherits the shell's current directory. The shell's working directory stays the same when you exit.

Press Enter or double-click a file to open it in its installed application. When several applications accept the extension, Files lets you choose one. Use Ctrl+P for the read-only preview at any time. Files also opens that preview for types without a handler. The preview shows the first 1,024 bytes.

Text Editor opens `.txt`, `.md`, and `.log` files in one window. Use the arrow keys or click a line to move the insertion point. Press Ctrl+S to save. The editor preserves Unix and DOS line endings. It can edit up to 2,048 characters of ASCII text. Files with mixed line endings, binary data, or multiple hard links open for reading. Hex Viewer opens `.bin`, `.hex`, and `.log` files in separate windows and displays the first 512 bytes in hex.

Drag across text or press Ctrl+A to select it. Use Ctrl+C to copy, Ctrl+X to cut editable text, and Ctrl+V to insert text or replace the selected range. Clipboard data stays available after a document window or an application closes.

Open an installed application from **Cupid16 → Applications**. The Text Editor shortcut opens the same window as the launcher. Choose **Running Applications** to switch between open document windows.

Open **Counter** and **Colors** from Applications to run them in separate processes. Counter uses Tab to select a button and Enter to activate it. Its Reset dialog needs confirmation and accepts Escape to cancel. Colors uses the left and right arrows to change its preview. Use F10 and **Running Applications** to switch between windows with the keyboard. Windowed apps share the available process slots with document helpers.

Click the left title-bar button to open a window's system menu. The two buttons on the right minimize the window and toggle its maximized size. Double-click the title itself to maximize the window or restore its previous bounds. Drag the title to move a normal window or drag a border or corner to resize it. The outline shows where the window will land. Release the button to apply the change, or press Escape while dragging to cancel.

To position a window with the keyboard, press F6 and choose Move or Size. Arrows start at ten pixels per press. Press Space to switch between ten pixels and one pixel. The current step appears beside the launcher. Ctrl+arrow also moves one pixel when the BIOS reports that combination. In Size, the first horizontal arrow picks the left or right edge. The first vertical arrow picks the top or bottom edge. Reverse direction to shrink the same side. Press Enter to apply the outline or Escape to cancel. Restore a maximized window before moving or sizing it.

Minimized windows remain open. Double-click a minimized icon to restore it, click it and press Enter, or choose its window from Running Applications in the Cupid16 menu. Use the arrow keys and Enter to select a window from the menu.

Click a Files entry to select it and double-click to open it. The Files shortcut in the upper-right corner opens Files directly.

The desktop accepts the standard PS/2 mouse in QEMU and on machines with BIOS PS/2 mouse support. On an IBM AT in 86Box, select a Microsoft Serial Mouse and attach it to the second serial port, COM2. Both devices are released when the desktop closes.

The [desktop interaction guide](desktop-interaction/README.md) follows a Files session through a view change, a canceled dialog and an overlapping Clock window. It includes VGA captures and a command to replay the session.

## Clip Book

Open **Cupid16 → Clip Book** or run `clipbook` from the shell. Copy text or a bitmap in an editor, then choose **Keep** or press Ctrl+V in Clip Book. Enter a name and press Enter. Clip Book stores up to 32 items in `/home/clips.c16`. Run `clipbook path` to open a different collection.

Click a name or use the arrow keys to select it. Use Page Up and Page Down to read long text previews. Press F2 to rename a clip or Delete to remove it after confirmation. Choose **Copy** or press Ctrl+C to put the selected clip back on the clipboard. Close Clip Book with Escape, then paste in the destination editor. In Icon Editor, Ctrl+C copies the image with transparency, and Ctrl+V replaces the image as a single undoable edit.

Saved clips persist after reboot. If a save fails, Clip Book reloads the last published collection. When launched from the desktop, closing Clip Book returns to the same open windows and selections.

## Icon Editor

Run `iconedit` at the native shell to start a 16×16 icon. Pass an editable `.c16i` file to open it directly. System images include an icon and a pointer you can open with `iconedit --bundle /usr/share/icons.c16r 1` and `iconedit --bundle /usr/share/icons.c16r 2`.

Click a palette color and draw on the grid with the Color tool. Use Mask to show or hide a pixel while keeping its palette index. Hidden cells with a nonzero index show a small color square, and the current pixel's index and visibility appear below the tools. For a pointer, choose Hotspot and select the pixel that should sit at the pointer's position. The light and dark tiles show the actual display size. The edge tile places the icon's corner or pointer's hotspot at its upper-left edge.

Use the mouse or the arrow keys to choose a pixel. Space applies the current tool. Press C, M, or H to choose Color, Mask, or Hotspot, and use the brackets to cycle through colors. Press I or P to choose an icon or pointer. Ctrl+Z undoes the last edit, including an entire drag.

F4 changes the dimensions from 1 through 32 pixels per side. F3 opens a file, F2 saves, and F6 saves under a different name. F5 starts a new icon. Escape returns to the shell. Use a writable disk for saving. The SDK resource packer accepts the saved file as an `icon` or `pointer` entry.

Press F7 to import or F8 to export a Windows bitmap. Choose the format, press Enter, then enter the file path. Press Escape during conversion to cancel. Import creates an unsaved icon using the nearest VGA colors. Export uses white behind hidden pixels. Use Save to keep the editable mask, hidden colors, and pointer hotspot in the C16I file.
