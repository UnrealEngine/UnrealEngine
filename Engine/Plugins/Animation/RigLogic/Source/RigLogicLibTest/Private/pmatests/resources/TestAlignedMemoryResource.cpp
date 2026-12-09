// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "pmatests/Defs.h"

#include <pma/resources/AlignedMemoryResource.h>

#include <cstdint>
#include <cstring>

namespace {

class AlignedMemoryResourceTest : public ::testing::TestWithParam<std::size_t> {};

}  // namespace

TEST_P(AlignedMemoryResourceTest, AlignmentRequirementHonored) {
    std::size_t allocSize = 1024u;
    std::size_t alignment = GetParam();
    pma::AlignedMemoryResource amr;
    void* ptr = amr.allocate(allocSize, alignment);
    ASSERT_NE(ptr, nullptr);
    ASSERT_EQ(reinterpret_cast<std::uintptr_t>(ptr) & (alignment - 1), static_cast<std::uintptr_t>(0));
    std::memset(ptr, 0xA5, allocSize);
    amr.deallocate(ptr, allocSize, alignment);
}

// A size of 0 hands out an aligned block, freed like any other, on every branch.
TEST_P(AlignedMemoryResourceTest, SizeZeroHandsOutAnAlignedBlock) {
    std::size_t alignment = GetParam();
    pma::AlignedMemoryResource amr;
    void* ptr = amr.allocate(0u, alignment);
    ASSERT_NE(ptr, nullptr);
    ASSERT_EQ(reinterpret_cast<std::uintptr_t>(ptr) & (alignment - 1), static_cast<std::uintptr_t>(0));
    amr.deallocate(ptr, 0u, alignment);
}

INSTANTIATE_TEST_SUITE_P(AlignedMemoryResourceTest,
                         AlignedMemoryResourceTest,
                         ::testing::Values(1u, 2u, 4u, 8u, 64u, 1024u, 4096u));

TEST(AlignedMemoryResourceDeallocateTest, NullIsIgnored) {
    pma::AlignedMemoryResource amr;
    amr.deallocate(nullptr, 16u, 16u);
}
