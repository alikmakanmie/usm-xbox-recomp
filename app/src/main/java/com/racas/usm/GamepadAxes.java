package com.racas.usm;

// Pure axis-selection policy, shared with the host regression test.
final class GamepadAxes {
    private GamepadAxes() {}

    static boolean isCentered(float min, float max) {
        return min < 0 && max > 0;
    }

    static boolean useAlternate(boolean z, boolean rz, boolean rx, boolean ry) {
        return !(z && rz) && rx && ry;
    }

    static float centered(float value, float flat) {
        if (!Float.isFinite(value) || Math.abs(value) <= Math.max(0.02f, flat)) return 0;
        return Math.max(-1, Math.min(1, value));
    }
}
