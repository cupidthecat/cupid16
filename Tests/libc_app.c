/**
 * @file libc_app.c
 * @brief Exercises native C startup, heap, terminal, process and file services.
 */

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/reboot.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

/**
 * @brief Write the contents of a string literal to standard output.
 *
 * @param[in] text Literal array including its trailing null byte.
 * @return Result of write for the bytes before the terminator.
 */
#define PRINT_MARKER(text) write(STDOUT_FILENO, text, sizeof(text) - 1u)

/**
 * @brief Uninitialized storage checked by the native runtime probe.
 */
static char bss[6];
/**
 * @brief Zero-initialized byte checked after process startup.
 */
static volatile char startup_bss;
/**
 * @brief Initialized byte checked after process startup.
 */
static volatile char startup_data = 'i';

/**
 * @brief Probe the native break result directly from an application.
 *
 * @param[in] increment Signed change in bytes.
 * @param[out] previous Previous break on success.
 * @return Zero on success or -1 with errno set.
 */
extern int _sbrk(int increment, void **previous);
/**
 * @brief Submit a test startup block directly to the exec syscall.
 *
 * @param[in] path Executable pathname.
 * @param[in] startup Packed block with relative string offsets.
 * @param[in] length Packed length in bytes.
 * @return -1 with errno set on failure. Success enters the new program.
 */
extern int _execve(const char *path, const void *startup, size_t length);

/**
 * @brief Check the syscall ABI before the allocator takes ownership of the
 * break.
 *
 * @param[in] argv Argument vector supplied by the startup code.
 * @return Zero on success, or a code identifying the failed check.
 */
static int check_break(char **argv)
{
    uintptr_t start = (uintptr_t)sbrk(0);
    void *saved = (void *)(uintptr_t)0x1234u;

    if (start == UINTPTR_MAX || (start & 1u) != 0 ||
        (uintptr_t)sbrk(37) != start || (uintptr_t)sbrk(-17) != start + 37u ||
        (uintptr_t)sbrk(0) != start + 20u) {
        return 71;
    }
    if (_sbrk(1, (void **)(uintptr_t)0xffffu) != -1 || errno != EFAULT ||
        _sbrk(INT16_MIN, &saved) != -1 || errno != ENOMEM ||
        saved != (void *)(uintptr_t)0x1234u || (uintptr_t)sbrk(0) != start + 20u) {
        return 72;
    }
    if (brk((void *)(start - 2u)) != -1 || errno != ENOMEM ||
        brk(argv) != -1 || errno != ENOMEM || (uintptr_t)sbrk(0) != start + 20u ||
        brk((void *)start) != 0 || (uintptr_t)sbrk(0) != start) {
        return 73;
    }
    return 0;
}

/**
 * @brief Check in-place growth, splitting, moving, and failure on a full heap.
 *
 * @param[in] argv Argument vector supplied by the startup code.
 * @param[in] wide Nonzero to exercise the large-heap case.
 * @return Zero on success, or a code identifying the failed check.
 */
