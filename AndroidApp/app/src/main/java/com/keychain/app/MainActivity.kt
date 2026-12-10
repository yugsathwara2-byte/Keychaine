package com.keychain.app

import android.Manifest
import android.content.pm.PackageManager
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Paint
import android.net.Uri
import android.os.Build
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.result.PickVisualMediaRequest
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.core.content.ContextCompat
import kotlinx.coroutines.delay
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.sin

class MainActivity : ComponentActivity() {
    private lateinit var ble: BleManager

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        ble = BleManager(this)
        setContent {
            MaterialTheme(
                colorScheme = darkColorScheme(
                    background = Color(0xFF0B0F17),
                    surface = Color(0xFF131A26),
                    primary = Color(0xFF22D3EE),
                    secondary = Color(0xFF34D399),
                    tertiary = Color(0xFFF472B6)
                )
            ) {
                Surface(modifier = Modifier.fillMaxSize(), color = MaterialTheme.colorScheme.background) {
                    KeychainScreen(ble)
                }
            }
        }
    }

    override fun onDestroy() {
        ble.disconnect()
        super.onDestroy()
    }
}

@Composable
fun KeychainScreen(ble: BleManager) {
    val ctx = LocalContext.current
    val connState by ble.connState.collectAsState()
    val status by ble.status.collectAsState()
    val uploadProgress by ble.uploadProgress.collectAsState()
    val toastMsg by ble.toastMsg.collectAsState()

    var tab by remember { mutableIntStateOf(0) }
    val snackbarHostState = remember { SnackbarHostState() }

    LaunchedEffect(toastMsg) {
        toastMsg?.let {
            snackbarHostState.showSnackbar(it)
            ble.clearToast()
        }
    }

    val perms = remember {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            arrayOf(Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT)
        } else {
            arrayOf(Manifest.permission.ACCESS_FINE_LOCATION)
        }
    }

    val permLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.RequestMultiplePermissions()
    ) { granted ->
        if (granted.values.all { it }) ble.scanAndConnect()
    }

    fun connectWithPerms() {
        val allOk = perms.all { ContextCompat.checkSelfPermission(ctx, it) == PackageManager.PERMISSION_GRANTED }
        if (allOk) ble.scanAndConnect() else permLauncher.launch(perms)
    }

    Scaffold(
        snackbarHost = { SnackbarHost(snackbarHostState) },
        topBar = {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .background(Color(0xFF131A26))
                    .padding(horizontal = 16.dp, vertical = 14.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween
            ) {
                Column {
                    Text("Desk Bot Keychain", fontSize = 20.sp, fontWeight = FontWeight.Bold, color = Color.White)
                    Text(
                        when (connState) {
                            BleConnState.CONNECTED -> "Connected • BLE Active (Internet Kept)"
                            BleConnState.SCANNING -> "Scanning for Keychain-Pet..."
                            BleConnState.CONNECTING -> "Connecting..."
                            BleConnState.DISCONNECTED -> "Disconnected"
                        },
                        fontSize = 12.sp,
                        color = if (connState == BleConnState.CONNECTED) Color(0xFF34D399) else Color(0xFF8B9BB4)
                    )
                }
                Button(
                    onClick = {
                        if (connState == BleConnState.CONNECTED || connState == BleConnState.SCANNING) {
                            ble.disconnect()
                        } else {
                            connectWithPerms()
                        }
                    },
                    colors = ButtonDefaults.buttonColors(
                        containerColor = if (connState == BleConnState.CONNECTED) Color(0xFF2D1518) else Color(0xFF22D3EE),
                        contentColor = if (connState == BleConnState.CONNECTED) Color(0xFFFCA5A5) else Color(0xFF041016)
                    )
                ) {
                    Text(
                        when (connState) {
                            BleConnState.CONNECTED -> "Disconnect"
                            BleConnState.SCANNING -> "Stop"
                            BleConnState.CONNECTING -> "..."
                            BleConnState.DISCONNECTED -> "Connect"
                        },
                        fontWeight = FontWeight.Bold
                    )
                }
            }
        },
        bottomBar = {
            NavigationBar(containerColor = Color(0xFF131A26)) {
                NavigationBarItem(selected = tab == 0, onClick = { tab = 0 }, icon = { Icon(Icons.Default.Face, null) }, label = { Text("Bot") })
                NavigationBarItem(selected = tab == 1, onClick = { tab = 1 }, icon = { Icon(Icons.Default.Schedule, null) }, label = { Text("Clocks") })
                NavigationBarItem(selected = tab == 2, onClick = { tab = 2 }, icon = { Icon(Icons.Default.Timer, null) }, label = { Text("Timer") })
                NavigationBarItem(selected = tab == 3, onClick = { tab = 3 }, icon = { Icon(Icons.Default.PhotoLibrary, null) }, label = { Text("Photos") })
                NavigationBarItem(selected = tab == 4, onClick = { tab = 4 }, icon = { Icon(Icons.Default.DirectionsWalk, null) }, label = { Text("Steps") })
            }
        }
    ) { pad ->
        Box(modifier = Modifier.padding(pad).fillMaxSize().padding(14.dp)) {
            when (tab) {
                0 -> DeskBotTab(ble, status)
                1 -> ClockGalleryTab(ble, status)
                2 -> StopwatchTimerTab(ble, status)
                3 -> ImageGalleryTab(ble, status, uploadProgress)
                4 -> StepsTab(ble, status)
            }
        }
    }
}

