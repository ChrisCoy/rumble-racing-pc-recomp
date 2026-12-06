/* Override of func_00125870 stream_voice_step_slot: IOP/SPU2 voice stream banks are not loaded yet
 * (audio_init / RR_HandleAudioBank are stubbed), so entry->unk_2c is NULL. Replace when audio boundary exists. */
int stream_voice_step_slot(int param_1, int param_2)
{
    (void)param_1;
    (void)param_2;
    return 0;
}
