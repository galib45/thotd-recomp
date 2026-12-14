package org.thotdrecomp

import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsPressedAsState
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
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
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalSoftwareKeyboardController
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.text.TextRange
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.TextFieldValue
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import kotlinx.coroutines.delay

private val Blood = Color(0xFFC81E1E)
private val Glass = Color(0x99000000)
private val Edge = Color(0x80FFFFFF)

/** The one look for every control: a translucent glass button with a thin edge. Accent: the main action. */
private val ControlShape = RoundedCornerShape(10.dp)
private val ControlBorder = BorderStroke(1.5.dp, Edge)
private val ControlPadding = PaddingValues(0.dp)
private val ControlSize = Modifier.width(128.dp).height(44.dp)

@Composable
fun ThotdApp(onAimMode: (Int) -> Unit) {
    MaterialTheme(colorScheme = darkColorScheme(primary = Blood, onPrimary = Color.White, secondary = Blood)) {
        when (Host.screen) {
            Host.Screen.STARTING -> Box(Modifier.fillMaxSize().background(Color.Black))
            Host.Screen.PREPARING -> Preparing()
            Host.Screen.GAME -> InGame(onAimMode)
        }
    }
}

/* ---- the loading screen: the game's data unpacks on the first start --------------------- */

@Composable
private fun Preparing() {
    Box(Modifier.fillMaxSize().background(Color.Black), contentAlignment = Alignment.Center) {
        Column(Modifier.widthIn(max = 480.dp).padding(24.dp), horizontalAlignment = Alignment.CenterHorizontally) {
            Image(painter = painterResource(R.drawable.logo), contentDescription = "THOTD Recomp",
                modifier = Modifier.size(120.dp))
            Spacer(Modifier.height(16.dp))
            Text("THOTD Recomp", color = Color.White, fontSize = 26.sp, fontWeight = FontWeight.Bold)
            Spacer(Modifier.height(20.dp))
            if (Host.error.isNotEmpty()) {
                Text(Host.error, color = Color(0xFFFF6E5A), fontSize = 15.sp, textAlign = TextAlign.Center)
            } else {
                Text(Host.progressLine.ifEmpty { "Preparing the game (first start only)" },
                    color = Color.Gray, fontSize = 14.sp, textAlign = TextAlign.Center)
                Spacer(Modifier.height(12.dp))
                LinearProgressIndicator(progress = { Host.progress }, modifier = Modifier.fillMaxWidth().height(8.dp))
            }
        }
    }
}

/* ---- in the game: the controls and the settings ----------------------------------------- */

@Composable
private fun InGame(onAimMode: (Int) -> Unit) {
    var mode by remember { mutableIntStateOf(Native.MODE_MENU) }
    var fps by remember { mutableStateOf("") }
    LaunchedEffect(Unit) {
        Native.setAimDrag(Host.aimMode != Native.AIM_TOUCH)    // the saved Aiming setting
        while (true) {
            mode = Native.mode()
            if (Host.showFps) fps = Native.fps()
            delay(100)
        }
    }
    val menu = mode != Native.MODE_PLAY
    val joystick = Host.aimMode == Native.AIM_JOYSTICK
    BoxWithConstraints(Modifier.fillMaxSize()) {
        // the picture is 4:3 and centred; the controls go in the bars beside it when they are wide enough
        val pictureW = minOf(maxWidth, maxHeight * 4f / 3f)
        val pictureH = pictureW * 3f / 4f
        val bar = (maxWidth - pictureW) / 2
        val side = if (bar > 120.dp) bar else 160.dp
        // Drag and Touch point: under the buttons, the whole screen aims. The joystick leaves the picture alone.
        if (!joystick) AimSurface(pictureW, pictureH)

        // left: settings, FPS and the keyboard at the top; the joystick (or Reload) at the bottom
        Column(Modifier.align(Alignment.TopStart).width(side).padding(12.dp),
            horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(10.dp)) {
            ActionButton("Settings", ControlSize) { Host.settingsOpen = true }
            ActionButton(if (Host.showFps) "Hide FPS" else "FPS", ControlSize) { Host.showFps = !Host.showFps }
            if (Host.showFps) Text(fps, color = Color.White, fontSize = 13.sp)
        }
        Box(Modifier.align(Alignment.BottomStart).width(side).padding(bottom = 20.dp), contentAlignment = Alignment.Center) {
            if (joystick) Joystick(minOf(side - 20.dp, 150.dp))
            else AnimatedVisibility(!menu, enter = fadeIn(), exit = fadeOut()) {
                HoldButton("Reload", Native.BTN_RELOAD, Modifier.size(96.dp), round = true)
            }
        }

        // right: Pause (a stage) or Start (menus) and the keyboard at the top; Reload (with the joystick, a stage)
        // in the middle; Shoot (Click in menus) at the bottom
        Column(Modifier.align(Alignment.TopEnd).width(side).padding(12.dp),
            horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(10.dp)) {
            if (menu) HoldButton("Start", Native.BTN_START, ControlSize)
            else HoldButton("Pause", Native.BTN_PAUSE, ControlSize)
            ActionButton("Keyboard", ControlSize) { Host.keyboardOpen = !Host.keyboardOpen }
        }
        if (joystick) Box(Modifier.align(Alignment.CenterEnd).width(side).padding(top = 8.dp), contentAlignment = Alignment.Center) {
            AnimatedVisibility(!menu, enter = fadeIn(), exit = fadeOut()) {
                HoldButton("Reload", Native.BTN_RELOAD, Modifier.size(80.dp), round = true)
            }
        }
        Box(Modifier.align(Alignment.BottomEnd).width(side).padding(bottom = 24.dp), contentAlignment = Alignment.Center) {
            HoldButton(if (menu) "Click" else "Shoot", Native.BTN_SHOOT, Modifier.size(120.dp), round = true, accent = true)
        }

        if (Host.keyboardOpen) NameEntry(Modifier.align(Alignment.TopCenter).padding(top = 10.dp),
            onClose = { Host.keyboardOpen = false })
        if (Host.settingsOpen) Settings(onClose = { Host.settingsOpen = false }, onAimMode = onAimMode)
    }
}

