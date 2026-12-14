#include <jni.h>
extern "C" {
#include "machine.h"
}
#include <algorithm>
#include <cstdint>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <vector>

namespace {
constexpr uint32_t kRamBase = 0x00001000u;
constexpr size_t kRamSize = 8u * 1024u * 1024u;
constexpr uint32_t kBinRamBase = DDVM_MACHINE_BIN_RAM_BASE;
constexpr size_t kBinRamSize = DDVM_MACHINE_BIN_RAM_SIZE;
constexpr uint32_t kTimerBase = 0x10000000u;
constexpr uint32_t kIrqControllerBase = 0x10000100u;
constexpr uint32_t kUartBase = 0x10000200u;
constexpr size_t kMaxElfSize = 32u * 1024u * 1024u;
constexpr size_t kMaxBinSize = DDVM_MACHINE_BIN_RAM_SIZE - (DDVM_BIN32_LOAD_ADDRESS - DDVM_MACHINE_BIN_RAM_BASE);
constexpr size_t kMaxDiskSize = 64u * 1024u * 1024u;
constexpr size_t kMaxBufferedOutput = 1024u * 1024u;
constexpr uint64_t kMaxSliceInstructions = 250000u;

struct Engine {
    std::vector<uint8_t> ram;
    std::vector<uint8_t> bin_ram;
    std::vector<uint8_t> disk;
    ddvm_machine machine{};
    std::string output;
    bool initialized = false;
    JavaVM *java_vm = nullptr;
    jobject usb_activity = nullptr;
    jmethodID usb_read_method = nullptr;
};

std::mutex g_mutex;
std::unique_ptr<Engine> g_engine;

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

static jstring create_engine(JNIEnv *env, jbyteArray image_array,
                               jbyteArray disk_array, bool bin_image, jobject usb_activity, jlong usb_sector_count) {
    if (!image_array)
        return env->NewStringUTF(bin_image ? "No guest BIN was supplied" : "No guest ELF was supplied");
    const jsize length = env->GetArrayLength(image_array);
    const size_t image_limit = bin_image ? kMaxBinSize : kMaxElfSize;
    const jsize minimum_size = bin_image ? 4 : 52;
    if (length < minimum_size || static_cast<size_t>(length) > image_limit)
        return env->NewStringUTF(bin_image ? "Guest BIN size is outside the supported range"
                                           : "Guest ELF size is outside the supported range");

    size_t disk_size = 0u;
    if (disk_array) {
        const jsize disk_length = env->GetArrayLength(disk_array);
        if (disk_length < static_cast<jsize>(DDVM_BLOCK_SECTOR_SIZE) ||
            static_cast<size_t>(disk_length) > kMaxDiskSize ||
            static_cast<size_t>(disk_length) % DDVM_BLOCK_SECTOR_SIZE != 0u)
            return env->NewStringUTF("Disk image must be 512-byte aligned and between 512 bytes and 64 MiB");
        disk_size = static_cast<size_t>(disk_length);
    }

    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_engine) release_usb_callback(env, g_engine.get());
    g_engine.reset();
    auto engine = std::unique_ptr<Engine>(new (std::nothrow) Engine());
    if (!engine) return env->NewStringUTF("Unable to allocate DDVM engine");
    try {
        engine->ram.resize(kRamSize);
        engine->bin_ram.resize(kBinRamSize);
    } catch (...) {
        return env->NewStringUTF("Unable to allocate guest RAM");
    }

    if (disk_size != 0u) {
        try { engine->disk.resize(disk_size); }
        catch (...) { return env->NewStringUTF("Unable to allocate guest disk image"); }
        env->GetByteArrayRegion(disk_array, 0, static_cast<jsize>(disk_size),
                                reinterpret_cast<jbyte *>(engine->disk.data()));
        if (env->ExceptionCheck()) return nullptr;
    }

    ddvm_machine_config config{};
    config.ram = engine->ram.data();
    if (!engine->disk.empty()) {
        config.block_storage = engine->disk.data();
        config.block_storage_size = engine->disk.size();
    }
    if (usb_activity) {
        if (usb_sector_count <= 0 || static_cast<uint64_t>(usb_sector_count) > UINT32_MAX)
            return env->NewStringUTF("USB sector count is outside the supported range");
        if (env->GetJavaVM(&engine->java_vm) != JNI_OK)
            return env->NewStringUTF("Unable to access Android VM for USB reads");
        engine->usb_activity = env->NewGlobalRef(usb_activity);
        if (!engine->usb_activity) return env->NewStringUTF("Unable to retain USB callback");
        jclass cls = env->GetObjectClass(usb_activity);
        if (cls) {
            engine->usb_read_method = env->GetMethodID(cls, "nativeUsbReadSectors", "(JI)[B");
            env->DeleteLocalRef(cls);
        }
        if (!engine->usb_read_method) {
            if (env->ExceptionCheck()) env->ExceptionClear();
            release_usb_callback(env, engine.get());
            return env->NewStringUTF("Android USB sector callback is unavailable");
        }
        config.block_sector_count = static_cast<uint32_t>(usb_sector_count);
        config.block_read_context = engine.get();
        config.block_read = read_usb_sectors;
    }
    config.ram_size = engine->ram.size();
    config.ram_base = kRamBase;
    config.bin_ram = engine->bin_ram.data();
    config.bin_ram_size = engine->bin_ram.size();
    config.bin_ram_base = kBinRamBase;
    config.timer_base = kTimerBase;
    config.irqc_base = kIrqControllerBase;
    config.uart_base = kUartBase;
    config.timer_irq = 4u;
    config.uart_irq = 5u;
    config.uart_tx_context = engine.get();
    config.uart_tx = capture_uart_output;
    config.guest_io_context = engine.get();
    config.guest_write = capture_guest_output;

