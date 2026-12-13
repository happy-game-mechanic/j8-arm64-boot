package org.droiddiag.app

import android.hardware.usb.UsbConstants
import android.hardware.usb.UsbDevice
import android.hardware.usb.UsbDeviceConnection
import android.hardware.usb.UsbEndpoint
import android.hardware.usb.UsbManager
import java.io.IOException
import java.util.zip.CRC32

/** Read-only USB Mass Storage Bulk-Only Transport: SCSI INQUIRY, READ CAPACITY(10), READ(10). */
internal object UsbMassStorageReader {
    private const val TIMEOUT_MS = 5000
    private const val MAX_GPT_ENTRIES = 128
    private const val MAX_GPT_ENTRY_BYTES = 16384
    private var nextTag = 1

    fun inspect(manager: UsbManager, device: UsbDevice): String {
        if (!manager.hasPermission(device)) throw IOException("USB permission was not granted")
        val pair = findMassStorageInterface(device)
            ?: throw IOException("No USB Mass Storage Bulk-Only interface found")
        val connection = manager.openDevice(device)
            ?: throw IOException("Android could not open the USB device")
        try {
            // Do not force-claim: never detach or override a system/kernel interface owner.
            if (!connection.claimInterface(pair.first, false))
                throw IOException("USB interface is owned by Android or another driver; left untouched")
            try {
                val transport = BotTransport(connection, pair.second.first, pair.second.second)
                val inquiry = transport.command(byteArrayOf(0x12, 0, 0, 0, 36, 0), 36)
                val vendor = ascii(inquiry, 8, 8)
                val product = ascii(inquiry, 16, 16)
                val capacity = transport.command(
                    byteArrayOf(0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0), 8
                )
                val lastLba = u32be(capacity, 0)
                val sectorSize = u32be(capacity, 4)
                if (sectorSize != 512L)
                    throw IOException("Unsupported USB logical sector size: $sectorSize bytes")
                if (lastLba < 1L || lastLba >= 0xffffffffL)
                    throw IOException("USB capacity is outside supported READ(10) range")
                val mbr = transport.readSector(0)
                return "USB device: $vendor $product\nCapacity: ${lastLba + 1} sectors · 512 bytes/sector\n" +
                    inspectPartitionTable(transport, mbr, lastLba + 1)
            } finally {
                connection.releaseInterface(pair.first)
            }
        } finally {
            connection.close()
        }
    }

    private fun findMassStorageInterface(device: UsbDevice): Pair<android.hardware.usb.UsbInterface, Pair<UsbEndpoint, UsbEndpoint>>? {
        for (i in 0 until device.interfaceCount) {
            val intf = device.getInterface(i)
            if (intf.interfaceClass != UsbConstants.USB_CLASS_MASS_STORAGE ||
                intf.interfaceSubclass != 0x06 || intf.interfaceProtocol != 0x50) continue
            var input: UsbEndpoint? = null
            var output: UsbEndpoint? = null
            for (e in 0 until intf.endpointCount) {
                val endpoint = intf.getEndpoint(e)
                if (endpoint.type != UsbConstants.USB_ENDPOINT_XFER_BULK) continue
                if (endpoint.direction == UsbConstants.USB_DIR_IN) input = endpoint
                if (endpoint.direction == UsbConstants.USB_DIR_OUT) output = endpoint
            }
            if (input != null && output != null) return Pair(intf, Pair(input, output))
        }
        return null
    }

