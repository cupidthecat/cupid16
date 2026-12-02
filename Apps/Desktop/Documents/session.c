/**
 * @file session.c
 * @brief Manages resident document children and their two pipe endpoints.
 */

#include "session.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/video.h>
#include <sys/wait.h>

#define DOCUMENT_SESSIONS 2u
#define DOCUMENT_REPLY_TICKS 546u

/** @brief A child and the pipe ends retained by the desktop. */
struct document_session {
    struct document_app app;
    pid_t child;
    int outgoing, incoming;
};

static struct document_session sessions[DOCUMENT_SESSIONS];

/** @brief The request and its reply occupy separate storage until validated. */
static struct {
    struct document_session *session;
    struct document_request request;
    const char *path, *content;
    struct document_answer answer;
    unsigned sent, received;
    uint16_t start;
} exchange;

/**
 * @brief Retire a connection, letting a cooperative child exit on pipe EOF.
 * @param[in,out] session Slot whose descriptors and exited child are released.
 */
static void disconnect(struct document_session *session) {
    if (exchange.session == session)
        exchange.session = 0;
    if (!session->child)
        return;
    if (session->outgoing >= 0) {
        close(session->outgoing);
        close(session->incoming);
        session->outgoing = -1;
        session->incoming = -1;
    }
    if (waitpid(session->child, 0, WNOHANG) != 0)
        session->child = 0;
}

/**
 * @brief Create and wire both sides of a document exchange before exec.
 * @param[out] session Unused child slot to initialize.
 * @param[in] app Installed executable to run.
 * @return Nonzero after the parent has usable nonblocking descriptors.
 */
