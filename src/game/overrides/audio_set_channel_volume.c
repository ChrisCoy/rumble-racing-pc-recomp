/* Override of func_001AC3F0 (audio_set_channel_volume(channel, vol)): sends a volume command to the IOP audio
 * driver, which does not exist natively yet. No-op so it stops showing up as a per-frame stub hit; wire to the
 * miniaudio mixer in audio_iop_host.c when channel volumes matter. */
void func_001AC3F0(int channel, unsigned vol) { (void)channel; (void)vol; }
