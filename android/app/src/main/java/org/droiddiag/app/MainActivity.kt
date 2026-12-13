package org.droiddiag.app

import android.app.Activity
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.view.Gravity
import android.view.ViewGroup
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView

class MainActivity : Activity() {
    companion object {
        init { System.loadLibrary("droiddiag_native") }
    }

    private external fun nativeVersion(): String
    private lateinit var guestLabel: TextView
    private lateinit var diskLabel: TextView
    private lateinit var statusLabel: TextView
    private lateinit var consoleLabel: TextView
    private val guestPicker = 1001
    private val diskPicker = 1002

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        buildScreen()
        statusLabel.text = "Frontend ready · VM execution not connected (A2)"
        consoleLabel.text = "DroidDiag console\n" + nativeVersion() + "\nSelect a guest ELF and disk image.\n"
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
            text = "Disk image: not selected"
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
        content.addView(actionButton("Start VM") { showPending("Start") })
        content.addView(actionButton("Stop VM") { showPending("Stop") })
        content.addView(actionButton("Reset VM") { showPending("Reset") })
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
        val flags = data.flags and
            (Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION)
        if (flags != 0) runCatching { contentResolver.takePersistableUriPermission(uri, flags) }
        when (requestCode) {
            guestPicker -> guestLabel.text = "Guest ELF: $uri"
            diskPicker -> diskLabel.text = "Disk image: $uri"
        }
        appendConsole("Selected document: $uri")
    }

    private fun showPending(action: String) {
        statusLabel.text = "$action requested · DDVM engine integration is pending (A2)"
        appendConsole("$action is not available yet. A2 connects the frontend to DDVM.")
    }

    private fun appendConsole(line: String) {
        consoleLabel.append("\n$line")
    }
}
