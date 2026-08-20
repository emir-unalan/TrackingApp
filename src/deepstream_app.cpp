
#include <gst/gst.h>
#include <glib.h>
#include <iostream>


int main(int argc, char *argv[]) {
    gst_init(&argc, &argv);
    if (argc < 2)
    {
        std::cerr << "Kullanım: " << argv[0] << " <video dosyası>" << std::endl;
        return -1;
    }
    const std::string inputPath = argv[1];

    GMainLoop *loop = g_main_loop_new(nullptr, FALSE);
    GstElement *pipeline = gst_pipeline_new ("deepstream-pipeline");

    GstElement *source = gst_element_factory_make ("filesrc", "source");
    g_object_set(G_OBJECT(source), "uri", inputPath.c_str(), nullptr);
    GstElement *decoder = gst_element_factory_make("decodebin", "decoder");
    GstElement *decQ = gst_element_factory_make ("queue", "dec_q");
    GstElement *streammux = gst_element_factory_make("nvstreammux","streammux");
    g_object_set(G_OBJECT(streammux),
        "width", 1920,
        "height", 1080,
        "batch-size", 1,
        "batched-push-timeout", 40000,
        nullptr);
    GstElement *pgie = gst_element_factory_make("nvinfer", "pgie");
    g_object_set(G_OBJECT(pgie), "config_file_path","../configs/config_infer_primary_yolo11.txt",nullptr);
    GstElement *osd = gst_element_factory_make("nvosd","osd");
    GstElement *osdQ = gst_element_factory_make("queue","osd_q");
    GstElement *sink = gst_element_factory_make("nveglglessink","sink");
    g_object_set(G_OBJECT(sink), "sync", FALSE, "qos", FALSE, nullptr);

    if (!pipeline || !source || !decoder || !decQ || !streammux || !pgie || !osd || !osdQ || !sink) {
        std::cerr << "Pipeline or elements could not be created."<< std::endl;
    }

    // TODO: buraya hata izleyici eklenecek bus msg callback vs

    gst_bin_add_many(GST_BIN(pipeline), source, decoder, decQ, streammux, pgie, osd, osdQ, sink, nullptr);
    // TODO: pad-added ekle decQ için
    if (!gst_element_link(source, decoder)) {
        std::cerr<<"Linkage error source --> decoder."<<std::endl;
        gst_object_unref(pipeline);
        return -1;
    }

    if (!gst_element_link_many(streammux, pgie, osd, osdQ, sink, nullptr)) {
        std::cerr<<"Linkage error nvstreammux --> nvinfer --> nvosd --> queue --> nveglglessink."<<std::endl;
        gst_object_unref(pipeline);
        return -1;
    }

    gst_element_set_state(pipeline, GST_STATE_PLAYING);
    g_main_loop_run(loop);

    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(pipeline);
    g_main_loop_unref(loop);

    return 0;
}

