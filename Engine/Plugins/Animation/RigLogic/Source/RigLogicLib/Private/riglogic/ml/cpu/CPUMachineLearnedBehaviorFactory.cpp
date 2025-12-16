// Copyright Epic Games, Inc. All Rights Reserved.

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

#include "riglogic/ml/cpu/CPUMachineLearnedBehaviorFactory.h"

#include "riglogic/TypeDefs.h"
#include "riglogic/ml/MachineLearnedBehaviorEvaluator.h"
#include "riglogic/ml/cpu/CPUMachineLearnedBehaviorEvaluator.h"
#include "riglogic/ml/cpu/CPUMachineLearnedBehaviorOutputInstance.h"
#include "riglogic/ml/cpu/NeuralNet.h"
#include "riglogic/ml/cpu/Operation.h"
#include "riglogic/riglogic/RigMetadata.h"
#include "riglogic/system/simd/Utils.h"
#include "riglogic/types/LODSpec.h"
#include "riglogic/types/bpcm/Optimizer.h"
#include "riglogic/utils/Extd.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <limits>
#include <numeric>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace rl4 {

namespace ml {

namespace cpu {

template<typename T, typename TF256, typename TF128>
struct MatrixOptimizer {

    void operator()(PolyMatrix& mat, ConstArrayView<float> source) {
        mat.fp.resize<T>(mat.padded.size());
        bpcm::Optimizer<TF128, TF256::size(), TF128::size(), 1u>::optimize(mat.fp.data<T>(), source.data(), mat.original);
    }
};

static Vector<std::uint16_t> getOperationInputIndices(const dna::Reader* reader,
                                                      std::uint16_t mlTypeIndex,
                                                      std::uint16_t mlOperationSetIndex,
                                                      std::uint16_t mlOperationIndex,
                                                      MemoryResource* memRes) {
    Vector<std::uint16_t> inputIndices{memRes};
    const auto dependencyOperationSetIndices =
        reader->getMLOperationDependencyOperationSetIndices(mlTypeIndex, mlOperationSetIndex, mlOperationIndex);
    const auto dependencyOperationIndices =
        reader->getMLOperationDependencyOperationIndices(mlTypeIndex, mlOperationSetIndex, mlOperationIndex);
    assert(dependencyOperationSetIndices.size() == dependencyOperationIndices.size());
    for (std::size_t i = {}; i < dependencyOperationIndices.size(); ++i) {
        const auto type =
            reader->getMLOperationType(mlTypeIndex, dependencyOperationSetIndices[i], dependencyOperationIndices[i]);
        if (type == dna::MachineLearnedBehaviorOperationType::Gather) {
            const auto params =
                reader->getMLOperationParameters(mlTypeIndex, dependencyOperationSetIndices[i], dependencyOperationIndices[i]);
            inputIndices.reserve(inputIndices.size() + params.size());
            for (auto inputIndex : params) {
                inputIndices.push_back(static_cast<std::uint16_t>(inputIndex));
            }
        }
    }
    return inputIndices;
}

static Vector<std::uint16_t> getOperationOutputIndices(const dna::Reader* reader,
                                                       std::uint16_t mlTypeIndex,
                                                       std::uint16_t mlOperationSetIndex,
                                                       std::uint16_t mlOperationIndex,
                                                       MemoryResource* memRes) {
    Vector<std::uint16_t> outputIndices{memRes};
    for (std::uint16_t depOSI = static_cast<std::uint16_t>(mlOperationSetIndex + 1);
         depOSI < reader->getMLOperationSetCount(mlTypeIndex);
         ++depOSI) {
        for (std::uint16_t depOI = {}; depOI < reader->getMLOperationCount(mlTypeIndex, depOSI); ++depOI) {
            const auto type = reader->getMLOperationType(mlTypeIndex, depOSI, depOI);
            if (type == dna::MachineLearnedBehaviorOperationType::Scatter) {
                const auto dependencyOperationSetIndices =
                    reader->getMLOperationDependencyOperationSetIndices(mlTypeIndex, depOSI, depOI);
                const auto dependencyOperationIndices =
                    reader->getMLOperationDependencyOperationIndices(mlTypeIndex, depOSI, depOI);
                assert(dependencyOperationSetIndices.size() == dependencyOperationIndices.size());
                for (std::size_t i = {}; i < dependencyOperationIndices.size(); ++i) {
                    const auto si = dependencyOperationSetIndices[i];
                    const auto oi = dependencyOperationIndices[i];
                    if ((si == mlOperationSetIndex) && (oi == mlOperationIndex)) {
                        const auto params = reader->getMLOperationParameters(mlTypeIndex, depOSI, depOI);
                        outputIndices.reserve(outputIndices.size() + params.size());
                        for (auto outputIndex : params) {
                            outputIndices.push_back(static_cast<std::uint16_t>(outputIndex));
                        }
                    }
                }
            }
        }
    }
    return outputIndices;
}

static Vector<float> getDefaultValues(const dna::Reader* reader,
                                      ConstArrayView<std::uint16_t> outputControlIndices,
                                      std::uint16_t outputCount,
                                      MemoryResource* memRes) {
    Vector<float> defaultValues{outputCount, 0.0f, memRes};
    const auto mlJointsInputIndices = reader->getMLJointsInputIndices();
    const auto mlJointsOutputIndices = reader->getMLJointsOutputIndices();

    auto getTransformType = [reader](dna::MachineLearnedBehaviorParameterKey key, std::uint16_t defaultValue) {
        const auto paramKeys = reader->getMLJointsParameterKeys();
        const auto paramValues = reader->getMLJointsParameterValues();
        for (std::size_t i = {}; i < paramKeys.size(); ++i) {
            if (paramKeys[i] == static_cast<std::uint16_t>(key)) {
                if (key == dna::MachineLearnedBehaviorParameterKey::JointTranslationType) {
                    assert(paramValues[i] == static_cast<std::uint16_t>(dna::TranslationRepresentation::Vector));
                    return static_cast<std::uint16_t>(TranslationType::Vector);
                } else if (key == dna::MachineLearnedBehaviorParameterKey::JointRotationType) {
                    const auto rotationType = static_cast<dna::RotationRepresentation>(paramValues[i]);
                    if (rotationType == dna::RotationRepresentation::EulerAngles) {
                        return static_cast<std::uint16_t>(RotationType::EulerAngles);
                    } else if (rotationType == dna::RotationRepresentation::Quaternion) {
                        return static_cast<std::uint16_t>(RotationType::Quaternions);
                    }
                } else if (key == dna::MachineLearnedBehaviorParameterKey::JointScaleType) {
                    assert(paramValues[i] == static_cast<std::uint16_t>(dna::ScaleRepresentation::Vector));
                    return static_cast<std::uint16_t>(ScaleType::Vector);
                }
            }
        }
        return defaultValue;
    };
    const auto translationType = getTransformType(dna::MachineLearnedBehaviorParameterKey::JointTranslationType,
                                                  static_cast<std::uint16_t>(TranslationType::Vector));
    const auto rotationType = getTransformType(dna::MachineLearnedBehaviorParameterKey::JointRotationType,
                                               static_cast<std::uint16_t>(RotationType::EulerAngles));
    const auto scaleType =
        getTransformType(dna::MachineLearnedBehaviorParameterKey::JointScaleType, static_cast<std::uint16_t>(ScaleType::Vector));
    const auto attrCount = static_cast<std::uint16_t>(translationType + rotationType + scaleType);
    const auto qwIndex = static_cast<std::uint16_t>(translationType + rotationType - 1);

    if (static_cast<RotationType>(rotationType) == RotationType::Quaternions) {
        // Find only the .w component positions and set them to 1.0
        for (std::size_t oi = {}; oi < outputControlIndices.size(); ++oi) {
            for (std::size_t ii = {}; ii < mlJointsInputIndices.size(); ++ii) {
                if (outputControlIndices[oi] == mlJointsInputIndices[ii]) {
                    if (mlJointsOutputIndices[ii] % attrCount == qwIndex) {
                        defaultValues[oi] = 1.0f;
                    }
                    break;
                }
            }
        }
    }

    return defaultValues;
}

static Vector<LODSpec<std::uint16_t>> populateMLLODs(const dna::Reader* reader,
                                                     std::uint16_t mlTypeIndex,
                                                     MemoryResource* memRes) {
    const auto mlOperationSetCount = reader->getMLOperationSetCount(mlTypeIndex);
    Vector<LODSpec<std::uint16_t>> lods{mlOperationSetCount, LODSpec<std::uint16_t>{memRes}, memRes};
    for (std::uint16_t mlOperationSetIndex = {}; mlOperationSetIndex < mlOperationSetCount; ++mlOperationSetIndex) {
        const auto lodCount = reader->getLODCount();
        lods[mlOperationSetIndex].indicesPerLOD.resize(lodCount);
        for (std::uint16_t lod = {}; lod < lodCount; ++lod) {
            const auto opIndices = reader->getMLOperationIndicesForLOD(mlTypeIndex, mlOperationSetIndex, lod);
            lods[mlOperationSetIndex].indicesPerLOD[lod].assign(opIndices.begin(), opIndices.end());
        }
        lods[mlOperationSetIndex].count = reader->getMLOperationCount(mlTypeIndex, mlOperationSetIndex);
    }
    return lods;
}

static Operation::Pointer createWeightedSumOperation(const dna::Reader* reader,
                                                     std::uint16_t mlTypeIndex,
                                                     std::uint16_t mlOperationSetIndex,
                                                     std::uint16_t mlOperationIndex,
                                                     Vector<Matrix<std::uint16_t>>& bufferSizes,
                                                     Vector<Matrix<std::uint16_t>>& outputCounts,
                                                     const Configuration& config,
                                                     MemoryResource* memRes) {
    Vector<std::uint16_t> inputOperationSetIndices{memRes};
    Vector<std::uint16_t> inputOperationIndices{memRes};
    const auto params = reader->getMLOperationParameters(mlTypeIndex, mlOperationSetIndex, mlOperationIndex);
    const auto outputCount = static_cast<std::uint16_t>(params[0]);
    const auto weightParams = params.subview(1ul, params.size() - 1ul);
    const auto dependencyCount = weightParams.size();
    Vector<float> weights(dependencyCount, 0.0f, memRes);
    const auto dependencyOperationSetIndices =
        reader->getMLOperationDependencyOperationSetIndices(mlTypeIndex, mlOperationSetIndex, mlOperationIndex);
    const auto dependencyOperationIndices =
        reader->getMLOperationDependencyOperationIndices(mlTypeIndex, mlOperationSetIndex, mlOperationIndex);

    inputOperationSetIndices.assign(dependencyOperationSetIndices.begin(), dependencyOperationSetIndices.end());
    inputOperationIndices.assign(dependencyOperationIndices.begin(), dependencyOperationIndices.end());
    std::memcpy(weights.data(), weightParams.data(), dependencyCount * sizeof(std::uint32_t));

    bufferSizes[mlTypeIndex][mlOperationSetIndex][mlOperationIndex] = outputCount;
    outputCounts[mlTypeIndex][mlOperationSetIndex][mlOperationIndex] = outputCount;

    using BasePointer = UniqueInstance<Operation>::PointerType;
    RuntimeTemplateInstantiator instantiator{&config};

    const auto blockSize = outputCount / trimd::F256::size() * trimd::F256::size();
    switch (blockSize) {
    case 8:
        return instantiator.invoke<WeightedSumFactoryTemplate<8>::Inner, BasePointer>(std::move(inputOperationSetIndices),
                                                                                      std::move(inputOperationIndices),
                                                                                      std::move(weights),
                                                                                      outputCount,
                                                                                      memRes);
    case 16:
        return instantiator.invoke<WeightedSumFactoryTemplate<16>::Inner, BasePointer>(std::move(inputOperationSetIndices),
                                                                                       std::move(inputOperationIndices),
                                                                                       std::move(weights),
                                                                                       outputCount,
                                                                                       memRes);
    case 24:
        return instantiator.invoke<WeightedSumFactoryTemplate<24>::Inner, BasePointer>(std::move(inputOperationSetIndices),
                                                                                       std::move(inputOperationIndices),
                                                                                       std::move(weights),
                                                                                       outputCount,
                                                                                       memRes);
    case 32:
        return instantiator.invoke<WeightedSumFactoryTemplate<32>::Inner, BasePointer>(std::move(inputOperationSetIndices),
                                                                                       std::move(inputOperationIndices),
                                                                                       std::move(weights),
                                                                                       outputCount,
                                                                                       memRes);
    case 40:
        return instantiator.invoke<WeightedSumFactoryTemplate<40>::Inner, BasePointer>(std::move(inputOperationSetIndices),
                                                                                       std::move(inputOperationIndices),
                                                                                       std::move(weights),
                                                                                       outputCount,
                                                                                       memRes);
    case 48:
        return instantiator.invoke<WeightedSumFactoryTemplate<48>::Inner, BasePointer>(std::move(inputOperationSetIndices),
                                                                                       std::move(inputOperationIndices),
                                                                                       std::move(weights),
                                                                                       outputCount,
                                                                                       memRes);
    case 56:
        return instantiator.invoke<WeightedSumFactoryTemplate<56>::Inner, BasePointer>(std::move(inputOperationSetIndices),
                                                                                       std::move(inputOperationIndices),
                                                                                       std::move(weights),
                                                                                       outputCount,
                                                                                       memRes);
    }

    return instantiator.invoke<WeightedSumFactoryTemplate<64>::Inner, BasePointer>(std::move(inputOperationSetIndices),
                                                                                   std::move(inputOperationIndices),
                                                                                   std::move(weights),
                                                                                   outputCount,
                                                                                   memRes);
}

static NeuralNetLayer createLayer(std::uint32_t inputCount,
                                  std::uint32_t outputCount,
                                  ConstArrayView<std::uint32_t> lods,
                                  ConstArrayView<float> weights,
                                  ConstArrayView<float> biases,
                                  dna::ActivationFunction activationFunction,
                                  ConstArrayView<float> activationFunctionParams,
                                  const Configuration& config,
                                  MemoryResource* memRes) {
    NeuralNetLayer layer{memRes};

    layer.weights.original = {outputCount, inputCount};
    const std::uint32_t padding =
        extd::roundUp(layer.weights.original.rows, static_cast<std::uint32_t>(trimd::F128::size())) - layer.weights.original.rows;
    layer.weights.padded = {layer.weights.original.rows + padding, layer.weights.original.cols};
    layer.weights.rows.reserve(lods.size());
    for (std::size_t lod = {}; lod < lods.size(); ++lod) {
        const auto rowCount = lods[lod];
        layer.weights.rows.emplace_back(rowCount,
                                        layer.weights.padded.rows,
                                        static_cast<std::uint32_t>(trimd::F256::size()),
                                        static_cast<std::uint32_t>(trimd::F128::size()));
    }
    layer.weights.cols = PaddedBlockView{layer.weights.padded.cols,
                                         layer.weights.padded.cols - (layer.weights.padded.cols % 4u),
                                         layer.weights.padded.cols - (layer.weights.padded.cols % 8u)};

    layer.biases.original = {static_cast<std::uint32_t>(biases.size()), 1u};
    layer.biases.padded = {layer.biases.original.rows + padding, layer.biases.original.cols};

    RuntimeTemplateInstantiator instantiator{&config};
    instantiator.invoke<MatrixOptimizer, void>(layer.weights, weights);
    instantiator.invoke<MatrixOptimizer, void>(layer.biases, biases);

    layer.activationFunction = activationFunction;
    layer.activationFunctionParameters.assign(activationFunctionParams.begin(), activationFunctionParams.end());
    return layer;
}

static NeuralNet createNeuralNet(const dna::Reader* reader,
                                 ConstArrayView<std::uint32_t> params,
                                 const Configuration& config,
                                 MemoryResource* memRes) {
    NeuralNet neuralNet{memRes};
    const auto neuralNetIndex = static_cast<std::uint16_t>(params[0]);
    const auto layerCount = reader->getNeuralNetworkLayerCount(neuralNetIndex);
    const auto lodCount = reader->getLODCount();

    auto findMaskIndex = [reader, neuralNetIndex]() {
        std::uint32_t maskIndex = {};
        for (std::uint16_t meshIndex = {}; meshIndex < reader->getMeshCount(); ++meshIndex) {
            for (std::uint16_t regionIndex = {}; regionIndex < reader->getMeshRegionCount(meshIndex);
                 ++regionIndex, ++maskIndex) {
                const auto netIndicesForMeshRegion = reader->getNeuralNetworkIndicesForMeshRegion(meshIndex, regionIndex);
                if (extd::contains(netIndicesForMeshRegion, neuralNetIndex)) {
                    return maskIndex;
                }
            }
        }
        return static_cast<std::uint32_t>(-1);
    };

    neuralNet.maskIndex = findMaskIndex();

    Vector<std::uint32_t> lods{lodCount, {}, memRes};
    if (params.size() > 1ul) {
        params = params.subview(1ul, params.size() - 1ul);
        assert(params.size() == static_cast<std::size_t>(layerCount) * static_cast<std::size_t>(lodCount));
    }

    neuralNet.layers.reserve(layerCount);
    for (std::uint16_t layerIdx = {}; layerIdx < layerCount; ++layerIdx) {
        const auto weights = reader->getNeuralNetworkLayerWeights(neuralNetIndex, layerIdx);
        const auto biases = reader->getNeuralNetworkLayerBiases(neuralNetIndex, layerIdx);
        const auto activationFunction = reader->getNeuralNetworkLayerActivationFunction(neuralNetIndex, layerIdx);
        const auto activationFunctionParams = reader->getNeuralNetworkLayerActivationFunctionParameters(neuralNetIndex, layerIdx);
        const auto outputCount = static_cast<std::uint16_t>(biases.size());
        const auto inputCount = static_cast<std::uint16_t>(weights.size() / outputCount);
        if (params.size() > 1ul) {
            extd::copy(params.subview(static_cast<std::size_t>(layerIdx) * static_cast<std::size_t>(lodCount), lodCount),
                       ArrayView<std::uint32_t>{lods});
        } else {
            for (auto& rowCount : lods) {
                rowCount = outputCount;
            }
        }
        const auto layer = createLayer(inputCount,
                                       outputCount,
                                       lods,
                                       weights,
                                       biases,
                                       activationFunction,
                                       activationFunctionParams,
                                       config,
                                       memRes);
        neuralNet.layers.push_back(std::move(layer));
    }
    return neuralNet;
}

static Operation::Pointer createMLPOperation(const dna::Reader* reader,
                                             std::uint16_t mlTypeIndex,
                                             std::uint16_t mlOperationSetIndex,
                                             std::uint16_t mlOperationIndex,
                                             Vector<Matrix<std::uint16_t>>& bufferSizes,
                                             Vector<Matrix<std::uint16_t>>& outputCounts,
                                             const Configuration& config,
                                             MemoryResource* memRes) {
    Vector<std::uint16_t> inputOperationSetIndices{memRes};
    Vector<std::uint16_t> inputOperationIndices{memRes};
    Vector<std::uint16_t> inputOperationOutputCounts{memRes};
    const auto dependencyOperationSetIndices =
        reader->getMLOperationDependencyOperationSetIndices(mlTypeIndex, mlOperationSetIndex, mlOperationIndex);
    const auto dependencyOperationIndices =
        reader->getMLOperationDependencyOperationIndices(mlTypeIndex, mlOperationSetIndex, mlOperationIndex);
    inputOperationSetIndices.assign(dependencyOperationSetIndices.begin(), dependencyOperationSetIndices.end());
    inputOperationIndices.assign(dependencyOperationIndices.begin(), dependencyOperationIndices.end());
    auto inputControlIndices = getOperationInputIndices(reader, mlTypeIndex, mlOperationSetIndex, mlOperationIndex, memRes);
    auto outputControlIndices = getOperationOutputIndices(reader, mlTypeIndex, mlOperationSetIndex, mlOperationIndex, memRes);
    const auto params = reader->getMLOperationParameters(mlTypeIndex, mlOperationSetIndex, mlOperationIndex);
    const auto neuralNetIndex = static_cast<std::uint16_t>(params[0]);
    const auto layerCount = reader->getNeuralNetworkLayerCount(neuralNetIndex);
    if (layerCount == 0u) {
        return nullptr;
    }
    auto neuralNet = createNeuralNet(reader, params, config, memRes);

    auto getBufferSize = [&neuralNet]() {
        std::uint32_t maxOutputCount = neuralNet.layers.empty() ? 0u : neuralNet.layers.front().weights.padded.cols;
        for (const auto& layer : neuralNet.layers) {
            maxOutputCount = std::max(maxOutputCount, layer.weights.padded.rows);
        }
        return static_cast<std::uint16_t>(maxOutputCount * 2);
    };
    const auto outputCount = static_cast<std::uint16_t>(neuralNet.layers.back().weights.original.rows);
    bufferSizes[mlTypeIndex][mlOperationSetIndex][mlOperationIndex] = getBufferSize();
    outputCounts[mlTypeIndex][mlOperationSetIndex][mlOperationIndex] = outputCount;
    auto defaultValues = getDefaultValues(reader, outputControlIndices, outputCount, memRes);
    assert(inputOperationSetIndices.size() == inputOperationIndices.size());
    inputOperationOutputCounts.resize(inputOperationIndices.size());
    for (std::size_t i = {}; i < inputOperationIndices.size(); ++i) {
        const auto depOperationSetIndex = dependencyOperationSetIndices[i];
        const auto depOperationIndex = dependencyOperationIndices[i];
        inputOperationOutputCounts[i] = outputCounts[mlTypeIndex][depOperationSetIndex][depOperationIndex];
    }

    using BasePointer = UniqueInstance<Operation>::PointerType;
    RuntimeTemplateInstantiator instantiator{&config};
    return instantiator.invoke<MLPFactoryTemplate, BasePointer>(std::move(neuralNet),
                                                                std::move(inputOperationSetIndices),
                                                                std::move(inputOperationIndices),
                                                                std::move(inputControlIndices),
                                                                std::move(outputControlIndices),
                                                                std::move(inputOperationOutputCounts),
                                                                std::move(defaultValues),
                                                                memRes);
}

MachineLearnedBehaviorEvaluator::Pointer Factory::create(const Configuration& config,
                                                         RigMetadata* meta,
                                                         const dna::Reader* reader,
                                                         MemoryResource* memRes) {
    RL_UNUSED(meta);
    Matrix<LODSpec<std::uint16_t>> lods{memRes};
    Vector<Matrix<Operation::Pointer>> mlOperations{memRes};
    Vector<Matrix<std::uint16_t>> bufferSizes{memRes};
    Vector<Matrix<std::uint16_t>> outputCounts{memRes};
    auto instanceFactory =
        [](const Vector<Matrix<std::uint16_t>>& bufferSizes_, std::uint32_t meshRegionCount, MemoryResource* instanceMemRes) {
            using OutputInstancePointer = UniqueInstance<OutputInstance, MachineLearnedBehaviorOutputInstance>;
            return OutputInstancePointer::with(instanceMemRes).create(bufferSizes_, meshRegionCount, instanceMemRes);
        };
    auto evalFactory = UniqueInstance<Evaluator, MachineLearnedBehaviorEvaluator>::with(memRes);

    if (reader == nullptr) {
        return evalFactory.create(config, std::move(lods), std::move(mlOperations), std::move(bufferSizes), 0u, instanceFactory);
    }

    const auto mlTypeCount = reader->getMLTypeCount();
    lods.resize(mlTypeCount);
    mlOperations.resize(mlTypeCount);
    bufferSizes.resize(mlTypeCount);
    outputCounts.resize(mlTypeCount);

    for (std::uint16_t mlTypeIndex = {}; mlTypeIndex < mlTypeCount; ++mlTypeIndex) {
        lods[mlTypeIndex] = populateMLLODs(reader, mlTypeIndex, memRes);
        const auto mlOperationSetCount = reader->getMLOperationSetCount(mlTypeIndex);

        mlOperations[mlTypeIndex].resize(mlOperationSetCount);
        bufferSizes[mlTypeIndex].resize(mlOperationSetCount);
        outputCounts[mlTypeIndex].resize(mlOperationSetCount);

        for (std::uint16_t mlOperationSetIndex = {}; mlOperationSetIndex < mlOperationSetCount; ++mlOperationSetIndex) {
            const auto mlOperationCount = lods[mlTypeIndex][mlOperationSetIndex].count;
            mlOperations[mlTypeIndex][mlOperationSetIndex].reserve(mlOperationCount);
            bufferSizes[mlTypeIndex][mlOperationSetIndex].resize(mlOperationCount);
            outputCounts[mlTypeIndex][mlOperationSetIndex].resize(mlOperationCount);

            for (std::uint16_t mlOperationIndex = {}; mlOperationIndex < mlOperationCount; ++mlOperationIndex) {

                Operation::Pointer operation = nullptr;
                const auto operationType = reader->getMLOperationType(mlTypeIndex, mlOperationSetIndex, mlOperationIndex);

                if (operationType == dna::MachineLearnedBehaviorOperationType::MLP) {
                    operation = createMLPOperation(reader,
                                                   mlTypeIndex,
                                                   mlOperationSetIndex,
                                                   mlOperationIndex,
                                                   bufferSizes,
                                                   outputCounts,
                                                   config,
                                                   memRes);
                } else if (operationType == dna::MachineLearnedBehaviorOperationType::WeightedSum) {
                    operation = createWeightedSumOperation(reader,
                                                           mlTypeIndex,
                                                           mlOperationSetIndex,
                                                           mlOperationIndex,
                                                           bufferSizes,
                                                           outputCounts,
                                                           config,
                                                           memRes);
                }

                if (operation != nullptr) {
                    mlOperations[mlTypeIndex][mlOperationSetIndex].push_back(std::move(operation));
                }
            }
        }

        Vector<std::uint16_t> deletedOperationSets{memRes};
        if (mlOperationSetCount > 0u) {
            for (std::uint16_t mlOperationSetIndex = static_cast<std::uint16_t>(mlOperationSetCount - 1);  // -V621
                 mlOperationSetIndex != static_cast<std::uint16_t>(-1);
                 --mlOperationSetIndex) {
                if (mlOperations[mlTypeIndex][mlOperationSetIndex].empty()) {
                    mlOperations[mlTypeIndex].erase(extd::advanced(mlOperations[mlTypeIndex].begin(), mlOperationSetIndex));
                    bufferSizes[mlTypeIndex].erase(extd::advanced(bufferSizes[mlTypeIndex].begin(), mlOperationSetIndex));
                    outputCounts[mlTypeIndex].erase(extd::advanced(outputCounts[mlTypeIndex].begin(), mlOperationSetIndex));
                    lods[mlTypeIndex].erase(extd::advanced(lods[mlTypeIndex].begin(), mlOperationSetIndex));
                    deletedOperationSets.push_back(mlOperationSetIndex);
                }
            }
        }

        auto remapIndices = [&deletedOperationSets](Vector<std::uint16_t>& operationSetIndices,
                                                    Vector<std::uint16_t>& operationIndices) {
            for (std::size_t i = operationSetIndices.size() - 1; i != static_cast<std::size_t>(-1); --i) {
                if (std::find(deletedOperationSets.begin(), deletedOperationSets.end(), operationSetIndices[i]) !=
                    deletedOperationSets.end()) {
                    operationSetIndices.erase(extd::advanced(operationSetIndices.begin(), i));
                    operationIndices.erase(extd::advanced(operationIndices.begin(), i));
                } else {
#if !defined(__clang__) && defined(__GNUC__) && (__GNUC__ < 7)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wattributes"
#endif
                    const auto delta = std::count_if(deletedOperationSets.begin(),
                                                     deletedOperationSets.end(),
                                                     [&](std::uint16_t deleted) { return deleted < operationSetIndices[i]; });
#if !defined(__clang__) && defined(__GNUC__) && (__GNUC__ < 7)
    #pragma GCC diagnostic pop
#endif
                    operationSetIndices[i] = static_cast<std::uint16_t>(operationSetIndices[i] - delta);
                }
            }
        };

        for (std::uint16_t mlOperationSetIndex = {};
             mlOperationSetIndex < static_cast<std::uint16_t>(mlOperations[mlTypeIndex].size());
             ++mlOperationSetIndex) {
            const auto mlOperationCount = lods[mlTypeIndex][mlOperationSetIndex].count;
            for (std::uint16_t mlOperationIndex = {}; mlOperationIndex < mlOperationCount; ++mlOperationIndex) {
                auto& operation = mlOperations[mlTypeIndex][mlOperationSetIndex][mlOperationIndex];
                auto base = static_cast<BaseOperation*>(operation.get());
                remapIndices(base->inputOperationSetIndices, base->inputOperationIndices);
            }
        }
    }

    std::uint32_t meshRegionCount = {};
    for (std::uint16_t meshIndex = {}; meshIndex < reader->getMeshCount(); ++meshIndex) {
        meshRegionCount += reader->getMeshRegionCount(meshIndex);
    }

    return evalFactory
        .create(config, std::move(lods), std::move(mlOperations), std::move(bufferSizes), meshRegionCount, instanceFactory);
}

}  // namespace cpu

}  // namespace ml

}  // namespace rl4
