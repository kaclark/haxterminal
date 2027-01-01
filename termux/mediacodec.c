// SPDX-License-Identifier: GPL-3.0-or-later
// Decode packetized video with FFmpeg's Android NDK decoders. WebKit's GTK
// snapshot path consumes CPU-readable frames, so do not request a Surface.
#include <gst/video/gstvideodecoder.h>
#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include "binder.h"

typedef struct {
    GstVideoDecoder parent;
    AVCodecContext *codec;
    GstVideoCodecState *input;
    GstVideoInfo output;
} HaxDecoder;
typedef GstVideoDecoderClass HaxDecoderClass;
G_DEFINE_TYPE(HaxDecoder, hax_decoder, GST_TYPE_VIDEO_DECODER)

static GstStaticPadTemplate sink = GST_STATIC_PAD_TEMPLATE("sink", GST_PAD_SINK, GST_PAD_ALWAYS,
    GST_STATIC_CAPS("video/x-vp8; video/x-vp9,profile=(string)0; "
                    "video/x-h264,alignment=(string)au,stream-format=(string){avc,byte-stream}"));
static GstStaticPadTemplate src = GST_STATIC_PAD_TEMPLATE("src", GST_PAD_SRC, GST_PAD_ALWAYS,
    GST_STATIC_CAPS("video/x-raw,format=(string){NV12,I420}"));

static gboolean stop(GstVideoDecoder *decoder) {
    HaxDecoder *d = (HaxDecoder *)decoder;
    avcodec_free_context(&d->codec);
    g_clear_pointer(&d->input, gst_video_codec_state_unref);
    gst_video_info_init(&d->output);
    return TRUE;
}

static gboolean configure(GstVideoDecoder *decoder, GstVideoCodecState *input) {
    HaxDecoder *d = (HaxDecoder *)decoder;
    stop(decoder);
    static gsize binder;
    if (g_once_init_enter(&binder))
        g_once_init_leave(&binder, start_codec_binder() ? 1 : 2);
    if (binder != 1) return FALSE;
    const GstStructure *caps = gst_caps_get_structure(input->caps, 0);
    const char *name = gst_structure_has_name(caps, "video/x-vp8") ? "vp8_mediacodec" :
                       gst_structure_has_name(caps, "video/x-vp9") ? "vp9_mediacodec" : "h264_mediacodec";
    const AVCodec *codec = avcodec_find_decoder_by_name(name);
    if (!codec || !(d->codec = avcodec_alloc_context3(codec))) return FALSE;
    d->codec->width = input->info.width;
    d->codec->height = input->info.height;
    d->codec->pkt_timebase = (AVRational){1, 1000000};
    if (input->codec_data) {
        gsize n = gst_buffer_get_size(input->codec_data);
        if (n > G_MAXINT - AV_INPUT_BUFFER_PADDING_SIZE) goto fail;
        d->codec->extradata = av_mallocz(n + AV_INPUT_BUFFER_PADDING_SIZE);
        if (!d->codec->extradata || gst_buffer_extract(input->codec_data, 0, d->codec->extradata, n) != n)
            goto fail;
        d->codec->extradata_size = n;
    }
    if (avcodec_open2(d->codec, codec, NULL) < 0) goto fail;
    d->input = gst_video_codec_state_ref(input);
    GST_INFO_OBJECT(d, "Opened %s", name);
    return TRUE;
fail:
    stop(decoder);
    return FALSE;
}

static GstFlowReturn display(GstVideoDecoder *decoder, AVFrame *av) {
    HaxDecoder *d = (HaxDecoder *)decoder;
    GstVideoFormat fmt;
    if (av->format == AV_PIX_FMT_NV12) fmt = GST_VIDEO_FORMAT_NV12;
    else if (av->format == AV_PIX_FMT_YUV420P) fmt = GST_VIDEO_FORMAT_I420;
    else return GST_FLOW_NOT_NEGOTIATED;
    if (d->output.width != av->width || d->output.height != av->height ||
        GST_VIDEO_INFO_FORMAT(&d->output) != fmt) {
        GstVideoCodecState *state = gst_video_decoder_set_output_state(decoder, fmt, av->width,
                                                                       av->height, d->input);
        if (!state) return GST_FLOW_NOT_NEGOTIATED;
        d->output = state->info;
        gst_video_codec_state_unref(state);
        if (!gst_video_decoder_negotiate(decoder)) return GST_FLOW_NOT_NEGOTIATED;
        GST_INFO_OBJECT(d, "MediaCodec output %dx%d %s", av->width, av->height,
                        gst_video_format_to_string(fmt));
    }
    GstVideoCodecFrame *frame = av->pts == AV_NOPTS_VALUE ? NULL :
        gst_video_decoder_get_frame(decoder, (int)av->pts);
    if (!frame) frame = gst_video_decoder_get_oldest_frame(decoder);
    if (!frame) return GST_FLOW_OK;
    GstFlowReturn ret = gst_video_decoder_allocate_output_frame(decoder, frame);
    if (ret != GST_FLOW_OK) {
        gst_video_codec_frame_unref(frame);
        return ret;
    }
    GstVideoFrame dest;
    if (!gst_video_frame_map(&dest, &d->output, frame->output_buffer, GST_MAP_WRITE)) {
        gst_video_codec_frame_unref(frame);
        return GST_FLOW_ERROR;
    }
    uint8_t *planes[4] = {dest.data[0], dest.data[1], dest.data[2], NULL};
    av_image_copy2(planes, dest.info.stride, av->data, av->linesize, av->format, av->width, av->height);
    gst_video_frame_unmap(&dest);
    return gst_video_decoder_finish_frame(decoder, frame);
}

