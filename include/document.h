/** @file One open document, with 32-bit byte offsets. */
#ifndef CUPID_DOCUMENT_H
#define CUPID_DOCUMENT_H
#include "system.h"

int doc_open(const Node *source, int recovered);
const char *doc_checkpoint(Draft *record);
void doc_close(void);
dword doc_size(void);
int doc_line_start(dword pos, dword *start);
int doc_byte(dword pos);
const char *doc_change(dword pos, int ch);
const char *doc_save(char *path, int create_only);

#endif
