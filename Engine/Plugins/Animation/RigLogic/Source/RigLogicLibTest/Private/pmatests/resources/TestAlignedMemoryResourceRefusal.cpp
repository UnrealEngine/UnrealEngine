// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "pmatests/Defs.h"

#include <pma/resources/AlignedMemoryResource.h>

#include <cstddef>
#include <limits>

// A wrapped size would reach the allocator as a small one and be handed a block that small.
TEST(AlignedMemoryResourceRefusalTest, ASizeThatWouldWrapIsRefused) {
    const std::size_t largest = std::numeric_limits<std::size_t>::max();
    pma::AlignedMemoryResource amr;
    ASSERT_EQ(amr.allocate(largest, 16u), nullptr);
    ASSERT_EQ(amr.allocate(largest - 7u, 16u), nullptr);
    ASSERT_EQ(amr.allocate(largest - 16u - sizeof(void*) + 1u, 16u), nullptr);
}

TEST(AlignedMemoryResourceRefusalTest, AnAlignmentThatIsNotAPowerOfTwoIsRefused) {
    pma::AlignedMemoryResource amr;
    ASSERT_EQ(amr.allocate(16u, 0u), nullptr);
    ASSERT_EQ(amr.allocate(16u, 3u), nullptr);
    ASSERT_EQ(amr.allocate(16u, 24u), nullptr);
    ASSERT_EQ(amr.allocate(0u, 0u), nullptr);
}
