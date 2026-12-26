// Story 2 — the Android app module. App id and label are chosen once here
// (changing them later forces uninstall+reinstall — app-scoped data loss).
// Signing uses the dedicated keystore committed to this private repo so APK
// updates never lose app-scoped data to a key change (owner decision, 2026-11-26).
plugins {
    id("com.android.application")
}

// Story 41 (Epic 3 P1): the host-spike card behind -Pgc.hostSpike=true (OFF
// in the default build). The CMake option is always passed explicitly so a
// stale spike configure can never leak into a default build.
val hostSpike = (project.findProperty("gc.hostSpike") as? String)?.toBoolean() ?: false

android {
    namespace = "uk.steveveitch.gridcontroller"
    compileSdk = 37
    ndkVersion = "30.0.16248370" // the spine's "NDK r30 (LTS)" pin - not the pre-existing r27.2

    buildFeatures {
        buildConfig = true
    }

    defaultConfig {
        applicationId = "uk.steveveitch.gridcontroller"
        minSdk = 36      // device baseline: Android 17 (API 37) device, minSdk 36 confirmed by the spine
        targetSdk = 37
        versionCode = 3      // v1.0.1 (2026-12-21): 3 so it upgrades over the 1.0.0 build (code 2)
        versionName = "1.0.1"
        buildConfigField("boolean", "HOST_SPIKE", if (hostSpike) "true" else "false")

        // The Fold7 is the only acceptance target (no emulator acceptance).
        ndk {
            abiFilters.add("arm64-v8a")
        }

        externalNativeBuild {
            cmake {
                arguments(
                    // JUCE's own Android export arguments (AudioPerformanceTest example).
                    "-DANDROID_STL=c++_static",
                    "-DANDROID_CPP_FEATURES=exceptions rtti",
                    "-DGC_HOST_SPIKE=" + (if (hostSpike) "ON" else "OFF")
                )
            }
        }
    }

    externalNativeBuild {
        cmake {
            // The Android entry point (AD-14): consumes the same core/ sources
            // through the same core target definition — no forked core build logic.
            path = file("../CMakeLists.txt")
            version = "3.31.6"
        }
    }

    signingConfigs {
        create("gridcontroller") {
            storeFile = file("../keystore/grid-controller.jks")
            storePassword = "grid-controller"
            keyAlias = "grid-controller"
            keyPassword = "grid-controller"
            storeType = "jks"
        }
    }

    buildTypes {
        debug {
            signingConfig = signingConfigs.getByName("gridcontroller")
        }
        release {
            signingConfig = signingConfigs.getByName("gridcontroller")
            isMinifyEnabled = false
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}