private fun colorToRgb565(c: Color): Int {
    val r = (c.red * 255f).toInt().coerceIn(0, 255)
    val g = (c.green * 255f).toInt().coerceIn(0, 255)
    val b = (c.blue * 255f).toInt().coerceIn(0, 255)
    return ((r and 0xF8) shl 8) or ((g and 0xFC) shl 3) or (b shr 3)
}

private fun rgb565ToColor(c565: Int): Color {
    val r = ((c565 shr 11) and 0x1F) * 255 / 31
    val g = ((c565 shr 5) and 0x3F) * 255 / 63
    val b = (c565 and 0x1F) * 255 / 31
    return Color(r, g, b)
}

@Composable
private fun DesignerToggleRow(label: String, checked: Boolean, onChange: (Boolean) -> Unit) {
    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
        Text(label, fontSize = 13.sp, color = Color.White)
        Switch(checked = checked, onCheckedChange = onChange)
    }
}

@Composable
fun DeskBotTab(ble: BleManager, status: KeychainStatus) {
    var alertTitle by remember { mutableStateOf("Reminder") }
    var alertBody by remember { mutableStateOf("Hey!") }

    Column(
        modifier = Modifier.fillMaxSize().verticalScroll(rememberScrollState()),
        verticalArrangement = Arrangement.spacedBy(12.dp)
    ) {
        Card(colors = CardDefaults.cardColors(containerColor = Color(0xFF131A26))) {
            Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Text("DESK BOT / KEYCHAIN MODE", fontSize = 12.sp, fontWeight = FontWeight.Bold, color = Color(0xFF8B9BB4))
                val modes = listOf("Bot", "Clock", "Steps", "Timer", "Photos")
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    modes.forEachIndexed { i, title ->
                        val active = status.mode == i
                        Button(
                            onClick = { ble.sendCommand("MODE:$i") },
                            modifier = Modifier.weight(1f),
                            contentPadding = PaddingValues(horizontal = 2.dp, vertical = 6.dp),
                            colors = ButtonDefaults.buttonColors(
                                containerColor = if (active) Color(0xFF22D3EE) else Color(0xFF1C2638),
                                contentColor = if (active) Color(0xFF041016) else Color.White
                            )
                        ) { Text(title, fontSize = 11.sp, fontWeight = FontWeight.SemiBold, maxLines = 1) }
                    }
                }
            }
        }

        Card(colors = CardDefaults.cardColors(containerColor = Color(0xFF131A26))) {
            Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Text("PET REACTIONS", fontSize = 12.sp, fontWeight = FontWeight.Bold, color = Color(0xFF8B9BB4))
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    val moods = listOf(1 to "Happy", 4 to "Love", 2 to "Dizzy", 3 to "Sleepy")
                    moods.forEach { (id, label) ->
                        Button(
                            onClick = { ble.sendCommand("MOOD:$id") },
                            modifier = Modifier.weight(1f),
                            contentPadding = PaddingValues(4.dp),
                            colors = ButtonDefaults.buttonColors(
                                containerColor = Color(0xFF31162A),
                                contentColor = Color(0xFFF472B6)
                            )
                        ) { Text(label, fontSize = 12.sp) }
                    }
                }
            }
        }

        Card(colors = CardDefaults.cardColors(containerColor = Color(0xFF131A26))) {
            Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text("TOUCH SENSOR (D0) ACTIONS", fontSize = 12.sp, fontWeight = FontWeight.Bold, color = Color(0xFF22D3EE))
                Text("• Single Touch: Pet Mochi / Start-Pause Stopwatch / Next Clock or Photo", fontSize = 11.sp, color = Color(0xFFCBD5E1))
                Text("• Double Touch: Switch Screen (Bot → Clock → Steps → Timer → Photos)", fontSize = 11.sp, color = Color(0xFFCBD5E1))
                Text("• Hold D0 (~1s): Jump to Stopwatch / Reset Timer / Swap 12h↔24h", fontSize = 11.sp, color = Color(0xFFCBD5E1))
            }
        }

        Card(colors = CardDefaults.cardColors(containerColor = Color(0xFF131A26))) {
            Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text("DESK BOT ALERT & FIND BOT", fontSize = 12.sp, fontWeight = FontWeight.Bold, color = Color(0xFF8B9BB4))
                OutlinedTextField(
                    value = alertTitle,
                    onValueChange = { alertTitle = it.take(18) },
                    label = { Text("Alert Title") },
                    singleLine = true,
                    modifier = Modifier.fillMaxWidth()
                )
                OutlinedTextField(
                    value = alertBody,
                    onValueChange = { alertBody = it.take(36) },
                    label = { Text("Message") },
                    singleLine = true,
                    modifier = Modifier.fillMaxWidth()
                )
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    Button(
                        onClick = {
                            val t = alertTitle.replace("|", " ").ifBlank { "Alert" }
                            val b = alertBody.replace("|", " ").ifBlank { "Ping!" }
                            ble.sendCommand("ALERT:$t|$b")
                        },
                        modifier = Modifier.weight(1f)
                    ) {
                        Icon(Icons.Default.Notifications, null, Modifier.size(16.dp))
                        Spacer(Modifier.width(6.dp))
                        Text("Alert")
                    }
                    Button(
                        onClick = { ble.sendCommand("FIND_WATCH") },
                        colors = ButtonDefaults.buttonColors(containerColor = Color(0xFF31162A), contentColor = Color(0xFFF472B6))
                    ) {
                        Icon(Icons.Default.Search, null, Modifier.size(16.dp))
                        Spacer(Modifier.width(4.dp))
                        Text("Find Bot")
                    }
                    OutlinedButton(onClick = { ble.sendCommand("DISMISS_ALERT") }) {
                        Text("Clear")
                    }
                }
            }
        }

        Card(colors = CardDefaults.cardColors(containerColor = Color(0xFF131A26))) {
            Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text("CHARGING & POWER SLEEP", fontSize = 12.sp, fontWeight = FontWeight.Bold, color = Color(0xFF34D399))
                Text(
                    "Sleeps display, MPU-6050 & Bluetooth while charging. Press BOOT or tap Touch Sensor (D0) to wake.",
                    fontSize = 11.sp,
                    color = Color(0xFF94A3B8)
                )
                Button(
                    onClick = { ble.sendCommand("CHARGE_MODE") },
                    modifier = Modifier.fillMaxWidth(),
                    colors = ButtonDefaults.buttonColors(containerColor = Color(0xFF112E24), contentColor = Color(0xFF34D399))
                ) {
                    Icon(Icons.Default.BatteryChargingFull, null, Modifier.size(18.dp))
                    Spacer(Modifier.width(8.dp))
                    Text("Enter Charging Sleep Mode", fontWeight = FontWeight.Bold)
                }
            }
        }
    }
}

