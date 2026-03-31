import 'package:flutter/foundation.dart';
import 'package:flutter/gestures.dart';
import 'package:flutter/material.dart';
import 'package:flutter/rendering.dart';
import 'package:flutter/services.dart';

class RtspPlayerView extends StatelessWidget {
  const RtspPlayerView({
    super.key,
    required this.rtspUrls,
    this.unsupportedMessage = '当前仅支持 Android 原生 RTSP 播放',
  });

  static const String viewType =
      'com.sarmay.rtsp_ffmpeg_player/rtsp_player_view';

  final List<String> rtspUrls;
  final String unsupportedMessage;

  @override
  Widget build(BuildContext context) {
    final normalizedUrls = rtspUrls
        .map((url) => url.trim())
        .where((url) => url.isNotEmpty)
        .toList(growable: false);

    if (defaultTargetPlatform != TargetPlatform.android) {
      return _UnsupportedRtspView(message: unsupportedMessage);
    }

    return PlatformViewLink(
      viewType: viewType,
      surfaceFactory: (context, controller) {
        return AndroidViewSurface(
          controller: controller as AndroidViewController,
          gestureRecognizers: const <Factory<OneSequenceGestureRecognizer>>{},
          hitTestBehavior: PlatformViewHitTestBehavior.opaque,
        );
      },
      onCreatePlatformView: (params) {
        final controller = PlatformViewsService.initSurfaceAndroidView(
          id: params.id,
          viewType: viewType,
          layoutDirection: TextDirection.ltr,
          creationParams: {'rtspUrls': normalizedUrls},
          creationParamsCodec: const StandardMessageCodec(),
          onFocus: () => params.onFocusChanged(true),
        );
        controller.addOnPlatformViewCreatedListener(
          params.onPlatformViewCreated,
        );
        controller.create();
        return controller;
      },
    );
  }
}

class _UnsupportedRtspView extends StatelessWidget {
  const _UnsupportedRtspView({required this.message});

  final String message;

  @override
  Widget build(BuildContext context) {
    return ColoredBox(
      color: Colors.black,
      child: Center(
        child: Text(
          message,
          style: const TextStyle(
            color: Colors.white,
            fontWeight: FontWeight.w600,
          ),
          textAlign: TextAlign.center,
        ),
      ),
    );
  }
}
