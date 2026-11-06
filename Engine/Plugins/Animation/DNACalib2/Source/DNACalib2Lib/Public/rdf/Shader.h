// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <cstdint>

namespace rdf {

enum class ShaderType : std::uint16_t {
    Blinn = 1,
    DX11 = 2,
    Unspecified = static_cast<std::uint16_t>(-1)
};

}  // namespace rdf
