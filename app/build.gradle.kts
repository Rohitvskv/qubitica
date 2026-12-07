plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.kotlin.android)
    alias(libs.plugins.kotlin.compose)
    alias(libs.plugins.ksp)
    alias(libs.plugins.hilt)
    id("com.google.gms.google-services") version "4.6.0" apply false
}


val qaRelease = providers.gradleProperty("qubiticaQaRelease").orNull == "true"
val qaMinify = providers.gradleProperty("qubiticaQaMinify").orNull == "true"
require(!qaMinify || qaRelease) { "Minification validation requires the isolated QA release." }
val qaVersion = providers.gradleProperty("qubiticaQaVersion").orNull?.toInt()
val externalKeystore = providers.environmentVariable("QUBITICA_RELEASE_KEYSTORE").orNull.takeIf { !it.isNullOrBlank() }

val cloudTest = providers.gradleProperty("qubiticaCloudTest").orNull == "true"
// Apply the configuration to the Android package registered in Firebase.
if (!qaRelease && !cloudTest) {
    apply(plugin = "com.google.gms.google-services")
}

android {
    if (qaRelease) testBuildType = "release"
    namespace = "com.kdei.qubitica"

    compileSdk = 37
    ndkVersion = "28.2.13676358"

    defaultConfig {
        val acceleration = providers.gradleProperty("qubiticaAndroidAcceleration").orNull != "false"
        buildConfigField("boolean", "NATIVE_GPU_ENABLED", acceleration.toString())
        val vulkan = providers.gradleProperty("qubiticaAndroidVulkan").orNull != "false"
        buildConfigField("boolean", "NATIVE_VULKAN_ENABLED", vulkan.toString())
        val fastVulkanPairs = vulkan && providers.gradleProperty("qubiticaVulkanFastPairs").orNull == "true"
        buildConfigField("boolean", "NATIVE_VULKAN_FAST_PAIRS", fastVulkanPairs.toString())
        applicationId = "com.kdei.qubitica"
        minSdk = 26
        targetSdk = 36

        versionCode = if (qaRelease) qaVersion ?: 2 else 2
        versionName = if (qaRelease && qaVersion == 1) "1.0-qa-baseline" else "1.0.1"

        testInstrumentationRunner =
            "androidx.test.runner.AndroidJUnitRunner"

        externalNativeBuild {
            cmake {
                cppFlags += "-std=c++17"
                arguments += "-DQUBITICA_ANDROID_ACCELERATION=" + if (acceleration) "ON" else "OFF"
                arguments += "-DQUBITICA_ANDROID_VULKAN=" + if (vulkan) "ON" else "OFF"
                arguments += "-DQUBITICA_VULKAN_FAST_PAIRS=" + if (fastVulkanPairs) "ON" else "OFF"
            }
        }
    }

    signingConfigs {
        if (externalKeystore != null && !qaRelease) {
            create("distribution") {
                storeFile = file(externalKeystore)
                storePassword = providers.environmentVariable("QUBITICA_RELEASE_STORE_PASSWORD").get()
                keyAlias = providers.environmentVariable("QUBITICA_RELEASE_KEY_ALIAS").get()
                keyPassword = providers.environmentVariable("QUBITICA_RELEASE_KEY_PASSWORD").get()
            }
        }
    }

    buildTypes {
        debug {
            if (cloudTest) applicationIdSuffix = ".cloudtest"
        }
        release {
            ndk.debugSymbolLevel = "FULL"
            isMinifyEnabled = !qaRelease || qaMinify
            if (isMinifyEnabled) {
                proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"))
                proguardFiles("qa-app-proguard.pro")
            }
            if (qaMinify) {
                testProguardFiles("qa-test-proguard.pro")
            }
            if (qaRelease) {
                applicationIdSuffix = ".candidate"
                versionNameSuffix = "-candidate"
                signingConfig = signingConfigs.getByName("debug")
            } else if (externalKeystore != null) {
                signingConfig = signingConfigs.getByName("distribution")
            }
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }

    buildFeatures {
        compose = true
        buildConfig = true
    }
}

kotlin {
    jvmToolchain(17)
}

dependencies {
    constraints {
        implementation("androidx.dynamicanimation:dynamicanimation:1.1.0")
    }
    implementation(libs.androidx.core.ktx)

    implementation(libs.androidx.activity.compose)
    implementation(libs.androidx.lifecycle.runtime.ktx)
    implementation(libs.androidx.lifecycle.runtime.compose)
    implementation(libs.androidx.lifecycle.viewmodel.compose)

    implementation(platform(libs.androidx.compose.bom))
    implementation(libs.androidx.compose.ui)
    implementation(libs.androidx.compose.ui.graphics)
    implementation(libs.androidx.compose.ui.tooling.preview)
    implementation(libs.androidx.compose.material3)

    implementation(libs.androidx.navigation.compose)

    implementation(platform("com.google.firebase:firebase-bom:34.4.0"))
    implementation("com.google.firebase:firebase-auth")
    implementation("com.google.firebase:firebase-database")
    implementation("org.jetbrains.kotlinx:kotlinx-coroutines-play-services:1.10.2")

    implementation(libs.hilt.android)
    ksp(libs.hilt.compiler)
    implementation(libs.androidx.hilt.navigation.compose)


    testImplementation(libs.junit)

    androidTestImplementation(platform(libs.androidx.compose.bom))
    androidTestImplementation(libs.androidx.junit)
    androidTestImplementation(libs.androidx.espresso.core)
    androidTestImplementation(libs.androidx.compose.ui.test.junit4)

    debugImplementation(libs.androidx.compose.ui.tooling)
    debugImplementation(libs.androidx.compose.ui.test.manifest)
}