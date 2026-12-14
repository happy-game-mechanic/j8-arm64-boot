package org.droiddiag.app

import android.content.Context

/**
 * Legacy Android-managed volume inspection is intentionally disabled.
 *
 * DDVM must use only an explicitly selected USB Host Mass Storage device
 * through UsbManager. Android StorageManager removable-volume enumeration
 * can include SD cards and must never be used by DDVM.
 */
@Deprecated("DDVM supports explicitly selected USB Host Mass Storage devices only.")
internal object UsbVolumeDiscovery {
    fun inspect(context: Context): String =
        "Android-managed storage discovery is disabled. DDVM does not inspect, unmount, eject, " +
            "format, or modify internal storage or SD cards. Select a USB Host Mass Storage device."
}
