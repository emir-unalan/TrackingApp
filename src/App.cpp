//
// Created by flood on 9/13/26.
//

#include "App.h"
#include <cmath>
#include <iostream>
#include <vector>
#include <csignal>
#include <glib-unix.h>
#include "gstnvdsmeta.h"
#include "nvdsmeta.h"

struct RunState {
    GMainLoop *loop;
    bool failed;
};

static gboolean busCallback(GstBus *bus, GstMessage *msg, gpointer data) {
    auto *state = static_cast<RunState *>(data);
    switch (GST_MESSAGE_TYPE(msg)) {
        case GST_MESSAGE_EOS:
            std::cout<<"[Tracking App] End-of-Stream (EOS) Reached."<<std::endl;
            g_main_loop_quit(state->loop);
            break;
        case GST_MESSAGE_ERROR:
            GError *err;
            gst_message_parse_error(msg, &err, nullptr);
            g_printerr("[Tracking App] Error in %s : %s\n", GST_OBJECT_NAME(msg->src) ,err->message);
            g_clear_error(&err);
            state->failed = true;
            g_main_loop_quit(state->loop);
            break;
        default:
            break;
    }

    return TRUE;
}

static gboolean stopCallback(gpointer data) {
    std::cout<<"[Tracking App] Stopping..."<<std::endl;
    g_main_loop_quit(static_cast<GMainLoop *>(data));
    return G_SOURCE_CONTINUE;
}

static void padAddedCallback(GstElement *elm, GstPad *newPad, gpointer data) {

    //elm nin source padini çek
    GstCaps *newCap = gst_pad_get_current_caps(newPad);
    const gchar *capType = gst_structure_get_name(gst_caps_get_structure(newCap, 0));

    if (!g_str_has_prefix(capType, "video")) {
        std::cout<<"[Tracking App] This pad is not a video cap, passing..."<<std::endl;
        gst_caps_unref(newCap);
        return;
    }
    gst_caps_unref(newCap);

    //decQ nin sink ini çek
    auto *q = static_cast<GstElement *>(data);
    GstPad *sinkPad = gst_element_get_static_pad(q, "sink");

    if (!sinkPad) {
        std::cerr<<"[Tracking App] The sink pad has not found, please try it again later."<<std::endl;
        return;
    }


    //birbirine linkage et
    if (gst_pad_is_linked(sinkPad)) {
        std::cout<<"[Tracking App] The pad is already linked, passing..."<<std::endl;
        gst_object_unref(sinkPad);
        return;
    }

    if (gst_pad_link(newPad, sinkPad) != GST_PAD_LINK_OK) {
        std::cerr<<"[Tracking App] Pads could not be linked, please try again later."<<std::endl;
        gst_object_unref(sinkPad);
        return;
    } else std::cout<<"[Tracking App] Pads linked each other successfully."<<std::endl;

    gst_object_unref(sinkPad);
}

// rtspsrc creates its pads after connecting, so it is linked to the decoder here.
static void rtspPadAddedCallback(GstElement *elm, GstPad *newPad, gpointer data) {
    GstCaps *caps = gst_pad_get_current_caps(newPad);
    if (!caps) caps = gst_pad_query_caps(newPad, nullptr);

    const gchar *media = nullptr;
    if (caps && !gst_caps_is_any(caps) && !gst_caps_is_empty(caps))
        media = gst_structure_get_string(gst_caps_get_structure(caps, 0), "media");
    const bool isVideo = g_strcmp0(media, "video") == 0;
    if (caps) gst_caps_unref(caps);
    if (!isVideo) return;

    GstPad *sinkPad = gst_element_get_static_pad(static_cast<GstElement *>(data), "sink");
    if (!gst_pad_is_linked(sinkPad) && gst_pad_link(newPad, sinkPad) != GST_PAD_LINK_OK)
        std::cerr<<"[Tracking App] RTSP stream could not be linked to the decoder."<<std::endl;
    gst_object_unref(sinkPad);
}

constexpr int MUX_WIDTH = 1920;
constexpr int MUX_HEIGHT = 1080;

// Boxes are in muxer resolution, so they are scaled back to the size of the source video.
static void writeObject(std::ofstream &out, const NvDsFrameMeta *frame, const NvDsObjectMeta *obj) {
    const float sx = frame->source_frame_width ? frame->source_frame_width / static_cast<float>(MUX_WIDTH) : 1.0f;
    const float sy = frame->source_frame_height ? frame->source_frame_height / static_cast<float>(MUX_HEIGHT) : 1.0f;
    const NvOSD_RectParams &box = obj->rect_params;
    out << frame->source_id << ',' << frame->frame_num << ',' << obj->object_id << ','
        << box.left * sx << ',' << box.top * sy << ',' << box.width * sx << ',' << box.height * sy << ','
        << obj->confidence << ',' << obj->obj_label << '\n';
}

