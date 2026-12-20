/** @file Check cupid-fs and commit file replacements through its journal. */
#include "system.h"

/* The journal holds the bitmap and four inode sectors. A directory changes
   by switching its data block, so replay only writes fixed metadata sectors. */
static byte bitmap[SECTOR];
static Node nodes[64];
static word header[256];
static byte used[SECTOR];
static int writable;

static word draft_ino, record_ino;
static int active;

static int claim(word block)
{
    byte mask = 1 << (block & 7);
    if (block >= BLOCKS || (used[block >> 3] & mask))
        return 0;
    used[block >> 3] |= mask;
    return 1;
}

static word chunks(dword size)
{
    return (word)((size + 511) >> 9);
}

static int check_blocks(const Node *node)
{
    word i, count, indirect[256];
    if (node->size > MAX_BLOCKS * 512UL || node->links != 1)
        return 0;
    count = chunks(node->size);
    if (count > DIRECT) {
        if (!claim(node->indirect) || !disk(node->indirect, indirect, 0))
            return 0;
    } else if (node->indirect)
        return 0;
    for (i = 0; i < count; ++i)
        if (!claim(i < DIRECT ? node->direct[i] : indirect[i - DIRECT]))
            return 0;
    return 1;
}

int verify_file(const Node *node)
{
    byte buf[SECTOR];
    dword left = node->size;
    word i, sum = 0;
    for (i = 0; left; ++i) {
        word n = left > SECTOR ? SECTOR : (word)left;
        if (!read_block(node, i, buf))
            return 0;
        sum = checksum(sum, buf, n);
        left -= n;
    }
    return sum == node->sum;
}

/* Return the first bad inode, or zero after a complete scan. */
static word bad_inode(int verify_data)
{
    word i, j, k, queue[64], next = 0, count = 1;
    byte seen[64];
    Entry entries[16];
    clear(seen, sizeof seen);
    clear(used, sizeof used);
    for (i = 0; i < FIRST_DATA; ++i)
        claim(i);
    if (nodes[0].type || nodes[ROOT].type != DIR_NODE)
        return ROOT;
    queue[0] = ROOT;
    seen[ROOT] = 1;
    while (next < count) {
        word ino = queue[next++];
        Node *node = &nodes[ino];
        if (!check_blocks(node))
            return ino;
        if (node->type == FILE_NODE) {
            if (verify_data && !verify_file(node))
                return ino;
            continue;
        }
        if (node->type != DIR_NODE || node->size != SECTOR || !read_block(node, 0, entries) ||
            checksum(0, (byte *)entries, SECTOR) != node->sum)
            return ino;
        for (i = 0; i < 16; ++i) {
            char *name = entries[i].name;
            j = entries[i].ino;
            if (!j)
                continue;
            if (j >= 64 || seen[j] || !name[0] || name[NAME_SIZE - 1] || equal(name, ".") ||
                equal(name, ".."))
                return ino;
            for (k = 0; name[k]; ++k)
                if (name[k] == '/')
                    return ino;
            for (k = 0; k < i; ++k)
                if (entries[k].ino && equal(name, entries[k].name))
                    return ino;
            seen[j] = 1;
            queue[count++] = j;
        }
    }
    for (i = 1; i < 64; ++i)
        if (nodes[i].type && !seen[i])
            return i;
    return 0;
}

static int metadata(int log, int write)
{
    word i;
    if (!disk(log ? LOG_BITMAP : 1, bitmap, write))
        return 0;
    for (i = 0; i < 4; ++i)
        if (!disk((log ? LOG_INODES : HOME_INODES) + i, nodes + 16 * i, write))
            return 0;
    return 1;
}

static int consistent(int deep)
{
    return !bad_inode(deep) && same_bytes(bitmap, used, SECTOR);
}

static word metadata_sum(void)
{
    return checksum(checksum(0, bitmap, SECTOR), (byte *)nodes, sizeof nodes);
}

static int install(void)
{
    if (!metadata(0, 1))
        return 0;
    clear(header, sizeof header);
    return disk(COMMIT_BLOCK, header, 1);
}

static int pending_journal(void)
{
    word i;
    for (i = 0; i < SECTOR / sizeof(word); ++i)
        if (header[i])
            return 1;
    return 0;
}

int fsck(void)
{
    return disk(COMMIT_BLOCK, header, 0) && !pending_journal() && metadata(0, 0) &&
           consistent(1);
}

/* Both boot paths must agree on which transactions are safe to replay. */
static int valid_journal(void)
{
    return journal_record(header) && metadata(1, 0) && metadata_sum() == header[1] &&
           consistent(1);
}

