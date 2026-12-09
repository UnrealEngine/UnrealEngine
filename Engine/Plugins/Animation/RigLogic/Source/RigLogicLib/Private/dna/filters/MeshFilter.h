// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna/TypeDefs.h"

#include <cstddef>
#include <cstdint>

namespace dna {

struct RawDefinition;
struct RawMachineLearnedBehavior;

class MeshFilter {
public:
    MeshFilter(MemoryResource* memRes_, bool* malformed_);
    void configure(std::uint16_t meshCount, UnorderedSet<std::uint16_t> allowedMeshIndices);
    void apply(RawDefinition& dest);
    void apply(RawMachineLearnedBehavior& dest);
    // Takes a mesh by its position in the geometry, which a file may state past the range of a 16-bit mesh index: no
    // LOD names such a mesh, and it does not pass
    bool passes(std::size_t index) const;

private:
    MemoryResource* memRes;
    UnorderedSet<std::uint16_t> passingIndices;
    UnorderedMap<std::uint16_t, std::uint16_t> remappedIndices;
    bool* malformed;
};

}  // namespace dna
