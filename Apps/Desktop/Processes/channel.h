/**
 * @file channel.h
 * @brief Two nonblocking parent endpoints for a desktop child process.
 */
#ifndef CUPID16_DESKTOP_CHANNEL_H
#define CUPID16_DESKTOP_CHANNEL_H

#include <unistd.h>

/** @brief Process and its request and reply descriptors. */
struct desktop_channel {
    pid_t child;  ///< Live or unreaped child, or zero for a free channel.
    int incoming; ///< Nonblocking request descriptor, or -1 after disconnect.
    int outgoing; ///< Nonblocking reply descriptor, or -1 after disconnect.
};

/**
 * @brief Start a child with private pipes on stdin and stdout.
 * @param[out] channel Free channel to initialize.
 * @param[in] path Validated absolute executable path.
 * @return Nonzero if both parent endpoints are ready, or zero on failure.
 */
int desktop_channel_open(struct desktop_channel *channel, const char *path);

/**
 * @brief Collect an exited child and close its pipes.
 * @param[in,out] channel Child to poll.
 * @return Nonzero when there is no longer a child to collect.
 */
int desktop_channel_reap(struct desktop_channel *channel);

/**
 * @brief Close both pipes and collect the child if its exit is ready.
 * @param[in,out] channel Child connection to disconnect.
 */
void desktop_channel_close(struct desktop_channel *channel);

#endif
