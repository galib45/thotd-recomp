package org.thotdrecomp

import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.waitForUpOrCancellation
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import kotlinx.coroutines.delay
import kotlin.math.roundToInt

private val Blood = Color(0xFFC81E1E)
private val Glass = Color(0x99000000)
private val Edge = Color(0x80FFFFFF)

@Composable
fun ThotdApp(onImport: () -> Unit, onBack: () -> Unit, onAimDrag: (Boolean) -> Unit) {
    MaterialTheme(colorScheme = darkColorScheme(primary = Blood, onPrimary = Color.White, secondary = Blood)) {
        when (Host.screen) {
            Host.Screen.STARTING -> Box(Modifier.fillMaxSize().background(Color.Black))
            Host.Screen.LAUNCHER, Host.Screen.IMPORTING -> Launcher(onImport, onBack)
            Host.Screen.GAME -> InGame(onAimDrag)
        }
    }
}

/* ---- the launcher: the game's files, an import from the disc image, Play ---------------- */

@Composable
private fun Launcher(onImport: () -> Unit, onQuit: () -> Unit) {
    val importing = Host.screen == Host.Screen.IMPORTING
    Box(Modifier.fillMaxSize().background(Color.Black), contentAlignment = Alignment.Center) {
        Column(
            Modifier.widthIn(max = 560.dp).padding(24.dp).verticalScroll(rememberScrollState()),
            horizontalAlignment = Alignment.CenterHorizontally,
        ) {
            Text("The House of the Dead", color = Blood, fontSize = 34.sp, fontWeight = FontWeight.Bold)
            Text("static recompilation", color = Color.Gray, fontSize = 14.sp)
            Spacer(Modifier.height(24.dp))
            Surface(shape = RoundedCornerShape(12.dp), color = Color(0xFF1A1A1A), modifier = Modifier.fillMaxWidth()) {
                Column(Modifier.padding(16.dp)) {
                    if (importing) {
                        Text("Copying the game from your disc image: ${(Host.progress * 100).roundToInt()}%",
                            color = Color.White, fontSize = 16.sp)
                        Spacer(Modifier.height(12.dp))
                        LinearProgressIndicator(progress = { Host.progress }, modifier = Modifier.fillMaxWidth().height(8.dp))
                        Spacer(Modifier.height(8.dp))
                        Text(Host.progressLine, color = Color.Gray, fontSize = 12.sp, maxLines = 1)
                    } else {
                        Text(if (Host.ready) "Ready to play." else "No game data yet.", color = Color.White, fontSize = 16.sp)
                        Spacer(Modifier.height(4.dp))
                        Text(Host.note, color = Color.Gray, fontSize = 13.sp)
                    }
                    if (Host.error.isNotEmpty()) {
                        Spacer(Modifier.height(8.dp))
                        Text(Host.error, color = Color(0xFFFF6E5A), fontSize = 13.sp)
                    }
                }
            }
            Spacer(Modifier.height(20.dp))
            Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                OutlinedButton(onClick = onImport, enabled = !importing) {
                    Text(if (Host.ready) "Import again" else "Import disc image")
                }
                Button(onClick = { Native.request(Native.REQ_PLAY, null) }, enabled = Host.ready && !importing,
                    colors = ButtonDefaults.buttonColors(containerColor = Blood)) {
                    Text("Play", fontWeight = FontWeight.Bold)
                }
                TextButton(onClick = onQuit, enabled = !importing) { Text("Quit", color = Color.Gray) }
            }
            if (!Host.ready && !importing) {
                Spacer(Modifier.height(16.dp))
                Text("Import: select both the .cue and the .bin file of your disc image in the file picker " +
                    "(long-press the first one to select several). Your files are only read.",
                    color = Color.Gray, fontSize = 12.sp)
            }
        }
    }
}

/* ---- in the game: the controls and the settings ----------------------------------------- */

