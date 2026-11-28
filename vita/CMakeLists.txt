cmake_minimum_required(VERSION 3.16)

# ---------------------------------------------------------------------------
# VitaSDK toolchain bootstrap (standard VitaSDK sample pattern)
# ---------------------------------------------------------------------------
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VITASDK})
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain file")
  else()
    message(FATAL_ERROR "Please define VITASDK to point to your SDK path!")
  endif()
endif()

project(osudroid_vita C CXX)
include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)

# ---------------------------------------------------------------------------
# Package identity
#   TITLEID: 9 characters, unique among homebrew.
#   VERSION must be "XX.YY".
# ---------------------------------------------------------------------------
set(VITA_APP_NAME "osu!vita")
set(VITA_TITLEID  "OSUDR01D0")
set(VITA_VERSION  "00.01")

# ATTRIBUTE2=12 requests extended memory mode on supported firmware.
set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d ATTRIBUTE2=12")
# The auth ID VitaShell's build uses: the system's USB storage driver (USB transfer) only starts for it.
set(VITA_MAKE_FSELF_FLAGS "${VITA_MAKE_FSELF_FLAGS} -a 0x2808000000000000")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# No -ffast-math and no FP contraction: gameplay/difficulty code must match the
# JVM's IEEE float/double results (see src/math/KotlinCompat.h).
# Exceptions stay enabled: the beatmap parser skips malformed lines the same
# way the Kotlin parser does (throw + catch per line).
set(CMAKE_C_FLAGS   "${CMAKE_C_FLAGS}   -Wall -O2 -ffp-contract=off")
# RTTI stays on: the difficulty calculators look skills up with dynamic_cast.
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -O2 -ffp-contract=off")

option(ODV_RENDERER_VITAGL "Build the vitaGL renderer (off: a bare stub for toolchain checks)" ON)
option(ODV_NET_CURL        "Build the libcurl+mbedTLS HTTP backend" OFF)

# third_party: drop dr_mp3.h / stb_vorbis.c here to enable MP3 / Ogg (see src/audio/Decoders.cpp).
include_directories(include src third_party)

# ---------------------------------------------------------------------------
# Sources.
#   ODV_CORE_SOURCES: platform-independent logic, also built by
#   tests/build_host_tests.bat and checked against the Kotlin test fixtures.
# ---------------------------------------------------------------------------
set(ODV_CORE_SOURCES
  src/math/PathApproximation.cpp
  src/beatmaps/SliderPath.cpp
  src/beatmaps/HitObject.cpp
  src/beatmaps/Beatmap.cpp
  src/beatmaps/BeatmapProcessor.cpp
  src/beatmaps/BeatmapParser.cpp
  src/utils/Md5.cpp
  src/mods/ModSet.cpp
  src/mods/ModEffects.cpp
  src/mods/ModRandom.cpp
  src/mods/ModSettings.cpp
  src/math/JavaNumbers.cpp
  src/utils/Json.cpp
  src/utils/Zip.cpp
  src/utils/JavaSerialization.cpp
  src/scoring/StatisticV2.cpp
  src/replay/Replay.cpp
  src/timing/Clocks.cpp
  src/game/GameplayClocks.cpp
  src/audio/WavDecoder.cpp
  src/audio/Decoders.cpp
  src/audio/Dsp.cpp
  src/audio/MusicStream.cpp
  src/audio/Mixer.cpp
  src/skin/SkinIni.cpp
  src/skin/Skin.cpp
  src/skin/SkinTextures.cpp
  src/skin/SkinTextureCache.cpp
  src/gfx/SliderGeometry.cpp
  src/gfx/Image.cpp
  src/gfx/JpegDecoder.cpp
  src/gfx/DrawList.cpp
  src/gfx/TextureAtlas.cpp
  src/gfx/TextureText.cpp
  src/input/InputMapper.cpp
  src/game/OffsetCalibration.cpp
  src/game/Cursor.cpp
  src/game/GameplaySession.cpp
  src/game/GameplayRenderer.cpp
  src/game/GameplayAudio.cpp
  src/game/HudLeaderboard.cpp
  src/content/ZipArchive.cpp
  src/content/BeatmapImporter.cpp
  src/data/BeatmapLibrary.cpp
  src/data/ScoreDatabase.cpp
  src/gfx/BitmapFont.cpp
  src/ui/UiResources.cpp
  src/ui/SongSelectScene.cpp
  src/ui/ResultsScene.cpp
  src/ui/PauseMenu.cpp
  src/ui/ModMenuScene.cpp
  src/ui/MainMenuScene.cpp
  src/ui/SettingsScene.cpp
  src/ui/BeatmapListingScene.cpp
  src/net/Http.cpp
  src/net/BeatmapMirror.cpp
  src/data/Settings.cpp
  src/data/BeatmapProperties.cpp
  src/data/Profiles.cpp
  src/net/FtpUtil.cpp
  src/ui/ProfileScene.cpp
  src/ui/ProfilePanel.cpp
  src/ui/ButtonHints.cpp
  src/ui/I18n.cpp
  src/ui/UsbScene.cpp
  src/game/TouchRouter.cpp
  src/platform/FileSystemUtil.cpp
  src/difficulty/DifficultyHitObject.cpp
  src/difficulty/Evaluators.cpp
  src/difficulty/Skills.cpp
  src/difficulty/DifficultyCalculator.cpp
  src/difficulty/PerformanceCalculator.cpp
)

