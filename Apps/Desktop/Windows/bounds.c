/**
 * @file bounds.c
 * @brief Window placement and damage rectangles for the VGA desktop.
 */
#include "bounds.h"

struct video_rect enclosing(struct video_rect a, struct video_rect b) {
    int16_t left = a.x < b.x ? a.x : b.x;
    int16_t top = a.y < b.y ? a.y : b.y;
    int16_t ar = a.x + a.width, br = b.x + b.width;
    int16_t ab = a.y + a.height, bb = b.y + b.height;
    return (struct video_rect){left, top, (ar > br ? ar : br) - left, (ab > bb ? ab : bb) - top};
}

int intersect(struct video_rect a, struct video_rect b, struct video_rect *result) {
    int16_t left = a.x > b.x ? a.x : b.x;
    int16_t top = a.y > b.y ? a.y : b.y;
    int16_t ar = a.x + a.width, br = b.x + b.width;
    int16_t ab = a.y + a.height, bb = b.y + b.height;
    int16_t right = ar < br ? ar : br;
    int16_t bottom = ab < bb ? ab : bb;
    if (left >= right || top >= bottom)
        return 0;
    *result = (struct video_rect){left, top, right - left, bottom - top};
    return 1;
}

int same_bounds(struct video_rect a, struct video_rect b) {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

void outside_bounds(struct video_rect outer, struct video_rect inner, struct video_rect strips[4]) {
    int16_t right = inner.x + inner.width, bottom = inner.y + inner.height;
    strips[0] = (struct video_rect){outer.x, outer.y, outer.width, inner.y - outer.y};
    strips[1] = (struct video_rect){outer.x, bottom, outer.width, outer.y + outer.height - bottom};
    strips[2] = (struct video_rect){outer.x, inner.y, inner.x - outer.x, inner.height};
    strips[3] = (struct video_rect){right, inner.y, outer.x + outer.width - right, inner.height};
}

void outline_strips(struct video_rect area, struct video_rect strips[4]) {
    struct video_rect inside = {area.x + 1, area.y + 1, area.width - 2, area.height - 2};
    outside_bounds(area, inside, strips);
}

int16_t clamp(int16_t value, int16_t low, int16_t high) {
    if (value < low)
        return low;
    return value > high ? high : value;
}

struct video_rect bound_window(struct video_rect next, struct video_rect minimum) {
    next.width = clamp(next.width, minimum.width, WINDOW_RIGHT - WINDOW_LEFT);
    next.height = clamp(next.height, minimum.height, WINDOW_BOTTOM - WINDOW_TOP);
    next.x = clamp(next.x, WINDOW_LEFT, WINDOW_RIGHT - next.width);
    next.y = clamp(next.y, WINDOW_TOP, WINDOW_BOTTOM - next.height);
    return next;
}

struct video_rect window_offset(struct video_rect next, struct video_rect minimum, uint8_t edges,
                                int16_t dx, int16_t dy) {
    if (!edges) {
        next.x += dx;
        next.y += dy;
    } else {
        if (edges & EDGE_LEFT) {
            int16_t right = next.x + next.width;
            next.x = clamp(next.x + dx, WINDOW_LEFT, right - minimum.width);
            next.width = right - next.x;
        } else if (edges & EDGE_RIGHT) {
            next.width = clamp(next.width + dx, minimum.width, WINDOW_RIGHT - next.x);
        }
        if (edges & EDGE_TOP) {
            int16_t bottom = next.y + next.height;
            next.y = clamp(next.y + dy, WINDOW_TOP, bottom - minimum.height);
            next.height = bottom - next.y;
        } else if (edges & EDGE_BOTTOM) {
            next.height = clamp(next.height + dy, minimum.height, WINDOW_BOTTOM - next.y);
        }
    }
    return bound_window(next, minimum);
}

struct video_rect window_key_step(struct video_rect area, struct video_rect minimum, uint8_t *edges,
                                  int sizing, int16_t step, uint8_t scan) {
    int16_t dx = 0, dy = 0;
    switch (scan) {
        case 0x4b:
            dx = -step;
            break;
        case 0x4d:
            dx = step;
            break;
        case 0x48:
            dy = -step;
            break;
        case 0x50:
            dy = step;
            break;
        case 0x73:
            dx = -1;
            break;
        case 0x74:
            dx = 1;
            break;
        case 0x8d:
            dy = -1;
            break;
        case 0x91:
            dy = 1;
            break;
        default:
            return area;
    }
    if (sizing) {
        if (dx && !(*edges & (EDGE_LEFT | EDGE_RIGHT)))
            *edges |= dx < 0 ? EDGE_LEFT : EDGE_RIGHT;
        if (dy && !(*edges & (EDGE_TOP | EDGE_BOTTOM)))
            *edges |= dy < 0 ? EDGE_TOP : EDGE_BOTTOM;
    }
    return window_offset(area, minimum, *edges, dx, dy);
}