@Composable
fun StopwatchTimerTab(ble: BleManager, status: KeychainStatus) {
    var customMin by remember { mutableStateOf("2") }
    var customSec by remember { mutableStateOf("0") }
    var displayMs by remember(status.swMs, status.timerMode) { mutableLongStateOf(status.swMs) }

    LaunchedEffect(status.swMs, status.swRunning, status.timerMode) {
        displayMs = status.swMs
        if (status.swRunning) {
            var last = System.currentTimeMillis()
            while (true) {
                delay(100)
                val now = System.currentTimeMillis()
                val dt = now - last
                last = now
                displayMs = if (status.timerMode) (displayMs - dt).coerceAtLeast(0L) else (displayMs + dt)
            }
        }
    }

    val liveFormatted = if (status.timerMode) {
        val tot = (displayMs + 999L) / 1000L
        String.format("%02d:%02d", tot / 60L, tot % 60L)
    } else {
        val tot = displayMs / 1000L
        val tenths = (displayMs / 100L) % 10L
        String.format("%02d:%02d.%d", (tot / 60L) % 100L, tot % 60L, tenths)
    }

    Column(
        modifier = Modifier.fillMaxSize().verticalScroll(rememberScrollState()),
        verticalArrangement = Arrangement.spacedBy(12.dp)
    ) {
        Card(colors = CardDefaults.cardColors(containerColor = Color(0xFF131A26))) {
            Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(12.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                    Text("STOPWATCH & TIMER", fontSize = 13.sp, fontWeight = FontWeight.Bold, color = Color(0xFF22D3EE))
                    Text(
                        text = (if (status.timerMode) "TIMER" else "STOPWATCH") + if (status.swRunning) " • RUNNING" else " • PAUSED",
                        fontSize = 11.sp,
                        fontWeight = FontWeight.Bold,
                        color = if (status.swRunning) Color(0xFF34D399) else Color(0xFF8B9BB4)
                    )
                }

                Text(
                    text = liveFormatted,
                    fontSize = 44.sp,
                    fontWeight = FontWeight.ExtraBold,
                    color = if (status.swRunning) Color(0xFF34D399) else Color.White
                )

                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    Button(
                        onClick = { ble.sendCommand("SW:MODE") },
                        modifier = Modifier.weight(1f),
                        colors = ButtonDefaults.buttonColors(
                            containerColor = if (!status.timerMode) Color(0xFF22D3EE) else Color(0xFF1C2638),
                            contentColor = if (!status.timerMode) Color(0xFF041016) else Color.White
                        )
                    ) { Text("Stopwatch", fontSize = 12.sp) }
                    Button(
                        onClick = { ble.sendCommand("TIMER:${status.timerSetSec.coerceIn(5, 3600)}") },
                        modifier = Modifier.weight(1f),
                        colors = ButtonDefaults.buttonColors(
                            containerColor = if (status.timerMode) Color(0xFF22D3EE) else Color(0xFF1C2638),
                            contentColor = if (status.timerMode) Color(0xFF041016) else Color.White
                        )
                    ) { Text("Timer (${status.timerSetSec}s)", fontSize = 12.sp) }
                }

                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    Button(
                        onClick = { ble.sendCommand("SW:TOGGLE") },
                        modifier = Modifier.weight(1.4f),
                        colors = ButtonDefaults.buttonColors(
                            containerColor = if (status.swRunning) Color(0xFF2D2212) else Color(0xFF112E24),
                            contentColor = if (status.swRunning) Color(0xFFFBBF24) else Color(0xFF34D399)
                        )
                    ) {
                        Icon(if (status.swRunning) Icons.Default.Pause else Icons.Default.PlayArrow, null, Modifier.size(18.dp))
                        Spacer(Modifier.width(6.dp))
                        Text(if (status.swRunning) "Pause" else "Start", fontWeight = FontWeight.Bold)
                    }
                    Button(
                        onClick = { ble.sendCommand("SW:RESET") },
                        modifier = Modifier.weight(1f),
                        colors = ButtonDefaults.buttonColors(containerColor = Color(0xFF1C2638), contentColor = Color.White)
                    ) { Text("Reset") }
                    Button(
                        onClick = { ble.sendCommand("MODE:3") },
                        modifier = Modifier.weight(1f),
                        colors = ButtonDefaults.buttonColors(containerColor = Color(0xFF172838), contentColor = Color(0xFF22D3EE))
                    ) { Text("Show") }
                }
            }
        }

        Card(colors = CardDefaults.cardColors(containerColor = Color(0xFF131A26))) {
            Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Text("COUNTDOWN TIMER PRESETS", fontSize = 12.sp, fontWeight = FontWeight.Bold, color = Color(0xFF8B9BB4))
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    listOf(30 to "30s", 60 to "1m", 180 to "3m").forEach { (secs, label) ->
                        OutlinedButton(onClick = { ble.sendCommand("TIMER:$secs") }, modifier = Modifier.weight(1f)) { Text(label) }
                    }
                }
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    listOf(300 to "5m", 600 to "10m", 900 to "15m").forEach { (secs, label) ->
                        OutlinedButton(onClick = { ble.sendCommand("TIMER:$secs") }, modifier = Modifier.weight(1f)) { Text(label) }
                    }
                }

                HorizontalDivider(color = Color(0xFF233046))
                Text("CUSTOM TIMER", fontSize = 11.sp, fontWeight = FontWeight.Bold, color = Color(0xFF8B9BB4))
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    OutlinedTextField(
                        value = customMin,
                        onValueChange = { customMin = it.filter { c -> c.isDigit() }.take(2) },
                        label = { Text("Minutes") },
                        singleLine = true,
                        modifier = Modifier.weight(1f)
                    )
                    OutlinedTextField(
                        value = customSec,
                        onValueChange = { customSec = it.filter { c -> c.isDigit() }.take(2) },
                        label = { Text("Seconds") },
                        singleLine = true,
                        modifier = Modifier.weight(1f)
                    )
                }
                Button(
                    onClick = {
                        val m = customMin.toIntOrNull() ?: 0
                        val s = customSec.toIntOrNull() ?: 0
                        val total = (m * 60 + s).coerceIn(5, 3600)
                        ble.sendCommand("TIMER:$total")
                    },
                    modifier = Modifier.fillMaxWidth()
                ) {
                    Icon(Icons.Default.Timer, null, Modifier.size(18.dp))
                    Spacer(Modifier.width(8.dp))
                    Text("Start Custom Countdown", fontWeight = FontWeight.Bold)
                }
            }
        }
    }
}

