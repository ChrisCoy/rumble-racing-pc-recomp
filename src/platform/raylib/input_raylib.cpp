#include "rr/platform/input.h"

#include "raylib.h"

namespace rr::platform {

bool Input::init() { return true; }
void Input::shutdown() {}

ControllerState Input::poll(uint32_t player_index, InputContext ctx) const {
    ControllerState s;
    if (!IsWindowReady()) {
        return s;
    }
    auto set = [&](bool down, uint32_t bit) {
        if (down) s.buttons |= bit;
    };
    if (player_index == 0) {
        // Prevent held ESC/Space from immediately firing their new meaning across Menu <-> Race transitions.
        static InputContext last_ctx = InputContext::Menu;
        static bool suppress_esc = false;
        static bool suppress_space = false;
        if (ctx != last_ctx) {
            if (IsKeyDown(KEY_ESCAPE)) suppress_esc = true;
            if (IsKeyDown(KEY_SPACE))  suppress_space = true;
            last_ctx = ctx;
        }
        if (!IsKeyDown(KEY_ESCAPE)) suppress_esc = false;
        if (!IsKeyDown(KEY_SPACE))  suppress_space = false;

        const bool esc = !suppress_esc && IsKeyDown(KEY_ESCAPE);
        const bool space = !suppress_space && IsKeyDown(KEY_SPACE);
        const bool enter = IsKeyDown(KEY_ENTER) || IsKeyDown(KEY_KP_ENTER);

        if (ctx == InputContext::Race) {
            const bool stunt = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
            const bool accel = IsKeyDown(KEY_W);
            const bool rev   = IsKeyDown(KEY_S);
            const bool lt    = IsKeyDown(KEY_A) || IsKeyDown(KEY_LEFT);
            const bool rt    = IsKeyDown(KEY_D) || IsKeyDown(KEY_RIGHT);

            s.throttle = accel ? 1.0f : 0.0f;
            s.brake = (!stunt && rev) ? 1.0f : 0.0f;
            s.steer = (rt ? 1.0f : 0.0f) - (lt ? 1.0f : 0.0f);

            set(accel, kPadCross);
            set(!stunt && rev, kPadSquare);
            set(space, kPadCircle);          // handbrake
            set(stunt, kPadR2);              // spin / stunt
            set(IsKeyDown(KEY_G) || (stunt && (accel || IsKeyDown(KEY_UP))), kPadUp);     // horn (or stunt pitch up)
            set(stunt && (rev || IsKeyDown(KEY_DOWN)), kPadDown);                         // stunt pitch down
            set(lt, kPadLeft);
            set(rt, kPadRight);
            set(IsKeyDown(KEY_R), kPadR1);   // look back
            set(IsKeyDown(KEY_Q), kPadL1);   // activate powerup
            set(IsKeyDown(KEY_E), kPadL2);   // secondary powerup slot
            set(esc, kPadStart);             // pause menu
            set(IsKeyDown(KEY_C), kPadTriangle); // cycle camera
            set(IsKeyDown(KEY_TAB) || IsKeyDown(KEY_BACKSPACE), kPadSelect); // reset car
        } else {
            const bool up = IsKeyDown(KEY_UP) || IsKeyDown(KEY_W);
            const bool dn = IsKeyDown(KEY_DOWN) || IsKeyDown(KEY_S);
            const bool lt = IsKeyDown(KEY_LEFT) || IsKeyDown(KEY_A);
            const bool rt = IsKeyDown(KEY_RIGHT) || IsKeyDown(KEY_D);
            const bool confirm = enter || space;

            s.throttle = (confirm || up) ? 1.0f : 0.0f;
            s.brake = dn ? 1.0f : 0.0f;
            s.steer = (rt ? 1.0f : 0.0f) - (lt ? 1.0f : 0.0f);

            set(confirm, kPadCross);
            set(esc || IsKeyDown(KEY_BACKSPACE), kPadTriangle);
            set(up, kPadUp);
            set(dn, kPadDown);
            set(lt, kPadLeft);
            set(rt, kPadRight);
        }
    }
    // Gamepad overrides/augments keyboard (index == pad slot).
    const int pad = static_cast<int>(player_index);
    if (IsGamepadAvailable(pad)) {
        const float ax = GetGamepadAxisMovement(pad, GAMEPAD_AXIS_LEFT_X);
        const float ay = GetGamepadAxisMovement(pad, GAMEPAD_AXIS_LEFT_Y);
        if (ax > 0.15f || ax < -0.15f) s.steer = ax;
        const float rtr = (GetGamepadAxisMovement(pad, GAMEPAD_AXIS_RIGHT_TRIGGER) + 1.0f) * 0.5f;
        const float ltr = (GetGamepadAxisMovement(pad, GAMEPAD_AXIS_LEFT_TRIGGER) + 1.0f) * 0.5f;
        if (rtr > s.throttle) s.throttle = rtr;
        if (ltr > s.brake) s.brake = ltr;
        set(IsGamepadButtonDown(pad, GAMEPAD_BUTTON_RIGHT_FACE_DOWN), kPadCross);
        set(IsGamepadButtonDown(pad, GAMEPAD_BUTTON_RIGHT_FACE_LEFT), kPadSquare);
        set(IsGamepadButtonDown(pad, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT), kPadCircle);
        set(IsGamepadButtonDown(pad, GAMEPAD_BUTTON_RIGHT_FACE_UP), kPadTriangle);
        set(IsGamepadButtonDown(pad, GAMEPAD_BUTTON_LEFT_TRIGGER_1), kPadL1);
        set(IsGamepadButtonDown(pad, GAMEPAD_BUTTON_RIGHT_TRIGGER_1), kPadR1);
        set(IsGamepadButtonDown(pad, GAMEPAD_BUTTON_LEFT_TRIGGER_2) || ltr > 0.5f, kPadL2);
        set(IsGamepadButtonDown(pad, GAMEPAD_BUTTON_RIGHT_TRIGGER_2) || rtr > 0.5f, kPadR2);
        set(IsGamepadButtonDown(pad, GAMEPAD_BUTTON_MIDDLE_RIGHT), kPadStart);
        set(IsGamepadButtonDown(pad, GAMEPAD_BUTTON_MIDDLE_LEFT), kPadSelect);
        set(IsGamepadButtonDown(pad, GAMEPAD_BUTTON_LEFT_FACE_UP) || ay < -0.5f, kPadUp);
        set(IsGamepadButtonDown(pad, GAMEPAD_BUTTON_LEFT_FACE_DOWN) || ay > 0.5f, kPadDown);
        set(IsGamepadButtonDown(pad, GAMEPAD_BUTTON_LEFT_FACE_LEFT) || ax < -0.5f, kPadLeft);
        set(IsGamepadButtonDown(pad, GAMEPAD_BUTTON_LEFT_FACE_RIGHT) || ax > 0.5f, kPadRight);
    }
    return s;
}

DebugFly Input::poll_debug_fly() const {
    DebugFly f;
    if (!IsWindowReady()) {
        return f;
    }
    f.move_forward = (IsKeyDown(KEY_W) ? 1.0f : 0.0f) - (IsKeyDown(KEY_S) ? 1.0f : 0.0f);
    f.move_right = (IsKeyDown(KEY_D) ? 1.0f : 0.0f) - (IsKeyDown(KEY_A) ? 1.0f : 0.0f);
    f.move_up = (IsKeyDown(KEY_E) ? 1.0f : 0.0f) - (IsKeyDown(KEY_Q) ? 1.0f : 0.0f);
    f.boost = IsKeyDown(KEY_LEFT_SHIFT);
    if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
        const Vector2 d = GetMouseDelta();
        f.look_dx = d.x;
        f.look_dy = d.y;
    }
    return f;
}

} // namespace rr::platform
