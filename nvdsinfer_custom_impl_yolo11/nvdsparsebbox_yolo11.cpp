/*
 * NvDsInferParseCustomYolo11
 * -----------------------------------------------------------------------
 * Bu dosyanın amacı: JetsonApp/postprocess.cu içinde GPU kernel'i olarak
 * yazdığın decode + NMS mantığının, DeepStream'in nvinfer element'inin
 * anlayacağı bir CPU fonksiyonu haline getirilmiş hali.
 *
 * ÖNEMLİ FARK: Burası bir CUDA kernel'i DEĞİL. nvinfer, TensorRT engine'i
 * çalıştırıp ham çıktı tensor'ünü GPU->CPU kopyaladıktan SONRA bu
 * fonksiyonu tek seferde, düz C++ olarak çağırıyor. Yani senin
 * preprocess.cu/postprocess.cu'daki paralellik burada yok — ama tek
 * kare için CPU'da NMS zaten çok pahalı değil.
 *
 * DeepStream bu dosyayı derleyip .so haline getirdikten sonra, config
 * dosyasındaki custom-lib-path ile dlopen edip, parse-bbox-func-name ile
 * belirtilen bu fonksiyonu (aşağıdaki CHECK_CUSTOM_PARSE_FUNC_PROTOTYPE
 * makrosu sayesinde) sembol adına göre bulup çağırıyor.
 * -----------------------------------------------------------------------
 */

#include <algorithm>
#include <vector>
#include <cstring>
#include "nvdsinfer_custom_impl.h"

static const int NUM_CLASSES = 80;          // TODO: toplam class sayısı
static const float CONF_THRESHOLD = 0.65f; // TODO: conf min value
static const float NMS_IOU_THRESHOLD = 0.5f;

struct RawDetection
{
    float x, y, w, h;
    float conf;
    int classId;
};


static float computeIoU(const NvDsInferParseObjectInfo &a, const NvDsInferParseObjectInfo &b)
{
    float x1 = std::max(a.left, b.left);
    float y1 = std::max(a.top, b.top);
    float x2 = std::min(a.left + a.width, b.left + b.width);
    float y2 = std::min(a.top + a.height, b.top + b.height);

    float interW = std::max(0.0f, x2 - x1);
    float interH = std::max(0.0f, y2 - y1);
    float interArea = interW * interH;

    float unionArea = a.width * a.height + b.width * b.height - interArea;
    if (unionArea <= 0.0f)
        return 0.0f;
    return interArea / unionArea;
}

// Çok basit bir NMS — postprocess.cu'daki mantığın CPU karşılığı.
static void applyNMS(std::vector<NvDsInferParseObjectInfo> &detections)
{
    std::sort(detections.begin(), detections.end(),
              [](const NvDsInferParseObjectInfo &a, const NvDsInferParseObjectInfo &b)
              { return a.detectionConfidence > b.detectionConfidence; });

    std::vector<NvDsInferParseObjectInfo> kept;
    std::vector<bool> suppressed(detections.size(), false);

    for (size_t i = 0; i < detections.size(); ++i)
    {
        if (suppressed[i])
            continue;
        kept.push_back(detections[i]);
        for (size_t j = i + 1; j < detections.size(); ++j)
        {
            if (suppressed[j])
                continue;
            if (detections[i].classId != detections[j].classId)
                continue;
            if (computeIoU(detections[i], detections[j]) > NMS_IOU_THRESHOLD)
                suppressed[j] = true;
        }
    }
    detections = kept;
}

/*
 * Ana parser fonksiyonu.
 *
 * outputLayersInfo: TensorRT engine'inin ham çıktı katman(lar)ı — YOLO11
 *   tek çıktı katmanı verir, genelde şekli [1, num_attrs, num_anchors]
 *   veya [1, num_anchors, num_attrs] olur (ONNX export ayarına bağlı —
 *   inference.cpp'de bunu nasıl okuduğuna bak, burada AYNI düzeni
 *   kullanmalısın, yoksa kutular tamamen anlamsız çıkar).
 * networkInfo: input genişlik/yükseklik (config'teki infer-dims ile aynı).
 * detectionParams: config'teki [class-attrs-all] eşikleri buraya gelir.
 * objectList: senin dolduracağın, sonuçta nvdsosd'nin çizeceği kutular.
 */
extern "C" bool NvDsInferParseCustomYolo11(
    std::vector<NvDsInferLayerInfo> const &outputLayersInfo,
    NvDsInferNetworkInfo const &networkInfo,
    NvDsInferParseDetectionParams const &detectionParams,
    std::vector<NvDsInferParseObjectInfo> &objectList)
{
    if (outputLayersInfo.empty()) return false;


    const NvDsInferLayerInfo &output = outputLayersInfo[0];
    const float *rawOutput = reinterpret_cast<const float *>(output.buffer);

    // TODO: Burayı postprocess.cu'daki tensor düzeninle birebir eşleştir.
    // Örnek (YOLO11 tipik ONNX export'u): [1, 4+num_classes, num_anchors]
    // Aşağıdaki değerleri kendi engine'inin gerçek output.dims'inden al —
    // debug için ilk çalıştırmada bu boyutları stderr'e yazdırıp kontrol et.
    const int numAttrs = 4 + NUM_CLASSES; // TODO: doğrula
    const int numAnchors = output.inferDims.numElements / numAttrs; // TODO: doğrula

    std::vector<NvDsInferParseObjectInfo> rawDetections;

    for (int i = 0; i < numAnchors; ++i)
    {
        // TODO: Bu indeksleme, senin postprocess.cu'da HWC/anchor sırasını
        // düzelttiğin bug'la aynı sınıftan bir hata kaynağı olabilir —
        // dikkatli test et. Aşağıdaki [attr][anchor] düzeni bir varsayımdır.
        float cx = rawOutput[0 * numAnchors + i];
        float cy = rawOutput[1 * numAnchors + i];
        float w  = rawOutput[2 * numAnchors + i];
        float h  = rawOutput[3 * numAnchors + i];

        int bestClassId = -1;
        float bestClassConf = 0.0f;
        for (int c = 0; c < NUM_CLASSES; ++c)
        {
            float classConf = rawOutput[(4 + c) * numAnchors + i];
            if (classConf > bestClassConf)
            {
                bestClassConf = classConf;
                bestClassId = c;
            }
        }

        if (bestClassId < 0 || bestClassConf < CONF_THRESHOLD)
            continue;

        NvDsInferParseObjectInfo obj;
        obj.left = cx - w / 2.0f;
        obj.top = cy - h / 2.0f;
        obj.width = w;
        obj.height = h;
        obj.detectionConfidence = bestClassConf;
        obj.classId = static_cast<unsigned int>(bestClassId);
        rawDetections.push_back(obj);
    }

    applyNMS(rawDetections);
    objectList = rawDetections;

    return true;
}


CHECK_CUSTOM_PARSE_FUNC_PROTOTYPE(NvDsInferParseCustomYolo11);