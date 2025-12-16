// Copyright Epic Games, Inc. All Rights Reserved.

#include "riglogic/ml/cpu/CPUMachineLearnedBehaviorEvaluator.h"

#include "riglogic/TypeDefs.h"
#include "riglogic/controls/ControlsInputInstance.h"
#include "riglogic/ml/cpu/CPUMachineLearnedBehaviorOutputInstance.h"
#include "riglogic/ml/cpu/Operation.h"
#include "riglogic/system/simd/Utils.h"
#include "riglogic/types/LODSpec.h"

#include <cstddef>

namespace rl4 {

namespace ml {

namespace cpu {

Evaluator::Evaluator(const Configuration& config_,
                     Matrix<LODSpec<std::uint16_t>>&& lods_,
                     Vector<Matrix<Operation::Pointer>>&& mlOperations_,
                     Vector<Matrix<std::uint16_t>>&& bufferSizes_,
                     std::uint32_t meshRegionCount_,
                     OutputInstance::Factory instanceFactory_) :
    config{&config_},
    lods{std::move(lods_)},
    mlOperations{std::move(mlOperations_)},
    bufferSizes{std::move(bufferSizes_)},
    meshRegionCount{meshRegionCount_},
    instanceFactory{instanceFactory_} {
}

MachineLearnedBehaviorOutputInstance::Pointer Evaluator::createInstance(MemoryResource* instanceMemRes) const {
    return instanceFactory(bufferSizes, meshRegionCount, instanceMemRes);
}

std::uint16_t Evaluator::getMLOperationSetCount(std::uint16_t mlTypeIndex) const {
    return static_cast<std::uint16_t>(mlOperations[mlTypeIndex].size());
}

std::uint16_t Evaluator::getMLOperationCount(std::uint16_t mlTypeIndex, std::uint16_t mlOperationSetIndex) const {
    return static_cast<std::uint16_t>(mlOperations[mlTypeIndex][mlOperationSetIndex].size());
}

ConstArrayView<std::uint16_t> Evaluator::getMLOperationIndicesForLOD(std::uint16_t lod,
                                                                     std::uint16_t mlTypeIndex,
                                                                     std::uint16_t mlOperationSetIndex) const {
    assert(mlTypeIndex < lods.size());
    assert(mlOperationSetIndex < lods[mlTypeIndex].size());
    assert(lod < lods[mlTypeIndex][mlOperationSetIndex].indicesPerLOD.size());
    return lods[mlTypeIndex][mlOperationSetIndex].indicesPerLOD[lod];
}

void Evaluator::calculate(ControlsInputInstance* inputs,
                          MachineLearnedBehaviorOutputInstance* intermediateOutputs,
                          std::uint16_t lod,
                          std::uint16_t mlTypeIndex,
                          std::uint16_t mlOperationSetIndex,
                          std::uint16_t mlOperationIndex) const {
    const auto& operation = mlOperations[mlTypeIndex][mlOperationSetIndex][mlOperationIndex];
    operation->execute(mlTypeIndex,
                       mlOperationSetIndex,
                       mlOperationIndex,
                       lod,
                       inputs,
                       static_cast<OutputInstance*>(intermediateOutputs));
}

void Evaluator::calculate(ControlsInputInstance* inputs,
                          MachineLearnedBehaviorOutputInstance* intermediateOutputs,
                          std::uint16_t lod) const {
    for (std::uint16_t mlTypeIndex = {}; mlTypeIndex < static_cast<std::uint16_t>(lods.size()); ++mlTypeIndex) {
        for (std::uint16_t mlOperationSetIndex = {}; mlOperationSetIndex < mlOperations[mlTypeIndex].size();
             ++mlOperationSetIndex) {
            const auto& mlOperationIndices = lods[mlTypeIndex][mlOperationSetIndex].indicesPerLOD[lod];
            for (auto mlOperationIndex : mlOperationIndices) {
                calculate(inputs, intermediateOutputs, lod, mlTypeIndex, mlOperationSetIndex, mlOperationIndex);
            }
        }
    }
}

void Evaluator::load(terse::BinaryInputArchive<BoundedIOStream>& archive) {
    archive(lods);

    auto memRes = mlOperations.get_allocator().getMemoryResource();

    std::uint32_t mlTypeCount = {};
    archive(mlTypeCount);
    mlOperations.resize(mlTypeCount);

    for (std::uint32_t mlTypeIndex = {}; mlTypeIndex < mlTypeCount; ++mlTypeIndex) {

        std::uint32_t mlOperationSetCount = {};
        archive(mlOperationSetCount);
        mlOperations[mlTypeIndex].resize(mlOperationSetCount);

        for (std::uint32_t mlOperationSetIndex = {}; mlOperationSetIndex < mlOperationSetCount; ++mlOperationSetIndex) {
            std::uint32_t mlOperationCount = {};
            archive(mlOperationCount);
            mlOperations[mlTypeIndex][mlOperationSetIndex].resize(mlOperationCount);

            for (std::uint32_t mlOperationIndex = {}; mlOperationIndex < mlOperationCount; ++mlOperationIndex) {
                Operation::Pointer operation;

                OperationType operationType = {};
                archive(operationType);

                using BasePointer = UniqueInstance<Operation>::PointerType;
                RuntimeTemplateInstantiator instantiator{config};

                switch (operationType) {
                case OperationType::MLP: {
                    operation = instantiator.invoke<MLPFactoryTemplate, BasePointer>(memRes);
                    break;
                }
                case OperationType::WeightedSum8: {
                    operation = instantiator.invoke<WeightedSumFactoryTemplate<8>::Inner, BasePointer>(memRes);
                    break;
                }
                case OperationType::WeightedSum16: {
                    operation = instantiator.invoke<WeightedSumFactoryTemplate<16>::Inner, BasePointer>(memRes);
                    break;
                }
                case OperationType::WeightedSum24: {
                    operation = instantiator.invoke<WeightedSumFactoryTemplate<24>::Inner, BasePointer>(memRes);
                    break;
                }
                case OperationType::WeightedSum32: {
                    operation = instantiator.invoke<WeightedSumFactoryTemplate<32>::Inner, BasePointer>(memRes);
                    break;
                }
                case OperationType::WeightedSum40: {
                    operation = instantiator.invoke<WeightedSumFactoryTemplate<40>::Inner, BasePointer>(memRes);
                    break;
                }
                case OperationType::WeightedSum48: {
                    operation = instantiator.invoke<WeightedSumFactoryTemplate<48>::Inner, BasePointer>(memRes);
                    break;
                }
                case OperationType::WeightedSum56: {
                    operation = instantiator.invoke<WeightedSumFactoryTemplate<56>::Inner, BasePointer>(memRes);
                    break;
                }
                case OperationType::WeightedSum64: {
                    operation = instantiator.invoke<WeightedSumFactoryTemplate<64>::Inner, BasePointer>(memRes);
                    break;
                }
                }

                operation->load(archive);
                mlOperations[mlTypeIndex][mlOperationSetIndex][mlOperationIndex] = std::move(operation);
            }
        }
    }

    archive(bufferSizes);
    archive(meshRegionCount);
}

void Evaluator::save(terse::BinaryOutputArchive<BoundedIOStream>& archive) {
    archive(lods);

    const std::uint32_t mlTypeCount = static_cast<std::uint32_t>(mlOperations.size());
    archive(mlTypeCount);
    for (std::uint32_t mlTypeIndex = {}; mlTypeIndex < mlTypeCount; ++mlTypeIndex) {
        const std::uint32_t mlOperationSetCount = static_cast<std::uint32_t>(mlOperations[mlTypeIndex].size());
        archive(mlOperationSetCount);
        for (std::uint32_t mlOperationSetIndex = {}; mlOperationSetIndex < mlOperationSetCount; ++mlOperationSetIndex) {
            const std::uint32_t mlOperationCount =
                static_cast<std::uint32_t>(mlOperations[mlTypeIndex][mlOperationSetIndex].size());
            archive(mlOperationCount);
            for (std::uint32_t mlOperationIndex = {}; mlOperationIndex < mlOperationCount; ++mlOperationIndex) {
                auto& operation = mlOperations[mlTypeIndex][mlOperationSetIndex][mlOperationIndex];
                OperationType operationType = operation->getOperationType();
                archive(operationType);
                operation->save(archive);
            }
        }
    }

    archive(bufferSizes);
    archive(meshRegionCount);
}

}  // namespace cpu

}  // namespace ml

}  // namespace rl4
