#include "shell.h"

static int name_start(char ch)
{
    return ch == '_' || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

static int name_byte(char ch)
{
    return name_start(ch) || (ch >= '0' && ch <= '9');
}

size_t shell_name(const char *text)
{
    size_t length = 0;

    if (name_start(*text)) {
        do {
            ++length;
        } while (name_byte(text[length]));
    }
    return length;
}

static int word_boundary(char ch)
{
    return ch == 0 || ch == ' ' || ch == '\t' || ch == '|' || ch == '&' ||
           ch == ';' || ch == '<' || ch == '>';
}

/** Keep quoted or escaped operators inside their word. */
static const char *word_end(const char *text)
{
    char quote = 0;
    char ch;

    while ((ch = *text) != 0 && (quote != 0 || !word_boundary(ch))) {
        ++text;
        if (ch == '\\' && quote != '\'') {
            if (*text == 0) {
                return 0;
            }
            ++text;
        } else if ((ch == '\'' || ch == '"') && (quote == 0 || quote == ch)) {
            quote = quote == 0 ? ch : 0;
        }
    }
    return quote == 0 ? text : 0;
}

int shell_tokenize(const char *line, struct token tokens[SHELL_TOKENS])
{
    struct token *token = tokens;
    const char *end;

    for (;;) {
        while (*line == ' ' || *line == '\t') {
            ++line;
        }
        if (*line == 0 || *line == '#') {
            token->kind = TOKEN_END;
            return 1;
        }
        if (token == tokens + SHELL_TOKENS - 1u) {
            return 0;
        }
        end = line + 1;
        switch (*line) {
        case '|':
            token->kind = TOKEN_PIPE;
            if (*end == '|') {
                token->kind = TOKEN_OR;
                ++end;
            }
            break;
        case '&':
            if (*end != '&') {
                return 0;
            }
            token->kind = TOKEN_AND;
            ++end;
            break;
        case ';':
            token->kind = TOKEN_SEMI;
            break;
        case '<':
            token->kind = TOKEN_INPUT;
            break;
        case '>':
            token->kind = TOKEN_OUTPUT;
            if (*end == '>') {
                token->kind = TOKEN_APPEND;
                ++end;
            }
            break;
        default:
            token->kind = TOKEN_WORD;
            end = word_end(line);
            if (end == 0) {
                return 0;
            }
            break;
        }
        token->text = line;
        token->length = end - line;
        ++token;
        line = end;
    }
}

const struct token *shell_pipeline(const struct token *token, struct pipeline *pipeline)
{
    struct stage *stage;
    unsigned args;
    unsigned redirects;

    pipeline->count = 0;
    do {
        if (pipeline->count == SHELL_STAGES) {
            return 0;
        }
        stage = &pipeline->stages[pipeline->count++];
        stage->first = token;
        args = 0;
        redirects = 0;
        while (token->kind == TOKEN_WORD || shell_redirect(token->kind)) {
            if (shell_redirect(token->kind)) {
                if (++redirects > SHELL_REDIRECTS || (++token)->kind != TOKEN_WORD) {
                    return 0;
                }
            } else if (++args > SHELL_ARGS) {
                return 0;
            }
            ++token;
        }
        if (args == 0 && redirects == 0) {
            return 0;
        }
        stage->end = token;
        if (token->kind != TOKEN_PIPE) {
            return token;
        }
        ++token;
    } while (1);
}

static int put(char ch, char **out, const char *limit)
{
    if (*out == limit) {
        return 0;
    }
    *(*out)++ = ch;
    return 1;
}

static int put_value(const char *text, char **out, const char *limit)
{
    while (*text != 0) {
        if (!put(*text++, out, limit)) {
            return 0;
        }
    }
    return 1;
}

static int put_number(unsigned value, char **out, const char *limit)
{
    char digits[6];
    char *next = digits + sizeof digits;

    *--next = 0;
    do {
        *--next = (char)('0' + value % 10u);
        value /= 10u;
    } while (value != 0);
    return put_value(next, out, limit);
}

/** Expand a simple variable, positional argument, or process status. */
static int parameter(const char **cursor, const char *end, const struct shell *shell,
                     char **out, const char *limit)
{
    const char *name = *cursor;
    const char *after;
    char ch;
    int braced;
    unsigned index;
    const char *value;

    if (name == end) {
        return put('$', out, limit);
    }
    braced = *name == '{';
    if (braced && ++name == end) {
        return 0;
    }
    ch = *name;
    after = name + 1;
    if (name_start(ch)) {
        while (after < end && name_byte(*after)) {
            ++after;
        }
    } else if (ch != '?' && ch != '$' && (ch < '0' || ch > '9')) {
        return !braced && put('$', out, limit);
    }
    if (braced && (after == end || *after != '}')) {
        return 0;
    }
    *cursor = after + braced;
    if (ch == '?' || ch == '$') {
        return put_number(ch == '?' ? shell->status : shell->pid, out, limit);
    }
    if (ch >= '0' && ch <= '9') {
        index = (unsigned)(ch - '0');
        if (index == 0) {
            return put_value(shell->name, out, limit);
        }
        return index > shell->argc || put_value(shell->args[index - 1u], out, limit);
    }
    value = shell_value(name, after - name);
    return value == 0 || put_value(value, out, limit);
}

int shell_word(const struct token *token, const struct shell *shell, char **out, const char *limit)
{
    const char *text = token->text;
    const char *end = text + token->length;
    char quote = 0;
    char ch;

    while (text < end) {
        ch = *text++;
        if ((ch == '\'' || ch == '"') && (quote == 0 || quote == ch)) {
            quote = quote == 0 ? ch : 0;
            continue;
        }
        if (ch == '\\' && quote != '\'' &&
            (quote == 0 || *text == '"' || *text == '$' || *text == '\\' || *text == '`')) {
            ch = *text++;
        } else if (ch == '$' && quote != '\'') {
            if (!parameter(&text, end, shell, out, limit)) {
                return 0;
            }
            continue;
        }
        if (!put(ch, out, limit)) {
            return 0;
        }
    }
    return put(0, out, limit);
}
