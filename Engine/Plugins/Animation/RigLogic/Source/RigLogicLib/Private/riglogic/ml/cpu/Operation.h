// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "riglogic/TypeDefs.h"
#include "riglogic/controls/ControlsInputInstance.h"
#include "riglogic/ml/cpu/CPUMachineLearnedBehaviorOutputInstance.h"
#include "riglogic/ml/cpu/NeuralNet.h"
#include "riglogic/ml/cpu/layers/LeakyReLULayerEvaluator.h"
#include "riglogic/ml/cpu/layers/LinearLayerEvaluator.h"
#include "riglogic/ml/cpu/layers/ReLULayerEvaluator.h"
#include "riglogic/ml/cpu/layers/SigmoidLayerEvaluator.h"
#include "riglogic/ml/cpu/layers/TanHLayerEvaluator.h"
#include "riglogic/utils/Extd.h"

namespace rl4 {

namespace ml {

namespace cpu {

enum class OperationType : std::uint16_t {
    MLP,
    WeightedSum8 = 8,
    WeightedSum16 = 16,
    WeightedSum24 = 24,
    WeightedSum32 = 32,
    WeightedSum40 = 40,
    WeightedSum48 = 48,
    WeightedSum56 = 56,
    WeightedSum64 = 64
};

template<typename Archive>
void load(Archive& archive, OperationType& value) {
    std::uint16_t tmp = {};
    archive(tmp);
    value = static_cast<OperationType>(tmp);
}

template<typename Archive>
void save(Archive& archive, OperationType& value) {
    archive(static_cast<std::uint16_t>(value));
}

struct Operation {
    using Pointer = UniqueInstance<Operation>::PointerType;

    virtual ~Operation();

    virtual void execute(std::uint16_t mlTypeIndex,
                         std::uint16_t mlOperationSetIndex,
                         std::uint16_t mlOperationIndex,
                         std::uint16_t lod,
                         ControlsInputInstance* inputs,
                         OutputInstance* intermediateOutputs) const = 0;
    virtual OperationType getOperationType() const = 0;
    virtual void load(terse::BinaryInputArchive<BoundedIOStream>& archive) = 0;
    virtual void save(terse::BinaryOutputArchive<BoundedIOStream>& archive) = 0;
};

struct BaseOperation : Operation {
    Vector<std::uint16_t> inputOperationSetIndices;
    Vector<std::uint16_t> inputOperationIndices;

    explicit BaseOperation(MemoryResource* memRes) :
        inputOperationSetIndices{memRes},
        inputOperationIndices{memRes} {
    }

    explicit BaseOperation(Vector<std::uint16_t>&& inputOperationSetIndices_, Vector<std::uint16_t>&& inputOperationIndices_) :
        inputOperationSetIndices{std::move(inputOperationSetIndices_)},
        inputOperationIndices{std::move(inputOperationIndices_)} {
    }

    ~BaseOperation() override;
};

template<typename T, typename TF256, typename TF128>
struct MLPOperation : BaseOperation {
    NeuralNet neuralNet;
    Vector<typename LayerEvaluator<T>::Pointer> layerEvaluators;
    Vector<std::uint16_t> inputControlIndices;
    Vector<std::uint16_t> outputControlIndices;
    Vector<std::uint16_t> outputCounts;
    Vector<float> defaultValues;

    explicit MLPOperation(MemoryResource* memRes) :
        BaseOperation{memRes},
        neuralNet{memRes},
        layerEvaluators{memRes},
        inputControlIndices{memRes},
        outputControlIndices{memRes},
        outputCounts{memRes},
        defaultValues{memRes} {
    }

    explicit MLPOperation(NeuralNet&& neuralNet_,
                          Vector<std::uint16_t>&& inputOperationSetIndices_,
                          Vector<std::uint16_t>&& inputOperationIndices_,
                          Vector<std::uint16_t>&& inputControlIndices_,
                          Vector<std::uint16_t>&& outputControlIndices_,
                          Vector<std::uint16_t>&& outputCounts_,
                          Vector<float>&& defaultValues_,
                          MemoryResource* memRes) :
        BaseOperation{std::move(inputOperationSetIndices_), std::move(inputOperationIndices_)},
        neuralNet{std::move(neuralNet_)},
        layerEvaluators{memRes},
        inputControlIndices{std::move(inputControlIndices_)},
        outputControlIndices{std::move(outputControlIndices_)},
        outputCounts{std::move(outputCounts_)},
        defaultValues{std::move(defaultValues_)} {

        createLayerEvaluators();
    }

