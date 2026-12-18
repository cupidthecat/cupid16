/** @file Single-sector BIOS I/O and read access to cupid-fs. */
#include "system.h"

static word base, device, heads, track;
static union {
    byte raw[SECTOR];
    Node nodes[16];
    Entry entries[16];
    word ptrs[256];
} scratch;

void print(const char *s)
{
    while (*s) {
        if (*s == '\n')
            putch('\r');
        putch(*s++);
    }
}

int equal(const char *a, const char *b)
{
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

int disk(word block, void *buf, int write)
{
    word lba, row, cyl, dx, cx;
    if (block >= BLOCKS || !track)
        return 0;
    lba = base + block;
    row = lba / track;
    cyl = row / heads;
    if (cyl >= 1024)
        return 0;
    dx = ((row % heads) << 8) | device;
    cx = (cyl << 8) | ((cyl >> 2) & 192) | (lba % track + 1);
    return transfer(dx, cx, buf, write ? 0x301 : 0x201);
}

int mount(word drive, word start, word count)
{
    word geo = geometry(drive);
    if (!geo || start < 16 || start > 65535U - count || count != BLOCKS)
        return 0;
    base = start;
    device = drive;
    heads = (geo >> 8) + 1;
    track = geo & 63;
    return disk(0, &scratch, 0) && scratch.raw[7] == 0 &&
           equal((char *)scratch.raw, "CUPIDFS") && scratch.ptrs[4] == 1 &&
           scratch.ptrs[5] == BLOCKS && scratch.ptrs[6] == ROOT;
}

int journal_record(const word *record)
{
    word i;
    if (record[0] != COMMIT_MAGIC || record[2] != (word)~record[1])
        return 0;
    for (i = 3; i < SECTOR / sizeof(word); ++i)
        if (record[i])
            return 0;
    return 1;
}

static int table_inode(word table, word ino, Node *node)
{
    if (!ino || ino >= 64 || !disk(table + ino / 16, &scratch, 0))
        return 0;
    *node = scratch.nodes[ino % 16];
    if (node->type == DIR_NODE)
        return node->size == SECTOR;
    return node->type == FILE_NODE && node->size <= MAX_BLOCKS * 512UL;
}

int inode(word ino, Node *node)
{
    return table_inode(HOME_INODES, ino, node);
}

int read_block(const Node *node, word index, void *buf)
{
    word block;
    if (index >= MAX_BLOCKS || (dword)index * SECTOR >= node->size)
        return 0;
    if (index < DIRECT)
        block = node->direct[index];
    else {
        if (node->indirect < FIRST_DATA || !disk(node->indirect, &scratch, 0))
            return 0;
        block = scratch.ptrs[index - DIRECT];
    }
    return block >= FIRST_DATA && disk(block, buf, 0);
}

word lookup_table(word table, const char *path, Node *node)
{
    char name[NAME_SIZE];
    word ino = ROOT, i;
    if (*path != '/' || !table_inode(table, ino, node) || node->type != DIR_NODE)
        return 0;
    ++path;
    while (*path) {
        if (node->type != DIR_NODE || !read_block(node, 0, &scratch))
            return 0;
        i = 0;
        while (*path && *path != '/') {
            if (i == NAME_SIZE - 1)
                return 0;
            name[i++] = *path++;
        }
        name[i] = 0;
        for (i = 0; i < 16; ++i) {
            Entry *e = &scratch.entries[i];
            if (e->ino && !e->name[NAME_SIZE - 1] && equal(name, e->name))
                break;
        }
        if (i == 16)
            return 0;
        ino = scratch.entries[i].ino;
        if (!table_inode(table, ino, node))
            return 0;
        if (*path)
            ++path;
    }
    return ino;
}

word lookup(const char *path, Node *node)
{
    return lookup_table(HOME_INODES, path, node);
}