/** A control that acts on a tap (the settings, the FPS, the keyboard): the same look as HoldButton. */
@Composable
private fun ActionButton(text: String, modifier: Modifier, onClick: () -> Unit) {
    OutlinedButton(
        onClick = onClick,
        modifier = modifier,
        shape = ControlShape,
        colors = ButtonDefaults.outlinedButtonColors(containerColor = Glass, contentColor = Color.White),
        border = ControlBorder,
        contentPadding = ControlPadding,
    ) {
        Text(text, fontSize = 16.sp)
    }
}

/** A control the game reads as a held button: down while the finger is on it (Native.button), up when
 *  it lifts. Built on Material's Button, whose pressed state comes from its interaction source. */
@Composable
private fun HoldButton(text: String, id: Int, modifier: Modifier, round: Boolean = false, accent: Boolean = false) {
    val source = remember { MutableInteractionSource() }
    val pressed by source.collectIsPressedAsState()
    LaunchedEffect(pressed) { Native.button(id, pressed) }
    DisposableEffect(id) { onDispose { Native.button(id, false) } }   // leaves the stage while held: let go
    Button(
        onClick = {},                                                  // the press is the input; there is no tap
        modifier = modifier,
        interactionSource = source,
        shape = if (round) CircleShape else ControlShape,
        colors = ButtonDefaults.buttonColors(
            containerColor = if (accent) Blood.copy(alpha = 0.55f) else Glass,
            contentColor = Color.White),
        border = ControlBorder,
        contentPadding = ControlPadding,
    ) {
        Text(text, fontSize = if (round && accent) 20.sp else 16.sp, fontWeight = FontWeight.Bold)
    }
}

/** How far the cursor goes for the knob's full throw (the ring's radius), in game pixels, on both axes.
 *  The finger may go on past the ring; the cursor follows it there too. */
private const val JOYSTICK_REACH = 240f

/** The joystick: the cursor moves by as much as the knob moves from where the thumb went down (the
 *  game's Drag, Native.aim), so a knob held still holds the cursor still; nothing repeats. Letting go
 *  leaves the cursor where it is and the knob springs back. */
@Composable
private fun Joystick(size: Dp) {
    var knob by remember { mutableStateOf(Offset.Zero) }
    Box(Modifier.size(size).pointerInput(Unit) {
        val radius = this.size.width / 2f
        awaitEachGesture {
            val first = awaitFirstDown(requireUnconsumed = false)
            first.consume()
            val start = first.position
            var f = Offset.Zero
            var how = Native.AIM_UP
            Native.aim(Native.AIM_DOWN, 0f, 0f)
            while (true) {
                val e = awaitPointerEvent()
                val c = e.changes.firstOrNull { it.id == first.id }
                if (c == null) { how = Native.AIM_LOST; break }
                if (!c.pressed) break
                c.consume()
                val d = c.position - start
                val len = d.getDistance()
                knob = if (len > radius) d * (radius / len) else d
                // fractions of the picture (Native.aim's units): JOYSTICK_REACH game pixels a radius, 640x480
                f = Offset(d.x / radius * JOYSTICK_REACH / 640f, d.y / radius * JOYSTICK_REACH / 480f)
                Native.aim(Native.AIM_MOVE, f.x, f.y)
            }
            knob = Offset.Zero
            Native.aim(how, f.x, f.y)
        }
    }) {
        Canvas(Modifier.fillMaxSize()) {
            val r = this.size.minDimension / 2f
            drawCircle(Glass, radius = r)
            drawCircle(Edge, radius = r - 1.dp.toPx(), style = Stroke(2.dp.toPx()))
            drawCircle(Color(0x88FFFFFF), radius = r * 0.36f, center = center + knob)
            drawCircle(Edge, radius = r * 0.36f, center = center + knob, style = Stroke(1.5.dp.toPx()))
        }
    }
}

