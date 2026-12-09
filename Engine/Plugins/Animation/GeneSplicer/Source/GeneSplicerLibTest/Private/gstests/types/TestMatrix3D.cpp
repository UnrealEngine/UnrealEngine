// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "genesplicer/splicedata/GenePoolMask.h"
#include "genesplicer/splicedata/genepool/stream/FilteredInputArchive.h"
#include "genesplicer/splicedata/genepool/stream/FilteredOutputArchive.h"
#include "genesplicer/types/Matrix.h"
#include "gstests/Defs.h"
#include "gstests/StreamBytes.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#include <cstdint>
#include <memory>
#include <numeric>
#include <vector>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace gs4 {

class TestMatrix3D : public ::testing::Test {
protected:
    AlignedMemoryResource memRes;
};

TEST_F(TestMatrix3D, Constructor0) {
    std::size_t expectedZCount = 0u;
    std::size_t expectedYCount = 0u;
    std::size_t expectedXCount = 0u;
    std::size_t expectedSize = 0u;

    Matrix3D<std::uint16_t> matrix{&memRes};

    ASSERT_EQ(matrix.zCount(), expectedZCount);
    ASSERT_EQ(matrix.yCount(), expectedYCount);
    ASSERT_EQ(matrix.xCount(), expectedXCount);
    ASSERT_EQ(matrix.size(), expectedSize);
}

TEST_F(TestMatrix3D, Constructor1) {
    std::size_t expectedZCount = 4u;
    std::size_t expectedYCount = 7u;
    std::size_t expectedXCount = 3u;
    std::size_t expectedSize = expectedZCount * expectedYCount * expectedXCount;
    Matrix3D<std::uint16_t> matrix{expectedZCount, expectedYCount, expectedXCount, &memRes};

    ASSERT_EQ(matrix.zCount(), expectedZCount);
    ASSERT_EQ(matrix.yCount(), expectedYCount);
    ASSERT_EQ(matrix.xCount(), expectedXCount);
    ASSERT_EQ(matrix.size(), expectedSize);

    Vector<std::uint16_t> expectedValues{expectedSize, {}, &memRes};
    ASSERT_ELEMENTS_EQ(expectedValues.data(), matrix.data(), expectedSize);
}

TEST_F(TestMatrix3D, Constructor2) {
    std::size_t expectedZCount = 6u;
    std::size_t expectedYCount = 6u;
    std::size_t expectedXCount = 6u;
    std::size_t expectedSize = expectedZCount * expectedYCount * expectedXCount;
    Matrix3D<std::uint16_t> expectedMatrix{expectedZCount, expectedYCount, expectedXCount, &memRes};
    std::iota(expectedMatrix.data(), expectedMatrix.data() + expectedMatrix.size(), static_cast<std::uint16_t>(0u));
    Matrix3D<std::uint16_t> matrix{expectedMatrix, &memRes};

    ASSERT_EQ(matrix.zCount(), expectedZCount);
    ASSERT_EQ(matrix.yCount(), expectedYCount);
    ASSERT_EQ(matrix.xCount(), expectedXCount);
    ASSERT_EQ(matrix.size(), expectedSize);

    ASSERT_ELEMENTS_EQ(expectedMatrix.data(), matrix.data(), expectedSize);
}

TEST_F(TestMatrix3D, Constructor3) {
    std::size_t expectedZCount = 5u;
    std::size_t expectedYCount = 7u;
    std::size_t expectedXCount = 2u;
    std::size_t expectedSize = expectedZCount * expectedYCount * expectedXCount;
    Matrix3D<std::uint16_t> expectedMatrix{expectedZCount, expectedYCount, expectedXCount, &memRes};
    std::iota(expectedMatrix.data(), expectedMatrix.data() + expectedMatrix.size(), static_cast<std::uint16_t>(0u));
    Matrix3D<std::uint16_t> tempMatrix{expectedMatrix, &memRes};
    Matrix3D<std::uint16_t> matrix{std::move(tempMatrix), &memRes};

    ASSERT_EQ(matrix.zCount(), expectedZCount);
    ASSERT_EQ(matrix.yCount(), expectedYCount);
    ASSERT_EQ(matrix.xCount(), expectedXCount);
    ASSERT_EQ(matrix.size(), expectedSize);

    ASSERT_ELEMENTS_EQ(expectedMatrix.data(), matrix.data(), expectedSize);
}

TEST_F(TestMatrix3D, CopyAssignment) {
    std::size_t expectedZCount = 1u;
    std::size_t expectedYCount = 12u;
    std::size_t expectedXCount = 3u;
    std::size_t expectedSize = expectedZCount * expectedYCount * expectedXCount;
    Matrix3D<std::uint16_t> expectedMatrix{expectedZCount, expectedYCount, expectedXCount, &memRes};
    std::iota(expectedMatrix.data(), expectedMatrix.data() + expectedMatrix.size(), static_cast<std::uint16_t>(0u));
    Matrix3D<std::uint16_t> matrix{&memRes};
    matrix = expectedMatrix;

    ASSERT_EQ(matrix.zCount(), expectedZCount);
    ASSERT_EQ(matrix.yCount(), expectedYCount);
    ASSERT_EQ(matrix.xCount(), expectedXCount);
    ASSERT_EQ(matrix.size(), expectedSize);

    ASSERT_ELEMENTS_EQ(expectedMatrix.data(), matrix.data(), expectedSize);
}

