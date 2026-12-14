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
};

std::mutex g_mutex;
std::unique_ptr<Engine> g_engine;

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
                               jbyteArray disk_array, bool bin_image) {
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

    if (!ddvm_machine_init(&engine->machine, &config, kRamBase))
        return env->NewStringUTF("DDVM machine initialization failed");
    engine->initialized = true;
    ddvm_machine_stop(&engine->machine);

    std::vector<uint8_t> image(static_cast<size_t>(length));
    env->GetByteArrayRegion(image_array, 0, length,
                            reinterpret_cast<jbyte *>(image.data()));
    if (env->ExceptionCheck()) return nullptr;
    const bool loaded = bin_image
        ? ddvm_machine_load_bin32(&engine->machine, image.data(), image.size())
        : ddvm_machine_load_elf32(&engine->machine, image.data(), image.size());
    if (!loaded)
        return env->NewStringUTF(bin_image
            ? "DDVM rejected the flat ARM32 BIN image or its load range"
            : "DDVM rejected the ELF32 image or its load segments");
    if (!ddvm_machine_start(&engine->machine))
        return env->NewStringUTF("DDVM could not start the loaded guest");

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
    return create_engine(env, elf_array, disk_array, false);
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_droiddiag_app_MainActivity_nativeCreateBin(JNIEnv *env, jobject,
                                                     jbyteArray bin_array,
                                                     jbyteArray disk_array) {
    return create_engine(env, bin_array, disk_array, true);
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
    const auto bytes = g_engine->machine.block_device.storage_size;
    const std::string filesystem = g_engine->machine.filesystem_mounted
        ? "ext2 mounted" : "no supported ext2 filesystem detected";
    return java_string(env, "Storage: " + std::to_string(bytes / (1024u * 1024u)) +
        " MiB · " + std::to_string(sectors) + " sectors · " + filesystem +
        " · volatile copy");
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_droiddiag_app_MainActivity_nativeStatus(JNIEnv *env, jobject) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_engine || !g_engine->initialized)
        return env->NewStringUTF("DDVM is not initialized");
    return java_string(env, stop_reason_text(g_engine->machine));
}

extern "C" JNIEXPORT void JNICALL
Java_org_droiddiag_app_MainActivity_nativeDestroy(JNIEnv *, jobject) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_engine && g_engine->initialized)
        ddvm_machine_stop(&g_engine->machine);
    g_engine.reset();
}
