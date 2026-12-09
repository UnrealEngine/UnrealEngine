// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "triotests/TestStreams.h"

#include <pma/TypeDefs.h>

TYPED_TEST(StreamTest, PersistenceIntegrationTest) {
    static const char data[] = {0x00, 0x01};
    static constexpr std::size_t dataSize = 2ul;
    // Write into a file
    auto outStream =
        StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Write);
    ASSERT_EQ(outStream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(outStream->write(data, dataSize), Result(Status::Ok, dataSize));
    ASSERT_EQ(outStream->close(), Result(Status::Ok, 0ul));

    // Test written data
    char buffer1[dataSize] = {};
    auto inOutStream =
        StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(inOutStream->size(), dataSize);
    ASSERT_EQ(inOutStream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(inOutStream->read(buffer1, dataSize), Result(Status::Ok, dataSize));
    ASSERT_ELEMENTS_EQ(buffer1, data, dataSize);
    ASSERT_EQ(inOutStream->tell(), 2ul);

    // Append to the file
    ASSERT_EQ(inOutStream->write(data, dataSize), Result(Status::Ok, dataSize));
    ASSERT_EQ(inOutStream->size(), dataSize * 2ul);
    ASSERT_EQ(inOutStream->close(), Result(Status::Ok, 0ul));

    // Test file in read-only mode
    char buffer2[dataSize * 2ul] = {};
    const char expected[dataSize * 2ul] = {0x00, 0x01, 0x00, 0x01};
    auto inStream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(inStream->size(), dataSize * 2ul);
    ASSERT_EQ(inStream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(inStream->read(buffer2, dataSize * 2ul), Result(Status::Ok, dataSize * 2ul));
    ASSERT_ELEMENTS_EQ(buffer2, expected, dataSize * 2ul);
}

TYPED_TEST(StreamTest, ReopenStreamContinueWork) {
    TestFixture::CreateTestFile("test", 4ul);

    auto stream =
        StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    ASSERT_EQ(stream->seek(2ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->tell(), 2ul);

    ASSERT_EQ(stream->write("hello", 5ul), Result(Status::Ok, 5ul));

    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    char buffer[7ul] = {};
    const char expected[] = {'t', 'e', 'h', 'e', 'l', 'l', 'o'};
    ASSERT_EQ(stream->read(buffer, 7ul), Result(Status::Ok, 7ul));
    ASSERT_ELEMENTS_EQ(buffer, expected, 7ul);
}

TYPED_TEST(StreamTest, ReadWriteInterleavedWithoutSeek) {
    // Reads and writes alternate with no seek in between - the stream owes the positioning call a C update stream needs
    static const char fixture[] = {'a', 'b', 'c', 'd', 'e', 'f'};
    TestFixture::CreateTestFile(fixture, 6u);

    auto stream =
        StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    char buffer[2ul] = {};
    ASSERT_EQ(stream->read(buffer, 2ul), Result(Status::Ok, 2ul));
    ASSERT_ELEMENTS_EQ(buffer, fixture, 2ul);

    // Overwrites "cd" in place
    ASSERT_EQ(stream->write("XY", 2ul), Result(Status::Ok, 2ul));
    ASSERT_EQ(stream->tell(), 4ul);

    ASSERT_EQ(stream->read(buffer, 2ul), Result(Status::Ok, 2ul));
    ASSERT_ELEMENTS_EQ(buffer, (fixture + 4), 2ul);
    ASSERT_EQ(stream->tell(), 6ul);

    // Appends
    ASSERT_EQ(stream->write("Z", 1ul), Result(Status::Ok, 1ul));
    ASSERT_EQ(stream->size(), 7ul);

    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));

    static const char expected[] = {'a', 'b', 'X', 'Y', 'e', 'f', 'Z'};
    TestFixture::CompareTestFile(expected, 7u);
}

TYPED_TEST(StreamTest, RoundTripThroughTheOtherStreamTypeIsByteIdentical) {
    // The bytes a stream of one type wrote are the bytes a stream of the other type reads back, and a MemoryStream in between
    // changes nothing: the verdicts carry the counts and the counts carry the bytes
    static constexpr std::size_t payloadSize = 70000ul;
    std::vector<char> payload(payloadSize);
    for (std::size_t i = 0ul; i < payloadSize; ++i) {
        payload[i] = static_cast<char>(i * 7ul + (i >> 8));
    }
    const FileImage expected{true, payload};

    {
        auto stream =
            StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Write);
        ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
        ASSERT_EQ(stream->write(payload.data(), payloadSize), Result(Status::Ok, payloadSize));
        ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    }
    ASSERT_EQ(FileBytes(TestFixture::GetTestFileName()), expected);

    auto memory = pma::makeScoped<trio::MemoryStream>();
    {
        auto stream = StreamFactory<trio::FileStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
        ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
        ASSERT_EQ(stream->read(memory.get(), payloadSize), Result(Status::Ok, payloadSize));
        ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    }
    {
        auto stream = StreamFactory<trio::MemoryMappedFileStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
        ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
        ASSERT_EQ(stream->read(memory.get(), payloadSize), Result(Status::Ok, payloadSize));
        ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    }
    ASSERT_EQ(memory->size(), payloadSize * 2ul);
    const std::vector<char> twice(memory->mappedData(), memory->mappedData() + memory->mappedSize());
    ASSERT_TRUE(std::equal(payload.begin(), payload.end(), twice.begin()));
    ASSERT_TRUE(std::equal(payload.begin(), payload.end(), twice.begin() + static_cast<std::ptrdiff_t>(payloadSize)));

    // And back out through the stream under test, fed from the memory stream
    std::remove(TestFixture::GetTestFileName());
    {
        auto stream =
            StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Write);
        ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
        ASSERT_EQ(memory->seek(payloadSize), Result(Status::Ok, 0ul));
        ASSERT_EQ(stream->write(memory.get(), payloadSize), Result(Status::Ok, payloadSize));
        ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    }
    ASSERT_EQ(FileBytes(TestFixture::GetTestFileName()), expected);
}