static int check_heap(char **argv, int wide)
{
    static const char wide_message[] = "Wide heap passed\n";
    uint8_t *first;
    uint8_t *second;
    uint8_t *third;
    uint8_t *guard;
    uint8_t *part;
    uint8_t *moved;
    uintptr_t address;
    size_t index;
    int status = check_break(argv);

    if (status != 0) {
        return status;
    }
    first = malloc(32);
    second = malloc(32);
    third = malloc(32);
    guard = malloc(32);
    if (first == 0 || second == 0 || third == 0 || guard == 0 ||
        (uintptr_t)first % _Alignof(max_align_t) != 0) {
        return 74;
    }
    first[0] = 'a';
    first[15] = 'b';
    first[31] = 'c';
    guard[0] = 'd';
    address = (uintptr_t)first;
    free(second);
    free(third);
    first = realloc(first, 80);
    if ((uintptr_t)first != address || first[31] != 'c') {
        return 75;
    }
    first = realloc(first, 16);
    if ((uintptr_t)first != address || first[15] != 'b') {
        return 76;
    }
    part = malloc(60);
    if ((uintptr_t)part <= address || (uintptr_t)part >= (uintptr_t)guard) {
        return 77;
    }
    moved = realloc(first, 500);
    if (moved == 0 || (uintptr_t)moved == address || moved[0] != 'a' || moved[15] != 'b' ||
        guard[0] != 'd') {
        return 78;
    }
    first = calloc(4, 4);
    if ((uintptr_t)first != address) {
        return 79;
    }
    for (index = 0; index < 16; ++index) {
        if (first[index] != 0) {
            return 80;
        }
    }
    if (calloc(SIZE_MAX, 2) != 0 || errno != ENOMEM || malloc(SIZE_MAX) != 0 ||
        errno != ENOMEM || realloc(moved, SIZE_MAX) != 0 || errno != ENOMEM || moved[15] != 'b') {
        return 81;
    }
    address = (uintptr_t)moved;
    moved = realloc(moved, 640);
    if ((uintptr_t)moved != address || moved[15] != 'b' || realloc(first, 0) != 0) {
        return 82;
    }
    free(part);
    if (wide) {
        first = malloc(0x9000u);
        if (first == 0) {
            return 83;
        }
        part = first + 0x9000u - (sizeof wide_message - 1u);
        for (index = 0; index < sizeof wide_message - 1u; ++index) {
            part[index] = (uint8_t)wide_message[index];
        }
        if (write(STDOUT_FILENO, part, sizeof wide_message - 1u) != sizeof wide_message - 1u) {
            return 85;
        }
    } else if (malloc(8192) != 0 || errno != ENOMEM) {
        return 84;
    }
    free(guard);
    free(0);
    PRINT_MARKER("Native heap passed\n");
    return 0;
}

/**
 * @brief Match a probe name without depending on the application string
 * library.
 *
 * @param[in] argument Probe argument.
 * @param[in] name Expected name.
 * @return One for an exact match, zero otherwise.
 */
static int argument_is(const char *argument, const char *name)
{
    while (*argument == *name) {
        if (*name == 0) {
            return 1;
        }
        ++argument;
        ++name;
    }
    return 0;
}

/**
 * @brief Replace the image after checking that failed loads leave live state
 * alone.
 *
 * @return A failure code if image replacement returns.
 */
static int check_exec(void)
{
    static char long_value[220];
    char *args[] = {"successor", "replace", "0", 0};
    char *environment[] = {"MODE=exec", long_value, 0};
    uint16_t bad_offset[] = {1, 4, 0, 0};
    uint8_t unterminated[] = {1, 0, 8, 0, 0, 0, 0, 0, 'x'};
    uint8_t *owned = malloc(37);
    char bytes[2];
    unsigned index;

    if (owned == 0) {
        return 60;
    }
    owned[36] = 'p';
    startup_data = 'a';
    startup_bss = 'b';
    for (index = 3; index <= 10; ++index) {
        if (open("/etc/welcome", O_RDONLY) != (int)index) {
            return 61;
        }
    }
    if (read(3, bytes, 2) != 2 || bytes[0] != 'W' || bytes[1] != 'e' || close(2) != 0) {
        return 62;
    }
    if (execve("/missing", args, environment) != -1 || errno != ENOENT ||
        execve("/exec-short", args, environment) != -1 || errno != ENOEXEC ||
        _execve("/libc-check", bad_offset, sizeof bad_offset) != -1 || errno != EINVAL ||
        _execve("/libc-check", unterminated, sizeof unterminated) != -1 || errno != EINVAL) {
        return 63;
    }
    if (_execve("/libc-check", (const void *)(uintptr_t)0xffffu, 6) != -1 || errno != EFAULT ||
        _execve("/heap-legacy", (const void *)(uintptr_t)1u, 8192) != -1 || errno != E2BIG ||
        startup_data != 'a' || startup_bss != 'b' || owned[36] != 'p' ||
        lseek(3, 0, SEEK_CUR) != 2) {
        return 64;
    }
    PRINT_MARKER("Exec failure checks passed\n");
    long_value[0] = 'X';
    long_value[1] = '=';
    for (index = 2; index < sizeof long_value - 1u; ++index) {
        long_value[index] = 'x';
    }
    execve("/libc-check", args, environment);
    return 65;
}

