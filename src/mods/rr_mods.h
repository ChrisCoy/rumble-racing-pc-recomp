/* Native ports of the decomp's debug mods (ps2-decomp/mods/, tools/campaign.py --ai-driver).
 *
 * Mods are linked into rr_game only and wired with linker --wrap on native game functions (CMakeLists.txt
 * RR_MOD_WRAPS). They are inert unless enabled: RR_MOD=sandbox,ai_driver (comma list) at startup, or at run time
 * by writing the `rr_mod_flags` word (rr_game control server, RR_CTL_PORT: `sym rr_mod_flags`).
 */
#ifndef RR_MODS_H
#define RR_MODS_H

#ifdef __cplusplus
extern "C" {
#endif

enum {
    RR_MOD_SANDBOX   = 1u << 0, /* src/mods/debug_sandbox: direct boot into the Sandbox Arena + in-game Trainer */
    RR_MOD_AI_DRIVER = 1u << 1, /* src/mods/ai_driver: the game's CPU driver drives player 1's car */
};

extern volatile unsigned rr_mod_flags;

static inline int rr_mod_enabled(unsigned flag) { return (rr_mod_flags & flag) != 0; }

/* Named mod variables, for the control server's `sym NAME` (the PS2 harness reads them from the mod ELF). */
typedef struct {
    const char *name;
    void *addr;
} RrModSym;

void rr_mod_register_syms(const RrModSym *table); /* table ends with {0, 0}; call from a constructor */
void *rr_mod_sym(const char *name);                /* NULL when unknown */
void rr_mods_init_from_env(void);                  /* parses RR_MOD; called by rr_game before game_main */

#ifdef __cplusplus
}
#endif

#endif
