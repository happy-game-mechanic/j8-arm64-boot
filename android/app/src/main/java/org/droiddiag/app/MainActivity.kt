package org.droiddiag.app

import android.app.Activity
import android.app.AlertDialog
import android.app.PendingIntent
import android.content.Intent
import android.content.BroadcastReceiver
import android.content.Context
import android.hardware.usb.UsbConstants
import android.hardware.usb.UsbDevice
import android.hardware.usb.UsbManager
import android.net.Uri
import android.os.Bundle
import android.os.Build
import android.view.Gravity
import android.view.ViewGroup
import android.widget.Button
import android.widget.EditText
import android.text.InputType
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import java.io.ByteArrayOutputStream
import java.io.IOException

class MainActivity : Activity() {
    companion object {
        init { System.loadLibrary("droiddiag_native") }
        private const val MAX_ELF_BYTES = 32 * 1024 * 1024
        private const val MAX_DISK_BYTES = 64 * 1024 * 1024
        private const val RUN_SLICE = 50_000L
        private const val USB_PERMISSION_ACTION = "org.droiddiag.app.USB_PERMISSION"
    }

    private external fun nativeVersion(): String
    private external fun nativeCreate(elf: ByteArray, disk: ByteArray?): String
    private external fun nativeCreateUsb(elf: ByteArray, sectorCount: Long): String
    private external fun nativeInstallPayloads(bin: ByteArray, elf: ByteArray, sectorCount: Long): String
    private external fun nativeCreateBin(bin: ByteArray, disk: ByteArray?): String
    private external fun nativeRunSlice(instructionLimit: Long): Int
    private external fun nativeDrainOutput(): String
    private external fun nativeStart(): Boolean
    private external fun nativeStop()
    private external fun nativeReset(): Boolean
    private external fun nativeSendInput(input: ByteArray): Boolean
    private external fun nativeStatus(): String
    private external fun nativeStorageStatus(): String
    private external fun nativeDestroyEngine()
    private var activeUsbTransport: UsbMassStorageTransport? = null

    private fun nativeUsbReadSectors(firstSector: Long, sectorCount: Int): ByteArray {
        val transport = activeUsbTransport ?: throw IOException("USB storage is not attached to DDVM")
        return transport.readSectors(firstSector, sectorCount)
    }

    private fun nativeUsbWriteSectors(firstSector: Long, bytes: ByteArray): Boolean {
        val transport = activeUsbTransport ?: throw IOException("USB storage is not attached to DDVM")
        if (bytes.isEmpty() || bytes.size % 512 != 0 || bytes.size > 32 * 512)
            throw IOException("Native USB write exceeds the 32-sector callback bound")
        transport.writeSectors(firstSector, bytes.size / 512, bytes)
        return true
    }

    private fun readPayloadAsset(name: String): ByteArray {
        val output = ByteArrayOutputStream()
        assets.open(name).use { input ->
            val buffer = ByteArray(8192)
            while (true) {
                val count = input.read(buffer)
                if (count < 0) break
                if (output.size() > 48 * 1024 - count)
                    throw IOException("Bundled $name exceeds the 48 KiB ext2 direct-block limit")
                output.write(buffer, 0, count)
            }
        }
        return output.toByteArray().also {
            if (it.isEmpty()) throw IOException("Bundled $name is empty")
        }
    }

    private fun destroyEngine() {
        if (engineReady) nativeDestroyEngine()
        activeUsbTransport?.close()
        activeUsbTransport = null
        engineReady = false
    }

    private lateinit var guestLabel: TextView
    private lateinit var diskLabel: TextView
    private lateinit var usbLabel: TextView
    private lateinit var usbPrepareButton: Button
    private lateinit var statusLabel: TextView
    private lateinit var consoleLabel: TextView
    private lateinit var commandInput: EditText
    private var guestUri: Uri? = null
    private var diskUri: Uri? = null
    private var guestBytes: ByteArray? = null
    @Volatile private var executionRequested = false
    @Volatile private var engineReady = false
    private var executionThread: Thread? = null
    private val guestPicker = 1001
    private val diskPicker = 1002
    private var usbReceiverRegistered = false
    private var lastUsbStatus = ""
    private var usbPermissionRequestPending = false
    private var usbProbePending = false
    private var usbDevice: UsbDevice? = null
    private var usbDeviceInfo: UsbMassStorageTransport.DeviceInfo? = null

