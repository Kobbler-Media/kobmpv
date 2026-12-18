plugins {
    id("com.android.library") version "9.5.1"
}

android {
    namespace = "dev.kobbler.mpv"
    compileSdk = 36
    defaultConfig {
        minSdk = 24
        consumerProguardFiles("consumer-rules.pro")
    }
    sourceSets["main"].jniLibs.directories.add(providers.gradleProperty("kobmpv.jniLibs").get())
}
