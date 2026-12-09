// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna/TypeDefs.h"

#include <cstdint>

namespace dna {

struct RawDefinition;
struct RawMesh;

class BlendShapeFilter {
public:
    BlendShapeFilter(MemoryResource* memRes_, bool* malformed_);
    void configure(std::uint16_t blendShapeCount, UnorderedSet<std::uint16_t> allowedBlendShapeIndices);
    void apply(RawDefinition& dest);
    void apply(RawMesh& dest);
    bool passes(std::uint16_t index) const;
    std::uint16_t remapped(std::uint16_t index) const;

private:
    MemoryResource* memRes;
    UnorderedSet<std::uint16_t> passingIndices;
    UnorderedMap<std::uint16_t, std::uint16_t> remappedIndices;
    bool* malformed;
};

}  // namespace dna
