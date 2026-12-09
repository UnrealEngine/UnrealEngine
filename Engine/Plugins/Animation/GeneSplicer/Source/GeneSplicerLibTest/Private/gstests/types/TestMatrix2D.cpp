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

class TestMatrix2D : public ::testing::Test {
protected:
    AlignedMemoryResource memRes;
};

TEST_F(TestMatrix2D, Constructor0) {
    std::size_t expectedRowCount = 0u;
    std::size_t expectedColumnCount = 0u;
    std::size_t expectedSize = expectedRowCount * expectedColumnCount;
    Matrix2D<std::uint16_t> matrix{&memRes};

    ASSERT_EQ(matrix.rowCount(), expectedRowCount);
    ASSERT_EQ(matrix.columnCount(), expectedColumnCount);
    ASSERT_EQ(expectedSize, matrix.size());
}

TEST_F(TestMatrix2D, Constructor1) {
    std::size_t expectedRowCount = 3u;
    std::size_t expectedColumnCount = 12u;
    std::size_t expectedSize = expectedRowCount * expectedColumnCount;
    Matrix2D<std::uint16_t> matrix{expectedRowCount, expectedColumnCount, &memRes};

    ASSERT_EQ(matrix.rowCount(), expectedRowCount);
    ASSERT_EQ(matrix.columnCount(), expectedColumnCount);
    ASSERT_EQ(matrix.size(), expectedSize);

    Vector<std::uint16_t> expectedValues{expectedSize, {}, &memRes};
    ASSERT_ELEMENTS_EQ(expectedValues.data(), matrix.data(), expectedSize);
}

TEST_F(TestMatrix2D, Constructor2) {
    std::size_t expectedRowCount = 3u;
    std::size_t expectedColumnCount = 12u;
    std::size_t expectedSize = expectedRowCount * expectedColumnCount;
    std::uint16_t initialValue = 13u;
    Matrix2D<std::uint16_t> matrix{expectedRowCount, expectedColumnCount, initialValue, &memRes};

    ASSERT_EQ(matrix.rowCount(), expectedRowCount);
    ASSERT_EQ(matrix.columnCount(), expectedColumnCount);
    ASSERT_EQ(matrix.size(), expectedSize);

    Vector<std::uint16_t> expectedValues{expectedSize, initialValue, &memRes};
    ASSERT_ELEMENTS_EQ(expectedValues.data(), matrix.data(), expectedSize);
}

TEST_F(TestMatrix2D, Constructor3) {
    std::size_t expectedRowCount = 3u;
    std::size_t expectedColumnCount = 12u;
    std::size_t expectedSize = expectedRowCount * expectedColumnCount;
    std::uint16_t initialValue = 13u;
    Matrix2D<std::uint16_t> matrixTemp{expectedRowCount, expectedColumnCount, initialValue, &memRes};
    Matrix2D<std::uint16_t> matrix{std::move(matrixTemp), &memRes};

    ASSERT_EQ(matrix.rowCount(), expectedRowCount);
    ASSERT_EQ(matrix.columnCount(), expectedColumnCount);
    ASSERT_EQ(matrix.size(), expectedSize);

    Vector<std::uint16_t> expectedValues{expectedSize, initialValue, &memRes};
    ASSERT_ELEMENTS_EQ(expectedValues.data(), matrix.data(), expectedSize);
}

TEST_F(TestMatrix2D, StoresDimensionsAsUInt64) {
    // rows and columns are std::size_t in memory but must occupy 8 bytes in a dump on every host, or a blob written by
    // a 32-bit build could not be read by a 64-bit one and vice versa. The values length is the archive's fixed 8-byte
    // SizeType already, so the whole header is three uint64_t.
    Matrix2D<std::uint8_t> matrix{2u, 3u, &memRes};
    std::iota(matrix.data(), matrix.data() + matrix.size(), static_cast<std::uint8_t>(0u));
    auto stream = pma::makeScoped<trio::MemoryStream>();
    FilteredOutputArchive output{stream.get(), GenePoolMask::All, &memRes};
    output(matrix);

    std::vector<char> expected;
    appendUInt64(expected, 2u);
    appendUInt64(expected, 3u);
    appendUInt64(expected, 6u);
    for (char value = 0; value < 6; value++) {
        expected.push_back(value);
    }
    ASSERT_EQ(streamContents(stream.get()), expected);

    stream->seek(0u);
    FilteredInputArchive input{stream.get(), GenePoolMask::All, &memRes};
    Matrix2D<std::uint8_t> loaded{&memRes};
    input(loaded);
    ASSERT_TRUE(input.isOk());
    ASSERT_TRUE(loaded.hasValidShape());
    ASSERT_EQ(loaded.rowCount(), 2u);
    ASSERT_EQ(loaded.columnCount(), 3u);
    ASSERT_EQ(loaded.size(), matrix.size());
    ASSERT_ELEMENTS_EQ(matrix.data(), loaded.data(), matrix.size());
}

TEST_F(TestMatrix2D, StoredRowCountBeyondHostIndexFailsShapeCheck) {
    // A 32-bit host cannot hold a stored row count above 2^32 - 1. The load clamps it rather than truncating, so the
    // shape check refuses the matrix; a truncation would turn 2^32 + 2 into 2 and make this blob look well-formed.
    // On a 64-bit host the count survives intact and fails the same check against the two stored values.
    std::vector<char> bytes;
    appendUInt64(bytes, (std::uint64_t{1u} << 32u) + 2u);
    appendUInt64(bytes, 1u);
    appendUInt64(bytes, 2u);
    bytes.push_back(7);
    bytes.push_back(8);
    auto stream = pma::makeScoped<trio::MemoryStream>();
    stream->write(bytes.data(), bytes.size());
    stream->seek(0u);

    FilteredInputArchive input{stream.get(), GenePoolMask::All, &memRes};
    Matrix2D<std::uint8_t> loaded{&memRes};
    input(loaded);
    ASSERT_TRUE(input.isOk());
    ASSERT_EQ(loaded.size(), 2u);
    ASSERT_FALSE(loaded.hasValidShape());
}

}  // namespace gs4
