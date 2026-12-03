package com.touchboost.app

import android.os.Process
import java.io.File
import kotlin.system.exitProcess

/**
 * Runs in a separate process with shell privileges (started by Shizuku).
 * Must have a public no-argument constructor.
 */
class TouchService : ITouchService.Stub() {

    @Volatile private var loaded = false
    @Volatile private var running = false
    @Volatile private var runId = 0

    override fun destroy() {
        try {
            Native.requestStop()
        } catch (e: Throwable) {
        }
        Thread {
            try {
                Thread.sleep(1300)
            } catch (e: InterruptedException) {
            }
            exitProcess(0)
        }.start()
    }

    override fun init(libDir: String): String {
        val uid = Process.myUid()
        if (loaded) return "ok (already loaded) uid=$uid"
        var firstError = ""
        try {
            System.load("$libDir/libtouchboost.so")
            loaded = true
            return "ok uid=$uid"
        } catch (t: Throwable) {
            firstError = t.toString()
        }
        return try {
            val src = File(libDir, "libtouchboost.so")
            val dst = File("/data/local/tmp/libtouchboost_v1.so")
            src.copyTo(dst, overwrite = true)
            dst.setReadable(true, false)
            dst.setExecutable(true, false)
            System.load(dst.path)
            loaded = true
            "ok (loaded from /data/local/tmp) uid=$uid"
        } catch (t: Throwable) {
            "ERROR: $firstError | fallback: $t"
        }
    }

    override fun probe(testGrab: Boolean): String {
        if (!loaded) return "error|engine not loaded\n"
        return Native.probe(testGrab)
    }

    @Synchronized
    override fun start(devicePath: String, scale1000: Int, autoStopSec: Int): String {
        if (!loaded) return "engine not loaded"
        if (running) return "already running"
        val err = Native.setup(devicePath, scale1000)
        if (err.isNotEmpty()) return err
        running = true
        val id = ++runId
        Thread {
            try {
                Native.loop()
            } finally {
                Native.teardown()
                running = false
            }
        }.start()
        if (autoStopSec > 0) {
            Thread {
                try {
                    Thread.sleep(autoStopSec * 1000L)
                } catch (e: InterruptedException) {
                }
                if (running && runId == id) Native.requestStop()
            }.start()
        }
        return ""
    }

    override fun stop() {
        if (loaded) Native.requestStop()
    }

    override fun setScale(scale1000: Int) {
        if (loaded) Native.setScale(scale1000)
    }

    override fun isRunning(): Boolean = running
}