static GstFlowReturn submit(GstVideoDecoder *decoder, AVPacket *packet) {
    HaxDecoder *d = (HaxDecoder *)decoder;
    if (!d->codec) return GST_FLOW_NOT_NEGOTIATED;
    AVFrame *av = av_frame_alloc();
    if (!av) return GST_FLOW_ERROR;
    GstFlowReturn ret = GST_FLOW_OK;
    gboolean sent = FALSE;
    for (;;) {
        if (!sent) {
            int rc = avcodec_send_packet(d->codec, packet);
            if (rc == AVERROR_EOF) break;
            if (rc < 0 && rc != AVERROR(EAGAIN)) { ret = GST_FLOW_ERROR; break; }
            sent = rc == 0;
        }
        int rc = avcodec_receive_frame(d->codec, av);
        if (rc == AVERROR_EOF || (rc == AVERROR(EAGAIN) && sent)) break;
        if (rc < 0) { ret = GST_FLOW_ERROR; break; }
        ret = display(decoder, av);
        av_frame_unref(av);
        if (ret != GST_FLOW_OK) break;
    }
    av_frame_free(&av);
    return ret;
}

static GstFlowReturn handle_frame(GstVideoDecoder *decoder, GstVideoCodecFrame *frame) {
    // Invisible reference frames can consume input without producing an
    // output timestamp. Bound the queue while allowing decoder reordering.
    GstVideoCodecFrame *oldest = gst_video_decoder_get_oldest_frame(decoder);
    if (oldest) {
        if (frame->system_frame_number - oldest->system_frame_number > 64)
            gst_video_decoder_release_frame(decoder, oldest);
        else
            gst_video_codec_frame_unref(oldest);
    }
    gsize n = gst_buffer_get_size(frame->input_buffer);
    AVPacket *packet = av_packet_alloc();
    GstFlowReturn ret = GST_FLOW_ERROR;
    if (packet && n && n <= G_MAXINT - AV_INPUT_BUFFER_PADDING_SIZE &&
        av_new_packet(packet, n) == 0 && gst_buffer_extract(frame->input_buffer, 0, packet->data, n) == n) {
        // Use the MediaCodec timestamp to recover the original GStreamer
        // frame (and its presentation time) after decoder reordering.
        packet->pts = frame->system_frame_number;
        if (GST_VIDEO_CODEC_FRAME_IS_SYNC_POINT(frame)) packet->flags |= AV_PKT_FLAG_KEY;
        ret = submit(decoder, packet);
    }
    av_packet_free(&packet);
    gst_video_codec_frame_unref(frame);
    return ret;
}

static gboolean flush(GstVideoDecoder *decoder) {
    HaxDecoder *d = (HaxDecoder *)decoder;
    if (d->codec) avcodec_flush_buffers(d->codec);
    return TRUE;
}

static GstFlowReturn finish(GstVideoDecoder *decoder) {
    return ((HaxDecoder *)decoder)->codec ? submit(decoder, NULL) : GST_FLOW_OK;
}

static GstFlowReturn drain(GstVideoDecoder *decoder) {
    GstFlowReturn ret = finish(decoder);
    flush(decoder);
    return ret;
}

static void hax_decoder_class_init(HaxDecoderClass *klass) {
    GstElementClass *element = GST_ELEMENT_CLASS(klass);
    gst_element_class_set_static_metadata(element, "Haxchafa Android MediaCodec", "Codec/Decoder/Video/Hardware",
                                          "Decode inline video using Android MediaCodec", "Haxterminal");
    gst_element_class_add_static_pad_template(element, &sink);
    gst_element_class_add_static_pad_template(element, &src);
    klass->set_format = configure;
    klass->stop = stop;
    klass->handle_frame = handle_frame;
    klass->flush = flush;
    klass->finish = finish;
    klass->drain = drain;
}

static void hax_decoder_init(HaxDecoder *d) {
    gst_video_decoder_set_packetized(GST_VIDEO_DECODER(d), TRUE);
}
