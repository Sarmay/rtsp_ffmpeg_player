import 'package:flutter/material.dart';
import 'package:rtsp_ffmpeg_player/rtsp_ffmpeg_player.dart';

void main() {
  runApp(const MyApp());
}

class MyApp extends StatefulWidget {
  const MyApp({super.key});

  @override
  State<MyApp> createState() => _MyAppState();
}

class _MyAppState extends State<MyApp> {
  @override
  Widget build(BuildContext context) {
    return MaterialApp(
      home: Scaffold(
        appBar: AppBar(
          title: const Text('RTSP Player Example'),
        ),
        body: Padding(
          padding: EdgeInsets.all(16),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              Text('将示例 RTSP 地址替换成可访问的视频流后运行。'),
              SizedBox(height: 12),
              Expanded(
                child: AspectRatio(
                  aspectRatio: 16 / 9,
                  child: RtspPlayerView(
                    rtspUrls: <String>['rtsp://192.168.1.10/live'],
                  ),
                ),
              ),
            ],
          ),
        ),
      ),
    );
  }
}
