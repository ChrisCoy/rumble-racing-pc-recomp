/* Override of ps2-decomp/src/game/frontend/frontend_play_intro_movies.c (func_00183750).
 * The original plays the intro MPEGs (IPU decode) and a 310-frame logo loop. Both need the IPU/MPEG boundary
 * (planned: FFmpeg via src/platform); until then the intro is skipped. */
void frontend_play_intro_movies(void) {}
