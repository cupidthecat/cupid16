/**
 * @file channel.c
 * @brief Start an application with a private request and reply channel.
 */
#include "channel.h"

#include <fcntl.h>
#include <sys/wait.h>

/**
 * @brief Close a pipe pair whose descriptors are still owned by the caller.
 * @param[in] descriptors Both open ends of a pipe.
 */
static void close_pair(const int descriptors[2]) {
    close(descriptors[0]);
    close(descriptors[1]);
}

int desktop_channel_open(struct desktop_channel *channel, const char *path) {
    int send[2], receive[2];
    if (pipe(send) < 0)
        return 0;
    if (pipe(receive) < 0) {
        close_pair(send);
        return 0;
    }
    pid_t child = -1;
    if (fcntl(send[1], F_SETFL, O_NONBLOCK) == 0 && fcntl(receive[0], F_SETFL, O_NONBLOCK) == 0 &&
        fcntl(send[1], F_SETFD, FD_CLOEXEC) == 0 && fcntl(receive[0], F_SETFD, FD_CLOEXEC) == 0)
        child = fork();
    if (child == 0) {
        char *args[] = {(char *)path, 0};
        close(send[1]);
        close(receive[0]);
        if (dup2(send[0], STDIN_FILENO) == STDIN_FILENO &&
            dup2(receive[1], STDOUT_FILENO) == STDOUT_FILENO) {
            close(send[0]);
            close(receive[1]);
            close(STDERR_FILENO);
            execve(path, args, 0);
        }
        _exit(127);
    }
    close(send[0]);
    close(receive[1]);
    if (child < 0) {
        close(send[1]);
        close(receive[0]);
        return 0;
    }
    *channel = (struct desktop_channel){child, receive[0], send[1]};
    return 1;
}

/**
 * @brief Close an initialized channel's descriptors once.
 * @param[in,out] channel Channel whose pipes should stop carrying data.
 */
static void close_endpoints(struct desktop_channel *channel) {
    if (channel->incoming >= 0) {
        close(channel->incoming);
        close(channel->outgoing);
        channel->incoming = channel->outgoing = -1;
    }
}

int desktop_channel_reap(struct desktop_channel *channel) {
    if (channel->child && waitpid(channel->child, 0, WNOHANG) != 0) {
        close_endpoints(channel);
        channel->child = 0;
    }
    return !channel->child;
}

void desktop_channel_close(struct desktop_channel *channel) {
    if (channel->child) {
        close_endpoints(channel);
        desktop_channel_reap(channel);
    }
}