static GstPadProbeReturn getResultsProb(GstPad *pad, GstPadProbeInfo *info, gpointer u_data) {

    GstBuffer *buf = static_cast<GstBuffer *>(info->data);
    NvDsBatchMeta *batch_meta = gst_buffer_get_nvds_batch_meta(buf);
    if (!batch_meta) return GST_PAD_PROBE_OK;
    auto *output = static_cast<std::ofstream *>(u_data);

    for (NvDsMetaList *frame=batch_meta->frame_meta_list; frame != nullptr; frame = frame->next) {
        NvDsFrameMeta *frame_meta = static_cast<NvDsFrameMeta *>(frame->data);

        std::cout<<"[Tracking App] Source "<<frame_meta->source_id<<" | Frame "<<frame_meta->frame_num<<std::endl;

        for (NvDsMetaList *obj = frame_meta->obj_meta_list; obj != nullptr; obj = obj->next) {
            NvDsObjectMeta *obj_meta = (NvDsObjectMeta *)(obj->data);

            guint64 tracking_id = obj_meta->object_id;
            gint class_idx = obj_meta->class_id;
            gfloat conf = obj_meta->confidence;

            std::cout << "Object ID: " << tracking_id
                      << " | Label: " << obj_meta->obj_label
                      << " | Confidence: " << conf << std::endl;
            if (output->is_open()) writeObject(*output, frame_meta, obj_meta);
        }
    }

    return GST_PAD_PROBE_OK;
}

App::App(const std::string& inferConfig, bool display) : display(display) {
    sourceCount = 0;
    loop = g_main_loop_new(nullptr, FALSE);
    pipeline = gst_pipeline_new ("deepstream-pipeline");

    streammux = gst_element_factory_make("nvstreammux","stream-muxer");
    pgie = gst_element_factory_make("nvinfer", "pgie");
    tracker = gst_element_factory_make("nvtracker", "tracker");
    tiler = gst_element_factory_make("nvmultistreamtiler", "tiler");
    osd = gst_element_factory_make("nvdsosd","osd");
    osdQ = gst_element_factory_make("queue","osd_q");
    sink = gst_element_factory_make(display ? "nveglglessink" : "fakesink","sink");

    if (!pipeline || !streammux || !pgie || !tracker || !tiler || !osd || !osdQ || !sink) {
        std::cerr<<"[Tracking App] ERROR: Some elements could not be created."<<std::endl;
        return;
    }

    // The tiler only joins the pipeline when there are several sources, so hold our own reference.
    gst_object_ref_sink(tiler);

    g_object_set(G_OBJECT(streammux),
        "width", MUX_WIDTH,
        "height", MUX_HEIGHT,
        "batched-push-timeout", 40000,
        nullptr);
    g_object_set(G_OBJECT(pgie), "config-file-path",inferConfig.c_str(),nullptr);
    g_object_set(G_OBJECT(sink), "sync", FALSE, "qos", FALSE, nullptr);
    g_object_set(G_OBJECT(tracker),
        "tracker-width", 960,
        "tracker-height", 544,
        "ll-lib-file","/opt/nvidia/deepstream/deepstream/lib/libnvds_nvmultiobjecttracker.so",
        "ll-config-file", "/opt/nvidia/deepstream/deepstream/samples/configs/deepstream-app/config_tracker_NvDCF_perf.yml",
        nullptr);

    gst_bin_add_many (GST_BIN(pipeline), streammux, pgie, tracker, osd, osdQ, sink, nullptr);
    ready = true;
}

bool App::addSource(Source& source) {
    GstElement *src = source;
    if (!ready || !src) return false;

    const int id = sourceCount + 1;
    gchar decName[32], decQName[32];
    g_snprintf(decName, sizeof(decName), "decoder_%d", id);
    g_snprintf(decQName, sizeof(decQName), "decque_%d", id);

    // The CSI camera already delivers raw NVMM frames, so it needs no decoder.
    const bool needsDecoder = source.type() != 'c';
    GstElement* decoder = needsDecoder ? gst_element_factory_make("decodebin",decName) : nullptr;
    GstElement* decQ = gst_element_factory_make("queue",decQName);

    if (!decQ || (needsDecoder && !decoder)) {
        std::cerr<<"[Tracking App] Decoder elements could not be created."<<std::endl;
        if (decoder) gst_object_unref(decoder);
        if (decQ) gst_object_unref(decQ);
        return false;
    }

    // Fails if an element with the same name is already in the pipeline.
    if (!gst_bin_add(GST_BIN(pipeline), src)) {
        std::cerr<<"[Tracking App] Source could not be added, is its name unique?"<<std::endl;
        if (decoder) gst_object_unref(decoder);
        gst_object_unref(decQ);
        return false;
    }
    gst_bin_add(GST_BIN(pipeline), decQ);
    if (decoder) {
        gst_bin_add(GST_BIN(pipeline), decoder);
        g_signal_connect(decoder, "pad-added", G_CALLBACK(padAddedCallback), decQ);
    }

    bool linked = true;
    if (source.type() == 'r')
        g_signal_connect(src, "pad-added", G_CALLBACK(rtspPadAddedCallback), decoder);
    else
        linked = gst_element_link(src, decoder ? decoder : decQ);

    if (!linked) {
        std::cerr<<"[Tracking App] Source could not be linked."<<std::endl;
        gst_bin_remove(GST_BIN(pipeline), src);
        gst_bin_remove(GST_BIN(pipeline), decQ);
        if (decoder) gst_bin_remove(GST_BIN(pipeline), decoder);
        return false;
    }

    if (source.type() != 'f') g_object_set(G_OBJECT(streammux), "live-source", TRUE, nullptr);
    sources.push_back(decQ);
    sourceCount = id;

    return true;
}

