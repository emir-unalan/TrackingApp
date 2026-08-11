/*
 * deepstream_app.cpp
 * -----------------------------------------------------------------------
 * Bu dosya, JetsonApp/main.cpp'nin DeepStream tarafındaki karşılığı.
 *
 * main.cpp'de sen elle şunu yapıyordun:
 *   while (kare oku) { preprocess -> inference -> postprocess -> çiz -> göster }
 *
 * DeepStream'de bunun karşılığı bir GStreamer PIPELINE kurmak:
 *   source -> nvvideoconvert -> nvstreammux -> nvinfer -> nvtracker
 *          -> nvdsosd -> sink
 * ve bu pipeline'ı bir "main loop" ile döndürmek. Kare kare senin elle
 * kontrol ettiğin akışı, burada GStreamer'ın kendi event-driven
 * mimarisi yönetiyor.
 *
 * Bu dosya bilinçli olarak İSKELET: her element'i oluşturma/bağlama
 * adımını ve NEDEN orada olduğunu yorumla anlatıyoruz, ama senin
 * deneyip test ederek dolduracağın (kaynak tipi, config yolu,
 * hata kontrolü) kısımları TODO olarak bıraktık.
 * -----------------------------------------------------------------------
 */

#include <gst/gst.h>
#include <glib.h>
#include <iostream>

// DeepStream metadata erişimi için (nvdsosd'nin kutuları çizebilmesi,
// veya ileride kendi kodunla metadata okumak istersen).
// #include "gstnvdsmeta.h"  // TODO: nvinfer çıktısını kendi kodunla okumak
                              // istersen bu header'ı ve bir probe fonksiyonu ekle.

// Pipeline'da bir hata oluşursa veya stream biterse çağrılır.
static gboolean busCallback(GstBus *bus, GstMessage *msg, gpointer data)
{
    GMainLoop *loop = static_cast<GMainLoop *>(data);

    switch (GST_MESSAGE_TYPE(msg))
    {
    case GST_MESSAGE_EOS:
        std::cout << "[deepstreamApp] Stream sonu (EOS)." << std::endl;
        g_main_loop_quit(loop);
        break;

    case GST_MESSAGE_ERROR:
    {
        GError *err = nullptr;
        gchar *debugInfo = nullptr;
        gst_message_parse_error(msg, &err, &debugInfo);
        std::cerr << "[deepstreamApp] HATA: " << err->message << std::endl;
        if (debugInfo)
            std::cerr << "  Detay: " << debugInfo << std::endl;
        g_clear_error(&err);
        g_free(debugInfo);
        g_main_loop_quit(loop);
        break;
    }

    default:
        break;
    }
    return TRUE;
}

// decodebin, dosyayı açıp içindeki stream'leri (video, varsa audio) tespit
// ettikten SONRA her biri için bir "pad-added" sinyali yayınlar. Bizim
// yapmamız gereken: bu sinyali dinleyip, gelen pad video ise onu
// decoderQueue'nun (sabit) sink pad'ine bağlamak. decoderQueue -> streammux
// bağlantısı zaten main() içinde, pipeline kurulurken statik olarak
// yapılıyor — burada sadece decodebin'in dinamik çıkışını o queue'ya
// veriyoruz, streammux'ın request pad'iyle bu fonksiyon hiç uğraşmıyor.
static void onPadAdded(GstElement *decoder, GstPad *newPad, gpointer data)
{
    GstElement *decoderQueue = static_cast<GstElement *>(data);

    GstCaps *caps = gst_pad_get_current_caps(newPad);
    if (!caps)
        caps = gst_pad_query_caps(newPad, nullptr);
    GstStructure *str = gst_caps_get_structure(caps, 0);
    const gchar *mediaType = gst_structure_get_name(str);

    // decodebin dosyada audio track de bulursa onun için de bir pad
    // açar — bizi ilgilendirmiyor, sadece video'yu bağlıyoruz.
    if (!g_str_has_prefix(mediaType, "video"))
    {
        std::cout << "[deepstreamApp] Video olmayan pad atlandı: " << mediaType << std::endl;
        gst_caps_unref(caps);
        return;
    }
    gst_caps_unref(caps);

    // queue'nun sink pad'i statiktir (streammux'ın aksine) — normal
    // gst_element_get_static_pad ile alınır.
    GstPad *sinkPad = gst_element_get_static_pad(decoderQueue, "sink");
    if (!sinkPad)
    {
        std::cerr << "[deepstreamApp] decoderQueue'nun sink pad'i alınamadı." << std::endl;
        return;
    }

    if (gst_pad_is_linked(sinkPad))
    {
        std::cerr << "[deepstreamApp] decoderQueue sink zaten bağlı, atlanıyor." << std::endl;
        gst_object_unref(sinkPad);
        return;
    }

    if (gst_pad_link(newPad, sinkPad) != GST_PAD_LINK_OK)
    {
        std::cerr << "[deepstreamApp] decoder pad'i decoderQueue'ya bağlanamadı." << std::endl;
    }
    else
    {
        std::cout << "[deepstreamApp] decoder -> decoderQueue bağlandı." << std::endl;
    }

    gst_object_unref(sinkPad);
}

