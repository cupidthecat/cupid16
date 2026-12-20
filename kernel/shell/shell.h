/** @file Internal command parser, dispatcher and script reader interface. */
#ifndef CUPID_SHELL_H
#define CUPID_SHELL_H

#include "system.h"

typedef struct {
    char *commands[STAGES], *args[STAGES];
    char *input, *output, *next;
    word count;
    char link;
    int append;
} Job;

enum ShellResult { SHELL_CONTINUE, SHELL_SYNTAX, SHELL_EXIT, SHELL_CANCELLED };

int shell_break(void);
int shell_help(const char *topic);
enum ShellResult shell_command(char *line, int scripted);
enum ShellResult shell_dispatch(Job *job, int scripted);
enum ShellResult run_script(const char *path, char *cwd);

#endif
