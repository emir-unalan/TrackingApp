#include <gst/gst.h>
#include <glib.h>
#include <iostream>
#include "gstnvdsmeta.h"
#include "nvdsmeta.h"
#include "Source.h"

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

int main(int argc, char *argv[]) {
    gst_init(&argc, &argv);
    if (argc < 2)
    {
        std::cerr << "[Tracking App] Kullanım: " << argv[0] << " <video dosyası>" << std::endl;
        return -1;
    }
    const std::string inputPath = argv[1];
    GstElement *sink = nullptr;
    std::cout<<argc<<std::endl;
    if (argc >= 3 && (std::string(argv[2]) == "--fakesink" || std::string(argv[2]) == "-fs")) {
        std::cout<<"[Tracking App] Mode: HEADLESS."<<std::endl;
        sink = gst_element_factory_make("fakesink","video-renderer");
    } else {
        sink = gst_element_factory_make("nveglglessink", "video-renderer");
    }
    //sink = gst_element_factory_make("udpsink" , "video-renderer");

    GMainLoop *loop = g_main_loop_new(nullptr, FALSE);
    GstElement *pipeline = gst_pipeline_new ("deepstream-pipeline");

    GstElement *source2 = gst_element_factory_make ("filesrc", "file-source");
    GstElement *decoder2 = gst_element_factory_make("decodebin", "decoder2");
    GstElement *decQ2 = gst_element_factory_make("queue","dec_q2");
    GstElement *source = gst_element_factory_make("nvarguscamerasrc", "source");
    GstElement *decoder = gst_element_factory_make("decodebin", "decoder");
    GstElement *decQ = gst_element_factory_make ("queue", "dec_q");
    GstElement *streammux = gst_element_factory_make("nvstreammux","stream-muxer");
    GstElement *pgie = gst_element_factory_make("nvinfer", "pgie");
    GstElement *tracker = gst_element_factory_make("nvtracker", "tracker");
    GstElement *tiler = gst_element_factory_make("nvmultistreamtiler", "tiler");
    GstElement *osd = gst_element_factory_make("nvdsosd","osd");
    GstElement *osdQ = gst_element_factory_make("queue","osd_q");

    if (!pipeline || !source || !decoder || !decQ || !streammux || !pgie || !tracker || !tiler || !osd || !osdQ || !sink || !source2 || !decoder2 || !decQ2) {
        std::cerr << "[Tracking App] Pipeline or elements could not be created."<< std::endl;
    }

    g_object_set(G_OBJECT(source2), "location", inputPath.c_str(), nullptr);
    //g_object_set(G_OBJECT(source), "port", 12346, nullptr);
    g_object_set(G_OBJECT(source), "sensor-id", 0, nullptr);
    g_object_set(G_OBJECT(streammux),
        "width", 1920,
        "height", 1080,
        "batch-size", 2,
        "batched-push-timeout", 40000,
    nullptr);
    g_object_set(G_OBJECT(pgie), "config_file_path","../configs/config_infer_primary_yolo11.txt",nullptr);
    g_object_set(G_OBJECT(sink), "sync", FALSE, "qos", FALSE, nullptr);
    g_object_set(G_OBJECT(tracker), "tracker-width", 960, "tracker-height", 544, "ll-lib-file","/opt/nvidia/deepstream/deepstream/lib/libnvds_nvmultiobjecttracker.so", "ll-config-file", "/opt/nvidia/deepstream/deepstream/samples/configs/deepstream-app/config_tracker_NvDCF_perf.yml",nullptr);
    g_object_set(G_OBJECT(tiler),
        "rows", 1,
        "columns", 2,
        "width", 1280,
        "height", 720,
        nullptr);

    GstBus *bus = gst_element_get_bus(pipeline);
    gst_bus_add_watch(bus, busCallback, loop);
    gst_object_unref(bus);

    gst_bin_add_many(GST_BIN(pipeline), source, decoder, decQ, streammux, pgie, tracker, tiler, osd, osdQ, sink, source2, decoder2, decQ2, nullptr);

    g_signal_connect(decoder, "pad-added", G_CALLBACK(padAddedCallback), decQ);
    g_signal_connect(decoder2, "pad-added", G_CALLBACK(padAddedCallback), decQ2);
    if (!gst_element_link(source, decoder)) {
        std::cerr<<"[Tracking App] Linkage error source --> decoder."<<std::endl;
        gst_object_unref(pipeline);
        return -1;
    }

    if (!gst_element_link(source2, decoder2)) {
        std::cerr<<"[Tracking App] Linkage error source2 --> decoder2."<<std::endl;
        gst_object_unref(pipeline);
        return -1;
    }

    GstPad *decQSrc = gst_element_get_static_pad(decQ, "src");
    GstPad *decQSrc2 = gst_element_get_static_pad(decQ2, "src");
    GstPad *muxSink = gst_element_request_pad_simple(streammux, "sink_0");
    GstPad *muxSink2 = gst_element_request_pad_simple(streammux, "sink_1");

    if (!decQSrc || !muxSink || !decQSrc2 || ! muxSink2) {
        std::cerr<<"[Tracking App] decoderQueue or nvstreammux could not be created."<<std::endl;
        gst_object_unref(decQSrc);
        gst_object_unref(muxSink);
        gst_object_unref(decQSrc2);
        gst_object_unref(muxSink2);
        gst_object_unref(pipeline);
        return -1;
    }

    if (gst_pad_link(decQSrc, muxSink) != GST_PAD_LINK_OK) {
        std::cerr<<"[Tracking App] decoderQueue --> streammux linkage failed."<<std::endl;
        gst_object_unref(decQSrc);
        gst_object_unref(muxSink);
        gst_object_unref(pipeline);
        return -1;
    }

    if (gst_pad_link(decQSrc2, muxSink2) != GST_PAD_LINK_OK) {
        std::cerr<<"[Tracking App] decoderQueue2 --> streammux linkage failed."<<std::endl;
        gst_object_unref(decQSrc2);
        gst_object_unref(muxSink2);
        gst_object_unref(pipeline);
        return -1;
    }

    gst_object_unref(decQSrc);
    gst_object_unref(muxSink);
    gst_object_unref(muxSink2);
    gst_object_unref(decQSrc2);

    if (!gst_element_link_many(streammux, pgie, tracker, tiler, osd, osdQ, sink, nullptr)) {
        std::cerr<<"[Tracking App] Linkage error nvstreammux --> nvinfer --> nvtracker --> nvmultistreamtiler --> nvosd --> queue --> nveglglessink."<<std::endl;
        gst_object_unref(pipeline);
        return -1;
    }

    GstPad *osdQSinkPad = gst_element_get_static_pad(osdQ, "sink");
    gst_pad_add_probe(osdQSinkPad, GST_PAD_PROBE_TYPE_BUFFER, getResultsProb, nullptr, nullptr);
    gst_object_unref(osdQSinkPad);

    gst_element_set_state(pipeline, GST_STATE_PLAYING);
    g_main_loop_run(loop);

    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(pipeline);
    g_main_loop_unref(loop);

    return 0;
}

