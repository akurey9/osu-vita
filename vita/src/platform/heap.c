/*
 * newlib heap size for the user application.
 * 192 MB is a conservative starting point; raise it once extended memory mode
 * (ATTRIBUTE2=12 in CMakeLists.txt) is measured on hardware.
 * GPU memory (CDRAM / VRAM) is allocated separately by the renderer backend.
 */
int _newlib_heap_size_user = 192 * 1024 * 1024;
