// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <cstdint>

namespace rdf {

enum class ShaderType : std::uint16_t {
    Blinn = 1,
    DX11 = 2,
    Unspecified = static_cast<std::uint16_t>(-1)
};

}  // namespace rdf