    void execute(std::uint16_t mlTypeIndex,
                 std::uint16_t mlOperationSetIndex,
                 std::uint16_t mlOperationIndex,
                 std::uint16_t lod,
                 ControlsInputInstance* inputs,
                 OutputInstance* intermediateOutputs) const override {
        RL_UNUSED(inputs);
        assert(!neuralNet.layers.empty());
        auto buffer = intermediateOutputs->getOutputBuffer(mlTypeIndex, mlOperationSetIndex, mlOperationIndex);
        const auto masks = intermediateOutputs->getMaskBuffer();
        // getBufferSize for MLP operations finds the largest number of elements that will ever be needed by scanning all
        // layers of the neural network and also taking into account the number of initial inputs to the neural network.
        // This number is then multiplied by 2 (doubling the buffer size requirement), making sure that it is always
        // safe to take half of the current buffer size, where the first half will be given as input buffer, the second
        // half as output buffer to the inference operation.
        const auto halfSize = buffer.size() / 2ul;
        auto layerBuffer1 = buffer.subview(0ul, halfSize);
        auto layerBuffer2 = buffer.subview(halfSize, halfSize);
        const float weight = neuralNet.maskIndex != static_cast<std::uint32_t>(-1) ? masks[neuralNet.maskIndex] : 1.0f;

        if (weight == 0.0f) {
            if (outputControlIndices.empty()) {
                extd::copy(ConstArrayView<float>(defaultValues), buffer);
            } else {
                auto outputBuffer = inputs->getInputBuffer();
                const auto controlCount = neuralNet.layers.back().weights.rows[lod].size;
                for (std::size_t i = {}; i < controlCount; ++i) {
                    outputBuffer[outputControlIndices[i]] = defaultValues[i];
                }
            }
            return;
        }

        if (inputControlIndices.empty()) {
            assert(inputOperationSetIndices.size() == inputOperationIndices.size());
            for (std::size_t i = {}, offset = {}; i < inputOperationSetIndices.size(); ++i) {
                const auto depOpSetIndex = inputOperationSetIndices[i];
                const auto depOpIndex = inputOperationIndices[i];
                const auto depOutputCount = outputCounts[i];
                const auto depBuffer = intermediateOutputs->getOutputBuffer(mlTypeIndex, depOpSetIndex, depOpIndex);
                extd::copy(depBuffer.first(depOutputCount), buffer.subview(offset, depOutputCount));
                offset += depOutputCount;
            }
        } else {
            const auto inputBuffer = inputs->getInputBuffer();
            for (std::size_t i = {}; i < inputControlIndices.size(); ++i) {
                buffer[i] = inputBuffer[inputControlIndices[i]];
            }
        }

        for (std::size_t layerIndex = {}; layerIndex < neuralNet.layers.size(); ++layerIndex) {
            layerEvaluators[layerIndex]->calculate(neuralNet.layers[layerIndex], layerBuffer1, layerBuffer2, lod);
            std::swap(layerBuffer1, layerBuffer2);
        }

        // The result of the neural network (depending on whether the number of layers is an even or odd number),
        // will either be in the first half or the second half of the buffer.
        // If it is in the first half, the following copy should be a noop, while if it is in the second half,
        // the results should be copied onto the first half region.
        if (outputControlIndices.empty()) {
            if (layerBuffer1.data() != buffer.data()) {
                extd::copy(layerBuffer1, buffer.first(layerBuffer1.size()));
            }
            std::fill(extd::advanced(buffer.begin(), neuralNet.layers.back().weights.original.rows), buffer.end(), 0.0f);
        } else {
            auto outputBuffer = inputs->getInputBuffer();
            const auto controlCount = neuralNet.layers.back().weights.rows[lod].size;
            for (std::size_t i = {}; i < controlCount; ++i) {
                outputBuffer[outputControlIndices[i]] = layerBuffer1[i];
            }
        }
    }

    OperationType getOperationType() const override {
        return OperationType::MLP;
    }

    void load(terse::BinaryInputArchive<BoundedIOStream>& archive) override {
        archive(neuralNet,
                inputOperationSetIndices,
                inputOperationIndices,
                inputControlIndices,
                outputControlIndices,
                outputCounts,
                defaultValues);
        createLayerEvaluators();
    }