bool App::setOutput(const std::string& path) {
    output.open(path);
    output << "source,frame,id,left,top,width,height,confidence,label\n";
    return output.good();
}

bool App::run() {
    if (!ready || sources.empty()) {
        std::cerr<<"[Tracking App] ERROR: Nothing to run, the pipeline has no usable source."<<std::endl;
        return false;
    }

    // The tiler is only needed to show several sources in one window.
    const bool useTiler = display && sourceCount > 1;
    if (useTiler) {
        const int columns = static_cast<int>(std::ceil(std::sqrt(sourceCount)));
        const int rows = (sourceCount + columns - 1) / columns;
        g_object_set(G_OBJECT(tiler), "width", 1920, "height", 1080, "rows", rows, "columns", columns, nullptr);
        gst_bin_add(GST_BIN(pipeline), tiler);
    }

    g_object_set(G_OBJECT(streammux),"batch-size", sourceCount, nullptr);

    int cnt=0;
    for (auto source : sources) {
        gchar pad_name[16];
        g_snprintf(pad_name, 15, "sink_%u", cnt);
        GstPad *decQSrc = gst_element_get_static_pad(source, "src");
        GstPad *muxSink = gst_element_request_pad_simple(streammux, pad_name);
        if (!muxSink || !decQSrc) {
            std::cerr<<"[Tracking App] Pads not found for Decoder Queue or Streammux."<<std::endl;
            if (muxSink) gst_object_unref(muxSink);
            if (decQSrc) gst_object_unref(decQSrc);
            return false;
        }

        if (gst_pad_link(decQSrc, muxSink) != GST_PAD_LINK_OK) {
            std::cerr<<"[Tracking App] decoderQueue --> streammux linkage failed."<<std::endl;
            gst_object_unref(decQSrc);
            gst_object_unref(muxSink);
            return false;
        }

        gst_object_unref(muxSink);
        gst_object_unref(decQSrc);
        cnt++;
    }

    bool linked = gst_element_link_many(streammux, pgie, tracker, nullptr);
    if (useTiler) linked = linked && gst_element_link_many(tracker, tiler, osd, nullptr);
    else linked = linked && gst_element_link(tracker, osd);
    linked = linked && gst_element_link_many(osd, osdQ, sink, nullptr);
    if (!linked) {
        std::cerr<<"[Tracking App] Pipeline elements could not be linked."<<std::endl;
        return false;
    }

    // Read results before the tiler, while every source still has its own frame metadata.
    GstPad *trackerSrc = gst_element_get_static_pad(tracker, "src");
    gst_pad_add_probe(trackerSrc, GST_PAD_PROBE_TYPE_BUFFER, getResultsProb, &output, nullptr);
    gst_object_unref(trackerSrc);

    GstBus *bus = gst_element_get_bus(pipeline);
    RunState state{loop, false};
    gst_bus_add_watch(bus, busCallback, &state);

    // If the start fails, the reason arrives as an error message on the bus.
    gst_element_set_state(pipeline, GST_STATE_PLAYING);
    const guint sigInt = g_unix_signal_add(SIGINT, stopCallback, loop);
    const guint sigTerm = g_unix_signal_add(SIGTERM, stopCallback, loop);
    g_main_loop_run(loop);
    g_source_remove(sigInt);
    g_source_remove(sigTerm);

    // The watch points at the local state, so it must not outlive this function.
    gst_bus_remove_watch(bus);
    gst_object_unref(bus);
    return !state.failed;
}

App::~App() {
    if (pipeline) {
        gst_element_set_state(pipeline, GST_STATE_NULL);
        gst_object_unref(pipeline);
    }
    if (ready) gst_object_unref(tiler);
    g_main_loop_unref(loop);
}