@Composable
fun ClockGalleryTab(ble: BleManager, status: KeychainStatus) {
    val styles = listOf(
        Triple(0, "Cyber Ring", "60-tick bezel + sweeping cyan arc + digital HH:MM"),
        Triple(1, "Classic Analog", "Minimalist watch hands + 12 hour markers"),
        Triple(2, "Minimal Bold", "Oversized stacked HH / MM + mint progress ring"),
        Triple(3, "Retro Neon", "Magenta/violet double ring + neon cyan digits"),
        Triple(4, "Custom Watch Face", "Your custom layout, colors, rings & photo wallpaper")
    )

    val swatches = listOf(
        Color(0xFF22D3EE),
        Color(0xFF34D399),
        Color(0xFFF472B6),
        Color(0xFFFBBF24),
        Color(0xFFA78BFA),
        Color(0xFFFB7185),
        Color(0xFFFFFFFF),
        Color(0xFF60A5FA)
    )

    var layout by remember(status.customClock) { mutableIntStateOf(status.customClock.layout) }
    var ringStyle by remember(status.customClock) { mutableIntStateOf(status.customClock.ringStyle) }
    var accentColor by remember(status.customClock) { mutableStateOf(rgb565ToColor(status.customClock.color565)) }
    var is12h by remember(status.customClock, status.use12h) { mutableStateOf(status.use12h || status.customClock.is12h) }
    var showDate by remember(status.customClock) { mutableStateOf(status.customClock.showDate) }
    var showSteps by remember(status.customClock) { mutableStateOf(status.customClock.showSteps) }
    var showSeconds by remember(status.customClock) { mutableStateOf(status.customClock.showSeconds) }
    var useBgImage by remember(status.customClock) { mutableStateOf(status.customClock.useBgImage) }

    Column(
        modifier = Modifier.fillMaxSize().verticalScroll(rememberScrollState()),
        verticalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
            Text("WATCH FACE GALLERY", fontSize = 13.sp, fontWeight = FontWeight.Bold, color = Color(0xFF8B9BB4))
            OutlinedButton(onClick = { ble.syncClock() }) {
                Icon(Icons.Default.Sync, null, Modifier.size(16.dp))
                Spacer(Modifier.width(6.dp))
                Text("Sync Time")
            }
        }

        Card(colors = CardDefaults.cardColors(containerColor = Color(0xFF131A26))) {
            Row(
                Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 10.dp),
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalAlignment = Alignment.CenterVertically
            ) {
                Text("TIME FORMAT", fontSize = 11.sp, fontWeight = FontWeight.Bold, color = Color(0xFF8B9BB4), modifier = Modifier.weight(1f))
                Button(
                    onClick = {
                        is12h = false
                        ble.sendCommand("FMT:24")
                    },
                    contentPadding = PaddingValues(horizontal = 12.dp, vertical = 6.dp),
                    colors = ButtonDefaults.buttonColors(
                        containerColor = if (!status.use12h) Color(0xFF22D3EE) else Color(0xFF1C2638),
                        contentColor = if (!status.use12h) Color(0xFF041016) else Color.White
                    )
                ) { Text("24-Hour", fontSize = 12.sp, fontWeight = FontWeight.SemiBold) }
                Button(
                    onClick = {
                        is12h = true
                        ble.sendCommand("FMT:12")
                    },
                    contentPadding = PaddingValues(horizontal = 12.dp, vertical = 6.dp),
                    colors = ButtonDefaults.buttonColors(
                        containerColor = if (status.use12h) Color(0xFF22D3EE) else Color(0xFF1C2638),
                        contentColor = if (status.use12h) Color(0xFF041016) else Color.White
                    )
                ) { Text("12-Hour AM/PM", fontSize = 12.sp, fontWeight = FontWeight.SemiBold) }
            }
        }

        styles.forEach { (id, name, desc) ->
            val selected = status.clockStyle == id && status.mode == 1
            Card(
                modifier = Modifier
                    .fillMaxWidth()
                    .clickable { ble.sendCommand("CLOCK:$id") }
                    .border(if (selected) 2.dp else 1.dp, if (selected) Color(0xFF22D3EE) else Color(0xFF233046), RoundedCornerShape(14.dp)),
                colors = CardDefaults.cardColors(containerColor = if (selected) Color(0xFF122638) else Color(0xFF131A26))
            ) {
                Row(Modifier.padding(12.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                    Canvas(Modifier.size(46.dp)) {
                        val c = when (id) {
                            1 -> Color.White
                            2 -> Color(0xFF34D399)
                            3 -> Color(0xFFF472B6)
                            4 -> accentColor
                            else -> Color(0xFF22D3EE)
                        }
                        drawCircle(Color.Black)
                        drawCircle(c, style = Stroke(width = 5f))
                        if (id == 1 || (id == 4 && layout != 0)) {
                            drawLine(Color.White, center, Offset(center.x, center.y - 14f), strokeWidth = 3.5f)
                            drawLine(c, center, Offset(center.x + 15f, center.y), strokeWidth = 2.5f)
                        }
                    }
                    Column(Modifier.weight(1f)) {
                        Text(name, fontWeight = FontWeight.Bold, fontSize = 14.sp, color = Color.White)
                        Text(desc, fontSize = 11.sp, color = Color(0xFF8B9BB4))
                    }
                    if (selected) {
                        Text("ACTIVE", fontSize = 11.sp, fontWeight = FontWeight.Bold, color = Color(0xFF22D3EE))
                    }
                }
            }
        }

        Card(colors = CardDefaults.cardColors(containerColor = Color(0xFF131A26))) {
            Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Text("CUSTOM CLOCK DESIGNER", fontSize = 12.sp, fontWeight = FontWeight.Bold, color = Color(0xFF22D3EE))

                Box(modifier = Modifier.fillMaxWidth(), contentAlignment = Alignment.Center) {
                    Box(
                        modifier = Modifier
                            .size(156.dp)
                            .clip(CircleShape)
                            .background(if (useBgImage) Color(0xFF192436) else Color.Black)
                            .border(2.dp, accentColor.copy(alpha = 0.7f), CircleShape),
                        contentAlignment = Alignment.Center
                    ) {
                        Canvas(Modifier.fillMaxSize()) {
                            val cx = size.width / 2f
                            val cy = size.height / 2f
                            val rad = size.minDimension / 2f - 8f
                            when (ringStyle) {
                                1 -> for (m in 0 until 60) {
                                    val ang = (m * 6.0 - 90.0) * PI / 180.0
                                    val inner = if (m % 5 == 0) rad - 10f else rad - 5f
                                    drawLine(
                                        color = if (m % 5 == 0) accentColor else Color(0xFF475569),
                                        start = Offset((cx + cos(ang) * inner).toFloat(), (cy + sin(ang) * inner).toFloat()),
                                        end = Offset((cx + cos(ang) * rad).toFloat(), (cy + sin(ang) * rad).toFloat()),
                                        strokeWidth = if (m % 5 == 0) 3f else 1.5f
                                    )
                                }
                                2 -> {
                                    drawCircle(Color(0xFF1E293B), radius = rad, style = Stroke(width = 7f))
                                    drawArc(accentColor, startAngle = -90f, sweepAngle = 215f, useCenter = false, style = Stroke(width = 7f))
                                }
                                3 -> {
                                    drawCircle(accentColor, radius = rad, style = Stroke(width = 3f))
                                    drawCircle(Color(0xFFF472B6), radius = rad - 7f, style = Stroke(width = 2f))
                                }
                            }
                            if (layout == 1 || layout == 2) {
                                drawLine(Color.White, Offset(cx, cy), Offset(cx - rad * 0.42f, cy - rad * 0.25f), strokeWidth = 5f)
                                drawLine(accentColor, Offset(cx, cy), Offset(cx + rad * 0.56f, cy - rad * 0.45f), strokeWidth = 3.5f)
                                if (showSeconds) {
                                    drawLine(Color(0xFFFB7185), Offset(cx, cy), Offset(cx, cy + rad * 0.65f), strokeWidth = 2f)
                                }
                                drawCircle(accentColor, radius = 5f, center = Offset(cx, cy))
                            }
                        }
                        if (layout == 0 || layout == 2) {
                            Column(horizontalAlignment = Alignment.CenterHorizontally) {
                                if (showDate) Text("WED 09", fontSize = 9.sp, color = Color(0xFFCBD5E1))
                                Text(
                                    text = if (is12h) "10:09 AM" else "10:09",
                                    fontSize = if (layout == 0) 24.sp else 15.sp,
                                    fontWeight = FontWeight.ExtraBold,
                                    color = if (layout == 0) accentColor else Color.White,
                                    textAlign = TextAlign.Center
                                )
                                if (showSeconds && layout == 0) Text(":42", fontSize = 11.sp, color = Color(0xFF94A3B8))
                                if (showSteps) Text("${status.steps} STEPS", fontSize = 9.sp, color = Color(0xFF34D399))
                            }
                        }
                    }
                }

                Text("LAYOUT", fontSize = 11.sp, color = Color(0xFF8B9BB4))
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    listOf(0 to "Digital", 1 to "Analog", 2 to "Hybrid").forEach { (id, label) ->
                        Button(
                            onClick = { layout = id },
                            modifier = Modifier.weight(1f),
                            colors = ButtonDefaults.buttonColors(
                                containerColor = if (layout == id) Color(0xFF22D3EE) else Color(0xFF1C2638),
                                contentColor = if (layout == id) Color(0xFF041016) else Color.White
                            )
                        ) { Text(label, fontSize = 12.sp) }
                    }
                }

                Text("RING STYLE", fontSize = 11.sp, color = Color(0xFF8B9BB4))
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    listOf(0 to "None", 1 to "Ticks", 2 to "Arc", 3 to "Neon").forEach { (id, label) ->
                        Button(
                            onClick = { ringStyle = id },
                            modifier = Modifier.weight(1f),
                            contentPadding = PaddingValues(4.dp),
                            colors = ButtonDefaults.buttonColors(
                                containerColor = if (ringStyle == id) Color(0xFF22D3EE) else Color(0xFF1C2638),
                                contentColor = if (ringStyle == id) Color(0xFF041016) else Color.White
                            )
                        ) { Text(label, fontSize = 11.sp) }
                    }
                }

                Text("ACCENT COLOR", fontSize = 11.sp, color = Color(0xFF8B9BB4))
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
                    swatches.forEach { swatch ->
                        val picked = colorToRgb565(swatch) == colorToRgb565(accentColor)
                        Box(
                            Modifier
                                .size(30.dp)
                                .clip(CircleShape)
                                .background(swatch)
                                .border(if (picked) 3.dp else 1.dp, if (picked) Color.White else Color(0xFF334155), CircleShape)
                                .clickable { accentColor = swatch }
                        )
                    }
                }

                DesignerToggleRow("12-Hour Format (AM/PM)", is12h) { is12h = it }
                DesignerToggleRow("Show Date", showDate) { showDate = it }
                DesignerToggleRow("Show Steps", showSteps) { showSteps = it }
                DesignerToggleRow("Show Seconds", showSeconds) { showSeconds = it }
                DesignerToggleRow("Photo Wallpaper Background", useBgImage) { useBgImage = it }

                if (useBgImage && status.images.isNotEmpty()) {
                    Text("SELECT WALLPAPER PHOTO", fontSize = 11.sp, color = Color(0xFF8B9BB4))
                    Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                        status.images.forEachIndexed { idx, img ->
                            val picked = status.galleryIdx == idx
                            OutlinedButton(
                                onClick = { ble.sendCommand("BG:$idx") },
                                modifier = Modifier.fillMaxWidth()
                            ) {
                                Text(
                                    text = if (picked) "✓ $img (Active Wallpaper)" else img,
                                    color = if (picked) Color(0xFF22D3EE) else Color.White,
                                    fontSize = 12.sp
                                )
                            }
                        }
                    }
                }

                Button(
                    onClick = {
                        val c565 = colorToRgb565(accentColor)
                        val cmd = "CUSTOM_CLK:$layout,$c565,$ringStyle,${if (is12h) 1 else 0},${if (showDate) 1 else 0},${if (showSteps) 1 else 0},${if (showSeconds) 1 else 0},${if (useBgImage) 1 else 0}"
                        ble.sendCommand(cmd)
                        ble.sendCommand("CLOCK:4")
                    },
                    modifier = Modifier.fillMaxWidth()
                ) {
                    Text("Apply Custom Clock Face", fontWeight = FontWeight.Bold)
                }
            }
        }
    }
}

