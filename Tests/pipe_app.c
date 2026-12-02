/**
 * @file pipe_app.c
 * @brief Checks pipe I/O and descriptor inheritance across guest processes.
 */

#include <errno.h>
#include <fcntl.h>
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
 * @brief Known byte pattern spanning several pipe buffer laps.
 */
static uint8_t sequence[257];

/**
 * @brief Check the child's status and reap it before the next probe.
 *
 * @param[in] child PID to collect.
 * @param[in] expected Expected exit status.
 * @return Nonzero when the child exited with the expected status.
 */
static int exited(pid_t child, int expected)
{
    int status;

    return waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == expected;
}

/**
 * @brief Wait for IRQ0 without entering a syscall.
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
 * @brief Check shared offsets, endpoint errors, and lowest-number reuse.
 *
 * @return Zero on success, or a code identifying the failed check.
 */
static int check_descriptors(void)
{
    int ends[2];
    char bytes[2];

    if (open("/etc/welcome", O_RDONLY) != 3 || dup(3) != 4 || dup2(3, 10) != 10 ||
        fcntl(3, F_SETFD, FD_CLOEXEC) != 0 || dup2(3, 3) != 3 || fcntl(3, F_GETFD) != FD_CLOEXEC ||
        dup2(3, 4) != 4 || fcntl(4, F_GETFD) != 0 || dup2(-1, 4) != -1 || errno != EBADF ||
        fcntl(3, F_DUPFD, 10) != -1 || errno != EMFILE || fcntl(3, F_DUPFD, -1) != -1 ||
        errno != EINVAL || fcntl(3, F_DUPFD, 8) != 8 || fcntl(8, F_GETFD) != 0 || close(8) != 0 ||
        read(3, bytes, 1) != 1 || bytes[0] != 'W' || close(3) != 0 || read(4, bytes, 1) != 1 ||
        bytes[0] != 'e' || close(4) != 0 || read(10, bytes, 1) != 1 || bytes[0] != 'l' ||
        close(10) != 0) {
        return 10;
    }
    if (pipe((int *)(uintptr_t)0xffffu) != -1 || errno != EFAULT || pipe(0) != -1 || errno != EFAULT ||
        pipe(ends) != 0 || ends[0] != 3 || ends[1] != 4 ||
        read(ends[1], bytes, 1) != -1 || errno != EBADF ||
        write(ends[0], "x", 1) != -1 || errno != EBADF ||
        lseek(ends[0], 0, SEEK_SET) != -1 || errno != ESPIPE) {
        return 11;
    }
    if (dup(ends[0]) != 5 || close(ends[0]) != 0 || write(ends[1], "x", 1) != 1 ||
        read(5, bytes, 1) != 1 || bytes[0] != 'x' || close(5) != 0 ||
        write(ends[1], "x", 1) != -1 || errno != EPIPE || close(ends[1]) != 0) {
        return 12;
    }
    return 0;
}

/**
 * @brief A failed reservation must leave the last descriptor and result words
 * alone.
 *
 * @return Zero on success, or a code identifying the failed check.
 */
static int check_capacity(void)
{
    int ends[4][2];
    int unused[2] = {-7, -9};
    unsigned index;
    pid_t child;

    for (index = 0; index < 4; ++index) {
        if (pipe(ends[index]) != 0) {
            return 13;
        }
    }
    child = fork();
    if (child == 0) {
        _exit(close(ends[3][0]) == 0 && close(ends[3][1]) == 0 &&
              pipe(unused) == -1 && errno == ENFILE && unused[0] == -7 && unused[1] == -9 ? 35 : 36);
    }
    if (child < 0 || !exited(child, 35)) {
        return 37;
    }
    if (close(ends[3][1]) != 0 || pipe(unused) != -1 || errno != EMFILE ||
        unused[0] != -7 || unused[1] != -9 || dup(ends[0][1]) != ends[3][1]) {
        return 14;
    }
    for (index = 0; index < 4; ++index) {
        if (close(ends[index][0]) != 0 || close(ends[index][1]) != 0) {
            return 15;
        }
    }
    return 0;
}

