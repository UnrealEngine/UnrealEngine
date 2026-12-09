// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/Defs.h"
#include "dnacalib/types/Aliases.h"

#include <cstdint>

namespace dnac2 {

class RigDelta {
public:
    DNAC2API static const StatusCode NoDeltaForExpressionError;

    DNAC2API explicit RigDelta(ConstArrayView<std::uint16_t> expressionIndices,
                               const RigDefinitionReader* rdfReader,
                               MemoryResource* memRes = nullptr);
    DNAC2API ~RigDelta();

    DNAC2API ConstArrayView<std::uint16_t> getExpressionIndices() const;
    DNAC2API ConstArrayView<float> getJointDeltas(std::uint16_t expressionIndex, std::uint16_t phaseIndex) const;
    DNAC2API ConstArrayView<std::uint32_t> getCorrectiveBlendShapeVertexIndices(std::uint16_t expressionIndex,
                                                                                std::uint16_t phaseIndex,
                                                                                std::uint16_t meshIndex) const;
    DNAC2API ConstArrayView<fvec3> getCorrectiveBlendShapeDeltas(std::uint16_t expressionIndex,
                                                                 std::uint16_t phaseIndex,
                                                                 std::uint16_t meshIndex) const;

    DNAC2API void setJointDeltas(std::uint16_t expressionIndex, std::uint16_t phaseIndex, ConstArrayView<float> deltas);
    DNAC2API void setCorrectiveBlendShapeDeltas(std::uint16_t expressionIndex,
                                                std::uint16_t phaseIndex,
                                                std::uint16_t meshIndex,
                                                ConstArrayView<std::uint32_t> vertexIndices,
                                                ConstArrayView<fvec3> deltas);

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac2
