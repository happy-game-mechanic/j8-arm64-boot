package org.droiddiag.app

import android.hardware.usb.UsbConstants
import android.hardware.usb.UsbDevice
import android.hardware.usb.UsbDeviceConnection
import android.hardware.usb.UsbEndpoint
import android.hardware.usb.UsbInterface
import android.hardware.usb.UsbManager
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.min

/** USB Mass Storage Bulk-Only Transport with SCSI READ/WRITE(10). */
internal class UsbMassStorageTransport private constructor(
    private val connection: UsbDeviceConnection,
    private val iface: UsbInterface,
    private val bulkIn: UsbEndpoint,
    private val bulkOut: UsbEndpoint
) : AutoCloseable {
    data class DeviceInfo(
        val vendor: String,
        val product: String,
        val blockSize: Int,
        val blockCount: Long
    ) {
        val capacityBytes: Long get() = blockSize.toLong() * blockCount
        val capacityText: String get() = String.format(
            java.util.Locale.ROOT, "%.2f GiB", capacityBytes.toDouble() / (1024.0 * 1024.0 * 1024.0)
        )
    }

    private var tag = 1
    private var closed = false

    companion object {
        private const val TIMEOUT_MS = 5000
        private const val MAX_TRANSFER = 16 * 1024

        fun open(manager: UsbManager, device: UsbDevice): UsbMassStorageTransport {
            if (!manager.hasPermission(device)) throw IOException("USB permission has not been granted")
            var selected: UsbInterface? = null
            var input: UsbEndpoint? = null
            var output: UsbEndpoint? = null
            for (i in 0 until device.interfaceCount) {
                val candidate = device.getInterface(i)
                if (candidate.interfaceClass != UsbConstants.USB_CLASS_MASS_STORAGE) continue
                if (candidate.interfaceProtocol != 0x50) continue
                var candidateIn: UsbEndpoint? = null
                var candidateOut: UsbEndpoint? = null
                for (e in 0 until candidate.endpointCount) {
                    val endpoint = candidate.getEndpoint(e)
                    if (endpoint.type != UsbConstants.USB_ENDPOINT_XFER_BULK) continue
                    if (endpoint.direction == UsbConstants.USB_DIR_IN) candidateIn = endpoint
                    if (endpoint.direction == UsbConstants.USB_DIR_OUT) candidateOut = endpoint
                }
                if (candidateIn != null && candidateOut != null) {
                    selected = candidate
                    input = candidateIn
                    output = candidateOut
                    break
                }
            }
            val massInterface = selected ?: throw IOException(
                "USB device does not expose a supported Mass Storage Bulk-Only interface"
            )
            val inEndpoint = input ?: throw IOException("USB bulk-IN endpoint is missing")
            val outEndpoint = output ?: throw IOException("USB bulk-OUT endpoint is missing")
            val connection = manager.openDevice(device) ?: throw IOException("Android could not open the USB device")
            if (!connection.claimInterface(massInterface, true)) {
                connection.close()
                throw IOException("Android would not grant exclusive access to the USB storage interface. " +
                    "Close file managers and unmount/eject the USB device, then reconnect it.")
            }
            return UsbMassStorageTransport(connection, massInterface, inEndpoint, outEndpoint)
        }
    }

    fun inspect(): DeviceInfo {
        val inquiry = ByteArray(36)
        val cdb = ByteArray(6)
        cdb[0] = 0x12
        cdb[4] = inquiry.size.toByte()
        execute(cdb, inquiry.size, null, inquiry)
        val vendor = String(inquiry, 8, 8, Charsets.US_ASCII).trim()
        val product = String(inquiry, 16, 16, Charsets.US_ASCII).trim()
        val capacity = ByteArray(8)
        execute(byteArrayOf(0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0), capacity.size, null, capacity)
        val lastLba = readU32BE(capacity, 0)
        val blockSize = readU32BE(capacity, 4)
        if (lastLba == 0xffffffffL) throw IOException("USB capacity exceeds READ CAPACITY(10); 16-byte SCSI capacity is not supported")
        if (blockSize != 512L) throw IOException("Unsupported USB sector size: $blockSize bytes (expected 512)")
        return DeviceInfo(vendor.ifEmpty { "Unknown vendor" }, product.ifEmpty { "USB mass storage" },
            blockSize.toInt(), lastLba + 1L)
    }

    /** Formats one MBR partition as FAT32. This creates a filesystem, not a bootloader. */
    fun formatFat32(info: DeviceInfo) {
        ensureOpen()
        if (info.blockSize != 512 || info.blockCount < 70000L)
            throw IOException("USB is too small for this FAT32 layout (minimum about 35 MiB)")
        if (info.blockCount > 0xffffffffL)
            throw IOException("USB exceeds the supported MBR 2 TiB address range")
        val start = 2048L
        val partitionSectors = info.blockCount - start
        if (partitionSectors <= 0 || partitionSectors > 0xffffffffL)
            throw IOException("USB capacity cannot be represented by the selected MBR layout")

        val layout = fat32Layout(partitionSectors)
        val mbr = ByteArray(512)
        val p = 446
        mbr[p] = 0
        mbr[p + 1] = 0xFE.toByte(); mbr[p + 2] = 0xFF.toByte(); mbr[p + 3] = 0xFF.toByte()
        mbr[p + 4] = 0x0C.toByte()
        mbr[p + 5] = 0xFE.toByte(); mbr[p + 6] = 0xFF.toByte(); mbr[p + 7] = 0xFF.toByte()
        putU32LE(mbr, p + 8, start)
        putU32LE(mbr, p + 12, partitionSectors)
        mbr[510] = 0x55.toByte(); mbr[511] = 0xAA.toByte()
        writeSectors(0, 1, mbr)

        val boot = ByteArray(512)
        boot[0] = 0xEB.toByte(); boot[1] = 0x58; boot[2] = 0x90.toByte()
        "DDVMFAT ".toByteArray(Charsets.US_ASCII).copyInto(boot, 3)
        putU16LE(boot, 11, 512)
        boot[13] = layout.sectorsPerCluster.toByte()
        putU16LE(boot, 14, 32)
        boot[16] = 2
        putU16LE(boot, 17, 0)
        putU16LE(boot, 19, 0)
        boot[21] = 0xF8.toByte()
        putU16LE(boot, 22, 0)
        putU16LE(boot, 24, 63)
        putU16LE(boot, 26, 255)
        putU32LE(boot, 28, start)
        putU32LE(boot, 32, partitionSectors)
        putU32LE(boot, 36, layout.fatSectors)
        putU16LE(boot, 40, 0)
        putU16LE(boot, 42, 0)
        putU32LE(boot, 44, 2)
        putU16LE(boot, 48, 1)
        putU16LE(boot, 50, 6)
        boot[64] = 0x80.toByte()
        boot[66] = 0x29.toByte()
        putU32LE(boot, 67, 0x4444564DL)
        "DROIDDIAG  ".toByteArray(Charsets.US_ASCII).copyInto(boot, 71)
        "FAT32   ".toByteArray(Charsets.US_ASCII).copyInto(boot, 82)
        boot[510] = 0x55.toByte(); boot[511] = 0xAA.toByte()
        writeSectors(start, 1, boot)
        writeSectors(start + 6, 1, boot)

        val fsInfo = ByteArray(512)
        putU32LE(fsInfo, 0, 0x41615252L)
        putU32LE(fsInfo, 484, 0x61417272L)
        putU32LE(fsInfo, 488, layout.clusterCount - 1L)
        putU32LE(fsInfo, 492, 3)
        putU32LE(fsInfo, 508, 0xAA550000L)
        writeSectors(start + 1, 1, fsInfo)
        writeSectors(start + 7, 1, fsInfo)

        val fatStart = start + 32
        zeroSectors(fatStart, layout.fatSectors)
        zeroSectors(fatStart + layout.fatSectors, layout.fatSectors)
        val firstFatSector = ByteArray(512)
        putU32LE(firstFatSector, 0, 0x0FFFFFF8L)
        putU32LE(firstFatSector, 4, 0xFFFFFFFFL)
        putU32LE(firstFatSector, 8, 0x0FFFFFFFL)
        writeSectors(fatStart, 1, firstFatSector)
        writeSectors(fatStart + layout.fatSectors, 1, firstFatSector)
        val dataStart = fatStart + 2L * layout.fatSectors
        zeroSectors(dataStart, layout.sectorsPerCluster.toLong())

        val verifyMbr = readSectors(0, 1)
        val verifyBoot = readSectors(start, 1)
        val verifyFat = readSectors(fatStart, 1)
        if (verifyMbr[510] != 0x55.toByte() || verifyMbr[511] != 0xAA.toByte() ||
            (verifyMbr[450].toInt() and 0xff) != 0x0C ||
            verifyBoot[510] != 0x55.toByte() || verifyBoot[511] != 0xAA.toByte() ||
            verifyBoot[82] != 'F'.code.toByte() || verifyBoot[83] != 'A'.code.toByte() ||
            verifyFat[8] != 0xFF.toByte() || verifyFat[9] != 0xFF.toByte())
            throw IOException("USB format read-back verification failed")
    }

    private data class FatLayout(val sectorsPerCluster: Int, val fatSectors: Long, val clusterCount: Long)

    private fun fat32Layout(partitionSectors: Long): FatLayout {
        for (spc in intArrayOf(64, 32, 16, 8, 4, 2, 1)) {
            var fat = 1L
            repeat(8) {
                val clusters = (partitionSectors - 32L - 2L * fat) / spc
                val needed = ((clusters + 2L) * 4L + 511L) / 512L
                if (needed == fat) {
                    if (clusters in 65525L..0x0FFFFFF5L) return FatLayout(spc, fat, clusters)
                    return@repeat
                }
                fat = needed
            }
        }
        throw IOException("USB capacity cannot be represented as a valid FAT32 volume")
    }

    private fun zeroSectors(lba: Long, count: Long) {
        val zero = ByteArray(128 * 512)
        var current = lba
        var remaining = count
        while (remaining > 0) {
            val sectors = min(remaining, 128L).toInt()
            writeSectors(current, sectors, if (sectors == 128) zero else ByteArray(sectors * 512))
            current += sectors
            remaining -= sectors
        }
    }

    private fun readSectors(lba: Long, count: Int): ByteArray {
        if (count <= 0 || count > MAX_TRANSFER / 512)
            throw IOException("USB read request exceeds the bounded transfer size")
        val cdb = ByteArray(10)
        cdb[0] = 0x28
        putU32BE(cdb, 2, lba)
        putU16BE(cdb, 7, count)
        val data = ByteArray(count * 512)
        execute(cdb, data.size, null, data)
        return data
    }

    private fun writeSectors(lba: Long, count: Int, data: ByteArray) {
        if (data.size != count * 512) throw IOException("Internal sector buffer length mismatch")
        if (lba < 0 || count <= 0 || lba + count > 0x1_0000_0000L)
            throw IOException("USB sector address is outside the supported range")
        var offset = 0
        var current = lba
        var remaining = count
        while (remaining > 0) {
            val sectors = min(remaining, MAX_TRANSFER / 512)
            val bytes = sectors * 512
            val cdb = ByteArray(10)
            cdb[0] = 0x2A
            putU32BE(cdb, 2, current)
            putU16BE(cdb, 7, sectors)
            execute(cdb, bytes, data.copyOfRange(offset, offset + bytes), null)
            current += sectors
            remaining -= sectors
            offset += bytes
        }
    }

    private fun execute(cdb: ByteArray, transferLength: Int, dataOut: ByteArray?, dataIn: ByteArray?) {
        ensureOpen()
        val commandTag = tag++
        val cbw = ByteBuffer.allocate(31).order(ByteOrder.LITTLE_ENDIAN)
        cbw.putInt(0x43425355)
        cbw.putInt(commandTag)
        cbw.putInt(transferLength)
        cbw.put(if (dataIn != null) 0x80.toByte() else 0.toByte())
        cbw.put(0)
        cbw.put(cdb.size.toByte())
        cbw.put(cdb.copyOf(16))
        transferOut(cbw.array())
        if (transferLength > 0) {
            if (dataIn != null) transferIn(dataIn)
            else if (dataOut != null) transferOut(dataOut)
            else throw IOException("SCSI data phase has no buffer")
        }
        val csw = ByteArray(13)
        transferIn(csw)
        val status = ByteBuffer.wrap(csw).order(ByteOrder.LITTLE_ENDIAN)
        if (status.int != 0x53425355 || status.int != commandTag)
            throw IOException("USB Mass Storage returned an invalid command status")
        status.int // residue
        if ((status.get().toInt() and 0xff) != 0)
            throw IOException("USB Mass Storage command failed (SCSI status)")
    }

    private fun transferOut(bytes: ByteArray) {
        var offset = 0
        while (offset < bytes.size) {
            val size = min(MAX_TRANSFER, bytes.size - offset)
            val sent = connection.bulkTransfer(bulkOut, bytes, offset, size, TIMEOUT_MS)
            if (sent != size) throw IOException("USB bulk write failed ($sent/$size bytes)")
            offset += sent
        }
    }

    private fun transferIn(bytes: ByteArray) {
        var offset = 0
        while (offset < bytes.size) {
            val size = min(MAX_TRANSFER, bytes.size - offset)
            val received = connection.bulkTransfer(bulkIn, bytes, offset, size, TIMEOUT_MS)
            if (received <= 0) throw IOException("USB bulk read failed ($received bytes)")
            offset += received
        }
    }

    private fun ensureOpen() {
        if (closed) throw IOException("USB storage connection is closed")
    }

    override fun close() {
        if (!closed) {
            closed = true
            runCatching { connection.releaseInterface(iface) }
            connection.close()
        }
    }

    private fun readU32BE(data: ByteArray, offset: Int): Long =
        ((data[offset].toLong() and 0xff) shl 24) or
            ((data[offset + 1].toLong() and 0xff) shl 16) or
            ((data[offset + 2].toLong() and 0xff) shl 8) or
            (data[offset + 3].toLong() and 0xff)

    private fun putU16LE(data: ByteArray, offset: Int, value: Int) {
        data[offset] = value.toByte(); data[offset + 1] = (value ushr 8).toByte()
    }
    private fun putU32LE(data: ByteArray, offset: Int, value: Long) {
        for (i in 0..3) data[offset + i] = (value ushr (8 * i)).toByte()
    }
    private fun putU16BE(data: ByteArray, offset: Int, value: Int) {
        data[offset] = (value ushr 8).toByte(); data[offset + 1] = value.toByte()
    }
    private fun putU32BE(data: ByteArray, offset: Int, value: Long) {
        for (i in 0..3) data[offset + i] = (value ushr (24 - 8 * i)).toByte()
    }
}
