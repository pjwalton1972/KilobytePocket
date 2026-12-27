// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Link in an Android app. The program itself has to be made first: packaging/android.sh.
plugins { id("com.android.application") }

android {
    namespace = "uk.kilobyte.pocket.link"
    compileSdk = 36
    defaultConfig {
        applicationId = "uk.kilobyte.pocket.link"
        minSdk = 28
        targetSdk = 36
        versionCode = (System.getenv("GITHUB_RUN_NUMBER") ?: "1").toInt()
        versionName = System.getenv("VERSION") ?: "0.1.0"
        ndk { abiFilters += listOf("arm64-v8a", "armeabi-v7a", "x86_64") }
    }
    // The same development key as Kilobyte Pocket's: not for the stores.
    signingConfigs {
        create("dev") {
            storeFile = rootProject.file("keystore/pocket-dev.jks")
            storePassword = "pocketdev"
            keyAlias = "pocket"
            keyPassword = "pocketdev"
        }
    }
    buildTypes {
        getByName("release") {
            isMinifyEnabled = false
            signingConfig = signingConfigs.getByName("dev")
        }
    }
    sourceSets.getByName("main").java.srcDir("usbserial/java")
    // It's a program and not a library, so it has to be a file of its own.
    packaging { jniLibs { useLegacyPackaging = true; keepDebugSymbols += "**/libpocketlink.so" } }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    lint { checkReleaseBuilds = false }
}
dependencies {
    implementation("androidx.webkit:webkit:1.12.1")
    implementation("androidx.annotation:annotation:1.9.1")
}
