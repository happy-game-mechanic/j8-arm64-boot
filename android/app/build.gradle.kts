plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

val ddvmPayloadAssets = layout.buildDirectory.dir("generated/ddvmPayloadAssets")
val prepareDroidDiagPayloadAssets = tasks.register("prepareDroidDiagPayloadAssets") {
    val outputDirectory = ddvmPayloadAssets
    outputs.dir(outputDirectory)

    doLast {
        val ddvmDirectory = rootProject.projectDir.parentFile.resolve("ddvm")
        exec {
            workingDir(ddvmDirectory)
            commandLine("make", "raw-bin", "firmware-kernel.elf")
        }

        val output = outputDirectory.get().asFile
        output.mkdirs()
        copy {
            from(ddvmDirectory.resolve("build/DroidDiag.bin"))
            into(output)
        }
        copy {
            from(ddvmDirectory.resolve("firmware-kernel.elf"))
            into(output)
            rename { "kernel.elf" }
        }

        val maxDirectBlockPayload = 12L * 4096L
        listOf("DroidDiag.bin", "kernel.elf").forEach { name ->
            val payload = output.resolve(name)
            check(payload.isFile && payload.length() > 0L) {
                "Required DDVM payload is missing or empty: $name"
            }
            check(payload.length() <= maxDirectBlockPayload) {
                "$name is ${payload.length()} bytes; ext2 direct-block installer limit is $maxDirectBlockPayload bytes"
            }
        }
    }
}

android {
    namespace = "org.droiddiag.app"
    compileSdk = 35
    defaultConfig {
        applicationId = "org.droiddiag.app"
        minSdk = 29
        targetSdk = 29
        versionCode = 1
        versionName = "0.1.0"
        ndk { abiFilters += listOf("armeabi-v7a") }
        externalNativeBuild { cmake { cppFlags += listOf("-std=c++17", "-Wall", "-Wextra", "-Werror") } }
    }
    sourceSets.getByName("main").assets.srcDir(ddvmPayloadAssets)
    externalNativeBuild { cmake { path = file("src/main/cpp/CMakeLists.txt"); version = "3.22.1" } }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions { jvmTarget = "17" }
    buildTypes {
        debug { applicationIdSuffix = ".debug"; versionNameSuffix = "-debug" }
        release { isMinifyEnabled = false }
    }
}

tasks.configureEach {
    if (name.startsWith("merge") && name.endsWith("Assets")) {
        dependsOn(prepareDroidDiagPayloadAssets)
    }
}


dependencies {
    testImplementation("junit:junit:4.13.2")
}
