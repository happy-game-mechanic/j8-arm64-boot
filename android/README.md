# DroidDiag Android frontend (A1)

Standalone Android application module for the DroidDiag ARM32 DDVM project.
Targets Android 10 (API 29+) and builds the `armeabi-v7a` native ABI.

## Included in A1

- Native Android launcher activity and controller screen.
- Guest ELF and disk-image selection through the Storage Access Framework.
- Persistable document read grants when supported by the selected provider.
- Start, stop, and reset controls that explicitly report engine integration is
  pending. They do not claim to start or control a VM.
- JNI shared-library load/version smoke test.
- GitHub Actions debug APK build and artifact upload.

## Deliberate boundary

A1 does not execute DDVM, parse/load the selected files, or attach disk storage.
Selected document URIs are frontend state only. A2 implements the native bridge
to DDVM and connects the controls. S1/S4 address guest storage and persistence.

## Build

Requires JDK 17, Gradle 8.9, Android SDK platform 35, NDK 27.2.12479018,
and CMake 3.22.1.

```sh
gradle --no-daemon -p android :app:assembleDebug
```

The APK is produced at
`android/app/build/outputs/apk/debug/app-debug.apk`.


## S1 — Guest storage integration

The Android controller can attach an optional disk image selected through the Storage Access Framework. The image is read into a bounded (maximum 64 MiB), sector-aligned in-memory copy and supplied to DDVM at machine initialization. DDVM performs its existing direct ext2, MBR, and GPT filesystem discovery over that virtual block device. The UI reports device geometry and whether ext2 mounted.

Guest block writes affect only the in-memory copy. The selected source document is never opened for writing, and changes are discarded when the engine is destroyed or the app process ends. Persistent export, USB access, and formatting are not part of S1.


## B1 — DDVM USB preparation

DDVM detects USB Mass Storage devices automatically through Android USB-host
descriptors and requests per-device USB permission. It uses the USB Mass
Storage Bulk-Only Transport (BOT) protocol with SCSI INQUIRY and READ CAPACITY
to identify the device and report its sector size and capacity. No file picker
is used for USB selection.

Before raw access, DDVM refuses to proceed while Android reports any removable
volume mounted. The user must safely eject/unmount removable storage in Android
and refresh DDVM. The app then claims the bulk-only mass-storage interface; if
Android or another driver still owns it, the operation fails closed.

The **Format USB** action is disabled until raw device identity and capacity
have been read. It displays the vendor, product, and capacity and requires a
separate confirmation. After confirmation DDVM rechecks the connected device,
permission, identity, and capacity before writing. Formatting creates one MBR
Linux partition (type 0x83) containing a 4 KiB-block ext2 filesystem. The ext2
layout uses 128-byte inodes, 32,768 blocks per group, sparse backup
superblocks/group descriptors, allocation bitmaps, inode tables, and an
initial root directory. Its feature flags are limited to FILETYPE and
SPARSE_SUPER to match DDVM's ext2 reader. No FAT/BPB/FAT-table structures are
written. The 0x55AA marker exists only in the MBR partition-table sector.

Formatting is destructive. A failure can leave a partially formatted device.
DDVM never reports success unless all format writes and metadata read-back
checks complete.

**Bootability boundary:** B1 creates the MBR partition table and ext2 filesystem;
it does not install an ARM32 bootloader. The current `DroidDiag.bin` entry
expects the ARM32 handoff supplied by LK2ND. Copying the flat binary into ext2
does not make the USB bootable. A compatible boot-stage installation and
payload-loading contract must be implemented and validated separately.

Physical USB validation is still required. Android USB-host behavior, exclusive
interface claiming, and device-specific BOT behavior cannot be proven by the
APK build alone.


## MWIFI.6.2 — Android host network discovery

The Android activity declares `ACCESS_NETWORK_STATE` and registers a
`ConnectivityManager.NetworkCallback` while the activity is started. It
enumerates currently reported Android networks and tracks availability,
capability, link-property, and loss changes. The VM page reports each visible
transport (Wi-Fi, cellular, Ethernet, VPN, Bluetooth, USB, or other), Android's
internet-capable and validated flags, metering state, IP addresses, and the
default network marker. It does not read SSIDs or request location permission.

This is host-side capability discovery only. It does not bind DDVM virtual
interfaces to Android networks, forward guest packets, create sockets, configure
DHCP/DNS, scan for Wi-Fi access points, or associate with Wi-Fi networks.
Multiple Android network records do not guarantee simultaneous physical Wi-Fi
associations; availability is determined by Android and the device hardware.
The callback is normally unregistered when the activity stops; while a VM is
running it remains registered so network-loss events can clear the selected
binding. It is released when the activity is destroyed. No VM boot or native
controller behavior was changed by the discovery milestone.


## MWIFI.6.3A — per-interface Android UDP bridge

The VM page provides four independent Android-network selectors, one for each
DDVM virtual interface. Every selector starts **Unbound**; no interface is
silently assigned to the default network. A user may select the same Android
`Network` for multiple virtual interfaces or choose different networks. The
selected Android `Network` is used to bind that interface's UDP sockets with
`Network.bindSocket`. A successful socket-binding probe controls the virtual
link state; it does not prove internet reachability or a physical Wi-Fi
association.

The bridge uses this fixed guest IPv4 plan:

| DDVM interface | Guest IPv4 |
| --- | --- |
| Gateway | `10.77.0.1` |
| vNIC 0 | `10.77.0.2/24` |
| vNIC 1 | `10.77.0.3/24` |
| vNIC 2 | `10.77.0.4/24` |
| vNIC 3 | `10.77.0.5/24` |

The gateway MAC is `02:44:44:56:00:01`. The host answers ARP requests for
`10.77.0.1` and translates valid guest IPv4/UDP frames into UDP datagrams on
the selected Android network. UDP replies are reconstructed as guest Ethernet,
IPv4, and UDP frames. Each interface has its own worker and socket-flow table,
with at most 16 concurrent flows and a 120-second idle-flow expiry. Network
rebinding or loss closes that interface's flows and lowers its virtual link;
other interfaces and the DDVM VM lifecycle remain independent.

This is a deliberately narrow UDP gateway, **not** a general Ethernet bridge
or complete guest IP stack. The guest must use the documented static IPv4
address and gateway; DHCP and automatic guest address configuration are not
implemented. TCP, DNS, ICMP, IPv6, fragmented IPv4, raw 802.11, Wi-Fi scanning,
SSID access, and Wi-Fi association are not implemented. The bridge does not
create additional physical radios or guarantee simultaneous Wi-Fi associations;
Android and device hardware decide which networks can actually be active.

The Android manifest permissions for this path are `INTERNET` and
`ACCESS_NETWORK_STATE`; no location or Wi-Fi-scan permission is requested.
