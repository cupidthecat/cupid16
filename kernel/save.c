#include "system.h"

/* The journal holds the bitmap and four inode sectors. A directory changes
   by switching its data block, so replay only writes fixed metadata sectors. */
static byte bitmap[SECTOR];
static Node nodes[64];
static word header[256];
static byte used[SECTOR];
static int writable;

static void clear(void *ptr, word count)
{
    byte *p = ptr;
    while (count--)
        *p++ = 0;
}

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

static int check_tree(int verify_data)
{
    word i, j, k, queue[64], next = 0, count = 1;
    byte seen[64];
    Entry entries[16];
    clear(seen, sizeof seen);
    clear(used, sizeof used);
    for (i = 0; i < FIRST_DATA; ++i)
        claim(i);
    if (nodes[0].type || nodes[ROOT].type != DIR_NODE)
        return 0;
    queue[0] = ROOT;
    seen[ROOT] = 1;
    while (next < count) {
        Node *node = &nodes[queue[next++]];
        if (!check_blocks(node))
            return 0;
        if (node->type == FILE_NODE) {
            if (verify_data) {
                dword left = node->size;
                word sum = 0;
                for (i = 0; left; ++i) {
                    word n = left > SECTOR ? SECTOR : (word)left;
                    if (!read_block(node, i, entries))
                        return 0;
                    sum = checksum(sum, (byte *)entries, n);
                    left -= n;
                }
                if (sum != node->sum)
                    return 0;
            }
            continue;
        }
        if (node->type != DIR_NODE || node->size != SECTOR ||
            !read_block(node, 0, entries) ||
            checksum(0, (byte *)entries, SECTOR) != node->sum)
            return 0;
        for (i = 0; i < 16; ++i) {
            char *name = entries[i].name;
            j = entries[i].ino;
            if (!j)
                continue;
            if (j >= 64 || seen[j] || !name[0] || name[NAME_SIZE - 1] ||
                equal(name, ".") || equal(name, ".."))
                return 0;
            for (k = 0; name[k]; ++k)
                if (name[k] == '/')
                    return 0;
            for (k = 0; k < i; ++k)
                if (entries[k].ino && equal(name, entries[k].name))
                    return 0;
            seen[j] = 1;
            queue[count++] = j;
        }
    }
    for (i = 1; i < 64; ++i)
        if (nodes[i].type && !seen[i])
            return 0;
    return 1;
}

static int metadata(int log, int write)
{
    word i;
    if (!disk(log ? 7 : 1, bitmap, write))
        return 0;
    for (i = 0; i < 4; ++i)
        if (!disk((log ? 8 : 3) + i, nodes + 16 * i, write))
            return 0;
    return 1;
}

static int consistent(int deep)
{
    word i;
    if (!check_tree(deep))
        return 0;
    for (i = 0; i < SECTOR; ++i)
        if (bitmap[i] != used[i])
            return 0;
    return 1;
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
    return disk(2, header, 1);
}

static int pending(void)
{
    word i;
    for (i = 0; i < 256; ++i)
        if (header[i])
            return 1;
    return 0;
}

int fsck(void)
{
    return disk(2, header, 0) && !pending() && metadata(0, 0) && consistent(1);
}

int writable_mount(int recovery)
{
    writable = 0;
    if (!disk(2, header, 0))
        return 0;
    if (pending()) {
        if (recovery) {
            print("Journal pending. Disk unchanged.\n");
            return 0;
        }
        if (header[0] != 0xc016 || header[2] != (word)~header[1] ||
            !metadata(1, 0) || metadata_sum() != header[1] ||
            !consistent(1) || !install()) {
            print("Journal error\n");
            return 0;
        }
        print("Replayed cupid-fs journal\n");
    }
    if (!recovery && metadata(0, 0) && consistent(0))
        writable = 1;
    return writable;
}

static word allocate(void)
{
    word n;
    for (n = FIRST_DATA; n < BLOCKS; ++n)
        if (claim(n))
            return n;
    return 0;
}

static int write_file(Node *dest, const Node *src, const char *text)
{
    byte data[SECTOR];
    word indirect[256], i, n, block;
    dword left;
    clear(dest, sizeof *dest);
    clear(indirect, sizeof indirect);
    dest->type = FILE_NODE;
    dest->links = 1;
    if (src)
        dest->size = src->size;
    else {
        clear(data, sizeof data);
        n = 0;
        while (*text && n < SECTOR - 1)
            data[n++] = *text++;
        if (*text)
            return 0;
        data[n++] = '\n';
        dest->size = n;
    }
    left = dest->size;
    for (i = 0; left; ++i) {
        n = left > SECTOR ? SECTOR : (word)left;
        if (src && !read_block(src, i, data))
            return 0;
        dest->sum = checksum(dest->sum, data, n);
        block = allocate();
        if (!block || !disk(block, data, 1))
            return 0;
        if (i < DIRECT)
            dest->direct[i] = block;
        else
            indirect[i - DIRECT] = block;
        left -= n;
    }
    if (i > DIRECT) {
        dest->indirect = allocate();
        if (!dest->indirect || !disk(dest->indirect, indirect, 1))
            return 0;
    }
    return !src || dest->sum == src->sum;
}

static int replace(char *path, const Node *src, const char *text)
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
    if (equal(path, "/boot"))
        return 0;
    dir = lookup(path, &parent);
    if (!dir || parent.type != DIR_NODE || !read_block(&parent, 0, entries))
        return 0;
    for (i = 0; i < 16; ++i) {
        if (!entries[i].ino)
            slot = i;
        else if (equal(entries[i].name, name)) {
            ino = entries[i].ino;
            if (nodes[ino].type != FILE_NODE)
                return 0;
            break;
        }
    }
    if (!ino) {
        for (ino = 1; ino < 64 && nodes[ino].type; ++ino)
            ;
        if (slot == 16 || ino == 64)
            return 0;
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
    return write_file(&nodes[ino], src, text);
}

void save(char *path, const Node *src, const char *text)
{
    word i;
    if (!writable) {
        print("Read-only filesystem\n");
        return;
    }
    if (!metadata(0, 0) || !consistent(0) || !replace(path, src, text) ||
        !check_tree(1)) {
        print("Cannot save. Original unchanged.\n");
        return;
    }
    for (i = 0; i < SECTOR; ++i)
        bitmap[i] = used[i];
    clear(header, sizeof header);
    header[0] = 0xc016;
    header[1] = metadata_sum();
    header[2] = ~header[1];
    if (!metadata(1, 1) || !disk(2, header, 1) || !install()) {
        writable = 0;
        print("Disk error. Reboot to check the journal.\n");
    }
}