    if (!ddvm_machine_init(&engine->machine, &config, kRamBase)) {
        release_usb_callback(env, engine.get());
        return env->NewStringUTF("DDVM machine initialization failed");
    }
    engine->initialized = true;
    if (usb_activity && !engine->machine.filesystem_mounted) {
        release_usb_callback(env, engine.get());
        return env->NewStringUTF("USB storage was read, but no supported ext2 filesystem could be mounted");
    }
    ddvm_machine_stop(&engine->machine);

    std::vector<uint8_t> image(static_cast<size_t>(length));
    env->GetByteArrayRegion(image_array, 0, length,
                            reinterpret_cast<jbyte *>(image.data()));
    if (env->ExceptionCheck()) return nullptr;
    const bool loaded = bin_image
        ? ddvm_machine_load_bin32(&engine->machine, image.data(), image.size())
        : ddvm_machine_load_elf32(&engine->machine, image.data(), image.size());
    if (!loaded) {
        release_usb_callback(env, engine.get());
        return env->NewStringUTF(bin_image
            ? "DDVM rejected the flat ARM32 BIN image or its load range"
            : "DDVM rejected the ELF32 image or its load segments");
    }
    if (!ddvm_machine_start(&engine->machine)) {
        release_usb_callback(env, engine.get());
        return env->NewStringUTF("DDVM could not start the loaded guest");
    }

    engine->output.append(bin_image
        ? "DDVM initialized · ARM32 BIN primary payload loaded\n"
        : "DDVM initialized · ARM32 ELF guest loaded\n");
    g_engine = std::move(engine);
    return env->NewStringUTF("");
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_droiddiag_app_MainActivity_nativeCreate(JNIEnv *env, jobject,
                                                  jbyteArray elf_array,
                                                  jbyteArray disk_array) {
    return create_engine(env, elf_array, disk_array, false, nullptr, 0);
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_droiddiag_app_MainActivity_nativeCreateBin(JNIEnv *env, jobject,
                                                     jbyteArray bin_array,
                                                     jbyteArray disk_array) {
    return create_engine(env, bin_array, disk_array, true, nullptr, 0);
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_droiddiag_app_MainActivity_nativeCreateUsb(JNIEnv *env, jobject activity,
                                                     jbyteArray elf_array,
                                                     jlong sector_count) {
    return create_engine(env, elf_array, nullptr, false, activity, sector_count);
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
    } else if (!ddvm_mbr_find_linux_partition(&disk, &first_sector, &partition_sectors) ||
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
    uint64_t steps = 0u;
    while (g_engine->machine.running && steps < limit) {
        if (!ddvm_machine_step(&g_engine->machine)) break;
        ++steps;
    }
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
    return g_engine && g_engine->initialized &&
           ddvm_machine_start(&g_engine->machine) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL
Java_org_droiddiag_app_MainActivity_nativeStop(JNIEnv *, jobject) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_engine && g_engine->initialized)
        ddvm_machine_stop(&g_engine->machine);
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_droiddiag_app_MainActivity_nativeReset(JNIEnv *, jobject) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_engine || !g_engine->initialized) return JNI_FALSE;
    g_engine->output.clear();
    return ddvm_machine_start(&g_engine->machine) ? JNI_TRUE : JNI_FALSE;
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
    for (jsize i = 0; i < length; ++i) {
        uint64_t wait_steps = 0u;
        while (g_engine->machine.uart.rx_ready &&
               g_engine->machine.running && wait_steps < 100000u) {
            if (!ddvm_machine_step(&g_engine->machine)) break;
            ++wait_steps;
        }
        if (g_engine->machine.uart.rx_ready || !g_engine->machine.running ||
            !ddvm_machine_uart_receive(
                &g_engine->machine, static_cast<uint8_t>(input[static_cast<size_t>(i)])))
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
        " MiB · " + std::to_string(sectors) + " sectors · " + filesystem +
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
