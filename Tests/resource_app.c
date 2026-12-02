/**
 * @file resource_app.c
 * @brief Check shared resources, compaction and VGA rendering in native programs.
 */
#include <errno.h>
#include <graphics.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

/** @brief Bundle path shared by both native clients. */
static const char bundle[] = "/assets";

/**
 * @brief Render the bundled font and the original stand-alone font side by side.
 * @param[in] view A live lock on the bundled font.
 * @return Zero when both regions contain identical VGA pixels.
 */
static int render(const struct resource_view *view) {
    uint8_t metrics[7], rows[1024];
    if (view->bytes < sizeof metrics || view->bytes - sizeof metrics > sizeof rows ||
        resource_copy(view, 0, metrics, sizeof metrics) ||
        resource_copy(view, sizeof metrics, rows, view->bytes - sizeof metrics))
        return 1;
    struct graphics_font font = {rows,       view->bytes - sizeof metrics,
                                 metrics[0], metrics[1],
                                 metrics[2], metrics[3],
                                 metrics[4], metrics[5],
                                 metrics[6]};
    struct graphics_canvas canvas;
    const struct video_rect background = {30, 20, 18, 9};
    const struct video_rect reference = {70, 20, 18, 9};
    if (video_mode(VIDEO_PLANAR))
        return 1;
    int failed = graphics_init(&canvas, VIDEO_PLANAR) || graphics_fill(&canvas, &background, 1) ||
                 graphics_fill(&canvas, &reference, 1) ||
                 graphics_text(&canvas, &font, (struct graphics_point){30, 20}, "Ag?", 3, 14) ||
                 graphics_text(&canvas, &graphics_default_font, (struct graphics_point){70, 20},
                               "Ag?", 3, 14);
    for (unsigned y = 20; y < 29 && !failed; ++y) {
        struct video_row left = {30, y, 18}, right = {70, y, 18};
        uint8_t actual[18], expected[18];
        failed = video_read_row(&left, actual) || video_read_row(&right, expected) ||
                 memcmp(actual, expected, sizeof actual);
    }
    return video_mode(VIDEO_RESTORE) || failed;
}

/**
 * @brief Verify owner isolation and intentionally leave a pin for process exit to release.
 * @param[in] parent_handle Handle issued to the parent, inaccessible to the child.
 * @param[in] segment Address of the shared font pinned by the parent.
 * @return Zero after sharing and drawing the same asset.
 */
static int share_in_child(int parent_handle, uint16_t segment) {
    struct resource_view view;
    if (resource_lock(parent_handle, &view) != -1 || errno != EBADF)
        return 1;
    int handle = resource_open(bundle, 2, 0);
    if (handle <= 0 || handle == parent_handle || resource_lock(handle, &view) ||
        segment != view.segment || render(&view))
        return 2;
    return 0;
}

/** @brief Check a pin across compaction, then move, discard and reload the unlocked asset. */
static int check_shared(void) {
    struct resource_view view, again;
    struct resource_info info;
    int pad = resource_open(bundle, 1, 0);
    if (pad <= 0)
        return 40 + errno;
    if (resource_lock(pad, &view))
        return 80 + errno;
    if (resource_unlock(pad))
        return 11;
    int font = resource_open(bundle, 2, &info);
    if (font <= 0 || info.kind != RESOURCE_FONT || resource_lock(font, &view) ||
        info.bytes != view.bytes || resource_close(pad))
        return 12;

    pid_t child = fork();
    int status;
    if (child < 0)
        return 13;
    if (!child)
        _exit(share_in_child(font, view.segment));
    if (waitpid(child, &status, 0) != child || status)
        return 14;
    if (resource_discard(font) != -1 || errno != EBUSY || resource_close(font) != -1 ||
        errno != EBUSY || resource_compact() || resource_lock(font, &again) ||
        again.segment != view.segment || render(&again))
        return 15;
    if (resource_unlock(font) || resource_unlock(font) || resource_compact() ||
        resource_lock(font, &again) || again.segment >= view.segment || render(&again))
        return 16;
    if (resource_unlock(font) || resource_discard(font) || resource_lock(font, &again) ||
        render(&again) || resource_unlock(font) || resource_close(font))
        return 17;
    return resource_lock(font, &again) == -1 && errno == EBADF ? 0 : 18;
}

