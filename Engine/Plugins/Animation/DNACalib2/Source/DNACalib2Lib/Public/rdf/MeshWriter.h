// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE MeshWriter {
protected:
    RDFAPI_MEMBER virtual ~MeshWriter();

public:
    /**
     * Clears meshes data.
     */
    virtual void clearMeshes() = 0;
    /**
     * Set mesh name.
     * @param meshIndex Mesh index.
     * @param name Mesh name.
     * @note Mesh name has to be unique.
     */
    virtual void setMeshName(std::uint16_t meshIndex, const char* name) = 0;
    /**
     * Set corresponding shader index for given mesh index.
     * @param meshIndex Mesh index.
     * @param shaderIndex Mesh shader index.
     * @see ShaderWriter
     */
    virtual void setMeshShaderIndex(std::uint16_t meshIndex, std::uint16_t shaderIndex) = 0;
    /**
     * Set indication if mesh is being exported to the rig.
     *
     * Besides meshes that represent character model, sometimes proxy meshes are used during the rigging process.
     * This indicates if the given mesh should be exported to the DNA file, i.e. if it's a mesh representing character model.
     * For example, some meshes could be used only for calculation purposes, such as joints matching.
     * @param meshIndex Mesh index.
     * @param isExportedToRig Boolean indicating if mesh is exported.
     */
    virtual void setMeshExportedToRig(std::uint16_t meshIndex, bool isExportedToRig) = 0;

    /**
     * Set mesh vertex count.
     * @param meshIndex Mesh index.
     * @param vertexCount Number of vertices for a given mesh.
     */
    virtual void setMeshVertexCount(std::uint16_t meshIndex, std::uint32_t vertexCount) = 0;
    /**
     * Set mesh UV count.
     * @param meshIndex Mesh index.
     * @param uvCount Number of UVs for a given mesh.
     */
    virtual void setMeshUVCount(std::uint16_t meshIndex, std::uint32_t uvCount) = 0;
    /**
     * Set mesh face count.
     * @param meshIndex Mesh index.
     * @param faceCount Number of geometry faces for a given mesh.
     */
    virtual void setMeshFaceCount(std::uint16_t meshIndex, std::uint32_t faceCount) = 0;
    /**
        @brief Set list of vertex indices of a face on the specified mesh.
        @param meshIndex Mesh index.
        @param faceIndex Face index of the specified mesh.
        @param vertexIndices List of vertex indices.
        @param vertexCount Number of vertex indices.
    */
    virtual void setMeshFaceVertexIndices(std::uint16_t meshIndex,
                                          std::uint32_t faceIndex,
                                          const std::uint32_t* vertexIndices,
                                          std::uint32_t vertexCount) = 0;

    /**
     * Set maximum number of skin weights influences per vertex for a given mesh.
     * @param meshIndex Mesh index.
     * @param maxInfluencePerVertex Mesh maximum influences per vertex.
     */
    virtual void setMeshMaximumInfluencePerVertex(std::uint16_t meshIndex, std::uint16_t maxInfluencePerVertex) = 0;

    /**
     * Set blend shape channel count for a given mesh.
     * @param meshIndex Mesh index.
     * @param blendShapeChannelCount Number of blend shape channels.
     */
    virtual void setMeshBlendShapeChannelCount(std::uint16_t meshIndex, std::uint16_t blendShapeChannelCount) = 0;
};

}  // namespace rdf