/** The high-score name: the soft keyboard, each key going to the game as a key press (Native.type).
 *  The keyboard covers the game's own name field, so what was typed shows here too, at the top.
 *  The text field itself is never shown; it only takes the keyboard's input. */
@Composable
private fun NameEntry(modifier: Modifier, onClose: () -> Unit) {
    val sentinel = " "                     // a character the keyboard's Backspace can delete
    val focus = remember { FocusRequester() }
    val keyboard = LocalSoftwareKeyboardController.current
    var typed by remember { mutableStateOf("") }
    var value by remember { mutableStateOf(TextFieldValue(sentinel, TextRange(sentinel.length))) }
    LaunchedEffect(Unit) { focus.requestFocus(); keyboard?.show() }
    fun done() { Native.type(13); keyboard?.hide(); onClose() }
    Box(modifier) {
        Surface(shape = RoundedCornerShape(12.dp), color = Color(0xEE161616)) {
            Row(Modifier.padding(start = 16.dp, end = 6.dp, top = 4.dp, bottom = 4.dp), verticalAlignment = Alignment.CenterVertically) {
                Text("Name:  ", color = Color.Gray, fontSize = 18.sp)
                Text(typed + "_", color = Color.White, fontSize = 20.sp, fontWeight = FontWeight.Bold,
                    modifier = Modifier.widthIn(min = 120.dp))
                BasicTextField(
                    value = value,
                    onValueChange = { v ->
                        val old = value.text
                        val t = v.text
                        var p = 0
                        while (p < old.length && p < t.length && old[p] == t[p]) p++
                        repeat(old.length - p) { Native.type(8); typed = typed.dropLast(1) }
                        for (ch in t.substring(p)) {
                            if (ch == '\n') { done(); return@BasicTextField }
                            Native.type(ch.code)
                            if (ch.isLetterOrDigit() || ch == ' ' || ch == '.' || ch == '-' || ch == '!') typed += ch
                        }
                        value = TextFieldValue(sentinel, TextRange(sentinel.length))
                    },
                    singleLine = true,
                    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password, autoCorrectEnabled = false,
                        imeAction = ImeAction.Done),
                    keyboardActions = KeyboardActions(onDone = { done() }),
                    modifier = Modifier.size(1.dp).focusRequester(focus),
                )
                TextButton(onClick = { done() }) { Text("Enter", color = Blood, fontWeight = FontWeight.Bold) }
                TextButton(onClick = { keyboard?.hide(); onClose() }) { Text("Close", color = Color.Gray) }
            }
        }
    }
}

/** The aiming layer: a finger anywhere off the buttons aims (Native.aim; Drag or Touch point, controls.c).
 *  Its place goes as a fraction of the 4:3 picture, beyond 0..1 in the bars. Touching does not fire: Shoot does. */
@Composable
private fun AimSurface(pictureW: Dp, pictureH: Dp) {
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
private fun Settings(onClose: () -> Unit, onAimMode: (Int) -> Unit) {
    var tick by remember { mutableIntStateOf(0) }     // re-read the values after a change
    LaunchedEffect(Unit) { while (true) { delay(250); tick++ } }
    // A Compose dialog: it scrims the game and takes the touches meanwhile (the game gets no input),
    // and Back (ThotdActivity.back) closes it, as before.
    Dialog(onDismissRequest = onClose, properties = DialogProperties(usePlatformDefaultWidth = false)) {
        Surface(shape = RoundedCornerShape(16.dp), color = Color(0xEE161616), modifier = Modifier.widthIn(max = 560.dp).padding(16.dp)) {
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
                    TextButton(onClick = { onAimMode((Host.aimMode + 2) % 3) }) { Text("<", fontSize = 20.sp) }
                    Text(when (Host.aimMode) { Native.AIM_JOYSTICK -> "joystick"; Native.AIM_DRAG -> "drag"; else -> "touch point" },
                        color = Color.White, fontSize = 18.sp, modifier = Modifier.width(120.dp), fontWeight = FontWeight.Bold)
                    TextButton(onClick = { onAimMode((Host.aimMode + 1) % 3) }) { Text(">", fontSize = 20.sp) }
                }
                Text(when (Host.aimMode) {
                        Native.AIM_JOYSTICK -> "The stick at the bottom left: the crosshair moves as far as you push it, and stops when you hold still."
                        Native.AIM_DRAG -> "Slide anywhere off the buttons: the crosshair moves as far as your finger, from where it is."
                        else -> "The crosshair goes to where you touch the picture, and follows your finger."
                    }, color = Color.Gray, fontSize = 13.sp)
                Spacer(Modifier.height(10.dp))
                Text("Shoot fires, Click clicks, Reload reloads. Back opens and closes this.", color = Color.Gray, fontSize = 12.sp)
                Spacer(Modifier.height(12.dp))
                Button(onClick = onClose, colors = ButtonDefaults.buttonColors(containerColor = Blood)) { Text("Close") }
            }
        }
    }
}
