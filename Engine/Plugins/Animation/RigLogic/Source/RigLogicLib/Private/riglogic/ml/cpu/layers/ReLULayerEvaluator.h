// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "riglogic/TypeDefs.h"
#include "riglogic/ml/cpu/layers/LayerEvaluator.h"
#include "riglogic/system/simd/SIMD.h"
#include "riglogic/utils/Macros.h"

namespace rl4 {

namespace ml {

namespace cpu {

template<typename TFVec>
struct ReLUActivationFunction {

    void operator()(TFVec& sum, const float* /*unused*/) {
        const TFVec zero{};
        const TFVec mask = (sum < zero);
        sum = trimd::andnot(mask, sum);
    }

    void operator()(TFVec& sum1, TFVec& sum2, const float* /*unused*/) {
        const TFVec zero{};
        const TFVec mask1 = (sum1 < zero);
        const TFVec mask2 = (sum2 < zero);
        sum1 = trimd::andnot(mask1, sum1);
        sum2 = trimd::andnot(mask2, sum2);
    }
};

template<typename T, typename TF256, typename TF128>
class ReLULayerEvaluator : public LayerEvaluator<T> {
public:
    void calculate(const NeuralNetLayer& layer,
                   ConstArrayView<float> inputs,
                   ArrayView<float> outputs,
                   std::uint16_t lod) const override {
        calculateBlock4<T, TF256, TF128, ReLUActivationFunction>(layer, inputs, outputs, lod);
    }
};

}  // namespace cpu

}  // namespace ml

}  // namespace rl4