TEST_F(TestMatrix3D, AccessOperator) {
    std::size_t expectedZCount = 4u;
    std::size_t expectedYCount = 12u;
    std::size_t expectedXCount = 3u;
    Matrix3D<std::uint16_t> matrix{expectedZCount, expectedYCount, expectedXCount, &memRes};
    std::iota(matrix.data(), matrix.data() + matrix.size(), static_cast<std::uint16_t>(0u));
    for (std::size_t x = 0; x < expectedZCount; x++) {
        std::size_t offset = x * expectedYCount * expectedXCount;
        auto expectedSlice = Matrix2DView<std::uint16_t>{matrix.data() + offset, expectedYCount, expectedXCount};
        auto actualSlice = matrix[x];
        ASSERT_EQ(actualSlice.data(), expectedSlice.data());
        ASSERT_EQ(actualSlice.size(), expectedSlice.size());
        ASSERT_EQ(actualSlice.columnCount(), expectedSlice.columnCount());
        ASSERT_EQ(actualSlice.rowCount(), expectedSlice.rowCount());
    }
}

TEST_F(TestMatrix3D, StoresDimensionsAsUInt64) {
    // Same contract as Matrix2D: values (8-byte length, then elements) followed by z, y and x as 8 bytes each.
    Matrix3D<std::uint8_t> matrix{2u, 1u, 3u, &memRes};
    std::iota(matrix.data(), matrix.data() + matrix.size(), static_cast<std::uint8_t>(0u));
    auto stream = pma::makeScoped<trio::MemoryStream>();
    FilteredOutputArchive output{stream.get(), GenePoolMask::All, &memRes};
    output(matrix);

    std::vector<char> expected;
    appendUInt64(expected, 6u);
    for (char value = 0; value < 6; value++) {
        expected.push_back(value);
    }
    appendUInt64(expected, 2u);
    appendUInt64(expected, 1u);
    appendUInt64(expected, 3u);
    ASSERT_EQ(streamContents(stream.get()), expected);

    stream->seek(0u);
    FilteredInputArchive input{stream.get(), GenePoolMask::All, &memRes};
    Matrix3D<std::uint8_t> loaded{&memRes};
    input(loaded);
    ASSERT_TRUE(input.isOk());
    ASSERT_EQ(loaded.zCount(), 2u);
    ASSERT_EQ(loaded.yCount(), 1u);
    ASSERT_EQ(loaded.xCount(), 3u);
    // size() is z * y * x; hasValidShape() is what proves the buffer holds that many elements before they are read.
    ASSERT_TRUE(loaded.hasValidShape());
    ASSERT_EQ(loaded.size(), matrix.size());
    ASSERT_ELEMENTS_EQ(matrix.data(), loaded.data(), matrix.size());
}

TEST_F(TestMatrix3D, ShapeCheckRefusesDimensionsBeyondValues) {
    // Dimensions and values deserialize as independent fields, so a blob can declare a shape the buffer cannot hold.
    // The product is checked without overflow: 2^32 x 2^32 x 1 wraps to 0 in 64-bit arithmetic and would otherwise
    // pass against a 6-element buffer.
    const Matrix3D<std::uint8_t> matrix{2u, 1u, 3u, &memRes};
    ASSERT_TRUE(matrix.hasValidShape());

    auto loadShape = [this](std::uint64_t z, std::uint64_t y, std::uint64_t x) {
        std::vector<char> bytes;
        appendUInt64(bytes, 6u);
        for (char value = 0; value < 6; value++) {
            bytes.push_back(value);
        }
        appendUInt64(bytes, z);
        appendUInt64(bytes, y);
        appendUInt64(bytes, x);
        auto stream = pma::makeScoped<trio::MemoryStream>();
        stream->write(bytes.data(), bytes.size());
        stream->seek(0u);
        FilteredInputArchive input{stream.get(), GenePoolMask::All, &memRes};
        Matrix3D<std::uint8_t> loaded{&memRes};
        input(loaded);
        // The verdict is only meaningful for a matrix that was actually loaded. (size() is derived from the
        // dimensions here, so hasValidShape() is the only view of the buffer length.)
        EXPECT_TRUE(input.isOk());
        return loaded.hasValidShape();
    };
    ASSERT_TRUE(loadShape(2u, 1u, 3u));
    ASSERT_FALSE(loadShape(2u, 1u, 4u));
    ASSERT_FALSE(loadShape(std::uint64_t{1u} << 32u, std::uint64_t{1u} << 32u, 1u));
}

}  // namespace gs4
