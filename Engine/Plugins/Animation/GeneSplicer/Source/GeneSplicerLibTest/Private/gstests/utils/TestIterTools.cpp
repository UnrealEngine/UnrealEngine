// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "genesplicer/utils/IterTools.h"
#include "gstests/Defs.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <cstddef>
#include <vector>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace gs4 {

TEST(TestIterTools, SafeCopyTruncatesToDestinationCapacity) {
    // The destination capacity bounds the copy: a source longer than the buffer it is paired with must not run past
    // it (constructWithPadding pairs each of xs/ys/zs with a buffer sized from xs alone).
    const std::vector<float> source{1.0f, 2.0f, 3.0f, 4.0f};
    std::vector<float> destination(2u, 0.0f);
    safeCopy(source.begin(), source.end(), destination.data(), destination.size());
    ASSERT_EQ(destination[0], 1.0f);
    ASSERT_EQ(destination[1], 2.0f);

    // A shorter source copies only what it has.
    std::vector<float> wider(4u, 0.0f);
    safeCopy(source.begin(), source.begin() + 1, wider.data(), wider.size());
    ASSERT_EQ(wider[0], 1.0f);
    ASSERT_EQ(wider[1], 0.0f);
}

}  // namespace gs4
