package org.thotdrecomp

import android.os.Bundle
import android.view.KeyEvent
import android.view.ViewGroup
import android.widget.FrameLayout
import androidx.compose.ui.platform.ComposeView
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.LifecycleRegistry
import androidx.lifecycle.setViewTreeLifecycleOwner
import androidx.savedstate.SavedStateRegistry
import androidx.savedstate.SavedStateRegistryController
import androidx.savedstate.SavedStateRegistryOwner
import androidx.savedstate.setViewTreeSavedStateRegistryOwner
import org.libsdl.app.SDLActivity

/**
 * SDL's activity (the game draws into its surface, libmain.so: src/android/main.c), with the host's
 * screens in Compose on top of it: the loading screen (the game's data unpacks on the first start),
 * the controls and the settings (Ui.kt).
 *
 * SDLActivity is a plain Activity, and Compose needs a lifecycle and a saved-state registry on its view
 * tree: this class provides both and drives the lifecycle from the activity's own callbacks.
 */
class ThotdActivity : SDLActivity(), LifecycleOwner, SavedStateRegistryOwner {
    private val lifecycleRegistry = LifecycleRegistry(this)
    private val savedState = SavedStateRegistryController.create(this)

    override val lifecycle: Lifecycle get() = lifecycleRegistry
    override val savedStateRegistry: SavedStateRegistry get() = savedState.savedStateRegistry

    override fun getLibraries(): Array<String> = arrayOf("SDL2", "SDL2_ttf", "main")

    override fun onCreate(savedInstanceState: Bundle?) {
        savedState.performAttach()
        savedState.performRestore(savedInstanceState)
        super.onCreate(savedInstanceState)
        lifecycleRegistry.handleLifecycleEvent(Lifecycle.Event.ON_CREATE)
        val prefs = getSharedPreferences("thotd", MODE_PRIVATE)
        // the Aiming setting; before it had three options it was a yes/no, Drag or Touch point
        Host.aimMode = prefs.getInt("aim_mode",
            if (!prefs.contains("aim_drag")) Native.AIM_JOYSTICK
            else if (prefs.getBoolean("aim_drag", true)) Native.AIM_DRAG else Native.AIM_TOUCH)
        val ui = ComposeView(this).apply {
            setViewTreeLifecycleOwner(this@ThotdActivity)
            setViewTreeSavedStateRegistryOwner(this@ThotdActivity)
            setContent { ThotdApp(onAimMode = ::setAimMode) }
        }
        // Over SDL's layout (the game's surface): the content view is a FrameLayout.
        findViewById<ViewGroup>(android.R.id.content).addView(
            ui, FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT))
    }

    override fun onStart() { super.onStart(); lifecycleRegistry.handleLifecycleEvent(Lifecycle.Event.ON_START) }
    override fun onResume() { super.onResume(); lifecycleRegistry.handleLifecycleEvent(Lifecycle.Event.ON_RESUME) }
    override fun onPause() { lifecycleRegistry.handleLifecycleEvent(Lifecycle.Event.ON_PAUSE); super.onPause() }
    override fun onStop() { lifecycleRegistry.handleLifecycleEvent(Lifecycle.Event.ON_STOP); super.onStop() }
    override fun onDestroy() { lifecycleRegistry.handleLifecycleEvent(Lifecycle.Event.ON_DESTROY); super.onDestroy() }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        savedState.performSave(outState)
    }

    /** Back: closes the name entry or the settings, else opens the settings. Not SDL's (it would end the activity). */
    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (event.keyCode == KeyEvent.KEYCODE_BACK) {
            if (event.action == KeyEvent.ACTION_UP) back()
            return true
        }
        return super.dispatchKeyEvent(event)
    }

    /** The Aiming setting (Native.AIM_*): to the game, and saved. The joystick and Drag both move the
     *  cursor by movement (the game's Drag); Touch point puts it under the finger. */
    fun setAimMode(mode: Int) {
        Host.aimMode = mode
        Native.setAimDrag(mode != Native.AIM_TOUCH)
        getSharedPreferences("thotd", MODE_PRIVATE).edit().putInt("aim_mode", mode).apply()
    }

    private fun back() {
        if (Host.screen != Host.Screen.GAME) return
        if (Host.keyboardOpen) Host.keyboardOpen = false
        else Host.settingsOpen = !Host.settingsOpen
    }
}
