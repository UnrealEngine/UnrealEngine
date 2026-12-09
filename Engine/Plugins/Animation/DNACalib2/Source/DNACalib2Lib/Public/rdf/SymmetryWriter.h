// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/Symmetry.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE SymmetryWriter {
protected:
    RDFAPI_MEMBER virtual ~SymmetryWriter();

public:
    /**
     * Set joints symmetry mapping.
     *
     * Symmetry splits rig into left and right sides.
     * Some joints have symmetry pairs, i.e. for jointA_l exists jointA_r.
     * Symmetry mapping is represented as follows:
     * for joints A_l, B, C_c, A_r with joint indices 0, 1, 2, 3, symmetry mapping is defined as 3, 1, 2, 0.
     * Joints that have a symmetry pair will point to its pair index,
     * while joints that do not have a symmetry pair will point to themselves.
     * @param jointMapping Array of joint indices.
     * @param count Joint indices count.
     * @see JointWriter
     */
    virtual void setSymmetryJointMappings(const std::uint16_t* jointMapping, std::uint16_t count) = 0;
    /**
     * Set joints symmetry sides.
     *
     * Some joints have symmetry pairs, i.e. for jointA_l exists jointA_r.
     * Symmetry sides are describes in the following way:
     * for joints A_l, B, C_c, A_r with joint indices 0, 1, 2, 3, symmetry sides are defined as Left, NoSymmetry, Center,
     * Right. Joints that do not have a symmetry pair are labeled as Center if they are on the symmetry axis, or as NoSymmetry
     * otherwise.
     * @param jointSide Array of joint symmetry sides.
     * @param count Joint symmetry sides count.
     */
    virtual void setSymmetryJointSides(const SymmetrySide* jointSide, std::uint16_t count) = 0;

    /**
     * Clears symmetry mesh data.
     *
     * Mesh symmetry is defined per mesh. Similar to joints, each mesh vertex can have symmetry pair.
     * Ones that do not have symmetry pairs are labeled as Center if they are on the symmetry axis, or
     * as NoSymmetry otherwise.
     */
    virtual void clearSymmetryMeshes() = 0;
    /**
     * Set mesh index for given symmetry mesh.
     * @param symmetryMeshIndex Symmetry mesh index.
     * @param meshIndex Mesh index.
     * @see MeshWriter
     */
    virtual void setSymmetryMeshMeshIndex(std::uint16_t symmetryMeshIndex, std::uint16_t meshIndex) = 0;
    /**
     * Set mesh vertex symmetry mapping.
     *
     * Symmetry splits rig into left and right sides.
     * Some vertices have symmetry pairs.
     * For example: for vertex indices 0, 1, 2, where vertex 0 is pair with vertex 2,
     * symmetry mapping is defined as 2, 1, 0. Vertices that have a symmetry pair will point to
     * its pair index, while vertices that do not have a symmetry pair will point to themselves.
     * @param symmetryMeshIndex Symmetry mesh index.
     * @param vertexMapping Array of vertex indices.
     * @param count Vertex indices count.
     */
    virtual void setSymmetryMeshVertexMappings(std::uint16_t symmetryMeshIndex,
                                               const std::uint32_t* vertexMapping,
                                               std::uint32_t count) = 0;
    /**
     * Set mesh vertex symmetry sides.
     *
     * Some vertices have symmetry pairs.
     * For example: for vertex indices 0, 1, 2, where vertex 0 is pair with vertex 2,
     * symmetry sides are defined as Left, Center, Right. Vertices that do not have
     * symmetry pair will be labeled as Center if they are on the symmetry axis, or as NoSymmetry otherwise.
     * @param symmetryMeshIndex Symmetry mesh index.
     * @param vertexSide Array of vertices symmetry sides.
     * @param count Vertex symmetry sides count.
     */
    virtual void setSymmetryMeshVertexSides(std::uint16_t symmetryMeshIndex,
                                            const SymmetrySide* vertexSide,
                                            std::uint32_t count) = 0;
};

}  // namespace rdf
