/* Override of func_001AC3F0 (audio_set_channel_volume(channel, vol)): forwards the per-channel
 * volume (0..127) to the host mixer in audio_iop_host.c. */
extern void rr_audio_set_channel_volume(int channel, unsigned vol);

void func_001AC3F0(int channel, unsigned vol) {
    rr_audio_set_channel_volume(channel, vol);
}
