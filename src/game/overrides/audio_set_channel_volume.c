/* Override of func_001AC3F0 (audio_set_channel_volume(channel, vol)).
 *
 * Retail (0x1AC3F0): pkt = audio_cmd_alloc(0x0A); if (pkt) { pkt[1] = channel; pkt[2] = vol; }
 * The packet goes to AUDIO.IRX with the next command buffer, so it is built here exactly like
 * the original (memdiff #31: boot sends ch2..5 = 0x38/0x40/0x4B/0x40 into cmd buffer 0 slots
 * 1..4, which stayed in PS2 RAM), and the volume (0..127) is also forwarded to the host mixer
 * in audio_iop_host.c, which stands in for AUDIO.IRX. */
extern unsigned char *audio_cmd_alloc(unsigned char opcode); /* func_001ABFB0 (legacy) */
extern void rr_audio_set_channel_volume(int channel, unsigned vol);

void func_001AC3F0(int channel, unsigned vol) {
    unsigned char *pkt = audio_cmd_alloc(0x0A);
    if (pkt) {
        pkt[1] = (unsigned char)channel;
        pkt[2] = (unsigned char)vol;
    }
    rr_audio_set_channel_volume(channel, vol);
}
