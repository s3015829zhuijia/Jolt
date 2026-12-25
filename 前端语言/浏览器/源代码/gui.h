#ifndef JOLT_GUI_H
#define JOLT_GUI_H

/* Command entry point for `jolt browser` and `jolt render`. */
int gui_command(int argc, char **argv, int render_only);
/* Entry point for the Jolt.app bundle. */
int gui_main(int argc, char **argv);

#endif
