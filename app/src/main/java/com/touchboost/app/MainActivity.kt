package com.touchboost.app

import android.app.Activity
import android.content.ComponentName
import android.content.ServiceConnection
import android.content.pm.PackageManager
import android.graphics.Typeface
import android.os.Bundle
import android.os.IBinder
import android.view.ViewGroup
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.SeekBar
import android.widget.TextView
import rikka.shizuku.Shizuku

private const val SERVICE_VERSION = 1
private const val REQUEST_CODE = 100

class MainActivity : Activity() {

    private var svc: ITouchService? = null
    private var nativeReady = false

    private lateinit var tvStatus: TextView
    private lateinit var tvSens: TextView
    private lateinit var tvLog: TextView
    private lateinit var seek: SeekBar

    private val prefs by lazy { getSharedPreferences("tb", MODE_PRIVATE) }

    private val binderReceived = Shizuku.OnBinderReceivedListener {
        runOnUiThread { connect() }
    }
    private val binderDead = Shizuku.OnBinderDeadListener {
        svc = null
        nativeReady = false
        runOnUiThread { refresh() }
    }
    private val permissionResult = Shizuku.OnRequestPermissionResultListener { _, result ->
        runOnUiThread {
            if (result == PackageManager.PERMISSION_GRANTED) bind() else log("Shizuku permission was denied.")
        }
    }

    private val conn = object : ServiceConnection {
        override fun onServiceConnected(name: ComponentName, binder: IBinder) {
            val s = ITouchService.Stub.asInterface(binder)
            svc = s
            bg {
                val r = s.init(applicationInfo.nativeLibraryDir)
                nativeReady = r.startsWith("ok")
                log("Engine: $r")
                refresh()
            }
        }

        override fun onServiceDisconnected(name: ComponentName) {
            svc = null
            nativeReady = false
            refresh()
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(16), dp(24), dp(16), dp(16))
        }

        root.addView(TextView(this).apply {
            text = "TouchBoost"
            textSize = 24f
            setTypeface(typeface, Typeface.BOLD)
        })

        tvStatus = TextView(this).apply { textSize = 15f; setPadding(0, dp(8), 0, dp(8)) }
        root.addView(tvStatus)

        root.addView(button("1. Connect to Shizuku") { connect() })
        root.addView(button("2. Run compatibility check") { runCheck() })

