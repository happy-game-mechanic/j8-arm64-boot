package org.droiddiag.app.audit

import android.app.Activity
import android.os.Build
import android.os.Bundle
import android.os.Process
import android.os.Environment
import android.content.ContentValues
import android.provider.MediaStore
import android.view.ViewGroup
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/**
 * RDA.2–RDA.8: reads public Android identity fields, selected boot properties,
 * partition metadata, kernel release, and selected device-tree descriptors.
 * No partition contents, USB, privileged, hidden-API, or device identifiers.
 */
class DeviceAuditActivity : Activity() {
    private lateinit var reportView: TextView
    private lateinit var exportStatusView: TextView
    private lateinit var exportButton: Button
    @Volatile private var latestReport: String? = null
    private var exportInProgress = false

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
            text = "RDA.2–RDA.5 · Identity, boot security, partitions, and kernel"
            textSize = 13f
            setTextColor(0xff64748b.toInt())
            setPadding(0, 4, 0, 12)
        })
        root.addView(TextView(this).apply {
            text = "This screen performs read-only device identification, boot-security inspection, partition metadata inventory, and limited kernel/device-tree inspection. It does not access personal identifiers, partition contents, USB devices, or firmware contents. No device settings are changed."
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

        exportButton = Button(this).apply {
            text = "Save audit report to Downloads"
            isEnabled = false
            setOnClickListener { exportLatestReport() }
        }
        root.addView(exportButton)
        exportStatusView = TextView(this).apply {
            text = "Generate an audit report before exporting."
            textSize = 12f
            setTextColor(0xff475569.toInt())
            setPadding(4, 4, 4, 8)
        }
        root.addView(exportStatusView)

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


    private fun exportLatestReport() {
        val report = latestReport
        if (report.isNullOrBlank() || exportInProgress) return
        exportInProgress = true
        exportButton.isEnabled = false
        exportStatusView.text = "Saving report to the Android Downloads folder…"
        Thread({
            val result = AuditReportExporter.export(this, report)
            runOnUiThread {
                exportInProgress = false
                if (!isFinishing) {
                    exportButton.isEnabled = latestReport != null
                    exportStatusView.text = result.message
                }
            }
        }, "RDA-Report-Export").start()
    }

    private var auditRequestId = 0

    private fun renderAudit() {
        val requestId = ++auditRequestId
        latestReport = null
        exportButton.isEnabled = false
        exportStatusView.text = "Audit is running. Wait for the refreshed report before exporting."
        reportView.text = "Collecting read-only device and boot-security information…"
        Thread({
            val timestamp = SimpleDateFormat(
                "yyyy-MM-dd HH:mm:ss Z", Locale.US
            ).format(Date())
            val identityFields = DeviceIdentityInspector.collect()
            val securityFields = BootSecurityInspector.collect(this)
            val partitionInventory = PartitionInventoryInspector.collect()
            val kernelDeviceTree = KernelDeviceTreeInspector.collect()
            val report = buildString {
                appendLine("READ-ONLY DEVICE AUDIT")
                appendLine("Collected: $timestamp")
                appendLine()
                appendLine("RDA.2 · DEVICE AND BUILD IDENTIFICATION")
                identityFields.forEach { field ->
                    appendLine("${field.label}: ${field.value}")
                    appendLine("  Status: ${field.status}")
                }
                appendLine()
                appendLine("RDA.3 · BOOT SECURITY INSPECTION")
                securityFields.forEach { field ->
                    appendLine("${field.label}: ${field.value}")
                    appendLine("  Status: ${field.status}")
                    appendLine("  Source: ${field.source}")
                }
                appendLine()
                appendLine("RDA.4 · READ-ONLY PARTITION METADATA INVENTORY")
                appendLine("Source: ${partitionInventory.source}")
                appendLine("Status: ${partitionInventory.status}")
                appendLine("Entries: ${partitionInventory.partitions.size}")
                partitionInventory.partitions.forEach { partition ->
                    appendLine("${partition.name}  major:minor=${partition.major}:${partition.minor}  size=${partition.sizeKiB} KiB (${partition.sizeMiB} MiB)")
                }
                partitionInventory.note?.let { appendLine("Note: $it") }
                appendLine()
                appendLine("RDA.9 · ANDROID-VISIBLE STORAGE VOLUMES")
                appendLine("These are Android logical storage volumes, not a physical partition map.")
                val storageVolumes = AndroidStorageVolumeInspector.collect(this@DeviceAuditActivity)
                appendLine("Status: ${storageVolumes.status}")
                appendLine("Entries: ${storageVolumes.volumes.size}")
                storageVolumes.volumes.forEach { volume ->
                    appendLine("${volume.description}  state=${volume.state}  primary=${volume.isPrimary}  removable=${volume.isRemovable}")
                }
                storageVolumes.note?.let { appendLine("Note: $it") }
                appendLine()
                appendLine("RDA.5 · READ-ONLY KERNEL AND DEVICE-TREE INSPECTION")
                kernelDeviceTree.forEach { field ->
                    appendLine("${field.label}: ${field.value}")
                    appendLine("  Status: ${field.status}")
                    appendLine("  Source: ${field.source}")
                }
                appendLine()
                appendLine("SAFETY")
                appendLine("- Read-only inspection; no settings changed")
                appendLine("- No serial number, IMEI, Android ID, or account data")
                appendLine("- No root access, hidden APIs, or security bypass")
                appendLine("- No partition contents or raw block-device data read; only /proc/partitions and public Android logical-volume metadata are inspected")
                appendLine("- Kernel/device-tree reads are limited to release, model, compatible, and name descriptors")
                appendLine("- OEM unlocking permission, bootloader lock, and Verified Boot are separate")
                appendLine("- Missing or inaccessible properties are UNKNOWN, not inferred")
                appendLine()
                appendLine("Android-visible storage volumes are logical volumes, not a physical partition map.")
                appendLine("RDA.7 compatibility and safety tests are not included in this result.")
            }
            runOnUiThread {
                if (!isFinishing && requestId == auditRequestId) {
                    latestReport = report
                    reportView.text = report
                    exportButton.isEnabled = true
                    exportStatusView.text = "Report ready. Export only starts when you tap the button."
                }
            }
        }, "RDA-Device-Audit").start()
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

/**
 * RDA.3: reads the OEM-unlock preference and selected boot properties.
 * getprop is invoked directly (no shell); only a fixed allowlist is queried.
 * No command writes settings or changes boot configuration.
 */
private data class BootSecurityField(
    val label: String,
    val value: String,
    val status: String,
    val source: String
)

private object BootSecurityInspector {
    private const val OEM_UNLOCK_SETTING = "oem_unlock_enabled"

    fun collect(activity: Activity): List<BootSecurityField> {
        val oemUnlock = readOemUnlockSetting(activity)
        val flashLocked = readProperty("ro.boot.flash.locked")
        val vbmetaDeviceState = readProperty("ro.boot.vbmeta.device_state")
        val verifiedBoot = readProperty("ro.boot.verifiedbootstate")
        val verityMode = readProperty("ro.boot.veritymode")

        val lockState = when (flashLocked.value) {
            "1" -> BootSecurityField(
                "Actual bootloader lock state", "LOCKED", "READ_SUCCESS",
                "ro.boot.flash.locked"
            )
            "0" -> BootSecurityField(
                "Actual bootloader lock state", "UNLOCKED", "READ_SUCCESS",
                "ro.boot.flash.locked"
            )
            else -> when (vbmetaDeviceState.value.lowercase(Locale.ROOT)) {
                "locked" -> BootSecurityField(
                    "Actual bootloader lock state", "LOCKED", "READ_SUCCESS",
                    "ro.boot.vbmeta.device_state (fallback)"
                )
                "unlocked" -> BootSecurityField(
                    "Actual bootloader lock state", "UNLOCKED", "READ_SUCCESS",
                    "ro.boot.vbmeta.device_state (fallback)"
                )
                else -> BootSecurityField(
                    "Actual bootloader lock state", "UNKNOWN",
                    combineUnavailable(flashLocked, vbmetaDeviceState),
                    "ro.boot.flash.locked; ro.boot.vbmeta.device_state"
                )
            }
        }

        val verifiedState = when (verifiedBoot.value.lowercase(Locale.ROOT)) {
            "green" -> "GREEN"
            "yellow" -> "YELLOW"
            "orange" -> "ORANGE"
            "red" -> "RED"
            else -> "UNKNOWN"
        }
        val verifiedField = BootSecurityField(
            "Verified Boot state",
            verifiedState,
            if (verifiedState == "UNKNOWN") verifiedBoot.status else "READ_SUCCESS",
            "ro.boot.verifiedbootstate"
        )

        val verityValue = when (verityMode.value.lowercase(Locale.ROOT)) {
            "enforcing" -> "ENFORCING"
            "eio" -> "EIO"
            "logging" -> "LOGGING"
            "disabled" -> "DISABLED"
            else -> "UNKNOWN"
        }
        val verityField = BootSecurityField(
            "dm-verity mode",
            verityValue,
            if (verityValue == "UNKNOWN") verityMode.status else "READ_SUCCESS",
            "ro.boot.veritymode"
        )

        return listOf(oemUnlock, lockState, verifiedField, verityField)
    }

    private fun readOemUnlockSetting(activity: Activity): BootSecurityField {
        return try {
            when (android.provider.Settings.Global.getString(
                activity.contentResolver, OEM_UNLOCK_SETTING
            )) {
                "1" -> BootSecurityField(
                    "OEM unlocking permission setting", "ENABLED", "READ_SUCCESS",
                    "Settings.Global.oem_unlock_enabled"
                )
                "0" -> BootSecurityField(
                    "OEM unlocking permission setting", "DISABLED", "READ_SUCCESS",
                    "Settings.Global.oem_unlock_enabled"
                )
                else -> BootSecurityField(
                    "OEM unlocking permission setting", "UNKNOWN", "UNKNOWN",
                    "Settings.Global.oem_unlock_enabled"
                )
            }
        } catch (_: SecurityException) {
            BootSecurityField(
                "OEM unlocking permission setting", "UNKNOWN", "PERMISSION_DENIED",
                "Settings.Global.oem_unlock_enabled"
            )
        } catch (_: Exception) {
            BootSecurityField(
                "OEM unlocking permission setting", "UNKNOWN", "READ_ERROR",
                "Settings.Global.oem_unlock_enabled"
            )
        }
    }

    private data class PropertyRead(val value: String, val status: String)

    private fun readProperty(key: String): PropertyRead {
        return try {
            val process = ProcessBuilder("/system/bin/getprop", key)
                .redirectErrorStream(true)
                .start()
            if (!process.waitFor(2, java.util.concurrent.TimeUnit.SECONDS)) {
                process.destroyForcibly()
                return PropertyRead("", "READ_TIMEOUT")
            }
            if (process.exitValue() != 0) return PropertyRead("", "READ_ERROR")
            val value = process.inputStream.bufferedReader().use { it.readText() }.trim()
            if (value.isEmpty() || value.equals("unknown", true)) {
                PropertyRead("", "UNKNOWN")
            } else {
                PropertyRead(value, "READ_SUCCESS")
            }
        } catch (_: SecurityException) {
            PropertyRead("", "PERMISSION_DENIED")
        } catch (_: Exception) {
            PropertyRead("", "READ_ERROR")
        }
    }

    private fun combineUnavailable(first: PropertyRead, second: PropertyRead): String {
        return when {
            first.status == "PERMISSION_DENIED" && second.status == "PERMISSION_DENIED" ->
                "PERMISSION_DENIED"
            first.status == "READ_TIMEOUT" || second.status == "READ_TIMEOUT" ->
                "READ_TIMEOUT"
            first.status == "READ_ERROR" && second.status == "READ_ERROR" ->
                "READ_ERROR"
            else -> "UNKNOWN"
        }
    }
}


internal data class PartitionMetadata(
    val name: String,
    val major: Long,
    val minor: Long,
    val sizeKiB: Long
) {
    val sizeMiB: String
        get() = String.format(Locale.US, "%.2f", sizeKiB / 1024.0)
}

internal data class PartitionInventoryResult(
    val partitions: List<PartitionMetadata>,
    val status: String,
    val source: String,
    val note: String?
)

/**
 * RDA.4: reads only the kernel's textual /proc/partitions metadata.
 *
 * The kernel reports capacity in 1 KiB blocks. This inspector never opens
 * raw block-device nodes, sysfs block-device data nodes, mount tables, or
 * partition contents. It performs no storage discovery or modification.
 */
internal object PartitionInventoryInspector {
    private const val SOURCE = "/proc/partitions"

    fun collect(): PartitionInventoryResult {
        val partitions = mutableListOf<PartitionMetadata>()
        var malformedRows = 0
        return try {
            java.io.File(SOURCE).bufferedReader().useLines { lines ->
                lines.forEach { rawLine ->
                    val line = rawLine.trim()
                    if (line.isEmpty() || line.startsWith("major")) return@forEach
                    val columns = line.split(Regex("\\s+"))
                    if (columns.size != 4) {
                        malformedRows++
                        return@forEach
                    }
                    val major = columns[0].toLongOrNull()
                    val minor = columns[1].toLongOrNull()
                    val sizeKiB = columns[2].toLongOrNull()
                    val name = columns[3]
                    if (major == null || minor == null || sizeKiB == null ||
                        sizeKiB < 0L || !name.matches(Regex("[A-Za-z0-9._-]+"))
                    ) {
                        malformedRows++
                        return@forEach
                    }
                    partitions.add(
                        PartitionMetadata(name, major, minor, sizeKiB)
                    )
                }
            }
            val status = when {
                malformedRows > 0 -> "PARTIALLY_AVAILABLE"
                else -> "READ_SUCCESS"
            }
            PartitionInventoryResult(
                partitions = partitions,
                status = status,
                source = SOURCE,
                note = when {
                    malformedRows > 0 ->
                        "$malformedRows row(s) could not be parsed; listed entries are metadata only."
                    partitions.isEmpty() ->
                        "No partition entries were exposed by this source."
                    else ->
                        "Sizes are kernel-reported 1 KiB blocks. This may be an incomplete view and is not a full physical partition map."
                }
            )
        } catch (_: SecurityException) {
            PartitionInventoryResult(
                emptyList(), "PERMISSION_DENIED", SOURCE,
                "Android denied access to this metadata source."
            )
        } catch (_: java.io.FileNotFoundException) {
            PartitionInventoryResult(
                emptyList(), "NOT_PRESENT_OR_HIDDEN", SOURCE,
                "The source could not be opened. It may be absent or hidden by the Android environment; this does not establish that the device has no partitions."
            )
        } catch (_: java.io.IOException) {
            PartitionInventoryResult(
                emptyList(), "READ_ERROR", SOURCE,
                "The metadata source could not be read completely."
            )
        } catch (_: Exception) {
            PartitionInventoryResult(
                emptyList(), "READ_ERROR", SOURCE,
                "An unexpected error prevented metadata inspection."
            )
        }
    }
}


internal data class KernelDeviceTreeField(
    val label: String,
    val value: String,
    val status: String,
    val source: String
)

/**
 * RDA.5: limited read-only kernel and device-tree descriptor inspection.
 *
 * Only kernel release and the device-tree model/compatible/name properties
 * are read. Values are size-bounded and sanitized. Serial-number, chosen,
 * bootargs, memory, firmware, and partition-content nodes are never queried.
 */
internal object KernelDeviceTreeInspector {
    private const val MAX_DESCRIPTOR_BYTES = 4096
    private const val KERNEL_RELEASE_PATH = "/proc/sys/kernel/osrelease"
    private val deviceTreeRoots = listOf(
        "/proc/device-tree",
        "/sys/firmware/devicetree/base"
    )
    private val allowedDescriptors = listOf(
        "model" to "Device-tree model",
        "compatible" to "Device-tree compatible",
        "name" to "Device-tree root name"
    )

    fun collect(): List<KernelDeviceTreeField> {
        val results = mutableListOf<KernelDeviceTreeField>()
        results.add(readDescriptor(
            "Kernel release",
            KERNEL_RELEASE_PATH,
            "System kernel release metadata"
        ))
        allowedDescriptors.forEach { (node, label) ->
            results.add(readDeviceTreeDescriptor(node, label))
        }
        return results
    }

    private fun readDeviceTreeDescriptor(
        node: String,
        label: String
    ): KernelDeviceTreeField {
        var lastStatus = "NOT_PRESENT_OR_HIDDEN"
        var lastSource = deviceTreeRoots.first() + "/" + node
        for (root in deviceTreeRoots) {
            val path = "$root/$node"
            val field = readDescriptor(label, path, "Device-tree descriptor")
            if (field.status == "READ_SUCCESS") return field
            if (field.status == "PERMISSION_DENIED" ||
                field.status == "READ_ERROR" ||
                field.status == "READ_TOO_LARGE"
            ) {
                lastStatus = field.status
                lastSource = path
            }
        }
        return KernelDeviceTreeField(
            label, "Unavailable", lastStatus, lastSource
        )
    }

    private fun readDescriptor(
        label: String,
        path: String,
        sourceDescription: String
    ): KernelDeviceTreeField {
        return try {
            val file = java.io.File(path)
            if (!file.exists()) {
                return KernelDeviceTreeField(
                    label, "Unavailable", "NOT_PRESENT_OR_HIDDEN", path
                )
            }
            if (!file.isFile) {
                return KernelDeviceTreeField(
                    label, "Unavailable", "NOT_A_FILE", path
                )
            }
            if (!file.canRead()) {
                return KernelDeviceTreeField(
                    label, "Unavailable", "PERMISSION_DENIED", path
                )
            }
            val bytes = java.io.FileInputStream(file).use { input ->
                val output = java.io.ByteArrayOutputStream()
                val buffer = ByteArray(512)
                var total = 0
                while (true) {
                    val count = input.read(buffer)
                    if (count < 0) break
                    total += count
                    if (total > MAX_DESCRIPTOR_BYTES) {
                        return KernelDeviceTreeField(
                            label, "Unavailable", "READ_TOO_LARGE", path
                        )
                    }
                    output.write(buffer, 0, count)
                }
                output.toByteArray()
            }
            val decoded = String(bytes, Charsets.UTF_8)
                .replace('\u0000', ',')
                .replace(Regex("[\\r\\n\\t]+"), " ")
                .replace(Regex("\\s*,\\s*"), ", ")
                .replace(Regex("\\s+"), " ")
                .trim(' ', ',')
            val safeValue = decoded
                .filter { it >= ' ' && it != '\u007f' }
                .take(1024)
                .trim()
            if (safeValue.isEmpty()) {
                KernelDeviceTreeField(
                    label, "Unavailable", "UNKNOWN", path
                )
            } else {
                KernelDeviceTreeField(
                    label, safeValue, "READ_SUCCESS",
                    "$sourceDescription ($path)"
                )
            }
        } catch (_: SecurityException) {
            KernelDeviceTreeField(
                label, "Unavailable", "PERMISSION_DENIED", path
            )
        } catch (_: java.io.FileNotFoundException) {
            KernelDeviceTreeField(
                label, "Unavailable", "NOT_PRESENT_OR_HIDDEN", path
            )
        } catch (_: java.io.IOException) {
            KernelDeviceTreeField(
                label, "Unavailable", "READ_ERROR", path
            )
        } catch (_: Exception) {
            KernelDeviceTreeField(
                label, "Unavailable", "READ_ERROR", path
            )
        }
    }
}


internal data class AndroidStorageVolume(
    val description: String,
    val state: String,
    val isPrimary: Boolean,
    val isRemovable: Boolean
)

internal data class AndroidStorageVolumeResult(
    val volumes: List<AndroidStorageVolume>,
    val status: String,
    val note: String?
)

/**
 * RDA.9: enumerates only Android's public logical-storage-volume API.
 * This is not a physical partition inventory. No paths, UUIDs, file contents,
 * mount operations, raw block devices, or storage writes are performed.
 */
internal object AndroidStorageVolumeInspector {
    fun collect(activity: Activity): AndroidStorageVolumeResult {
        return try {
            val manager = activity.getSystemService(android.os.storage.StorageManager::class.java)
                ?: return AndroidStorageVolumeResult(
                    emptyList(), "NOT_SUPPORTED_OR_UNKNOWN",
                    "Android StorageManager is unavailable."
                )
            val volumes = manager.storageVolumes.map { volume ->
                AndroidStorageVolume(
                    description = volume.getDescription(activity)
                        ?.take(120) ?: "Unnamed storage volume",
                    state = volume.state ?: "UNKNOWN",
                    isPrimary = volume.isPrimary,
                    isRemovable = volume.isRemovable
                )
            }
            AndroidStorageVolumeResult(
                volumes = volumes,
                status = if (volumes.isEmpty()) "NO_VOLUMES_REPORTED" else "READ_SUCCESS",
                note = if (volumes.isEmpty()) {
                    "Android did not report any logical storage volumes to this app."
                } else {
                    "Public Android volume metadata only; entries do not identify physical partitions or prove firmware layout."
                }
            )
        } catch (_: SecurityException) {
            AndroidStorageVolumeResult(
                emptyList(), "PERMISSION_DENIED",
                "Android denied access to logical storage-volume metadata."
            )
        } catch (_: Exception) {
            AndroidStorageVolumeResult(
                emptyList(), "READ_ERROR",
                "Android logical storage-volume metadata could not be collected."
            )
        }
    }
}

internal data class AuditExportResult(val success: Boolean, val message: String)

/** RDA.6: explicit MediaStore Downloads export; Android 10+; no storage permission. */
internal object AuditReportExporter {
    private const val MIME_TYPE = "text/plain"
    private const val MAX_NAME_ATTEMPTS = 100

    fun export(activity: Activity, report: String): AuditExportResult {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) {
            return AuditExportResult(false, "Export unsupported: Android 10 or newer is required.")
        }
        val resolver = activity.contentResolver
        val collection = MediaStore.Downloads.EXTERNAL_CONTENT_URI
        val relativePath = Environment.DIRECTORY_DOWNLOADS + "/"
        val timestamp = SimpleDateFormat("yyyyMMdd_HHmmss", Locale.US).format(Date())
        val baseName = "DroidDiag_Device_Audit_" + timestamp
        return try {
            val displayName = findUnusedName(resolver, collection, relativePath, baseName)
                ?: return AuditExportResult(false, "Could not verify an unused filename. No existing file was changed.")
            val values = ContentValues().apply {
                put(MediaStore.MediaColumns.DISPLAY_NAME, displayName)
                put(MediaStore.MediaColumns.MIME_TYPE, MIME_TYPE)
                put(MediaStore.MediaColumns.RELATIVE_PATH, relativePath)
                put(MediaStore.MediaColumns.IS_PENDING, 1)
            }
            val uri = resolver.insert(collection, values)
                ?: return AuditExportResult(false, "Android could not create a report in Downloads.")
            val output = resolver.openOutputStream(uri, "w")
                ?: return AuditExportResult(false, "A pending report entry was created, but its output stream could not be opened.")
            output.use { stream ->
                stream.write(report.toByteArray(Charsets.UTF_8))
                stream.flush()
            }
            val publishValues = ContentValues().apply {
                put(MediaStore.MediaColumns.IS_PENDING, 0)
            }
            val published = resolver.update(uri, publishValues, null, null)
            if (published <= 0) {
                AuditExportResult(false, "Report data was written, but publication was not confirmed. Check Downloads for " + displayName + ".")
            } else {
                AuditExportResult(true, "Saved to Downloads/" + displayName)
            }
        } catch (_: SecurityException) {
            AuditExportResult(false, "Android denied report export. No storage permission was requested.")
        } catch (_: java.io.IOException) {
            AuditExportResult(false, "A file I/O error interrupted export. Check Downloads before retrying.")
        } catch (_: Exception) {
            AuditExportResult(false, "Report export failed. Check Downloads before retrying.")
        }
    }

    private fun findUnusedName(
        resolver: android.content.ContentResolver,
        collection: android.net.Uri,
        relativePath: String,
        baseName: String
    ): String? {
        for (index in 0 until MAX_NAME_ATTEMPTS) {
            val suffix = if (index == 0) "" else "_" + index.toString().padStart(2, '0')
            val candidate = baseName + suffix + ".txt"
            val cursor = resolver.query(
                collection,
                arrayOf(MediaStore.MediaColumns._ID),
                MediaStore.MediaColumns.DISPLAY_NAME + " = ? AND " + MediaStore.MediaColumns.RELATIVE_PATH + " = ?",
                arrayOf(candidate, relativePath),
                null
            ) ?: return null
            val exists = cursor.use { it.moveToFirst() }
            if (!exists) return candidate
        }
        return null
    }
}