@Composable
fun ImageGalleryTab(ble: BleManager, status: KeychainStatus, uploadProgress: Float?) {
    val ctx = LocalContext.current
    var pickedBmp by remember { mutableStateOf<Bitmap?>(null) }
    var imgName by remember { mutableStateOf("pic") }
    var zoom by remember { mutableFloatStateOf(1f) }
    var panX by remember { mutableFloatStateOf(0f) }
    var panY by remember { mutableFloatStateOf(0f) }

    val picker = rememberLauncherForActivityResult(ActivityResultContracts.PickVisualMedia()) { uri: Uri? ->
        uri ?: return@rememberLauncherForActivityResult
        ctx.contentResolver.openInputStream(uri)?.use { stream ->
            val raw = BitmapFactory.decodeStream(stream)
            if (raw != null) {
                pickedBmp = raw
                val minDim = minOf(raw.width, raw.height).toFloat()
                zoom = 240f / minDim
                panX = 0f
                panY = 0f
            }
        }
    }

    val croppedPreview = remember(pickedBmp, zoom, panX, panY) {
        pickedBmp?.let { src -> render240Bitmap(src, zoom, panX, panY) }
    }

    LazyColumn(verticalArrangement = Arrangement.spacedBy(12.dp)) {
        item {
            Card(colors = CardDefaults.cardColors(containerColor = Color(0xFF131A26))) {
                Column(Modifier.padding(14.dp), horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(10.dp)) {
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                        Text("UPLOAD ROUND IMAGE", fontSize = 12.sp, fontWeight = FontWeight.Bold, color = Color(0xFF8B9BB4))
                        Button(onClick = { picker.launch(PickVisualMediaRequest(ActivityResultContracts.PickVisualMedia.ImageOnly)) }) {
                            Text("Pick Photo")
                        }
                    }

                    Box(
                        modifier = Modifier
                            .size(210.dp)
                            .clip(CircleShape)
                            .background(Color.Black)
                            .border(3.dp, Color(0xFF22D3EE), CircleShape)
                            .pointerInput(Unit) {
                                detectDragGestures { change, drag ->
                                    change.consume()
                                    panX += drag.x
                                    panY += drag.y
                                }
                            },
                        contentAlignment = Alignment.Center
                    ) {
                        if (croppedPreview != null) {
                            Image(croppedPreview.asImageBitmap(), contentDescription = null, modifier = Modifier.fillMaxSize())
                        } else {
                            Text("Tap 'Pick Photo' & drag to position", fontSize = 12.sp, color = Color(0xFF8B9BB4))
                        }
                    }

                    if (pickedBmp != null) {
                        val minScale = 240f / minOf(pickedBmp!!.width, pickedBmp!!.height)
                        Text("Zoom", fontSize = 12.sp, color = Color(0xFF8B9BB4))
                        Slider(value = zoom, onValueChange = { zoom = it }, valueRange = (minScale * 0.4f)..(minScale * 3.0f))

                        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                            OutlinedTextField(
                                value = imgName,
                                onValueChange = { imgName = it.take(16) },
                                label = { Text("Name") },
                                singleLine = true,
                                modifier = Modifier.weight(1f)
                            )
                            Button(
                                enabled = uploadProgress == null && croppedPreview != null,
                                onClick = {
                                    croppedPreview?.let { bmp ->
                                        ble.uploadRgb565Image(imgName, bitmapToRgb565(bmp))
                                    }
                                }
                            ) { Text(if (uploadProgress != null) "${(uploadProgress * 100).toInt()}%" else "Send BLE") }
                        }
                    }

                    if (uploadProgress != null) {
                        LinearProgressIndicator(progress = { uploadProgress }, modifier = Modifier.fillMaxWidth())
                    }
                }
            }
        }

        item {
            Text(
                "KEYCHAIN GALLERY (${status.fsUsedKb}/${status.fsTotalKb} KB)",
                fontSize = 12.sp,
                fontWeight = FontWeight.Bold,
                color = Color(0xFF8B9BB4)
            )
        }

        if (status.images.isEmpty()) {
            item { Text("No images saved on keychain yet.", color = Color(0xFF8B9BB4), fontSize = 13.sp) }
        } else {
            itemsIndexed(status.images) { idx, name ->
                val active = status.mode == 4 && status.galleryIdx == idx
                Card(colors = CardDefaults.cardColors(containerColor = Color(0xFF131A26))) {
                    Row(Modifier.fillMaxWidth().padding(10.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.SpaceBetween) {
                        Text(name, color = Color.White, fontWeight = if (active) FontWeight.Bold else FontWeight.Normal, modifier = Modifier.weight(1f))
                        Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                            Button(
                                onClick = { ble.sendCommand("SHOW:$idx") },
                                colors = ButtonDefaults.buttonColors(
                                    containerColor = if (active) Color(0xFF22D3EE) else Color(0xFF1C2638),
                                    contentColor = if (active) Color(0xFF041016) else Color.White
                                )
                            ) { Text("Show") }
                            Button(
                                onClick = { ble.sendCommand("DEL:$name") },
                                colors = ButtonDefaults.buttonColors(containerColor = Color(0xFF2D1518), contentColor = Color(0xFFFCA5A5))
                            ) { Text("Del") }
                        }
                    }
                }
            }
        }
    }
}

