/*
 * Padding at the end of the code segment.
 *
 * vita-elf-create appends about 3.7 KB of module information right after the code segment. The data
 * segment starts at the next 64 KB boundary, so when the code happens to end just before one, the build
 * fails with "Cannot allocate N bytes for SCE data at end of segment 0; segment 1 overlaps". This block
 * moves the end of the code past such a boundary. If the message comes back after the code has grown,
 * change ODV_TEXT_PAD_BYTES (any value that leaves 4 KB or more before the next 64 KB boundary works;
 * `arm-vita-eabi-readelf -l` on the ELF shows both segments).
 */
#define ODV_TEXT_PAD_BYTES 8192

__attribute__((used, aligned(4))) const unsigned char odv_text_pad[ODV_TEXT_PAD_BYTES] = {1};
