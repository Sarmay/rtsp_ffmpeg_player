#!/bin/bash
set -euo pipefail

FFMPEG_SRC="${1:-/tmp/ffmpeg-8.1-src}"
PROJECT_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
ANDROID_SDK_ROOT="${ANDROID_SDK_ROOT:-/Users/sarmay/Library/Android/sdk}"
ANDROID_NDK_ROOT="${ANDROID_NDK_ROOT:-$ANDROID_SDK_ROOT/ndk/25.1.8937393}"
TOOLCHAIN="$ANDROID_NDK_ROOT/toolchains/llvm/prebuilt/darwin-x86_64"
SYSROOT="$TOOLCHAIN/sysroot"
API=21
INCLUDE_X86_64="${INCLUDE_X86_64:-0}"

BUILD_ROOT="$PROJECT_ROOT/android/.ffmpeg-build"
INCLUDE_ROOT="$PROJECT_ROOT/android/src/main/cpp/ffmpeg/include"
JNI_LIBS_ROOT="$PROJECT_ROOT/android/src/main/jniLibs"
MAKE_JOBS="$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)"

COMMON_FLAGS=(
  --target-os=android
  --enable-cross-compile
  --sysroot="$SYSROOT"
  --disable-static
  --enable-shared
  --disable-programs
  --disable-doc
  --disable-debug
  --disable-autodetect
  --disable-avdevice
  --disable-avfilter
  --disable-swresample
  --disable-everything
  --enable-network
  --enable-small
  --disable-symver
  --enable-avcodec
  --enable-avformat
  --enable-avutil
  --enable-swscale
  --enable-protocol=file
  --enable-protocol=pipe
  --enable-protocol=tcp
  --enable-protocol=udp
  --enable-protocol=rtp
  --enable-demuxer=rtsp
  --enable-demuxer=sdp
  --enable-parser=h264
  --enable-parser=hevc
  --enable-parser=mjpeg
  --enable-parser=mpeg4video
  --enable-decoder=h264
  --enable-decoder=hevc
  --enable-decoder=mjpeg
  --enable-decoder=mpeg4
)

build_one() {
  local abi="$1"
  local arch="$2"
  local target="$3"
  local cpu="$4"
  local extra_cflags="$5"
  local extra_ldflags="$6"
  local extra_configure_flags="${7:-}"

  local build_dir="$BUILD_ROOT/$abi"
  local install_dir="$BUILD_ROOT/install/$abi"
  local output_lib_dir="$JNI_LIBS_ROOT/$abi"

  rm -rf "$build_dir" "$install_dir"
  mkdir -p "$build_dir" "$install_dir" "$output_lib_dir"

  pushd "$build_dir" >/dev/null

  "$FFMPEG_SRC/configure" \
    --prefix="$install_dir" \
    --arch="$arch" \
    --cpu="$cpu" \
    --cc="$TOOLCHAIN/bin/${target}${API}-clang" \
    --cxx="$TOOLCHAIN/bin/${target}${API}-clang++" \
    --ar="$TOOLCHAIN/bin/llvm-ar" \
    --nm="$TOOLCHAIN/bin/llvm-nm" \
    --ranlib="$TOOLCHAIN/bin/llvm-ranlib" \
    --strip="$TOOLCHAIN/bin/llvm-strip" \
    --as="$TOOLCHAIN/bin/${target}${API}-clang" \
    --extra-cflags="-Os -fPIC $extra_cflags" \
    --extra-ldflags="$extra_ldflags" \
    $extra_configure_flags \
    "${COMMON_FLAGS[@]}"

  make -j"$MAKE_JOBS"
  make install

  cp "$install_dir/lib/"libavcodec.so "$output_lib_dir/"
  cp "$install_dir/lib/"libavformat.so "$output_lib_dir/"
  cp "$install_dir/lib/"libavutil.so "$output_lib_dir/"
  cp "$install_dir/lib/"libswscale.so "$output_lib_dir/"

  if [ ! -d "$INCLUDE_ROOT" ]; then
    mkdir -p "$(dirname "$INCLUDE_ROOT")"
    cp -R "$install_dir/include" "$INCLUDE_ROOT"
  fi

  popd >/dev/null
}

rm -rf "$INCLUDE_ROOT"
mkdir -p "$JNI_LIBS_ROOT/arm64-v8a" "$JNI_LIBS_ROOT/armeabi-v7a"

if [ "$INCLUDE_X86_64" = "1" ]; then
  mkdir -p "$JNI_LIBS_ROOT/x86_64"
fi

build_one "arm64-v8a" "aarch64" "aarch64-linux-android" "armv8-a" "" ""
build_one "armeabi-v7a" "arm" "armv7a-linux-androideabi" "armv7-a" "-mfloat-abi=softfp -mfpu=neon" ""

if [ "$INCLUDE_X86_64" = "1" ]; then
  build_one "x86_64" "x86_64" "x86_64-linux-android" "x86-64" "" "" "--disable-x86asm"
fi

echo "FFmpeg Android prebuilts generated under:"
echo "  $JNI_LIBS_ROOT"
echo "Headers copied to:"
echo "  $INCLUDE_ROOT"
