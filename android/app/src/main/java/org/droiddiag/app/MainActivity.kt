package org.droiddiag.app

import android.app.Activity
import android.app.AlertDialog
import android.app.PendingIntent
import android.content.Intent
import android.content.BroadcastReceiver
import android.content.Context
import android.hardware.usb.UsbConstants
import android.hardware.usb.UsbDevice
import android.hardware.usb.UsbManager
import android.os.Bundle
import android.os.Build
import android.net.ConnectivityManager
import android.net.LinkProperties
import android.net.Network
import android.net.NetworkCapabilities
import android.net.NetworkRequest
import android.view.Gravity
import android.view.MotionEvent
import android.view.ViewGroup
import android.widget.Button
import android.widget.RadioButton
import android.widget.RadioGroup
import android.widget.Spinner
import android.widget.AdapterView
import android.widget.ArrayAdapter
import android.widget.EditText
import android.widget.ProgressBar
import android.text.InputType
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.ViewFlipper
import java.io.ByteArrayOutputStream
import java.io.IOException

class MainActivity : Activity() {
    companion object {
        init { System.loadLibrary("droiddiag_native") }
        private const val RUN_SLICE = 50_000L
        private const val USB_PERMISSION_ACTION = "org.droiddiag.app.USB_PERMISSION"
    }

    private external fun nativeVersion(): String
    private external fun nativeCreateUsb(sectorCount: Long): String
    private external fun nativeInstallPayloads(bin: ByteArray, elf: ByteArray, sectorCount: Long): String
    private external fun nativeRunSlice(instructionLimit: Long): Int
    private external fun nativeDrainOutput(): String
    private external fun nativeStart(): Boolean
    private external fun nativeStop()
    private external fun nativeReset(): Boolean
    private external fun nativeNetworkSetLink(interfaceId: Int, linkUp: Boolean): Boolean
    private external fun nativeNetworkDequeueTx(interfaceId: Int): ByteArray?
    private external fun nativeNetworkReceive(interfaceId: Int, packet: ByteArray): Boolean
    private external fun nativeSendInput(input: ByteArray): Boolean
    private external fun nativeStatus(): String
    private external fun nativeStorageStatus(): String
    private external fun nativeDestroyEngine()
    @Volatile private var activeUsbTransport: UsbMassStorageTransport? = null

    private fun nativeUsbReadSectors(firstSector: Long, sectorCount: Int): ByteArray {
        val transport = activeUsbTransport ?: throw IOException("USB storage is not attached to DDVM")
        return transport.readSectors(firstSector, sectorCount)
    }

    private fun nativeUsbWriteSectors(firstSector: Long, bytes: ByteArray): Boolean {
        val transport = activeUsbTransport ?: throw IOException("USB storage is not attached to DDVM")
        if (bytes.isEmpty() || bytes.size % 512 != 0 || bytes.size > 32 * 512)
            throw IOException("Native USB write exceeds the 32-sector callback bound")
        transport.writeSectors(firstSector, bytes.size / 512, bytes)
        return true
    }

    private fun readPayloadAsset(name: String): ByteArray {
        val output = ByteArrayOutputStream()
        assets.open(name).use { input ->
            val buffer = ByteArray(8192)
            while (true) {
                val count = input.read(buffer)
                if (count < 0) break
                if (output.size() > 48 * 1024 - count)
                    throw IOException("Bundled $name exceeds the 48 KiB ext2 direct-block limit")
                output.write(buffer, 0, count)
            }
        }
        return output.toByteArray().also {
            if (it.isEmpty()) throw IOException("Bundled $name is empty")
        }
    }

    private fun destroyEngine() {
        if (engineReady) nativeDestroyEngine()
        activeUsbTransport?.close()
        activeUsbTransport = null
        engineReady = false
    }

    private lateinit var networkLabel: TextView
    private lateinit var usbLabel: TextView
    private lateinit var usbPrepareButton: Button
    private lateinit var statusLabel: TextView
    private lateinit var consoleLabel: TextView
    private lateinit var consoleScroll: ScrollView
    private lateinit var commandInput: EditText
    private lateinit var pageFlipper: ViewFlipper
    private lateinit var pageIndicator: TextView
    private lateinit var usbChoices: RadioGroup
    private lateinit var nextButton: Button
    private lateinit var backButton: Button
    @Volatile private var executionRequested = false
    @Volatile private var engineReady = false
    private var executionThread: Thread? = null
    private var udpBridge: AndroidUdpBridge? = null
    private var usbReceiverRegistered = false
    private var lastUsbStatus = ""
    private var usbPermissionRequestPending = false
    private var usbProbePending = false
    private var usbDevice: UsbDevice? = null
    private var usbDeviceInfo: UsbMassStorageTransport.DeviceInfo? = null
    @Volatile private var operationInProgress = false
    private var operationDialog: AlertDialog? = null
    private var operationMessage: TextView? = null

    private var networkCallbackRegistered = false
    private val observedAndroidNetworks = LinkedHashMap<Network, String>()
    private val selectedAndroidNetworks = arrayOfNulls<Network>(4)
    private val networkBindingSpinners = mutableListOf<Spinner>()
    private var renderingNetworkBindings = false