/**
 * @brief Stop on an empty pipe and receive EOF when the child exits with its
 * writer.
 *
 * @return Zero on success, or a code identifying the failed check.
 */
static int check_blocked_read(void)
{
    int ends[2];
    pid_t child;
    int writer;
    char bytes[3];

    if (pipe(ends) != 0 || (child = fork()) < 0) {
        return 16;
    }
    if (child == 0) {
        if (close(ends[0]) != 0 || (writer = dup(ends[1])) < 0 || close(ends[1]) != 0) {
            _exit(17);
        }
        ticks(2);
        if (write(writer, "ok", 2) != 2) {
            _exit(19);
        }
        ticks(2);
        _exit(18);
    }
    if (dup2(STDOUT_FILENO, ends[1]) != ends[1] || close(ends[1]) != 0 ||
        read(ends[0], bytes, sizeof bytes) != 2 || bytes[0] != 'o' || bytes[1] != 'k' ||
        read(ends[0], bytes, sizeof bytes) != 0 || close(ends[0]) != 0 || !exited(child, 18)) {
        return 20;
    }
    return 0;
}

/**
 * @brief Verify byte order on several trips around a pipe's circular buffer.
 *
 * @param[in] fd Read end of the pipe.
 * @return 22 for the complete stream in order, or a failure code.
 */
static int verify_stream(int fd)
{
    uint8_t bytes[31];
    size_t offset = 0;
    int index;
    ssize_t count;

    while ((count = read(fd, bytes, sizeof bytes)) > 0) {
        for (index = 0; index < count; ++index) {
            if (bytes[index] != (uint8_t)(offset + (size_t)index)) {
                return 21;
            }
        }
        offset += (size_t)count;
    }
    return count == 0 && offset == sizeof sequence ? 22 : 23;
}

/**
 * @brief Fill the pipe while the reader is stopped, then resume the writer as
 * it drains.
 *
 * @param[in] break_pipe Nonzero to close the reader early.
 * @return Zero on success, or a code identifying the failed check.
 */
static int check_large_write(int break_pipe)
{
    int ends[2];
    pid_t child;
    uint8_t byte;

    if (pipe(ends) != 0 || (child = fork()) < 0) {
        return 24;
    }
    if (child == 0) {
        close(ends[1]);
        if (!break_pipe) {
            _exit(verify_stream(ends[0]));
        }
        _exit(read(ends[0], &byte, 1) == 1 && byte == 0 ? 25 : 26);
    }
    if (close(ends[0]) != 0 ||
        write(ends[1], sequence, sizeof sequence) != (break_pipe ? 81 : (ssize_t)sizeof sequence) ||
        close(ends[1]) != 0 || !exited(child, break_pipe ? 25 : 22)) {
        return 27;
    }
    return 0;
}

/**
 * @brief A small write waits until its whole record fits.
 *
 * @return Zero on success, or a code identifying the failed check.
 */
static int check_atomic_write(void)
{
    int ends[2];
    pid_t child;
    uint8_t bytes[80];

    if (pipe(ends) != 0 || write(ends[1], sequence, 70) != 70 || (child = fork()) < 0) {
        return 28;
    }
    if (child == 0) {
        close(ends[0]);
        _exit(write(ends[1], "123456789abc", 12) == 12 ? 29 : 30);
    }
    ticks(3);
    if (close(ends[1]) != 0 || read(ends[0], bytes, sizeof bytes) != 70 || bytes[69] != 69 ||
        read(ends[0], bytes, sizeof bytes) != 12 || bytes[0] != '1' || bytes[11] != 'c' ||
        close(ends[0]) != 0 || !exited(child, 29)) {
        return 31;
    }
    return 0;
}

/**
 * @brief Replace the reader with native cat after wiring the pipe to standard
 * input.
 *
 * @return Zero on success, or a code identifying the failed check.
 */