set(ODV_SOURCES
  src/main.cpp
  src/platform/heap.c
  src/platform/vita/VitaAudioOutput.cpp
  src/platform/vita/VitaInput.cpp
  src/platform/vita/VitaFileSystem.cpp
  src/platform/vita/VitaFallbackScreen.cpp
  src/platform/vita/VitaTextInput.cpp
  src/platform/vita/VitaVideoPlayer.cpp
  src/platform/vita/TextPad.c
  src/platform/vita/VitaHttpClient.cpp
  src/platform/vita/VitaFtpServer.cpp
  src/platform/vita/VitaRwLocks.cpp
  src/platform/vita/VitaFfmpegVideo.cpp
  src/platform/vita/VitaUsbTransfer.cpp
  ${ODV_CORE_SOURCES}
)

add_executable(${PROJECT_NAME} ${ODV_SOURCES})
# Room after the code for the import tables vita-elf-create appends to the code segment (the SDK's
# linker script reserves __sce_headroom bytes there). Without it the data segment could start closer
# than the tables need ("segment 1 overlaps"). Address space only: nothing extra is loaded.
target_link_options(${PROJECT_NAME} PRIVATE -Wl,--defsym,__sce_headroom=0x10000)

# Controls, display, audio output and kernel (linked by default). pthread backs
# std::mutex in the audio engine (libstdc++ gthreads on VitaSDK).
target_link_libraries(${PROJECT_NAME}
  pthread
  SceCtrl_stub
  SceDisplay_stub
  SceTouch_stub
  SceAudio_stub
  ScePower_stub
  SceAppUtil_stub
  SceAppMgr_stub
  SceSysmodule_stub
)

# FFmpeg for beatmap videos. VitaSDK's own has no MP4 / FLV demuxer and no MS-MPEG4, WMV, FLV or VP6
# decoder; FFmpeg-vita (https://github.com/fish47/FFmpeg-vita) built with tools/build_ffmpeg_vita.sh has them.
# Point ODV_FFMPEG_PREFIX at its install folder to use it; otherwise VitaSDK's FFmpeg is used.
set(ODV_FFMPEG_PREFIX "" CACHE PATH "Install prefix of FFmpeg-vita (empty: VitaSDK's FFmpeg)")
if(ODV_FFMPEG_PREFIX AND EXISTS "${ODV_FFMPEG_PREFIX}/lib/libavcodec.a")
  message(STATUS "Videos: FFmpeg-vita from ${ODV_FFMPEG_PREFIX}")
  target_include_directories(${PROJECT_NAME} BEFORE PRIVATE "${ODV_FFMPEG_PREFIX}/include")
  target_compile_definitions(${PROJECT_NAME} PRIVATE ODV_FFMPEG_FULL=1)
  set(ODV_FFMPEG_LIBS
    "${ODV_FFMPEG_PREFIX}/lib/libavformat.a" "${ODV_FFMPEG_PREFIX}/lib/libavcodec.a"
    "${ODV_FFMPEG_PREFIX}/lib/libswscale.a" "${ODV_FFMPEG_PREFIX}/lib/libavutil.a")
else()
  set(ODV_FFMPEG_LIBS avformat avcodec swresample swscale avutil mp3lame)
endif()

if(ODV_RENDERER_VITAGL)
  # vitaGL's link set, checked against VitaSDK (GCC 15.2): static archives resolve left to
  # right, so the system stubs vitaGL calls follow it (display; the app manager, whose stub
  # also carries the sceSharedFb* functions).
  target_compile_definitions(${PROJECT_NAME} PRIVATE ODV_RENDERER_VITAGL=1)
  target_sources(${PROJECT_NAME} PRIVATE src/platform/vita/VitaGLRenderer.cpp)
  target_link_libraries(${PROJECT_NAME}
    ssl crypto SceNet_stub SceNetCtl_stub
    SceAvPlayer_stub
    SceVideodec_stub
    SceUsbstorVStorDriver_stub SceMtpIfDriver_stub SceVshBridge_stub SceShellSvc_stub
    vitaGL vitashark SceShaccCgExt mathneon taihen_stub
    SceShaccCg_stub SceKernelDmacMgr_stub SceGxm_stub SceCommonDialog_stub
    SceIme_stub SceDisplay_stub SceAppMgr_stub
    ${ODV_FFMPEG_LIBS} mpg123
    png jpeg z m
    # OpenSSL (and libstdc++, linked after the listed libraries) call into pthread: static archives are
    # searched once, left to right, so pthread comes after both.
    stdc++ pthread
  )
endif()

