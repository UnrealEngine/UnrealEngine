// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "genesplicer/splicedata/GenePoolMask.h"
#include "genesplicer/splicedata/genepool/stream/FilteredInputArchive.h"
#include "genesplicer/splicedata/genepool/stream/FilteredOutputArchive.h"
#include "genesplicer/types/VariableWidthMatrix.h"
#include "gstests/Defs.h"
#include "gstests/StreamBytes.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace gs4 {

class TestVariableWidthMatrix : public ::testing::Test {
public:
    using value_type = std::uint16_t;
    using const_slice_type = typename VariableWidthMatrix<value_type>::const_slice_type;
    using index_type = typename VariableWidthMatrix<value_type>::index_type;

public:
    void SetUp() override {
    }

protected:
    AlignedMemoryResource memRes;
    VariableWidthMatrix<value_type> matrix{&memRes};
};

TEST_F(TestVariableWidthMatrix, Constructor0) {
    matrix = VariableWidthMatrix<value_type>{&memRes};
    ASSERT_EQ(matrix.rowCount(), 0u);
    ASSERT_EQ(matrix.size(), 0u);
}

TEST_F(TestVariableWidthMatrix, Constructor1) {
    matrix = VariableWidthMatrix<value_type>{&memRes};
    Vector<value_type> row0{1u, 2u, 3u, 4u};
    matrix.appendRow(const_slice_type{row0});
    matrix.appendRow(10u);
    matrix.appendRow(10u, value_type{});

    VariableWidthMatrix<value_type> actualMatrix{matrix, &memRes};

    ASSERT_EQ(actualMatrix.rowCount(), matrix.rowCount());
    ASSERT_EQ(actualMatrix.size(), matrix.size());

    for (index_type rowIndex = 0u; rowIndex < matrix.rowCount(); rowIndex++) {
        ASSERT_EQ(actualMatrix.columnCount(rowIndex), matrix.columnCount(rowIndex));
        auto actualRow = actualMatrix[rowIndex];
        auto expectedRow = matrix[rowIndex];
        ASSERT_EQ(actualRow.size(), expectedRow.size());
        ASSERT_ELEMENTS_EQ(actualRow, expectedRow, actualRow.size());
    }
}

TEST_F(TestVariableWidthMatrix, Constructor2) {
    matrix = VariableWidthMatrix<value_type>{&memRes};
    Vector<value_type> row0{1u, 2u, 3u, 4u};
    matrix.appendRow(const_slice_type{row0});
    matrix.appendRow(10u);
    matrix.appendRow(10u, value_type{});

    VariableWidthMatrix<value_type> expectedMatrix{matrix, &memRes};
    VariableWidthMatrix<value_type> actualMatrix{std::move(matrix), &memRes};

    ASSERT_EQ(actualMatrix.rowCount(), expectedMatrix.rowCount());
    ASSERT_EQ(actualMatrix.size(), expectedMatrix.size());

    for (index_type rowIndex = 0u; rowIndex < expectedMatrix.rowCount(); rowIndex++) {
        ASSERT_EQ(actualMatrix.columnCount(rowIndex), expectedMatrix.columnCount(rowIndex));
        auto actualRow = actualMatrix[rowIndex];
        auto expectedRow = expectedMatrix[rowIndex];
        ASSERT_EQ(actualRow.size(), expectedRow.size());
        ASSERT_ELEMENTS_EQ(actualRow, expectedRow, actualRow.size());
    }
}

TEST_F(TestVariableWidthMatrix, RowCount) {
    Vector<value_type> row0{1u, 2u, 3u, 4u};
    matrix.appendRow(const_slice_type{row0});
    matrix.appendRow(10u);
    matrix.appendRow(10u, value_type{});
    ASSERT_EQ(matrix.rowCount(), 3u);
}

TEST_F(TestVariableWidthMatrix, ColumnCount) {
    Vector<value_type> row0{1u, 2u, 3u, 4u};
    matrix.appendRow(const_slice_type{row0});
    index_type row0ColumnCount = row0.size();
    ASSERT_EQ(matrix.columnCount(0u), row0ColumnCount);

    index_type row1ColumnCount = 14u;
    matrix.appendRow(row1ColumnCount);
    ASSERT_EQ(matrix.columnCount(1u), row1ColumnCount);

    index_type row2ColumnCount = 3u;
    matrix.appendRow(row2ColumnCount, value_type{});
    ASSERT_EQ(matrix.columnCount(2u), row2ColumnCount);
}

TEST_F(TestVariableWidthMatrix, Size) {
    Vector<value_type> row0{1u, 2u, 3u, 4u};
    matrix.appendRow(const_slice_type{row0});
    index_type row0ColumnCount = row0.size();
    ASSERT_EQ(matrix.size(), row0ColumnCount);

    index_type row1ColumnCount = 14u;
    matrix.appendRow(row1ColumnCount);
    ASSERT_EQ(matrix.size(), row0ColumnCount + row1ColumnCount);

    index_type row2ColumnCount = 3u;
    matrix.appendRow(row2ColumnCount, value_type{});
    ASSERT_EQ(matrix.size(), row0ColumnCount + row1ColumnCount + row2ColumnCount);
}

