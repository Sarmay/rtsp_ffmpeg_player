package com.sarmay.rtspffmpegplayer

import android.view.Surface

class NativeRtspPlayer(private val listener: Listener) {
    interface Listener {
        fun onOpening()
        fun onFirstFrameRendered()
        fun onPlaybackEnded()
        fun onPlaybackError(message: String)
    }

    private var nativeHandle = nativeCreate()

    fun setSurface(surface: Surface?) {
        val handle = nativeHandle
        if (handle != 0L) {
            nativeSetSurface(handle, surface)
        }
    }

    fun play(url: String) {
        val handle = nativeHandle
        if (handle != 0L) {
            nativePlay(handle, url)
        }
    }

    fun stop() {
        val handle = nativeHandle
        if (handle != 0L) {
            nativeStop(handle)
        }
    }

    fun release() {
        val handle = nativeHandle
        if (handle == 0L) {
            return
        }

        nativeRelease(handle)
        nativeHandle = 0L
    }

    @Suppress("unused")
    private fun postEvent(event: Int, message: String?) {
        when (event) {
            EVENT_OPENING -> listener.onOpening()
            EVENT_FIRST_FRAME -> listener.onFirstFrameRendered()
            EVENT_ENDED -> listener.onPlaybackEnded()
            EVENT_ERROR -> listener.onPlaybackError(message ?: "播放器错误")
        }
    }

    private external fun nativeCreate(): Long
    private external fun nativeSetSurface(handle: Long, surface: Surface?)
    private external fun nativePlay(handle: Long, url: String)
    private external fun nativeStop(handle: Long)
    private external fun nativeRelease(handle: Long)

    private companion object {
        private const val EVENT_OPENING = 1
        private const val EVENT_FIRST_FRAME = 2
        private const val EVENT_ENDED = 3
        private const val EVENT_ERROR = 4

        init {
            System.loadLibrary("avutil")
            System.loadLibrary("swscale")
            System.loadLibrary("avcodec")
            System.loadLibrary("avformat")
            System.loadLibrary("rtsp_player")
        }
    }
}
