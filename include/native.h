/** @file Cupid16 version 1 program header and native service numbers. */
#ifndef CUPID_NATIVE_H
#define CUPID_NATIVE_H

#define ORIGIN 256
#define ARGUMENT 16
#define MIN_STACK 1024

typedef struct {
    char magic[4];
    unsigned version, code, data, resources, zero, stack, entry, relocations;
} Program;
typedef char check_program[sizeof(Program) == 20 ? 1 : -1];

#define WRITE 1
#define READ 2
#define OPEN 3
#define CLOSE 4
#define SEEK 5
#define DUP 6
#define CREATE 7
#define REPLACE 8
#define ERROR 65535U

#endif
