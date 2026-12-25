#ifndef JOLT_TUI_H
#define JOLT_TUI_H

/* Runs the terminal workbench. Supports --dump, --width N and --height N. */
int tui_run(int argc, char **argv);
/* Plain-text description used by GET /api/ui (caller frees). */
char *tui_summary(void);

#endif