int main(int argc, char *argv[])
{
    gst_init(&argc, &argv);

    // TODO: Şimdilik komut satırından video dosyası yolu al (filesrc ile
    // test etmek, kamera kurulumuyla uğraşmadan pipeline mantığını
    // doğrulamanın en hızlı yolu). JetsonApp'teki test.jpg/video.mkv'yi
    // buraya kaynak olarak verebilirsin.
    if (argc < 2)
    {
        std::cerr << "Kullanım: " << argv[0] << " <video dosyası veya kamera device>" << std::endl;
        return -1;
    }
    const std::string inputPath = argv[1];

    GMainLoop *loop = g_main_loop_new(nullptr, FALSE);

    // ---------------------------------------------------------------
    // Pipeline ve element'lerin oluşturulması.
    // Her gst_element_factory_make çağrısı, GStreamer'ın kayıtlı
    // plugin'lerinden birini örnekler. DeepStream kurulumu, nvinfer,
    // nvstreammux, nvdsosd gibi element'leri GStreamer'ın plugin
    // registry'sine zaten ekliyor (deepstream-app --version-all ile
    // hangi plugin'lerin kayıtlı olduğunu görebilirsin).
    // ---------------------------------------------------------------
    GstElement *pipeline = gst_pipeline_new("deepstream-jetsonapp-pipeline");

    // TODO: filesrc + decodebin (dosya için) ya da nvarguscamerasrc/v4l2src
    // (canlı kamera için) — ikisi arasında geçiş kolay olsun diye burada
    // basit bir filesrc + decodebin ile başlaman öneriliyor.
    GstElement *source = gst_element_factory_make("filesrc", "file-source");
    GstElement *decoder = gst_element_factory_make("decodebin", "decoder");

    // queue: decoder ve streammux'ı ayrı thread'lere ayırır. Bunsuz,
    // decodebin'in "pad-added" callback'i içinde yaptığımız pad-link
    // işlemi doğrudan streammux'ın thread'iyle senkron çalışır — decoder
    // bir kare daha çözerken streammux/nvinfer henüz öncekini işlemeyi
    // bitirmemişse decoder thread'i bloke olur. queue, aradaki tampon
    // sayesinde bu iki thread'i birbirinden bağımsız hızda çalıştırır.
    // (Trace'inde gördüğün futex'lerin bir kısmı tam bu türden bir
    // doğrudan handoff'tan kaynaklanıyor olabilir.)
    GstElement *decoderQueue = gst_element_factory_make("queue", "decoder-queue");

    // nvstreammux: DeepStream'in batch'leme element'i. Tek kaynakla bile
    // (batch-size=1) nvinfer'in beklediği "NvBufSurface" formatına
    // dönüştürmek için ZORUNLU bir ara katman.
    GstElement *streammux = gst_element_factory_make("nvstreammux", "stream-muxer");

    // nvinfer: TensorRT engine'ini çalıştıran element. Config dosyasını
    // (configs/config_infer_primary_yolo11.txt) buradan okuyacak.
    GstElement *pgie = gst_element_factory_make("nvinfer", "primary-inference");

    // nvdsosd: nvinfer'in bulduğu kutuları/etiketleri kareye çizer.
    GstElement *nvosd = gst_element_factory_make("nvdsosd", "onscreen-display");

    // TODO: Jetson'da ekran çıkışı için nveglglessink kullanışlı; headless
    // çalışıyorsan (SSH üzerinden) fakesink ile pipeline'ı doğrula, sonra
    // gerçek sink'e geç.
    // sync=false: sink'i video'nun kendi zaman damgasına göre bekletme,
    // pipeline'ı olabildiğince hızlı çalıştır (benchmark/FPS ölçümü için
    // doğru ayar — gerçek zamanlı bir izleme uygulaması yapıyor olsaydık
    // TRUE kalırdı). qos=0: geç kalan kareler için "atla" sinyali üretme,
    // bu da gereksiz ek senkronizasyon trafiğini keser.
    GstElement *sink = gst_element_factory_make("nveglglessink", "video-renderer");
    g_object_set(G_OBJECT(sink), "sync", FALSE, "qos", FALSE, nullptr);

    // nvosd -> sink arasına da aynı gerekçeyle bir queue: çizim (CPU/GPU
    // karışık bir iş) ile ekrana basma/senkronizasyon işini ayrı
    // thread'lere böler.
    GstElement *osdQueue = gst_element_factory_make("queue", "osd-queue");

    if (!pipeline || !source || !decoder || !decoderQueue || !streammux || !pgie || !nvosd || !osdQueue || !sink)
    {
        std::cerr << "[deepstreamApp] Bir veya birden fazla element oluşturulamadı." << std::endl;
        return -1;
    }

    // ---------------------------------------------------------------
    // Element özellikleri
    // ---------------------------------------------------------------
    g_object_set(G_OBJECT(source), "location", inputPath.c_str(), nullptr);

    // nvstreammux için genişlik/yükseklik/batch-size ayarları — config
    // dosyandaki infer-dims ile tutarlı olmalı.
    g_object_set(G_OBJECT(streammux),
                 "width", 1280,   // TODO: kaynağının gerçek çözünürlüğüyle güncelle
                 "height", 720,
                 "batch-size", 1,
                 "batched-push-timeout", 40000,
                 nullptr);

    // nvinfer'e config dosyasının yolunu veriyoruz — modelin nasıl
    // çalışacağına dair her şey (onnx yolu, precision, custom parser)
    // buradan değil, o dosyadan okunuyor.
    g_object_set(G_OBJECT(pgie),
                 "config-file-path", "../configs/config_infer_primary_yolo11.txt",
                 nullptr);

    // ---------------------------------------------------------------
    // Bus: pipeline'daki hata/EOS mesajlarını dinlemek için.
    // ---------------------------------------------------------------
    GstBus *bus = gst_pipeline_get_bus(GST_PIPELINE(pipeline));
    gst_bus_add_watch(bus, busCallback, loop);
    gst_object_unref(bus);

    // ---------------------------------------------------------------
    // Element'leri pipeline'a ekle.
    // ---------------------------------------------------------------
    gst_bin_add_many(GST_BIN(pipeline), source, decoder, decoderQueue, streammux,
                      pgie, nvosd, osdQueue, sink, nullptr);

    // ---------------------------------------------------------------
    // Bağlantılar (linking).
    //
    // decodebin'in çıkışı dinamik (pad-added sinyali ile runtime'da
    // ortaya çıkıyor), bu yüzden source->decoder statik bağlanabilir ama
    // decoder->decoderQueue bağlantısını yukarıdaki onPadAdded callback'i
    // yapacak — burada sadece sinyale abone oluyoruz, henüz pad yok.
    // ---------------------------------------------------------------
    g_signal_connect(decoder, "pad-added", G_CALLBACK(onPadAdded), decoderQueue);

    if (!gst_element_link(source, decoder))
    {
        std::cerr << "[deepstreamApp] source -> decoder bağlanamadı." << std::endl;
        return -1;
    }

    // decoder -> decoderQueue burada YOK: o bağlantı onPadAdded içinde,
    // pipeline PLAYING durumuna geçtikten ve decodebin dosyayı gerçekten
    // okumaya başladıktan sonra kurulacak.
    //
    // decoderQueue -> streammux bağlantısını BİLEREK gst_element_link_many
    // ile değil, elle yapıyoruz: nvstreammux'ın sink pad'i "sink_%u"
    // request şablonundan geliyor ve gst_element_link'in otomatik uyumlu
    // pad bulma mantığı bu tür request-pad-only element'lerde güvenilir
    // çalışmıyor (resmi DeepStream örneklerinin de streammux'a hep elle
    // pad isteyerek bağlanmasının nedeni bu). onPadAdded'de zaten aynı
    // deseni kullandık, burada tekrarlıyoruz.
    GstPad *queueSrcPad = gst_element_get_static_pad(decoderQueue, "src");
    GstPad *streammuxSinkPad = gst_element_request_pad_simple(streammux, "sink_0");
    if (!queueSrcPad || !streammuxSinkPad ||
        gst_pad_link(queueSrcPad, streammuxSinkPad) != GST_PAD_LINK_OK)
    {
        std::cerr << "[deepstreamApp] decoderQueue -> streammux (sink_0) bağlanamadı." << std::endl;
        return -1;
    }
    gst_object_unref(queueSrcPad);
    gst_object_unref(streammuxSinkPad);

    // streammux'tan sonrası (pgie, nvosd, osdQueue, sink) hepsi sabit
    // pad'li normal element'ler — bunlar için otomatik link_many güvenli.
    if (!gst_element_link_many(streammux, pgie, nvosd, osdQueue, sink, nullptr))
    {
        std::cerr << "[deepstreamApp] streammux -> pgie -> nvosd -> osdQueue -> sink bağlanamadı." << std::endl;
        return -1;
    }

    // ---------------------------------------------------------------
    // Pipeline'ı çalıştır.
    // ---------------------------------------------------------------
    std::cout << "[deepstreamApp] Pipeline başlatılıyor..." << std::endl;
    gst_element_set_state(pipeline, GST_STATE_PLAYING);

    g_main_loop_run(loop);

    // ---------------------------------------------------------------
    // Temizlik.
    // ---------------------------------------------------------------
    std::cout << "[deepstreamApp] Kapatılıyor." << std::endl;
    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(GST_OBJECT(pipeline));
    g_main_loop_unref(loop);

    return 0;
}