# Journal (append-only, newest at the bottom)

Format: `YYYY-MM-DD | phase | what was done | commit | next`. One entry per session; never rewrite old entries.

2026-12-03 | planning | Analysed `ps2-decomp/` (2,172 funcs, ~125k lines: sdk 543 / engine 857 / game 772 files). Wrote `docs/MIGRATION_PLAN.md` (Raylib + miniaudio + FFmpeg behind `rr::platform`, Strangler Fig `rr_compat.h` transition layer, phases M0-M7, fast path M0->M1->M3). Translated plan to English. | e19254e | M0
2026-12-04 | planning | Updated skill `pc-port-workflow` with transition layer/stack/fast path; added `memory/` (NEXT, progress, journal, lessons) and boot protocol so work can resume in any conversation. | (see git log) | M0
