// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "pmatests/Defs.h"

#include <pma/resources/AlignedMemoryResource.h>

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace {

const std::size_t blockCount = 256u;

class AlignedMemoryResourceFallbackTest : public ::testing::TestWithParam<std::size_t> {};

// Releases every block allocated so far, also when an assertion ends the test early.
struct Blocks {
    pma::AlignedMemoryResource* amr;
    std::size_t alignment;
    void* blocks[blockCount];

    ~Blocks() {
        for (std::size_t i = 0u; i < blockCount; ++i) {
            amr->deallocate(blocks[i], i + 1u, alignment);
        }
    }
};

}  // namespace

// Blocks of every size from 1 to 256 bytes, live at once: a block that overlaps the address stored ahead of another,
// or is freed from an address other than the one allocated, fails here or under a sanitizer.
TEST_P(AlignedMemoryResourceFallbackTest, EveryBlockIsAlignedAndFreedFromTheAddressAllocated) {
    pma::AlignedMemoryResource amr;
    Blocks live{&amr, GetParam(), {}};
    for (std::size_t i = 0u; i < blockCount; ++i) {
        live.blocks[i] = amr.allocate(i + 1u, live.alignment);
        ASSERT_NE(live.blocks[i], nullptr);
        ASSERT_EQ(reinterpret_cast<std::uintptr_t>(live.blocks[i]) & (live.alignment - 1u), static_cast<std::uintptr_t>(0));
        std::memset(live.blocks[i], static_cast<int>(i), i + 1u);
    }
    for (std::size_t i = 0u; i < blockCount; ++i) {
        const unsigned char* bytes = static_cast<const unsigned char*>(live.blocks[i]);
        for (std::size_t j = 0u; j <= i; ++j) {
            ASSERT_EQ(bytes[j], static_cast<unsigned char>(i));
        }
    }
}

INSTANTIATE_TEST_SUITE_P(AlignedMemoryResourceFallbackTest,
                         AlignedMemoryResourceFallbackTest,
                         ::testing::Values(1u, 16u, 64u, 128u, 256u, 512u, 1024u, 4096u));
