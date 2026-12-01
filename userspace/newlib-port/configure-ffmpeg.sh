#!/usr/bin/env bash
set -euo pipefail

if [[ $# -lt 2 || $# -gt 3 ]]; then
    echo "usage: $0 <ffmpeg-source> <build-directory> [threadless|pthread]" >&2
    exit 2
fi

source_dir=$(cd "$1" && pwd)
build_dir=$2
thread_mode=${3:-pthread}
port_dir=$(cd "$(dirname "$0")" && pwd)
arch=${ARCH:-x86_64}
case "$arch" in
    aarch64) tool_prefix=aarch64-linux-gnu; sdk_build=build-aarch64; upstream_arch=aarch64; dependency_out=out-aarch64; bearssl_stage=out-aarch64/library ;;
    x86_64) tool_prefix=x86_64-elf; sdk_build=build; upstream_arch=x86; dependency_out=out; bearssl_stage=library ;;
    *) echo "Unsupported FFmpeg architecture: $arch" >&2; exit 2 ;;
esac
sysroot=${NEUTRINO_SYSROOT:-$port_dir/../$sdk_build/newlib-pie-sysroot}
mkdir -p "$build_dir"
build_dir=$(cd "$build_dir" && pwd)
cc="$build_dir/neutrino-cc"
python3 "$port_dir/write-cc-launcher.py" "$cc" --arch "$arch" \
    --sysroot "$sysroot" --target "${NEUTRINO_TARGET:-$arch-elf}" \
    --compiler "$tool_prefix-gcc"
bearssl_root=$(cd "${BEARSSL_ROOT:-$port_dir/../../../neutrino-packages/bearssl}" && pwd)
bearssl_library=${BEARSSL_LIBRARY_DIR:-$bearssl_root/$bearssl_stage}
zlib_root=$(cd "${ZLIB_ROOT:-$port_dir/../../../neutrino-packages/zlib/$dependency_out}" && pwd)

if [[ ! -x "$source_dir/configure" ]]; then
    echo "FFmpeg configure script not found under $source_dir" >&2
    exit 1
fi
if [[ "$thread_mode" != threadless && "$thread_mode" != pthread ]]; then
    echo "thread mode must be 'threadless' or 'pthread'" >&2
    exit 2
fi

# Upstream make does not track changes to the compiler wrapper or static SDK.
# Invalidate its object tree when those inputs or target settings change.
target_root="$sysroot/${NEUTRINO_TARGET:-$arch-elf}"
fingerprint=$({
    printf '%s\n' "$arch" "$source_dir" "$sysroot" "$thread_mode" "$bearssl_library" "$zlib_root" "${SDL2_ROOT:-}" "$tool_prefix"
    sha256sum "$port_dir/neutrino-cc" "$port_dir/write-cc-launcher.py" \
        "$port_dir/configure-ffmpeg.sh" "$target_root/lib/crt0.o" \
        "$target_root/lib/libneutrino.a" "$target_root/lib/libc.a" "$target_root/lib/libm.a"
} | sha256sum | cut -d ' ' -f1)
if [[ -f "$build_dir/Makefile" && \
      "$(cat "$build_dir/.neutrino-toolchain" 2>/dev/null || true)" != "$fingerprint" ]]; then
    make -C "$build_dir" ARCH="$upstream_arch" clean
fi
cd "$build_dir"

thread_flags=(--disable-pthreads)
if [[ "$thread_mode" == pthread ]]; then
    thread_flags=(--enable-pthreads)
fi

"$source_dir/configure" \
    --prefix=/ \
    --libdir=/library \
    --shlibdir=/library \
    --incdir=/include \
    --target-os=none \
    --arch="$arch" \
    --enable-cross-compile \
    --cc="$cc" \
    --ar="$tool_prefix-ar" \
    --ranlib="$tool_prefix-ranlib" \
    --strip="$tool_prefix-strip" \
    --enable-shared \
    --enable-static \
    --disable-autodetect \
    --disable-doc \
    --disable-debug \
    --optflags=-O2 \
    --enable-network \
    --disable-devices \
    --disable-hwaccels \
    --x86asmexe=nasm \
    --disable-everything \
    --enable-ffmpeg \
    --enable-ffplay \
    --enable-ffprobe \
    --enable-sdl2 \
    --enable-avcodec \
    --enable-avfilter \
    --enable-avformat \
    --enable-avutil \
    --enable-swresample \
    --enable-swscale \
    --enable-bearssl \
    --enable-zlib \
    --enable-protocol=file,http,https,tcp,tls \
    --enable-demuxer=aac,matroska,mov,mp3 \
    --enable-decoder=aac \
    --enable-decoder=h264 \
    --enable-decoder=mp3 \
    --enable-decoder=vp8 \
    --enable-decoder=vp9 \
    --enable-decoder=png \
    --enable-decoder=mjpeg \
    --enable-decoder=gif \
    --enable-decoder=webp \
    --enable-decoder=webp_anim \
    --enable-demuxer=gif,webp_anim \
    --enable-parser=aac \
    --enable-parser=h264 \
    --enable-parser=gif \
    --enable-parser=mpegaudio \
    --enable-parser=vp8 \
    --enable-parser=vp9 \
    --enable-muxer=adts \
    --enable-muxer=mov \
    --enable-muxer=mp3 \
    --enable-muxer=mp4 \
    --enable-muxer=rawvideo \
    --enable-muxer=null \
    --enable-bsf=aac_adtstoasc \
    --enable-bsf=h264_mp4toannexb \
    --enable-filter=aresample \
    --enable-filter=format \
    --enable-filter=null \
    --enable-filter=scale \
    "${thread_flags[@]}" \
    --extra-cflags="-D_POSIX_THREADS=200809L -D_WANT_IO_C99_FORMATS -DFFPLAY_NEUTRINO_SOFTWARE_RENDERER -I$bearssl_root/include/bearssl -I$zlib_root/include" \
    --extra-ldflags="-L$bearssl_library -L$zlib_root/library"

printf '%s\n' "$fingerprint" > "$build_dir/.neutrino-toolchain"
