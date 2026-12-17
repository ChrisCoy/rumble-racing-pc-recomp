#!/usr/bin/env python3
"""Generate the memdiff coverage scenarios: the front-end menu tour and one AI-driven Single Race per track.

  python tools/memdiff/gen_scenarios.py            # (re)writes tools/memdiff/scenarios/{menu_*,race_ai_*}.scn

Everything is driven by pad presses from a cold boot with the parity memory card (local/parity/memcard), so both
sides walk the same front-end code. Shared pieces:
  * boot -> memcard dialog (Continue) -> title -> main menu (STATE gp+0xAF4 == 4);
  * the "unlock everything" password typed on the Game Options -> Load and Save -> Password grid
    (campaign.py apply_password; without it only tracks 0-2 can be raced);
  * race scenarios: `#! mod ai_driver` = the game's own CPU driver drives the human car on both sides (PS2:
    campaign.py RAM stub installed by ps2_run.py at the boot stop; native: src/mods/ai_driver);
    1 Player -> Single Race -> car select (default car) -> track select: RIGHT x N (list of 15 tracks, 16th wraps),
    the clock-seeded PRNG is poked at the track preview and again 3 frames after the race starts (as race_1p.scn),
    then RAM dumps every DUMP_EVERY race frames until the race is over (STATE leaves 4) + one on the screen after.
Single-race track list (track preview D_002288B3 row, D_002288B4 = 2nd entry of the row):
"""
from __future__ import annotations

import re
from pathlib import Path

HERE = Path(__file__).resolve().parent
OUT = HERE / "scenarios"

TRACKS = ["True Grits", "Flip Out", "Car Go", "So Refined", "Passing Through", "Sun Burn", "Falls Down",
          "The Gauntlet", "Touch and Go", "Surf and Turf", "Coal Cuts", "Wild Kingdom", "Over Easy", "Outer Limits",
          "Circus Minimus"]
__doc__ += "".join(f"  {i:2d} {t}\n" for i, t in enumerate(TRACKS))

DUMP_EVERY = 1800       # race frames between dumps after the first 20 s (30 s)
RACE_DUMPS = 16         # max in-race dumps
# frames from race start (STATE back to 4 after the load) to the end of the race (STATE != 4), native
# RR_DETERMINISTIC run of the probe variant (`--probe`), per track
RACE_FRAMES: dict[int, int] = {
    0: 19866, 1: 18270, 2: 25219, 3: 26188, 4: 23071, 5: 13183, 6: 16851, 7: 14945,
    8: 23600,   # PS2 race_over at total frame 26642 (native probe FAULTed pre-#58; budget = this + 10000)
    9: 16851, 10: 23977, 11: 17305, 12: 20608, 13: 20629, 14: 3939,
}
PW_GRID = "abcdefghijklmnopqrstuvwxyz0123456789"   # 9 x 4 letter grid; row 4 = Space(0-2) Back(3-5) End(6-8)
UNLOCK_PASSWORD = "apmsswdro"

HEADER = ["#! memcard local/parity/memcard",
          "define SCREEN [gp+0x120C]",
          "define SCREEN_PTR gp+0x120C",
          "define STATE gp+0xAF4",
          "define TICKS 0x1F22B8"]

# Park-Miller seed + the two lagged-Fibonacci tables (race_1p.scn / sandbox_drive.scn): the PRNG is seeded from
# COP0 Count, so both sides get the PS2 state of a known run before the roster / race draws from it
PRNG = """poke u32 gp+-0x7f88 0x1E9768
poke u32 gp+-0x1500 20
poke u32 gp+-0x155c 20
poke u32 gp+-0x14f0 0x1e3779b1
poke u32 gp+-0x1550 0x297288ed
poke u32 gp+-0x14ec 0x3c6ef362
poke u32 gp+-0x154c 0x2f5e5358
poke u32 gp+-0x14e8 0x5aa66d13
poke u32 gp+-0x1548 0x354a1dc3
poke u32 gp+-0x14e4 0x78dde6c4
poke u32 gp+-0x1544 0x3b35e82e
poke u32 gp+-0x14e0 0x17156075
poke u32 gp+-0x1540 0x4121b299
poke u32 gp+-0x14dc 0x354cda26
poke u32 gp+-0x153c 0x470d7d04
poke u32 gp+-0x14d8 0x538453d7
poke u32 gp+-0x1538 0x4cf9476f
poke u32 gp+-0x14d4 0x71bbcd88
poke u32 gp+-0x1534 0x52e511da
poke u32 gp+-0x14d0 0xff34739
poke u32 gp+-0x1530 0x58d0dc45
poke u32 gp+-0x14cc 0x2e2ac0ea
poke u32 gp+-0x152c 0x5ebca6b0
poke u32 gp+-0x14c8 0x4c623a9b
poke u32 gp+-0x1528 0x64a8711b
poke u32 gp+-0x14c4 0x6a99b44c
poke u32 gp+-0x1524 0x6a943b86
poke u32 gp+-0x14c0 0x8d12dfd
poke u32 gp+-0x1520 0x708005f1
poke u32 gp+-0x14bc 0x2708a7ae
poke u32 gp+-0x151c 0x766bd05c
poke u32 gp+-0x14b8 0x4540215f
poke u32 gp+-0x1518 0x7c579ac7
poke u32 gp+-0x14b4 0x63779b10
poke u32 gp+-0x1514 0x2436532
poke u32 gp+-0x14b0 0x1af14c1
poke u32 gp+-0x1510 0x82f2f9d
poke u32 gp+-0x14ac 0x1fe68e72
poke u32 gp+-0x150c 0xe1afa08
poke u32 gp+-0x14a8 0x3e1e0823
poke u32 gp+-0x1508 0x1406c473
poke u32 gp+-0x14a4 0x5c5581d4
poke u32 gp+-0x1504 0x19f28ede""".splitlines()


