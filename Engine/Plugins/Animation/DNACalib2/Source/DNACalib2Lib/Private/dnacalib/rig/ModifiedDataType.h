// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <cstdint>

namespace dnac2 {

enum class ModifiedDataType : std::uint8_t {
    Joint = 1,
    CorrectiveBlendShape = 2,
    Sculpt = 4,
    Neutral = 8
};

}  // namespace dnac2
