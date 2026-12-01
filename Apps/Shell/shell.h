/**
 * @file shell.h
 * @brief Defines shell command spans, expansion limits and variable interfaces.
 */

#ifndef CUPID16_SHELL_H
#define CUPID16_SHELL_H

#include <unistd.h>

/**
 * @brief Maximum input bytes in one command line, excluding its terminator.
 */
#define SHELL_LINE_BYTES 512u
/**
 * @brief Shared byte budget for expanded words in one pipeline.
 */
#define SHELL_WORD_BYTES 1024u
/**
 * @brief Capacity of the token array, including its end marker.
 */
#define SHELL_TOKENS 64u
/**
 * @brief Maximum expanded argument words in one stage.
 */
#define SHELL_ARGS 16u
/**
 * @brief Maximum number of commands in one pipeline.
 */
#define SHELL_STAGES 3u
/**
 * @brief Maximum file redirections per stage.
 */
#define SHELL_REDIRECTS 4u

/**
 * @brief Lexical categories used to parse one shell command list.
 */
enum token_kind {
    TOKEN_END,    ///< End of the input line.
    TOKEN_WORD,   ///< Word pending expansion.
    TOKEN_INPUT,  ///< Read standard input from a file.
    TOKEN_OUTPUT, ///< Replace a file with standard output.
    TOKEN_APPEND, ///< Append standard output to a file.
    TOKEN_PIPE,   ///< Connect adjacent stages.
    TOKEN_AND,    ///< Run the next pipeline on success.
    TOKEN_OR,     ///< Run the next pipeline on failure.
    TOKEN_SEMI    ///< Run the next pipeline unconditionally.
};

/**
 * @brief Recognize a file redirection operator.
 *
 * @param[in] kind Token kind to classify.
 * @return Nonzero for input, output or append redirection.
 */
static inline int shell_redirect(enum token_kind kind)
{
    return kind >= TOKEN_INPUT && kind <= TOKEN_APPEND;
}

/**
 * @brief Token borrowing its spelling from the input line.
 */
struct token {
    const char *text;     ///< First source byte.
    size_t length;        ///< Length of the source span in bytes.
    enum token_kind kind; ///< Word, operator or end marker.
};

/**
 * @brief Half-open token range for one pipeline command.
 */
struct stage {
    const struct token *first, ///< First token in the command.
    *end;                  ///< First token after the command.
};

/**
 * @brief Ordered commands connected by pipes.
 */
struct pipeline {
    struct stage stages[SHELL_STAGES]; ///< Stages in execution order.
    unsigned count;                    ///< Number of populated stages.
};

/**
 * @brief State retained between commands in one shell process.
 */
struct shell {
    const char *name; ///< Value of positional parameter zero.
    char **args;      ///< Positional parameters after zero.
    unsigned argc;    ///< Number of positional arguments.
    unsigned pid,     ///< Process ID used for expansion.
    status;       ///< Most recent pipeline status.
    int quit;         ///< Nonzero after a successful exit request.
};

/**
 * @brief Divide one input line into words and operators.
 *
 * @param[in] line NUL-terminated input borrowed by the resulting word spans.
 * @param[out] tokens Array of SHELL_TOKENS entries.
 * @return One with a terminal TOKEN_END, or zero for malformed input or
 *     exhausted storage.
 */
int shell_tokenize(const char *line, struct token tokens[SHELL_TOKENS]);

/**
 * @brief Collect the stages up to the next list operator or end token.
 *
 * @param[in] token First token to parse.
 * @param[out] pipeline Stages containing half-open spans in the supplied token
 *     array.
 * @return Borrowed pointer to the following token, or null for a syntax error
 *     or exceeded limit.
 */
const struct token *shell_pipeline(const struct token *token, struct pipeline *pipeline);

/**
 * @brief Expand one quoted shell word and append its terminator.
 *
 * @param[in] token Word span from the tokenizer.
 * @param[in] shell Current status, arguments and process identity.
 * @param[in,out] out Next byte to write, advanced as output is produced.
 * @param[in] limit One byte past the output region.
 * @return One on success, zero for invalid expansion or insufficient space.
 *     The cursor may already have advanced.
 */
int shell_word(const struct token *token, const struct shell *shell, char **out, const char *limit);

/**
 * @brief Measure a variable name at the beginning of a string.
 *
 * @param[in] text NUL-terminated input.
 * @return Name length in bytes, or zero for an invalid first character.
 */
size_t shell_name(const char *text);

/**
 * @brief Import valid startup assignments as exported shell variables.
 *
 * @param[in] environment Null-terminated vector. Imported strings are
 *     borrowed.
 * @return One on success or zero if growing the table fails.
 */
int shell_import(char *const environment[]);
/**
 * @brief Build the environment vector for a child.
 *
 * @return New null-terminated array of borrowed assignments, or null on
 *     allocation failure. Free only the array.
 */
char **shell_exported(void);

/**
 * @brief Look up the value of a shell variable.
 *
 * @param[in] name First byte of the name.
 * @param[in] length Number of name bytes.
 * @return Borrowed value until reassignment or removal, or null if undefined.
 */
const char *shell_value(const char *name, size_t length);
/**
 * @brief Copy a name=value assignment into the shell table.
 *
 * @param[in] assignment NUL-terminated assignment.
 * @param[in] export_value Nonzero to export the value. Reassignment preserves
 *     an existing export flag.
 * @return One on success or zero for an invalid name or allocation failure.
 */
int shell_assign(const char *assignment, int export_value);
/**
 * @brief Mark a variable for export, creating an empty value when needed.
 *
 * @param[in] name Name or name=value assignment.
 * @return One on success, zero for an invalid name or allocation failure.
 */
int shell_export(const char *name);
/**
 * @brief Remove a variable and release any owned string.
 *
 * @param[in] name NUL-terminated variable name.
 * @return One if the name is valid, including when absent, or zero for an
 *     invalid name.
 */
int shell_unset(const char *name);

#endif
