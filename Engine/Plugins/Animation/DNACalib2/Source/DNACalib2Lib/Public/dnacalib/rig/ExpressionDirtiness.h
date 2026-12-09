// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <cstdint>

namespace dnac2 {

enum class ExpressionDirtiness : std::uint8_t {
    None = 0,
    Sculpt = 1,
    CorrectiveBlendShape = 2,
    Joint = 4
};

inline ExpressionDirtiness operator|(ExpressionDirtiness lhs, ExpressionDirtiness rhs) {
    return static_cast<ExpressionDirtiness>(static_cast<std::uint8_t>(lhs) | static_cast<std::uint8_t>(rhs));
}

inline ExpressionDirtiness operator&(ExpressionDirtiness lhs, ExpressionDirtiness rhs) {
    return static_cast<ExpressionDirtiness>(static_cast<std::uint8_t>(lhs) & static_cast<std::uint8_t>(rhs));
}

inline ExpressionDirtiness operator^(ExpressionDirtiness lhs, ExpressionDirtiness rhs) {
    return static_cast<ExpressionDirtiness>(static_cast<std::uint8_t>(lhs) ^ static_cast<std::uint8_t>(rhs));
}

inline ExpressionDirtiness operator~(ExpressionDirtiness lhs) {
    return static_cast<ExpressionDirtiness>(~static_cast<std::uint8_t>(lhs));
}

inline ExpressionDirtiness operator|=(ExpressionDirtiness& lhs, ExpressionDirtiness rhs) {
    return lhs = (lhs | rhs);
}

inline ExpressionDirtiness operator&=(ExpressionDirtiness& lhs, ExpressionDirtiness rhs) {
    return lhs = (lhs & rhs);
}

inline ExpressionDirtiness operator^=(ExpressionDirtiness& lhs, ExpressionDirtiness rhs) {
    return lhs = (lhs ^ rhs);
}

}  // namespace dnac2
