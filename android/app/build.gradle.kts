import org.gradle.process.ExecOperations
import javax.inject.Inject

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.plugin.compose")
}

val receiverNdk = "29.0.14206865"
val receiverAbis = listOf("arm64-v8a", "x86_64")

android {
    namespace = "ca.saboor.uiplay"
    ndkVersion = receiverNdk
    compileSdk {
        version = release(37) { minorApiLevel = 2 }
    }

    defaultConfig {
        applicationId = "ca.saboor.uiplay"
        minSdk = 28
        targetSdk = 37
        versionCode = 1
        versionName = "0.1.0"
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
        ndk.abiFilters.addAll(receiverAbis)
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    buildFeatures.compose = true
    packaging.jniLibs.useLegacyPackaging = false
}

// Generate Kotlin from the same library that ships in the APK. Both app
// variants use optimized native audio code, including on 16 KiB page devices.
abstract class BuildReceiver : DefaultTask() {
    @get:Inject abstract val exec: ExecOperations
    @get:InputFiles @get:PathSensitive(PathSensitivity.RELATIVE)
    abstract val rustInputs: ConfigurableFileCollection
    @get:Internal abstract val core: DirectoryProperty
    @get:Input abstract val ndkHome: Property<String>
    @get:Input abstract val rustVersion: Property<String>
    @get:Input abstract val abis: ListProperty<String>
    @get:OutputDirectory abstract val kotlin: DirectoryProperty
    @get:OutputDirectory abstract val jni: DirectoryProperty

    @TaskAction
    fun build() {
        val targets = abis.get().flatMap { listOf("-t", it) }
        val nativeOutput = jni.get().asFile
        val kotlinOutput = kotlin.get().asFile
        nativeOutput.deleteRecursively()
        kotlinOutput.deleteRecursively()
        exec.exec {
            workingDir(core)
            environment("ANDROID_NDK_HOME", ndkHome.get())
            commandLine(
                listOf("cargo", "ndk", "-o", nativeOutput.absolutePath) + targets +
                    listOf("--platform", "28", "rustc", "--locked", "--release", "--lib",
                        "--crate-type", "cdylib", "--", "-C", "link-arg=-Wl,-z,max-page-size=16384"),
            )
        }
        exec.exec {
            workingDir(core)
            commandLine(
                "cargo", "run", "--locked", "--features", "bindgen-cli", "--bin", "uniffi-bindgen",
                "--", "generate", "--library", nativeOutput.resolve("${abis.get().first()}/libuiplay_core.so"),
                "--language", "kotlin", "--out-dir", kotlinOutput, "--no-format",
            )
        }
    }
}

androidComponents {
    val workspace = rootProject.layout.projectDirectory.dir("..")
    val ndk = sdkComponents.sdkDirectory.map { it.dir("ndk/$receiverNdk") }
    val bindings = tasks.register<BuildReceiver>("buildReceiver") {
        core.set(workspace.dir("core"))
        ndkHome.set(ndk.map { it.asFile.absolutePath })
        abis.set(receiverAbis)
        rustInputs.from(
            workspace.file("Cargo.toml"), workspace.file("Cargo.lock"),
            workspace.file("core/Cargo.toml"), workspace.file("core/uniffi.toml"),
            workspace.dir("core/src"), ndk.map { it.file("source.properties") },
        )
        rustVersion.set(providers.exec {
            workingDir(workspace)
            commandLine("rustc", "-vV")
        }.standardOutput.asText)
        kotlin.set(layout.buildDirectory.dir("generated/receiver/kotlin"))
        jni.set(layout.buildDirectory.dir("generated/receiver/jniLibs"))
    }
    onVariants { variant ->
        variant.sources.kotlin?.addGeneratedSourceDirectory(bindings, BuildReceiver::kotlin)
        variant.sources.jniLibs?.addGeneratedSourceDirectory(bindings, BuildReceiver::jni)
    }
}

dependencies {
    implementation("net.java.dev.jna:jna:5.19.1@aar")
    implementation("androidx.core:core-ktx:1.20.0")
    implementation("androidx.activity:activity-compose:1.13.1")
    implementation("androidx.lifecycle:lifecycle-runtime-compose:2.11.1")
    implementation("org.jetbrains.kotlinx:kotlinx-coroutines-android:1.11.0")
    implementation(platform("androidx.compose:compose-bom:2026.12.00"))
    implementation("androidx.compose.material3:material3:1.5.0")
    testImplementation("junit:junit:4.13.2")
    androidTestImplementation("androidx.test.ext:junit:1.3.0")
    androidTestImplementation("androidx.test:runner:1.7.0")
}
