/* Override of func_001B67F0 audio_iop_is_idle: there is no IOP audio module yet (iop_reboot_and_load_modules is
 * stubbed), so the audio "IOP" is always idle. Replace when the audio boundary (miniaudio) exists. */
int audio_iop_is_idle(void) { return 1; }
