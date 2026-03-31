#include <jni.h>

#include <android/log.h>
#include <android/native_window.h>
#include <android/native_window_jni.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/error.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

namespace {

constexpr char kLogTag[] = "RtspPlayerNative";
constexpr jint kEventOpening = 1;
constexpr jint kEventFirstFrame = 2;
constexpr jint kEventEnded = 3;
constexpr jint kEventError = 4;

void LogError(const std::string& message) {
    __android_log_write(ANDROID_LOG_ERROR, kLogTag, message.c_str());
}

void LogInfo(const std::string& message) {
    __android_log_write(ANDROID_LOG_INFO, kLogTag, message.c_str());
}

std::string DescribeAvError(int error_code) {
    char error_buffer[AV_ERROR_MAX_STRING_SIZE] = {0};
    av_strerror(error_code, error_buffer, sizeof(error_buffer));
    return std::string(error_buffer);
}

class RtspPlayer {
public:
    RtspPlayer(JavaVM* java_vm, JNIEnv* env, jobject java_player)
        : java_vm_(java_vm),
          java_player_(env->NewGlobalRef(java_player)) {
        jclass player_class = env->GetObjectClass(java_player);
        post_event_method_ = env->GetMethodID(player_class, "postEvent", "(ILjava/lang/String;)V");
        env->DeleteLocalRef(player_class);

        static std::once_flag ffmpeg_once;
        std::call_once(ffmpeg_once, []() {
            av_log_set_level(AV_LOG_ERROR);
            avformat_network_init();
        });
    }

    ~RtspPlayer() {
        LogInfo("native destroy");
        Stop();
        SetSurface(nullptr);

        JNIEnv* env = nullptr;
        bool attached_current_thread = false;
        if (java_vm_->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) {
            if (java_vm_->AttachCurrentThread(&env, nullptr) != JNI_OK) {
                return;
            }
            attached_current_thread = true;
        }

        if (java_player_ != nullptr) {
            env->DeleteGlobalRef(java_player_);
            java_player_ = nullptr;
        }

        if (attached_current_thread) {
            java_vm_->DetachCurrentThread();
        }
    }

    void SetSurface(ANativeWindow* window) {
        ANativeWindow* previous_window = nullptr;
        {
            std::lock_guard<std::mutex> lock(surface_mutex_);
            previous_window = window_;
            window_ = window;
        }

        if (previous_window != nullptr) {
            ANativeWindow_release(previous_window);
        }
    }

    void Play(std::string url) {
        Stop();
        LogInfo("native play");
        stop_requested_.store(false);
        playback_thread_ = std::thread(&RtspPlayer::PlaybackLoop, this, std::move(url));
    }

