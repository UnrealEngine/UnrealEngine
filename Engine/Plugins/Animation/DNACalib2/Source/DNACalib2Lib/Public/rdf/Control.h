// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <cstdint>

namespace rdf {

enum class ControlType : std::uint16_t {
    Raw,
    PSD,
    ML,
    RBF,
    Unspecified = static_cast<std::uint16_t>(-1)
};

}  // namespace rdf
