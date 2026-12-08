/* Mod registry: enable flags (RR_MOD) and named mod variables for the rr_game control server. See rr_mods.h. */
#include "rr_mods.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

volatile unsigned rr_mod_flags = 0;

#define RR_MAX_SYM_TABLES 8
static const RrModSym *g_tables[RR_MAX_SYM_TABLES];
static int g_ntables = 0;

static const RrModSym kCoreSyms[] = {
    { "rr_mod_flags", (void *)&rr_mod_flags },
    { 0, 0 },
};

void rr_mod_register_syms(const RrModSym *table) {
    if (g_ntables == 0) g_tables[g_ntables++] = kCoreSyms;
    if (table && g_ntables < RR_MAX_SYM_TABLES) g_tables[g_ntables++] = table;
}

void *rr_mod_sym(const char *name) {
    if (g_ntables == 0) rr_mod_register_syms(0);
    for (int t = 0; t < g_ntables; t++) {
        for (const RrModSym *s = g_tables[t]; s->name; s++) {
            if (strcmp(s->name, name) == 0) return s->addr;
        }
    }
    return 0;
}

void rr_mods_init_from_env(void) {
    const char *e = getenv("RR_MOD");
    unsigned f = 0;
    if (e && *e) {
        char buf[256];
        strncpy(buf, e, sizeof(buf) - 1);
        buf[sizeof(buf) - 1] = '\0';
        for (char *tok = strtok(buf, ", "); tok; tok = strtok(0, ", ")) {
            if (strcmp(tok, "sandbox") == 0 || strcmp(tok, "debug_sandbox") == 0) f |= RR_MOD_SANDBOX;
            else if (strcmp(tok, "ai_driver") == 0 || strcmp(tok, "ai") == 0) f |= RR_MOD_AI_DRIVER;
            else fprintf(stderr, "[mod] unknown mod '%s' in RR_MOD (known: sandbox, ai_driver)\n", tok);
        }
    }
    rr_mod_flags = f;
    if (f) {
        fprintf(stderr, "[mod] enabled:%s%s\n", (f & RR_MOD_SANDBOX) ? " sandbox" : "",
                (f & RR_MOD_AI_DRIVER) ? " ai_driver" : "");
    }
}
