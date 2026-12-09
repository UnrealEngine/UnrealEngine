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
    @brief SetVertexPositionsCommand is used to change vertex positions values.
*/
class DNAC2API_TYPE SetVertexPositionsCommand : public Command {
public:
    DNAC2API_MEMBER static const sc::StatusCode PositionsMasksCountMismatch;

public:
    DNAC2API_MEMBER explicit SetVertexPositionsCommand(MemoryResource* memRes = nullptr);

    DNAC2API_MEMBER SetVertexPositionsCommand(std::uint16_t meshIndex,
                                              ConstArrayView<Vector3> positions,
                                              VectorOperation operation,
                                              MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER SetVertexPositionsCommand(std::uint16_t meshIndex,
                                              ConstArrayView<float> xs,
                                              ConstArrayView<float> ys,
                                              ConstArrayView<float> zs,
                                              VectorOperation operation,
                                              MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER SetVertexPositionsCommand(std::uint16_t meshIndex,
                                              ConstArrayView<Vector3> positions,
                                              ConstArrayView<float> masks,
                                              VectorOperation operation,
                                              MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER SetVertexPositionsCommand(std::uint16_t meshIndex,
                                              ConstArrayView<float> xs,
                                              ConstArrayView<float> ys,
                                              ConstArrayView<float> zs,
                                              ConstArrayView<float> masks,
                                              VectorOperation operation,
                                              MemoryResource* memRes = nullptr);

    DNAC2API_MEMBER ~SetVertexPositionsCommand();

    SetVertexPositionsCommand(const SetVertexPositionsCommand&) = delete;
    SetVertexPositionsCommand& operator=(const SetVertexPositionsCommand&) = delete;

    DNAC2API_MEMBER SetVertexPositionsCommand(SetVertexPositionsCommand&&);
    DNAC2API_MEMBER SetVertexPositionsCommand& operator=(SetVertexPositionsCommand&&);

    /**
        @brief Method for setting the index of the mesh to change.
        @param meshIndex
            The mesh index.
    */
    DNAC2API_MEMBER void setMeshIndex(std::uint16_t meshIndex);

    /**
        @brief Method for setting the vertex positions used to calculate new values.
        @param positions
            The vertex positions.
    */
    DNAC2API_MEMBER void setPositions(ConstArrayView<Vector3> positions);

    /**
        @brief Method for setting the vertex positions used to calculate new values.
        @param xs
            The X coordinates for each vertex.
        @param ys
            The Y coordinates for each vertex.
        @param zs
            The Z coordinates for each vertex.
    */
    DNAC2API_MEMBER void setPositions(ConstArrayView<float> xs, ConstArrayView<float> ys, ConstArrayView<float> zs);

    /**
        @brief Method for setting vertex masks used to calculate new vertex position values.
        @note
            If no masks are set, default weight value of 1 is used for each vertex.
        @param masks
            The weights for each vertex.
    */
    DNAC2API_MEMBER void setMasks(ConstArrayView<float> masks);

    /**
        @brief Method for setting the type of operation used to calculate new vertex position values.
        @note
            Available operations are: Interpolate, Add, Subtract and Multiply. Each position is calculated based on the provided
       operation type in the following way:

            Interpolate: \f$newValue = previousValue * (1 - weight) + setValue * weight\f$\n
            Add: \f$newValue = previousValue + (setValue * weight)\f$\n
            Subtract: \f$newValue = previousValue - (setValue * weight)\f$\n
            Multiply: \f$newValue = previousValue * (setValue * weight)\f$\n

            setValue is the value from new positions that were set, and weight is the value from masks array.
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