@Composable
private fun InGame(onAimDrag: (Boolean) -> Unit) {
    var mode by remember { mutableIntStateOf(Native.MODE_MENU) }
    var fps by remember { mutableStateOf("") }
    LaunchedEffect(Unit) {
        Native.setAimDrag(Host.aimDrag)                // the saved Aiming setting
        while (true) {
            mode = Native.mode()
            if (Host.showFps) fps = Native.fps()
            delay(100)
        }
    }
    val menu = mode != Native.MODE_PLAY
    BoxWithConstraints(Modifier.fillMaxSize()) {
        // the picture is 4:3 and centred; the controls go in the bars beside it when they are wide enough
        val pictureW = minOf(maxWidth, maxHeight * 4f / 3f)
        val pictureH = pictureW * 3f / 4f
        val bar = (maxWidth - pictureW) / 2
        val side = if (bar > 120.dp) bar else 160.dp
        // under the buttons, the whole screen aims: a slide moves the cursor (Drag), or a touch places it (Touch point)
        AimSurface(pictureW, pictureH)
        // left: settings and FPS at the top, Reload at the bottom (a stage only)
        Column(Modifier.align(Alignment.TopStart).width(side).padding(12.dp),
            horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(10.dp)) {
            SmallButton("Settings") { Host.settingsOpen = true }
            SmallButton(if (Host.showFps) "Hide FPS" else "FPS") { Host.showFps = !Host.showFps }
            if (Host.showFps) Text(fps, color = Color.White, fontSize = 13.sp)
        }
        Box(Modifier.align(Alignment.BottomStart).width(side).padding(bottom = 24.dp), contentAlignment = Alignment.Center) {
            AnimatedVisibility(!menu, enter = fadeIn(), exit = fadeOut()) {
                RoundButton("Reload", Native.BTN_RELOAD, 96.dp)
            }
        }
        // right: Pause (a stage) or Start (menus) at the top, Shoot (Click in menus) at the bottom
        Column(Modifier.align(Alignment.TopEnd).width(side).padding(12.dp),
            horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(10.dp)) {
            if (menu) TapButton("Start", Native.BTN_START, small = true)
            else TapButton("Pause", Native.BTN_PAUSE, small = true)
        }
        Box(Modifier.align(Alignment.BottomEnd).width(side).padding(bottom = 24.dp), contentAlignment = Alignment.Center) {
            RoundButton(if (menu) "Click" else "Shoot", Native.BTN_SHOOT, 120.dp, Blood.copy(alpha = 0.55f))
        }
        if (Host.settingsOpen) Settings(onClose = { Host.settingsOpen = false }, onAimDrag = onAimDrag)
    }
}

/** The aiming layer: a finger anywhere off the buttons aims (Native.aim; Drag or Touch point, controls.c).
 * Its place goes as a fraction of the 4:3 picture, beyond 0..1 in the bars. Touching does not fire: Shoot does. */
@Composable
private fun AimSurface(pictureW: androidx.compose.ui.unit.Dp, pictureH: androidx.compose.ui.unit.Dp) {
    val density = LocalDensity.current
    val pw = with(density) { pictureW.toPx() }
    val ph = with(density) { pictureH.toPx() }
    Box(Modifier.fillMaxSize().pointerInput(pw, ph) {
        fun send(phase: Int, p: Offset) {
            val x0 = (size.width - pw) / 2f
            val y0 = (size.height - ph) / 2f
            Native.aim(phase, (p.x - x0) / pw, (p.y - y0) / ph)
        }
        awaitEachGesture {
            val first = awaitFirstDown(requireUnconsumed = false)
            send(Native.AIM_DOWN, first.position)
            var last = first.position
            var how = Native.AIM_UP
            while (true) {
                val e = awaitPointerEvent()
                val c = e.changes.firstOrNull { it.id == first.id }
                if (c == null) { how = Native.AIM_LOST; break }     // an event without the finger (logged)
                if (!c.pressed) break
                if (c.position != c.previousPosition) { last = c.position; send(Native.AIM_MOVE, c.position) }
            }
            send(how, last)                                        // the finger's last place, for the log
        }
    })
}

@Composable
private fun SmallButton(text: String, onClick: () -> Unit) {
    Box(Modifier.size(128.dp, 44.dp).background(Glass, RoundedCornerShape(10.dp)).border(1.5.dp, Edge, RoundedCornerShape(10.dp))
        .pointerInput(Unit) { awaitEachGesture { awaitFirstDown(); if (waitForUpOrCancellation() != null) onClick() } },
        contentAlignment = Alignment.Center) {
        Text(text, color = Color.White, fontSize = 16.sp)
    }
}