static int check_pipeline(void)
{
    static const char line[] = "Hello from a pipe\n";
    char *args[] = {"cat", 0};
    int ends[2];
    pid_t child;

    if (pipe(ends) != 0 || fcntl(ends[1], F_SETFD, FD_CLOEXEC) != 0 || (child = fork()) < 0) {
        return 32;
    }
    if (child == 0) {
        if (execve("/missing", args, 0) == -1 && errno == ENOENT &&
            fcntl(ends[1], F_GETFD) == FD_CLOEXEC && dup2(ends[0], STDIN_FILENO) == STDIN_FILENO &&
            close(ends[0]) == 0) {
            execve("/bin/cat", args, 0);
        }
        _exit(33);
    }
    if (close(ends[0]) != 0 || write(ends[1], line, sizeof line - 1u) != sizeof line - 1u ||
        close(ends[1]) != 0 || !exited(child, 0)) {
        return 34;
    }
    return 0;
}

/**
 * @brief Check shared status, bounded writes and EOF in nonblocking mode.
 * @return Zero on success or the failing check's exit status.
 */
static int check_nonblocking(void) {
    int ends[2];
    int reader;
    uint8_t bytes[sizeof sequence];
    if (pipe(ends) < 0 || fcntl(ends[0], F_GETFL) != O_RDONLY ||
        fcntl(ends[1], F_GETFL) != O_WRONLY || (reader = dup(ends[0])) < 0)
        return 38;
    pid_t child = fork();
    if (child == 0)
        _exit(fcntl(reader, F_SETFL, O_NONBLOCK) == 0 ? 0 : 1);
    if (child < 0 || !exited(child, 0) || fcntl(ends[0], F_GETFL) != O_NONBLOCK ||
        fcntl(ends[1], F_GETFL) != O_WRONLY || fcntl(ends[1], F_SETFL, O_NONBLOCK) < 0 ||
        read(reader, bytes, 1) != -1 || errno != EAGAIN || read(reader, bytes, 0) != 0)
        return 39;

    ssize_t capacity = write(ends[1], sequence, sizeof sequence);
    if (capacity <= 1 || capacity >= (ssize_t)sizeof sequence || write(ends[1], "z", 1) != -1 ||
        errno != EAGAIN || read(reader, bytes, 1) != 1 || bytes[0] != 0 ||
        write(ends[1], "zz", 2) != -1 || errno != EAGAIN ||
        read(ends[0], bytes, sizeof bytes) != capacity - 1)
        return 40;
    for (int i = 1; i < capacity; ++i) {
        if (bytes[i - 1] != sequence[i])
            return 41;
    }
    if (close(ends[1]) < 0 || read(reader, bytes, 1) != 0 || close(reader) < 0 ||
        close(ends[0]) < 0 || pipe(ends) < 0 || fcntl(ends[0], F_GETFL) != O_RDONLY ||
        fcntl(ends[1], F_GETFL) != O_WRONLY || close(ends[0]) < 0 || close(ends[1]) < 0)
        return 42;
    return 0;
}

/**
 * @brief Exercise both endpoints and then pipe data through a second
 * executable.
 *
 * @return Zero on success, or a code identifying the failed check.
 */
int main(void)
{
    size_t index;
    int status;

    for (index = 0; index < sizeof sequence; ++index) {
        sequence[index] = (uint8_t)index;
    }
    if ((status = check_descriptors()) != 0 || (status = check_capacity()) != 0 ||
        (status = check_blocked_read()) != 0 || (status = check_large_write(0)) != 0 ||
        (status = check_large_write(1)) != 0 || (status = check_atomic_write()) != 0 ||
        (status = check_nonblocking()) != 0) {
        return status;
    }
    PRINT_MARKER("Pipe streams passed\n");
    status = check_pipeline();
    if (status == 0) {
        PRINT_MARKER("Pipeline passed\n");
    }
    return status;
}