int writable_mount(int recovery)
{
    writable = 0;
    if (!disk(COMMIT_BLOCK, header, 0))
        return 0;
    if (pending_journal()) {
        if (recovery) {
            print("Journal pending. Disk unchanged.\n");
            return 0;
        }
        if (!valid_journal() || !install()) {
            print("Journal error\n");
            return 0;
        }
        print("Replayed cupid-fs journal\n");
    }
    if (!recovery && metadata(0, 0) && consistent(0))
        writable = 1;
    return writable;
}

static word next_block;
static word reserved_until;

static word allocate(void)
{
    while (next_block < BLOCKS) {
        word n = next_block++;
        if (claim(n))
            return n;
    }
    return 0;
}

static int write_file(Node *dest, const Save *input)
{
    const Node *src = input->source;
    byte data[SECTOR];
    word indirect[256], i, n, block;
    dword left;
    Node old;
    int reuse = input->fill && !input->create_only && dest->type == FILE_NODE;
    int table_changed = 0;
    old = *dest;
    clear(dest, sizeof *dest);
    if (reuse && old.indirect) {
        if (!disk(old.indirect, indirect, 0))
            return 0;
    } else
        clear(indirect, sizeof indirect);
    dest->type = FILE_NODE;
    dest->links = 1;
    if (input->fill)
        dest->size = input->size;
    else if (src)
        dest->size = src->size;
    else
        return 0;
    if (dest->size > MAX_BLOCKS * 512UL)
        return 0;
    left = dest->size;
    for (i = 0; left; ++i) {
        int same = 0;
        n = left > SECTOR ? SECTOR : (word)left;
        if (src && !read_block(src, i, data))
            return 0;
        if (input->fill) {
            int result;
            if (n < SECTOR)
                clear(data, SECTOR);
            result = input->fill(i, data, n);
            if (!result)
                return 0;
            same = reuse && result == UNCHANGED && (dword)i * SECTOR + n <= old.size;
        }
        dest->sum = checksum(dest->sum, data, n);
        /* The old bitmap stays reserved until the journal commits.
           Save As always needs its own blocks. */
        if (same)
            block = i < DIRECT ? old.direct[i] : indirect[i - DIRECT];
        else {
            block = allocate();
            if (!block || !disk(block, data, 1))
                return 0;
            if (i >= DIRECT)
                table_changed = 1;
        }
        if (i < DIRECT)
            dest->direct[i] = block;
        else
            indirect[i - DIRECT] = block;
        left -= n;
    }
    if (i > DIRECT) {
        if (!table_changed && i == chunks(old.size))
            dest->indirect = old.indirect;
        else {
            clear(indirect + (i - DIRECT), (MAX_BLOCKS - i) * sizeof(word));
            dest->indirect = allocate();
            if (!dest->indirect || !disk(dest->indirect, indirect, 1))
                return 0;
        }
    }
    return !src || dest->sum == src->sum;
}

#define NEW_ONLY 1
#define ALLOW_BOOT 2
#define PROBE 4

static word file_slot(char *path, word flags)
{
    Entry entries[16];
    Node parent;
    word dir, i, slot = 16, ino = 0, block;
    char *name = path, *p;
    for (p = path; *p; ++p)
        if (*p == '/')
            name = p + 1;
    if (!*name || name == path + 1)
        return 0;
    name[-1] = 0;
    dir = !(flags & ALLOW_BOOT) && equal(path, "/boot") ? 0 : lookup(path, &parent);
    name[-1] = '/';
    if (!dir || parent.type != DIR_NODE || !read_block(&parent, 0, entries))
        return 0;
    for (i = 0; i < 16; ++i) {
        if (!entries[i].ino)
            slot = i;
        else if (equal(entries[i].name, name)) {
            ino = entries[i].ino;
            if ((flags & NEW_ONLY) || nodes[ino].type != FILE_NODE)
                return 0;
            break;
        }
    }
    if (!ino) {
        for (ino = 1; ino < 64 && nodes[ino].type; ++ino)
            ;
        if (slot == 16 || ino == 64)
            return 0;
        if (flags & PROBE)
            return ino;
        entries[slot].ino = ino;
        for (i = 0; name[i]; ++i)
            entries[slot].name[i] = name[i];
        entries[slot].name[i] = 0;
        block = allocate();
        if (!block || !disk(block, entries, 1))
            return 0;
        nodes[dir].direct[0] = block;
        nodes[dir].sum = checksum(0, (byte *)entries, SECTOR);
    }
    return ino;
}

