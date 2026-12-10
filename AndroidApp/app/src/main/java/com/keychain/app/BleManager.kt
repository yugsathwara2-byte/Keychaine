package com.keychain.app

import android.annotation.SuppressLint
import android.bluetooth.*
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanFilter
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.Context
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.ParcelUuid
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import org.json.JSONObject
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.ArrayDeque
import java.util.UUID

data class CustomClockConfig(
    val layout: Int = 0,
    val color565: Int = 0x07FF,
    val ringStyle: Int = 2,
    val is12h: Boolean = false,
    val showDate: Boolean = true,
    val showSteps: Boolean = true,
    val showSeconds: Boolean = true,
    val useBgImage: Boolean = false
)

data class KeychainStatus(
    val mode: Int = 0,
    val clockStyle: Int = 0,
    val use12h: Boolean = false,
    val swRunning: Boolean = false,
    val timerMode: Boolean = false,
    val swMs: Long = 0L,
    val timerSetSec: Int = 60,
    val customClock: CustomClockConfig = CustomClockConfig(),
    val steps: Int = 0,
    val goal: Int = 5000,
    val galleryIdx: Int = 0,
    val fsUsedKb: Int = 0,
    val fsTotalKb: Int = 0,
    val images: List<String> = emptyList()
)

enum class BleConnState {
    DISCONNECTED, SCANNING, CONNECTING, CONNECTED
}

@SuppressLint("MissingPermission")
class BleManager(private val context: Context) {

    companion object {
        val SERVICE_UUID: UUID     = UUID.fromString("4fafc201-1fb5-459e-8fcc-c5c9c331914b")
        val CHAR_CMD_UUID: UUID    = UUID.fromString("beb5483e-36e1-4688-b7f5-ea07361b26a8")
        val CHAR_STATUS_UUID: UUID = UUID.fromString("1c95d5e3-d8f7-413a-bf3d-7a2e5d7be87e")
        val CHAR_IMG_UUID: UUID    = UUID.fromString("d4e0e0d0-1a2b-11e9-ab14-d663bd873d93")
        val CCCD_UUID: UUID        = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb")
    }

    private val btManager = context.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager
    private val btAdapter: BluetoothAdapter? get() = btManager.adapter

    private val _connState = MutableStateFlow(BleConnState.DISCONNECTED)
    val connState: StateFlow<BleConnState> = _connState

    private val _status = MutableStateFlow(KeychainStatus())
    val status: StateFlow<KeychainStatus> = _status

    private val _uploadProgress = MutableStateFlow<Float?>(null)
    val uploadProgress: StateFlow<Float?> = _uploadProgress

    private val _toastMsg = MutableStateFlow<String?>(null)
    val toastMsg: StateFlow<String?> = _toastMsg

    private var gatt: BluetoothGatt? = null
    private var charCmd: BluetoothGattCharacteristic? = null
    private var charStatus: BluetoothGattCharacteristic? = null
    private var charImg: BluetoothGattCharacteristic? = null
    private var negotiatedMtu = 23

    private val mainHandler = Handler(Looper.getMainLooper())

    private data class WriteOp(
        val char: BluetoothGattCharacteristic? = null,
        val desc: BluetoothGattDescriptor? = null,
        val data: ByteArray,
        var retries: Int = 0,
        val onDone: (() -> Unit)? = null
    )

    private val writeQueue = ArrayDeque<WriteOp>()
    private var writeInFlight = false

    private val scanCallback = object : ScanCallback() {
        override fun onScanResult(callbackType: Int, result: ScanResult) {
            val name = result.device.name ?: result.scanRecord?.deviceName ?: ""
            if (name == "Keychain-Pet" || result.scanRecord?.serviceUuids?.any { it.uuid == SERVICE_UUID } == true) {
                stopScan()
                connectDevice(result.device)
            }
        }

        override fun onScanFailed(errorCode: Int) {
            _connState.value = BleConnState.DISCONNECTED
            _toastMsg.value = "BLE Scan failed ($errorCode)"
        }
    }

    fun clearToast() { _toastMsg.value = null }

    fun scanAndConnect() {
        val adapter = btAdapter
        if (adapter == null || !adapter.isEnabled) {
            _toastMsg.value = "Please turn on Bluetooth"
            return
        }
        val scanner = adapter.bluetoothLeScanner ?: return
        _connState.value = BleConnState.SCANNING

        val filter = ScanFilter.Builder().setServiceUuid(ParcelUuid(SERVICE_UUID)).build()
        val settings = ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build()
        scanner.startScan(listOf(filter), settings, scanCallback)
    }

    fun stopScan() {
        btAdapter?.bluetoothLeScanner?.stopScan(scanCallback)
    }

    fun disconnect() {
        stopScan()
        synchronized(writeQueue) {
            writeQueue.clear()
            writeInFlight = false
        }
        gatt?.disconnect()
        gatt?.close()
        gatt = null
        _connState.value = BleConnState.DISCONNECTED
        _uploadProgress.value = null
    }

