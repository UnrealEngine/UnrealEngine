// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE LODReader {
protected:
    RDFAPI_MEMBER virtual ~LODReader();

public:
    /**
     * Get LOD count.
     *
     * Rigs can have multiple LODs. MetaHuman rig has 8 LODs.
     * Each LOD defines which rig elements are being evaluated and updated, such as joint transformations, blend shape
     * activations, animated maps activation, PSD nets activations, and which meshes are displayed.
     * @return LOD count.
     */
    virtual std::uint16_t getLODCount() const = 0;
    /**
     * Get PSD indices that are activated for a given LOD.
     * @param lod LOD level.
     * @return Array of PSD net indices.
     * @see PSDNetReader
     */
    virtual ConstArrayView<std::uint16_t> getLODPSDNetIndices(std::uint16_t lod) const = 0;
    /**
     * Get joint indices that are activated for a given LOD.
     * @param lod LOD level.
     * @return Array of joint indices.
     * @see JointReader
     */
    virtual ConstArrayView<std::uint16_t> getLODJointIndices(std::uint16_t lod) const = 0;
    /**
     * Get blend shape channel indices that are activated for a given LOD.
     * @param lod LOD level.
     * @return Array of blend shape channel indices.
     */
    virtual ConstArrayView<std::uint16_t> getLODBlendShapeChannelIndices(std::uint16_t lod) const = 0;
    /**
     * Get animated map channel indices that are activated for a given LOD.
     * @param lod LOD level.
     * @return Array of animated map channel indices.
     */
    virtual ConstArrayView<std::uint16_t> getLODAnimatedMapChannelIndices(std::uint16_t lod) const = 0;
    /**
     * Get mesh indices that are being displayed for a given LOD.
     * @param lod LOD level.
     * @return Array of mesh indices.
     * @see MeshReader
     */
    virtual ConstArrayView<std::uint16_t> getLODMeshIndices(std::uint16_t lod) const = 0;
};

}  // namespace rdf
