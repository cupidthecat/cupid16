/**
 * @file catalog.h
 * @brief Finds the document applications installed on the system volume.
 */

#ifndef CUPID16_DESKTOP_CATALOG_H
#define CUPID16_DESKTOP_CATALOG_H

#include <unistd.h>

#define DOCUMENT_APPS 6u
#define DOCUMENT_APP_ID_BYTES 15u
#define DOCUMENT_APP_LABEL_BYTES 25u

/** @brief How an application handles another document while it is open. */
enum document_window_policy {
    DOCUMENT_REUSE_WINDOW, ///< Replace the document in the application's window.
    DOCUMENT_NEW_WINDOW,   ///< Keep a separate window for each open document.
    DOCUMENT_WINDOWED_APP  ///< The application creates its own desktop windows.
};

/** @brief A registration resolved to an installed executable. */
struct document_app {
    char id[DOCUMENT_APP_ID_BYTES];       ///< Registration filename.
    char label[DOCUMENT_APP_LABEL_BYTES]; ///< Name shown in menus.
    enum document_window_policy policy;   ///< Behavior for a second document.
    uint16_t device;                      ///< Volume holding the executable.
    uint32_t inode, size, modified;       ///< Identity and version of the executable.
};

/** @brief A snapshot of the applicable registrations in identifier order. */
struct document_catalog {
    struct document_app apps[DOCUMENT_APPS];
    unsigned count;
};

/**
 * @brief Read live application registrations from /usr/share/apps.
 * @param[out] catalog Entries sorted by identifier, with at most DOCUMENT_APPS records.
 * @param[in] name Document basename to match, or null to include every application.
 */
void document_catalog_load(struct document_catalog *catalog, const char *name);

/**
 * @brief Look up a single application by its registration filename.
 * @param[out] app Installed registration on success.
 * @param[in] id Registration filename.
 * @return Nonzero if its executable is installed.
 */
int document_catalog_find(struct document_app *app, const char *id);

/**
 * @brief Resolve the executable path for a registration that is still installed.
 * @param[in] app Application selected from the catalog.
 * @param[out] output Buffer with room for CUPID16_PATH_MAX plus one bytes.
 * @return Nonzero if the selected executable is still current.
 */
int document_app_path(const struct document_app *app, char *output);

/**
 * @brief Check that two registrations refer to the same version of an application.
 * @param[in] left First registration.
 * @param[in] right Second registration.
 * @return Nonzero if their identifiers, executable metadata and display settings match.
 */
int document_same_app(const struct document_app *left, const struct document_app *right);

#endif
