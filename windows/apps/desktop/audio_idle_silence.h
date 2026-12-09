#pragma once

#include <gst/gst.h>

#include <algorithm>

namespace vtrpon {

// VidDeck 1.35.11: while nothing plays, a live audiomixer sends silence
// flagged GAP. The audio sink does not run its clock-skew correction on GAP
// buffers, so the drift between the audio device clock and the system clock
// builds up during a long idle (about 40 ppm on a USB interface: ~60 ms in
// 25 min) and is then corrected in 20 ms jumps right after the next clip
// starts - audible crackle. Delivering the idle silence as ordinary zero
// samples keeps the correction running inside the silence, where a jump is
// inaudible. Every device sink gets this (onboard, USB, HDMI audio).
inline GstPadProbeReturn deliverGapAsSilence(GstPad *, GstPadProbeInfo *info, gpointer)
{
    GstBuffer *buffer = GST_PAD_PROBE_INFO_BUFFER(info);
    if (!buffer || !GST_BUFFER_FLAG_IS_SET(buffer, GST_BUFFER_FLAG_GAP)) return GST_PAD_PROBE_OK;
    buffer = gst_buffer_make_writable(buffer);
    GstMapInfo map{};
    if (gst_buffer_map(buffer, &map, GST_MAP_WRITE)) {
        std::fill_n(map.data, map.size, guint8{0}); // float and integer PCM silence is all zeros
        gst_buffer_unmap(buffer, &map);
        GST_BUFFER_FLAG_UNSET(buffer, GST_BUFFER_FLAG_GAP);
    }
    GST_PAD_PROBE_INFO_DATA(info) = buffer;
    return GST_PAD_PROBE_OK;
}

inline void keepSkewCorrectionWhileIdle(GstElement *pipeline, const char *sinkName)
{
    GstElement *sink = gst_bin_get_by_name(GST_BIN(pipeline), sinkName);
    if (!sink) return;
    if (GstPad *pad = gst_element_get_static_pad(sink, "sink")) {
        gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER, deliverGapAsSilence, nullptr, nullptr);
        gst_object_unref(pad);
    }
    gst_object_unref(sink);
}

} // namespace vtrpon
