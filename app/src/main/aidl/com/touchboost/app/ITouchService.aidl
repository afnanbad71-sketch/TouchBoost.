
package com.touchboost.app;

interface ITouchService {
    void destroy() = 16777114;

    String init(String libDir) = 1;
    String probe(boolean testGrab) = 2;
    String start(String devicePath, int scale1000, int autoStopSec) = 3;

    void stop() = 4;
    void setScale(int scale1000) = 5;
    boolean isRunning() = 6;
}
