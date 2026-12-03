package com.touchboost.app;

interface ITouchService {
    // Transaction id required by Shizuku for the user-service destroy call.
    void destroy() = 16777114;

    // Loads the native engine inside the service process. Returns "ok ..." or "ERROR: ...".
    String init(String libDir);

    // Lists /dev/input devices and tests uinput access (and optionally a grab).
    String probe(boolean testGrab);

    // Starts the engine. Returns "" on success, otherwise an error message.
    String start(String devicePath, int scale1000, int autoStopSec);

    void stop();
    void setScale(int scale1000);
    boolean isRunning();
}
