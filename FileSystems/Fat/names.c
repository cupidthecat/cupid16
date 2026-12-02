/**
 * @file names.c
 * @brief Convert between UTF-8, VFAT long names and DOS short aliases.
 */
#include "fat_internal.h"

/** @brief Offsets of the little-endian UTF-16 units in a VFAT record. */
static const uint8_t unit_offsets[FAT_NAME_RECORD_UNITS] = {1,  3,  5,  7,  9,  14, 16,
                                                            18, 20, 22, 24, 28, 30};

/** @brief Unicode code points for the upper half of DOS code page 437. */
static const uint16_t cp437[128] = {
    0x00c7, 0x00fc, 0x00e9, 0x00e2, 0x00e4, 0x00e0, 0x00e5, 0x00e7, 0x00ea, 0x00eb, 0x00e8, 0x00ef,
    0x00ee, 0x00ec, 0x00c4, 0x00c5, 0x00c9, 0x00e6, 0x00c6, 0x00f4, 0x00f6, 0x00f2, 0x00fb, 0x00f9,
    0x00ff, 0x00d6, 0x00dc, 0x00a2, 0x00a3, 0x00a5, 0x20a7, 0x0192, 0x00e1, 0x00ed, 0x00f3, 0x00fa,
    0x00f1, 0x00d1, 0x00aa, 0x00ba, 0x00bf, 0x2310, 0x00ac, 0x00bd, 0x00bc, 0x00a1, 0x00ab, 0x00bb,
    0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557,
    0x255d, 0x255c, 0x255b, 0x2510, 0x2514, 0x2534, 0x252c, 0x251c, 0x2500, 0x253c, 0x255e, 0x255f,
    0x255a, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256c, 0x2567, 0x2568, 0x2564, 0x2565, 0x2559,
    0x2558, 0x2552, 0x2553, 0x256b, 0x256a, 0x2518, 0x250c, 0x2588, 0x2584, 0x258c, 0x2590, 0x2580,
    0x03b1, 0x00df, 0x0393, 0x03c0, 0x03a3, 0x03c3, 0x00b5, 0x03c4, 0x03a6, 0x0398, 0x03a9, 0x03b4,
    0x221e, 0x03c6, 0x03b5, 0x2229, 0x2261, 0x00b1, 0x2265, 0x2264, 0x2320, 0x2321, 0x00f7, 0x2248,
    0x00b0, 0x2219, 0x00b7, 0x221a, 0x207f, 0x00b2, 0x25a0, 0x00a0,
};

void fat_collect_name(struct fat_long_name *name, const uint8_t *raw) {
    uint8_t ordinal = raw[0] & 0x1fu;
    uint16_t start;

    if (!ordinal || ordinal > 20u || (raw[0] & 0xa0u) || raw[12] || raw[26] || raw[27]) {
        name->count = 0;
        return;
    }
    if (raw[0] & 0x40u) {
        name->count = ordinal * FAT_NAME_RECORD_UNITS;
        name->expected = ordinal;
        name->checksum = raw[13];
    }
    if (!name->count || name->expected != ordinal || name->checksum != raw[13]) {
        name->count = 0;
        return;
    }
    start = (ordinal - 1u) * FAT_NAME_RECORD_UNITS;
    for (unsigned i = 0; i < FAT_NAME_RECORD_UNITS; ++i) {
        const uint8_t *unit = raw + unit_offsets[i];
        name->units[start + i] = (uint16_t)unit[0] | (uint16_t)unit[1] << 8;
    }
    --name->expected;
}

/**
 * @brief Compute the eight-bit checksum that binds a VFAT name to its short record.
 *
 * @param[in] raw Record starting with the 11-byte packed short name.
 * @return The checksum stored in the preceding long-name records.
 */
static uint8_t short_checksum(const uint8_t *raw) {
    uint8_t checksum = 0;
    for (unsigned i = 0; i < 11u; ++i) {
        checksum = (uint8_t)((checksum >> 1) | (checksum << 7));
        checksum += raw[i];
    }
    return checksum;
}

/**
 * @brief Check whether a code point may appear in a VFAT filename.
 *
 * @param[in] point A decoded code point.
 * @return Nonzero if it is printable and is neither a separator nor a DOS wildcard.
 */
static int name_character(uint32_t point) {
    const char *invalid = "\"*/:<>?\\|";

    if (point < ' ' || point == 0x7fu || point == 0xfffeu || point == 0xffffu)
        return 0;
    while (*invalid) {
        if (point == (uint8_t)*invalid++)
            return 0;
    }
    return 1;
}

