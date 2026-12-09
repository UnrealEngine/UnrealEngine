// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
