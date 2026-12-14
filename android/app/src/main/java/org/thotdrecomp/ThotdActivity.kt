package org.thotdrecomp

import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.provider.OpenableColumns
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
import java.io.File
import java.nio.charset.StandardCharsets
import java.util.Locale

/**
 * SDL's activity (the game draws into its surface, libmain.so: src/android/main.c), with the host's
 * screens in Compose on top of it: the launcher, the import's progress, the controls and the settings
 * (Ui.kt).
 *
 * SDLActivity is a plain Activity, and Compose needs a lifecycle and a saved-state registry on its view
 * tree: this class provides both and drives the lifecycle from the activity's own callbacks.
 *
 * The disc image: the system's file picker, both files selected. The .bin is opened here and its
 * descriptor kept open; the app's copy of the cue sheet names it /proc/self/fd/N, which the native
 * reader duplicates (src/launcher/disc.c). The player's files are only read.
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
        Host.aimDrag = getSharedPreferences("thotd", MODE_PRIVATE).getBoolean("aim_drag", true)
        val ui = ComposeView(this).apply {
            setViewTreeLifecycleOwner(this@ThotdActivity)
            setViewTreeSavedStateRegistryOwner(this@ThotdActivity)
            setContent { ThotdApp(onImport = ::pickDisc, onBack = ::back, onAimDrag = ::setAimDrag) }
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

    /** Back: the settings in the game, leaving on the launcher. Not SDL's (it would end the activity). */
    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (event.keyCode == KeyEvent.KEYCODE_BACK) {
            if (event.action == KeyEvent.ACTION_UP) back()
            return true
        }
        return super.dispatchKeyEvent(event)
    }

    /** The Aiming setting: to the game, and saved. */
    fun setAimDrag(on: Boolean) {
        Host.aimDrag = on
        Native.setAimDrag(on)
        getSharedPreferences("thotd", MODE_PRIVATE).edit().putBoolean("aim_drag", on).apply()
    }

    private fun back() {
        when (Host.screen) {
            Host.Screen.GAME -> Host.settingsOpen = !Host.settingsOpen
            Host.Screen.IMPORTING -> {}                       // the import runs to its end
            else -> Native.request(Native.REQ_QUIT, null)    // SDL_main returns and SDL ends the activity
        }
    }

    private fun pickDisc() {
        val i = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
            addCategory(Intent.CATEGORY_OPENABLE)
            type = "*/*"
            putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true)
        }
        try {
            @Suppress("DEPRECATION")
            startActivityForResult(i, PICK_DISC)
        } catch (e: Exception) {
            Host.error = "This device has no file picker: ${e.message}"
        }
    }

    /* startActivityForResult and this callback: SDLActivity is a plain Activity, without the
     * Activity Result API of a ComponentActivity. */
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        if (requestCode != PICK_DISC) {
            super.onActivityResult(requestCode, resultCode, data)
            return
        }
        if (resultCode != RESULT_OK || data == null) return
        val uris = mutableListOf<Uri>()
        val clip = data.clipData
        if (clip != null) for (k in 0 until clip.itemCount) uris.add(clip.getItemAt(k).uri)
        else data.data?.let { uris.add(it) }
        Thread {
            val cue = prepare(uris)
            if (cue.startsWith("!")) Host.error = cue.substring(1)
            else { Host.error = ""; Native.request(Native.REQ_IMPORT, cue) }
        }.start()
    }

    private fun nameOf(u: Uri): String? = try {
        contentResolver.query(u, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { c ->
            if (c.moveToFirst()) c.getString(0) else null
        }
    } catch (e: Exception) { null }

    /** The app's copy of the cue sheet, with its .bin as an open descriptor; "!message" on a problem. */
    private fun prepare(uris: List<Uri>): String {
        var cue: Uri? = null
        val byName = HashMap<String, Uri>()
        for (u in uris) {
            val n = nameOf(u) ?: continue
            val low = n.lowercase(Locale.ROOT)
            byName[low] = u
            if (low.endsWith(".cue")) cue = u
        }
        if (cue == null) return "!No .cue file was selected. Select both the .cue and the .bin file " +
            "(long-press the first one to select several)."
        val out = StringBuilder()
        var haveBin = false
        try {
            val text = contentResolver.openInputStream(cue)!!.use { String(it.readBytes(), StandardCharsets.ISO_8859_1) }
            for (line in text.lines()) {
                val t = line.trim()
                if (t.regionMatches(0, "FILE", 0, 4, ignoreCase = true)) {
                    val q1 = t.indexOf('"'); val q2 = t.lastIndexOf('"')
                    var name = if (q1 >= 0 && q2 > q1) t.substring(q1 + 1, q2) else t.split(Regex("\\s+")).getOrElse(1) { "" }
                    name = name.substring(maxOf(name.lastIndexOf('/'), name.lastIndexOf('\\')) + 1)
                    val bin = byName[name.lowercase(Locale.ROOT)]
                        ?: return "!The .cue sheet names \"$name\", which was not selected. Select both the .cue and that file."
                    val pfd = contentResolver.openFileDescriptor(bin, "r") ?: return "!Cannot open $name."
                    val fd = pfd.detachFd()   // stays open: the native reader duplicates it
                    out.append("FILE \"/proc/self/fd/").append(fd).append("\" BINARY\n")
                    haveBin = true
                    continue
                }
                if (line.isNotEmpty()) out.append(line).append('\n')
            }
        } catch (e: Exception) {
            return "!Cannot read the disc image: ${e.message}"
        }
        if (!haveBin) return "!The .cue sheet has no FILE line."
        val f = File(cacheDir, "import.cue")
        return try {
            f.writeBytes(out.toString().toByteArray(StandardCharsets.ISO_8859_1)); f.absolutePath
        } catch (e: Exception) { "!Cannot write $f: ${e.message}" }
    }

    companion object { private const val PICK_DISC = 0x7D1 }
}
