// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/Command.h"
#include "dnacalib/Defs.h"
#include "dnacalib/commands/VectorOperations.h"
#include "dnacalib/types/Aliases.h"

#include <cstdint>

namespace dnac2 {

class DNACalibDNAReader;

/**
    @brief SetBlendShapeTargetDeltasCommand is used to change blend shape target deltas.
*/
class DNAC2API_TYPE SetBlendShapeTargetDeltasCommand : public Command {
public:
    DNAC2API_MEMBER static const sc::StatusCode VertexIndicesOutOfBoundsError;
    DNAC2API_MEMBER static const sc::StatusCode NoVertexIndicesSetError;
    DNAC2API_MEMBER static const sc::StatusCode DeltasVertexIndicesCountMismatch;
    DNAC2API_MEMBER static const sc::StatusCode DeltasMasksCountMismatch;

public:
    DNAC2API_MEMBER explicit SetBlendShapeTargetDeltasCommand(MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER SetBlendShapeTargetDeltasCommand(std::uint16_t meshIndex,
                                                     std::uint16_t blendShapeTargetIndex,
                                                     ConstArrayView<Vector3> deltas,
                                                     ConstArrayView<std::uint32_t> vertexIndices,
                                                     VectorOperation operation,
                                                     MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER SetBlendShapeTargetDeltasCommand(std::uint16_t meshIndex,
                                                     std::uint16_t blendShapeTargetIndex,
                                                     ConstArrayView<float> xs,
                                                     ConstArrayView<float> ys,
                                                     ConstArrayView<float> zs,
                                                     ConstArrayView<std::uint32_t> vertexIndices,
                                                     VectorOperation operation,
                                                     MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER SetBlendShapeTargetDeltasCommand(std::uint16_t meshIndex,
                                                     std::uint16_t blendShapeTargetIndex,
                                                     ConstArrayView<Vector3> deltas,
                                                     ConstArrayView<std::uint32_t> vertexIndices,
                                                     ConstArrayView<float> masks,
                                                     VectorOperation operation,
                                                     MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER SetBlendShapeTargetDeltasCommand(std::uint16_t meshIndex,
                                                     std::uint16_t blendShapeTargetIndex,
                                                     ConstArrayView<float> xs,
                                                     ConstArrayView<float> ys,
                                                     ConstArrayView<float> zs,
                                                     ConstArrayView<std::uint32_t> vertexIndices,
                                                     ConstArrayView<float> masks,
                                                     VectorOperation operation,
                                                     MemoryResource* memRes = nullptr);

    DNAC2API_MEMBER ~SetBlendShapeTargetDeltasCommand();

    SetBlendShapeTargetDeltasCommand(const SetBlendShapeTargetDeltasCommand&) = delete;
    SetBlendShapeTargetDeltasCommand& operator=(const SetBlendShapeTargetDeltasCommand&) = delete;

    DNAC2API_MEMBER SetBlendShapeTargetDeltasCommand(SetBlendShapeTargetDeltasCommand&&);
    DNAC2API_MEMBER SetBlendShapeTargetDeltasCommand& operator=(SetBlendShapeTargetDeltasCommand&&);

    /**
        @brief Method for setting the index of the mesh whose blend shape target to change.
        @param meshIndex
            The mesh index.
    */
    DNAC2API_MEMBER void setMeshIndex(std::uint16_t meshIndex);
    /**
        @brief Method for setting the index of the blend shape target to change.
        @param blendShapeTargetIndex
            The blend shape target index.
    */
    DNAC2API_MEMBER void setBlendShapeTargetIndex(std::uint16_t blendShapeTargetIndex);

    /**
        @brief Method for setting the values used to calculate new deltas for blend shape target.
        @param deltas
            The values used in calculation.
    */
    DNAC2API_MEMBER void setDeltas(ConstArrayView<Vector3> deltas);

    /**
        @brief Method for setting the values used to calculate new deltas for blend shape target.
        @param xs
            The X values for each delta.
        @param ys
            The Y values for each delta.
        @param zs
            The Z values for each delta.
    */
    DNAC2API_MEMBER void setDeltas(ConstArrayView<float> xs, ConstArrayView<float> ys, ConstArrayView<float> zs);

    /**
        @brief Method for setting the vertex indices that correspond to new deltas.
        @param vertexIndices
            The vertexIndices.
    */
    DNAC2API_MEMBER void setVertexIndices(ConstArrayView<std::uint32_t> vertexIndices);

    /**
        @brief Method for setting masks used to calculate new deltas for blend shape target.
        @note
            If no masks are set, default weight value of 1 is used for each delta.
        @param masks
            The weights for each delta.
    */
    DNAC2API_MEMBER void setMasks(ConstArrayView<float> masks);

    /**
        @brief Method for setting the type of operation used to calculate new deltas for blend shape target.
        @note
            Available operations are: Interpolate, Add, Subtract and Multiply. Each delta is calculated based on the provided
       operation type in the following way:

            Interpolate: \f$newValue = previousValue * (1 - weight) + setValue * weight\f$\n
            Add: \f$newValue = previousValue + (setValue * weight)\f$\n
            Subtract: \f$newValue = previousValue - (setValue * weight)\f$\n
            Multiply: \f$newValue = previousValue * (setValue * weight)\f$\n

            setValue is the value from new deltas that were set, and weight is the value from masks array.
        @param operation
            The operation to use.
    */
    DNAC2API_MEMBER void setOperation(VectorOperation operation);
    DNAC2API_MEMBER void run(DNACalibDNAReader* output) override;

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac2
