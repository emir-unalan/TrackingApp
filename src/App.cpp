//
// Created by flood on 9/13/26.
//

#include "App.h"
#include <iostream>
#include <vector>
#include "gstnvdsmeta.h"
#include "nvdsmeta.h"

static gboolean busCallback(GstBus *bus, GstMessage *msg, gpointer data) {
    auto *loop = static_cast<GMainLoop *>(data);
    switch (GST_MESSAGE_TYPE(msg)) {
        case GST_MESSAGE_EOS:
            std::cout<<"[Tracking App] End-of-Stream (EOS) Reached."<<std::endl;
            g_main_loop_quit(loop);
            break;
        case GST_MESSAGE_ERROR:
            GError *err;
            gst_message_parse_error(msg, &err, nullptr);
            g_printerr("[Tracking App] Error in %s : %s\n", GST_OBJECT_NAME(msg->src) ,err->message);
            std::cerr<<"[Tracking App] "<<std::endl;
            g_clear_error(&err);
            g_main_loop_quit(loop);
            break;
        default:
            break;
    }

    return TRUE;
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

static GstPadProbeReturn getResultsProb(GstPad *pad, GstPadProbeInfo *info, gpointer u_data) {

    GstBuffer *buf = static_cast<GstBuffer *>(info->data);
    NvDsBatchMeta *batch_meta = gst_buffer_get_nvds_batch_meta(buf);
    if (!batch_meta) return GST_PAD_PROBE_OK;

    for (NvDsMetaList *frame=batch_meta->frame_meta_list; frame != nullptr; frame = frame->next) {
        NvDsFrameMeta *frame_meta = static_cast<NvDsFrameMeta *>(frame->data);

        std::cout<<"[Tracking App] Tracking Info for Frame:"<<std::endl;

        for (NvDsMetaList *obj = frame_meta->obj_meta_list; obj != nullptr; obj = obj->next) {
            NvDsObjectMeta *obj_meta = (NvDsObjectMeta *)(obj->data);

            guint64 tracking_id = obj_meta->object_id;
            gint class_idx = obj_meta->class_id;
            gfloat conf = obj_meta->confidence;

            std::cout << "Object ID: " << tracking_id
                      << " | Label: " << obj_meta->obj_label
                      << " | Confidence: " << conf << std::endl;
        }
    }

    return GST_PAD_PROBE_OK;
}

App::App() {
    sourceCount = 0;
    loop = g_main_loop_new(nullptr, FALSE);
    pipeline = gst_pipeline_new ("deepstream-pipeline");

    streammux = gst_element_factory_make("nvstreammux","stream-muxer");
    pgie = gst_element_factory_make("nvinfer", "pgie");
    tracker = gst_element_factory_make("nvtracker", "tracker");
    tiler = gst_element_factory_make("nvmultistreamtiler", "tiler");
    osd = gst_element_factory_make("nvdsosd","osd");
    osdQ = gst_element_factory_make("queue","osd_q");
    sink = gst_element_factory_make("nveglglessink","sink");

    if (!pipeline || !streammux || !pgie || !tracker || !tiler || !osd || !osdQ || !sink) {
        std::cerr<<"[Tracking App] ERROR: Some elements could not be created."<<std::endl;
        return;
    }

    g_object_set(G_OBJECT(streammux),
        "width", 1920,
        "height", 1080,
        "batched-push-timeout", 40000,
        nullptr);
    g_object_set(G_OBJECT(pgie), "config_file_path","../configs/config_infer_primary_yolo11.txt",nullptr);
    g_object_set(G_OBJECT(sink), "sync", FALSE, "qos", FALSE, nullptr);
    g_object_set(G_OBJECT(tracker),
        "tracker-width", 960,
        "tracker-height", 544,
        "ll-lib-file","/opt/nvidia/deepstream/deepstream/lib/libnvds_nvmultiobjecttracker.so",
        "ll-config-file", "/opt/nvidia/deepstream/deepstream/samples/configs/deepstream-app/config_tracker_NvDCF_perf.yml",
        nullptr);

    gst_bin_add_many (GST_BIN(pipeline), streammux, pgie, tracker, osd, osdQ, sink, nullptr);
}

bool App::addSource(Source& source) {
    sourceCount++;

    gchar decName[16], decQName[16];
    g_snprintf(decName, 15, "decoder_%u", sourceCount);
    g_snprintf(decQName, 15, "decque_%u", sourceCount);

    GstElement* decoder = gst_element_factory_make("decodebin",decName);
    GstElement* decQ = gst_element_factory_make("queue",decQName);

    gst_bin_add(GST_BIN(pipeline), source);
    gst_bin_add_many (GST_BIN(pipeline), decoder, decQ, nullptr);
    g_signal_connect(decoder, "pad-added", G_CALLBACK(padAddedCallback), decQ);
    if (!gst_element_link(source, decoder)) {
        std::cerr<<"[Tracking App] Linkage error source --> decoder."<<std::endl;
        gst_object_unref(pipeline);
        return false;
    }
    sources.push_back(decQ);

    return true;
}

void App::setTiler(int width, int height, int row, int col) {
    if (sourceCount > row*col) {
        std::cerr<<"[Tracking App] ERROR: The source count is too large for this row and column options."<<std::endl;
        return;
    }
    g_object_set(G_OBJECT(tiler),"width", width, "height", height, "rows", row, "columns", col, nullptr);

}


void App::run() {
    // If sourceCount greater than 1, we have to add tiler to pipeline.
    // Else, we will unref tiler for best memory usage.

    if (sourceCount>1) gst_bin_add(GST_BIN(pipeline), tiler);
    else gst_object_unref(tiler);

    g_object_set(G_OBJECT(streammux),"batch-size", sourceCount, nullptr);

    int cnt=0;
    for (auto source : sources) {
        gchar pad_name[16];
        g_snprintf(pad_name, 15, "sink_%u", cnt);
        GstPad *decQSrc = gst_element_get_static_pad(source, "src");
        GstPad *muxSink = gst_element_request_pad_simple(streammux, pad_name);
        if (!muxSink || !decQSrc) {
            std::cerr<<"[Tracking App] Pads not found for Decoder Queue or Streammux."<<std::endl;
            gst_object_unref(muxSink);
            gst_object_unref(decQSrc);
            return;
        }

        if (gst_pad_link(decQSrc, muxSink) != GST_PAD_LINK_OK) {
            std::cerr<<"[Tracking App] decoderQueue --> streammux linkage failed."<<std::endl;
            gst_object_unref(decQSrc);
            gst_object_unref(muxSink);
            return;
        }

        gst_object_unref(muxSink);
        gst_object_unref(decQSrc);
        cnt++;
    }

    if (sourceCount>1) {
        if (!gst_element_link_many(streammux, pgie, tracker, tiler, osd, osdQ, sink, nullptr)) {
            std::cerr<<"[Tracking App] Linkage error nvstreammux --> nvinfer --> nvtracker --> nvmultistreamtiler --> nvosd --> queue --> nveglglessink."<<std::endl;
            return;
        }
    }
    else {
        if (!gst_element_link_many(streammux, pgie, tracker, osd, osdQ, sink, nullptr)) {
            std::cerr<<"[Tracking App] Linkage error nvstreammux --> nvinfer --> nvtracker --> nvmultistreamtiler --> nvosd --> queue --> nveglglessink."<<std::endl;
            return;
        }
    }

    GstPad *osdQSinkPad = gst_element_get_static_pad(osdQ, "sink");
    gst_pad_add_probe(osdQSinkPad, GST_PAD_PROBE_TYPE_BUFFER, getResultsProb, nullptr, nullptr);
    gst_object_unref(osdQSinkPad);

    GstBus *bus = gst_element_get_bus(pipeline);
    gst_bus_add_watch(bus, busCallback, loop);
    gst_object_unref(bus);

    gst_element_set_state(pipeline, GST_STATE_PLAYING);
    g_main_loop_run(loop);
}

App::~App() {
    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(pipeline);
    g_main_loop_unref(loop);
}