static word replace(char *path, const Save *input)
{
    word ino = file_slot(path, input->create_only ? NEW_ONLY : 0);
    if (!ino)
        return 0;
    /* A complete draft can change owners in the same journal transaction
       that clears its old inode. Saving it needs no extra data sectors. */
    if (input->use_draft) {
        if (!active || !input->saved || nodes[draft_ino].size != input->size)
            return 0;
        nodes[ino] = nodes[draft_ino];
        return ino;
    }
    return write_file(&nodes[ino], input) ? ino : 0;
}

static int begin(void)
{
    next_block = reserved_until ? reserved_until : FIRST_DATA;
    return writable && metadata(0, 0) && consistent(0);
}

/* A null result means the journal and home sectors both reached the disk. */
static const char *commit(void)
{
    if (bad_inode(1))
        return "Cannot save. Original unchanged.";
    memcpy(bitmap, used, sizeof bitmap);
    clear(header, sizeof header);
    header[0] = COMMIT_MAGIC;
    header[1] = metadata_sum();
    header[2] = ~header[1];
    if (!metadata(1, 1) || !disk(COMMIT_BLOCK, header, 1) || !install()) {
        writable = 0;
        return "Disk error. Reboot to check the journal.";
    }
    return 0;
}

static void empty(Node *node)
{
    clear(node, sizeof *node);
    node->type = FILE_NODE;
    node->links = 1;
}

#ifdef RESCUE
static int offline_ready(void)
{
    next_block = FIRST_DATA;
    return disk(COMMIT_BLOCK, header, 0) && !pending_journal() && metadata(0, 0) &&
           consistent(0);
}

static int boot_file(const Node *node)
{
    return node->type == FILE_NODE && node->size && node->size <= KERNEL_LIMIT;
}

static int room_for(word size, int directory)
{
    word i, spare = 0, needed = chunks(size);
    if (needed > DIRECT)
        ++needed;
    needed += directory;
    for (i = FIRST_DATA; i < BLOCKS && spare < needed; ++i)
        if (!(used[i >> 3] & (1 << (i & 7))))
            ++spare;
    return spare == needed;
}

static int write_kernel(word ino, FillBlock fill, word size, word sum)
{
    Save input;
    clear(&input, sizeof input);
    input.fill = fill;
    input.size = size;
    input.create_only = 1;
    return write_file(&nodes[ino], &input) && nodes[ino].sum == sum;
}

/* Replace only the existing boot file. Keep its old blocks allocated
   until the journal publishes the replacement and the new bitmap. */
const char *restore_kernel(FillBlock fill, word size, word sum)
{
    Node original;
    word ino, i;
    const char *error;
    if (!offline_ready())
        return "Check the disk with fsck first.";
    ino = lookup(KERNEL_PATH, &original);
    if (!ino || !boot_file(&original) || original.size != size || original.sum != sum)
        return "Backup does not match /boot/kernel.";
    if (verify_file(&original))
        return "Kernel already intact.";
    for (i = 1; i < 64; ++i)
        if (i != ino && nodes[i].type == FILE_NODE && !verify_file(&nodes[i]))
            return "Another file failed verification. Disk unchanged.";
    if (!room_for(size, 0))
        return "Insufficient space for a second kernel.";
    if (!write_kernel(ino, fill, size, sum))
        return "Backup copy failed. Original unchanged.";
    error = commit();
    if (error)
        return error;
    if (!fsck() || lookup(KERNEL_PATH, &original) != ino || original.size != size ||
        original.sum != sum)
        return "Cannot verify restored kernel.";
    return "Kernel restored. Eject the floppy and reboot.";
}

/* An exact match lets an install retry keep its existing rollback copy. */
static int matches_kernel(const Node *node, FillBlock fill)
{
    byte old[SECTOR], incoming[SECTOR];
    word left = (word)node->size, i = 0, n;
    while (left) {
        n = left > SECTOR ? SECTOR : left;
        if (!read_block(node, i, old) || !fill(i, incoming, n))
            return -1;
        if (!same_bytes(old, incoming, n))
            return 0;
        left -= n;
        ++i;
    }
    return 1;
}

static const char *finish_boot_change(const char *message)
{
    const char *error = commit();
    if (error)
        return error;
    return fsck() ? message : "Cannot verify boot files. Run fsck.";
}

