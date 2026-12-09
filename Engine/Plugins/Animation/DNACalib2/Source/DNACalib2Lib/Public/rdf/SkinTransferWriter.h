// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE SkinTransferWriter {
protected:
    RDFAPI_MEMBER virtual ~SkinTransferWriter();

public:
    /**
     * Clears skin transfer parameters.
     */
    virtual void clearSkinTransfers() = 0;
    /**
     * Set the mesh index whose geometry will be affected by the final skinning data.
     * @param skinTransferIndex
     *     The index of the skin transfer entry whose data is being accessed.
     * @param meshIndex
     *     The index of the mesh that will be affected by the final skinning data.
     */
    virtual void setSkinTransferGeometryMeshIndex(std::uint16_t skinTransferIndex, std::uint16_t meshIndex) = 0;
    /**
     * Set the mesh index representing the mesh used for joints matching that carries the skinning data for mesh returned by
     * @getSkinTransferGeometryMeshIndex
     * @param skinTransferIndex
     *     The index of the skin transfer entry whose data is being accessed.
     * @param meshIndex
     *     The index of the mesh used for joints matching that carries the skinning data.
     */
    virtual void setSkinTransferTargetMeshIndex(std::uint16_t skinTransferIndex, std::uint16_t meshIndex) = 0;
    /**
     * Get the mesh index representing the mesh used for joints matching whose skinning data will be taken over and patched
     * with the mapping data.
     * @param skinTransferIndex
     *     The index of the skin transfer entry whose data is being accessed.
     * @param meshIndex
     *     The index of the mesh representing the mesh used for joints matching whose skinning data will be taken over and
     * patched with the mapping data.
     */
    virtual void setSkinTransferSourceMeshIndex(std::uint16_t skinTransferIndex, std::uint16_t meshIndex) = 0;
    /**
     * Clear mapping entries within the speicifed skin transfer entry.
     * @param skinTransferIndex
     *     The index of the skin transfer entry whose data is being accessed.
     */
    virtual void clearSkinTransferMappings(std::uint16_t skinTransferIndex) = 0;
    /**
     * Set the joint index associated with the mesh returned by @getSkinTransferTargetMeshIndex, and which will take skinning
     * data from @getSkinTransferSourceJointIndices
     * @param skinTransferIndex
     *     The index of the skin transfer entry whose data is being accessed.
     * @param mappingIndex
     *     The index of the mapping entry within the specified skin transfer entry.
     * @param jointIndex
     *     The target joint index.
     */
    virtual void setSkinTransferTargetJointIndex(std::uint16_t skinTransferIndex,
                                                 std::uint16_t mappingIndex,
                                                 std::uint16_t jointIndex) = 0;
    /**
     * Get the joint indices associated with the mesh returned by @getSkinTransferSourceMeshIndex, and whose values will be
     * accumulated into @getSkinTransferTargetJointIndex
     * @param skinTransferIndex
     *     The index of the skin transfer entry whose data is being accessed.
     * @param mappingIndex
     *     The index of the mapping entry within the specified skin transfer entry.
     * @param jointIndices
     *     Array of source joint indices.
     * @param count
     *     Number of joint indices in array.
     * @return Source joint indices.
     */
    virtual void setSkinTransferSourceJointIndices(std::uint16_t skinTransferIndex,
                                                   std::uint16_t mappingIndex,
                                                   const std::uint16_t* jointIndices,
                                                   std::uint16_t count) = 0;
};

}  // namespace rdf
