// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/Command.h"
#include "dnacalib/Defs.h"
#include "dnacalib/types/Aliases.h"

#include <cstdint>

namespace dnac {

class DNACalibDNAReader;

/**
    @brief SetSkinWeightsCommand is used to set new skin weights for a vertex in a mesh.
*/
class DNACAPI_TYPE SetSkinWeightsCommand : public Command {
public:
    DNACAPI_MEMBER explicit SetSkinWeightsCommand(MemoryResource* memRes = nullptr);
    DNACAPI_MEMBER SetSkinWeightsCommand(std::uint16_t meshIndex,
                                         std::uint32_t vertexIndex,
                                         ConstArrayView<float> weights,
                                         ConstArrayView<std::uint16_t> jointIndices,
                                         MemoryResource* memRes = nullptr);

    DNACAPI_MEMBER ~SetSkinWeightsCommand();

    SetSkinWeightsCommand(const SetSkinWeightsCommand&) = delete;
    SetSkinWeightsCommand& operator=(const SetSkinWeightsCommand&) = delete;

    DNACAPI_MEMBER SetSkinWeightsCommand(SetSkinWeightsCommand&&);
    DNACAPI_MEMBER SetSkinWeightsCommand& operator=(SetSkinWeightsCommand&&);

    /**
        @brief Method for setting the index of the targeted mesh.
        @param meshIndex
            The mesh index.
    */
    DNACAPI_MEMBER void setMeshIndex(std::uint16_t meshIndex);

    /**
        @brief Method for setting the index of the vertex to change.
        @param vertexIndex
            The vertex index.
    */
    DNACAPI_MEMBER void setVertexIndex(std::uint32_t vertexIndex);

    /**
        @brief Method for setting the weights with which joints influence the vertex in question.
        @param weights
            Weights for each joint that has an influence on the vertex.
    */
    DNACAPI_MEMBER void setWeights(ConstArrayView<float> weights);

    /**
        @brief Method for setting the joint indices of joints that influence the vertex in question.
        @param jointIndices
            Joint indices of joints that have an influence on the vertex.
    */
    DNACAPI_MEMBER void setJointIndices(ConstArrayView<std::uint16_t> jointIndices);
    DNACAPI_MEMBER void run(DNACalibDNAReader* output) override;

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac
