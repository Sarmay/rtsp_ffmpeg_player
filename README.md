# rtsp_ffmpeg_player

Lightweight Android RTSP player plugin built with FFmpeg and PlatformView for surveillance streams.

## Features

- Android only
- RTSP video playback only
- No audio, controllers, or extra playback UI
- Ships with prebuilt FFmpeg shared libraries for `armeabi-v7a` and `arm64-v8a`

## Usage

```dart
import 'package:rtsp_ffmpeg_player/rtsp_ffmpeg_player.dart';

AspectRatio(
  aspectRatio: 16 / 9,
  child: RtspPlayerView(
    rtspUrls: ['rtsp://192.168.1.10/live'],
  ),
)
```

## Android Package Name

The Android native package name is `com.sarmay.rtspffmpegplayer`.

## Rebuild FFmpeg

The build script compiles FFmpeg from `/tmp/ffmpeg-8.1-src` by default and outputs only `armeabi-v7a` and `arm64-v8a`:

```bash
./scripts/build_ffmpeg_android.sh
```

To also build `x86_64`:

```bash
INCLUDE_X86_64=1 ./scripts/build_ffmpeg_android.sh
```