/**
 * @brief Verify the new startup state and chain two more replacements through
 * execv.
 *
 * @param[in] argv Argument vector supplied by the startup code.
 * @param[in] envp Environment vector supplied by the startup code.
 * @return 41 at the end of the replacement chain, or a failure code.
 */
static int check_replacement(char **argv, char **envp)
{
    static const char expected[] = "lcome ";
    char stage[] = "0";
    char *args[] = {"successor", "replace", stage, 0};
    char bytes[2];
    unsigned step;

    if (!argument_is(argv[1], "replace") || argv[3] != 0 || envp != &argv[4] ||
        environ != envp || envp[0] == 0 || envp[1] == 0 || envp[2] != 0 ||
        !argument_is(envp[0], "MODE=exec") || envp[1][0] != 'X' || envp[1][1] != '=' ||
        envp[1][218] != 'x' || envp[1][219] != 0 || startup_data != 'i' ||
        startup_bss != 0 || errno != 0) {
        return 66;
    }
    step = (unsigned)(argv[2][0] - '0');
    if (step > 2 || argv[2][1] != 0 || read(3, bytes, 2) != 2 ||
        bytes[0] != expected[step * 2u] || bytes[1] != expected[step * 2u + 1u] ||
        write(2, bytes, 2) != -1 || errno != EBADF) {
        return 67;
    }
    if (step < 2) {
        stage[0] = (char)('1' + step);
        execv("libc-check", args);
        return 68;
    }
    if (read(10, bytes, 2) != 2 || bytes[0] != 'W' || bytes[1] != 'e') {
        return 69;
    }
    PRINT_MARKER("Exec replacement passed\n");
    return 41;
}

/**
 * @brief Wait for clock interrupts without giving the kernel a syscall to
 * schedule on.
 *
 * @param[in] count Number of interrupt wakeups to wait for.
 */
static void ticks(unsigned count)
{
    while (count-- != 0) {
        __asm__ volatile ("hlt");
    }
}

/**
 * @brief Check the timer, private memory and shared file positions across a
 * fork.
 *
 * @return Zero in the successful parent, 23 in the expected child, or a
 *     failure code.
 */
static int check_fork(void)
{
    pid_t parent = getpid();
    pid_t child;
    int status = -1;
    char bytes[2];
    uint8_t *heap = malloc(32);
    void *limit;

    if (parent <= 0 || getppid() != 0 || heap == 0 ||
        waitpid(-1, &status, WNOHANG) != -1 || errno != ECHILD ||
        open("/etc/welcome", O_RDONLY) != 3 || read(3, bytes, 2) != 2 ||
        bytes[0] != 'W' || bytes[1] != 'e') {
        return 46;
    }
    heap[31] = 'p';
    startup_bss = 'b';
    limit = sbrk(0);
    child = fork();
    if (child == 0) {
        if (getpid() == parent || getppid() != parent || heap[31] != 'p' ||
            startup_bss != 'b' || sbrk(24) != limit) {
            return 47;
        }
        ticks(2);
        heap[31] = 'c';
        startup_bss = 'd';
        if (read(3, bytes, 2) != 2 || bytes[0] != 'l' || bytes[1] != 'c' || close(3) != 0) {
            return 48;
        }
        return 23;
    }
    if (child < 0 || waitpid(child, &status, WNOHANG) != 0 || status != -1 ||
        waitpid(child, (int *)(uintptr_t)0xffffu, WNOHANG) != -1 || errno != EFAULT) {
        return 49;
    }
    ticks(12);
    if (waitpid(child, &status, WNOHANG) != child || !WIFEXITED(status) || WEXITSTATUS(status) != 23 ||
        heap[31] != 'p' || startup_bss != 'b' || sbrk(0) != limit ||
        read(3, bytes, 2) != 2 || bytes[0] != 'o' || bytes[1] != 'm') {
        return 50;
    }
    child = fork();
    if (child == 0) {
        char *args[] = {"hello", "child", 0};

        execve("/hello", args, 0);
        return 51;
    }
    if (child < 0 || waitpid(child, &status, 0) != child || WEXITSTATUS(status) != 37 ||
        waitpid(child, &status, 0) != -1 || errno != ECHILD) {
        return 52;
    }
    PRINT_MARKER("Fork and wait passed\n");
    return 0;
}

