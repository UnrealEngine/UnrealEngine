// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE MeshReader {
protected:
    RDFAPI_MEMBER virtual ~MeshReader();

public:
    /**
     * Get meshes count.
     * @return Meshes count.
     */
    virtual std::uint16_t getMeshCount() const = 0;
    /**
     * Get mesh name.
     * @param meshIndex Mesh index.
     * @return Mesh name.
     */
    virtual StringView getMeshName(std::uint16_t meshIndex) const = 0;
    /**
     * Get corresponding shader index for given mesh index.
     * @param meshIndex Mesh index.
     * @return Mesh shader index.
     * @see ShaderReader
     */
    virtual std::uint16_t getMeshShaderIndex(std::uint16_t meshIndex) const = 0;
    /**
     * Get indication if mesh is being exported to the rig.
     *
     * Besides meshes that represent character model, sometimes proxy meshes are used during the rigging process.
     * This indicates if the given mesh should be exported to the DNA file, i.e. if it's a mesh representing character model.
     * For example, some meshes could be used only for calculation purposes, such as joints matching.
     * @param meshIndex Mesh index.
     * @return Boolean indicating if mesh is exported.
     */
    virtual bool getMeshExportedToRig(std::uint16_t meshIndex) const = 0;

    /**
     * Get mesh vertex count.
     * @param meshIndex Mesh index.
     * @return Number of vertices for a given mesh.
     */
    virtual std::uint32_t getMeshVertexCount(std::uint16_t meshIndex) const = 0;
    /**
     * Get mesh UV count.
     * @param meshIndex Mesh index.
     * @return Number of UVs for a given mesh.
     */
    virtual std::uint32_t getMeshUVCount(std::uint16_t meshIndex) const = 0;
    /**
     * Get mesh face count.
     * @param meshIndex Mesh index.
     * @return Number of geometry faces for a given mesh.
     */
    virtual std::uint32_t getMeshFaceCount(std::uint16_t meshIndex) const = 0;
    /**
        @brief List of vertex indices the belong to a face on the specified mesh.
        @param meshIndex
            A mesh's position in the zero-indexed array of meshes.
        @warning
            meshIndex must be less than the value returned by getMeshCount.
        @param faceIndex
            A face's position in the zero-indexed array of faces that belong to
            the above referenced mesh.
        @warning
            faceIndex must be less than the value returned by getMeshFaceCount.
        @return View over the list of vertex indices.
        @see getMeshVertexCount
    */
    virtual ConstArrayView<std::uint32_t> getMeshFaceVertexIndices(std::uint16_t meshIndex, std::uint32_t faceIndex) const = 0;

    /**
     * Get maximum number of skin weights influences per vertex for a given mesh.
     * @param meshIndex Mesh index.
     * @return Mesh maximum influences per vertex.
     */
    virtual std::uint16_t getMeshMaximumInfluencePerVertex(std::uint16_t meshIndex) const = 0;

    /**
     * Get blend shape channel count for a given mesh.
     * @param meshIndex Mesh index.
     * @return Number of blend shape channels.
     */
    virtual std::uint16_t getMeshBlendShapeChannelCount(std::uint16_t meshIndex) const = 0;
};

}  // namespace rdf
