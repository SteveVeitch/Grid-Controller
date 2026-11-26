// Working pair: AGP 8.13.2 / Gradle 9.5.1 (JUCE 9.0.6's own Android pairing).
// The spine stack table's "Gradle 8.13" cannot run on the Android Studio JBR
// (OpenJDK 25); the wrapper pinned 9.5.1 per the story's pre-authorized
// Gradle-fallback note.
plugins {
    id("com.android.application") version "8.13.2" apply false
}
