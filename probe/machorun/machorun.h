#pragma once
#include <stdint.h>
void die(const char *format, ...) __attribute__((noreturn, format(printf, 1, 2)));
void *darwin_symbol(const char *name); /* a function or variable of macOS' libSystem, or NULL */
void darwin_start(const char *program);
