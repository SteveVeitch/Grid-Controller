// Story 2 — Android shell (AD-14: Gradle + CMake drives the Android build).
// The root CMakeLists.txt is not the Android entry point; shells/android/CMakeLists.txt is.
pluginManagement {
    repositories {
        google()
        mavenCentral()
        gradlePluginPortal()
    }
}

dependencyResolutionManagement {
    repositoriesMode.set(RepositoriesMode.FAIL_ON_PROJECT_REPOS)
    repositories {
        google()
        mavenCentral()
    }
}

rootProject.name = "GridController"
include(":app")