/**
 * @brief Keep exited child slots until wait, then reuse them in later runs.
 *
 * @return Zero for a successful parent, a per-slot child status, or a failure
 *     code.
 */
static int check_process_slots(void)
{
    pid_t children[3];
    unsigned index;
    int status;

    for (index = 0; index < 3; ++index) {
        children[index] = fork();
        if (children[index] <= 0) {
            return children[index] == 0 ? (int)(40 + index) : 53;
        }
    }
    if (fork() != -1 || errno != EAGAIN) {
        return 54;
    }
    for (index = 0; index < 3; ++index) {
        if (waitpid(children[index], &status, 0) != children[index] || WEXITSTATUS(status) != (int)(40 + index)) {
            return 55;
        }
    }
    PRINT_MARKER("Process slots passed\n");
    return 0;
}

/**
 * @brief Let the original program exit while its child is still runnable.
 *
 * @return Process-specific exit status checked by the foreground test.
 */
static int check_orphan(void)
{
    pid_t child = fork();

    if (child < 0) {
        return 56;
    }
    if (child == 0) {
        ticks(3);
        if (getppid() == 0) {
            PRINT_MARKER("Orphan completed\n");
        }
        return 0;
    }
    return 29;
}

/**
 * @brief Check terminal read boundaries and report progress before blocking
 * again.
 *
 * @return Zero on success, or a code identifying the failed check.
 */
static int check_terminal(void)
{
    char line[128];

    if (read(STDIN_FILENO, 0, 0) != 0 ||
        read(STDIN_FILENO, (void *)(uintptr_t)0xffffu, 1) != -1 || errno != EFAULT ||
        lseek(STDIN_FILENO, 0, SEEK_SET) != -1 || errno != ESPIPE) {
        return 80;
    }
    PRINT_MARKER("TTY ready\n");
    if (read(STDIN_FILENO, line, 2) != 2 || line[0] != 'a' || line[1] != 'b') {
        return 81;
    }
    PRINT_MARKER("TTY short read\n");
    if (read(STDIN_FILENO, line, sizeof line) != 2 || line[0] != 'd' || line[1] != '\n') {
        return 82;
    }
    PRINT_MARKER("TTY line read\n");
    if (read(STDIN_FILENO, line, sizeof line) != 4 ||
        line[0] != 't' || line[1] != 'a' || line[2] != 'i' || line[3] != 'l') {
        return 83;
    }
    PRINT_MARKER("TTY tail\n");
    if (read(STDIN_FILENO, line, sizeof line) != 0) {
        return 84;
    }
    PRINT_MARKER("TTY EOF\n");
    if (read(STDIN_FILENO, line, sizeof line) != sizeof line ||
        line[0] != 'x' || line[126] != 'x' || line[127] != '\n') {
        return 85;
    }
    if (close(STDIN_FILENO) != 0 || read(STDIN_FILENO, line, 1) != -1 || errno != EBADF) {
        return 86;
    }
    return 0;
}

/**
 * @brief Check power request validation, caller authority and live peers.
 *
 * @return Zero on success, or the number of the failed check.
 */
static int check_power(void) {
    int gate[2];
    int status;
    int busy;
    pid_t child;
    char byte;

    if (reboot(REBOOT_MAGIC1, 0, RB_REBOOT) != -1 || errno != EINVAL ||
        reboot(REBOOT_MAGIC1, REBOOT_MAGIC2, 0) != -1 || errno != EINVAL) {
        return 95;
    }
    if (pipe(gate) < 0 || (child = fork()) < 0) {
        return 96;
    }
    if (child == 0) {
        close(gate[1]);
        if (reboot(REBOOT_MAGIC1, REBOOT_MAGIC2, RB_POWEROFF) != -1 || errno != EPERM ||
            read(gate[0], &byte, 1) != 0) {
            _exit(97);
        }
        _exit(0);
    }
    close(gate[0]);
    busy = reboot(REBOOT_MAGIC1, REBOOT_MAGIC2, RB_REBOOT) == -1 && errno == EBUSY;
    close(gate[1]);
    if (waitpid(child, &status, 0) != child || !WIFEXITED(status) ||
        WEXITSTATUS(status) != 0 || !busy) {
        return 98;
    }
    PRINT_MARKER("Power request guards passed\n");
    return 0;
}