    private class BotTransport(
        private val connection: UsbDeviceConnection,
        private val input: UsbEndpoint,
        private val output: UsbEndpoint
    ) {
        fun readSector(lba: Long): ByteArray {
            if (lba < 0 || lba > 0xffffffffL) throw IOException("Sector address is invalid")
            val cdb = byteArrayOf(
                0x28, 0,
                (lba ushr 24).toByte(), (lba ushr 16).toByte(),
                (lba ushr 8).toByte(), lba.toByte(),
                0, 0, 1, 0
            )
            return command(cdb, 512)
        }

        fun command(cdb: ByteArray, expectedInBytes: Int): ByteArray {
            if (cdb.isEmpty() || cdb.size > 16 || expectedInBytes < 0)
                throw IOException("Invalid SCSI command")
            val tag = synchronized(UsbMassStorageReader) {
                val value = nextTag
                nextTag = if (nextTag == Int.MAX_VALUE) 1 else nextTag + 1
                value
            }
            val cbw = ByteArray(31)
            put32le(cbw, 0, 0x43425355L)
            put32le(cbw, 4, tag.toLong() and 0xffffffffL)
            put32le(cbw, 8, expectedInBytes.toLong())
            cbw[12] = if (expectedInBytes > 0) 0x80.toByte() else 0
            cbw[13] = 0
            cbw[14] = cdb.size.toByte()
            System.arraycopy(cdb, 0, cbw, 15, cdb.size)
            transferOut(cbw)
            val data = ByteArray(expectedInBytes)
            if (expectedInBytes > 0) transferIn(data)
            val csw = ByteArray(13)
            transferIn(csw)
            if (u32le(csw, 0) != 0x53425355L ||
                u32le(csw, 4) != (tag.toLong() and 0xffffffffL))
                throw IOException("Invalid USB mass-storage command status")
            if (u32le(csw, 8) != 0L)
                throw IOException("USB mass-storage command returned incomplete data")
            when (csw[12].toInt() and 0xff) {
                0 -> return data
                1 -> throw IOException("USB device rejected a read-only SCSI command")
                else -> throw IOException("USB mass-storage transport reported a phase error")
            }
        }

        private fun transferOut(bytes: ByteArray) {
            var offset = 0
            while (offset < bytes.size) {
                val count = connection.bulkTransfer(output, bytes, offset, bytes.size - offset, TIMEOUT_MS)
                if (count <= 0) throw IOException("USB command transfer failed")
                offset += count
            }
        }

        private fun transferIn(bytes: ByteArray) {
            var offset = 0
            while (offset < bytes.size) {
                val count = connection.bulkTransfer(input, bytes, offset, bytes.size - offset, TIMEOUT_MS)
                if (count <= 0) throw IOException("USB read transfer failed")
                offset += count
            }
        }
    }