    private val androidNetworkCallback = object : ConnectivityManager.NetworkCallback() {
        override fun onAvailable(network: Network) {
            refreshAndroidNetworkSnapshot()
        }

        override fun onCapabilitiesChanged(
            network: Network,
            networkCapabilities: NetworkCapabilities
        ) {
            updateAndroidNetwork(network, networkCapabilities,
                getSystemService(Context.CONNECTIVITY_SERVICE).let {
                    (it as? ConnectivityManager)?.getLinkProperties(network)
                })
        }

        override fun onLinkPropertiesChanged(network: Network, linkProperties: LinkProperties) {
            val manager = getSystemService(Context.CONNECTIVITY_SERVICE) as? ConnectivityManager
                ?: return
            val capabilities = manager.getNetworkCapabilities(network) ?: return
            updateAndroidNetwork(network, capabilities, linkProperties)
        }

        override fun onLost(network: Network) {
            runOnUiThread {
                observedAndroidNetworks.remove(network)
                renderAndroidNetworks()
            }
        }
    }

    private fun formatAndroidNetwork(
        capabilities: NetworkCapabilities,
        linkProperties: LinkProperties?
    ): String {
        val transports = mutableListOf<String>()
        if (capabilities.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)) transports.add("Wi-Fi")
        if (capabilities.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR)) transports.add("cellular")
        if (capabilities.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET)) transports.add("Ethernet")
        if (capabilities.hasTransport(NetworkCapabilities.TRANSPORT_VPN)) transports.add("VPN")
        if (capabilities.hasTransport(NetworkCapabilities.TRANSPORT_BLUETOOTH)) transports.add("Bluetooth")
        if (capabilities.hasTransport(NetworkCapabilities.TRANSPORT_USB)) transports.add("USB")
        if (transports.isEmpty()) transports.add("other")

        val flags = mutableListOf<String>()
        if (capabilities.hasCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET))
            flags.add("internet-capable")
        if (capabilities.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED))
            flags.add("validated")
        if (!capabilities.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_METERED))
            flags.add("metered")
        val addresses = linkProperties?.linkAddresses
            ?.mapNotNull { it.address.hostAddress }
            ?.distinct()
            .orEmpty()
        val addressSummary = if (addresses.isEmpty()) "IP pending" else addresses.joinToString()
        val capabilitySummary = if (flags.isEmpty()) "no internet validation" else flags.joinToString()
        return "${transports.joinToString("+")} · $capabilitySummary · $addressSummary"
    }

    private fun updateAndroidNetwork(
        network: Network,
        capabilities: NetworkCapabilities,
        linkProperties: LinkProperties?
    ) {
        val summary = formatAndroidNetwork(capabilities, linkProperties)
        runOnUiThread {
            observedAndroidNetworks[network] = summary
            renderAndroidNetworks()
        }
    }

    private fun refreshAndroidNetworkSnapshot() {
        val manager = getSystemService(Context.CONNECTIVITY_SERVICE) as? ConnectivityManager
            ?: return
        val snapshot = LinkedHashMap<Network, String>()
        manager.allNetworks.forEach { network ->
            val capabilities = manager.getNetworkCapabilities(network) ?: return@forEach
            snapshot[network] = formatAndroidNetwork(
                capabilities, manager.getLinkProperties(network)
            )
        }
        runOnUiThread {
            observedAndroidNetworks.clear()
            observedAndroidNetworks.putAll(snapshot)
            renderAndroidNetworks()
        }
    }

    private fun renderAndroidNetworks() {
        val manager = getSystemService(Context.CONNECTIVITY_SERVICE) as? ConnectivityManager
        val activeNetwork = manager?.activeNetwork
        val lines = observedAndroidNetworks.entries.mapIndexed { index, entry ->
            val active = if (entry.key == activeNetwork) " · DEFAULT" else ""
            "${index + 1}. ${entry.value}$active"
        }
        networkLabel.text = if (lines.isEmpty()) {
            "No Android networks currently reported. Select a network for each virtual interface when one becomes available."
        } else {
            "Android networks detected: ${lines.size}\n" + lines.joinToString("\n")
        }
        renderNetworkBindings()
    }

    private fun renderNetworkBindings() {
        if (networkBindingSpinners.size != 4) return
        renderingNetworkBindings = true
        val entries = observedAndroidNetworks.entries.toList()
        networkBindingSpinners.forEachIndexed { interfaceId, spinner ->
            val previous = selectedAndroidNetworks[interfaceId]
            val selectedIndex = previous?.let { selected ->
                entries.indexOfFirst { it.key == selected }.takeIf { it >= 0 }?.plus(1)
            } ?: 0
            if (previous != null && selectedIndex == 0) setSelectedNetworkForInterface(interfaceId, null)
            val labels = listOf("Unbound — select Android network") +
                entries.mapIndexed { index, entry -> "${index + 1}. ${entry.value}" }
            val adapter = ArrayAdapter(this, android.R.layout.simple_spinner_item, labels)
            adapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item)
            spinner.adapter = adapter
            spinner.setSelection(selectedIndex, false)
            spinner.onItemSelectedListener = object : AdapterView.OnItemSelectedListener {
                override fun onNothingSelected(parent: AdapterView<*>?) {
                    setSelectedNetworkForInterface(interfaceId, null)
                }
                override fun onItemSelected(
                    parent: AdapterView<*>?, view: android.view.View?,
                    position: Int, id: Long
                ) {
                    if (!renderingNetworkBindings) {
                        val currentPosition = spinner.selectedItemPosition
                        setSelectedNetworkForInterface(
                            interfaceId,
                            if (currentPosition == 0) null else entries.getOrNull(currentPosition - 1)?.key
                        )
                    }
                }
            }
        }
        renderingNetworkBindings = false
    }

    @Synchronized
    private fun selectedNetworkForInterface(interfaceId: Int): Network? =
        if (interfaceId in 0..3) selectedAndroidNetworks[interfaceId] else null

    @Synchronized
    private fun setSelectedNetworkForInterface(interfaceId: Int, network: Network?) {
        if (interfaceId in 0..3) selectedAndroidNetworks[interfaceId] = network
    }

    private fun registerAndroidNetworkDiscovery() {
        if (networkCallbackRegistered) return
        val manager = getSystemService(Context.CONNECTIVITY_SERVICE) as? ConnectivityManager
            ?: run {
                networkLabel.text = "Android ConnectivityManager is unavailable."
                return
            }
        try {
            val request = NetworkRequest.Builder().clearCapabilities().build()
            manager.registerNetworkCallback(request, androidNetworkCallback)
            networkCallbackRegistered = true
            refreshAndroidNetworkSnapshot()
        } catch (failure: SecurityException) {
            networkLabel.text = "Network discovery permission unavailable: ${failure.message ?: "access denied"}"
        } catch (failure: RuntimeException) {
            networkLabel.text = "Android network discovery could not start: ${failure.message ?: "unknown error"}"
        }
    }

    private fun unregisterAndroidNetworkDiscovery() {
        if (!networkCallbackRegistered) return
        val manager = getSystemService(Context.CONNECTIVITY_SERVICE) as? ConnectivityManager
        try {
            manager?.unregisterNetworkCallback(androidNetworkCallback)
        } catch (_: IllegalArgumentException) {
            // The callback was already unregistered by the platform.
        } finally {
            networkCallbackRegistered = false
            observedAndroidNetworks.clear()
        }
    }

    private val usbReceiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            when (intent.action) {
                UsbManager.ACTION_USB_DEVICE_ATTACHED ->
                    refreshUsbStatus("USB device attached", true)
                UsbManager.ACTION_USB_DEVICE_DETACHED -> {
                    usbDevice = null
                    usbDeviceInfo = null
                    usbPrepareButton.isEnabled = false
                    nextButton.isEnabled = false
                    refreshUsbStatus("USB device detached", true)
                }
                USB_PERMISSION_ACTION -> {
                    usbPermissionRequestPending = false
                    val granted = intent.getBooleanExtra(UsbManager.EXTRA_PERMISSION_GRANTED, false)
                    if (granted) refreshUsbStatus("USB access granted", true)
                    else {
                        usbPrepareButton.isEnabled = false
                        nextButton.isEnabled = false
                        usbLabel.text = "USB detected, but DDVM was not granted USB-device access."
                    }
                }
            }
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        buildScreen()
        statusLabel.text = "DDVM ready · select a prepared DroidDiag USB to start"
        consoleLabel.text = "DDVM console\n${nativeVersion()}\nSelect a prepared USB, then choose Start VM.\n"
    }

    private fun buildScreen() {
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(20, 20, 20, 16)
            setBackgroundColor(0xfff8fafc.toInt())
        }
        root.addView(TextView(this).apply {
            text = "DroidDiag"
            textSize = 28f
            setTypeface(typeface, android.graphics.Typeface.BOLD)
            setTextColor(0xff0f172a.toInt())
        })
        root.addView(TextView(this).apply {
            text = "Bare-metal diagnostics · ARM32 virtual machine"
            textSize = 13f
            setTextColor(0xff64748b.toInt())
            setPadding(0, 2, 0, 12)
        })
        statusLabel = TextView(this).apply {
            textSize = 14f
            setTextColor(0xff1e3a8a.toInt())
            setPadding(12, 12, 12, 12)
            setBackgroundColor(0xffdbeafe.toInt())
        }
        root.addView(statusLabel)

        pageFlipper = object : ViewFlipper(this@MainActivity) {
            private var downX = 0f
            private var downY = 0f
            override fun onInterceptTouchEvent(event: MotionEvent): Boolean {
                when (event.action) {
                    MotionEvent.ACTION_DOWN -> {
                        downX = event.x
                        downY = event.y
                    }
                    MotionEvent.ACTION_MOVE -> {
                        val dx = kotlin.math.abs(event.x - downX)
                        val dy = kotlin.math.abs(event.y - downY)
                        if (dx > 60f && dx > dy) return true
                    }
                }
                return super.onInterceptTouchEvent(event)
            }
            override fun onTouchEvent(event: MotionEvent): Boolean {
                if (event.action == MotionEvent.ACTION_UP) {
                    val delta = event.x - downX
                    if (delta < -60f && displayedChild < 2) showPage(displayedChild + 1)
                    else if (delta > 60f && displayedChild > 0) showPage(displayedChild - 1)
                }
                return true
            }
        }.apply {
            inAnimation = android.view.animation.AnimationUtils.loadAnimation(
                this@MainActivity, android.R.anim.slide_in_left
            )
            outAnimation = android.view.animation.AnimationUtils.loadAnimation(
                this@MainActivity, android.R.anim.slide_out_right
            )
        }
        root.addView(pageFlipper, LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f
        ))

        val usbPage = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(8, 12, 8, 12)
        }
        usbPage.addView(sectionHeading("01  ·  USB MASS STORAGE"))
        usbPage.addView(TextView(this).apply {
            text = "Connect a USB mass-storage device. DDVM checks its identity and capacity before enabling the next step."
            textSize = 14f
            setTextColor(0xff475569.toInt())
            setPadding(0, 0, 0, 8)
        })
        // Weighted spacers distribute the content across the available first-slide height.
        usbPage.addView(android.view.View(this),
            LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 0.65f))

        val usbSelectionCard = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(16, 16, 16, 16)
            setBackgroundColor(0xffffffff.toInt())
        }
        usbSelectionCard.addView(TextView(this).apply {
            text = "USB DEVICE"
            textSize = 12f
            setTypeface(typeface, android.graphics.Typeface.BOLD)
            setTextColor(0xff475569.toInt())
            setPadding(0, 0, 0, 10)
        })
        usbLabel = TextView(this).apply {
            text = "USB storage: checking connected devices…"
            textSize = 14f
            setTextColor(0xff0f172a.toInt())
            setPadding(12, 12, 12, 12)
            setBackgroundColor(0xfff1f5f9.toInt())
        }
        usbSelectionCard.addView(usbLabel)
        usbChoices = RadioGroup(this).apply {
            orientation = RadioGroup.VERTICAL
            setPadding(4, 8, 4, 4)
        }
        usbSelectionCard.addView(usbChoices)
        usbPage.addView(usbSelectionCard)
        usbPage.addView(android.view.View(this),
            LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 0.65f))

        val usbActions = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
        }
        usbActions.addView(actionButton("Refresh USB devices") {
            refreshUsbStatus("Manual USB refresh", true)
        })
        usbPrepareButton = actionButton("Make DroidDiag Bootable USB") {
            confirmMakeBootableUsb()
        }.apply {
            isEnabled = false
            backgroundTintList = android.content.res.ColorStateList.valueOf(0xff1d4ed8.toInt())
            setTextColor(0xffffffff.toInt())
        }
        usbActions.addView(usbPrepareButton)
        usbActions.addView(TextView(this).apply {
            text = "Preparing the USB erases its existing contents. DDVM asks for confirmation before writing and verifies both ext2 payload files afterward."
            textSize = 12f
            setTextColor(0xff64748b.toInt())
            setPadding(4, 8, 4, 0)
        })
        usbPage.addView(usbActions)
        pageFlipper.addView(ScrollView(this).apply {
            isFillViewport = true
            addView(usbPage, ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT
            ))
        }, ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT))

        val configurationPage = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(8, 12, 8, 12)
        }
        configurationPage.addView(sectionHeading("02  ·  CONFIGURATION & INFO"))
        configurationPage.addView(TextView(this).apply {
            text = "Android network status and independent virtual-interface bindings."
            textSize = 13f
            setTextColor(0xff64748b.toInt())
            setPadding(0, 0, 0, 12)
        })

        configurationPage.addView(sectionHeading("ANDROID HOST NETWORKS"))
        networkLabel = TextView(this).apply {
            text = "Checking Android network capabilities…"
            textSize = 12f
            setTextColor(0xff334155.toInt())
            setPadding(12, 12, 12, 12)
            setBackgroundColor(0xffffffff.toInt())
        }
        configurationPage.addView(networkLabel)
        configurationPage.addView(sectionHeading("VIRTUAL INTERFACE NETWORK BINDINGS"))
        configurationPage.addView(TextView(this).apply {
            text = "Choose each binding explicitly. Unbound interfaces remain disconnected; one Android Network may serve multiple vNICs. The VM forwards IPv4 UDP only; TCP, DHCP and DNS are not provided."
            textSize = 12f
            setTextColor(0xff64748b.toInt())
            setPadding(0, 0, 0, 8)
        })
        repeat(4) { interfaceId ->
            val row = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
            }
            row.addView(TextView(this).apply {
                text = "vNIC $interfaceId · 10.77.0.${interfaceId + 2}"
                textSize = 13f
                setTextColor(0xff334155.toInt())
            }, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
            val spinner = Spinner(this)
            networkBindingSpinners.add(spinner)
            row.addView(spinner, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 2f))
            configurationPage.addView(row)
        }
        renderNetworkBindings()

        pageFlipper.addView(ScrollView(this).apply {
            isFillViewport = true
            addView(configurationPage, ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT
            ))
        }, ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT))

        val vmPage = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(4, 16, 4, 8)
        }
        vmPage.addView(sectionHeading("03  ·  VIRTUAL MACHINE"))
        vmPage.addView(TextView(this).apply {
            text = "VM controls, guest input and live UART console."
            textSize = 13f
            setTextColor(0xff64748b.toInt())
            setPadding(0, 0, 0, 12)
        })

        val controlsCard = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(14, 14, 14, 14)
            setBackgroundColor(0xffffffff.toInt())
        }
        controlsCard.addView(TextView(this).apply {
            text = "VM CONTROLS"
            textSize = 12f
            setTypeface(typeface, android.graphics.Typeface.BOLD)
            setTextColor(0xff475569.toInt())
            setPadding(0, 0, 0, 12)
        })
        val controlRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER
        }
        controlRow.addView(controlCard("START", "Run guest", 0xff15803d.toInt()) { startVm() },
            LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply { marginEnd = 6 })
        controlRow.addView(controlCard("STOP", "Pause guest", 0xffb91c1c.toInt()) { stopVm() },
            LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply { marginStart = 3; marginEnd = 3 })
        controlRow.addView(controlCard("RESET", "Restart guest", 0xff1d4ed8.toInt()) { resetVm() },
            LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply { marginStart = 6 })
        controlsCard.addView(controlRow)
        vmPage.addView(controlsCard)

        vmPage.addView(sectionHeading("GUEST INPUT"))
        commandInput = EditText(this).apply {
            hint = "Type input for the guest UART"
            inputType = InputType.TYPE_CLASS_TEXT
            setSingleLine(true)
            setPadding(12, 8, 12, 8)
            setBackgroundColor(0xffffffff.toInt())
        }
        vmPage.addView(commandInput)
        vmPage.addView(actionButton("Send to guest") { sendGuestInput() })

        vmPage.addView(sectionHeading("CONSOLE"))
        consoleLabel = TextView(this).apply {
            textSize = 13f
            typeface = android.graphics.Typeface.MONOSPACE
            setTextIsSelectable(true)
            setTextColor(0xffe2e8f0.toInt())
            setPadding(14, 14, 14, 14)
            setBackgroundColor(0xff0f172a.toInt())
        }
        consoleScroll = ScrollView(this).apply {
            isFillViewport = true
            addView(consoleLabel)
        }
        vmPage.addView(consoleScroll, LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f
        ))
        pageFlipper.addView(vmPage,
            ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT))

        val navigation = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, 10, 0, 0)
        }
        backButton = actionButton("‹  USB") { showPage(pageFlipper.displayedChild - 1) }
        navigation.addView(backButton, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        pageIndicator = TextView(this).apply {
            text = "PAGE 1 / 3"
            textSize = 11f
            setTypeface(typeface, android.graphics.Typeface.BOLD)
            setTextColor(0xff64748b.toInt())
            gravity = Gravity.CENTER
        }
        navigation.addView(pageIndicator, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        nextButton = actionButton("Next  ›") { showPage(pageFlipper.displayedChild + 1) }.apply {
            isEnabled = false
        }
        navigation.addView(nextButton,
            LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        root.addView(navigation)
        setContentView(root)
        showPage(0)
    }

    private fun sectionHeading(label: String): TextView = TextView(this).apply {
        text = label
        textSize = 16f
        setTypeface(typeface, android.graphics.Typeface.BOLD)
        setTextColor(0xff0f172a.toInt())
        setPadding(0, 20, 0, 10)
    }

    private fun controlCard(
        label: String,
        description: String,
        color: Int,
        action: () -> Unit
    ): LinearLayout = LinearLayout(this).apply {
        orientation = LinearLayout.VERTICAL
        gravity = Gravity.CENTER
        setPadding(6, 12, 6, 12)
        setBackgroundColor(0xfff1f5f9.toInt())
        addView(TextView(this@MainActivity).apply {
            text = label
            textSize = 13f
            setTypeface(typeface, android.graphics.Typeface.BOLD)
            setTextColor(color)
            gravity = Gravity.CENTER
        })
        addView(TextView(this@MainActivity).apply {
            text = description
            textSize = 10f
            setTextColor(0xff64748b.toInt())
            gravity = Gravity.CENTER
            setPadding(0, 4, 0, 8)
        })
        addView(Button(this@MainActivity).apply {
            text = label
            textSize = 11f
            isAllCaps = false
            setTextColor(0xffffffff.toInt())
            backgroundTintList = android.content.res.ColorStateList.valueOf(color)
            setOnClickListener { action() }
        })
    }

    private fun beginOperationProgress(title: String, message: String): Boolean {
        if (operationInProgress) return false
        operationInProgress = true
        val content = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(24, 12, 24, 12)
        }
        content.addView(ProgressBar(this).apply {
            isIndeterminate = true
        }, LinearLayout.LayoutParams(48, 48).apply { marginEnd = 18 })
        operationMessage = TextView(this).apply {
            text = message
            textSize = 14f
            setTextColor(0xff0f172a.toInt())
        }
        content.addView(operationMessage, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        operationDialog = AlertDialog.Builder(this)
            .setTitle(title)
            .setView(content)
            .setCancelable(false)
            .create()
        operationDialog?.setCanceledOnTouchOutside(false)
        operationDialog?.show()
        return true
    }

    private fun updateOperationProgress(message: String) {
        runOnUiThread {
            if (operationInProgress) operationMessage?.text = message
        }
    }

    private fun finishOperationProgress() {
        operationDialog?.dismiss()
        operationDialog = null
        operationMessage = null
        operationInProgress = false
    }

    private fun showPage(index: Int) {
        if (operationInProgress) return
        val target = index.coerceIn(0, 2)
        if (target > pageFlipper.displayedChild && target > 0 &&
            (usbDevice == null || usbDeviceInfo == null)) {
            statusLabel.text = "Select a USB mass-storage device and wait for its identity and capacity check before continuing."
            return
        }
        pageFlipper.displayedChild = target
        pageIndicator.text = "PAGE ${target + 1} / 3"
        backButton.text = when (target) {
            1 -> "‹  USB"
            2 -> "‹  CONFIG"
            else -> "‹  BACK"
        }
        backButton.isEnabled = target > 0
        nextButton.text = when (target) {
            0 -> "CONFIG  ›"
            1 -> "VM  ›"
            else -> "Next  ›"
        }
        nextButton.isEnabled = when (target) {
            0 -> usbDevice != null && usbDeviceInfo != null
            1 -> true
            else -> false
        }
    }

    private fun actionButton(label: String, action: () -> Unit): Button =
        Button(this).apply {
            text = label
            isAllCaps = false
            gravity = Gravity.CENTER
            setOnClickListener { action() }
        }

    private fun startVm() {
        if (operationInProgress) return
        if (!beginOperationProgress("Starting DDVM", "Preparing the VM session…")) return
        stopExecution()
        updateOperationProgress("Checking the selected USB device…")

        Thread({
            val result = runCatching {
                if (!engineReady) {
                    updateOperationProgress("Checking USB permission, identity and capacity…")
                    val manager = getSystemService(Context.USB_SERVICE) as? UsbManager
                        ?: throw IOException("Android USB host service is unavailable")
                    val device = usbDevice ?: throw IOException("Select a USB Mass Storage device first")
                    val expected = usbDeviceInfo ?: throw IOException("Refresh and validate the selected USB device first")
                    if (!manager.hasPermission(device))
                        throw IOException("Android USB permission is not available; refresh the USB device")
                    val current = manager.deviceList[device.deviceName]
                        ?: throw IOException("Selected USB device disconnected before VM startup")
                    if (current.deviceId != device.deviceId ||
                        current.vendorId != device.vendorId || current.productId != device.productId)
                        throw IOException("Selected USB identity changed before VM startup")

                    updateOperationProgress("Opening the selected USB Host Mass Storage device…")
                    val transport = UsbMassStorageTransport.open(manager, current)
                    try {
                        val actual = transport.inspect()
                        if (actual.blockCount != expected.blockCount ||
                            actual.blockSize != expected.blockSize ||
                            actual.vendor != expected.vendor || actual.product != expected.product)
                            throw IOException("USB identity or capacity changed before VM startup")
                        activeUsbTransport = transport
                        updateOperationProgress("Loading boot payloads from Partition 1 and mounting Partition 2 as guest root…")
                        val error = nativeCreateUsb(actual.blockCount)
                        if (error.isNotEmpty()) throw IOException(error)
                        engineReady = true
                        actual
                    } catch (failure: Exception) {
                        activeUsbTransport = null
                        transport.close()
                        throw failure
                    }
                } else {
                    updateOperationProgress("Resuming the already initialized DDVM guest…")
                    if (!nativeStart())
                        throw IllegalStateException("DDVM could not resume the initialized guest")
                    null
                }
            }

            runOnUiThread {
                result.onSuccess { actual ->
                    if (actual != null) {
                        usbLabel.text = "Active DDVM USB: ${actual.vendor} ${actual.product} · ${actual.capacityText} · Partition 1 boot ext2 · Partition 2 root ext2 · runtime read-only"
                        appendConsole("Loaded /DroidDiag.bin and /kernel.elf from Partition 1; mounted Partition 2 as guest root /.")
                        appendConsole("BIN is the primary environment. ELF is ready for guest handoff.")
                        appendConsole(nativeStorageStatus())
                    }
                    finishOperationProgress()
                    launchExecution()
                }.onFailure { failure ->
                    if (!engineReady) {
                        activeUsbTransport?.close()
                        activeUsbTransport = null
                    }
                    statusLabel.text = "Start failed"
                    appendConsole("ERROR: ${failure.message ?: "unknown error"}")
                    finishOperationProgress()
                }
            }
        }, "DDVM-USB-Startup").start()
    }

    private fun launchExecution() {
        executionRequested = true
        if (udpBridge == null) {
            udpBridge = AndroidUdpBridge(
                selectedNetwork = { interfaceId -> selectedNetworkForInterface(interfaceId) },
                setLink = { interfaceId, linkUp -> nativeNetworkSetLink(interfaceId, linkUp) },
                dequeueTx = { interfaceId -> nativeNetworkDequeueTx(interfaceId) },
                receiveRx = { interfaceId, packet -> nativeNetworkReceive(interfaceId, packet) },
                log = { message -> runOnUiThread { appendConsole(message) } }
            ).also { it.start() }
        }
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
            udpBridge?.close()
            udpBridge = null
            if (finalOutput.isNotEmpty()) runOnUiThread { appendConsoleText(finalOutput) }
            runOnUiThread {
                if (executionRequested) {
                    statusLabel.text = "DDVM stopped · $finalStatus"
                    appendConsole("Execution finished: $finalStatus")
                }
                executionRequested = false
            }
        }, "DDVM-ARM32").apply { start() }
    }

    private fun stopExecution() {
        executionRequested = false
        udpBridge?.close()
        udpBridge = null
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
        if (operationInProgress) return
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
        if (operationInProgress) return
        if (!engineReady) {
            statusLabel.text = "DDVM is not initialized"
            return
        }
        stopExecution()
        statusLabel.text = "DDVM stopped · ${nativeStatus()}"
        appendConsole("VM stopped.")
    }

    private fun resetVm() {
        if (operationInProgress) return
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

    private fun refreshUsbStatus(event: String? = null, logChange: Boolean = false) {
        if (operationInProgress) return
        if (engineReady && activeUsbTransport != null) {
            usbLabel.text = "USB is attached to the active DDVM session · raw read-only access"
            usbPrepareButton.isEnabled = false
            return
        }
        val manager = getSystemService(Context.USB_SERVICE) as? UsbManager
        if (manager == null) {
            usbLabel.text = "Android USB host service is unavailable."
            usbPrepareButton.isEnabled = false
            nextButton.isEnabled = false
            return
        }
        val devices = manager.deviceList.values.filter { candidate ->
            (0 until candidate.interfaceCount).any { index ->
                val usbInterface = candidate.getInterface(index)
                usbInterface.interfaceClass == UsbConstants.USB_CLASS_MASS_STORAGE &&
                    usbInterface.interfaceProtocol == 0x50
            }
        }
        usbChoices.removeAllViews()
        if (devices.isEmpty()) {
            usbDevice = null
            usbDeviceInfo = null
            usbPrepareButton.isEnabled = false
            nextButton.isEnabled = false
            usbLabel.text = "No supported USB Mass Storage device detected."
            return
        }
        if (usbDevice != null && devices.none { it.deviceName == usbDevice?.deviceName &&
                it.deviceId == usbDevice?.deviceId }) {
            usbDevice = null
            usbDeviceInfo = null
        }
        if (devices.size > 1) {
            devices.forEachIndexed { index, candidate ->
                val radio = RadioButton(this).apply {
                    id = ViewGroup.generateViewId()
                    text = "USB ${index + 1} · ${candidate.deviceName} · VID ${candidate.vendorId.toString(16)} / PID ${candidate.productId.toString(16)}"
                    isChecked = usbDevice?.deviceName == candidate.deviceName
                    setOnClickListener { selectUsbDevice(candidate) }
                }
                usbChoices.addView(radio)
            }
            usbChoices.visibility = android.view.View.VISIBLE
            if (usbDevice == null) {
                usbDeviceInfo = null
                usbPrepareButton.isEnabled = false
                nextButton.isEnabled = false
                usbLabel.text = "Multiple USB mass-storage devices found. Select the DroidDiag bootable USB to continue."
                return
            }
        } else {
            usbChoices.visibility = android.view.View.GONE
        }
        val device = usbDevice ?: devices.single()
        usbDevice = device
        usbPrepareButton.isEnabled = false
        nextButton.isEnabled = false
        if (!manager.hasPermission(device)) {
            usbDeviceInfo = null
            usbLabel.text = "USB mass-storage device detected. Requesting DDVM USB-device permission…"
            if (!usbPermissionRequestPending) {
                usbPermissionRequestPending = true
                val permissionIntent = Intent(USB_PERMISSION_ACTION).setPackage(packageName)
                val flags = PendingIntent.FLAG_UPDATE_CURRENT or
                    (if (Build.VERSION.SDK_INT >= 31) PendingIntent.FLAG_MUTABLE else 0)
                val pendingIntent = PendingIntent.getBroadcast(this, device.deviceId, permissionIntent, flags)
                manager.requestPermission(device, pendingIntent)
            }
            return
        }

        if (usbProbePending) return
        usbProbePending = true
        usbLabel.text = "Reading USB device identity and sector capacity…"
        Thread({
            val result = runCatching {
                UsbMassStorageTransport.open(manager, device).use { it.inspect() }
            }
            runOnUiThread {
                usbProbePending = false
                if (usbDevice?.deviceName != device.deviceName || usbDevice?.deviceId != device.deviceId) {
                    refreshUsbStatus()
                    return@runOnUiThread
                }
                val stillConnected = manager.deviceList[device.deviceName]
                if (stillConnected == null || stillConnected.deviceId != device.deviceId) {
                    usbDevice = null
                    usbDeviceInfo = null
                    usbPrepareButton.isEnabled = false
                    nextButton.isEnabled = false
                    usbLabel.text = "USB device changed during inspection. Refresh devices."
                    return@runOnUiThread
                }
                result.onSuccess { info ->
                    usbDevice = device
                    usbDeviceInfo = info
                    usbLabel.text = "USB: ${info.vendor} ${info.product}\nCapacity: ${info.capacityText} · ${info.blockCount} × ${info.blockSize}-byte sectors\nRaw USB access available; no sectors changed."
                    usbPrepareButton.isEnabled = true
                    nextButton.isEnabled = true
                    if (logChange) appendConsole((event?.let { "$it. " } ?: "") + usbLabel.text)
                }.onFailure { failure ->
                    usbDeviceInfo = null
                    usbPrepareButton.isEnabled = false
                    nextButton.isEnabled = false
                    usbLabel.text = "USB detected, but raw access is unavailable: ${failure.message ?: "unknown error"}"
                    if (logChange) appendConsole((event?.let { "$it. " } ?: "") + usbLabel.text)
                }
            }
        }, "DDVM-USB-Probe").start()
    }

    private fun selectUsbDevice(device: UsbDevice) {
        if (operationInProgress || engineReady) return
        usbDevice = device
        usbDeviceInfo = null
        usbPrepareButton.isEnabled = false
        nextButton.isEnabled = false
        usbLabel.text = "Selected USB ${device.deviceName}. Checking permission, identity and capacity…"
        refreshUsbStatus("USB selected", true)
    }

    private fun confirmMakeBootableUsb() {
        if (operationInProgress) return
        val manager = getSystemService(Context.USB_SERVICE) as? UsbManager
        val device = usbDevice
        val info = usbDeviceInfo
        if (engineReady) {
            statusLabel.text = "Stop and disconnect DDVM before formatting or installing USB payloads."
            return
        }
        if (manager == null || device == null || info == null || !manager.hasPermission(device)) {
            statusLabel.text = "Refresh and identify a USB mass-storage device before formatting."
            usbPrepareButton.isEnabled = false
            return
        }
        AlertDialog.Builder(this)
            .setTitle("Make DroidDiag Bootable USB?")
            .setMessage(
                "DEVICE: ${info.vendor} ${info.product}\n" +
                    "CAPACITY: ${info.capacityText}\n\n" +
                    "This will erase the partition table and all existing data on this USB device. " +
                    "DDVM will create two MBR Linux ext2 partitions: Partition 1 (128 MiB) for /DroidDiag.bin and /kernel.elf, and Partition 2 (all remaining capacity) for the guest root filesystem /. Both partitions remain read-only during VM runtime. This cannot be undone."
            )
            .setNegativeButton("Cancel", null)
            .setPositiveButton("Prepare USB (erase data)") { _, _ -> performUsbFormat(device, info) }
            .show()
    }

    private fun performUsbFormat(device: UsbDevice, expected: UsbMassStorageTransport.DeviceInfo) {
        if (operationInProgress) return
        val manager = getSystemService(Context.USB_SERVICE) as? UsbManager
        if (manager == null || !manager.hasPermission(device)) {
            statusLabel.text = "USB permission is no longer available. No format was started."
            return
        }
        if (!beginOperationProgress("Preparing DroidDiag USB", "Rechecking the selected USB device…")) return

        Thread({
            val result = runCatching {
                val current = manager.deviceList[device.deviceName]
                    ?: throw IOException("The confirmed USB device is no longer connected")
                if (current.deviceId != device.deviceId ||
                    current.vendorId != device.vendorId || current.productId != device.productId)
                    throw IOException("USB identity changed after confirmation")

                updateOperationProgress("Verifying USB identity and capacity…")
                UsbMassStorageTransport.open(manager, current).use { transport ->
                    val actual = transport.inspect()
                    if (actual.blockCount != expected.blockCount ||
                        actual.blockSize != expected.blockSize ||
                        actual.vendor != expected.vendor || actual.product != expected.product)
                        throw IOException("USB identity or capacity changed after confirmation")
                    activeUsbTransport = transport
                    try {
                        updateOperationProgress("Creating MBR partitions: 128 MiB boot + remaining-capacity guest root…")
                        transport.formatExt2(actual)
                        updateOperationProgress("Loading bundled boot payloads for Partition 1…")
                        val bin = readPayloadAsset("DroidDiag.bin")
                        val elf = readPayloadAsset("kernel.elf")
                        updateOperationProgress("Installing both payloads and verifying exact read-back…")
                        val installError = nativeInstallPayloads(bin, elf, actual.blockCount)
                        if (installError.isNotEmpty()) throw IOException(installError)
                    } finally {
                        activeUsbTransport = null
                    }
                }
            }
            runOnUiThread {
                result.onSuccess {
                    usbLabel.text = "DroidDiag USB installed and verified: Partition 1 (128 MiB boot ext2) + Partition 2 (remaining capacity, guest root ext2) · ${expected.capacityText}."
                    statusLabel.text = "USB formatting, payload installation and exact read-back verification passed."
                    appendConsole("USB installation PASSED: dual ext2 partitions; Partition 1 payloads read back byte-for-byte; Partition 2 guest root formatted.")
                }.onFailure { failure ->
                    statusLabel.text = "USB preparation failed"
                    usbLabel.text = "Formatting failed: ${failure.message ?: "unknown error"}. The device may be partially modified; do not use it as boot media yet."
                    appendConsole("USB PREPARATION ERROR: ${failure.message ?: "unknown error"}")
                }
                finishOperationProgress()
                refreshUsbStatus()
            }
        }, "DDVM-USB-Format").start()
    }

    override fun onStart() {
        super.onStart()
        if (!usbReceiverRegistered) {
            val filter = android.content.IntentFilter().apply {
                addAction(UsbManager.ACTION_USB_DEVICE_ATTACHED)
                addAction(UsbManager.ACTION_USB_DEVICE_DETACHED)
                addAction(USB_PERMISSION_ACTION)
            }
            if (Build.VERSION.SDK_INT >= 33) registerReceiver(usbReceiver, filter, Context.RECEIVER_NOT_EXPORTED)
            else registerReceiver(usbReceiver, filter)
            usbReceiverRegistered = true
        }
        refreshUsbStatus()
        registerAndroidNetworkDiscovery()
    }

    override fun onResume() {
        super.onResume()
        refreshUsbStatus()
    }

    override fun onStop() {
        if (!executionRequested) unregisterAndroidNetworkDiscovery()
        if (usbReceiverRegistered) {
            unregisterReceiver(usbReceiver)
            usbReceiverRegistered = false
        }
        super.onStop()
    }

    private fun appendConsole(line: String) {
        appendConsoleText("\n$line\n")
    }

    private fun appendConsoleText(text: String) {
        consoleLabel.append(text)
        consoleScroll.post {
            consoleScroll.fullScroll(android.view.View.FOCUS_DOWN)
        }
    }

    override fun onDestroy() {
        unregisterAndroidNetworkDiscovery()
        stopExecution()
        destroyEngine()
        super.onDestroy()
    }
}