/** @brief Check missing entries, malformed directories and unreadable asset contents. */
static int check_errors(void) {
    struct resource_view view;
    if (resource_open("/absent", 2, 0) != -1 || errno != ENOENT ||
        resource_open(bundle, 999, 0) != -1 || errno != ENOENT ||
        resource_open("/badindex", 2, 0) != -1 || errno != EINVAL)
        return 21;
    int bad = resource_open("/badcrc", 2, 0);
    if (bad <= 0 || resource_lock(bad, &view) != -1 || errno != EIO ||
        resource_lock(bad, &view) != -1 || errno != EIO || resource_close(bad))
        return 22;
    return 0;
}

/**
 * @brief Replace a process image while it owns a pinned asset.
 * @param[in] program Path to this executable.
 * @return Nonzero if the new image can still use the old handle.
 */
static int check_exec(char *program) {
    pid_t child = fork();
    if (child < 0)
        return 23;
    if (!child) {
        struct resource_view view;
        int handle = resource_open(bundle, 2, 0);
        if (handle <= 0 || resource_lock(handle, &view))
            _exit(1);
        char previous[6] = {0};
        unsigned value = handle;
        for (unsigned i = 5; i != 0; --i) {
            previous[i - 1u] = '0' + value % 10u;
            value /= 10u;
        }
        char *const next[] = {program, "fresh", previous, 0};
        execv(program, next);
        _exit(2);
    }
    int status;
    return waitpid(child, &status, 0) != child || status ? 24 : 0;
}

/** @brief Fill conventional memory with pinned assets and verify eviction on retry. */
static int check_pressure(void) {
    int handles[8];
    struct resource_view views[8];
    for (unsigned i = 0; i < 8; ++i) {
        handles[i] = resource_open("/pressure", i + 10u, 0);
        if (handles[i] <= 0)
            return 31;
    }
    for (unsigned i = 0; i < 7; ++i)
        if (resource_lock(handles[i], &views[i]))
            return 32;
    if (resource_lock(handles[7], &views[7]) != -1 || errno != ENOMEM ||
        resource_unlock(handles[0]) || resource_lock(handles[7], &views[7]) ||
        resource_unlock(handles[1]) || resource_lock(handles[0], &views[0]))
        return 33;
    for (unsigned i = 0; i < 8; ++i) {
        uint8_t last;
        if (i != 1 &&
            (views[i].bytes != UINT16_MAX || resource_copy(&views[i], UINT16_MAX - 1u, &last, 1) ||
             last != i + 10u || resource_unlock(handles[i])))
            return 34;
        if (resource_close(handles[i]))
            return 35;
    }
    return 0;
}

/**
 * @brief Run the resource checks selected by the monitor.
 * @param[in] argc Argument count including the program name.
 * @param[in] argv Optional pressure test selector.
 * @return Zero on success or an exit status identifying a failed check.
 */
int main(int argc, char **argv) {
    int result;
    if (argc > 1 && !strcmp(argv[1], "pressure"))
        return check_pressure();
    if (argc == 3 && !strcmp(argv[1], "fresh")) {
        uint16_t stale = 0;
        struct resource_view view;
        for (const char *digit = argv[2]; *digit; ++digit)
            stale = stale * 10u + (unsigned)(*digit - '0');
        return resource_lock(stale, &view) != -1 || errno != EBADF;
    }
    result = check_shared();
    if (!result)
        result = check_errors();
    if (!result)
        result = check_exec(argv[0]);
    if (result)
        return result;
    static const char passed[] = "Resource checks passed.\n";
    return write(STDOUT_FILENO, passed, sizeof passed - 1u) != sizeof passed - 1u;
}
