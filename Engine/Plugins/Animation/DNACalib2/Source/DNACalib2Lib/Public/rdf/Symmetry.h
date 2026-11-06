// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <cstdint>

namespace rdf {

enum class SymmetrySide : std::uint16_t {
    Left = 1,
    Right = 2,
    Center = 3,
    NoSymmetry = 4,
    Unspecified = static_cast<std::uint16_t>(-1)
};

}  // namespace rdf
