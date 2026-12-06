#pragma once

// VidDeck 1.23.1: caps placed between videoconvert and aspectratiocrop in the
// ON AIR deck and EDIT video chains.
//
// Hardware decoders deliver D3D11 memory, which passes through untouched.
// Software decoders deliver system memory, and videoconvert then picks the
// first format that videocrop *and* d3d11upload accept. For 10/12-bit
// sources with alpha (ProRes 4444 decodes to A444_10LE) that was AYUV64:
// aspectratiocrop advertises it while its videocrop rejects it
// ("Unsupported format"), so the clip failed with "Internal data stream
// error" (not-negotiated). The list is videocrop's own (little-endian)
// formats, so videoconvert always converts to one it can crop.
#define VTRPON_VIDEO_CROP_CAPS \
    "capsfilter caps=\"video/x-raw(memory:D3D11Memory); " \
    "video/x-raw, format=(string){ NV12, I420, YV12, NV21, Y42B, Y41B, Y444, " \
    "I420_10LE, I422_10LE, Y444_10LE, I420_12LE, I422_12LE, Y444_12LE, " \
    "A420, A420_10LE, A422_10LE, A444_10LE, AYUV, YUY2, UYVY, YVYU, " \
    "GRAY8, GRAY16_LE, RGBA, BGRA, ARGB, ABGR, RGBx, BGRx, xRGB, xBGR, " \
    "RGB, BGR, GBR, GBR_10LE, GBR_12LE, GBRA, GBRA_10LE, GBRA_12LE }\" ! "