    private val usbReceiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            when (intent.action) {
                UsbManager.ACTION_USB_DEVICE_ATTACHED ->
                    refreshUsbStatus("USB device attached", true)
                UsbManager.ACTION_USB_DEVICE_DETACHED -> {
                    usbDevice = null
                    usbDeviceInfo = null
                    usbPrepareButton.isEnabled = false
                    refreshUsbStatus("USB device detached", true)
                }
                USB_PERMISSION_ACTION -> {
                    usbPermissionRequestPending = false
                    val granted = intent.getBooleanExtra(UsbManager.EXTRA_PERMISSION_GRANTED, false)
                    if (granted) refreshUsbStatus("USB access granted", true)
                    else {
                        usbPrepareButton.isEnabled = false
                        usbLabel.text = "USB detected, but DDVM was not granted USB-device access."
                    }
                }
            }
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        buildScreen()
        statusLabel.text = "DDVM ready · choose USB preparation or select an ARM32 guest ELF"
        consoleLabel.text = "DDVM console\n${nativeVersion()}\nChoose Make DroidDiag Bootable USB to prepare a drive, or select an ARM32 guest ELF to start DDVM.\n"
    }

    private fun buildScreen() {
        val content = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(24, 24, 24, 24)
        }
        content.addView(TextView(this).apply {
            text = "DroidDiag VM"
            textSize = 28f
            setTextColor(0xff172554.toInt())
        })
        content.addView(TextView(this).apply {
            text = "ARM32 virtual machine · Android controller"
            textSize = 14f
        })
        statusLabel = TextView(this).apply {
            textSize = 15f
            setPadding(0, 24, 0, 16)
        }
        content.addView(statusLabel)
        guestLabel = TextView(this).apply { text = "Guest ELF: not selected"; textSize = 14f }
        content.addView(guestLabel)
        content.addView(actionButton("Choose guest ELF") {
            openDocument(guestPicker, "application/octet-stream")
        })
        diskLabel = TextView(this).apply {
            text = "Disk image: not selected · guest storage is optional"
            textSize = 14f
            setPadding(0, 16, 0, 0)
        }
        content.addView(diskLabel)
        content.addView(actionButton("Choose disk image") { openDocument(diskPicker, "*/*") })
        content.addView(TextView(this).apply {
            text = "USB preparation"
            textSize = 18f
            setPadding(0, 24, 0, 8)
        })
        content.addView(TextView(this).apply {
            text = "Prepare a dedicated USB drive for DroidDiag. Existing data will be erased."
            textSize = 13f
        })
        usbLabel = TextView(this).apply {
            text = "USB storage: checking connected devices…"
            textSize = 14f
            setPadding(0, 16, 0, 0)
        }
        content.addView(usbLabel)
        content.addView(actionButton("Refresh USB devices") { refreshUsbStatus("Manual USB refresh", true) })
        usbPrepareButton = actionButton("Make DroidDiag Bootable USB") { confirmMakeBootableUsb() }.apply {
            isEnabled = false
        }
        content.addView(usbPrepareButton)
        content.addView(TextView(this).apply {
            text = "DDVM controls"
            textSize = 18f
            setPadding(0, 24, 0, 8)
        })
        content.addView(actionButton("Start DDVM") { startVm() })
        content.addView(actionButton("Stop VM") { stopVm() })
        content.addView(actionButton("Reset VM") { resetVm() })
        content.addView(TextView(this).apply {
            text = "Guest input"
            textSize = 18f
            setPadding(0, 24, 0, 8)
        })
        commandInput = EditText(this).apply {
            hint = "Enter a guest shell command"
            inputType = InputType.TYPE_CLASS_TEXT
            setSingleLine(true)
        }
        content.addView(commandInput)
        content.addView(actionButton("Send to guest") { sendGuestInput() })
        content.addView(TextView(this).apply {
            text = "Console"
            textSize = 18f
            setPadding(0, 24, 0, 8)
        })
        consoleLabel = TextView(this).apply {
            textSize = 13f
            typeface = android.graphics.Typeface.MONOSPACE
            setTextIsSelectable(true)
            setPadding(12, 12, 12, 12)
            setBackgroundColor(0xfff1f5f9.toInt())
        }
        content.addView(consoleLabel, LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT
        ))
        val scroll = ScrollView(this)
        scroll.addView(content)
        setContentView(scroll)
    }

    private fun actionButton(label: String, action: () -> Unit): Button =
        Button(this).apply {
            text = label
            isAllCaps = false
            gravity = Gravity.CENTER
            setOnClickListener { action() }
        }

    private fun openDocument(requestCode: Int, mimeType: String) {
        val intent = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
            addCategory(Intent.CATEGORY_OPENABLE)
            type = mimeType
        }
        startActivityForResult(intent, requestCode)
    }

    @Deprecated("Uses the platform document picker for API 29 compatibility")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (resultCode != RESULT_OK) return
        val uri: Uri = data?.data ?: return
        val flags = data.flags and Intent.FLAG_GRANT_READ_URI_PERMISSION
        if (flags != 0) runCatching { contentResolver.takePersistableUriPermission(uri, flags) }
        when (requestCode) {
            guestPicker -> {
                guestUri = uri
                guestBytes = null
                guestLabel.text = "Guest ELF: $uri"
                if (engineReady) {
                    stopExecution()
                    destroyEngine()
                    engineReady = false
                }
                appendConsole("Selected guest ELF: $uri")
            }
            diskPicker -> {
                if (engineReady) {
                    stopExecution()
                    destroyEngine()
                    engineReady = false
                }
                diskUri = uri
                diskLabel.text = "Disk image: $uri · attach on next Start (volatile copy)"
                appendConsole("Selected disk image. The source document will remain unchanged.")
            }
        }
    }

    private fun readGuest(uri: Uri): ByteArray {
        val stream = contentResolver.openInputStream(uri)
            ?: throw IOException("Unable to open the selected guest ELF")
        val output = ByteArrayOutputStream()
        stream.use { input ->
            val buffer = ByteArray(16 * 1024)
            while (true) {
                val count = input.read(buffer)
                if (count < 0) break
                if (output.size() > MAX_ELF_BYTES - count)
                    throw IOException("Guest ELF exceeds the 32 MiB limit")
                output.write(buffer, 0, count)
            }
        }
        val bytes = output.toByteArray()
        if (bytes.size < 52) throw IOException("Selected file is too small to be an ELF32 image")
        return bytes
    }

    private fun readDisk(uri: Uri): ByteArray {
        val stream = contentResolver.openInputStream(uri)
            ?: throw IOException("Unable to open the selected disk image")
        val output = ByteArrayOutputStream()
        stream.use { input ->
            val buffer = ByteArray(64 * 1024)
            while (true) {
                val count = input.read(buffer)
                if (count < 0) break
                if (output.size() > MAX_DISK_BYTES - count)
                    throw IOException("Disk image exceeds the 64 MiB in-memory limit")
                output.write(buffer, 0, count)
            }
        }
        val bytes = output.toByteArray()
        if (bytes.size < 512 || bytes.size % 512 != 0)
            throw IOException("Disk image size must be a multiple of 512 bytes")
        return bytes
    }

    private fun startVm() {
        val uri = guestUri
        if (uri == null) {
            statusLabel.text = "Select a guest ELF before starting DDVM"
            return
        }
        stopExecution()
        try {
            if (!engineReady) {
                val bytes = guestBytes ?: readGuest(uri).also { guestBytes = it }
                val manager = getSystemService(Context.USB_SERVICE) as? UsbManager
                val device = usbDevice
                val info = usbDeviceInfo
                val error = if (manager != null && device != null && info != null &&
                    manager.hasPermission(device)) {
                    val current = manager.deviceList[device.deviceName]
                        ?: throw IOException("USB device disconnected before DDVM initialization")
                    if (current.deviceId != device.deviceId ||
                        current.vendorId != device.vendorId || current.productId != device.productId)
                        throw IOException("USB identity changed before DDVM initialization")
                    val transport = UsbMassStorageTransport.open(manager, current)
                    try {
                        val actual = transport.inspect()
                        if (actual.blockCount != info.blockCount || actual.blockSize != info.blockSize ||
                            actual.vendor != info.vendor || actual.product != info.product)
                            throw IOException("USB identity or capacity changed before DDVM initialization")
                        activeUsbTransport = transport
                        nativeCreateUsb(bytes, actual.blockCount)
                    } catch (failure: Exception) {
                        activeUsbTransport = null
                        transport.close()
                        throw failure
                    }
                } else {
                    val disk = diskUri?.let { readDisk(it) }
                    nativeCreate(bytes, disk)
                }
                if (error.isNotEmpty()) throw IllegalStateException(error)
                engineReady = true
                val storage = nativeStorageStatus()
                diskLabel.text = if (activeUsbTransport != null) "Physical USB: read-only streaming · $storage"
                    else if (diskUri == null) "Disk image: none · $storage"
                    else "Disk image: attached · $storage"
                appendConsole("Guest ELF loaded and machine started.")
                appendConsole(storage)
            } else if (!nativeStart()) {
                throw IllegalStateException("DDVM could not start the guest")
            }
            launchExecution()
        } catch (failure: Exception) {
            activeUsbTransport?.close()
            activeUsbTransport = null
            statusLabel.text = "Start failed"
            diskLabel.text = if (diskUri == null) "Disk image: none"
                else "Disk image: selected · not attached"
            appendConsole("ERROR: ${failure.message ?: "unknown error"}")
        }
    }

    private fun launchExecution() {
        executionRequested = true
        statusLabel.text = "DDVM running · ARM32"
        executionThread = Thread({
            var state = 1
            while (executionRequested && state == 1) {
                state = nativeRunSlice(RUN_SLICE)
                val output = nativeDrainOutput()
                if (output.isNotEmpty()) runOnUiThread { appendConsoleText(output) }
                if (state < 0) break
            }
            val finalOutput = nativeDrainOutput()
            val finalStatus = nativeStatus()
            if (finalOutput.isNotEmpty()) runOnUiThread { appendConsoleText(finalOutput) }
            runOnUiThread {
                if (executionRequested) {
                    statusLabel.text = "DDVM stopped · $finalStatus"
                    appendConsole("Execution finished: $finalStatus")
                }
                executionRequested = false
            }
        }, "DDVM-ARM32").apply { start() }
    }

    private fun stopExecution() {
        executionRequested = false
        if (engineReady) nativeStop()
        val thread = executionThread
        if (thread != null && thread !== Thread.currentThread()) {
            try { thread.join(1500) } catch (_: InterruptedException) {
                Thread.currentThread().interrupt()
            }
        }
        executionThread = null
    }

    private fun sendGuestInput() {
        if (!engineReady || !executionRequested) {
            statusLabel.text = "Start the guest before sending input"
            return
        }
        val line = commandInput.text.toString()
        if (line.isEmpty()) return
        val bytes = (line + "\n").toByteArray(Charsets.UTF_8)
        if (bytes.size > 4096) {
            statusLabel.text = "Guest input is limited to 4096 bytes"
            return
        }
        if (!nativeSendInput(bytes)) {
            statusLabel.text = "Guest input could not be delivered"
            appendConsole("ERROR: guest UART input was not accepted")
        } else {
            commandInput.text.clear()
        }
    }

    private fun stopVm() {
        if (!engineReady) {
            statusLabel.text = "DDVM is not initialized"
            return
        }
        stopExecution()
        statusLabel.text = "DDVM stopped · ${nativeStatus()}"
        appendConsole("VM stopped.")
    }

    private fun resetVm() {
        if (!engineReady) {
            startVm()
            return
        }
        stopExecution()
        if (!nativeReset()) {
            statusLabel.text = "Reset failed"
            appendConsole("ERROR: DDVM reset failed")
            return
        }
        appendConsole("VM reset.")
        launchExecution()
    }

    private fun refreshUsbStatus(event: String? = null, logChange: Boolean = false) {
        val manager = getSystemService(Context.USB_SERVICE) as? UsbManager
        if (manager == null) {
            usbLabel.text = "Android USB host service is unavailable."
            usbPrepareButton.isEnabled = false
            return
        }
        val devices = manager.deviceList.values.filter { candidate ->
            (0 until candidate.interfaceCount).any { index ->
                val usbInterface = candidate.getInterface(index)
                usbInterface.interfaceClass == UsbConstants.USB_CLASS_MASS_STORAGE &&
                    usbInterface.interfaceProtocol == 0x50
            }
        }
        if (devices.size > 1) {
            usbDevice = null
            usbDeviceInfo = null
            usbPrepareButton.isEnabled = false
            usbLabel.text = "Multiple USB mass-storage devices detected. Disconnect all but the one you intend to format."
            return
        }
        val device = devices.firstOrNull()
        if (device == null) {
            usbDevice = null
            usbDeviceInfo = null
            usbPrepareButton.isEnabled = false
            usbLabel.text = "No supported USB Mass Storage device detected."
            return
        }
        usbDevice = device
        usbPrepareButton.isEnabled = false
        if (!manager.hasPermission(device)) {
            usbDeviceInfo = null
            usbLabel.text = "USB mass-storage device detected. Requesting DDVM USB-device permission…"
            if (!usbPermissionRequestPending) {
                usbPermissionRequestPending = true
                val permissionIntent = Intent(USB_PERMISSION_ACTION).setPackage(packageName)
                val flags = PendingIntent.FLAG_UPDATE_CURRENT or
                    (if (Build.VERSION.SDK_INT >= 31) PendingIntent.FLAG_MUTABLE else 0)
                val pendingIntent = PendingIntent.getBroadcast(this, device.deviceId, permissionIntent, flags)
                manager.requestPermission(device, pendingIntent)
            }
            return
        }

        if (usbProbePending) return
        usbProbePending = true
        usbLabel.text = "Reading USB device identity and sector capacity…"
        Thread({
            val result = runCatching {
                UsbMassStorageTransport.open(manager, device).use { it.inspect() }
            }
            runOnUiThread {
                usbProbePending = false
                val stillConnected = manager.deviceList[device.deviceName]
                if (stillConnected == null || stillConnected.deviceId != device.deviceId) {
                    usbDevice = null
                    usbDeviceInfo = null
                    usbPrepareButton.isEnabled = false
                    usbLabel.text = "USB device changed during inspection. Refresh devices."
                    return@runOnUiThread
                }
                result.onSuccess { info ->
                    usbDevice = device
                    usbDeviceInfo = info
                    usbLabel.text = "USB: ${info.vendor} ${info.product}\nCapacity: ${info.capacityText} · ${info.blockCount} × ${info.blockSize}-byte sectors\nRaw USB access available; no sectors changed."
                    usbPrepareButton.isEnabled = true
                    if (logChange) appendConsole((event?.let { "$it. " } ?: "") + usbLabel.text)
                }.onFailure { failure ->
                    usbDeviceInfo = null
                    usbPrepareButton.isEnabled = false
                    usbLabel.text = "USB detected, but raw access is unavailable: ${failure.message ?: "unknown error"}"
                    if (logChange) appendConsole((event?.let { "$it. " } ?: "") + usbLabel.text)
                }
            }
        }, "DDVM-USB-Probe").start()
    }

    private fun confirmMakeBootableUsb() {
        val manager = getSystemService(Context.USB_SERVICE) as? UsbManager
        val device = usbDevice
        val info = usbDeviceInfo
        if (engineReady) {
            statusLabel.text = "Stop and disconnect DDVM before formatting or installing USB payloads."
            return
        }
        if (manager == null || device == null || info == null || !manager.hasPermission(device)) {
            statusLabel.text = "Refresh and identify a USB mass-storage device before formatting."
            usbPrepareButton.isEnabled = false
            return
        }
        AlertDialog.Builder(this)
            .setTitle("Make DroidDiag Bootable USB?")
            .setMessage(
                "DEVICE: ${info.vendor} ${info.product}\n" +
                    "CAPACITY: ${info.capacityText}\n\n" +
                    "This will erase the partition table and all existing data on this USB device. " +
                    "DDVM will create one MBR partition containing ext2, then install /DroidDiag.bin and /kernel.elf and read both files back for verification. This cannot be undone."
            )
            .setNegativeButton("Cancel", null)
            .setPositiveButton("Prepare USB (erase data)") { _, _ -> performUsbFormat(device, info) }
            .show()
    }

    private fun performUsbFormat(device: UsbDevice, expected: UsbMassStorageTransport.DeviceInfo) {
        val manager = getSystemService(Context.USB_SERVICE) as? UsbManager
        if (manager == null || !manager.hasPermission(device)) {
            statusLabel.text = "USB permission is no longer available. No format was started."
            return
        }
        usbPrepareButton.isEnabled = false
        statusLabel.text = "Formatting USB and installing both DroidDiag payloads… Do not disconnect the device."
        Thread({
            val result = runCatching {
                val current = manager.deviceList[device.deviceName]
                    ?: throw IOException("The confirmed USB device is no longer connected")
                if (current.deviceId != device.deviceId ||
                    current.vendorId != device.vendorId || current.productId != device.productId)
                    throw IOException("USB identity changed after confirmation")
                UsbMassStorageTransport.open(manager, current).use { transport ->
                    val actual = transport.inspect()
                    if (actual.blockCount != expected.blockCount ||
                        actual.blockSize != expected.blockSize ||
                        actual.vendor != expected.vendor || actual.product != expected.product)
                        throw IOException("USB identity or capacity changed after confirmation")
                    activeUsbTransport = transport
                    try {
                        transport.formatExt2(actual)
                        val bin = readPayloadAsset("DroidDiag.bin")
                        val elf = readPayloadAsset("kernel.elf")
                        val installError = nativeInstallPayloads(bin, elf, actual.blockCount)
                        if (installError.isNotEmpty()) throw IOException(installError)
                    } finally {
                        activeUsbTransport = null
                    }
                }
            }
            runOnUiThread {
                result.onSuccess {
                    usbLabel.text = "DroidDiag USB installed and verified: /DroidDiag.bin + /kernel.elf · ${expected.capacityText}."
                    statusLabel.text = "USB formatting, payload installation and exact read-back verification passed."
                    appendConsole("USB installation PASSED: MBR + ext2; /DroidDiag.bin and /kernel.elf read back byte-for-byte.")
                }.onFailure { failure ->
                    statusLabel.text = "USB preparation failed"
                    usbLabel.text = "Formatting failed: ${failure.message ?: "unknown error"}. The device may be partially modified; do not use it as boot media yet."
                    appendConsole("USB PREPARATION ERROR: ${failure.message ?: "unknown error"}")
                }
                refreshUsbStatus()
            }
        }, "DDVM-USB-Format").start()
    }

    override fun onStart() {
        super.onStart()
        if (!usbReceiverRegistered) {
            val filter = android.content.IntentFilter().apply {
                addAction(UsbManager.ACTION_USB_DEVICE_ATTACHED)
                addAction(UsbManager.ACTION_USB_DEVICE_DETACHED)
                addAction(USB_PERMISSION_ACTION)
            }
            if (Build.VERSION.SDK_INT >= 33) registerReceiver(usbReceiver, filter, Context.RECEIVER_NOT_EXPORTED)
            else registerReceiver(usbReceiver, filter)
            usbReceiverRegistered = true
        }
        refreshUsbStatus()
    }

    override fun onResume() {
        super.onResume()
        refreshUsbStatus()
    }

    override fun onStop() {
        if (usbReceiverRegistered) {
            unregisterReceiver(usbReceiver)
            usbReceiverRegistered = false
        }
        super.onStop()
    }

    private fun appendConsole(line: String) {
        appendConsoleText("\n$line\n")
    }

    private fun appendConsoleText(text: String) {
        consoleLabel.append(text)
    }

    override fun onDestroy() {
        stopExecution()
        destroyEngine()
        super.onDestroy()
    }
}
