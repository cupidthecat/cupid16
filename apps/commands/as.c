/** @file Two-pass 286 assembler for small standalone Cupid16 programs. */
#include "native.h"

typedef unsigned char byte;
typedef unsigned word;

word native(word op, word handle, word count, word offset);

#define LINE 128
#define SYMBOLS 96
#define NAME 24

static struct {
    Program header;
    byte code[16384];
} result;

static struct {
    char name[NAME];
    word address;
} symbols[SYMBOLS];

static word nsym, pc, pass, line;
static word channel = 2;
static char *cursor;
static const char *error;

static word length(const char *s)
{
    word n = 0;
    while (s[n])
        ++n;
    return n;
}

static void print(const char *s)
{
    native(WRITE, channel, length(s), (word)s);
}

static void number(word n)
{
    char digits[6], *p = digits + 5;
    *p = 0;
    do {
        *--p = '0' + n % 10;
        n /= 10;
    } while (n);
    print(p);
}

static int equal(const char *a, const char *b)
{
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

static void fail(const char *why)
{
    if (!error)
        error = why;
}

static void spaces(void)
{
    while (*cursor == ' ' || *cursor == '\t')
        ++cursor;
}

static int take(char c)
{
    spaces();
    if (*cursor != c)
        return 0;
    ++cursor;
    return 1;
}

static int digit(char c)
{
    return c >= '0' && c <= '9';
}

static void identifier(char *name)
{
    word n = 0;
    spaces();
    while ((*cursor >= 'a' && *cursor <= 'z') || (*cursor >= 'A' && *cursor <= 'Z') ||
           *cursor == '_' || (n && digit(*cursor))) {
        if (n == NAME - 1) {
            fail("Name too long");
            break;
        }
        name[n++] = *cursor++;
    }
    name[n] = 0;
    if (!n)
        fail("Expected a name");
}

static word symbol(const char *name, int define)
{
    word i;
    for (i = 0; i < nsym; ++i) {
        if (equal(name, symbols[i].name)) {
            if (define && pass == 1)
                fail("Duplicate label");
            return symbols[i].address;
        }
    }
    if (pass == 2)
        fail("Unknown label");
    else if (define) {
        if (nsym == SYMBOLS)
            fail("Too many labels");
        else {
            for (i = 0; name[i]; ++i)
                symbols[nsym].name[i] = name[i];
            symbols[nsym++].address = pc + ORIGIN;
        }
    }
    return 0;
}

static word value(void)
{
    word x = 0, base = 10, d;
    char name[NAME];
    spaces();
    if (!digit(*cursor)) {
        identifier(name);
        return symbol(name, 0);
    }
    if (cursor[0] == '0' && cursor[1] == 'x') {
        base = 16;
        cursor += 2;
    }
    for (;;) {
        if (digit(*cursor))
            d = *cursor - '0';
        else if (base == 16 && *cursor >= 'a' && *cursor <= 'f')
            d = *cursor - 'a' + 10;
        else {
            fail("Expected a number");
            break;
        }
        if (x > (65535U - d) / base)
            fail("Number exceeds 65535");
        x = x * base + d;
        ++cursor;
        if (!digit(*cursor) && !(base == 16 && *cursor >= 'a' && *cursor <= 'f'))
            break;
    }
    return x;
}

static void emit(word v)
{
    if (pc == sizeof result.code)
        fail("Program exceeds 16384 bytes");
    else
        result.code[pc++] = (byte)v;
}

static void emit_word(word v)
{
    emit(v);
    emit(v >> 8);
}

static void data(int wide)
{
    word v;
    do {
        if (!wide && take('"')) {
            while (*cursor && *cursor != '"')
                emit(*cursor++);
            if (!take('"'))
                fail("Missing closing quote");
        } else {
            v = value();
            if (wide)
                emit_word(v);
            else if (v > 255)
                fail("Byte exceeds 255");
            else
                emit(v);
        }
    } while (!error && take(','));
}

static int reg(const char *name)
{
    static const char names[][3] = {"ax", "cx", "dx", "bx", "sp", "bp", "si", "di"};
    int i;
    for (i = 0; i < 8; ++i)
        if (equal(name, names[i]))
            return i;
    return -1;
}

static int get_reg(void)
{
    char name[NAME];
    int r;
    identifier(name);
    r = reg(name);
    if (r < 0) {
        fail("Expected a word register");
        return 0;
    }
    return r;
}

/* Keep instruction widths the same on both passes, even for small constants. */
static void binary(word op)
{
    char name[NAME], *start;
    int r, src;
    word address;
    if (op == 0x89 && take('[')) {
        address = value();
        if (!take(']') || !take(','))
            fail("Expected ],");
        r = get_reg();
        emit(op);
        emit(6 + r * 8);
        emit_word(address);
        return;
    }
    r = get_reg();
    if (!take(','))
        fail("Expected comma");
    if (op == 0x89 && take('[')) {
        emit(0x8b);
        emit(6 + r * 8);
        emit_word(value());
        if (!take(']'))
            fail("Missing ]");
        return;
    }
    spaces();
    if (!digit(*cursor)) {
        start = cursor;
        identifier(name);
        src = reg(name);
        if (src >= 0) {
            emit(op);
            emit(0xc0 + src * 8 + r);
            return;
        }
        cursor = start;
    }
    if (op == 0x89)
        emit(0xb8 + r);
    else {
        emit(0x81);
        emit(0xc0 + (op & 0x38) + r);
    }
    emit_word(value());
}

static void branch(word op)
{
    char name[NAME];
    word dest;
    int delta;
    identifier(name);
    if (op == 0xe8 && equal(name, "far")) {
        if (!take('[') || value() || !take(']'))
            fail("Use call far [0]");
        emit_word(0x1eff);
        emit_word(0);
        return;
    }
    dest = symbol(name, 0);
    emit(op);
    if (op == 0xe9 || op == 0xe8)
        emit_word(dest - ORIGIN - pc - 2);
    else {
        delta = (int)dest - ORIGIN - (int)pc - 1;
        if (pass == 2 && (delta < -128 || delta > 127))
            fail("Short branch out of range");
        emit(delta);
    }
}

enum { SIMPLE, SINGLE, TWO, BRANCH, DATA };

static const struct {
    char name[6];
    byte kind, opcode;
} table[] = {{"retf", SIMPLE, 0xcb},  {"ret", SIMPLE, 0xc3},   {"nop", SIMPLE, 0x90},
             {"lodsb", SIMPLE, 0xac}, {"stosb", SIMPLE, 0xaa}, {"cld", SIMPLE, 0xfc},
             {"inc", SINGLE, 0x40},   {"dec", SINGLE, 0x48},   {"push", SINGLE, 0x50},
             {"pop", SINGLE, 0x58},   {"mov", TWO, 0x89},      {"add", TWO, 0x01},
             {"sub", TWO, 0x29},      {"cmp", TWO, 0x39},      {"xor", TWO, 0x31},
             {"and", TWO, 0x21},      {"or", TWO, 0x09},       {"call", BRANCH, 0xe8},
             {"jmp", BRANCH, 0xe9},   {"loop", BRANCH, 0xe2},  {"je", BRANCH, 0x74},
             {"jne", BRANCH, 0x75},   {"jz", BRANCH, 0x74},    {"jnz", BRANCH, 0x75},
             {"jb", BRANCH, 0x72},    {"ja", BRANCH, 0x77},    {"db", DATA, 0},
             {"dw", DATA, 1}};

static int end(void)
{
    spaces();
    return !*cursor || *cursor == ';';
}

static void assemble(char *text)
{
    char name[NAME];
    word i, op;
    cursor = text;
    if (end())
        return;
    identifier(name);
    if (take(':')) {
        if (reg(name) >= 0)
            fail("Register used as label");
        symbol(name, 1);
        if (end())
            return;
        identifier(name);
    }
    for (i = 0; i < sizeof table / sizeof table[0]; ++i) {
        if (!equal(name, table[i].name))
            continue;
        op = table[i].opcode;
        switch (table[i].kind) {
        case SIMPLE:
            emit(op);
            break;
        case SINGLE:
            emit(op + get_reg());
            break;
        case TWO:
            binary(op);
            break;
        case BRANCH:
            branch(op);
            break;
        case DATA:
            data(op);
            break;
        }
        if (!end())
            fail("Extra text");
        return;
    }
    fail("Unknown instruction");
}

/* Only one disk sector and one source line stay in memory between reads. */
static void scan(word fd)
{
    static char buf[512], text[LINE];
    word n, i, used = 0;
    pc = 0;
    line = 1;
    while ((n = native(READ, fd, sizeof buf, (word)buf)) != 0) {
        if (n == ERROR) {
            fail("Read failed");
            return;
        }
        for (i = 0; i < n; ++i) {
            if (buf[i] == '\n') {
                text[used] = 0;
                assemble(text);
                if (error)
                    return;
                used = 0;
                if (line == 65535U) {
                    fail("Too many lines");
                    return;
                }
                ++line;
            } else if (buf[i] != '\r') {
                if (!buf[i] || used == LINE - 1) {
                    fail("Binary or long line");
                    return;
                }
                text[used++] = buf[i];
            }
        }
    }
    if (used) {
        text[used] = 0;
        assemble(text);
    }
    if (!pc)
        fail("Empty program");
}

static int previous_program(const char *path)
{
    Program p;
    word fd = native(OPEN, 0, 0, (word)path);
    word n;
    if (fd == ERROR)
        return 0;
    n = native(READ, fd, sizeof p, (word)&p);
    native(CLOSE, fd, 0, 0);
    return n == sizeof p && p.magic[0] == 'C' && p.magic[1] == '1' && p.magic[2] == '6' &&
           p.magic[3] == 'X' && p.version == 1;
}

int main(char *args)
{
    word fd, n, op = CREATE;
    char *dest;
    if (args[0] == '-' && args[1] == 'f' && args[2] == ' ') {
        op = REPLACE;
        args += 3;
        while (*args == ' ')
            ++args;
    }
    dest = args;
    while (*dest && *dest != ' ')
        ++dest;
    if (*dest)
        *dest++ = 0;
    while (*dest == ' ')
        ++dest;
    n = length(dest);
    if (!*args || n < 5 || !equal(dest + n - 4, ".c16")) {
        print("Usage: as source.asm new.c16 or as -f source.asm existing.c16\n");
        return 1;
    }
    fd = native(OPEN, 0, 0, (word)args);
    if (fd == ERROR) {
        print("Cannot read source\n");
        return 1;
    }
    for (pass = 1; pass <= 2; ++pass) {
        if (pass == 2 && native(SEEK, fd, 0, 0))
            fail("Cannot rewind source");
        if (!error)
            scan(fd);
        if (error) {
            print(args);
            print(" line ");
            number(line);
            print("  ");
            print(error);
            print("\n");
            return 1;
        }
    }
    if (op == REPLACE && !previous_program(dest)) {
        print("Use -f only with an existing Cupid16 program.\n");
        return 1;
    }
    result.header.magic[0] = 'C';
    result.header.magic[1] = '1';
    result.header.magic[2] = '6';
    result.header.magic[3] = 'X';
    result.header.version = 1;
    result.header.code = pc;
    result.header.stack = 2048;
    result.header.entry = ORIGIN;
    if (native(op, (word)dest, sizeof(Program) + pc, (word)&result)) {
        print(op == CREATE ? "Cannot create program. Choose a new name and check disk space.\n"
                           : "Cannot replace program. Check open files and disk space.\n");
        return 1;
    }
    native(CLOSE, fd, 0, 0);
    channel = 1;
    print(op == CREATE ? "Created " : "Updated ");
    print(dest);
    print("\n");
    return 0;
}