if(ODV_NET_CURL)
  target_compile_definitions(${PROJECT_NAME} PRIVATE ODV_NET_CURL=1)
  target_link_libraries(${PROJECT_NAME}
    curl mbedtls mbedx509 mbedcrypto z
    SceNet_stub SceNetCtl_stub SceHttp_stub SceSsl_stub
  )
endif()

# ---------------------------------------------------------------------------
# Packaging
# ---------------------------------------------------------------------------
# UNSAFE: the app loads a kernel module (USB transfer uses VitaShell's usbdevice.skprx).
vita_create_self(${PROJECT_NAME}.self ${PROJECT_NAME} UNSAFE)

# The default skin (osu!droid's assets/gfx) goes into the VPK as app0:assets/gfx/*,
# read by the gameplay harness through SkinTextureCache.
# Default sounds likewise as app0:assets/sfx/*.
file(GLOB ODV_DEFAULT_GFX "${CMAKE_CURRENT_SOURCE_DIR}/../assets/gfx/*")
file(GLOB ODV_DEFAULT_SFX "${CMAKE_CURRENT_SOURCE_DIR}/../assets/sfx/*")
set(ODV_VPK_ASSETS)
foreach(asset ${ODV_DEFAULT_GFX})
  get_filename_component(asset_name "${asset}" NAME)
  list(APPEND ODV_VPK_ASSETS FILE "${asset}" "assets/gfx/${asset_name}")
endforeach()
foreach(asset ${ODV_DEFAULT_SFX})
  get_filename_component(asset_name "${asset}" NAME)
  list(APPEND ODV_VPK_ASSETS FILE "${asset}" "assets/sfx/${asset_name}")
endforeach()
# UI fonts baked by tools/bake_font.py (vita/assets/fonts) and the song select header.
# Per-language supplements (CJK, Thai, Arabic, Greek) are in subfolders: assets/fonts/<code>/.
file(GLOB_RECURSE ODV_UI_FONTS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts" "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/*")
foreach(asset_name ${ODV_UI_FONTS})
  list(APPEND ODV_VPK_ASSETS FILE "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/${asset_name}" "assets/fonts/${asset_name}")
endforeach()
list(APPEND ODV_VPK_ASSETS FILE "${CMAKE_CURRENT_SOURCE_DIR}/../assets/songselect-top.png" "assets/songselect-top.png")
list(APPEND ODV_VPK_ASSETS FILE "${CMAKE_CURRENT_SOURCE_DIR}/../assets/back-arrow.png" "assets/back-arrow.png")
list(APPEND ODV_VPK_ASSETS FILE "${CMAKE_CURRENT_SOURCE_DIR}/../assets/backspace.png" "assets/backspace.png")
# The CA certificates the beatmap downloader verifies HTTPS servers against (curl.se/ca/cacert.pem, Mozilla).
list(APPEND ODV_VPK_ASSETS FILE "${CMAKE_CURRENT_SOURCE_DIR}/assets/cacert.pem" "assets/cacert.pem")
# UI languages (ui/I18n): one table per language.
foreach(code es fr de it pt-BR pl id tr vi ru uk el ja ko zh-CN zh-TW th ar)
  list(APPEND ODV_VPK_ASSETS FILE "${CMAKE_CURRENT_SOURCE_DIR}/assets/lang/${code}.json" "assets/lang/${code}.json")
endforeach()
# The splash (loading screen): osu!'s grey artwork.
list(APPEND ODV_VPK_ASSETS FILE "${CMAKE_CURRENT_SOURCE_DIR}/assets/splash.jpg" "assets/splash.jpg")
# Main menu (MainScene / MainMenu): the logo and the button images from the assets root.
# The Vita's button images for on-screen hints (ui/ButtonHints).
foreach(name cross circle square triangle start select up down left right)
  list(APPEND ODV_VPK_ASSETS FILE "${CMAKE_CURRENT_SOURCE_DIR}/assets/buttons/${name}.png" "assets/buttons/${name}.png")
endforeach()
foreach(name logo play solo options multi exit back beatmap_downloader download search flashlight_cursor
             music_prev music_play music_pause music_stop music_next music_np)
  list(APPEND ODV_VPK_ASSETS FILE "${CMAKE_CURRENT_SOURCE_DIR}/../assets/${name}.png" "assets/${name}.png")
endforeach()

vita_create_vpk(${PROJECT_NAME}.vpk ${VITA_TITLEID} ${PROJECT_NAME}.self
  VERSION ${VITA_VERSION}
  NAME    ${VITA_APP_NAME}
  ${ODV_VPK_ASSETS}
  # LiveArea (see sce_sys/README.md): the bubble and background are osu!droid's artwork; credits in CREDITS.txt.
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/icon0.png sce_sys/icon0.png
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/livearea/contents/bg.png sce_sys/livearea/contents/bg.png
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/livearea/contents/logo.png sce_sys/livearea/contents/logo.png
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/pic0.png sce_sys/pic0.png
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/livearea/contents/template.xml sce_sys/livearea/contents/template.xml
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/CREDITS.txt CREDITS.txt
)