const char *install_kernel(FillBlock fill, word size, word sum)
{
    char path[] = PREVIOUS_KERNEL;
    Node original, old;
    word current, previous;
    int same;
    if (!offline_ready())
        return "Check the disk with fsck first.";
    current = lookup(KERNEL_PATH, &original);
    if (!current || !boot_file(&original) || !verify_file(&original))
        return "Working kernel required. Use restore or rollback.";
    if (original.size == size && original.sum == sum) {
        same = matches_kernel(&original, fill);
        if (same)
            return same > 0 ? "Kernel already installed." : "Cannot compare kernel copies.";
    }
    previous = lookup(path, &old);
    if (previous && old.type != FILE_NODE)
        return "Previous kernel path is occupied.";
    if (!room_for(size, !previous))
        return "Insufficient space for a second kernel.";
    previous = file_slot(path, ALLOW_BOOT);
    if (!previous || !write_kernel(current, fill, size, sum))
        return "Cannot stage kernel. Original unchanged.";
    /* Keep the current inode number for older loaders. The journal moves
       its original data blocks to kernel.old when it publishes the update. */
    nodes[previous] = original;
    return finish_boot_change("Kernel installed. Eject the floppy and reboot.");
}

const char *rollback_kernel(void)
{
    char path[] = KERNEL_PATH;
    Node old;
    word previous, current;
    if (!offline_ready())
        return "Check the disk with fsck first.";
    previous = lookup(PREVIOUS_KERNEL, &old);
    if (!previous || !boot_file(&old) || !verify_file(&old))
        return "No usable previous kernel.";
    current = file_slot(path, ALLOW_BOOT);
    if (!current)
        return "Cannot publish previous kernel.";
    nodes[current] = old;
    empty(&nodes[previous]);
    return finish_boot_change("Rolled back kernel. Eject the floppy and reboot.");
}

/* Only the floppy offers repair. Never guess which copy to use if the
   commit sector is damaged or two inodes claim the same block. */
void offline_check(int repair)
{
    int pending;
    word failed;
    if (!disk(COMMIT_BLOCK, header, 0)) {
        print("Cannot read journal\n");
        return;
    }
    pending = pending_journal();
    if (pending) {
        if (!valid_journal()) {
            print("Invalid journal. Disk unchanged.\n");
            return;
        }
        print("Verified journal pending. ");
    } else {
        if (!metadata(0, 0)) {
            print("Cannot read metadata\n");
            return;
        }
        failed = bad_inode(1);
        if (failed) {
            print("Check failed at inode ");
            number(failed);
            print(". Disk unchanged.\n");
            return;
        }
        if (same_bytes(bitmap, used, SECTOR)) {
            print("cupid-fs clean\n");
            return;
        }
        print("Allocation bitmap mismatch. ");
    }
    if (!repair) {
        print("Run repair to fix it.\n");
        return;
    }
    if (pending ? !install() : commit() != 0) {
        print("Repair failed. Run fsck again.\n");
        return;
    }
    if (!fsck()) {
        print("Cannot verify repair. Run fsck again.\n");
        return;
    }
    print(pending ? "Journal replayed.\n" : "Bitmap rebuilt.\n");
    print("cupid-fs clean\n");
}
#endif

static void forget(void)
{
    empty(&nodes[draft_ino]);
    empty(&nodes[record_ino]);
}

static const char *script_source;

void protect_script(const char *path)
{
    script_source = path;
}

static const char *check_target(const char *path)
{
    if (!writable)
        return "Read-only filesystem";
    if (equal(path, DRAFT_TEXT) || equal(path, DRAFT_INFO))
        return "Reserved for editor recovery";
    if (script_source && equal(path, script_source))
        return "Cannot replace the running script";
    return 0;
}

/* The command owns just one partial sector and a table of block numbers.
   A nested save starts above the last sector we took. Its journal must
   contain only published files, so never put our blocks in its bitmap. */
typedef struct {
    Node file;
    byte tail[SECTOR];
    int state; /* Negative on failure, zero for an unchanged append. */
    word index;
    char *path;
    word indirect[MAX_BLOCKS - DIRECT];
    int refresh;
} Output;

/* kernel/filesystem/output.asm uses the disk inode layout and the next two fields. */
typedef char output_layout[__builtin_offsetof(Node, size) == 4 &&
                                   __builtin_offsetof(Node, sum) == 26 &&
                                   __builtin_offsetof(Output, tail) == 32 &&
                                   __builtin_offsetof(Output, state) == 544 && MAX_BLOCKS == 264
                               ? 1
                               : -1];
Output pending_output;

static const char unchanged[] = "Cannot save. Original unchanged.";