def press(button: str, wait: int = 20, n: int = 1) -> list[str]:
    return [f"press {button}", f"wait {wait}"] * n


def boot_to_main(dump: bool) -> list[str]:
    """Cold boot -> memcard dialog -> Continue -> title -> main menu, cursor on '1 Player'."""
    # PRNG poked as soon as the main menu runs: the menu car carousel and the attract demo's track draw from it
    out = ["wait 400", "press cross", "until u8 STATE == 4 timeout 4000",
           "# clock-seeded PRNG -> the same known state on both sides (main-menu carousel, attract demo)", *PRNG,
           "wait 60"]
    if dump:
        out.insert(2, "dump boot_memcard_continue")
        out.append("dump main_menu")
    return out


def password(text: str = UNLOCK_PASSWORD, dump: bool = False) -> list[str]:
    """Main menu (cursor '1 Player') -> Game Options (400) -> Load and Save -> Password grid, type `text`, End, Yes,
    back to the main menu with the cursor on '1 Player' (campaign.py apply_password)."""
    out = ["# unlock-all password (Game Options -> Load and Save -> Password)"]
    out += press("down", n=5) + ["press cross", "until s16 SCREEN == 400 timeout 600", "wait 40"]
    out += press("down", n=2) + press("right", 30) + ["press cross", "wait 90"]
    r = c = 0
    for ch in text:
        tr, tc = divmod(PW_GRID.index(ch), 9)
        for key, n in (("down", tr - r), ("up", r - tr), ("right", tc - c), ("left", c - tc)):
            out += press(key, 15, max(0, n))
        r, c = tr, tc
        out += press("cross", 25)
    out += press("down", 15, 4 - r) + press("right", 15, 2 - c // 3)
    if dump:
        out.append("dump password_typed")
    out += press("cross", 90) + press("left", 30) + press("cross", 120)
    if dump:
        out.append("dump password_applied")
    out += press("triangle", 90) + press("up", n=5)
    return out


# PCSX2's race-load Count seed per track (replay header [D_001F4D30]+4 of the cached PS2 ref, MEMDIFF.md #101):
# fx_weather_init_particles etc. draw it inside the load frame, no poke point
RACE_SEEDS = {8: "65AE5D58"}


def race_ai(idx: int, probe: bool = False) -> str:
    """probe=True: no dumps, just mark when the race is over (native run -> RACE_FRAMES)."""
    name = TRACKS[idx]
    budget = 40000 if probe else RACE_FRAMES[idx] + 10000   # boot + menus ~3.1k frames natively, PS2 loads longer
    L = ["#! mod ai_driver", f"#! max-frames {budget}", "#! timeout 1800", *HEADER,
         *([f"#! rand-seeds -,{RACE_SEEDS[idx]}"] if idx in RACE_SEEDS and not probe else []),
         f"# memdiff: AI-driven Single Race on track {idx} '{name}' (generated by tools/memdiff/gen_scenarios.py).",
         "# The CPU driver drives the human car (ai_driver mod); PRNG poked at the track preview and after the start.",
         *boot_to_main(False), *password(),
         "press cross", "until s16 SCREEN == 200 timeout 600", "wait 40",
         "press cross", "until s16 SCREEN == 1200 timeout 600", "wait 40",
         "press cross", "until s16 SCREEN == 1300 timeout 600", "wait 60"]
    L += press("right", 50, idx)
    if not probe:
        L.append("dump track_preview")
    L += ["# early PRNG poke (track preview) so the AI roster picked at race load matches", *PRNG,
          "# car-physics clock (car_update_physics_tick += dt, engine wobble phase in car_mesh_update_base):",
          "# the car-select showroom starts ticking at CD-load-dependent frames (MEMDIFF #102) -> same start",
          "poke u32 gp+-0x700 0",
          "press cross", "until u32 SCREEN_PTR == 0 timeout 1200", "until u8 STATE == 4 timeout 2400",
          "mark race_start", "wait 3", *PRNG, "wait 1"]
    if probe:
        L += ["until u8 STATE != 4 timeout 30000", "mark race_over", "wait 600", "shot after_race", "end"]
        return "\n".join(L) + "\n"
    # dumps every DUMP_EVERY frames while the native race runs (RACE_FRAMES = native probe, frames from race_start
    # to STATE != 4), then wait for the end of the race (same frame on both sides if the port is exact)
    L.append("dump r0000")
    t = 0
    for at in race_dump_frames(RACE_FRAMES[idx] - 4):
        L += [f"wait {at - t}", f"dump r{at // 60:03d}s"]
        t = at
    L += ["until u8 STATE != 4 timeout 6000", "dump race_over", "wait 120", "dump after_race",
          "wait 600", "dump after_race_10s", "end"]
    return "\n".join(L) + "\n"


def race_dump_frames(race_frames: int) -> list[int]:
    """Race frames (after r0000) of the in-race dumps: dense at the start, where the first divergence usually is,
    then every DUMP_EVERY frames, stopping 60 frames before the native end of the race."""
    at = [f for f in (60, 300, 600, 1200) if f < race_frames - 60]
    f = DUMP_EVERY
    while f < race_frames - 60 and len(at) < RACE_DUMPS:
        if f > at[-1]:
            at.append(f)
        f += DUMP_EVERY
    return at


SHOTS = False   # --shots: a screenshot next to every menu dump (navigation check on the native side)


def at(name: str, settle: int = 60) -> list[str]:
    """Let the screen settle, then dump (and optionally screenshot + log the screen id) it."""
    return [f"wait {settle}", f"dump {name}"] + ([f"shot {name}", "log u16 SCREEN"] if SHOTS else [])


def menu_head(title: str) -> list[str]:
    return [*HEADER, f"# memdiff: {title} (generated by tools/memdiff/gen_scenarios.py; pad presses only, one dump",
            "# per screen after it settled). Main menu: 1 Player, 2 Players, Difficulty, Power-Ups, Hall of Champs,",
            "# Game Options, Showcase."]


def menu_race_select() -> str:
    """1 Player -> Race Selection (200): Single Race (car select 1200, track preview 1300, track records 1400),
    Championship, Stunt Challenge, Showdown, Single Race Options; back out of each."""
    L = menu_head("front end, 1 Player race selection and its sub-screens") + boot_to_main(True)
    L += ["press cross", "until s16 SCREEN == 200 timeout 600", *at("race_select")]
    L += ["press cross", "until s16 SCREEN == 1200 timeout 600", *at("car_select", 120)]
    L += press("right", 90, 2) + at("car_select_right2") + press("up", 60) + press("left", 90) + at("car_select_color")
    L += ["press cross", "until s16 SCREEN == 1300 timeout 600", *at("track_preview", 120)]
    L += press("right", 50, 3) + at("track_preview_right3")
    L += ["press square", "until s16 SCREEN == 1400 timeout 600", *at("track_records", 120)]
    L += press("triangle", 120) + at("track_preview_back")
    L += ["press triangle", "until s16 SCREEN == 1200 timeout 600", *at("car_select_back")]
    L += ["press triangle", "until s16 SCREEN == 200 timeout 600", *at("race_select_back")]
    for i, nm in enumerate(["championship", "stunt_challenge", "showdown", "single_race_options"]):
        L += press("down", 30) + ["press cross", *at(nm, 150)]
        if nm == "single_race_options":
            L += press("down", 30) + press("right", 40) + at("single_race_options_changed") + press("left", 40)
        L += press("triangle", 120) + at(f"{nm}_back")
    L += ["press triangle", "until s16 SCREEN == 100 timeout 600", *at("main_menu_back"), "end"]
    return "\n".join(L) + "\n"


def menu_options() -> str:
    """Main menu Difficulty / Power-Ups toggles, then Game Options (400): Audio Options (500), Set Name, Load and Save
    (memory card + Password), Clear Records (answer No), Rear-View, Controller Config."""
    L = menu_head("front end, main-menu toggles and Game Options") + boot_to_main(True)
    L += press("down", 20, 2) + press("right", 40) + at("difficulty_intense") + press("right", 40)
    L += at("difficulty_no_mercy") + press("left", 40, 2) + press("down", 20) + press("right", 40)
    L += at("powerups_off") + press("left", 40) + press("down", 20, 2)
    L += ["press cross", "until s16 SCREEN == 400 timeout 600", *at("game_options")]
    L += ["press cross", "until s16 SCREEN == 500 timeout 600", *at("audio_options")]
    L += press("down", 15, 2) + ["hold left", "wait 40", "release", *at("audio_options_slider")]
    L += ["hold right", "wait 40", "release", "wait 60"] + press("up", 30, 2)
    L += ["press triangle", "until s16 SCREEN == 400 timeout 600", *at("game_options_back")]
    for nm in ("set_name", "load_and_save"):
        L += press("down", 30) + ["press cross", *at(nm, 120)]
        L += ["press triangle", "until s16 SCREEN == 400 timeout 600", *at(f"{nm}_back")]
    # Password: the unlock-all code (also used by the race scenarios), typed on the grid from Load and Save
    pw = password(dump=True)
    L += pw[pw.index("press right"):pw.index("press triangle")]
    L += [*at("password_back")]
    L += press("down", 30) + ["press cross", *at("clear_records", 120)] + press("cross", 120)
    L += [*at("clear_records_no")]
    L += press("down", 30) + press("right", 40) + at("rear_view_mirror") + press("left", 40)
    L += press("down", 30) + ["press cross", *at("controller_config", 120)]
    L += ["press triangle", "until s16 SCREEN == 400 timeout 600", *at("controller_config_back")]
    L += ["press triangle", "until s16 SCREEN == 100 timeout 600", *at("main_menu_back"), "end"]
    return "\n".join(L) + "\n"


def menu_extras() -> str:
    """2 Players, Hall of Champs, Showcase; then idle on the main menu until the attract demo race starts."""
    L = menu_head("front end, 2 Players / Hall of Champs / Showcase, then the attract demo") + boot_to_main(True)
    # PCSX2's Count seeds of game_mode_init (boot, demo race load): the demo load draws and consumes its seed in one
    # frame, no poke point (MEMDIFF.md #74); same values in every PS2 run of this scenario
    L.insert(1, "#! rand-seeds -,F1DBF918")
    L += press("down", 30) + ["press cross", *at("two_players", 150)] + press("triangle", 120)
    L += [*at("main_menu_back1")]
    L += press("down", 20, 3) + ["press cross", *at("hall_of_champs", 150)]
    L += press("right", 60) + at("hall_of_champs_right") + press("triangle", 120) + at("main_menu_back2")
    L += press("down", 20, 2) + ["press cross", *at("showcase", 150)]
    L += press("right", 60) + at("showcase_right") + press("triangle", 120) + at("main_menu_back3")
    # attract demo: ~25 s without input on the main menu -> frontend_build_race_roster(demo) sets D_00228722 = 1 and
    # draws the track (rand & 7) -> CPU-only race. PRNG poked again so the demo track / roster are the same.
    L += ["# attract demo (idle main menu)", *PRNG, "until u8 0x228722 == 1 timeout 4000", *at("demo_setup", 1),
          "until u32 SCREEN_PTR == 0 timeout 1200", *at("demo_loading", 1), "wait 3", *PRNG]
    t = 0
    for f in (60, 300, 600, 1200, 1800, 3600):
        L += at(f"demo_r{f // 60:03d}s", f - t)
        t = f
    L += press("start", 300) + at("demo_exit", 300) + ["end"]
    return "\n".join(L) + "\n"


MENUS = {"menu_race_select": menu_race_select, "menu_options": menu_options, "menu_extras": menu_extras}


def slug(name: str) -> str:
    return re.sub(r"[^a-z0-9]+", "_", name.lower()).strip("_")


def main() -> int:
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument("--probe", metavar="DIR", help="write the probe variants (no dumps) to DIR instead")
    ap.add_argument("--shots", metavar="DIR", help="write the menu scenarios with a shot per dump to DIR instead")
    a = ap.parse_args()
    global SHOTS
    if a.shots:
        SHOTS = True
    out = Path(a.probe or a.shots or OUT)
    out.mkdir(parents=True, exist_ok=True)
    written = []
    if not a.probe:
        for nm, fn in MENUS.items():
            (out / f"{nm}.scn").write_text(fn(), encoding="utf-8", newline="\n")
            written.append(f"{nm}.scn")
        if a.shots:
            print("\n".join(written))
            return 0
    for i, t in enumerate(TRACKS):
        if not a.probe and i not in RACE_FRAMES:
            continue
        p = out / f"race_ai_{i:02d}_{slug(t)}.scn"
        p.write_text(race_ai(i, bool(a.probe)), encoding="utf-8", newline="\n")
        written.append(p.name)
    print("\n".join(written))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
