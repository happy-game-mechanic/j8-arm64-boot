package org.droiddiag.app

import android.content.Context
import android.os.Build
import android.os.Environment
import android.os.storage.StorageManager
import android.os.storage.StorageVolume
import java.io.File
import java.io.IOException
import java.util.Locale

/** Android-managed mounted removable-volume discovery. Directory names only; no file contents or writes. */
internal object UsbVolumeDiscovery {
    private const val MAX_ROOT_ENTRIES = 512
    private const val MAX_MARKER_ENTRIES = 128

    fun inspect(context: Context): String {
        val manager = context.getSystemService(Context.STORAGE_SERVICE) as? StorageManager
            ?: throw IOException("Android StorageManager is unavailable")
        val removable = manager.storageVolumes.filter { it.isRemovable }
        if (removable.isEmpty()) return "Android reports no removable storage volumes."
        val roots = discoverExternalRoots(context)
        return removable.joinToString("\n\n") { inspectVolume(context, it, roots) } +
            "\n\nAndroid-managed read-only discovery. No raw USB interface was claimed, " +
            "no file contents were opened, and no storage data was changed."
    }

    private fun inspectVolume(context: Context, volume: StorageVolume, roots: List<File>): String {
        val description = runCatching { volume.getDescription(context) }.getOrDefault("Removable storage")
        val state = volume.state
        val header = "Removable volume: $description · UUID ${volume.uuid ?: "(unavailable)"} · state $state"
        if (state != Environment.MEDIA_MOUNTED && state != Environment.MEDIA_MOUNTED_READ_ONLY)
            return "$header\nVolume is not mounted; directory inspection skipped."
        val root = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) volume.directory
            else roots.firstOrNull { volume.uuid != null && it.name.equals(volume.uuid, true) }
        if (root == null)
            return "$header\nAndroid reports the volume mounted, but no safely matched public filesystem path is available."
        if (!root.isDirectory || !root.canRead())
            return "$header\nMounted volume path is not readable by this app."
        val entries = root.listFiles()
            ?: return "$header\nAndroid exposes the volume, but denies listing its root."
        val bounded = entries.take(MAX_ROOT_ENTRIES)
        val names = bounded.map { it.name }.sorted()
        val markers = mutableListOf<String>()
        for (entry in bounded) {
            val lower = entry.name.lowercase(Locale.ROOT)
            if (lower.contains("ventoy") || lower == "efi" || lower == "boot" || lower.endsWith(".iso"))
                markers.add(entry.name + if (entry.isDirectory) "/" else "")
            if (entry.isDirectory && (lower == "efi" || lower == "ventoy" || lower == "boot")) {
                entry.listFiles()?.take(MAX_MARKER_ENTRIES)?.forEach { child ->
                    val name = child.name
                    val childLower = name.lowercase(Locale.ROOT)
                    if (childLower.contains("ventoy") || childLower == "bootx64.efi" ||
                        childLower == "bootia32.efi" || childLower.endsWith(".json"))
                        markers.add(entry.name + "/" + name + if (child.isDirectory) "/" else "")
                    if (entry.name.equals("EFI", true) && child.isDirectory && child.name.equals("BOOT", true)) {
                        child.listFiles()?.take(MAX_MARKER_ENTRIES)?.forEach { bootFile ->
                            if (bootFile.name.endsWith(".efi", ignoreCase = true))
                                markers.add(entry.name + "/" + child.name + "/" + bootFile.name)
                        }
                    }
                }
            }
        }
        val truncation = if (entries.size > MAX_ROOT_ENTRIES) " (first $MAX_ROOT_ENTRIES only)" else ""
        val markerSummary = if (markers.isEmpty())
            "No obvious Ventoy/EFI/boot/ISO names found in accessible directory names."
        else "Possible boot/Ventoy entries: ${markers.distinct().sorted().joinToString(", ")}"
        val visibleNames = names.take(80).joinToString(", ") + if (names.size > 80) ", …" else ""
        return "$header\nMounted path: ${root.absolutePath}\nRoot entries: ${names.size}$truncation" +
            "\nVisible names: $visibleNames\n$markerSummary"
    }

    /** API 29 fallback: derive a root only from Android-provided app-specific external paths. */
    private fun discoverExternalRoots(context: Context): List<File> =
        context.getExternalFilesDirs(null).mapNotNull { appFiles ->
            if (appFiles == null) return@mapNotNull null
            val path = runCatching { appFiles.canonicalFile.path }.getOrNull() ?: return@mapNotNull null
            val suffix = "/Android/data/${context.packageName}/files"
            if (!path.endsWith(suffix, ignoreCase = true)) return@mapNotNull null
            File(path.substring(0, path.length - suffix.length))
        }
}