/**
 * @brief Exercise startup, errno, and file calls from compiler-generated code.
 *
 * @param[in] argc Startup argument count.
 * @param[in] argv Argument vector supplied by the startup code.
 * @param[in] envp Environment vector supplied by the startup code.
 * @return Exit status for the selected runtime probe.
 */
int main(int argc, char **argv, char **envp)
{
    static const char success[] = "Native C runtime passed\n";
    char pending[3];
    int fd;

    if (argc == 3 && argument_is(argv[0], "successor")) {
        return check_replacement(argv, envp);
    }
    if (argc == 0 && argv[0] == 0 && envp == &argv[1] && environ == envp && envp[0] == 0) {
        if (read(0, pending, sizeof pending) != sizeof pending ||
            pending[0] != 'c' || pending[1] != 'd' || pending[2] != '\n') {
            return 70;
        }
        PRINT_MARKER("Empty startup vectors passed\n");
        return 0;
    }
    if (argc != 2 || argv[0][0] != '/' || argv[2] != 0 || envp != &argv[3] ||
        environ != envp || environ[0] != 0 || startup_data != 'i' || startup_bss != 0 || errno != 0) {
        return 90;
    }
    if (argument_is(argv[1], "clock")) {
        struct timeval tv = {0, -1};
        struct timezone tz = {1, 1};
        if (gettimeofday(0, 0) || gettimeofday(0, &tz) || tz.tz_minuteswest || tz.tz_dsttime ||
            gettimeofday(&tv, (void *)(uintptr_t)0xffff) != -1 || errno != EFAULT ||
            tv.tv_usec != -1 || gettimeofday((void *)(uintptr_t)0xfffe, 0) != -1 ||
            errno != EFAULT || gettimeofday(&tv, &tz) || tv.tv_usec != 0 ||
            tv.tv_sec < 951827640L || tv.tv_sec >= 951831240L)
            return 99;
        return 0;
    }
    if (argument_is(argv[1], "tty")) {
        return check_terminal();
    }
    if (argument_is(argv[1], "fork")) {
        return check_fork();
    }
    if (argument_is(argv[1], "slots")) {
        return check_process_slots();
    }
    if (argument_is(argv[1], "power")) {
        return check_power();
    }
    if (argument_is(argv[1], "orphan")) {
        return check_orphan();
    }
    if (argument_is(argv[1], "exec")) {
        return check_exec();
    }
    if (argument_is(argv[1], "exec-empty")) {
        PRINT_MARKER("Exec input ready\n");
        if (read(0, pending, 2) != 2 || pending[0] != 'a' || pending[1] != 'b') {
            return 70;
        }
        execve("/libc-check", 0, 0);
        return 70;
    }
    if (argument_is(argv[1], "exec-distinct")) {
        char *args[] = {"hello", "Cupid16", 0};

        execve("/hello", args, 0);
        return 70;
    }
    if (argument_is(argv[1], "heap") || argument_is(argv[1], "wide")) {
        return check_heap(argv, argument_is(argv[1], "wide"));
    }
    if (open("/missing", O_RDONLY) != -1 || errno != ENOENT ||
        open(argv[1], O_CREAT | O_WRONLY, 0600) != -1 || errno != EROFS) {
        return 91;
    }
    fd = open(argv[1], O_RDONLY);
    if (fd != 3 || lseek(fd, 0, SEEK_END) != 531462L || lseek(fd, -6, SEEK_CUR) != 531456L ||
        read(fd, bss, sizeof bss) != sizeof bss || bss[0] != 'd' || bss[5] != 'e') {
        return 92;
    }
    if (read(fd, bss, sizeof bss) != 0 || close(fd) != 0 || close(fd) != -1 || errno != EBADF) {
        return 93;
    }
    if (write(STDOUT_FILENO, success, sizeof success - 1) != sizeof success - 1) {
        return 94;
    }
    sync();
    return 23;
}
