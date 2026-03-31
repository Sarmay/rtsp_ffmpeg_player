package com.sarmay.rtspffmpegplayer

import android.content.Context
import androidx.lifecycle.LifecycleOwner
import io.flutter.plugin.platform.PlatformView
import io.flutter.plugin.platform.PlatformViewFactory
import io.flutter.plugin.common.StandardMessageCodec

class RtspPlayerViewFactory(
    private val lifecycleOwnerProvider: () -> LifecycleOwner?
) : PlatformViewFactory(StandardMessageCodec.INSTANCE) {
    override fun create(context: Context, viewId: Int, args: Any?): PlatformView {
        @Suppress("UNCHECKED_CAST")
        val creationParams = args as? Map<String, Any?>
        return RtspPlayerPlatformView(
            context = context,
            viewId = viewId,
            lifecycleOwner = lifecycleOwnerProvider(),
            creationParams = creationParams
        )
    }
}
