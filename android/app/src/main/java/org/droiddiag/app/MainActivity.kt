package org.droiddiag.app

import android.app.Activity
import android.content.Intent
import android.net.Uri
import android.os.Bundle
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
    }

    private external fun nativeVersion(): String
    private external fun nativeCreate(elf: ByteArray, disk: ByteArray?): String
    private external fun nativeRunSlice(instructionLimit: Long): Int
    private external fun nativeDrainOutput(): String
    private external fun nativeStart(): Boolean
    private external fun nativeStop()
    private external fun nativeReset(): Boolean
    private external fun nativeSendInput(input: ByteArray): Boolean
    private external fun nativeStatus(): String
    private external fun nativeStorageStatus(): String
    private external fun nativeDestroy()

    private lateinit var guestLabel: TextView
    private lateinit var diskLabel: TextView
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

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        buildScreen()
        statusLabel.text = "DDVM ready · select an ARM32 guest ELF"
        consoleLabel.text = "DroidDiag console\n${nativeVersion()}\nSelect a guest ELF to begin.\n"
    }

    private fun buildScreen() {
        val content = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(24, 24, 24, 24)
        }
        content.addView(TextView(this).apply {
            text = "DroidDiag"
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
            text = "VM controls"
            textSize = 18f
            setPadding(0, 24, 0, 8)
        })
        content.addView(actionButton("Start VM") { startVm() })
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
                    nativeDestroy()
                    engineReady = false
                }
                appendConsole("Selected guest ELF: $uri")
            }
            diskPicker -> {
                if (engineReady) {
                    stopExecution()
                    nativeDestroy()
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
                val disk = diskUri?.let { readDisk(it) }
                val error = nativeCreate(bytes, disk)
                if (error.isNotEmpty()) throw IllegalStateException(error)
                engineReady = true
                val storage = nativeStorageStatus()
                diskLabel.text = if (diskUri == null) "Disk image: none · $storage"
                    else "Disk image: attached · $storage"
                appendConsole("Guest ELF loaded and machine started.")
                appendConsole(storage)
            } else if (!nativeStart()) {
                throw IllegalStateException("DDVM could not start the guest")
            }
            launchExecution()
        } catch (failure: Exception) {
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
        }, "DroidDiag-DDVM").apply { start() }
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

    private fun appendConsole(line: String) {
        appendConsoleText("\n$line\n")
    }

    private fun appendConsoleText(text: String) {
        consoleLabel.append(text)
    }

    override fun onDestroy() {
        stopExecution()
        if (engineReady) nativeDestroy()
        engineReady = false
        super.onDestroy()
    }
}
