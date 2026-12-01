#ifndef CUPID16_SHELL_H
#define CUPID16_SHELL_H

#include <unistd.h>

#define SHELL_LINE_BYTES 512u
#define SHELL_WORD_BYTES 1024u
#define SHELL_TOKENS 64u
#define SHELL_ARGS 16u
#define SHELL_STAGES 3u
#define SHELL_REDIRECTS 4u

enum token_kind {
    TOKEN_END, TOKEN_WORD, TOKEN_INPUT, TOKEN_OUTPUT, TOKEN_APPEND,
    TOKEN_PIPE, TOKEN_AND, TOKEN_OR, TOKEN_SEMI
};

static inline int shell_redirect(enum token_kind kind)
{
    return kind >= TOKEN_INPUT && kind <= TOKEN_APPEND;
}

struct token {
    const char *text;
    size_t length;
    enum token_kind kind;
};

struct stage {
    const struct token *first, *end;
};

struct pipeline {
    struct stage stages[SHELL_STAGES];
    unsigned count;
};

struct shell {
    const char *name;
    char **args;
    unsigned argc;
    unsigned pid, status;
    int quit;
};

/** Scan a line into word spans and operators. */
int shell_tokenize(const char *line, struct token tokens[SHELL_TOKENS]);

/** Parse one pipeline and return its following list operator. */
const struct token *shell_pipeline(const struct token *token, struct pipeline *pipeline);

/** Expand one word into the remaining argument storage. */
int shell_word(const struct token *token, const struct shell *shell, char **out, const char *limit);

/** Return the length of a shell variable name at the start of text. */
size_t shell_name(const char *text);

/** Import the startup environment and expose exported values to children. */
int shell_import(char *const environment[]);
char **shell_exported(void);

/** Read, set, and remove a shell variable. */
const char *shell_value(const char *name, size_t length);
int shell_assign(const char *assignment, int export_value);
int shell_export(const char *name);
int shell_unset(const char *name);

#endif
