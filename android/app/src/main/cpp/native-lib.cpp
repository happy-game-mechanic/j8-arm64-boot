#include <jni.h>
extern "C" {
#include "machine.h"
}
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstddef>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <vector>

namespace {
constexpr uint32_t kRamBase = DDVM_MACHINE_VB1_RAM_BASE;
constexpr size_t kRamSize = DDVM_MACHINE_VB1_RAM_SIZE;
constexpr uint32_t kBinRamBase = DDVM_MACHINE_BIN_RAM_BASE;
constexpr size_t kBinRamSize = DDVM_MACHINE_BIN_RAM_SIZE;
constexpr uint32_t kTimerBase = DDVM_MACHINE_VB1_COMPAT_TIMER_BASE;
constexpr uint32_t kIrqControllerBase = DDVM_MACHINE_VB1_COMPAT_IRQC_BASE;
constexpr uint32_t kUartBase = DDVM_MACHINE_VB1_COMPAT_UART_BASE;
constexpr size_t kMaxBufferedOutput = 1024u * 1024u;
constexpr uint64_t kMaxSliceInstructions = 250000u;
constexpr size_t kMaxPendingInput = 4096u;

struct Engine {
    std::vector<uint8_t> ram;
    std::vector<uint8_t> bin_ram;
    std::vector<uint8_t> exec_ram;
    ddvm_machine machine{};
    std::string output;
    std::vector<uint8_t> pending_input;
    size_t pending_input_offset = 0u;
    bool initialized = false;
    std::chrono::steady_clock::time_point last_timer_sample{};
    bool timer_clock_started = false;
    JavaVM *java_vm = nullptr;
    jobject usb_activity = nullptr;
    jmethodID usb_read_method = nullptr;
};

std::mutex g_mutex;
std::unique_ptr<Engine> g_engine;

void reset_timer_clock(Engine *engine) {
    if (!engine) return;
    engine->last_timer_sample = std::chrono::steady_clock::now();
    engine->timer_clock_started = true;
}

void advance_timer_clock(Engine *engine) {
    if (!engine || !engine->initialized || !engine->machine.running) return;
    const auto now = std::chrono::steady_clock::now();
    if (engine->timer_clock_started) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(
            now - engine->last_timer_sample).count();
        if (elapsed > 0)
            ddvm_machine_advance_time_ns(&engine->machine,
                static_cast<uint64_t>(elapsed));
    }
    engine->last_timer_sample = now;
    engine->timer_clock_started = true;
}

void release_usb_callback(JNIEnv *env, Engine *engine) {
    if (env && engine && engine->usb_activity) {
        env->DeleteGlobalRef(engine->usb_activity);
        engine->usb_activity = nullptr;
        engine->usb_read_method = nullptr;
    }
}
bool read_usb_sectors(void *context, uint32_t first, uint32_t count, void *out) {
    auto *engine = static_cast<Engine *>(context);
    if (!engine || !engine->java_vm || !engine->usb_activity ||
        !engine->usb_read_method || !out || count == 0u || count > 32u) return false;
    JNIEnv *env = nullptr;
    bool attached = false;
    jint state = engine->java_vm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6);
    if (state == JNI_EDETACHED) {
        if (engine->java_vm->AttachCurrentThread(&env, nullptr) != JNI_OK) return false;
        attached = true;
    } else if (state != JNI_OK) return false;
    jbyteArray bytes = static_cast<jbyteArray>(env->CallObjectMethod(
        engine->usb_activity, engine->usb_read_method,
        static_cast<jlong>(first), static_cast<jint>(count)));
    const jsize length = static_cast<jsize>(count * DDVM_BLOCK_SECTOR_SIZE);
    bool ok = bytes && !env->ExceptionCheck() && env->GetArrayLength(bytes) == length;
    if (ok) {
        env->GetByteArrayRegion(bytes, 0, length, static_cast<jbyte *>(out));
        ok = !env->ExceptionCheck();
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (bytes) env->DeleteLocalRef(bytes);
    if (attached) engine->java_vm->DetachCurrentThread();
    return ok;
}


