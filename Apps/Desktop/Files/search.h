/**
 * @file search.h
 * @brief Resumable name search for the Find Files window.
 */
#ifndef CUPID16_DESKTOP_FILE_SEARCH_H
#define CUPID16_DESKTOP_FILE_SEARCH_H

#include "files.h"

#define SEARCH_ROWS 6u
#define SEARCH_QUERY_BYTES (CUPID16_LONG_NAME_MAX + 1u)

/** @brief A name and the identity observed during the scan. */
struct file_match {
    char path[CUPID16_PATH_MAX + 1u]; ///< Absolute path including the matched name.
    uint16_t leaf;                    ///< Offset of the matched name in path.
    ino_t inode;                      ///< Inode as read by lstat.
    dev_t device;                     ///< Device containing the entry.
    mode_t type;                      ///< Entry type without following links.
};

/** @brief Place to reopen a parent when a child directory has been searched. */
struct search_parent {
    off_t position;  ///< Directory stream offset after the child name.
    uint16_t length; ///< Length of the parent path.
    ino_t inode;     ///< Directory to resume.
    dev_t device;    ///< Device of the open directory.
};

/** @brief Progress of the current query. */
enum search_state {
    SEARCH_IDLE,    ///< Ready to accept a query.
    SEARCH_RUNNING, ///< Continue on the next event-loop slice.
    SEARCH_MORE,    ///< A full page and the first match of the next page are ready.
    SEARCH_DONE,    ///< Reached the end of the search.
    SEARCH_STOPPED  ///< The user stopped this query.
};

/** @brief One search cursor and a page of results, plus one match for lookahead. */
struct file_search {
    char root[CUPID16_PATH_MAX + 1u];      ///< Starting folder retained for paging.
    char pattern[SEARCH_QUERY_BYTES + 2u]; ///< Glob with implicit stars for plain phrases.
    char path[CUPID16_PATH_MAX + 1u];      ///< Directory path with room for a child name.
    struct search_parent parents[CUPID16_PATH_MAX / 2u]; ///< Ancestors of the current directory.
    struct file_match rows[SEARCH_ROWS + 1u];            ///< Visible matches followed by lookahead.
    DIR *directory;          ///< Current stream, open only while scanning.
    off_t position;          ///< Offset to use on the next open.
    ino_t inode;             ///< Identity of the current directory before a reopen.
    dev_t device;            ///< Device of the current directory.
    uint32_t skip;           ///< Matches to skip when rebuilding a page.
    uint32_t page;           ///< Zero-based page number.
    uint16_t length;         ///< Number of bytes in the directory path.
    uint16_t depth;          ///< Number of ancestor positions saved.
    uint16_t count;          ///< Number of visible matches.
    uint16_t selected;       ///< Focused row when count is nonzero.
    enum search_state state; ///< Search lifecycle.
    int incomplete;          ///< Nonzero when an entry could not be visited.
};

/**
 * @brief Start searching a folder and its subfolders by name.
 * @param[in,out] search Search initialized to zero or previously used.
 * @param[in] root Absolute directory path within the mounted disk.
 * @param[in] query Nonempty NUL-terminated name or glob within SEARCH_QUERY_BYTES.
 */
void file_search_begin(struct file_search *search, const char *root, const char *query);

/**
 * @brief Spend a bounded slice visiting directory entries.
 * @param[in,out] search Running search.
 * @return Nonzero when the result list or status changed.
 */
int file_search_step(struct file_search *search);

/**
 * @brief Close the current directory and keep the results already found.
 * @param[in,out] search Search to stop if it is running.
 */
void file_search_stop(struct file_search *search);

/**
 * @brief Go to the adjacent results page, scanning it as needed.
 * @param[in,out] search Search with its current page.
 * @param[in] direction One for the next page or minus one for the previous page.
 * @return Nonzero if the page changed.
 */
int file_search_page(struct file_search *search, int direction);

#endif
