package com.touchboost.app

/** JNI bridge to libtouchboost.so. Only ever called inside the Shizuku service process. */
object Native {
    @JvmStatic external fun probe(testGrab: Boolean): String
    @JvmStatic external fun setup(path: String, scale1000: Int): String
    @JvmStatic external fun loop()
    @JvmStatic external fun teardown()
    @JvmStatic external fun requestStop()
    @JvmStatic external fun setScale(scale1000: Int)
}
