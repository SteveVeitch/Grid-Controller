// Vendored from JUCE 9.0.6 — modules/juce_core/native/javacore/app/com/rmsl/juce/JuceApp.java
//
// See Java.java for why this file is vendored rather than referenced from the
// FetchContent tree. This Application subclass must be named in the manifest so
// the JNI side captures the app context at process start.

package com.rmsl.juce;

import com.rmsl.juce.Java;

import android.app.Application;

public class JuceApp extends Application
{
    @Override
    public void onCreate()
    {
        super.onCreate();
        Java.initialiseJUCE (this);
    }
}
