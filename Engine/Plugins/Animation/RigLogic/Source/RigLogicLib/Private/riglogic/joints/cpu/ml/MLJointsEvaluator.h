// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "riglogic/TypeDefs.h"
#include "riglogic/controls/ControlsInputInstance.h"
#include "riglogic/joints/JointsEvaluator.h"
#include "riglogic/joints/JointsOutputInstance.h"

#include <cstdint>

namespace rl4 {

namespace ml {

template<class TRotationAdapter>
class MLJointsEvaluator : public JointsEvaluator {
public:
    struct Accessor;
    friend Accessor;

public:
    MLJointsEvaluator(Matrix<std::uint16_t>&& inputIndices_,
                      Matrix<std::uint16_t>&& outputIndices_,
                      Matrix<std::uint16_t>&& inputRotationBaseIndices_,
                      Matrix<std::uint16_t>&& outputRotationBaseIndices_,
                      JointsOutputInstance::Factory instanceFactory_) :
        inputIndices{std::move(inputIndices_)},
        outputIndices{std::move(outputIndices_)},
        inputRotationBaseIndices{std::move(inputRotationBaseIndices_)},
        outputRotationBaseIndices{std::move(outputRotationBaseIndices_)},
        instanceFactory{instanceFactory_} {
    }

    JointsOutputInstance::Pointer createInstance(MemoryResource* instanceMemRes) const override {
        return instanceFactory(instanceMemRes);
    }

    std::uint32_t getJointDeltaValueCountForLOD(std::uint16_t lod) const override {
        RL_UNUSED(lod);
        return {};
    }

    void calculate(const ControlsInputInstance* inputs, JointsOutputInstance* outputs, std::uint16_t lod) const override {
        assert(lod < inputIndices.size());
        assert(lod < outputIndices.size());
        assert(lod < inputRotationBaseIndices.size());
        assert(lod < outputRotationBaseIndices.size());
        const auto& inputIndicesForLOD = inputIndices[lod];
        const auto& outputIndicesForLOD = outputIndices[lod];
        const auto& inputRotationBaseIndicesForLOD = inputRotationBaseIndices[lod];
        const auto& outputRotationBaseIndicesForLOD = outputRotationBaseIndices[lod];
        const auto inputBuffer = inputs->getInputBuffer();
        auto outputBuffer = outputs->getOutputBuffer();

        for (std::size_t i = {}; i < inputIndicesForLOD.size(); ++i) {
            outputBuffer[outputIndicesForLOD[i]] += inputBuffer[inputIndicesForLOD[i]];
        }

        TRotationAdapter::adapt(inputBuffer, outputBuffer, inputRotationBaseIndicesForLOD, outputRotationBaseIndicesForLOD);
    }

    void calculate(const ControlsInputInstance* inputs,
                   JointsOutputInstance* outputs,
                   std::uint16_t lod,
                   std::uint16_t jointGroupIndex) const override {
        // Assume all joints are in a single joint group in this case
        RL_UNUSED(jointGroupIndex);
        calculate(inputs, outputs, lod);
    }

    void load(terse::BinaryInputArchive<BoundedIOStream>& archive) override {
        archive(inputIndices, outputIndices, inputRotationBaseIndices, outputRotationBaseIndices);
    }

    void save(terse::BinaryOutputArchive<BoundedIOStream>& archive) override {
        archive(inputIndices, outputIndices, inputRotationBaseIndices, outputRotationBaseIndices);
    }

private:
    Matrix<std::uint16_t> inputIndices;
    Matrix<std::uint16_t> outputIndices;
    Matrix<std::uint16_t> inputRotationBaseIndices;
    Matrix<std::uint16_t> outputRotationBaseIndices;
    JointsOutputInstance::Factory instanceFactory;
};

}  // namespace ml

}  // namespace rl4
