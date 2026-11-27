package com.racas.usm;

// Host-runnable regression test of the same selector used by UsmActivity.
public final class GamepadAxesTest {
    public static void main(String[] args) {
        if (!GamepadAxes.useAlternate(false, false, true, true))
            throw new AssertionError("RX/RY controller must use alternate axes");
        if (GamepadAxes.useAlternate(true, true, true, true))
            throw new AssertionError("Z/RZ must win when both pairs are centered sticks");
        if (GamepadAxes.useAlternate(false, false, true, false))
            throw new AssertionError("Never use an incomplete pair or unipolar trigger");
        if (GamepadAxes.isCentered(0, 1) || !GamepadAxes.isCentered(-1, 1))
            throw new AssertionError("Trigger ranges must not count as centered sticks");
        if (GamepadAxes.centered(0.02f, 0.04f) != 0f
                || GamepadAxes.centered(-0.7f, 0.04f) != -0.7f)
            throw new AssertionError("Per-device flat must suppress drift without rescaling");
        System.out.println("Android axis selection: PASS");
    }
}
