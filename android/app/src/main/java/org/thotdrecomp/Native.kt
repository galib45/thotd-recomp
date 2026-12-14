package org.thotdrecomp

/**
 * The native side (libmain.so, src/android/bridge.c). Safe to call from the UI thread: requests and
 * input are queued there and taken by the game's thread.
 */
object Native {
    const val REQ_IMPORT = 1
    const val REQ_PLAY = 2
    const val REQ_QUIT = 3

    const val BTN_SHOOT = 0
    const val BTN_RELOAD = 1
    const val BTN_PAUSE = 2
    const val BTN_START = 3

    const val MODE_NONE = -1     // the game has not started
    const val MODE_MENU = 0      // a menu, the title, the attract demo, or the pause screen
    const val MODE_PLAY = 1      // a stage

    /** For the launcher (SDL_main waits for these): REQ_IMPORT with the cue sheet's path, REQ_PLAY, REQ_QUIT. */
    @JvmStatic external fun request(what: Int, arg: String?)

    const val AIM_DOWN = 0
    const val AIM_MOVE = 1
    const val AIM_UP = 2
    const val AIM_LOST = 3      // the gesture ended on an event without the finger (diagnostics)

    /** A finger off the buttons: AIM_*, and where, 0..1 across the 4:3 picture (beyond it in the bars). */
    @JvmStatic external fun aim(phase: Int, x: Float, y: Float)

    /** Aiming: true, Drag (the cursor moves by the finger's slide); false, Touch point (it goes to the finger). */
    @JvmStatic external fun setAimDrag(on: Boolean)

    @JvmStatic external fun button(id: Int, down: Boolean)

    @JvmStatic external fun mode(): Int

    @JvmStatic external fun fps(): String

    @JvmStatic external fun settingCount(): Int
    @JvmStatic external fun settingTitle(row: Int): String
    @JvmStatic external fun settingValue(row: Int): String
    @JvmStatic external fun settingHelp(row: Int): String
    @JvmStatic external fun settingStep(row: Int, dir: Int)
}
