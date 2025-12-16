// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "riglogic/TypeDefs.h"
#include "riglogic/types/Extent.h"
#include "riglogic/types/PaddedBlockView.h"
#include "riglogic/types/bpcm/FloatArray.h"

namespace rl4 {

namespace ml {

namespace cpu {

struct PolyMatrix {
    Extent original;
    Extent padded;
    Vector<PaddedBlockView> rows;
    PaddedBlockView cols;
    FloatArray fp;

    explicit PolyMatrix(MemoryResource* memRes) :
        original{},
        padded{},
        rows{memRes},
        cols{},
        fp{memRes} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive(original, padded, rows, cols, fp);
    }
};

struct NeuralNetLayer {
    PolyMatrix weights;
    PolyMatrix biases;
    Vector<float> activationFunctionParameters;
    dna::ActivationFunction activationFunction;

    explicit NeuralNetLayer(MemoryResource* memRes) :
        weights{memRes},
        biases{memRes},
        activationFunctionParameters{memRes},
        activationFunction{} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive(weights, biases, activationFunctionParameters, activationFunction);
    }
};

struct NeuralNet {
    Vector<NeuralNetLayer> layers;
    std::uint32_t maskIndex;

    NeuralNet(MemoryResource* memRes) :
        layers{memRes},
        maskIndex{} {
    }

    NeuralNet(Vector<NeuralNetLayer>&& layers_, std::uint32_t maskIndex_) :
        layers{std::move(layers_)},
        maskIndex{maskIndex_} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive(layers, maskIndex);
    }
};

}  // namespace cpu

}  // namespace ml

}  // namespace rl4
