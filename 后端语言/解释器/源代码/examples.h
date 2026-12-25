#ifndef JOLT_EXAMPLES_H
#define JOLT_EXAMPLES_H

#include <stddef.h>

#define JOLT_EXAMPLE_COUNT 4

const char *jolt_example_source(size_t number);
const char *jolt_example_filename(size_t number);
const char *jolt_example_label(size_t number);
const char *const *jolt_help_lines(size_t *count);

#endif
