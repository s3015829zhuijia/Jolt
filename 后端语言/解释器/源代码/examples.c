#include "examples.h"

static const char *const EXAMPLE_SOURCE[] = {
    "// Zähler: Signale, Ereignisse und ein Beobachter\n"
    "Signal zähler = 0\n"
    "Signal beschriftung = \"leer\"\n"
    "\n"
    "bei start {\n"
    "  sage \"App gestartet\"\n"
    "  sende initialisierung\n"
    "}\n"
    "\n"
    "bei initialisierung {\n"
    "  sage \"Start-Ereignis\"\n"
    "}\n"
    "\n"
    "bei erhöhen {\n"
    "  zähler = zähler + 1\n"
    "  beschriftung = \"Zähler: \" + zeichenkette(zähler)\n"
    "  sage beschriftung\n"
    "}\n"
    "\n"
    "bei zurücksetzen {\n"
    "  zähler = 0\n"
    "  beschriftung = \"zurückgesetzt\"\n"
    "  sage beschriftung\n"
    "}\n"
    "\n"
    "beobachte zähler {\n"
    "  sage \"beobachtet -> \" + zeichenkette(zähler)\n"
    "}\n"
    "\n"
    "abschicken erhöhen\n"
    "abschicken erhöhen\n",
    "// Startkette: start -> bereit über die sende-Warteschlange\n"
    "Signal phase = \"kalt\"\n"
    "\n"
    "bei start {\n"
    "  sage \"Zündung\"\n"
    "  phase = \"startet\"\n"
    "  sende bereit\n"
    "}\n"
    "\n"
    "bei bereit {\n"
    "  phase = \"online\"\n"
    "  sage \"Systeme online\"\n"
    "}\n"
    "\n"
    "beobachte phase {\n"
    "  sage \"phase -> \" + phase\n"
    "}\n",
    "// Ampel: verzweigende Handler und ein wiederholtes Ereignis\n"
    "Signal licht = \"rot\"\n"
    "Signal takte = 0\n"
    "\n"
    "bei weiter {\n"
    "  takte = takte + 1\n"
    "  wenn licht == \"rot\" {\n"
    "    licht = \"grün\"\n"
    "  } sonst wenn licht == \"grün\" {\n"
    "    licht = \"gelb\"\n"
    "  } sonst {\n"
    "    licht = \"rot\"\n"
    "  }\n"
    "}\n"
    "\n"
    "bei panik {\n"
    "  licht = \"rot\"\n"
    "  takte = 0\n"
    "  sage \"PANIK-RÜCKSETZUNG\"\n"
    "}\n"
    "\n"
    "beobachte licht {\n"
    "  sage \"licht -> \" + licht\n"
    "}\n"
    "\n"
    "abschicken weiter\n"
    "abschicken weiter\n",
    "// Funktionen, Rekursion, solange-Schleifen und Datei lesen\n"
    "Signal treffer = 0\n"
    "\n"
    "funktion fakultät(n) {\n"
    "  wenn n <= 1 {\n"
    "    gib 1\n"
    "  }\n"
    "  gib n * fakultät(n - 1)\n"
    "}\n"
    "\n"
    "funktion summe_bis(bis) {\n"
    "  sei summe = 0\n"
    "  sei i = 0\n"
    "  solange i <= bis {\n"
    "    summe = summe + i\n"
    "    i = i + 1\n"
    "  }\n"
    "  gib summe\n"
    "}\n"
    "\n"
    "funktion zähle_zeilen(pfad) {\n"
    "  sei liste = zeilen(lies(pfad))\n"
    "  sei i = 0\n"
    "  solange i < länge(liste) {\n"
    "    treffer = treffer + 1\n"
    "    i = i + 1\n"
    "  }\n"
    "  gib treffer\n"
    "}\n"
    "\n"
    "sage \"5! = \" + zeichenkette(fakultät(5))\n"
    "sage \"Summe 0..10 = \" + zeichenkette(summe_bis(10))\n"
    "sage \"Datei 示例/daten/zahlen.txt:\"\n"
    "sage lies(\"示例/daten/zahlen.txt\")\n"
    "sage \"Zeilen: \" + zeichenkette(zähle_zeilen(\"示例/daten/zahlen.txt\"))\n"
};

static const char *const EXAMPLE_FILE[] = {
    "zaehler.jlt", "startkette.jlt", "ampel.jlt", "funktionen.jlt"
};

static const char *const EXAMPLE_LABEL[] = {
    "Zähler · zaehler.jlt",
    "Startkette · startkette.jlt",
    "Ampel · ampel.jlt",
    "Funktionen · funktionen.jlt"
};

static const char *const HELP[] = {
    "JOLT · HILFE",
    "Signal name = ausdruck     globales Signal",
    "sei name = ausdruck        lokale Variable",
    "name = ausdruck            Variable/Signal setzen",
    "funktion f(a, b) { ... }   Funktion, gib liefert Wert",
    "bei ereignis { ... }       Handler · beobachte expr { ... }",
    "sende / abschicken         Warteschlange / sofort ausführen",
    "wenn / sonst wenn / sonst  wiederhole N · solange cond",
    "gib ausdruck · stopp · sage ausdruck",
    "Zahlen 12 / 3.5 · Zeichenketten \"...\" · wahr falsch nichts",
    "Rechnen + - * / % ** · Vergleich == != < <= > >= · und oder nicht",
    "wenn c dann a sonst b · [1, 2] · {name: \"Ada\"} · .feld · [index]",
    "Eingebaut: zeichenkette ganzzahl länge betrag abrunden wurzel",
    "           minimum maximum typ lies zeilen",
    "Befehle: starte · beispiel N · leeren · hilfe · bearbeiten · ende",
    NULL
};

const char *jolt_example_source(size_t number) {
    return number >= 1 && number <= JOLT_EXAMPLE_COUNT
               ? EXAMPLE_SOURCE[number - 1] : NULL;
}

const char *jolt_example_filename(size_t number) {
    return number >= 1 && number <= JOLT_EXAMPLE_COUNT
               ? EXAMPLE_FILE[number - 1] : NULL;
}

const char *jolt_example_label(size_t number) {
    return number >= 1 && number <= JOLT_EXAMPLE_COUNT
               ? EXAMPLE_LABEL[number - 1] : NULL;
}

const char *const *jolt_help_lines(size_t *count) {
    size_t n = 0;
    while (HELP[n]) n++;
    if (count) *count = n;
    return HELP;
}