TEST_F(TestVariableWidthMatrix, AppendRowConstSliceType) {
    Vector<value_type> row0{1u, 2u, 3u, 4u};
    Vector<value_type> row1{2u, 2u, 2u, 2u};
    Vector<value_type> row2{4u, 3u, 2u, 1u};
    matrix.appendRow(const_slice_type{row0});
    matrix.appendRow(const_slice_type{row1});
    matrix.appendRow(const_slice_type{row2});
    ASSERT_ELEMENTS_EQ(row0, matrix[0], row0.size());
    ASSERT_ELEMENTS_EQ(row1, matrix[1], row0.size());
    ASSERT_ELEMENTS_EQ(row2, matrix[2], row0.size());
}

TEST_F(TestVariableWidthMatrix, AppendRowIndexType) {
    Vector<value_type> zero_vector{10u, 0u, &memRes};

    index_type row0ColumnCount = 10u;
    matrix.appendRow(row0ColumnCount);
    index_type row1ColumnCount = 5u;
    matrix.appendRow(row1ColumnCount);
    index_type row2ColumnCount = 2u;
    matrix.appendRow(row2ColumnCount);

    ASSERT_ELEMENTS_EQ(zero_vector, matrix[0], row0ColumnCount);  // -V557
    ASSERT_ELEMENTS_EQ(zero_vector, matrix[1], row1ColumnCount);  // -V557
    ASSERT_ELEMENTS_EQ(zero_vector, matrix[2], row2ColumnCount);  // -V557
}

TEST_F(TestVariableWidthMatrix, Append) {
    Vector<value_type> zero_vector{10u, 0u, &memRes};

    index_type row0ColumnCount = 10u;
    matrix.appendRow(row0ColumnCount);
    index_type row1ColumnCount = 5u;
    matrix.appendRow(row1ColumnCount);
    index_type row2ColumnCount = 2u;
    matrix.appendRow(row2ColumnCount);

    index_type rowIndex = 1u;
    value_type expectedValue = 12u;
    matrix.append(rowIndex, expectedValue);

    auto actualRow = matrix[rowIndex];
    auto actualValue = actualRow[actualRow.size() - 1u];
    ASSERT_EQ(actualValue, expectedValue);
}

TEST_F(TestVariableWidthMatrix, Insert) {
    Vector<value_type> zero_vector{10u, 0u, &memRes};

    index_type row0ColumnCount = 10u;
    matrix.appendRow(row0ColumnCount);
    index_type row1ColumnCount = 5u;
    matrix.appendRow(row1ColumnCount);
    index_type row2ColumnCount = 2u;
    matrix.appendRow(row2ColumnCount);

    index_type rowIndex = 1u;
    index_type columnIndex = 1u;
    value_type expectedValue = 12u;
    matrix.insert(rowIndex, columnIndex, expectedValue);

    ASSERT_EQ(matrix[rowIndex][columnIndex], expectedValue);
}

TEST_F(TestVariableWidthMatrix, Clear) {
    index_type row0ColumnCount = 10u;
    matrix.appendRow(row0ColumnCount);
    index_type row1ColumnCount = 5u;
    matrix.appendRow(row1ColumnCount);
    index_type row2ColumnCount = 2u;
    matrix.appendRow(row2ColumnCount);
    ASSERT_EQ(matrix.rowCount(), 3u);
    matrix.clear();
    ASSERT_EQ(matrix.rowCount(), 0u);
}

TEST_F(TestVariableWidthMatrix, StoresRowIndicesAsUInt64) {
    // rowIndices are std::size_t in memory but each occupies 8 bytes in a dump on every host; the values keep their own
    // width (here uint16_t), so the layout is: rowIndices length, rowIndices, values length, values.
    matrix = VariableWidthMatrix<value_type>{&memRes};
    const value_type row0[] = {5u, 6u};
    const value_type row1[] = {7u};
    matrix.appendRow(const_slice_type{row0, 2u});
    matrix.appendRow(const_slice_type{row1, 1u});
    auto stream = pma::makeScoped<trio::MemoryStream>();
    FilteredOutputArchive output{stream.get(), GenePoolMask::All, &memRes};
    output(matrix);

    std::vector<char> expected;
    appendUInt64(expected, 3u);
    appendUInt64(expected, 0u);
    appendUInt64(expected, 2u);
    appendUInt64(expected, 3u);
    appendUInt64(expected, 3u);
    const char values[] = {0, 5, 0, 6, 0, 7};
    expected.insert(expected.end(), values, values + sizeof(values));
    ASSERT_EQ(streamContents(stream.get()), expected);

    stream->seek(0u);
    FilteredInputArchive input{stream.get(), GenePoolMask::All, &memRes};
    VariableWidthMatrix<value_type> loaded{&memRes};
    input(loaded);
    ASSERT_TRUE(input.isOk());
    ASSERT_TRUE(loaded.hasValidRowRange());
    ASSERT_EQ(loaded.rowCount(), 2u);
    ASSERT_ELEMENTS_AND_SIZE_EQ(loaded[0], matrix[0]);
    ASSERT_ELEMENTS_AND_SIZE_EQ(loaded[1], matrix[1]);
}

