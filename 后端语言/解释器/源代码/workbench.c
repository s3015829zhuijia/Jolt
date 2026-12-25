#include "workbench.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "examples.h"

static void set_status(Workbench *wb, int error, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(wb->status, sizeof wb->status, fmt, ap);
    va_end(ap);
    wb->error = error;
}

static size_t count_lines(const char *text) {
    size_t n = 0;
    for (; *text; text++) if (*text == '\n') n++;
    return n;
}

static void set_source_only(Workbench *wb, const char *source) {
    free(wb->source);
    wb->source = xstrdup(source);
}

void workbench_init(Workbench *wb) {
    memset(wb, 0, sizeof *wb);
    buf_init(&wb->output);
    wb->source = xstrdup(jolt_example_source(1));
    wb->example_index = 1;
    set_status(wb, 0, "Beispiel 1 geladen · starte führt den Quelltext aus");
}

void workbench_free(Workbench *wb) {
    free(wb->source);
    buf_free(&wb->output);
    runtime_free(wb->runtime);
    memset(wb, 0, sizeof *wb);
}

void workbench_run(Workbench *wb) {
    JoltResult result;
    jolt_run(wb->source, &result);
    runtime_free(wb->runtime);
    wb->runtime = NULL;
    buf_clear(&wb->output);
    if (result.ok) {
        wb->runtime = result.runtime;
        result.runtime = NULL;
        buf_puts(&wb->output, result.output ? result.output : "");
        size_t lines = count_lines(wb->output.data ? wb->output.data : "");
        if (lines)
            set_status(wb, 0, "Ausgeführt · %zu Ausgabezeile%s", lines,
                       lines == 1 ? "" : "n");
        else
            set_status(wb, 0, "Ausgeführt · keine Ausgabe");
    } else {
        buf_puts(&wb->output, result.error ? result.error : "Jolt-Fehler");
        buf_putc(&wb->output, '\n');
        set_status(wb, 1, "%s", result.error ? result.error : "Ausführung fehlgeschlagen");
    }
    jolt_result_free(&result);
}

void workbench_apply_source(Workbench *wb, const char *source) {
    set_source_only(wb, source);
    runtime_free(wb->runtime);
    wb->runtime = NULL;
    buf_clear(&wb->output);
    wb->example_index = 0;
    wb->show_help = 0;
    set_status(wb, 0, "Quelle bearbeitet · starte zum Ausführen");
}

void workbench_clear_output(Workbench *wb) {
    buf_clear(&wb->output);
    set_status(wb, 0, "Ausgabe geleert");
}

void workbench_load_example(Workbench *wb, long number) {
    if (number < 1 || number > (long)JOLT_EXAMPLE_COUNT) {
        set_status(wb, 1, "Beispiel %ld gibt es nicht (1–%d)", number,
                   JOLT_EXAMPLE_COUNT);
        return;
    }
    set_source_only(wb, jolt_example_source((size_t)number));
    wb->example_index = (size_t)number;
    wb->show_help = 0;
    workbench_run(wb);
    if (!wb->error) {
        size_t lines = count_lines(wb->output.data ? wb->output.data : "");
        set_status(wb, 0, "Beispiel %ld geladen · %s · %zu Ausgabezeile%s",
                   number, jolt_example_filename((size_t)number), lines,
                   lines == 1 ? "" : "n");
    }
}

static char *trim_ascii(char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    char *end = s + strlen(s);
    while (end > s && isspace((unsigned char)end[-1])) end--;
    *end = '\0';
    return s;
}

int workbench_command(Workbench *wb, const char *line) {
    char *copy = xstrdup(line);
    char *command = trim_ascii(copy);
    if (!*command) {
        free(copy);
        return 0;
    }
    int rc = 0;
    if (!strcmp(command, "starte")) {
        wb->show_help = 0;
        workbench_run(wb);
    } else if (!strcmp(command, "leeren")) {
        wb->show_help = 0;
        workbench_clear_output(wb);
    } else if (!strcmp(command, "hilfe")) {
        wb->show_help = !wb->show_help;
        if (wb->show_help) set_status(wb, 0, "Hilfe geöffnet · hilfe schließt sie");
        else set_status(wb, 0, "Programmansicht");
    } else if (!strcmp(command, "ende")) {
        rc = 1;
    } else if (!strcmp(command, "bearbeiten")) {
        rc = 2;
    } else if (!strncmp(command, "beispiel", 8) &&
               (command[8] == '\0' || isspace((unsigned char)command[8]) ||
                command[8] == ':')) {
        char *p = command + 8;
        while (*p && (isspace((unsigned char)*p) || *p == ':')) p++;
        char *end = NULL;
        long number = strtol(p, &end, 10);
        while (end && isspace((unsigned char)*end)) end++;
        if (p == end || !*p || (end && *end != '\0')) {
            set_status(wb, 1, "Beispielnummer erwartet · beispiel 1..%d",
                       JOLT_EXAMPLE_COUNT);
        } else {
            workbench_load_example(wb, number);
        }
    } else {
        set_status(wb, 1, "Unbekannter Befehl: %s · hilfe zeigt Befehle", command);
        rc = -1;
    }
    free(copy);
    return rc;
}
