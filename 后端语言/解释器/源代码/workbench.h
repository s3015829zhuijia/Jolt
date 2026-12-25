#ifndef JOLT_WORKBENCH_H
#define JOLT_WORKBENCH_H

#include <stddef.h>

#include "jolt.h"

typedef struct {
    char *source;
    Buf output;
    Runtime *runtime;
    char status[512];
    int error;
    int show_help;
    size_t example_index;
} Workbench;

void workbench_init(Workbench *wb);
void workbench_free(Workbench *wb);
void workbench_run(Workbench *wb);
void workbench_apply_source(Workbench *wb, const char *source);
void workbench_clear_output(Workbench *wb);
void workbench_load_example(Workbench *wb, long number);

/* 0 = handled, 1 = quit, 2 = enter multi-line editor, -1 = unknown command. */
int workbench_command(Workbench *wb, const char *line);

#endif
