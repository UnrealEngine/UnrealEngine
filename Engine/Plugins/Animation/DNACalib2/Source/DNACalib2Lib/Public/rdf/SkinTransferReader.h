// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE SkinTransferReader {
protected:
    RDFAPI_MEMBER virtual ~SkinTransferReader();

public:
    /**
     * The number of skin transfer entries.
     * @return Skin transfer count.
     */
    virtual std::uint16_t getSkinTransferCount() const = 0;
    /**
     * Get the mesh index whose geometry will be affected by the final skinning data.
     * @param skinTransferIndex
     *     The index of the skin transfer entry whose data is being accessed.
     * @warning
     *     The index must be less than the value returned by getSkinTransferCount.
     * @return Index of mesh affected by skinning data.
     */
    virtual std::uint16_t getSkinTransferGeometryMeshIndex(std::uint16_t skinTransferIndex) const = 0;
    /**
     * Get the mesh index representing the mesh used for joints matching that carries the skinning data for mesh returned by
     * @getSkinTransferGeometryMeshIndex
     * @param skinTransferIndex
     *     The index of the skin transfer entry whose data is being accessed.
     * @warning
     *     The index must be less than the value returned by getSkinTransferCount.
     * @return Index of mesh carrying skinning data.
     */
    virtual std::uint16_t getSkinTransferTargetMeshIndex(std::uint16_t skinTransferIndex) const = 0;
    /**
     * Get the mesh index representing the mesh used for joints matching whose skinning data will be taken over and patched
     * with the mapping data.
     * @param skinTransferIndex
     *     The index of the skin transfer entry whose data is being accessed.
     * @warning
     *     The index must be less than the value returned by getSkinTransferCount.
     * @return Index of mesh carrying skinning data.
     */
    virtual std::uint16_t getSkinTransferSourceMeshIndex(std::uint16_t skinTransferIndex) const = 0;
    /**
     * The number of joint mappings within the specified skin transfer entry.
     * @param skinTransferIndex
     *     The index of the skin transfer entry whose data is being accessed.
     * @warning
     *     The index must be less than the value returned by getSkinTransferCount.
     * @return Joint mapping count.
     */
    virtual std::uint16_t getSkinTransferMappingCount(std::uint16_t skinTransferIndex) const = 0;
    /**
     * Get the joint index associated with the mesh returned by @getSkinTransferTargetMeshIndex, and which will take skinning
     * data from @getSkinTransferSourceJointIndices
     * @param skinTransferIndex
     *     The index of the skin transfer entry whose data is being accessed.
     * @warning
     *     The index must be less than the value returned by getSkinTransferCount.
     * @param mappingIndex
     *     The index of the mapping entry within the specified skin transfer entry.
     * @warning
     *     The index must be less than the value returned by getSkinTransferMappingCount.
     * @return Target joint index.
     */
    virtual std::uint16_t getSkinTransferTargetJointIndex(std::uint16_t skinTransferIndex, std::uint16_t mappingIndex) const = 0;
    /**
     * Get the joint indices associated with the mesh returned by @getSkinTransferSourceMeshIndex, and whose values will be
     * accumulated into @getSkinTransferTargetJointIndex
     * @param skinTransferIndex
     *     The index of the skin transfer entry whose data is being accessed.
     * @warning
     *     The index must be less than the value returned by getSkinTransferCount.
     * @param mappingIndex
     *     The index of the mapping entry within the specified skin transfer entry.
     * @warning
     *     The index must be less than the value returned by getSkinTransferMappingCount.
     * @return Source joint indices.
     */
    virtual ConstArrayView<std::uint16_t> getSkinTransferSourceJointIndices(std::uint16_t skinTransferIndex,
                                                                            std::uint16_t mappingIndex) const = 0;
};

}  // namespace rdf