struct UsbInstallContext {
    JavaVM *java_vm = nullptr;
    jobject activity = nullptr;
    jmethodID read_method = nullptr;
    jmethodID write_method = nullptr;
};
void release_usb_install_context(JNIEnv *env, UsbInstallContext *context) {
    if (env && context && context->activity) {
        env->DeleteGlobalRef(context->activity);
        context->activity = nullptr;
    }
}
bool usb_install_env(UsbInstallContext *context, JNIEnv **env, bool *attached) {
    if (!context || !context->java_vm || !env || !attached) return false;
    *attached = false;
    jint state = context->java_vm->GetEnv(reinterpret_cast<void **>(env), JNI_VERSION_1_6);
    if (state == JNI_EDETACHED) {
        if (context->java_vm->AttachCurrentThread(env, nullptr) != JNI_OK) return false;
        *attached = true;
        return true;
    }
    return state == JNI_OK;
}
bool read_install_sectors(void *opaque, uint32_t first, uint32_t count, void *out) {
    auto *context = static_cast<UsbInstallContext *>(opaque);
    if (!context || !context->activity || !context->read_method || !out ||
        count == 0u || count > DDVM_BLOCK_MAX_CALLBACK_SECTORS) return false;
    JNIEnv *env = nullptr; bool attached = false;
    if (!usb_install_env(context, &env, &attached)) return false;
    jbyteArray bytes = static_cast<jbyteArray>(env->CallObjectMethod(
        context->activity, context->read_method, static_cast<jlong>(first), static_cast<jint>(count)));
    const jsize length = static_cast<jsize>(count * DDVM_BLOCK_SECTOR_SIZE);
    bool ok = bytes && !env->ExceptionCheck() && env->GetArrayLength(bytes) == length;
    if (ok) { env->GetByteArrayRegion(bytes, 0, length, static_cast<jbyte *>(out)); ok = !env->ExceptionCheck(); }
    if (env->ExceptionCheck()) { env->ExceptionClear(); ok = false; }
    if (bytes) env->DeleteLocalRef(bytes);
    if (attached) context->java_vm->DetachCurrentThread();
    return ok;
}
bool write_install_sectors(void *opaque, uint32_t first, uint32_t count, const void *source) {
    auto *context = static_cast<UsbInstallContext *>(opaque);
    if (!context || !context->activity || !context->write_method || !source ||
        count == 0u || count > DDVM_BLOCK_MAX_CALLBACK_SECTORS) return false;
    JNIEnv *env = nullptr; bool attached = false;
    if (!usb_install_env(context, &env, &attached)) return false;
    const jsize length = static_cast<jsize>(count * DDVM_BLOCK_SECTOR_SIZE);
    jbyteArray bytes = env->NewByteArray(length);
    bool ok = bytes != nullptr && !env->ExceptionCheck();
    if (ok) { env->SetByteArrayRegion(bytes, 0, length, static_cast<const jbyte *>(source)); ok = !env->ExceptionCheck(); }
    if (ok) {
        const jboolean written = env->CallBooleanMethod(
            context->activity, context->write_method, static_cast<jlong>(first), bytes);
        ok = written == JNI_TRUE && !env->ExceptionCheck();
    }
    if (env->ExceptionCheck()) { env->ExceptionClear(); ok = false; }
    if (bytes) env->DeleteLocalRef(bytes);
    if (attached) context->java_vm->DetachCurrentThread();
    return ok;
}

bool capture_guest_output(void *context, uint32_t fd,
                          const uint8_t *data, size_t length) {
    auto *engine = static_cast<Engine *>(context);
    const size_t prefix = fd == 2u ? 9u : 0u;
    if (!engine || (!data && length != 0u) ||
        prefix + length > kMaxBufferedOutput - engine->output.size())
        return false;
    try {
        if (prefix != 0u) engine->output.append("[stderr] ");
        if (length != 0u)
            engine->output.append(reinterpret_cast<const char *>(data), length);
        return true;
    } catch (...) {
        return false;
    }
}

bool capture_uart_output(void *context, uint8_t value) {
    auto *engine = static_cast<Engine *>(context);
    if (!engine || engine->output.size() >= kMaxBufferedOutput)
        return false;
    try {
        engine->output.push_back(static_cast<char>(value));
        return true;
    } catch (...) {
        return false;
    }
}

