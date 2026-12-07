// Copyright Epic Games, Inc. All Rights Reserved.

#include "triotests/Defs.h"

#include "trio/types/Status.h"

#include <cstddef>

TEST(StatusTest, BytesOfProjectsTheByteCountAResultCarries) {
    ASSERT_EQ(bytesOf(trio::Result{trio::Status::Ok, 7ul}), 7ul);
    ASSERT_EQ(bytesOf(trio::Result{trio::Status::ReadFailed, 0ul}), 0ul);
    ASSERT_EQ(bytesOf(trio::Result{trio::Status::CounterpartStalled, 3ul}), 3ul);
}