    private fun inspectPartitionTable(transport: BotTransport, mbr: ByteArray, totalSectors: Long): String {
        if (mbr[510] != 0x55.toByte() || mbr[511] != 0xaa.toByte())
            return "Partition table: no valid MBR signature (0x55AA)."
        val entries = (0 until 4).map { index ->
            val off = 446 + index * 16
            Triple(mbr[off + 4].toInt() and 0xff, u32le(mbr, off + 8), u32le(mbr, off + 12))
        }
        if (entries.any { it.first == 0xee }) {
            val header = transport.readSector(1)
            if (String(header, 0, 8, Charsets.US_ASCII) != "EFI PART")
                return "Partition table: protective MBR found, but GPT header signature is invalid."
            val headerSize = u32le(header, 12).toInt()
            if (headerSize !in 92..512) throw IOException("GPT header size is invalid")
            val expectedHeaderCrc = u32le(header, 16)
            val headerCopy = header.copyOf()
            put32le(headerCopy, 16, 0)
            if (CRC32().apply { update(headerCopy, 0, headerSize) }.value != expectedHeaderCrc)
                throw IOException("GPT primary header CRC validation failed")
            val currentLba = u64le(header, 24)
            val backupLba = u64le(header, 32)
            val firstUsable = u64le(header, 40)
            val lastUsable = u64le(header, 48)
            val entriesLba = u64le(header, 72)
            val entryCount = u32le(header, 80)
            val entrySize = u32le(header, 84)
            val expectedEntriesCrc = u32le(header, 88)
            if (currentLba != 1L || backupLba != totalSectors - 1 ||
                firstUsable > lastUsable || lastUsable >= totalSectors ||
                entryCount !in 1L..MAX_GPT_ENTRIES.toLong() || entrySize != 128L || entriesLba < 2L)
                throw IOException("GPT primary header fields are outside supported bounds")
            val byteCount = entryCount.toInt() * entrySize.toInt()
            if (byteCount > MAX_GPT_ENTRY_BYTES) throw IOException("GPT entry array exceeds inspection limit")
            val sectorCount = (byteCount + 511) / 512
            if (entriesLba > totalSectors - sectorCount)
                throw IOException("GPT entry array extends beyond the USB device")
            val array = ByteArray(sectorCount * 512)
            for (i in 0 until sectorCount) {
                val sector = transport.readSector(entriesLba + i)
                System.arraycopy(sector, 0, array, i * 512, 512)
            }
            if (CRC32().apply { update(array, 0, byteCount) }.value != expectedEntriesCrc)
                throw IOException("GPT partition-entry CRC validation failed")
            val lines = mutableListOf<String>()
            for (i in 0 until entryCount.toInt()) {
                val off = i * 128
                if (allZero(array, off, 16)) continue
                val first = u64le(array, off + 32)
                val last = u64le(array, off + 40)
                if (first > last || first < firstUsable || last > lastUsable)
                    throw IOException("GPT partition ${i + 1} has an invalid LBA range")
                lines.add("GPT partition ${i + 1}: ${utf16Name(array, off + 56, 72)} · type ${guid(array, off)} · LBA $first–$last")
            }
            return "Partition table: GPT (primary header and entry-array CRCs valid)\n" +
                "GPT backup header not read in this inspection stage.\n" +
                if (lines.isEmpty()) "No allocated GPT entries found." else lines.joinToString("\n")
        }
        val lines = entries.mapIndexedNotNull { index, entry ->
            val (type, start, count) = entry
            if (type == 0 && start == 0L && count == 0L) return@mapIndexedNotNull null
            if (type == 0 || count == 0L || start == 0L || start + count > totalSectors)
                throw IOException("MBR partition ${index + 1} has an invalid range")
            "MBR partition ${index + 1}: type 0x${type.toString(16).padStart(2, '0')} · LBA $start · $count sectors"
        }
        return "Partition table: MBR (0x55AA signature valid)\n" +
            if (lines.isEmpty()) "No primary partitions found." else lines.joinToString("\n")
    }

    private fun ascii(data: ByteArray, offset: Int, length: Int): String =
        String(data, offset, length, Charsets.US_ASCII).trim().trim('\u0000')

    private fun guid(data: ByteArray, offset: Int): String {
        val b = data.copyOfRange(offset, offset + 16)
        return String.format(
            "%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X",
            b[3], b[2], b[1], b[0], b[5], b[4], b[7], b[6],
            b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]
        )
    }

    private fun utf16Name(data: ByteArray, offset: Int, length: Int): String =
        String(data, offset, length, Charsets.UTF_16LE).substringBefore('\u0000').ifBlank { "(unnamed)" }

    private fun allZero(data: ByteArray, offset: Int, length: Int): Boolean {
        for (i in offset until offset + length) if (data[i].toInt() != 0) return false
        return true
    }

    private fun u32le(data: ByteArray, offset: Int): Long =
        (data[offset].toLong() and 0xff) or
            ((data[offset + 1].toLong() and 0xff) shl 8) or
            ((data[offset + 2].toLong() and 0xff) shl 16) or
            ((data[offset + 3].toLong() and 0xff) shl 24)

    private fun u32be(data: ByteArray, offset: Int): Long =
        ((data[offset].toLong() and 0xff) shl 24) or
            ((data[offset + 1].toLong() and 0xff) shl 16) or
            ((data[offset + 2].toLong() and 0xff) shl 8) or
            (data[offset + 3].toLong() and 0xff)

    private fun u64le(data: ByteArray, offset: Int): Long {
        val low = u32le(data, offset)
        val high = u32le(data, offset + 4)
        if (high > 0x7fffffffL) throw IOException("GPT LBA exceeds supported signed range")
        return (high shl 32) or low
    }

    private fun put32le(data: ByteArray, offset: Int, value: Long) {
        for (i in 0..3) data[offset + i] = (value ushr (i * 8)).toByte()
    }
}