jstring java_string(JNIEnv *env, const std::string &value) {
    return env->NewStringUTF(value.c_str());
}

std::string stop_reason_text(const ddvm_machine &machine) {
    switch (machine.stop_reason) {
    case DDVM_STOP_NONE: return "running";
    case DDVM_STOP_GUEST_EXIT:
        return "Guest exited (status " + std::to_string(machine.exit_status) + ")";
    case DDVM_STOP_INSTRUCTION_LIMIT: return "Instruction limit reached";
    case DDVM_STOP_GUEST_FAULT:
        return "Guest fault at address " + std::to_string(machine.last_exception_address);
    case DDVM_STOP_BAD_SYSCALL: return "Guest requested an unsupported system call";
    case DDVM_STOP_HOST_IO_ERROR: return "Guest output buffer limit exceeded";
    case DDVM_STOP_REQUESTED: return "Stopped by user";
    }
    return "Unknown DDVM state";
}
} // namespace

extern "C" JNIEXPORT jstring JNICALL
Java_org_droiddiag_app_MainActivity_nativeVersion(JNIEnv *env, jobject) {
    return env->NewStringUTF("DDVM ARM32 engine 0.2.0");
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_droiddiag_app_MainActivity_nativeCreateUsb(JNIEnv *env, jobject activity,
                                                     jlong sector_count) {
    constexpr size_t kMaxPayloadSize = 12u * 4096u;
    if (sector_count <= 0 || static_cast<uint64_t>(sector_count) > UINT32_MAX)
        return env->NewStringUTF("USB sector count is outside the supported MBR range");
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_engine)
        return env->NewStringUTF("A DDVM instance already exists; stop or destroy it before creating another");
    auto engine = std::unique_ptr<Engine>(new (std::nothrow) Engine());
    if (!engine) return env->NewStringUTF("Unable to allocate DDVM engine");
    try {
        engine->ram.resize(kRamSize);
        engine->bin_ram.resize(kBinRamSize);
        engine->exec_ram.resize(DDVM_MACHINE_EXEC_RAM_SIZE);
    } catch (...) {
        return env->NewStringUTF("Unable to allocate guest RAM");
    }
    if (env->GetJavaVM(&engine->java_vm) != JNI_OK)
        return env->NewStringUTF("Unable to access Android VM for USB reads");
    engine->usb_activity = env->NewGlobalRef(activity);
    if (!engine->usb_activity) return env->NewStringUTF("Unable to retain USB callback");
    jclass cls = env->GetObjectClass(activity);
    if (cls) {
        engine->usb_read_method = env->GetMethodID(cls, "nativeUsbReadSectors", "(JI)[B");
        env->DeleteLocalRef(cls);
    }
    if (!engine->usb_read_method || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        release_usb_callback(env, engine.get());
        return env->NewStringUTF("Android USB sector callback is unavailable");
    }

    ddvm_machine_config config{};
    if (!ddvm_machine_config_init_vb1(&config, engine->ram.data(),
                                      engine->ram.size())) {
        release_usb_callback(env, engine.get());
        return env->NewStringUTF("DDVM-VB1 RAM configuration failed");
    }
    config.bin_ram = engine->bin_ram.data();
    config.bin_ram_size = engine->bin_ram.size();
    config.bin_ram_base = kBinRamBase;
    config.exec_ram = engine->exec_ram.data();
    config.exec_ram_size = engine->exec_ram.size();
    config.exec_ram_base = DDVM_MACHINE_EXEC_RAM_BASE;
    config.network_base = DDVM_MACHINE_VB1_COMPAT_NETWORK_BASE;
    config.network_irq = DDVM_MACHINE_VB1_COMPAT_NETWORK_IRQ;
    config.block_sector_count = static_cast<uint32_t>(sector_count);
    config.root_partition_index = 1u; // Partition 2 is the guest root filesystem.
    config.block_read_context = engine.get();
    config.block_read = read_usb_sectors;
    config.uart_tx_context = engine.get();
    config.uart_tx = capture_uart_output;
    config.guest_io_context = engine.get();
    config.guest_write = capture_guest_output;

    if (!ddvm_machine_init(&engine->machine, &config, DDVM_MACHINE_VB1_RESET_ENTRY)) {
        release_usb_callback(env, engine.get());
        return env->NewStringUTF("DDVM machine initialization failed");
    }
    engine->initialized = true;
    if (!engine->machine.filesystem_mounted) {
        release_usb_callback(env, engine.get());
        return env->NewStringUTF("USB Partition 2 does not contain the guest ext2 root filesystem");
    }

    ddvm_block_device boot_partition{};
    ddvm_ext2_fs boot_filesystem{};
    uint32_t boot_first_sector = 0u, boot_sector_count = 0u;
    if (!ddvm_mbr_find_linux_partition_index(&engine->machine.block_device, 0u,
            &boot_first_sector, &boot_sector_count) ||
        !ddvm_block_device_init_view(&boot_partition, &engine->machine.block_device,
            boot_first_sector, boot_sector_count) ||
        !ddvm_ext2_mount(&boot_filesystem, &boot_partition)) {
        release_usb_callback(env, engine.get());
        return env->NewStringUTF("USB Partition 1 does not contain the boot ext2 filesystem");
    }

    auto read_payload = [&](const char *path, std::vector<uint8_t> *payload,
                            const char *label) -> bool {
        uint32_t inode_number = 0u;
        ddvm_ext2_inode inode{};
        if (!ddvm_ext2_lookup(&boot_filesystem, path, &inode_number) ||
            !ddvm_ext2_read_inode(&boot_filesystem, inode_number, &inode) ||
            (inode.mode & DDVM_EXT2_MODE_TYPE) != DDVM_EXT2_MODE_REG ||
            inode.size == 0u || static_cast<size_t>(inode.size) > kMaxPayloadSize) {
            engine->output.append(std::string("USB payload missing or invalid: ") + path + "\n");
            return false;
        }
        try { payload->resize(inode.size); }
        catch (...) {
            engine->output.append(std::string("Unable to allocate USB payload: ") + label + "\n");
            return false;
        }
        size_t bytes_read = 0u;
        if (!ddvm_ext2_read_path(&boot_filesystem, path, 0u,
                                 payload->data(), payload->size(), &bytes_read) ||
            bytes_read != payload->size()) {
            engine->output.append(std::string("Unable to read complete USB payload: ") + path + "\n");
            return false;
        }
        return true;
    };

    std::vector<uint8_t> bin, elf;
    if (!read_payload("/DroidDiag.bin", &bin, "DroidDiag BIN") ||
        !read_payload("/kernel.elf", &elf, "kernel ELF")) {
        release_usb_callback(env, engine.get());
        return env->NewStringUTF("USB ext2 payload validation failed; expected /DroidDiag.bin and /kernel.elf");
    }

    /* Initialize one machine, load ELF first, then BIN as the primary entry. */
    ddvm_machine_stop(&engine->machine);
    if (!ddvm_machine_load_elf32(&engine->machine, elf.data(), elf.size())) {
        release_usb_callback(env, engine.get());
        return env->NewStringUTF("DDVM rejected /kernel.elf as an ARM32 ELF executable");
    }
    if (!ddvm_machine_load_bin32(&engine->machine, bin.data(), bin.size())) {
        release_usb_callback(env, engine.get());
        return env->NewStringUTF("DDVM rejected /DroidDiag.bin or its load range");
    }
    if (!ddvm_machine_start(&engine->machine)) {
        release_usb_callback(env, engine.get());
        return env->NewStringUTF("DDVM could not start the USB-loaded BIN primary payload");
    }
    reset_timer_clock(engine.get());
    engine->output.append("DDVM initialized once · Partition 1 boot payloads loaded · Partition 2 mounted as guest root / · USB runtime read-only\n");
    g_engine = std::move(engine);
    return env->NewStringUTF("");
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_droiddiag_app_MainActivity_nativeInstallPayloads(JNIEnv *env, jobject activity,
                                                           jbyteArray bin_array,
                                                           jbyteArray elf_array,
                                                           jlong sector_count) {
    if (!bin_array || !elf_array)
        return env->NewStringUTF("Both DroidDiag BIN and kernel ELF payloads are required");
    const jsize bin_length = env->GetArrayLength(bin_array);
    const jsize elf_length = env->GetArrayLength(elf_array);
    constexpr size_t kMaxPayloadSize = 12u * 4096u;
    if (bin_length <= 0 || elf_length <= 0 ||
        static_cast<size_t>(bin_length) > kMaxPayloadSize ||
        static_cast<size_t>(elf_length) > kMaxPayloadSize)
        return env->NewStringUTF("USB payload size is outside the supported ext2 direct-block range");
    if (sector_count <= 0 || static_cast<uint64_t>(sector_count) > UINT32_MAX)
        return env->NewStringUTF("USB sector count is outside the supported MBR range");
    std::vector<uint8_t> bin(static_cast<size_t>(bin_length));
    std::vector<uint8_t> elf(static_cast<size_t>(elf_length));
    env->GetByteArrayRegion(bin_array, 0, bin_length, reinterpret_cast<jbyte *>(bin.data()));
    if (env->ExceptionCheck()) { env->ExceptionClear(); return env->NewStringUTF("Unable to read DroidDiag BIN asset"); }
    env->GetByteArrayRegion(elf_array, 0, elf_length, reinterpret_cast<jbyte *>(elf.data()));
    if (env->ExceptionCheck()) { env->ExceptionClear(); return env->NewStringUTF("Unable to read kernel ELF asset"); }

    UsbInstallContext context{};
    if (env->GetJavaVM(&context.java_vm) != JNI_OK)
        return env->NewStringUTF("Unable to access Android VM for USB installation callbacks");
    context.activity = env->NewGlobalRef(activity);
    if (!context.activity) return env->NewStringUTF("Unable to retain USB installation callback");
    jclass cls = env->GetObjectClass(activity);
    if (cls) {
        context.read_method = env->GetMethodID(cls, "nativeUsbReadSectors", "(JI)[B");
        context.write_method = env->GetMethodID(cls, "nativeUsbWriteSectors", "(J[B)Z");
        env->DeleteLocalRef(cls);
    }
    if (!context.read_method || !context.write_method || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        release_usb_install_context(env, &context);
        return env->NewStringUTF("Android USB read/write callbacks are unavailable");
    }

    std::string error;
    ddvm_block_device disk{}, partition{};
    ddvm_ext2_fs filesystem{};
    uint32_t first_sector = 0u, partition_sectors = 0u;
    uint32_t bin_inode = 0u, elf_inode = 0u;
    std::vector<uint8_t> bin_verify(bin.size()), elf_verify(elf.size());
    size_t bin_read = 0u, elf_read = 0u;
    if (!ddvm_block_device_init_rw(&disk, static_cast<uint32_t>(sector_count),
                                   &context, read_install_sectors, write_install_sectors)) {
        error = "Unable to initialize bounded USB block access";
    } else if (!ddvm_mbr_find_linux_partition_index(&disk, 0u, &first_sector, &partition_sectors) ||
               !ddvm_block_device_init_view(&partition, &disk, first_sector, partition_sectors)) {
        error = "Formatted USB MBR Linux partition could not be validated";
    } else if (!ddvm_ext2_mount(&filesystem, &partition)) {
        error = "Formatted USB ext2 filesystem could not be mounted for payload installation";
    } else if (!ddvm_ext2_create_file(&filesystem, "/", "DroidDiag.bin", 0644u,
                                      bin.data(), bin.size(), &bin_inode)) {
        error = "Unable to install /DroidDiag.bin in the ext2 root";
    } else if (!ddvm_ext2_create_file(&filesystem, "/", "kernel.elf", 0644u,
                                      elf.data(), elf.size(), &elf_inode)) {
        error = "Unable to install /kernel.elf in the ext2 root";
    } else if (!ddvm_ext2_read_path(&filesystem, "/DroidDiag.bin", 0u,
                                    bin_verify.data(), bin_verify.size(), &bin_read) ||
               bin_read != bin.size() || bin_verify != bin) {
        error = "Read-back verification failed for /DroidDiag.bin";
    } else if (!ddvm_ext2_read_path(&filesystem, "/kernel.elf", 0u,
                                    elf_verify.data(), elf_verify.size(), &elf_read) ||
               elf_read != elf.size() || elf_verify != elf) {
        error = "Read-back verification failed for /kernel.elf";
    }
    release_usb_install_context(env, &context);
    if (!error.empty()) return java_string(env, error);
    return env->NewStringUTF("");
}

extern "C" JNIEXPORT jint JNICALL
Java_org_droiddiag_app_MainActivity_nativeRunSlice(JNIEnv *env, jobject,
                                                    jlong instruction_limit) {
    (void)env;
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_engine || !g_engine->initialized || !g_engine->machine.running)
        return 0;
    if (instruction_limit <= 0) return -1;
    const uint64_t limit = std::min<uint64_t>(
        static_cast<uint64_t>(instruction_limit), kMaxSliceInstructions);
    advance_timer_clock(g_engine.get());
    uint64_t steps = 0u;
    while (g_engine->machine.running && steps < limit) {
        if (g_engine->pending_input_offset < g_engine->pending_input.size() &&
            !g_engine->machine.uart.rx_ready) {
            const uint8_t value =
                g_engine->pending_input[g_engine->pending_input_offset];
            if (ddvm_machine_uart_receive(&g_engine->machine, value)) {
                ++g_engine->pending_input_offset;
                if (g_engine->pending_input_offset == g_engine->pending_input.size()) {
                    g_engine->pending_input.clear();
                    g_engine->pending_input_offset = 0u;
                }
            }
        }
        if (!ddvm_machine_step(&g_engine->machine)) break;
        ++steps;
        if ((steps & UINT64_C(0x0fff)) == 0u)
            advance_timer_clock(g_engine.get());
    }
    advance_timer_clock(g_engine.get());
    return g_engine->machine.running ? 1 : 0;
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_droiddiag_app_MainActivity_nativeDrainOutput(JNIEnv *env, jobject) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_engine) return env->NewStringUTF("");
    std::string pending;
    pending.swap(g_engine->output);
    return java_string(env, pending);
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_droiddiag_app_MainActivity_nativeStart(JNIEnv *, jobject) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_engine || !g_engine->initialized ||
        !ddvm_machine_start(&g_engine->machine)) return JNI_FALSE;
    reset_timer_clock(g_engine.get());
    return JNI_TRUE;
}

