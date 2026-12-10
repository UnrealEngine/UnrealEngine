// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rltests/Defs.h"

#include "riglogic/TypeDefs.h"
#include "riglogic/types/BoundedInputArchive.h"

#include <array>
#include <cstddef>

namespace {

using Bytes = std::array<char, sizeof(float) * 9ul>;

Bytes bytesOf(trio::MemoryStream* stream) {
    Bytes bytes = {};
    EXPECT_EQ(stream->size(), bytes.size());
    stream->seek(0ul);
    const trio::Result got = stream->read(bytes.data(), bytes.size());
    EXPECT_TRUE(got.status == trio::Status::Ok);
    EXPECT_EQ(got.bytes, bytes.size());
    return bytes;
}

// A snapshot stores an fmat3 as its nine elements row by row, the order every snapshot written so far carries.
TEST(FMat3SerializerTest, SnapshotBytesAreTheElementsRowByRow) {
    tdm::fmat3 matrix{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f};
    auto matrixStream = pma::makeScoped<trio::MemoryStream>();
    terse::BinaryOutputArchive<rl4::BoundedIOStream> matrixOutput{matrixStream.get()};
    matrixOutput << matrix;

    auto elementStream = pma::makeScoped<trio::MemoryStream>();
    terse::BinaryOutputArchive<rl4::BoundedIOStream> elementOutput{elementStream.get()};
    for (std::size_t i = {}; i < 9ul; ++i) {
        float element = static_cast<float>(i + 1ul);
        elementOutput << element;
    }
    ASSERT_EQ(bytesOf(matrixStream.get()), bytesOf(elementStream.get()));

    matrixStream->seek(0ul);
    tdm::fmat3 restored;
    rl4::BoundedInputArchive input{matrixStream.get()};
    input >> restored;
    ASSERT_TRUE(input.isOk());
    ASSERT_TRUE(restored == matrix);
    // A column walk would have read the second row's first element here.
    ASSERT_EQ(restored[0][1], 2.0f);
}

}  // namespace
