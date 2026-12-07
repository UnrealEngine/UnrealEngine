// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <cstdint>

namespace rl5 {

struct Extent {
    std::uint32_t rows;
    std::uint32_t cols;

    std::uint32_t size() const {
        return rows * cols;
    }
};

}  // namespace rl5
