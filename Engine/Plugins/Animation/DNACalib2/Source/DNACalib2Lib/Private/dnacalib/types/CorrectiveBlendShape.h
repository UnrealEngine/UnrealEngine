// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/TypeDefs.h"

namespace dnac2 {

class CorrectiveBlendShape {
public:
    using allocator_type = PolyAllocator<fvec3>;

    CorrectiveBlendShape(ConstArrayView<std::uint32_t> vertexIndices,
                         ConstArrayView<fvec3> deltas,
                         std::uint32_t meshVertexCount,
                         const allocator_type& allocator);
    CorrectiveBlendShape(std::uint32_t meshVertexCount, const allocator_type& allocator);

    explicit CorrectiveBlendShape(const allocator_type& allocator);
    CorrectiveBlendShape(const CorrectiveBlendShape& rhs, const allocator_type& allocator);
    CorrectiveBlendShape(CorrectiveBlendShape&& rhs, const allocator_type& allocator);

    CorrectiveBlendShape(ConstArrayView<std::uint32_t> vertexIndices_,
                         ConstArrayView<float> deltaXs,
                         ConstArrayView<float> deltaYs,
                         ConstArrayView<float> deltaZs,
                         std::uint32_t meshVertexCount,
                         const allocator_type& allocator);
    // values less than or equal will be removed
    void sparsify(float cutOff = 0.0f);
    void densify();

    /**
        This leaves cbs in dense state.
    */
    void addWeighted(const CorrectiveBlendShape& rhs, float weight);

    bool isDense() const;
    bool isSparse() const;

    std::uint32_t getMeshVertexCount() const;
    void setMeshVertexCount(std::uint32_t meshVertexCount);

    ArrayView<fvec3> getDeltas();
    ConstArrayView<fvec3> getDeltas() const;
    ConstArrayView<std::uint32_t> getVertexIndices() const;
    /**
        This does not set mesh vertex count to 0.
    */
    void clear();

private:
    Vector<fvec3> deltas;
    Vector<std::uint32_t> vertexIndices;
    std::uint32_t vertexCount;
};
}  // namespace dnac2