#ifdef TRIO_BUILD_LFS_TESTS
TYPED_TEST(StreamTest, LFSIntegrationTest) {
    pma::Vector<char> smallBuffer(711ul, 'x');
    pma::Vector<char> largeBuffer((1ul * 1024ul * 1024ul * 1024ul) + 12ul, 'y');

    auto stream =
        StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    std::uint64_t expectedPosition = 0ul;

    // Interleave a series of small / large writes
    for (int round = 0; round < 5; ++round) {
        ASSERT_EQ(stream->write(smallBuffer.data(), smallBuffer.size()), Result(Status::Ok, smallBuffer.size()));
        ASSERT_EQ(stream->tell(), (expectedPosition += smallBuffer.size()));

        ASSERT_EQ(stream->write(largeBuffer.data(), largeBuffer.size()), Result(Status::Ok, largeBuffer.size()));
        ASSERT_EQ(stream->tell(), (expectedPosition += largeBuffer.size()));
    }
    ASSERT_EQ(stream->write(smallBuffer.data(), smallBuffer.size()), Result(Status::Ok, smallBuffer.size()));
    ASSERT_EQ(stream->tell(), (expectedPosition += smallBuffer.size()));

    #if !defined(__clang__) && defined(__GNUC__)
        #pragma GCC diagnostic push
        #pragma GCC diagnostic ignored "-Wuseless-cast"
    #endif
    const std::uint64_t expectedSize =
        (5ull * static_cast<std::uint64_t>(largeBuffer.size())) + (6ull * static_cast<std::uint64_t>(smallBuffer.size()));
    #if !defined(__clang__) && defined(__GNUC__)
        #pragma GCC diagnostic pop
    #endif
    ASSERT_EQ(stream->size(), expectedSize);

    // Verify written data
    expectedPosition = 0ul;
    ASSERT_EQ(stream->seek(0ul), Result(Status::Ok, 0ul));

    for (int round = 0; round < 5; ++round) {
        std::fill(smallBuffer.begin(), smallBuffer.end(), char{0});
        ASSERT_EQ(stream->read(smallBuffer.data(), smallBuffer.size()), Result(Status::Ok, smallBuffer.size()));
        ASSERT_EQ(stream->tell(), (expectedPosition += smallBuffer.size()));
        ASSERT_TRUE(std::all_of(smallBuffer.cbegin(), smallBuffer.cend(), [](char c) { return c == 'x'; }));

        std::fill(largeBuffer.begin(), largeBuffer.end(), char{0});
        ASSERT_EQ(stream->read(largeBuffer.data(), largeBuffer.size()), Result(Status::Ok, largeBuffer.size()));
        ASSERT_EQ(stream->tell(), (expectedPosition += largeBuffer.size()));
        ASSERT_TRUE(std::all_of(largeBuffer.cbegin(), largeBuffer.cend(), [](char c) { return c == 'y'; }));
    }
    std::fill(smallBuffer.begin(), smallBuffer.end(), char{0});
    ASSERT_EQ(stream->read(smallBuffer.data(), smallBuffer.size()), Result(Status::Ok, smallBuffer.size()));
    ASSERT_EQ(stream->tell(), (expectedPosition += smallBuffer.size()));
    ASSERT_TRUE(std::all_of(smallBuffer.cbegin(), smallBuffer.cend(), [](char c) { return c == 'x'; }));

    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
}
#endif  // TRIO_BUILD_LFS_TESTS
