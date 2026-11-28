#!/bin/bash
# Builds FFmpeg-vita (https://github.com/fish47/FFmpeg-vita) as static libraries with the video formats
# osu! beatmaps use: MP4/MOV, FLV, AVI, MKV, WMV/ASF, MPEG and OGG containers; MPEG-4 Part 2, MS-MPEG4
# v1-3, WMV1-3/VC-1, FLV (Sorenson), H.263, VP6, VP8, MPEG-1/2, Theora, MJPEG, Cinepak, SVQ1/3 decoders.
# (H.264 is decoded by the Vita's hardware decoder in the game.) FFmpeg 6.0 predates GCC 15, so it is built as C11
# with its old pointer-type warnings kept as warnings.
#
# Usage: tools/build_ffmpeg_vita.sh <FFmpeg-vita source dir> <install prefix>
# then configure the game with -DODV_FFMPEG_PREFIX=<install prefix>.
set -e
SRC=${1:?FFmpeg-vita source dir}
PREFIX=${2:?install prefix}
export VITASDK=${VITASDK:-/usr/local/vitasdk}
export PATH="$VITASDK/bin:$PATH"
cd "$SRC"
make distclean >/dev/null 2>&1 || true
./configure --target-os=vita --prefix="$PREFIX" \
  --enable-static --disable-shared --disable-programs --disable-doc --disable-debug \
  --disable-everything --disable-network --disable-autodetect \
  --disable-avdevice --disable-avfilter --disable-swresample --disable-postproc \
  --enable-pthreads --enable-swscale \
  --enable-protocol=file \
  --enable-demuxer=avi,matroska,mov,flv,asf,ogg,mpegps,mpegts,m4v,h264,mpegvideo,h263 \
  --enable-decoder=mpeg4,msmpeg4v1,msmpeg4v2,msmpeg4v3,wmv1,wmv2,wmv3,vc1,flv,h263,h263p,h263i,vp6,vp6f,vp6a,vp8,mpeg1video,mpeg2video,theora,mjpeg,cinepak,svq1,svq3,h264 \
  --enable-parser=mpeg4video,h264,mpegvideo,vp8,vc1,h263,mjpeg \
  --enable-bsf=h264_mp4toannexb,extract_extradata \
  --extra-cflags="-O2 -std=gnu11 -Wno-error=incompatible-pointer-types -Wno-error=int-conversion -Wno-error=implicit-function-declaration -Wno-incompatible-pointer-types"
make -j"$(nproc)"
make install
