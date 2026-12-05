/* Override of func_00123160 pad_get_type: the pad HAL (pad_init/scePad) is not ported yet; report a connected
 * DualShock 2 (type 4) on every port. Replace with rr::platform input when the pad boundary exists. */
unsigned char pad_get_type(int port) { (void)port; return 4; }