    void Stop() {
        LogInfo("native stop");
        stop_requested_.store(true);
        if (playback_thread_.joinable()) {
            playback_thread_.join();
        }
    }

private:
    void PlaybackLoop(const std::string& url) {
        PostEvent(kEventOpening, "");

        AVFormatContext* format_context = avformat_alloc_context();
        if (format_context == nullptr) {
            PostError("初始化播放器失败");
            return;
        }

        format_context->interrupt_callback.callback = &RtspPlayer::InterruptCallback;
        format_context->interrupt_callback.opaque = this;

        AVDictionary* options = nullptr;
        av_dict_set(&options, "rtsp_transport", "tcp", 0);
        av_dict_set(&options, "fflags", "nobuffer", 0);
        av_dict_set(&options, "flags", "low_delay", 0);
        av_dict_set(&options, "max_delay", "500000", 0);
        av_dict_set(&options, "rw_timeout", "5000000", 0);
        av_dict_set(&options, "stimeout", "5000000", 0);
        av_dict_set(&options, "buffer_size", "1048576", 0);

        int result = avformat_open_input(&format_context, url.c_str(), nullptr, &options);
        av_dict_free(&options);

        if (result < 0) {
            avformat_free_context(format_context);
            if (!stop_requested_.load()) {
                PostError("打开流失败: " + DescribeAvError(result));
            }
            return;
        }

        result = avformat_find_stream_info(format_context, nullptr);
        if (result < 0) {
            avformat_close_input(&format_context);
            if (!stop_requested_.load()) {
                PostError("读取流信息失败: " + DescribeAvError(result));
            }
            return;
        }

        const int video_stream_index = av_find_best_stream(format_context, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        if (video_stream_index < 0) {
            avformat_close_input(&format_context);
            if (!stop_requested_.load()) {
                PostError("未找到视频流");
            }
            return;
        }

        AVStream* video_stream = format_context->streams[video_stream_index];
        const AVCodec* decoder = avcodec_find_decoder(video_stream->codecpar->codec_id);
        if (decoder == nullptr) {
            avformat_close_input(&format_context);
            if (!stop_requested_.load()) {
                PostError("当前视频编码不受支持");
            }
            return;
        }

        const AVCodecDescriptor* codec_descriptor = avcodec_descriptor_get(video_stream->codecpar->codec_id);
        LogInfo(
            "RTSP codec=" +
            std::string(codec_descriptor != nullptr ? codec_descriptor->name : "unknown") +
            ", size=" + std::to_string(video_stream->codecpar->width) + "x" +
            std::to_string(video_stream->codecpar->height)
        );

        AVCodecContext* codec_context = avcodec_alloc_context3(decoder);
        if (codec_context == nullptr) {
            avformat_close_input(&format_context);
            if (!stop_requested_.load()) {
                PostError("初始化解码器失败");
            }
            return;
        }

        result = avcodec_parameters_to_context(codec_context, video_stream->codecpar);
        if (result >= 0) {
            codec_context->thread_count = 2;
            codec_context->flags2 |= AV_CODEC_FLAG2_FAST;
            result = avcodec_open2(codec_context, decoder, nullptr);
        }

        if (result < 0) {
            avcodec_free_context(&codec_context);
            avformat_close_input(&format_context);
            if (!stop_requested_.load()) {
                PostError("打开解码器失败: " + DescribeAvError(result));
            }
            return;
        }

        AVPacket* packet = av_packet_alloc();
        AVFrame* frame = av_frame_alloc();
        AVFrame* rgba_frame = av_frame_alloc();
        SwsContext* sws_context = nullptr;
        int rgba_width = 0;
        int rgba_height = 0;
        AVPixelFormat source_format = AV_PIX_FMT_NONE;
        bool has_rendered_frame = false;
        bool fatal_error = false;
        std::string fatal_message;
        int invalid_packet_count = 0;
        constexpr int kMaxInvalidPacketsBeforeFail = 120;

        auto reset_rgba_buffer = [&]() {
            if (rgba_frame->data[0] != nullptr) {
                av_freep(&rgba_frame->data[0]);
                std::memset(rgba_frame->data, 0, sizeof(rgba_frame->data));
                std::memset(rgba_frame->linesize, 0, sizeof(rgba_frame->linesize));
            }
        };

        auto ensure_rgba_buffer = [&](const AVFrame* decoded_frame) -> bool {
            const auto decoded_format = static_cast<AVPixelFormat>(decoded_frame->format);
            if (sws_context != nullptr &&
                rgba_width == decoded_frame->width &&
                rgba_height == decoded_frame->height &&
                source_format == decoded_format &&
                rgba_frame->data[0] != nullptr) {
                return true;
            }

            sws_context = sws_getCachedContext(
                sws_context,
                decoded_frame->width,
                decoded_frame->height,
                decoded_format,
                decoded_frame->width,
                decoded_frame->height,
                AV_PIX_FMT_RGBA,
                SWS_BILINEAR,
                nullptr,
                nullptr,
                nullptr
            );

            if (sws_context == nullptr) {
                fatal_message = "初始化像素格式转换失败";
                return false;
            }

            reset_rgba_buffer();
            const int image_result = av_image_alloc(
                rgba_frame->data,
                rgba_frame->linesize,
                decoded_frame->width,
                decoded_frame->height,
                AV_PIX_FMT_RGBA,
                1
            );

            if (image_result < 0) {
                fatal_message = "分配渲染缓冲失败: " + DescribeAvError(image_result);
                return false;
            }

            rgba_frame->width = decoded_frame->width;
            rgba_frame->height = decoded_frame->height;
            rgba_frame->format = AV_PIX_FMT_RGBA;
            rgba_width = decoded_frame->width;
            rgba_height = decoded_frame->height;
            source_format = decoded_format;
            return true;
        };

        auto render_decoded_frame = [&](AVFrame* decoded_frame) -> bool {
            if (!ensure_rgba_buffer(decoded_frame)) {
                return false;
            }

            sws_scale(
                sws_context,
                decoded_frame->data,
                decoded_frame->linesize,
                0,
                decoded_frame->height,
                rgba_frame->data,
                rgba_frame->linesize
            );

            if (RenderFrame(rgba_frame, decoded_frame->width, decoded_frame->height)) {
                if (!has_rendered_frame) {
                    has_rendered_frame = true;
                    PostEvent(kEventFirstFrame, "");
                }
            }

            return true;
        };

        auto drain_decoder = [&](bool flush) -> bool {
            while (!stop_requested_.load()) {
                result = avcodec_receive_frame(codec_context, frame);
                if (result == AVERROR(EAGAIN) || result == AVERROR_EOF) {
                    return true;
                }

                if (result < 0) {
                    fatal_message = "解码视频帧失败: " + DescribeAvError(result);
                    return false;
                }

                if (!render_decoded_frame(frame)) {
                    return false;
                }

                av_frame_unref(frame);
            }

            return !flush;
        };

        while (!stop_requested_.load()) {
            result = av_read_frame(format_context, packet);
            if (result < 0) {
                break;
            }

            if (packet->stream_index != video_stream_index) {
                av_packet_unref(packet);
                continue;
            }

            result = avcodec_send_packet(codec_context, packet);
            av_packet_unref(packet);

            if (result < 0) {
                if (result == AVERROR_INVALIDDATA) {
                    ++invalid_packet_count;
                    if (invalid_packet_count >= kMaxInvalidPacketsBeforeFail) {
                        fatal_error = true;
                        fatal_message = "连续收到无效视频包: " + DescribeAvError(result);
                        break;
                    }
                    continue;
                }

                fatal_error = true;
                fatal_message = "提交视频包失败: " + DescribeAvError(result);
                break;
            }
            invalid_packet_count = 0;

            if (!drain_decoder(false)) {
                fatal_error = true;
                break;
            }
        }

        if (!stop_requested_.load() && !fatal_error) {
            avcodec_send_packet(codec_context, nullptr);
            if (!drain_decoder(true)) {
                fatal_error = true;
            }
        }

        reset_rgba_buffer();
        sws_freeContext(sws_context);
        av_frame_free(&rgba_frame);
        av_frame_free(&frame);
        av_packet_free(&packet);
        avcodec_free_context(&codec_context);
        avformat_close_input(&format_context);

        if (stop_requested_.load()) {
            return;
        }

        if (fatal_error) {
            PostError(fatal_message.empty() ? "视频播放失败" : fatal_message);
            return;
        }

        if (result == AVERROR_EOF) {
            PostEvent(kEventEnded, "");
        } else if (result < 0) {
            PostError("拉流失败: " + DescribeAvError(result));
        } else {
            PostEvent(kEventEnded, "");
        }
    }

    bool RenderFrame(AVFrame* rgba_frame, int width, int height) {
        ANativeWindow* window = nullptr;
        {
            std::lock_guard<std::mutex> lock(surface_mutex_);
            if (window_ != nullptr) {
                window = window_;
                ANativeWindow_acquire(window);
            }
        }

        if (window == nullptr) {
            return false;
        }

        const int geometry_result = ANativeWindow_setBuffersGeometry(window, width, height, WINDOW_FORMAT_RGBA_8888);
        if (geometry_result != 0) {
            ANativeWindow_release(window);
            return false;
        }

        ANativeWindow_Buffer buffer;
        if (ANativeWindow_lock(window, &buffer, nullptr) != 0) {
            ANativeWindow_release(window);
            return false;
        }

        const int copy_height = std::min(buffer.height, height);
        const int copy_width = std::min(buffer.stride * 4, rgba_frame->linesize[0]);
        auto* destination = static_cast<uint8_t*>(buffer.bits);

        for (int row = 0; row < copy_height; ++row) {
            std::memcpy(
                destination + (row * buffer.stride * 4),
                rgba_frame->data[0] + (row * rgba_frame->linesize[0]),
                copy_width
            );
        }

        ANativeWindow_unlockAndPost(window);
        ANativeWindow_release(window);
        return true;
    }

    void PostError(const std::string& message) {
        LogError(message);
        PostEvent(kEventError, message);
    }

    void PostEvent(jint event, const std::string& message) {
        if (java_player_ == nullptr || post_event_method_ == nullptr) {
            return;
        }

        JNIEnv* env = nullptr;
        bool attached_current_thread = false;
        if (java_vm_->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) {
            if (java_vm_->AttachCurrentThread(&env, nullptr) != JNI_OK) {
                return;
            }
            attached_current_thread = true;
        }

        jstring java_message = env->NewStringUTF(message.c_str());
        env->CallVoidMethod(java_player_, post_event_method_, event, java_message);
        env->DeleteLocalRef(java_message);

        if (attached_current_thread) {
            java_vm_->DetachCurrentThread();
        }
    }

    static int InterruptCallback(void* opaque) {
        auto* player = static_cast<RtspPlayer*>(opaque);
        return player->stop_requested_.load() ? 1 : 0;
    }

    JavaVM* java_vm_;
    jobject java_player_;
    jmethodID post_event_method_;
    std::mutex surface_mutex_;
    ANativeWindow* window_ = nullptr;
    std::thread playback_thread_;
    std::atomic<bool> stop_requested_{false};
};

RtspPlayer* FromHandle(jlong handle) {
    return reinterpret_cast<RtspPlayer*>(handle);
}

}  // namespace

extern "C" JNIEXPORT jlong JNICALL
Java_com_sarmay_rtspffmpegplayer_NativeRtspPlayer_nativeCreate(JNIEnv* env, jobject thiz) {
    JavaVM* java_vm = nullptr;
    if (env->GetJavaVM(&java_vm) != JNI_OK) {
        return 0;
    }

    auto* player = new RtspPlayer(java_vm, env, thiz);
    return reinterpret_cast<jlong>(player);
}

extern "C" JNIEXPORT void JNICALL
Java_com_sarmay_rtspffmpegplayer_NativeRtspPlayer_nativeSetSurface(
    JNIEnv* env,
    jobject /* thiz */,
    jlong handle,
    jobject surface
) {
    auto* player = FromHandle(handle);
    if (player == nullptr) {
        return;
    }

    ANativeWindow* native_window = surface != nullptr ? ANativeWindow_fromSurface(env, surface) : nullptr;
    player->SetSurface(native_window);
}

extern "C" JNIEXPORT void JNICALL
Java_com_sarmay_rtspffmpegplayer_NativeRtspPlayer_nativePlay(
    JNIEnv* env,
    jobject /* thiz */,
    jlong handle,
    jstring url
) {
    auto* player = FromHandle(handle);
    if (player == nullptr || url == nullptr) {
        return;
    }

    const char* raw_url = env->GetStringUTFChars(url, nullptr);
    if (raw_url == nullptr) {
        return;
    }

    player->Play(raw_url);
    env->ReleaseStringUTFChars(url, raw_url);
}

extern "C" JNIEXPORT void JNICALL
Java_com_sarmay_rtspffmpegplayer_NativeRtspPlayer_nativeStop(JNIEnv* /* env */, jobject /* thiz */, jlong handle) {
    auto* player = FromHandle(handle);
    if (player != nullptr) {
        player->Stop();
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_sarmay_rtspffmpegplayer_NativeRtspPlayer_nativeRelease(JNIEnv* /* env */, jobject /* thiz */, jlong handle) {
    auto* player = FromHandle(handle);
    if (player == nullptr) {
        return;
    }

    delete player;
}