TEST_F(TestVariableWidthMatrix, StoresUInt32ValuesAtTheirOwnWidth) {
    // On a 32-bit host std::size_t is std::uint32_t, so a value_type check would widen these values to 8 bytes there
    // and the blob would again differ between hosts. Values must keep their own width; only the row indices widen.
    VariableWidthMatrix<std::uint32_t> matrix32{&memRes};
    const std::uint32_t row0[] = {5u, 6u};
    matrix32.appendRow(ConstArrayView<std::uint32_t>{row0, 2u});
    auto stream = pma::makeScoped<trio::MemoryStream>();
    FilteredOutputArchive output{stream.get(), GenePoolMask::All, &memRes};
    output(matrix32);

    std::vector<char> expected;
    appendUInt64(expected, 2u);
    appendUInt64(expected, 0u);
    appendUInt64(expected, 2u);
    appendUInt64(expected, 2u);
    const char values[] = {0, 0, 0, 5, 0, 0, 0, 6};
    expected.insert(expected.end(), values, values + sizeof(values));
    ASSERT_EQ(streamContents(stream.get()), expected);

    stream->seek(0u);
    FilteredInputArchive input{stream.get(), GenePoolMask::All, &memRes};
    VariableWidthMatrix<std::uint32_t> loaded{&memRes};
    input(loaded);
    ASSERT_TRUE(input.isOk());
    ASSERT_TRUE(loaded.hasValidRowRange());
    ASSERT_EQ(loaded.rowCount(), 1u);
    ASSERT_ELEMENTS_AND_SIZE_EQ(loaded[0], matrix32[0]);
}

TEST_F(TestVariableWidthMatrix, StoresSizeTValuesAsUInt64OnRequest) {
    // A VariableWidthMatrix<std::size_t> (BlendShapeDeltas::bucketOffsets) holds indices as values too; its owner asks
    // for them to be stored at 8 bytes as well.
    VariableWidthMatrix<std::size_t> offsets{&memRes};
    const std::size_t row0[] = {0u, 4u};
    offsets.appendRow(ConstArrayView<std::size_t>{row0, 2u});
    auto stream = pma::makeScoped<trio::MemoryStream>();
    FilteredOutputArchive output{stream.get(), GenePoolMask::All, &memRes};
    offsets.saveAsIndices(output);

    std::vector<char> expected;
    appendUInt64(expected, 2u);
    appendUInt64(expected, 0u);
    appendUInt64(expected, 2u);
    appendUInt64(expected, 2u);
    appendUInt64(expected, 0u);
    appendUInt64(expected, 4u);
    ASSERT_EQ(streamContents(stream.get()), expected);

    stream->seek(0u);
    FilteredInputArchive input{stream.get(), GenePoolMask::All, &memRes};
    VariableWidthMatrix<std::size_t> loaded{&memRes};
    loaded.loadAsIndices(input);
    ASSERT_TRUE(input.isOk());
    ASSERT_TRUE(loaded.hasValidRowRange());
    ASSERT_EQ(loaded.rowCount(), 1u);
    ASSERT_ELEMENTS_AND_SIZE_EQ(loaded[0], offsets[0]);
}

TEST_F(TestVariableWidthMatrix, StoredRowIndexBeyondHostIndexFailsRowRangeCheck) {
    // A 32-bit host clamps a stored row index above 2^32 - 1 instead of truncating it, so the row range check refuses
    // the matrix; truncation would turn 2^32 + 1 into 1 and make this single-value blob look well-formed. A 64-bit host
    // keeps the index intact and refuses it the same way.
    std::vector<char> bytes;
    appendUInt64(bytes, 2u);
    appendUInt64(bytes, 0u);
    appendUInt64(bytes, (std::uint64_t{1u} << 32u) + 1u);
    appendUInt64(bytes, 1u);
    bytes.push_back(0);
    bytes.push_back(9);
    auto stream = pma::makeScoped<trio::MemoryStream>();
    stream->write(bytes.data(), bytes.size());
    stream->seek(0u);

    FilteredInputArchive input{stream.get(), GenePoolMask::All, &memRes};
    VariableWidthMatrix<value_type> loaded{&memRes};
    input(loaded);
    ASSERT_TRUE(input.isOk());
    ASSERT_FALSE(loaded.hasValidRowRange());
}

}  // namespace gs4
