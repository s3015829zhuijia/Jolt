#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "http.h"
#include "jolt.h"
#include "gui.h"
#include "tui.h"
#include "util.h"

static void print_help(FILE *out) {
    fputs("Jolt — reaktive Ereignissprache in C\n"
          "Aufruf aus dem Projektverzeichnis:\n"
          "  后端语言/解释器/jolt [ui|run|eval|render|serve|browser]\n"
          "  后端语言/解释器/jolt ui [--width N] [--height N] [--dump]\n"
          "  后端语言/解释器/jolt run <datei.jlt>\n"
          "  后端语言/解释器/jolt eval '<quelle>'\n"
          "  后端语言/解释器/jolt render --out frame.ppm [--width N] [--height N] [--keys TEXT]\n"
          "  后端语言/解释器/jolt serve     HTTP-Sitzungs-API auf 127.0.0.1:8110\n"
          "  natives Fenster: 前端语言/浏览器/Jolt.app oder ... jolt browser\n"
          "  Hilfe: ... jolt --help\n", out);
}

static int run_cli_source(const char *source) {
    JoltResult result;
    jolt_run(source, &result);
    if (result.ok) {
        if (result.output) fputs(result.output, stdout);
        jolt_result_free(&result);
        return 0;
    }
    printf("%s\n", result.error ? result.error : "Jolt-Fehler");
    jolt_result_free(&result);
    return 1;
}

int main(int argc, char **argv) {
    jolt_init_locale();
    jolt_set_program_dir(argc > 0 ? argv[0] : NULL);
    if (argc == 1) return tui_run(0, NULL);
    const char *cmd = argv[1];
    if (!strcmp(cmd, "ui")) return tui_run(argc - 2, argv + 2);
    if (!strcmp(cmd, "serve")) return http_serve();
    if (!strcmp(cmd, "run")) {
        if (argc < 3) {
            fputs("Jolt-Fehler: run erwartet eine .jlt-Datei\n", stderr);
            return 2;
        }
        char *error = NULL;
        size_t len = 0;
        char *source = jolt_read_file(argv[2], &len, &error);
        if (!source) {
            fprintf(stderr, "Jolt-Fehler: %s kann nicht gelesen werden: %s\n",
                    argv[2], error ? error : "Dateifehler");
            free(error);
            return 1;
        }
        int rc = run_cli_source(source);
        free(source);
        return rc;
    }
    if (!strcmp(cmd, "eval")) {
        if (argc < 3) {
            fputs("Jolt-Fehler: eval erwartet eine Quelle\n", stderr);
            return 2;
        }
        return run_cli_source(argv[2]);
    }
    if (!strcmp(cmd, "--help") || !strcmp(cmd, "-h") ||
        !strcmp(cmd, "--hilfe") || !strcmp(cmd, "hilfe")) {
        print_help(stdout);
        return 0;
    }
    if (!strcmp(cmd, "browser") || !strcmp(cmd, "render")) {
        return gui_command(argc - 2, argv + 2, !strcmp(cmd, "render"));
    }
    fprintf(stderr, "Jolt-Fehler: unbekannter Aufruf '%s'\n", cmd);
    print_help(stderr);
    return 2;
}
