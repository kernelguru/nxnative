#pragma once
#include <stdint.h>
void die(const char *format, ...) __attribute__((noreturn, format(printf, 1, 2)));
void *darwin_symbol(const char *name); /* a function or variable of macOS' libSystem, or NULL */
void darwin_start(const char *program);
void *darwin_more_symbol(const char *name);      /* darwin_more.c: what metal-tt and LLVM's libc++ need besides */
void *machorun_dlopen(const char *path, int mode);
void *machorun_dlsym(void *handle, const char *name);
char *machorun_dlerror(void);
int machorun_dladdr(const void *address, void **info);
int machorun_unwind_sections(uint64_t address, uint64_t *info);
int machorun_executable_path(char *to, uint32_t *size);
char **machorun_command(const char *path, char *const argv[]);