@Composable
fun StepsTab(ble: BleManager, status: KeychainStatus) {
    var goalTxt by remember(status.goal) { mutableStateOf(status.goal.toString()) }
    val km = String.format("%.2f", status.steps * 0.00072)
    val kcal = (status.steps * 0.04).toInt()

    val pct = if (status.goal > 0) (status.steps.toFloat() / status.goal.toFloat()).coerceIn(0f, 1f) else 0f

    Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
        Card(colors = CardDefaults.cardColors(containerColor = Color(0xFF131A26))) {
            Column(Modifier.fillMaxWidth().padding(18.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                Text("${status.steps}", fontSize = 44.sp, fontWeight = FontWeight.ExtraBold, color = Color(0xFF34D399))
                Text("STEPS TODAY • GOAL ${status.goal} (${(pct * 100).toInt()}%)", fontSize = 12.sp, color = Color(0xFF8B9BB4))
                Spacer(Modifier.height(10.dp))
                LinearProgressIndicator(progress = { pct }, modifier = Modifier.fillMaxWidth().height(8.dp).clip(RoundedCornerShape(4.dp)))
                Spacer(Modifier.height(10.dp))
                Text("$km km  •  $kcal kcal", fontSize = 15.sp, color = Color(0xFF22D3EE))
            }
        }

        Card(colors = CardDefaults.cardColors(containerColor = Color(0xFF131A26))) {
            Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                OutlinedTextField(
                    value = goalTxt,
                    onValueChange = { goalTxt = it.filter { ch -> ch.isDigit() } },
                    label = { Text("Daily Step Goal") },
                    singleLine = true,
                    modifier = Modifier.fillMaxWidth()
                )
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    Button(onClick = { ble.sendCommand("GOAL:$goalTxt") }, modifier = Modifier.weight(1f)) { Text("Save Goal") }
                    Button(
                        onClick = { ble.sendCommand("RESET_STEPS") },
                        colors = ButtonDefaults.buttonColors(containerColor = Color(0xFF2D1518), contentColor = Color(0xFFFCA5A5))
                    ) { Text("Reset") }
                }
            }
        }
    }
}

