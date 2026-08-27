

#include <algorithm>
#include <vector>
#include <iostream>
#include "nvdsinfer_custom_impl.h"

extern "C" bool NvDsInferParseCustomYolo(
    std::vector<NvDsInferLayerInfo> const &outputLayersInfo,
    NvDsInferNetworkInfo const &networkInfo,
    NvDsInferParseDetectionParams const &detectionParams,
    std::vector<NvDsInferParseObjectInfo> &objectList)
{
    if (outputLayersInfo.empty()) {
        std::cerr << "[NvDsInferParseCustomYolo] Çıktı katmanı bulunamadı." << std::endl;
        return false;
    }

    const NvDsInferLayerInfo &output = outputLayersInfo[0];
    const float *rawOutput = reinterpret_cast<const float *>(output.buffer);
    const NvDsInferDims &dims = output.inferDims;

    const int numClasses = static_cast<int>(detectionParams.numClassesConfigured);

    int attrAxis = -1;
    int numAttrs = -1;
    bool hasObjectness = false;

    for (unsigned int axis = 0; axis < dims.numDims; ++axis) {
        const int size = dims.d[axis];
        if (size == numClasses + 4) {
            attrAxis = static_cast<int>(axis);
            numAttrs = size;
            hasObjectness = false;
            break;
        }
        if (size == numClasses + 5) {
            attrAxis = static_cast<int>(axis);
            numAttrs = size;
            hasObjectness = true;
            break;
        }
    }

    if (attrAxis == -1) {
        std::cerr << "[NvDsInferParseCustomYolo] Output tensor boyutu ("
                  << (dims.numDims > 0 ? dims.d[0] : -1) << "x"
                  << (dims.numDims > 1 ? dims.d[1] : -1)
                  << ") beklenen herhangi bir tür ile "
                  << "eşleşmedi (numClasses=" << numClasses << "). "
                  << "num-detected-classes config'te labels.txt ile tutarlı mı kontrol et."
                  << std::endl;
        return false;
    }

    const int anchorAxis = (attrAxis == 0) ? 1 : 0;
    const int numAnchors = (dims.numDims > 1) ? dims.d[anchorAxis] : 1;
    const bool attrMajor = (attrAxis == 0);
    //std::cout<<numAttrs<<" "<<numAnchors<<std::endl;

    auto valueAt = [&](int attrIdx, int anchorIdx) -> float {
        return attrMajor ? rawOutput[attrIdx * numAnchors + anchorIdx] : rawOutput[anchorIdx * numAttrs + attrIdx];
    };

    const int classOffset = hasObjectness ? 5 : 4;

    std::vector<NvDsInferParseObjectInfo> rawDetections;
    rawDetections.reserve(numAnchors / 8);

    for (int i = 0; i < numAnchors; ++i)
    {
        const float cx = valueAt(0, i);
        const float cy = valueAt(1, i);
        const float w  = valueAt(2, i);
        const float h  = valueAt(3, i);

        const float objectness = hasObjectness ? valueAt(4, i) : 1.0f;

        int bestClassId = -1;
        float bestClassConf = 0.0f;
        for (int c = 0; c < numClasses; ++c)
        {
            const float classConf = valueAt(classOffset + c, i);
            if (classConf > bestClassConf)
            {
                bestClassConf = classConf;
                bestClassId = c;
            }
        }

        if (bestClassId < 0) continue;

        const float finalConf = objectness * bestClassConf;
        const float threshold = detectionParams.perClassPreclusterThreshold.empty() ? 0.25f : detectionParams.perClassPreclusterThreshold[bestClassId];

        if (finalConf < threshold) continue;

        NvDsInferParseObjectInfo obj;
        obj.left = cx - w / 2.0f;
        obj.top = cy - h / 2.0f;
        obj.width = w;
        obj.height = h;
        obj.detectionConfidence = finalConf;
        obj.classId = static_cast<unsigned int>(bestClassId);

        rawDetections.push_back(obj);
    }

    objectList = std::move(rawDetections);

    return true;
}


CHECK_CUSTOM_PARSE_FUNC_PROTOTYPE(NvDsInferParseCustomYolo);