const char *start_output(char *path, int append, int (*running)(const Node *))
{
    word ino, n;
    const char *error = check_target(path);
    if (error)
        return error;
    if (!begin() || !(ino = file_slot(path, PROBE)))
        return unchanged;
    if (running && running(&nodes[ino]))
        return "Cannot replace the running program.";
    clear(&pending_output, sizeof pending_output);
    empty(&pending_output.file);
    pending_output.state = 1;
    if (append && nodes[ino].type) {
        pending_output.file = nodes[ino];
        pending_output.index = (word)(pending_output.file.size >> 9);
        n = (word)pending_output.file.size & (SECTOR - 1);
        if (!verify_file(&pending_output.file) ||
            (pending_output.file.indirect &&
             !disk(pending_output.file.indirect, pending_output.indirect, 0)) ||
            (n && !read_block(&pending_output.file, pending_output.index, pending_output.tail)))
            return unchanged;
        pending_output.state = 0;
    }
    pending_output.path = path;
    return 0;
}

int stage_output(const byte *data)
{
    word block, index = pending_output.index++;
    if (pending_output.refresh && !begin())
        return 0;
    pending_output.refresh = 0;
    block = allocate();
    if (!block || !disk(block, (void *)data, 1))
        return 0;
    reserved_until = next_block;
    if (index < DIRECT)
        pending_output.file.direct[index] = block;
    else
        pending_output.indirect[index - DIRECT] = block;
    return 1;
}

static const char *publish(void)
{
    word ino, n = (word)pending_output.file.size & (SECTOR - 1);
    if (!pending_output.state)
        return 0;
    if (n) {
        clear(pending_output.tail + n, SECTOR - n);
        if (!stage_output(pending_output.tail))
            return unchanged;
    }
    if (pending_output.refresh && !begin())
        return unchanged;
    if (chunks(pending_output.file.size) > DIRECT) {
        pending_output.file.indirect = allocate();
        if (!pending_output.file.indirect ||
            !disk(pending_output.file.indirect, pending_output.indirect, 1))
            return unchanged;
    }
    ino = file_slot(pending_output.path, 0);
    if (!ino)
        return unchanged;
    nodes[ino] = pending_output.file;
    return commit();
}

const char *finish_output(int success)
{
    const char *error = pending_output.state < 0 ? unchanged : success ? publish() : 0;
    pending_output.path = 0;
    reserved_until = 0;
    return error;
}

const char *store(char *path, const Save *input)
{
    word ino;
    const char *error = check_target(path);
    if (error)
        return error;
    if (pending_output.path) {
        if (equal(path, pending_output.path))
            return "File in use for output";
        pending_output.refresh = 1;
    }
    if (!begin() || !(ino = replace(path, input)))
        return unchanged;
    /* Only the editor supplies a result inode. A shell write while the
       editor is suspended must leave the recovery copy intact. */
    if (input->saved && active)
        forget();
    error = commit();
    if (!error && input->saved) {
        *input->saved = nodes[ino];
        active = 0;
    }
    return error;
}

int load_draft(Draft *record, Node *text)
{
    Node info;
    draft_ino = lookup(DRAFT_TEXT, text);
    record_ino = lookup(DRAFT_INFO, &info);
    if (!draft_ino || !record_ino || text->type != FILE_NODE || info.type != FILE_NODE)
        return -1;
    if (!info.size && !text->size)
        return 0;
    if (info.size != sizeof *record || !read_block(&info, 0, header) ||
        checksum(0, (byte *)header, sizeof *record) != info.sum || !verify_file(text))
        return -1;
    memcpy(record, header, sizeof *record);
    if (record->version != 1 || record->fresh > 1 || record->cursor > text->size ||
        record->path[0] != '/' || record->path[LINE - 1])
        return -1;
    active = 1;
    return 1;
}

const char *write_draft(const Draft *record, const Save *input)
{
    Node *info = &nodes[record_ino];
    const char *error;
    if (!draft_ino || !record_ino || !begin() ||
        (input->use_draft ? !active : !write_file(&nodes[draft_ino], input)))
        return "Draft update failed. Latest edits in RAM.";
    empty(info);
    info->size = sizeof *record;
    info->sum = checksum(0, (const byte *)record, sizeof *record);
    clear(header, sizeof header);
    memcpy(header, record, sizeof *record);
    info->direct[0] = allocate();
    if (!info->direct[0] || !disk(info->direct[0], header, 1))
        return "Draft update failed. Latest edits in RAM.";
    error = commit();
    if (!error) {
        *input->saved = nodes[draft_ino];
        active = 1;
    }
    return error;
}

const char *discard_draft(void)
{
    const char *error;
    if (!active)
        return 0;
    if (!begin()) {
        writable = 0;
        return "Cannot clear recovery copy. Reboot to check disk.";
    }
    forget();
    error = commit();
    if (!error)
        active = 0;
    else
        writable = 0;
    return error;
}
