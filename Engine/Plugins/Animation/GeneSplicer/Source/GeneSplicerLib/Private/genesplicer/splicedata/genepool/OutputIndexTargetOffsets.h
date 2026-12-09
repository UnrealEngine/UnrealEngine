// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "genesplicer/TypeDefs.h"
#include "genesplicer/types/Aliases.h"
#include "genesplicer/types/BlockStorage.h"
#include "genesplicer/types/Matrix.h"
#include "genesplicer/types/VariableWidthMatrix.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace gs4 {

class OutputIndexTargetOffsets {

public:
    explicit OutputIndexTargetOffsets(std::uint16_t jointCount, MemoryResource* memRes);
    void reset();
    // Records the row that the pool's output index (jointIndex, outputOffset) lands on in the base archetype group that
    // receives it: its position within that group's output indices. An index the group does not name is left as is;
    // baseArchetypeCompatible refuses any pairing that would leave an active output unresolved.
    void mapOutputIndex(std::uint16_t jointIndex, std::uint8_t outputOffset, ConstArrayView<std::uint16_t> targetOutputIndices);
    const Matrix2D<std::size_t>& get() const;

private:
    // [jnt][outPos]=offset
    Matrix2D<std::size_t> offsets;
};

}  // namespace gs4