unsigned fat_encode_long_name(const char *path, uint16_t *units) {
    static const uint32_t minimum[] = {0, 0x80u, 0x800u, 0x10000ul};
    unsigned count = 0;
    while (*path) {
        uint32_t point = (uint8_t)*path++;
        unsigned trailing = 0;
        if (point >= 0xf0u && point <= 0xf4u) {
            point &= 7u;
            trailing = 3;
        } else if (point >= 0xe0u && point <= 0xefu) {
            point &= 0xfu;
            trailing = 2;
        } else if (point >= 0xc2u && point <= 0xdfu) {
            point &= 0x1fu;
            trailing = 1;
        } else if (point >= 0x80u) {
            return 0;
        }
        unsigned width = trailing;
        while (trailing--) {
            uint8_t byte = (uint8_t)*path++;
            if ((byte & 0xc0u) != 0x80u)
                return 0;
            point = (point << 6) | (byte & 0x3fu);
        }
        if (point < minimum[width] || point > 0x10fffful || !name_character(point) ||
            (point >= 0xd800u && point <= 0xdfffu) || count == FAT_LONG_NAME_UNITS)
            return 0;
        if (point > 0xffffu) {
            if (count + 1u == FAT_LONG_NAME_UNITS)
                return 0;
            point -= 0x10000ul;
            units[count++] = 0xd800u | (uint16_t)(point >> 10);
            point = 0xdc00u | ((uint16_t)point & 0x3ffu);
        }
        units[count++] = (uint16_t)point;
    }
    return count && units[count - 1u] != '.' && units[count - 1u] != ' ' ? count : 0;
}

void fat_write_name_record(uint8_t *raw, const uint16_t *units, unsigned count, unsigned ordinal,
                           const uint8_t *short_record) {
    unsigned position = (ordinal - 1u) * FAT_NAME_RECORD_UNITS;
    raw[0] = ordinal;
    if (position + FAT_NAME_RECORD_UNITS >= count)
        raw[0] |= 0x40u;
    raw[11] = 0x0fu;
    raw[12] = 0;
    raw[13] = short_checksum(short_record);
    raw[26] = raw[27] = 0;
    for (unsigned i = 0; i < FAT_NAME_RECORD_UNITS; ++i, ++position) {
        uint16_t unit = position < count ? units[position] : position == count ? 0 : 0xffffu;
        raw[unit_offsets[i]] = (uint8_t)unit;
        raw[unit_offsets[i] + 1u] = (uint8_t)(unit >> 8);
    }
}

/**
 * @brief Emit a code point as one to four UTF-8 bytes.
 *
 * @param[out] out Destination with room for the encoded point.
 * @param[in] point Unicode scalar value.
 * @return The next byte in the output buffer.
 */
static char *emit_utf8(char *out, uint32_t point) {
    if (point < 0x80u) {
        *out++ = (char)point;
        return out;
    }
    if (point >= 0x10000ul) {
        *out++ = (char)(0xf0u | (uint16_t)(point >> 18));
        *out++ = (char)(0x80u | ((uint16_t)(point >> 12) & 0x3fu));
    } else if (point >= 0x800u) {
        *out++ = (char)(0xe0u | (uint16_t)(point >> 12));
    } else {
        *out++ = (char)(0xc0u | (uint16_t)(point >> 6));
    }
    if (point >= 0x800u)
        *out++ = (char)(0x80u | ((uint16_t)(point >> 6) & 0x3fu));
    *out++ = (char)(0x80u | ((uint16_t)point & 0x3fu));
    return out;
}

void fat_decode_short_name(const uint8_t *raw, char *path, char *oem) {
    for (unsigned part = 0; part < 2; ++part) {
        unsigned cursor = part ? 8u : 0u;
        unsigned limit = part ? 11u : 8u;
        if (part && raw[cursor] != ' ') {
            *path++ = '.';
            *oem++ = '.';
        }
        for (; cursor < limit && raw[cursor] != ' '; ++cursor) {
            uint8_t byte = raw[cursor];
            if (!cursor && byte == 5)
                byte = 0xe5;
            if ((raw[12] & (part ? 0x10u : 0x08u)) && byte >= 'A' && byte <= 'Z')
                byte += 'a' - 'A';
            if (byte < ' ' || byte == 0x7fu)
                byte = '?';
            *oem++ = (char)byte;
            if (byte >= 0x80u)
                path = emit_utf8(path, cp437[byte - 0x80u]);
            else
                *path++ = (char)byte;
        }
    }
    *path = 0;
    *oem = 0;
}

void fat_decode_long_name(const struct fat_long_name *name, const uint8_t *raw, char *path) {
    char *out = path;
    unsigned length = 0;

    *path = 0;
    if (!name->count || name->expected || name->checksum != short_checksum(raw))
        return;
    while (length < name->count && name->units[length])
        ++length;
    if (!length || length > FAT_LONG_NAME_UNITS ||
        (length <= 2 && name->units[0] == '.' && (length == 1 || name->units[1] == '.')))
        return;
    for (unsigned i = length + 1u; i < name->count; ++i) {
        if (name->units[i] != 0xffffu)
            return;
    }
    for (unsigned i = 0; i < length; ++i) {
        uint32_t point = name->units[i];
        if (point >= 0xd800u && point <= 0xdfffu) {
            if (point >= 0xdc00u || ++i == length || name->units[i] < 0xdc00u ||
                name->units[i] > 0xdfffu) {
                *path = 0;
                return;
            }
            point = 0x10000ul + ((point - 0xd800u) << 10) + (name->units[i] - 0xdc00u);
        }
        if (!name_character(point)) {
            *path = 0;
            return;
        }
        out = emit_utf8(out, point);
    }
    *out = 0;
}
