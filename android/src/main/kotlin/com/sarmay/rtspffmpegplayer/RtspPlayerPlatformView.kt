package com.sarmay.rtspffmpegplayer

import android.content.Context
import android.graphics.Color
import android.graphics.SurfaceTexture
import android.os.Looper
import android.util.Log
import android.view.Gravity
import android.view.Surface
import android.view.TextureView
import android.view.View
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.ProgressBar
import android.widget.TextView
import androidx.lifecycle.DefaultLifecycleObserver
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleOwner
import io.flutter.plugin.platform.PlatformView

class RtspPlayerPlatformView(
    context: Context,
    private val viewId: Int,
    private val lifecycleOwner: LifecycleOwner?,
    creationParams: Map<String, Any?>?
) : PlatformView,
    DefaultLifecycleObserver,
    TextureView.SurfaceTextureListener,
    NativeRtspPlayer.Listener {
    private val rtspUrls = parseRtspUrls(creationParams)
    private val rootView = FrameLayout(context)
    private val textureView = TextureView(context)
    private val loadingView = LinearLayout(context)
    private val loadingTextView = TextView(context)
    private val errorView = TextView(context)
    private val player = NativeRtspPlayer(this)
    private val hideLoadingRunnable = Runnable {
        if (!isReleased && !hasPlaybackError && hasRenderedFirstFrame) {
            hideStatusViews()
        }
    }

    private var currentUrlIndex = 0
    private var shouldResumePlayback = true
    private var hasPlaybackError = false
    private var hasRenderedFirstFrame = false
    private var isReleased = false
    private var surface: Surface? = null
    private var suppressNextOnResume = false

    init {
        configureViews(context)
        Log.i(TAG, "[$viewId] init rtspUrls=${rtspUrls.size}")

        if (rtspUrls.isEmpty()) {
            showError("未配置 RTSP 地址")
        } else {
            playUrlAt(0)
        }

        suppressNextOnResume =
            lifecycleOwner?.lifecycle?.currentState?.isAtLeast(Lifecycle.State.RESUMED) == true
        lifecycleOwner?.lifecycle?.addObserver(this)
    }

    override fun getView(): View = rootView

    override fun dispose() {
        if (isReleased) {
            return
        }
        isReleased = true
        Log.i(TAG, "[$viewId] dispose")
        lifecycleOwner?.lifecycle?.removeObserver(this)
        rootView.removeCallbacks(hideLoadingRunnable)
        player.release()
        releaseSurface()
    }

    override fun onPause(owner: LifecycleOwner) {
        Log.i(TAG, "[$viewId] onPause")
        shouldResumePlayback = !hasPlaybackError && rtspUrls.isNotEmpty()
        player.stop()
    }

    override fun onResume(owner: LifecycleOwner) {
        Log.i(TAG, "[$viewId] onResume")
        if (suppressNextOnResume) {
            suppressNextOnResume = false
            return
        }

        if (!shouldResumePlayback || hasPlaybackError || rtspUrls.isEmpty()) {
            return
        }

        playUrlAt(currentUrlIndex.coerceIn(0, rtspUrls.lastIndex))
    }

    override fun onDestroy(owner: LifecycleOwner) {
        Log.i(TAG, "[$viewId] onDestroy")
        dispose()
    }

    override fun onSurfaceTextureAvailable(surfaceTexture: SurfaceTexture, width: Int, height: Int) {
        Log.i(TAG, "[$viewId] surface available ${width}x$height")
        attachSurface(surfaceTexture)
    }

    override fun onSurfaceTextureSizeChanged(surfaceTexture: SurfaceTexture, width: Int, height: Int) = Unit

    override fun onSurfaceTextureUpdated(surfaceTexture: SurfaceTexture) = Unit

    override fun onSurfaceTextureDestroyed(surfaceTexture: SurfaceTexture): Boolean {
        Log.i(TAG, "[$viewId] surface destroyed")
        player.setSurface(null)
        releaseSurface()
        return true
    }

    override fun onOpening() {
        if (isReleased) {
            return
        }
        showLoading()
    }

    override fun onFirstFrameRendered() {
        if (isReleased || hasRenderedFirstFrame) {
            return
        }

        hasRenderedFirstFrame = true
        scheduleHideLoading()
    }

    override fun onPlaybackEnded() {
        if (isReleased || hasPlaybackError) {
            return
        }

        if (!playNextUrl()) {
            showError(buildPlaybackErrorMessage())
        }
    }

    override fun onPlaybackError(message: String) {
        if (isReleased) {
            return
        }

        Log.w(TAG, "RTSP playback failed: $message")
        hasRenderedFirstFrame = false
        if (!playNextUrl()) {
            showError(buildPlaybackErrorMessage())
        }
    }

    private fun configureViews(context: Context) {
        rootView.setBackgroundColor(Color.BLACK)
        rootView.layoutParams = FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.MATCH_PARENT,
            FrameLayout.LayoutParams.MATCH_PARENT
        )

        textureView.layoutParams = FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.MATCH_PARENT,
            FrameLayout.LayoutParams.MATCH_PARENT
        )
        textureView.surfaceTextureListener = this
        textureView.isOpaque = true

        loadingView.layoutParams = FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.MATCH_PARENT,
            FrameLayout.LayoutParams.MATCH_PARENT
        )
        loadingView.orientation = LinearLayout.VERTICAL
        loadingView.gravity = Gravity.CENTER
        loadingView.setBackgroundColor(Color.BLACK)

        val loadingIndicator = ProgressBar(context).apply {
            isIndeterminate = true
        }
        loadingTextView.apply {
            setTextColor(Color.WHITE)
            textSize = 16f
            text = "视频加载中..."
            gravity = Gravity.CENTER
            setPadding(0, dp(12), 0, 0)
        }
        loadingView.addView(loadingIndicator)
        loadingView.addView(loadingTextView)

        errorView.layoutParams = FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.MATCH_PARENT,
            FrameLayout.LayoutParams.MATCH_PARENT
        )
        errorView.gravity = Gravity.CENTER
        errorView.setBackgroundColor(Color.BLACK)
        errorView.setTextColor(Color.WHITE)
        errorView.textSize = 16f
        errorView.text = "视频播放失败，点击重试"
        errorView.visibility = View.GONE
        errorView.setOnClickListener {
            retryPlayback()
        }

        rootView.addView(textureView)
        rootView.addView(loadingView)
        rootView.addView(errorView)
    }

    private fun attachSurface(surfaceTexture: SurfaceTexture) {
        releaseSurface()
        surface = Surface(surfaceTexture).also { createdSurface ->
            player.setSurface(createdSurface)
        }
    }

    private fun releaseSurface() {
        surface?.release()
        surface = null
    }

    private fun retryPlayback() {
        if (rtspUrls.isEmpty()) {
            showError("未配置 RTSP 地址")
            return
        }

        playUrlAt(0)
    }

    private fun playNextUrl(): Boolean {
        val nextIndex = currentUrlIndex + 1
        if (nextIndex >= rtspUrls.size) {
            return false
        }

        playUrlAt(nextIndex)
        return true
    }

    private fun playUrlAt(index: Int) {
        if (index !in rtspUrls.indices) {
            showError("未配置 RTSP 地址")
            return
        }

        Log.i(TAG, "[$viewId] play urlIndex=$index")
        currentUrlIndex = index
        hasPlaybackError = false
        hasRenderedFirstFrame = false
        shouldResumePlayback = true
        showLoading()
        player.play(rtspUrls[index])
    }

    private fun buildPlaybackErrorMessage(): String {
        return "视频播放失败，点击重试"
    }

    private fun showLoading(message: String = "视频加载中...") {
        hasPlaybackError = false
        runOnUiThread {
            rootView.removeCallbacks(hideLoadingRunnable)
            loadingTextView.text = message
            loadingView.visibility = View.VISIBLE
            errorView.visibility = View.GONE
        }
    }

    private fun showError(message: String) {
        hasPlaybackError = true
        runOnUiThread {
            rootView.removeCallbacks(hideLoadingRunnable)
            errorView.text = message
            errorView.visibility = View.VISIBLE
            loadingView.visibility = View.GONE
        }
    }

    private fun hideStatusViews() {
        hasPlaybackError = false
        runOnUiThread {
            rootView.removeCallbacks(hideLoadingRunnable)
            errorView.visibility = View.GONE
            loadingView.visibility = View.GONE
        }
    }

    private fun scheduleHideLoading() {
        runOnUiThread {
            rootView.removeCallbacks(hideLoadingRunnable)
            rootView.postDelayed(hideLoadingRunnable, 200)
        }
    }

    private fun parseRtspUrls(creationParams: Map<String, Any?>?): List<String> {
        val urls = mutableListOf<String>()
        val seen = mutableSetOf<String>()

        fun appendUrl(value: String?) {
            val normalized = value?.trim().orEmpty()
            if (normalized.isBlank() || !normalized.startsWith("rtsp://", ignoreCase = true)) {
                return
            }

            val dedupeKey = normalized.lowercase()
            if (seen.add(dedupeKey)) {
                urls.add(normalized)
            }
        }

        val rawUrls = creationParams?.get("rtspUrls")
        if (rawUrls is List<*>) {
            rawUrls.forEach { appendUrl(it as? String) }
        }

        appendUrl(creationParams?.get("rtspUrl") as? String)
        return urls
    }

    private fun runOnUiThread(action: () -> Unit) {
        if (Looper.myLooper() == Looper.getMainLooper()) {
            action()
        } else {
            rootView.post(action)
        }
    }

    private fun dp(value: Int): Int {
        return (value * rootView.resources.displayMetrics.density).toInt()
    }

    private companion object {
        private const val TAG = "RtspPlayerView"
    }
}