    void save(terse::BinaryOutputArchive<BoundedIOStream>& archive) override {
        archive(neuralNet,
                inputOperationSetIndices,
                inputOperationIndices,
                inputControlIndices,
                outputControlIndices,
                outputCounts,
                defaultValues);
    }

    void createLayerEvaluators() {
        auto memRes = layerEvaluators.get_allocator().getMemoryResource();

        layerEvaluators.resize(neuralNet.layers.size());

        for (std::size_t layerIndex = {}; layerIndex < neuralNet.layers.size(); ++layerIndex) {
            const dna::ActivationFunction activationFunction = neuralNet.layers[layerIndex].activationFunction;
            switch (activationFunction) {
            case dna::ActivationFunction::linear: {
                using LayerFactoryType = UniqueInstance<LinearLayerEvaluator<T, TF256, TF128>, LayerEvaluator<T>>;
                layerEvaluators[layerIndex] = LayerFactoryType::with(memRes).create();
                break;
            }
            case dna::ActivationFunction::relu: {
                using LayerFactoryType = UniqueInstance<ReLULayerEvaluator<T, TF256, TF128>, LayerEvaluator<T>>;
                layerEvaluators[layerIndex] = LayerFactoryType::with(memRes).create();
                break;
            }
            case dna::ActivationFunction::leakyrelu: {
                using LayerFactoryType = UniqueInstance<LeakyReLULayerEvaluator<T, TF256, TF128>, LayerEvaluator<T>>;
                layerEvaluators[layerIndex] = LayerFactoryType::with(memRes).create();
                break;
            }
            case dna::ActivationFunction::tanh: {
                using LayerFactoryType = UniqueInstance<TanHLayerEvaluator<T, TF256, TF128>, LayerEvaluator<T>>;
                layerEvaluators[layerIndex] = LayerFactoryType::with(memRes).create();
                break;
            }
            case dna::ActivationFunction::sigmoid: {
                using LayerFactoryType = UniqueInstance<SigmoidLayerEvaluator<T, TF256, TF128>, LayerEvaluator<T>>;
                layerEvaluators[layerIndex] = LayerFactoryType::with(memRes).create();
                break;
            }
            }
        }
    }
};

template<std::size_t Count, std::size_t Index = 0>
struct InvokeN {

    template<typename Fn>
    void operator()(Fn func) {
        func(Index);
        InvokeN<Count, Index + 1>()(func);
    }
};

template<std::size_t Count>
struct InvokeN<Count, Count> {

    template<typename Fn>
    void operator()(Fn func) {
        RL_UNUSED(func);
    }
};

template<std::size_t BlockSize, typename TF256, typename TF128>
struct WeightedSumOperation : BaseOperation {
    Vector<float> weights;
    std::uint16_t outputCount;

    WeightedSumOperation(MemoryResource* memRes) :
        BaseOperation{memRes},
        weights{memRes},
        outputCount{} {
    }

    WeightedSumOperation(Vector<std::uint16_t>&& inputOperationSetIndices_,
                         Vector<std::uint16_t>&& inputOperationIndices_,
                         Vector<float>&& weights_,
                         std::uint16_t outputCount_) :
        BaseOperation{std::move(inputOperationSetIndices_), std::move(inputOperationIndices_)},
        weights{std::move(weights_)},
        outputCount{outputCount_} {
    }

