# Third-party code

Single-file libraries compiled into the core (see `src/audio/Decoders.cpp` and
`src/gfx/JpegDecoder.cpp`; stb_image is built with only its JPEG loader, as PNG
uses the port's own decoder).
They are picked up automatically through `__has_include`; deleting a file
disables that format.

| File | Version | Source | Licence |
|------|---------|--------|---------|
| `dr_mp3.h` | v0.7.5 (unreleased, `master`) | https://github.com/mackron/dr_libs, commit `e381981afa52800b9a3864df548353ff67252fbc`, downloaded 2026-11-23 | Public domain or MIT-0 (your choice), stated at the end of the file |
| `stb_vorbis.c` | v1.25 | https://github.com/nothings/stb, commit `6b5799bae8a1fe3792691ef4b72ae26434c3e799`, downloaded 2026-11-23 | Public domain or MIT, stated at the end of the file |
| `stb_image.h` | v2.34 | https://github.com/nothings/stb, commit `6b5799bae8a1fe3792691ef4b72ae26434c3e799`, downloaded 2026-11-23 | Public domain or MIT, stated at the end of the file |

Neither licence requires attribution in the shipped app.

dr_mp3 is taken from `master` because dr_libs doesn't tag per-library
releases. Its file header marks v0.7.5 as unreleased. The functions the port
uses (`drmp3_init_memory`, `drmp3_read_pcm_frames_f32`,
`drmp3_seek_to_pcm_frame`, `drmp3_get_pcm_frame_count`,
`drmp3_calculate_seek_points`, `drmp3_bind_seek_table`, `drmp3_uninit`) are
long-standing API. The host tests check the decoded output against ffmpeg.

To update, replace a file and run `tests/build_host_tests.bat`. The MP3 and
Ogg tests in `tests/AudioTest.cpp` compare against reference values decoded
by ffmpeg; the JPEG tests in `tests/ImageTest.cpp` compare against PIL.
