; Build the near memory primitives into the native C library.

bits 16
cpu 286

section .text
%include "near_memory.inc"
