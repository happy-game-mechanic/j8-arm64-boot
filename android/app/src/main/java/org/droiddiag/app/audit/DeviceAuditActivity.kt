package org.droiddiag.app.audit

import android.app.Activity
import android.os.Build
import android.os.Bundle
import android.os.Process
import android.view.ViewGroup
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/**
 * RDA.2: reads public Android Build/runtime identity fields only.
 * No storage, partition, USB, privileged, hidden-API, or device-identifier access.
 */
class DeviceAuditActivity : Activity() {
    private lateinit var reportView: TextView

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(20, 20, 20, 20)
            setBackgroundColor(0xfff8fafc.toInt())
        }

        root.addView(TextView(this).apply {
            text = "Read-Only Device Audit"
            textSize = 24f
            setTextColor(0xff0f172a.toInt())
            setTypeface(typeface, android.graphics.Typeface.BOLD)
        })
        root.addView(TextView(this).apply {
            text = "RDA.2 · Device and Android build identification"
            textSize = 13f
            setTextColor(0xff64748b.toInt())
            setPadding(0, 4, 0, 12)
        })
        root.addView(TextView(this).apply {
            text = "This screen reads public Android build properties only. It does not access personal identifiers, storage, partitions, USB devices, or firmware contents. No device settings are changed."
            textSize = 14f
            setTextColor(0xff334155.toInt())
            setPadding(12, 12, 12, 12)
            setBackgroundColor(0xffe2e8f0.toInt())
        })

        val refresh = Button(this).apply {
            text = "Refresh device information"
            setOnClickListener { renderAudit() }
        }
        root.addView(refresh)

        reportView = TextView(this).apply {
            textSize = 14f
            setTextColor(0xff0f172a.toInt())
            setPadding(4, 12, 4, 16)
            typeface = android.graphics.Typeface.MONOSPACE
        }
        val scroll = ScrollView(this).apply {
            addView(reportView, ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ))
        }
        root.addView(scroll, LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f
        ))
        root.addView(Button(this).apply {
            text = "Back to DroidDiag"
            setOnClickListener { finish() }
        })

        setContentView(root)
        renderAudit()
    }

    private fun renderAudit() {
        val timestamp = SimpleDateFormat(
            "yyyy-MM-dd HH:mm:ss Z", Locale.US
        ).format(Date())
        val fields = DeviceIdentityInspector.collect()
        reportView.text = buildString {
            appendLine("READ-ONLY DEVICE IDENTIFICATION")
            appendLine("Collected: $timestamp")
            appendLine("Collection status: completed for this milestone")
            appendLine()
            fields.forEach { field ->
                appendLine("${field.label}: ${field.value}")
                appendLine("  Status: ${field.status}")
            }
            appendLine()
            appendLine("RDA.2 SCOPE")
            appendLine("- Public Android Build and runtime properties only")
            appendLine("- No serial number, IMEI, Android ID, or account data")
            appendLine("- No partition reads, firmware dumps, or storage access")
            appendLine("- No root access, hidden APIs, or security bypass")
            appendLine("- No device settings or files were modified")
            appendLine()
            appendLine("Later audit milestones are not included in this result.")
        }
    }
}

internal data class DeviceAuditField(
    val label: String,
    val value: String,
    val status: String
)

internal object DeviceIdentityInspector {
    private fun field(label: String, value: String?): DeviceAuditField {
        val normalized = value?.trim().orEmpty()
        return if (normalized.isNotEmpty() && !normalized.equals("unknown", true)) {
            DeviceAuditField(label, normalized, "READ_SUCCESS")
        } else {
            DeviceAuditField(label, "Unavailable", "NOT_SUPPORTED_OR_UNKNOWN")
        }
    }

    fun collect(): List<DeviceAuditField> = listOf(
        field("Manufacturer", Build.MANUFACTURER),
        field("Brand", Build.BRAND),
        field("Model", Build.MODEL),
        field("Device codename", Build.DEVICE),
        field("Product", Build.PRODUCT),
        field("Board", Build.BOARD),
        field("Hardware", Build.HARDWARE),
        field("Bootloader version", Build.BOOTLOADER),
        field("Android release", Build.VERSION.RELEASE),
        field("Android SDK level", Build.VERSION.SDK_INT.toString()),
        field("Android codename", Build.VERSION.CODENAME),
        field("Android security patch", Build.VERSION.SECURITY_PATCH),
        field("Build ID", Build.ID),
        field("Build display", Build.DISPLAY),
        field("Build fingerprint", Build.FINGERPRINT),
        field("Baseband version", Build.getRadioVersion()),
        field("Supported ABIs", Build.SUPPORTED_ABIS.joinToString(", ")),
        field("Process bitness", if (Process.is64Bit()) "64-bit" else "32-bit")
    )
}