        tvSens = TextView(this).apply { textSize = 16f; setPadding(0, dp(16), 0, 0) }
        root.addView(tvSens)
        seek = SeekBar(this).apply {
            max = 250 // 50%..300%
            progress = prefs.getInt("sens", 130) - 50
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(sb: SeekBar, p: Int, fromUser: Boolean) {
                    updateSensLabel()
                    if (fromUser) prefs.edit().putInt("sens", p + 50).apply()
                }

                override fun onStartTrackingTouch(sb: SeekBar) {}
                override fun onStopTrackingTouch(sb: SeekBar) {
                    val s = svc ?: return
                    val v = scale1000()
                    bg { s.setScale(v) }
                }
            })
        }
        root.addView(seek)
        updateSensLabel()

        root.addView(button("Test for 20 seconds (auto-stops)") { startEngine(20) })
        root.addView(button("Start") { startEngine(0) })
        root.addView(button("Stop") { stopEngine() })

        tvLog = TextView(this).apply {
            typeface = Typeface.MONOSPACE
            textSize = 12f
            setPadding(0, dp(16), 0, 0)
            setTextIsSelectable(true)
        }
        root.addView(tvLog)

        setContentView(ScrollView(this).apply { addView(root) })

        Shizuku.addBinderReceivedListenerSticky(binderReceived)
        Shizuku.addBinderDeadListener(binderDead)
        Shizuku.addRequestPermissionResultListener(permissionResult)

        log("Steps: start Shizuku, tap 1, then 2. If the check passes, tap 'Test for 20 seconds', switch to a game and try your swipes.")
        refresh()
    }

    override fun onDestroy() {
        Shizuku.removeBinderReceivedListener(binderReceived)
        Shizuku.removeBinderDeadListener(binderDead)
        Shizuku.removeRequestPermissionResultListener(permissionResult)
        super.onDestroy()
    }

    // ---------------------------------------------------------------- Shizuku

    private fun connect() {
        try {
            if (!Shizuku.pingBinder()) {
                log("Shizuku is not running. Open the Shizuku app and start it first.")
            } else if (Shizuku.isPreV11()) {
                log("Your Shizuku is too old. Update it from the Play Store or GitHub.")
            } else if (Shizuku.checkSelfPermission() != PackageManager.PERMISSION_GRANTED) {
                if (Shizuku.shouldShowRequestPermissionRationale()) {
                    log("Permission was denied permanently. Open Shizuku > Authorized apps and allow TouchBoost.")
                } else {
                    Shizuku.requestPermission(REQUEST_CODE)
                }
            } else {
                bind()
            }
        } catch (t: Throwable) {
            log("Shizuku is not ready: ${t.message}")
        }
        refresh()
    }

    private fun bind() {
        if (svc != null) return
        try {
            val args = Shizuku.UserServiceArgs(ComponentName(packageName, TouchService::class.java.name))
                .daemon(true)
                .processNameSuffix("touch")
                .debuggable(false)
                .version(SERVICE_VERSION)
            Shizuku.bindUserService(args, conn)
        } catch (t: Throwable) {
            log("Could not start the service: $t")
        }
    }

    // ----------------------------------------------------------------- actions

    private fun runCheck() {
        val s = svc ?: return log("Connect to Shizuku first (button 1).")
        if (!nativeReady) return log("Engine is not loaded yet. Wait a moment, or see the 'Engine:' line above.")
        bg {
            val raw = s.probe(true)
            val dev = pickDevice(raw)
            val sb = StringBuilder("--- Check ---\n")
            for (line in raw.lines().filter { it.isNotBlank() }) {
                val f = line.split("|")
                sb.append(
                    when {
                        f[0] == "grab" -> "Take over touchscreen: ${f.getOrNull(1)}"
                        f[0] == "uinput" -> "Virtual touchscreen (uinput): ${f.getOrNull(1)}"
                        f[0] == "error" -> "Error: ${f.getOrNull(1)}"
                        f.size >= 7 && f[2] == "1" -> "Touch device: ${f[0]} \"${f[1]}\" ${f[5]}x${f[6]} slots=${f[4]} direct=${f[3]}"
                        else -> "Other: ${f[0]}"
                    }
                ).append('\n')
            }
            val ok = dev != null && raw.contains("grab|ok") && raw.contains("uinput|ok")
            sb.append(if (ok) "RESULT: PASS. Your phone should work." else "RESULT: FAIL. Copy this text and send it to Claude.")
            log(sb.toString())
        }
    }

    private fun startEngine(autoStop: Int) {
        val s = svc ?: return log("Connect to Shizuku first (button 1).")
        if (!nativeReady) return log("Engine is not loaded yet.")
        val v = scale1000()
        bg {
            val dev = pickDevice(s.probe(false))
            if (dev == null) {
                log("No touchscreen found. Run the check (button 2).")
                return@bg
            }
            val err = s.start(dev, v, autoStop)
            log(
                if (err.isEmpty()) "Running on $dev at ${v / 10}%" + (if (autoStop > 0) " (auto-stops in ${autoStop}s)" else "")
                else "Start failed: $err"
            )
            refresh()
        }
    }

    private fun stopEngine() {
        val s = svc ?: return log("Not connected.")
        bg {
            s.stop()
            log("Stopping...")
            Thread.sleep(1300)
            refresh()
        }
    }

    // ----------------------------------------------------------------- helpers

    /** Returns the path of the first direct-touch multitouch device in a probe() result. */
    private fun pickDevice(probe: String): String? {
        for (line in probe.lines()) {
            val f = line.split("|")
            if (f.size >= 7 && f[2] == "1" && f[3] == "1") return f[0]
        }
        for (line in probe.lines()) {
            val f = line.split("|")
            if (f.size >= 7 && f[2] == "1") return f[0]
        }
        return null
    }

    private fun scale1000(): Int = (seek.progress + 50) * 10

    private fun updateSensLabel() {
        tvSens.text = "Sensitivity: ${seek.progress + 50}%  (100% = normal)"
    }

    private fun refresh() {
        val shizuku = try {
            when {
                !Shizuku.pingBinder() -> "Shizuku: not running"
                Shizuku.isPreV11() -> "Shizuku: too old"
                Shizuku.checkSelfPermission() != PackageManager.PERMISSION_GRANTED -> "Shizuku: permission needed"
                else -> "Shizuku: ready"
            }
        } catch (t: Throwable) {
            "Shizuku: not running"
        }
        val service = when {
            svc == null -> "Service: not connected"
            nativeReady -> "Service: ready"
            else -> "Service: engine not loaded"
        }
        val s = svc
        Thread {
            val run = try {
                if (s != null && nativeReady && s.isRunning) "Boost: ON" else "Boost: off"
            } catch (t: Throwable) {
                "Boost: off"
            }
            runOnUiThread { tvStatus.text = "$shizuku\n$service\n$run" }
        }.start()
    }

    private fun log(msg: String) {
        runOnUiThread {
            val old = tvLog.text.toString()
            val joined = if (old.isEmpty()) msg else "$old\n$msg"
            tvLog.text = joined.takeLast(4000)
        }
    }

    private fun bg(f: () -> Unit) {
        Thread {
            try {
                f()
            } catch (t: Throwable) {
                log("Error: $t")
            }
        }.start()
    }

    private fun button(label: String, onClick: () -> Unit) = Button(this).apply {
        text = label
        isAllCaps = false
        layoutParams = LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT)
        setOnClickListener { onClick() }
    }

    private fun dp(v: Int) = (v * resources.displayMetrics.density).toInt()
}
