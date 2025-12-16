// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "riglogic/TypeDefs.h"
#include "riglogic/ml/cpu/layers/LayerEvaluator.h"
#include "riglogic/utils/Macros.h"

namespace rl4 {

namespace ml {

namespace cpu {

template<typename TFVec>
struct LinearActivationFunction {

    void operator()(TFVec& /*unused*/, const float* /*unused*/) {
    }

    void operator()(TFVec& /*unused*/, TFVec& /*unused*/, const float* /*unused*/) {
    }
};

template<typename T, typename TF256, typename TF128>
class LinearLayerEvaluator : public LayerEvaluator<T> {
public:
    void calculate(const NeuralNetLayer& layer,
                   ConstArrayView<float> inputs,
                   ArrayView<float> outputs,
                   std::uint16_t lod) const override {
        calculateBlock4<T, TF256, TF128, LinearActivationFunction>(layer, inputs, outputs, lod);
    }
};

}  // namespace cpu

}  // namespace ml

}  // namespace rl4