    private fun connectDevice(device: BluetoothDevice) {
        _connState.value = BleConnState.CONNECTING
        gatt = device.connectGatt(context, false, gattCallback, BluetoothDevice.TRANSPORT_LE)
    }

    private val gattCallback = object : BluetoothGattCallback() {
        override fun onConnectionStateChange(g: BluetoothGatt, status: Int, newState: Int) {
            if (newState == BluetoothProfile.STATE_CONNECTED) {
                negotiatedMtu = 23
                g.requestMtu(517)
            } else if (newState == BluetoothProfile.STATE_DISCONNECTED) {
                g.close()
                gatt = null
                charCmd = null
                charStatus = null
                charImg = null
                synchronized(writeQueue) {
                    writeQueue.clear()
                    writeInFlight = false
                }
                _uploadProgress.value = null
                _connState.value = BleConnState.DISCONNECTED
            }
        }

        override fun onMtuChanged(g: BluetoothGatt, mtu: Int, status: Int) {
            if (status == BluetoothGatt.GATT_SUCCESS) {
                negotiatedMtu = mtu
            }
            g.discoverServices()
        }

        override fun onServicesDiscovered(g: BluetoothGatt, status: Int) {
            if (status != BluetoothGatt.GATT_SUCCESS) return
            val svc = g.getService(SERVICE_UUID) ?: return
            charCmd = svc.getCharacteristic(CHAR_CMD_UUID)
            charStatus = svc.getCharacteristic(CHAR_STATUS_UUID)
            charImg = svc.getCharacteristic(CHAR_IMG_UUID)

            _connState.value = BleConnState.CONNECTED

            // Enable notifications on CHAR_STATUS, then sync real-time clock (which triggers a status notify)
            charStatus?.let { st ->
                g.setCharacteristicNotification(st, true)
                st.getDescriptor(CCCD_UUID)?.let { desc ->
                    enqueueOp(WriteOp(desc = desc, data = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE) {
                        syncClock()
                    })
                }
            }
        }

        @Deprecated("Deprecated in API 33")
        override fun onCharacteristicRead(g: BluetoothGatt, c: BluetoothGattCharacteristic, status: Int) {
            if (status == BluetoothGatt.GATT_SUCCESS && c.uuid == CHAR_STATUS_UUID) {
                c.value?.let { parseStatus(it) }
            }
        }

        override fun onCharacteristicRead(g: BluetoothGatt, c: BluetoothGattCharacteristic, value: ByteArray, status: Int) {
            if (status == BluetoothGatt.GATT_SUCCESS && c.uuid == CHAR_STATUS_UUID) {
                parseStatus(value)
            }
        }

        @Deprecated("Deprecated in API 33")
        override fun onCharacteristicChanged(g: BluetoothGatt, c: BluetoothGattCharacteristic) {
            if (c.uuid == CHAR_STATUS_UUID) {
                c.value?.let { parseStatus(it) }
            }
        }

        override fun onCharacteristicChanged(g: BluetoothGatt, c: BluetoothGattCharacteristic, value: ByteArray) {
            if (c.uuid == CHAR_STATUS_UUID) {
                parseStatus(value)
            }
        }

        override fun onCharacteristicWrite(g: BluetoothGatt, c: BluetoothGattCharacteristic, status: Int) {
            finishCurrentOp(status)
        }

        override fun onDescriptorWrite(g: BluetoothGatt, d: BluetoothGattDescriptor, status: Int) {
            finishCurrentOp(status)
        }
    }

    private fun parseStatus(bytes: ByteArray) {
        try {
            val obj = JSONObject(String(bytes, Charsets.UTF_8))
            val arr = obj.optJSONArray("imgs")
            val list = mutableListOf<String>()
            if (arr != null) {
                for (i in 0 until arr.length()) list.add(arr.getString(i))
            }
            val cclkStr = obj.optString("cclk", "0,2047,2,0,1,1,1,0")
            val cParts = cclkStr.split(",")
            val customClock = if (cParts.size >= 8) {
                CustomClockConfig(
                    layout = cParts[0].toIntOrNull()?.coerceIn(0, 2) ?: 0,
                    color565 = cParts[1].toIntOrNull() ?: 0x07FF,
                    ringStyle = cParts[2].toIntOrNull()?.coerceIn(0, 3) ?: 2,
                    is12h = cParts[3].toIntOrNull() == 1,
                    showDate = cParts[4].toIntOrNull() != 0,
                    showSteps = cParts[5].toIntOrNull() != 0,
                    showSeconds = cParts[6].toIntOrNull() != 0,
                    useBgImage = cParts[7].toIntOrNull() == 1
                )
            } else {
                CustomClockConfig()
            }
            _status.value = KeychainStatus(
                mode = obj.optInt("mode", 0),
                clockStyle = obj.optInt("clock", 0),
                use12h = obj.optInt("fmt12", 0) == 1,
                swRunning = obj.optInt("swRun", 0) == 1,
                timerMode = obj.optInt("tMode", 0) == 1,
                swMs = obj.optLong("swMs", 0L),
                timerSetSec = obj.optInt("tSet", 60),
                customClock = customClock,
                steps = obj.optInt("steps", 0),
                goal = obj.optInt("goal", 5000),
                galleryIdx = obj.optInt("gIdx", 0),
                fsUsedKb = obj.optInt("fsUsed", 0),
                fsTotalKb = obj.optInt("fsTot", 0),
                images = list
            )
        } catch (_: Exception) {}
    }

