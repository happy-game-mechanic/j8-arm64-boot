package org.droiddiag.app

/**
 * Raw USB Mass Storage transport is intentionally disabled.
 *
 * Android owns the USB storage interface on the supported handset. DroidDiag
 * therefore uses UsbVolumeDiscovery and Android's mounted StorageVolume API.
 * Do not add force-claim or raw SCSI access here.
 */
@Deprecated("Use UsbVolumeDiscovery; Android-managed mounted-volume access only.")
internal object UsbMassStorageReader