private fun render240Bitmap(src: Bitmap, zoom: Float, panX: Float, panY: Float): Bitmap {
    val out = Bitmap.createBitmap(240, 240, Bitmap.Config.ARGB_8888)
    val canvas = Canvas(out)
    canvas.drawColor(android.graphics.Color.BLACK)
    val w = src.width * zoom
    val h = src.height * zoom
    val left = (240f - w) / 2f + panX
    val top = (240f - h) / 2f + panY
    val dst = android.graphics.RectF(left, top, left + w, top + h)
    canvas.drawBitmap(src, null, dst, Paint(Paint.FILTER_BITMAP_FLAG))
    return out
}

private fun bitmapToRgb565(bmp: Bitmap): ByteArray {
    val pixels = IntArray(240 * 240)
    bmp.getPixels(pixels, 0, 240, 0, 0, 240, 240)
    val buf = ByteBuffer.allocate(240 * 240 * 2).order(ByteOrder.LITTLE_ENDIAN)
    for (px in pixels) {
        val r = (px shr 16) and 0xFF
        val g = (px shr 8) and 0xFF
        val b = px and 0xFF
        val rgb565 = ((r and 0xF8) shl 8) or ((g and 0xFC) shl 3) or (b shr 3)
        buf.putShort(rgb565.toShort())
    }
    return buf.array()
}
