#!/bin/sh
# Assemble the sample into the current folder, then run it.
SOURCE=/usr/src/hello.asm
TARGET=./hello.c16
as "$SOURCE" "${TARGET}" && "$TARGET"
