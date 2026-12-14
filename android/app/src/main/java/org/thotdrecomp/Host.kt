package org.thotdrecomp

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue

/**
 * What the screens show. The native side (src/android/bridge.c) calls the @JvmStatic functions from
 * the game's thread; Compose state may be written from any thread.
 *
 * There is no launcher on the phone: the game's data is in the APK. The app shows a loading screen
 * while the data is unpacked on the first start, and then the game.
 */
object Host {
    enum class Screen { STARTING, PREPARING, GAME }

    var screen by mutableStateOf(Screen.STARTING)
    var progress by mutableFloatStateOf(0f)     // the unpacking, 0..1
    var progressLine by mutableStateOf("")
    var error by mutableStateOf("")             // when the data cannot be unpacked
    var settingsOpen by mutableStateOf(false)
    var showFps by mutableStateOf(false)
    var aimMode by mutableStateOf(Native.AIM_JOYSTICK)   // the Aiming setting, Native.AIM_* (saved by ThotdActivity)
    var keyboardOpen by mutableStateOf(false)   // the soft keyboard, for the high-score name

    @JvmStatic
    fun onProgress(fraction: Float, line: String) {
        if (screen == Screen.STARTING) screen = Screen.PREPARING
        progress = fraction
        progressLine = line
    }

    @JvmStatic
    fun onFailed(message: String) {
        error = message
        screen = Screen.PREPARING
    }

    @JvmStatic
    fun onGameStarted() {
        screen = Screen.GAME
    }
}
