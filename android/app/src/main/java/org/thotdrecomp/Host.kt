package org.thotdrecomp

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue

/**
 * What the screens show. The native side (src/android/bridge.c) calls the @JvmStatic functions from
 * the game's thread; Compose state may be written from any thread.
 */
object Host {
    enum class Screen { STARTING, LAUNCHER, IMPORTING, GAME }

    var screen by mutableStateOf(Screen.STARTING)
    var ready by mutableStateOf(false)          // the game's files are there
    var note by mutableStateOf("")              // what the launcher says about them
    var progress by mutableFloatStateOf(0f)
    var progressLine by mutableStateOf("")
    var error by mutableStateOf("")
    var settingsOpen by mutableStateOf(false)
    var showFps by mutableStateOf(false)
    var aimDrag by mutableStateOf(true)         // the Aiming setting (saved by ThotdActivity)

    @JvmStatic
    fun onLauncher(ready: Boolean, note: String) {
        this.ready = ready
        this.note = note
        if (screen != Screen.GAME) screen = Screen.LAUNCHER
    }

    @JvmStatic
    fun onProgress(fraction: Float, line: String) {
        if (screen == Screen.LAUNCHER || screen == Screen.STARTING) screen = Screen.IMPORTING
        progress = fraction
        progressLine = line
    }

    @JvmStatic
    fun onImportDone(ok: Boolean, error: String) {
        this.error = if (ok) "" else error
        if (ok) ready = true
        screen = Screen.LAUNCHER
    }

    @JvmStatic
    fun onGameStarted() {
        screen = Screen.GAME
    }
}
