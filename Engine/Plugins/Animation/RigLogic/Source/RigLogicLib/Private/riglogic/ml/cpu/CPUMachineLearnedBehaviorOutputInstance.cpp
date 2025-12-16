// Copyright Epic Games, Inc. All Rights Reserved.

#include "riglogic/ml/cpu/CPUMachineLearnedBehaviorOutputInstance.h"

#include "riglogic/utils/Macros.h"

#include <cassert>
#include <cstdint>

namespace rl4 {

namespace ml {

namespace cpu {

OutputInstance::OutputInstance(const Vector<Matrix<std::uint16_t>>& bufferSizes,
                               std::uint32_t meshRegionCount,
                               MemoryResource* memRes) :
    outputBuffers{memRes},
    maskBuffer{memRes} {

    const auto mlTypeCount = bufferSizes.size();
    outputBuffers.resize(mlTypeCount);
    maskBuffer.resize(meshRegionCount, 1.0f);
    for (std::size_t mlTypeIndex = {}; mlTypeIndex < mlTypeCount; ++mlTypeIndex) {
        const auto mlOperationSetCount = bufferSizes[mlTypeIndex].size();
        outputBuffers[mlTypeIndex].resize(mlOperationSetCount);

        for (std::size_t mlOperationSetIndex = {}; mlOperationSetIndex < mlOperationSetCount; ++mlOperationSetIndex) {
            const auto mlOperationCount = bufferSizes[mlTypeIndex][mlOperationSetIndex].size();
            outputBuffers[mlTypeIndex][mlOperationSetIndex].resize(mlOperationCount);
            for (std::size_t mlOperationIndex = {}; mlOperationIndex < mlOperationCount; ++mlOperationIndex) {
                const auto size = bufferSizes[mlTypeIndex][mlOperationSetIndex][mlOperationIndex];
                outputBuffers[mlTypeIndex][mlOperationSetIndex][mlOperationIndex].resize(size);
            }
        }
    }
}

ArrayView<float> OutputInstance::getOutputBuffer(std::uint16_t mlTypeIndex,
                                                 std::uint16_t mlOperationSetIndex,
                                                 std::uint16_t mlOperationIndex) {
    assert(mlTypeIndex < outputBuffers.size());
    assert(mlOperationSetIndex < outputBuffers[mlTypeIndex].size());
    assert(mlOperationIndex < outputBuffers[mlTypeIndex][mlOperationSetIndex].size());
    return outputBuffers[mlTypeIndex][mlOperationSetIndex][mlOperationIndex];
}

ArrayView<float> OutputInstance::getMaskBuffer() {
    return maskBuffer;
}

ConstArrayView<float> OutputInstance::getMaskBuffer() const {
    return maskBuffer;
}

std::uint16_t OutputInstance::getMLOperationSetCount(std::uint16_t mlTypeIndex) const {
    assert(mlTypeIndex < outputBuffers.size());
    return static_cast<std::uint16_t>(outputBuffers[mlTypeIndex].size());
}

std::uint16_t OutputInstance::getMLOperationCount(std::uint16_t mlTypeIndex, std::uint16_t mlOperationSetIndex) const {
    assert(mlTypeIndex < outputBuffers.size());
    assert(mlOperationSetIndex < outputBuffers[mlTypeIndex].size());
    return static_cast<std::uint16_t>(outputBuffers[mlTypeIndex][mlOperationSetIndex].size());
}

}  // namespace cpu

}  // namespace ml

}  // namespace rl4