extern "C" JNIEXPORT void JNICALL
Java_org_droiddiag_app_MainActivity_nativeStop(JNIEnv *, jobject) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_engine && g_engine->initialized)
        ddvm_machine_stop(&g_engine->machine);
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_droiddiag_app_MainActivity_nativeNetworkSetLink(JNIEnv *, jobject,
                                                          jint interface_id,
                                                          jboolean link_up) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_engine || !g_engine->initialized || interface_id < 0 ||
        interface_id >= static_cast<jint>(DDVM_NET_INTERFACE_COUNT))
        return JNI_FALSE;
    return ddvm_machine_network_set_link(&g_engine->machine,
        static_cast<unsigned>(interface_id), link_up == JNI_TRUE)
        ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_org_droiddiag_app_MainActivity_nativeNetworkDequeueTx(JNIEnv *env, jobject,
                                                            jint interface_id) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_engine || !g_engine->initialized || interface_id < 0 ||
        interface_id >= static_cast<jint>(DDVM_NET_INTERFACE_COUNT))
        return nullptr;
    uint8_t packet[DDVM_NET_MAX_PACKET_SIZE];
    size_t length = 0u;
    if (!ddvm_machine_network_dequeue_tx(&g_engine->machine,
            static_cast<unsigned>(interface_id), packet, sizeof(packet), &length) ||
        length == 0u || length > sizeof(packet))
        return nullptr;
    jbyteArray result = env->NewByteArray(static_cast<jsize>(length));
    if (!result) return nullptr;
    env->SetByteArrayRegion(result, 0, static_cast<jsize>(length),
                            reinterpret_cast<const jbyte *>(packet));
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        env->DeleteLocalRef(result);
        return nullptr;
    }
    return result;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_droiddiag_app_MainActivity_nativeNetworkReceive(JNIEnv *env, jobject,
                                                          jint interface_id,
                                                          jbyteArray packet_array) {
    if (!packet_array) return JNI_FALSE;
    const jsize length = env->GetArrayLength(packet_array);
    if (length < static_cast<jsize>(DDVM_NET_MIN_PACKET_SIZE) ||
        length > static_cast<jsize>(DDVM_NET_MAX_PACKET_SIZE) ||
        interface_id < 0 ||
        interface_id >= static_cast<jint>(DDVM_NET_INTERFACE_COUNT))
        return JNI_FALSE;
    std::vector<jbyte> packet(static_cast<size_t>(length));
    env->GetByteArrayRegion(packet_array, 0, length, packet.data());
    if (env->ExceptionCheck()) return JNI_FALSE;
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_engine || !g_engine->initialized) return JNI_FALSE;
    return ddvm_machine_network_receive(&g_engine->machine,
        static_cast<unsigned>(interface_id), packet.data(),
        static_cast<size_t>(length)) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_droiddiag_app_MainActivity_nativeReset(JNIEnv *, jobject) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_engine || !g_engine->initialized) return JNI_FALSE;
    g_engine->output.clear();
    g_engine->pending_input.clear();
    g_engine->pending_input_offset = 0u;
    if (!ddvm_machine_start(&g_engine->machine)) return JNI_FALSE;
    reset_timer_clock(g_engine.get());
    return JNI_TRUE;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_droiddiag_app_MainActivity_nativeSendInput(JNIEnv *env, jobject,
                                                    jbyteArray input_array) {
    if (!input_array) return JNI_FALSE;
    const jsize length = env->GetArrayLength(input_array);
    if (length <= 0 || length > 4096) return JNI_FALSE;
    std::vector<jbyte> input(static_cast<size_t>(length));
    env->GetByteArrayRegion(input_array, 0, length, input.data());
    if (env->ExceptionCheck()) return JNI_FALSE;

    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_engine || !g_engine->initialized || !g_engine->machine.running)
        return JNI_FALSE;

    if (g_engine->pending_input_offset != 0u) {
        if (g_engine->pending_input_offset == g_engine->pending_input.size()) {
            g_engine->pending_input.clear();
        } else {
            g_engine->pending_input.erase(
                g_engine->pending_input.begin(),
                g_engine->pending_input.begin() +
                    static_cast<std::ptrdiff_t>(g_engine->pending_input_offset));
        }
        g_engine->pending_input_offset = 0u;
    }
    if (static_cast<size_t>(length) >
        kMaxPendingInput - g_engine->pending_input.size())
        return JNI_FALSE;
    try {
        g_engine->pending_input.insert(
            g_engine->pending_input.end(),
            reinterpret_cast<const uint8_t *>(input.data()),
            reinterpret_cast<const uint8_t *>(input.data()) + length);
    } catch (...) {
        return JNI_FALSE;
    }
    return JNI_TRUE;
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_droiddiag_app_MainActivity_nativeStorageStatus(JNIEnv *env, jobject) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_engine || !g_engine->initialized)
        return env->NewStringUTF("Storage: DDVM is not initialized");
    if (!g_engine->machine.block_device.initialized)
        return env->NewStringUTF("Storage: no disk image attached");
    const auto sectors = g_engine->machine.block_device.sector_count;
    const auto bytes = g_engine->machine.block_device.capacity_bytes;
    const std::string filesystem = g_engine->machine.filesystem_mounted
        ? "ext2 mounted" : "no supported ext2 filesystem detected";
    const bool streaming = g_engine->machine.block_device.read_fn != nullptr;
    return java_string(env, "Storage: " + std::to_string(bytes / (1024u * 1024u)) +
        " MiB · " + std::to_string(sectors) + " sectors · Partition 2 mounted as / · " + filesystem +
        (streaming ? " · read-only USB streaming" : " · volatile memory copy"));
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_droiddiag_app_MainActivity_nativeStatus(JNIEnv *env, jobject) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_engine || !g_engine->initialized)
        return env->NewStringUTF("DDVM is not initialized");
    return java_string(env, stop_reason_text(g_engine->machine));
}

extern "C" JNIEXPORT void JNICALL
Java_org_droiddiag_app_MainActivity_nativeDestroyEngine(JNIEnv *env, jobject) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_engine && g_engine->initialized)
        ddvm_machine_stop(&g_engine->machine);
    if (g_engine) release_usb_callback(env, g_engine.get());
    g_engine.reset();
}
