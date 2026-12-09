// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE LODWriter {
protected:
    RDFAPI_MEMBER virtual ~LODWriter();

public:
    /**
     * Clears LOD data.
     *
     * Rigs can have multiple LODs. MetaHuman rig has 8 LODs.
     * Each LOD defines which rig elements are being evaluated and updated, such as joint transformations, blend shape
     * activations, animated maps activation, PSD nets activations, and which meshes are displayed.
     */
    virtual void clearLODs() = 0;
    /**
     * Set PSD indices that are activated for a given LOD.
     * @param lod LOD level.
     * @param psdNetIndices Array of PSD net indices.
     * @param count PSD net count.
     * @see PSDNetWriter
     */
    virtual void setLODPSDNetIndices(std::uint16_t lod, const std::uint16_t* psdNetIndices, std::uint16_t count) = 0;
    /**
     * Set joint indices that are activated for a given LOD.
     * @param lod LOD level.
     * @param jointIndices Array of joint indices.
     * @param count Joint count.
     * @see JointWriter
     */
    virtual void setLODJointIndices(std::uint16_t lod, const std::uint16_t* jointIndices, std::uint16_t count) = 0;
    /**
     * Set blend shape channel indices that are activated for a given LOD.
     * @param lod LOD level.
     * @param blendShapeChannelIndices Array of blend shape channel indices.
     * @param count Blend shape channel count.
     */
    virtual void setLODBlendShapeChannelIndices(std::uint16_t lod,
                                                const std::uint16_t* blendShapeChannelIndices,
                                                std::uint16_t count) = 0;
    /**
     * Set animated map channel indices that are activated for a given LOD.
     * @param lod LOD level.
     * @param animatedMapChannelIndices Array of animated map channel indices.
     * @param count Animated map channel count.
     */
    virtual void setLODAnimatedMapChannelIndices(std::uint16_t lod,
                                                 const std::uint16_t* animatedMapChannelIndices,
                                                 std::uint16_t count) = 0;
    /**
     * Set mesh indices that are being displayed for a given LOD.
     * @param lod LOD level.
     * @param meshIndices Array of mesh indices.
     * @param count Mesh count.
     * @see MeshWriter
     */
    virtual void setLODMeshIndices(std::uint16_t lod, const std::uint16_t* meshIndices, std::uint16_t count) = 0;
};

}  // namespace rdf
