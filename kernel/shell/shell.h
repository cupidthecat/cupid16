/** @file Internal command parser, dispatcher and script reader interface. */
#ifndef CUPID_SHELL_H
#define CUPID_SHELL_H

#include "system.h"

typedef struct {
    char *commands[STAGES], *args[STAGES];
    char *input, *output, *assignment;
    const char *next;
    word count;
    char link;
    int append;
} Job;

typedef struct {
    char entries[256];
} ShellVars;

enum ShellResult { SHELL_CONTINUE, SHELL_SYNTAX, SHELL_EXIT, SHELL_CANCELLED, SHELL_EXPANSION };

int shell_break(void);
int shell_help(const char *topic);
enum ShellResult shell_command(const char *line, ShellVars *vars, int scripted);
enum ShellResult shell_dispatch(Job *job, int scripted);
enum ShellResult run_script(const char *path, char *cwd);
word shell_name(const char *text);
const char *shell_parameter(const char **source, word *length);
const char *shell_value(const ShellVars *vars, const char *name, word length);
int shell_set(ShellVars *vars, const char *name, const char *value);
const char *shell_status_text(void);
extern const char expansion_error[];

#endif