    private fun enqueueOp(op: WriteOp) {
        synchronized(writeQueue) {
            writeQueue.addLast(op)
            if (!writeInFlight) {
                mainHandler.post { pumpQueue() }
            }
        }
    }

    private fun finishCurrentOp(status: Int) {
        var doneCb: (() -> Unit)? = null
        var abortErr: Int? = null
        synchronized(writeQueue) {
            if (status != BluetoothGatt.GATT_SUCCESS) {
                writeQueue.clear()
                writeInFlight = false
                abortErr = status
            } else {
                if (writeQueue.isNotEmpty()) {
                    doneCb = writeQueue.removeFirst().onDone
                }
                writeInFlight = false
                if (writeQueue.isNotEmpty()) {
                    mainHandler.post { pumpQueue() }
                }
            }
        }
        if (abortErr != null) {
            _uploadProgress.value = null
            _toastMsg.value = "BLE write error ($abortErr)"
        } else {
            doneCb?.invoke()
        }
    }

    private fun pumpQueue() {
        val g = gatt ?: return
        val op: WriteOp
        synchronized(writeQueue) {
            if (writeInFlight || writeQueue.isEmpty()) return
            op = writeQueue.first()
            writeInFlight = true
        }

        val ok = try {
            when {
                op.char != null -> {
                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                        g.writeCharacteristic(op.char, op.data, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT) == BluetoothStatusCodes.SUCCESS
                    } else {
                        op.char.writeType = BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
                        op.char.value = op.data
                        g.writeCharacteristic(op.char)
                    }
                }
                op.desc != null -> {
                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                        g.writeDescriptor(op.desc, op.data) == BluetoothStatusCodes.SUCCESS
                    } else {
                        op.desc.value = op.data
                        g.writeDescriptor(op.desc)
                    }
                }
                else -> false
            }
        } catch (_: Exception) {
            false
        }

        if (!ok) {
            var gaveUp = false
            synchronized(writeQueue) {
                writeInFlight = false
                if (op.retries < 10) {
                    op.retries++
                    mainHandler.postDelayed({ pumpQueue() }, 30L)
                } else {
                    writeQueue.clear()
                    gaveUp = true
                }
            }
            if (gaveUp) {
                _uploadProgress.value = null
                _toastMsg.value = "BLE busy — retry upload"
            }
        }
    }

    fun sendCommand(cmd: String) {
        val c = charCmd ?: return
        enqueueOp(WriteOp(char = c, data = cmd.toByteArray(Charsets.UTF_8)))
    }

    fun syncClock() {
        val utcSec = System.currentTimeMillis() / 1000L
        sendCommand("TIME:$utcSec")
    }

    fun uploadRgb565Image(name: String, rgb565Bytes: ByteArray) {
        val c = charImg ?: return
        val cleanName = name.replace(Regex("[^a-zA-Z0-9_-]"), "").take(16).ifEmpty { "pic" }
        val nameBytes = cleanName.toByteArray(Charsets.UTF_8)

        // Packet 0x01: START [0x01][uint32_le totalBytes][filename]
        val startPkt = ByteBuffer.allocate(5 + nameBytes.size).order(ByteOrder.LITTLE_ENDIAN)
            .put(0x01.toByte())
            .putInt(rgb565Bytes.size)
            .put(nameBytes)
            .array()

        _uploadProgress.value = 0.01f
        enqueueOp(WriteOp(char = c, data = startPkt))

        val payloadMax = (negotiatedMtu - 4).coerceIn(18, 240)
        var offset = 0
        val total = rgb565Bytes.size
        while (offset < total) {
            val chunkLen = minOf(payloadMax, total - offset)
            val pkt = ByteArray(1 + chunkLen)
            pkt[0] = 0x02.toByte()
            System.arraycopy(rgb565Bytes, offset, pkt, 1, chunkLen)
            offset += chunkLen
            val pct = offset.toFloat() / total.toFloat()
            enqueueOp(WriteOp(char = c, data = pkt) {
                _uploadProgress.value = pct
            })
        }

        // Packet 0x03: END
        enqueueOp(WriteOp(char = c, data = byteArrayOf(0x03.toByte())) {
            _uploadProgress.value = null
            _toastMsg.value = "Uploaded $cleanName!"
        })
    }
}
