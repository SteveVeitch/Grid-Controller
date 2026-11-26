// Vendored from JUCE 9.0.6 — modules/juce_core/native/javacore/init/com/rmsl/juce/Java.java
//
// Vendored, not referenced from the FetchContent tree, because AGP must resolve
// Java source dirs at Gradle configure time while the CMake fetch of JUCE lands
// during its own configure phase (the Projucer's Android export does the same:
// it copies these files into every generated project). This is the platform
// glue of the pinned JUCE 9.0.6, not forked core build logic — the C++ core is
// still consumed from the single FetchContent source.

package com.rmsl.juce;

import android.content.Context;

public class Java
{
    static
    {
        System.loadLibrary ("juce_jni");
    }

    public native static void initialiseJUCE (Context appContext);
}