    void execute(std::uint16_t mlTypeIndex,
                 std::uint16_t mlOperationSetIndex,
                 std::uint16_t mlOperationIndex,
                 std::uint16_t lod,
                 ControlsInputInstance* inputs,
                 OutputInstance* intermediateOutputs) const override {
        RL_UNUSED(lod);
        RL_UNUSED(inputs);

        auto outputBuffer = intermediateOutputs->getOutputBuffer(mlTypeIndex, mlOperationSetIndex, mlOperationIndex);

        if (inputOperationIndices.empty()) {
            return;
        }

        auto ptrOutputBuffer = outputBuffer.data();

        constexpr std::size_t blockCount = BlockSize / TF256::size();
        const auto outputCountAlignedToBlockSize = outputCount - (outputCount % BlockSize);

        for (std::size_t oi = {}; oi < outputCountAlignedToBlockSize; oi += BlockSize) {
            TF256 sums[blockCount] = {};

            for (std::size_t i = {}; i < inputOperationIndices.size(); ++i) {
                const auto dependencyInputBuffer =
                    intermediateOutputs->getOutputBuffer(mlTypeIndex, inputOperationSetIndices[i], inputOperationIndices[i]);
                const auto ptrDependencyInputBuffer = dependencyInputBuffer.data();

                TF256 blocks[blockCount] = {};
                InvokeN<blockCount>()([&](std::size_t blockIdx) {
                    blocks[blockIdx] = TF256::fromUnalignedSource(ptrDependencyInputBuffer + oi + TF256::size() * blockIdx);
                });

                TF256 weight{weights[i]};

                InvokeN<blockCount>()([&](std::size_t blockIdx) { sums[blockIdx] += blocks[blockIdx] * weight; });
            }

            InvokeN<blockCount>()(
                [&](std::size_t blockIdx) { sums[blockIdx].unalignedStore(ptrOutputBuffer + oi + TF256::size() * blockIdx); });
        }

        if (outputCountAlignedToBlockSize != outputCount) {
            std::fill(extd::advanced(outputBuffer.begin(), outputCountAlignedToBlockSize), outputBuffer.end(), 0.0f);

            for (std::size_t i = {}; i < inputOperationIndices.size(); ++i) {
                const auto dependencyInputBuffer =
                    intermediateOutputs->getOutputBuffer(mlTypeIndex, inputOperationSetIndices[i], inputOperationIndices[i]);
                for (std::size_t oi = outputCountAlignedToBlockSize; oi < outputCount; ++oi) {
                    outputBuffer[oi] += weights[i] * dependencyInputBuffer[oi];
                }
            }
        }
    }

    OperationType getOperationType() const override {
        return static_cast<OperationType>(BlockSize);
    }

    void load(terse::BinaryInputArchive<BoundedIOStream>& archive) override {
        archive(inputOperationSetIndices, inputOperationIndices, weights, outputCount);
    }

    void save(terse::BinaryOutputArchive<BoundedIOStream>& archive) override {
        archive(inputOperationSetIndices, inputOperationIndices, weights, outputCount);
    }
};

template<typename T, typename TF256, typename TF128>
struct MLPFactoryTemplate {

    using BasePointer = UniqueInstance<Operation>::PointerType;

    BasePointer operator()(MemoryResource* memRes) {
        auto factory = UniqueInstance<MLPOperation<T, TF256, TF128>, Operation>::with(memRes);
        return factory.create(memRes);
    }

    BasePointer operator()(NeuralNet&& neuralNet_,
                           Vector<std::uint16_t>&& inputOperationSetIndices_,
                           Vector<std::uint16_t>&& inputOperationIndices_,
                           Vector<std::uint16_t>&& inputControlIndices_,
                           Vector<std::uint16_t>&& outputControlIndices_,
                           Vector<std::uint16_t>&& outputCounts_,
                           Vector<float>&& defaultValues_,
                           MemoryResource* memRes) {
        auto factory = UniqueInstance<MLPOperation<T, TF256, TF128>, Operation>::with(memRes);
        return factory.create(std::move(neuralNet_),
                              std::move(inputOperationSetIndices_),
                              std::move(inputOperationIndices_),
                              std::move(inputControlIndices_),
                              std::move(outputControlIndices_),
                              std::move(outputCounts_),
                              std::move(defaultValues_),
                              memRes);
    }
};

template<std::size_t BlockSize>
struct WeightedSumFactoryTemplate {

    template<typename T, typename TF256, typename TF128>
    struct Inner {

        using BasePointer = UniqueInstance<Operation>::PointerType;

        BasePointer operator()(MemoryResource* memRes) {
            auto factory = UniqueInstance<WeightedSumOperation<BlockSize, TF256, TF128>, Operation>::with(memRes);
            return factory.create(memRes);
        }

        BasePointer operator()(Vector<std::uint16_t>&& inputOperationSetIndices_,
                               Vector<std::uint16_t>&& inputOperationIndices_,
                               Vector<float>&& weights_,
                               std::uint16_t outputCount_,
                               MemoryResource* memRes) {
            auto factory = UniqueInstance<WeightedSumOperation<BlockSize, TF256, TF128>, Operation>::with(memRes);
            return factory.create(std::move(inputOperationSetIndices_),
                                  std::move(inputOperationIndices_),
                                  std::move(weights_),
                                  outputCount_);
        }
    };
};

}  // namespace cpu

}  // namespace ml

}  // namespace rl4