/** A button that holds a game button down while the finger is on it. */
@Composable
private fun TapButton(text: String, id: Int, small: Boolean) {
    var down by remember { mutableStateOf(false) }
    Box(Modifier.size(if (small) 128.dp else 96.dp, 44.dp)
        .background(if (down) Color(0xCC444444) else Glass, RoundedCornerShape(10.dp))
        .border(1.5.dp, Edge, RoundedCornerShape(10.dp))
        .pointerInput(id) { holdGesture(id) { down = it } },
        contentAlignment = Alignment.Center) {
        Text(text, color = Color.White, fontSize = 16.sp)
    }
}

@Composable
private fun RoundButton(text: String, id: Int, size: androidx.compose.ui.unit.Dp, fill: Color = Glass) {
    var down by remember { mutableStateOf(false) }
    Box(Modifier.size(size).background(if (down) Color(0xCCFFFFFF).copy(alpha = 0.35f) else fill, CircleShape)
        .border(2.dp, Edge, CircleShape)
        .pointerInput(id) { holdGesture(id) { down = it } },
        contentAlignment = Alignment.Center) {
        Text(text, color = Color.White, fontSize = if (size > 90.dp) 20.sp else 15.sp, fontWeight = FontWeight.Bold)
    }
}

/** Down on touch, up on lift: Native.button for the whole hold. */
private suspend fun androidx.compose.ui.input.pointer.PointerInputScope.holdGesture(id: Int, shown: (Boolean) -> Unit) {
    awaitEachGesture {
        awaitFirstDown(requireUnconsumed = false).consume()
        shown(true)
        Native.button(id, true)
        waitForUpOrCancellation()          // a lift or a cancel: either way the button comes up
        Native.button(id, false)
        shown(false)
    }
}

@Composable
private fun Settings(onClose: () -> Unit, onAimDrag: (Boolean) -> Unit) {
    var tick by remember { mutableIntStateOf(0) }     // re-read the values after a change
    LaunchedEffect(Unit) { while (true) { delay(250); tick++ } }
    Box(Modifier.fillMaxSize().background(Color(0x88000000))
        .pointerInput(Unit) { awaitEachGesture { awaitFirstDown().consume() } },   // the game gets no input meanwhile
        contentAlignment = Alignment.Center) {
        Surface(shape = RoundedCornerShape(16.dp), color = Color(0xEE161616), modifier = Modifier.widthIn(max = 560.dp)) {
            Column(Modifier.padding(20.dp)) {
                Text("Settings", color = Color.White, fontSize = 22.sp, fontWeight = FontWeight.Bold)
                Spacer(Modifier.height(12.dp))
                val n = Native.settingCount()
                for (row in 0 until n) {
                    val value = remember(tick, row) { Native.settingValue(row) }
                    val help = remember(tick, row) { Native.settingHelp(row) }
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Text(Native.settingTitle(row), color = Color.White, fontSize = 18.sp, modifier = Modifier.width(110.dp))
                        TextButton(onClick = { Native.settingStep(row, -1); tick++ }) { Text("<", fontSize = 20.sp) }
                        Text(value, color = Color.White, fontSize = 18.sp,
                            modifier = Modifier.width(90.dp), fontWeight = FontWeight.Bold)
                        TextButton(onClick = { Native.settingStep(row, 1); tick++ }) { Text(">", fontSize = 20.sp) }
                    }
                    Text(help, color = Color.Gray, fontSize = 13.sp)
                    Spacer(Modifier.height(10.dp))
                }
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text("Aiming", color = Color.White, fontSize = 18.sp, modifier = Modifier.width(110.dp))
                    TextButton(onClick = { onAimDrag(!Host.aimDrag) }) { Text("<", fontSize = 20.sp) }
                    Text(if (Host.aimDrag) "drag" else "touch point", color = Color.White, fontSize = 18.sp,
                        modifier = Modifier.width(120.dp), fontWeight = FontWeight.Bold)
                    TextButton(onClick = { onAimDrag(!Host.aimDrag) }) { Text(">", fontSize = 20.sp) }
                }
                Text(if (Host.aimDrag) "Slide anywhere off the buttons: the crosshair moves as far as your finger, from where it is."
                     else "The crosshair goes to where you touch the picture, and follows your finger.",
                    color = Color.Gray, fontSize = 13.sp)
                Spacer(Modifier.height(10.dp))
                Text("Shoot fires, Click clicks, Reload reloads. Back opens and closes this.", color = Color.Gray, fontSize = 12.sp)
                Spacer(Modifier.height(12.dp))
                Button(onClick = onClose, colors = ButtonDefaults.buttonColors(containerColor = Blood)) { Text("Close") }
            }
        }
    }
}