static int start_session(struct document_session *session, const struct document_app *app) {
    char executable[CUPID16_PATH_MAX + 1u];
    if (!document_app_path(app, executable))
        return 0;
    int send[2], receive[2];
    if (pipe(send) < 0)
        return 0;
    if (pipe(receive) < 0) {
        close(send[0]);
        close(send[1]);
        return 0;
    }
    pid_t child = -1;
    if (fcntl(send[1], F_SETFL, O_NONBLOCK) == 0 && fcntl(receive[0], F_SETFL, O_NONBLOCK) == 0 &&
        fcntl(send[1], F_SETFD, FD_CLOEXEC) == 0 && fcntl(receive[0], F_SETFD, FD_CLOEXEC) == 0)
        child = fork();
    if (child == 0) {
        char *args[] = {executable, 0};
        close(send[1]);
        close(receive[0]);
        if (dup2(send[0], STDIN_FILENO) == STDIN_FILENO &&
            dup2(receive[1], STDOUT_FILENO) == STDOUT_FILENO) {
            close(send[0]);
            close(receive[1]);
            close(STDERR_FILENO);
            execve(executable, args, 0);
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
    session->app = *app;
    session->child = child;
    session->outgoing = send[1];
    session->incoming = receive[0];
    return 1;
}

/**
 * @brief Find the resident application, reaping disconnected children first.
 * @param[in] app Manifest whose identifier and executable select the child.
 * @return Live session, or null if another child cannot be started.
 */
static struct document_session *get_session(const struct document_app *app) {
    struct document_session *free_slot = 0;
    for (unsigned slot = 0; slot < DOCUMENT_SESSIONS; ++slot) {
        struct document_session *session = &sessions[slot];
        if (session->child && waitpid(session->child, 0, WNOHANG) != 0) {
            if (session->outgoing >= 0) {
                close(session->outgoing);
                close(session->incoming);
            }
            session->child = 0;
        }
        if (session->child && session->outgoing >= 0 && !strcmp(session->app.id, app->id)) {
            if (document_same_app(&session->app, app))
                return session;
            disconnect(session);
        }
        if (!session->child && !free_slot)
            free_slot = session;
    }
    return free_slot && start_session(free_slot, app) ? free_slot : 0;
}

const char *document_begin(const struct document_app *app, enum document_operation operation,
                           const char *path, const struct stat *selected, const char *content,
                           unsigned length, uint16_t now) {
    if (exchange.session)
        return "Wait for the application to answer.";
    unsigned path_bytes = path ? strlen(path) + 1u : 0;
    if (path_bytes > CUPID16_PATH_MAX + 1u || length > DOCUMENT_CONTENT_BYTES)
        return "The document request is too large.";
    struct document_session *session = get_session(app);
    if (!session)
        return "Cannot start this application.";
    exchange.session = session;
    exchange.request = (struct document_request){.version = DOCUMENT_PROTOCOL,
                                                 .operation = operation,
                                                 .path_bytes = path_bytes,
                                                 .data_bytes = length};
    if (selected) {
        exchange.request.device = selected->st_dev;
        exchange.request.inode = selected->st_ino;
        exchange.request.size = selected->st_size;
        exchange.request.modified = selected->st_mtime;
    }
    exchange.path = path;
    exchange.content = content;
    exchange.sent = 0;
    exchange.received = 0;
    exchange.start = now;
    return 0;
}

/**
 * @brief Send available bytes from the request header, path and data.
 * @return One once sent, zero to retry after the child reads, or minus one on failure.
 */
static int send_request(void) {
    const char *parts[] = {(const char *)&exchange.request, exchange.path, exchange.content};
    const unsigned sizes[] = {sizeof exchange.request, exchange.request.path_bytes,
                              exchange.request.data_bytes};
    unsigned offset = exchange.sent;
    for (unsigned part = 0; part < sizeof sizes / sizeof sizes[0]; ++part) {
        while (offset < sizes[part]) {
            ssize_t count =
                write(exchange.session->outgoing, parts[part] + offset, sizes[part] - offset);
            if (count <= 0)
                return count < 0 && errno == EAGAIN ? 0 : -1;
            offset += count;
            exchange.sent += count;
        }
        offset -= sizes[part];
    }
    return 1;
}

/**
 * @brief Read the reply header and payload without blocking.
 * @return One for a complete reply, zero to retry, or minus one on a broken exchange.
 */
static int receive_answer(void) {
    struct document_reply *reply = &exchange.answer.reply;
    unsigned header_bytes = sizeof *reply;
    for (;;) {
        char *destination;
        unsigned remaining;
        if (exchange.received < header_bytes) {
            destination = (char *)reply + exchange.received;
            remaining = header_bytes - exchange.received;
        } else {
            if (reply->version != DOCUMENT_PROTOCOL || reply->reserved ||
                reply->status > DOCUMENT_IO || reply->data_bytes > sizeof exchange.answer.content ||
                (reply->flags & ~(DOCUMENT_EDITABLE | DOCUMENT_TRUNCATED)) ||
                ((reply->status != DOCUMENT_OK || exchange.request.operation != DOCUMENT_OPEN) &&
                 reply->data_bytes) ||
                (reply->status == DOCUMENT_OK && exchange.request.operation == DOCUMENT_OPEN &&
                 (reply->device != exchange.request.device ||
                  reply->inode != exchange.request.inode)))
                return -1;
            unsigned payload = exchange.received - header_bytes;
            if (payload == reply->data_bytes)
                return 1;
            destination = exchange.answer.content + payload;
            remaining = reply->data_bytes - payload;
        }
        ssize_t count = read(exchange.session->incoming, destination, remaining);
        if (count <= 0)
            return count < 0 && errno == EAGAIN ? 0 : -1;
        exchange.received += count;
    }
}

enum document_progress document_step(uint16_t now, const struct document_answer **answer) {
    if (!exchange.session)
        return DOCUMENT_IDLE;
    int ready = send_request();
    if (ready > 0)
        ready = receive_answer();
    if (ready > 0) {
        exchange.session = 0;
        *answer = &exchange.answer;
        return DOCUMENT_ANSWERED;
    }
    if (ready < 0 || (uint16_t)(now - exchange.start) >= DOCUMENT_REPLY_TICKS) {
        disconnect(exchange.session);
        return DOCUMENT_DISCONNECTED;
    }
    return DOCUMENT_PENDING;
}

int document_waiting(void) {
    return exchange.session != 0;
}

/**
 * @brief Close the pipes and give the child time to exit on EOF.
 * @param[in,out] session Child connection to retire.
 */
static void drain_session(struct document_session *session) {
    disconnect(session);
    struct video_event event;
    for (unsigned i = 0; session->child && i < 8; ++i) {
        if (video_wait_event(&event, 1) < 0)
            break;
        disconnect(session);
    }
}

void document_disconnect(const char *id) {
    for (unsigned slot = 0; slot < DOCUMENT_SESSIONS; ++slot) {
        if (!id)
            drain_session(&sessions[slot]);
        else if (!strcmp(sessions[slot].app.id, id))
            disconnect(&sessions[slot]);
    }
}

void document_make_room(void) {
    if (sessions[0].child && sessions[1].child)
        drain_session(&sessions[0]);
}
