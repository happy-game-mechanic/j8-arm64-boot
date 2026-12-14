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
    private var inspectedInfo: DeviceInfo? = null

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
                throw IOException("Android would not grant exclusive access to the USB Mass Storage interface. " +
                    "Close apps currently using this USB device, then reconnect the USB device. DDVM will not unmount Android storage.")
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
            blockSize.toInt(), lastLba + 1L).also { inspectedInfo = it }
    }

    /** Creates one MBR Linux partition containing a clean ext2 filesystem. No bootloader is installed. */
    fun formatExt2(info: DeviceInfo) {
        ensureOpen()
        if (info.blockSize != 512 || info.blockCount < 2048L + 8192L)
            throw IOException("USB is too small for the DDVM ext2 layout (minimum about 5 MiB)")
        if (info.blockCount > 0xffffffffL)
            throw IOException("USB exceeds the supported MBR 2 TiB address range")

        val partitionStart = 2048L
        val partitionSectors = info.blockCount - partitionStart
        if (partitionSectors <= 0 || partitionSectors > 0xffffffffL)
            throw IOException("USB capacity cannot be represented by the selected MBR layout")

        // ext2 uses 4 KiB blocks, 32,768 blocks per group, and 128-byte inodes.
        // These conservative features match DDVM's ext2 reader: FILETYPE + SPARSE_SUPER only.
        val blockSize = 4096
        val sectorsPerBlock = blockSize / 512
        val blockCount = partitionSectors / sectorsPerBlock
        val blocksPerGroup = 32768L
        val inodesPerGroup = 128
        val inodeSize = 128
        if (blockCount < 1024L || blockCount > 0xffffffffL)
            throw IOException("USB capacity is outside the supported ext2 block range")

        val groupCountLong = (blockCount + blocksPerGroup - 1L) / blocksPerGroup
        if (groupCountLong <= 0L || groupCountLong > Int.MAX_VALUE / 32)
            throw IOException("USB requires too many ext2 block groups")
        val groupCount = groupCountLong.toInt()
        val descriptorBlocks = (groupCount * 32 + blockSize - 1) / blockSize
        val inodeCount = groupCountLong * inodesPerGroup.toLong()
        if (inodeCount > 0xffffffffL)
            throw IOException("USB requires too many ext2 inodes")

        data class GroupLayout(
            val start: Long,
            val validBlocks: Int,
            val hasSuper: Boolean,
            val blockBitmap: Long,
            val inodeBitmap: Long,
            val inodeTable: Long,
            val rootBlock: Long,
            val allocatedBlocks: Int,
            val freeBlocks: Int,
            val freeInodes: Int,
            val usedDirectories: Int
        )

        fun hasSparseSuper(group: Int): Boolean {
            if (group <= 1) return true
            for (factor in intArrayOf(3, 5, 7)) {
                var value = group
                while (value > 1 && value % factor == 0) value /= factor
                if (value == 1) return true
            }
            return false
        }

        val groups = ArrayList<GroupLayout>(groupCount)
        var totalFreeBlocks = 0L
        var totalFreeInodes = 0L
        for (group in 0 until groupCount) {
            val groupStart = group.toLong() * blocksPerGroup
            val validBlocks = min(blocksPerGroup, blockCount - groupStart).toInt()
            val hasSuper = hasSparseSuper(group)
            val prefixBlocks = if (hasSuper) 1 + descriptorBlocks else 0
            val blockBitmap = groupStart + prefixBlocks
            val inodeBitmap = blockBitmap + 1L
            val inodeTable = inodeBitmap + 1L
            val inodeTableBlocks = (inodesPerGroup * inodeSize + blockSize - 1) / blockSize
            val rootBlock = if (group == 0) inodeTable + inodeTableBlocks else 0L
            val allocatedBlocks = prefixBlocks + 2 + inodeTableBlocks + if (group == 0) 1 else 0
            if (allocatedBlocks >= validBlocks)
                throw IOException("USB is too small for ext2 metadata in block group $group")
            val freeBlocks = validBlocks - allocatedBlocks
            val freeInodes = inodesPerGroup - if (group == 0) 10 else 0
            val usedDirectories = if (group == 0) 1 else 0
            groups += GroupLayout(
                groupStart, validBlocks, hasSuper, blockBitmap, inodeBitmap, inodeTable,
                rootBlock, allocatedBlocks, freeBlocks, freeInodes, usedDirectories
            )
            totalFreeBlocks += freeBlocks.toLong()
            totalFreeInodes += freeInodes.toLong()
        }

        // Build all filesystem metadata in memory before the first destructive write.
        val descriptorTable = ByteArray(descriptorBlocks * blockSize)
        for (group in 0 until groupCount) {
            val layout = groups[group]
            val offset = group * 32
            putU32LE(descriptorTable, offset, layout.blockBitmap)
            putU32LE(descriptorTable, offset + 4, layout.inodeBitmap)
            putU32LE(descriptorTable, offset + 8, layout.inodeTable)
            putU16LE(descriptorTable, offset + 12, layout.freeBlocks)
            putU16LE(descriptorTable, offset + 14, layout.freeInodes)
            putU16LE(descriptorTable, offset + 16, layout.usedDirectories)
        }

        fun makeSuperblock(groupNumber: Int): ByteArray {
            val superblock = ByteArray(1024)
            putU32LE(superblock, 0, inodeCount)
            putU32LE(superblock, 4, blockCount)
            putU32LE(superblock, 8, 0)
            putU32LE(superblock, 12, totalFreeBlocks)
            putU32LE(superblock, 16, totalFreeInodes)
            putU32LE(superblock, 20, 0)
            putU32LE(superblock, 24, 2)
            putU32LE(superblock, 28, 2)
            putU32LE(superblock, 32, blocksPerGroup)
            putU32LE(superblock, 36, blocksPerGroup)
            putU32LE(superblock, 40, inodesPerGroup.toLong())
            putU16LE(superblock, 52, 0)
            putU16LE(superblock, 54, 0xffff)
            putU16LE(superblock, 56, 0xEF53)
            putU16LE(superblock, 58, 1)
            putU16LE(superblock, 60, 1)
            putU32LE(superblock, 76, 1)
            putU32LE(superblock, 84, 11)
            putU16LE(superblock, 88, inodeSize)
            putU16LE(superblock, 90, groupNumber)
            putU32LE(superblock, 92, 0)
            putU32LE(superblock, 96, 0x0002) // INCOMPAT_FILETYPE
            putU32LE(superblock, 100, 0x0001) // RO_COMPAT_SPARSE_SUPER
            "DROIDDIAG".toByteArray(Charsets.US_ASCII).copyInto(superblock, 120)
            return superblock
        }

        val mbr = ByteArray(512)
        val partitionEntry = 446
        mbr[partitionEntry] = 0
        mbr[partitionEntry + 1] = 0xFE.toByte()
        mbr[partitionEntry + 2] = 0xFF.toByte()
        mbr[partitionEntry + 3] = 0xFF.toByte()
        mbr[partitionEntry + 4] = 0x83.toByte() // Linux partition
        mbr[partitionEntry + 5] = 0xFE.toByte()
        mbr[partitionEntry + 6] = 0xFF.toByte()
        mbr[partitionEntry + 7] = 0xFF.toByte()
        putU32LE(mbr, partitionEntry + 8, partitionStart)
        putU32LE(mbr, partitionEntry + 12, partitionSectors)
        // 0x55AA is the MBR partition-table signature, not a filesystem boot sector.
        mbr[510] = 0x55.toByte()
        mbr[511] = 0xAA.toByte()

        writeSectors(0, 1, mbr)
        val primaryBlock = ByteArray(blockSize)
        makeSuperblock(0).copyInto(primaryBlock, 1024)
        writeSectors(partitionStart, sectorsPerBlock, primaryBlock)
        writeSectors(partitionStart + sectorsPerBlock, descriptorBlocks * sectorsPerBlock, descriptorTable)

        val inodeTableBlocks = (inodesPerGroup * inodeSize + blockSize - 1) / blockSize
        for (group in 0 until groupCount) {
            val layout = groups[group]
            val bitmap = ByteArray(blockSize)
            val tailByte = layout.validBlocks / 8
            val tailBits = layout.validBlocks % 8
            val fillFrom = tailByte + if (tailBits == 0) 0 else 1
            bitmap.fill(0xFF.toByte(), fillFrom, bitmap.size)
            if (tailBits != 0) bitmap[tailByte] = (0xFF shl tailBits).toByte()
            for (bit in 0 until layout.allocatedBlocks)
                bitmap[bit / 8] = (bitmap[bit / 8].toInt() or (1 shl (bit % 8))).toByte()

            val inodeBitmap = ByteArray(blockSize)
            inodeBitmap.fill(0xFF.toByte(), inodesPerGroup / 8, inodeBitmap.size)
            if (group == 0) {
                for (bit in 0 until 10)
                    inodeBitmap[bit / 8] = (inodeBitmap[bit / 8].toInt() or (1 shl (bit % 8))).toByte()
            }

            writeSectors(partitionStart + layout.blockBitmap * sectorsPerBlock, sectorsPerBlock, bitmap)
            writeSectors(partitionStart + layout.inodeBitmap * sectorsPerBlock, sectorsPerBlock, inodeBitmap)
            zeroSectors(partitionStart + layout.inodeTable * sectorsPerBlock,
                inodeTableBlocks.toLong() * sectorsPerBlock)

            if (group == 0) {
                val inodeBlock = ByteArray(blockSize)
                val rootInode = inodeSize // inode number 2 is the second inode record
                putU16LE(inodeBlock, rootInode, 0x41ED) // directory, mode 0755
                putU32LE(inodeBlock, rootInode + 4, blockSize.toLong())
                putU16LE(inodeBlock, rootInode + 26, 2)
                putU32LE(inodeBlock, rootInode + 28, sectorsPerBlock.toLong())
                putU32LE(inodeBlock, rootInode + 40, layout.rootBlock)
                writeSectors(partitionStart + layout.inodeTable * sectorsPerBlock, sectorsPerBlock, inodeBlock)

                val rootDirectory = ByteArray(blockSize)
                putU32LE(rootDirectory, 0, 2)
                putU16LE(rootDirectory, 4, 12)
                rootDirectory[6] = 1
                rootDirectory[7] = 2
                rootDirectory[8] = '.'.code.toByte()
                putU32LE(rootDirectory, 12, 2)
                putU16LE(rootDirectory, 16, blockSize - 12)
                rootDirectory[18] = 2
                rootDirectory[19] = 2
                rootDirectory[20] = '.'.code.toByte()
                rootDirectory[21] = '.'.code.toByte()
                writeSectors(partitionStart + layout.rootBlock * sectorsPerBlock, sectorsPerBlock, rootDirectory)
            }

            if (group > 0 && layout.hasSuper) {
                val backupSuperblock = ByteArray(blockSize)
                makeSuperblock(group).copyInto(backupSuperblock)
                writeSectors(partitionStart + layout.start * sectorsPerBlock, sectorsPerBlock, backupSuperblock)
                writeSectors(partitionStart + (layout.start + 1L) * sectorsPerBlock,
                    descriptorBlocks * sectorsPerBlock, descriptorTable)
            }
        }

        // Verify the partition table, ext2 superblock, group-zero metadata, root inode and root directory.
        val verifyMbr = readSectors(0, 1)
        val verifySuper = readSectors(partitionStart + 2, 2)
        val firstGroup = groups[0]
        val verifyDescriptor = readSectors(partitionStart + sectorsPerBlock, sectorsPerBlock)
        val verifyBlockBitmap = readSectors(partitionStart + firstGroup.blockBitmap * sectorsPerBlock, sectorsPerBlock)
        val verifyInodeBitmap = readSectors(partitionStart + firstGroup.inodeBitmap * sectorsPerBlock, sectorsPerBlock)
        val verifyInodeTable = readSectors(partitionStart + firstGroup.inodeTable * sectorsPerBlock, sectorsPerBlock)
        val verifyRootDirectory = readSectors(partitionStart + firstGroup.rootBlock * sectorsPerBlock, sectorsPerBlock)
        val rootInodeOffset = inodeSize
        if (verifyMbr[510] != 0x55.toByte() || verifyMbr[511] != 0xAA.toByte() ||
            (verifyMbr[450].toInt() and 0xff) != 0x83 ||
            verifySuper[56] != 0x53.toByte() || verifySuper[57] != 0xEF.toByte() ||
            verifySuper[96] != 0x02.toByte() || verifySuper[100] != 0x01.toByte() ||
            readU32LE(verifyDescriptor, 0) != firstGroup.blockBitmap ||
            readU32LE(verifyDescriptor, 4) != firstGroup.inodeBitmap ||
            readU32LE(verifyDescriptor, 8) != firstGroup.inodeTable ||
            (verifyBlockBitmap[(firstGroup.rootBlock - firstGroup.start).toInt() / 8].toInt() and
                (1 shl ((firstGroup.rootBlock - firstGroup.start).toInt() % 8))) == 0 ||
            (verifyInodeBitmap[0].toInt() and 0x02) == 0 ||
            verifyInodeTable[rootInodeOffset] != 0xED.toByte() ||
            verifyInodeTable[rootInodeOffset + 1] != 0x41.toByte() ||
            readU32LE(verifyInodeTable, rootInodeOffset + 40) != firstGroup.rootBlock ||
            verifyRootDirectory[8] != '.'.code.toByte() ||
            verifyRootDirectory[20] != '.'.code.toByte() ||
            verifyRootDirectory[21] != '.'.code.toByte())
            throw IOException("USB ext2 format read-back verification failed")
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

    @Synchronized
    fun readSectors(lba: Long, count: Int): ByteArray {
        ensureOpen()
        val info = inspectedInfo ?: throw IOException("USB capacity has not been inspected")
        if (lba < 0 || count <= 0 || count > MAX_TRANSFER / 512 ||
            lba + count.toLong() > info.blockCount)
            throw IOException("USB read request exceeds the bounded transfer size")
        val cdb = ByteArray(10)
        cdb[0] = 0x28
        putU32BE(cdb, 2, lba)
        putU16BE(cdb, 7, count)
        val data = ByteArray(count * 512)
        execute(cdb, data.size, null, data)
        return data
    }

    internal fun writeSectors(lba: Long, count: Int, data: ByteArray) {
        val info = inspectedInfo ?: throw IOException("USB capacity has not been inspected")
        if (data.size != count * 512) throw IOException("Internal sector buffer length mismatch")
        if (lba < 0 || count <= 0 || lba > info.blockCount - count.toLong() ||
            lba + count > 0x1_0000_0000L)
            throw IOException("USB sector write exceeds the inspected device capacity")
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

    private fun readU32LE(data: ByteArray, offset: Int): Long =
        (data[offset].toLong() and 0xff) or
            ((data[offset + 1].toLong() and 0xff) shl 8) or
            ((data[offset + 2].toLong() and 0xff) shl 16) or
            ((data[offset + 3].toLong() and 0xff) shl 24)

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
