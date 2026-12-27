// Test xinput1_4.dll: one pad whose right stick the test moves.
#include <windows.h>
#include <xinput.h>
static SHORT g_x, g_y;
extern "C" __declspec(dllexport) DWORD WINAPI XInputGetState(DWORD pad, XINPUT_STATE* s) {
    if (pad != 1) return ERROR_DEVICE_NOT_CONNECTED;
    *s = {}; s->Gamepad.sThumbRX = g_x; s->Gamepad.sThumbRY = g_y; return ERROR_SUCCESS;
}
extern "C" __declspec(dllexport) void t_stick(float x, float y) { g_x = (SHORT)(x * 32767); g_y = (SHORT)(y * 32767); }
