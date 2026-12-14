package org.thotdrecomp

/**
 * The native side (libmain.so, src/android/bridge.c). Safe to call from the UI thread: input is queued
 * there and taken by the game's thread.
 */
object Native {
    const val MODE_NONE = -1     // the game has not started
    const val MODE_MENU = 0      // a menu, the title, the attract demo, or the pause screen
    const val MODE_PLAY = 1      // a stage

    const val BTN_SHOOT = 0
    const val BTN_RELOAD = 1
    const val BTN_PAUSE = 2
    const val BTN_START = 3

    const val AIM_DOWN = 0
    const val AIM_MOVE = 1
    const val AIM_UP = 2
    const val AIM_LOST = 3      // the gesture ended on an event without the finger (diagnostics)

    /** The Aiming setting: the joystick (the default), drag, or touch point. */
    const val AIM_JOYSTICK = 0
    const val AIM_DRAG = 1
    const val AIM_TOUCH = 2

    /** A finger off the buttons: AIM_*, and where, 0..1 across the 4:3 picture (beyond it in the bars). */
    @JvmStatic external fun aim(phase: Int, x: Float, y: Float)

    /** Aiming: true, Drag (the cursor moves by the finger's slide); false, Touch point (it goes to the finger). */
    @JvmStatic external fun setAimDrag(on: Boolean)

    @JvmStatic external fun button(id: Int, down: Boolean)

    /** A typed character as a key press (the soft keyboard): a letter, digit, space, '.', '-', or
     *  8 Backspace, 13 Enter; others are dropped. */
    @JvmStatic external fun type(c: Int)

    @JvmStatic external fun mode(): Int

    @JvmStatic external fun fps(): String

    @JvmStatic external fun settingCount(): Int
    @JvmStatic external fun settingTitle(row: Int): String
    @JvmStatic external fun settingValue(row: Int): String
    @JvmStatic external fun settingHelp(row: Int): String
    @JvmStatic external fun settingStep(row: Int, dir: Int)
}
