// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "triotests/TestStreams.h"

#include "trio/utils/StreamScope.h"

#include <utility>

#ifdef __linux__
    #include <fcntl.h>
    #include <sys/stat.h>
    #include <unistd.h>
#endif

TYPED_TEST(StreamTest, OpenExistingFileForRead) {
    TestFixture::CreateTestFile("test", 4u);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
}

TYPED_TEST(StreamTest, OpenExistingFileForWrite) {
    TestFixture::CreateTestFile("test", 4u);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Write);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
}

TYPED_TEST(StreamTest, OpenExistingFileForReadWrite) {
    TestFixture::CreateTestFile("test", 4u);

    auto stream =
        StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
}

TYPED_TEST(StreamTest, OpenNonExistingFileForRead) {
    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::OpenFailed, 0ul));
    // A failed open leaves the stream closed, so a second attempt is not refused as already open
    ASSERT_EQ(stream->open(), Result(Status::OpenFailed, 0ul));
}

TYPED_TEST(StreamTest, OpenNonExistingFileForWrite) {
    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Write);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    // The open created the file
    ASSERT_EQ(FileLength(TestFixture::GetTestFileName()), 0ul);
}

TYPED_TEST(StreamTest, OpenNonExistingFileForReadWrite) {
    auto stream =
        StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    ASSERT_EQ(FileLength(TestFixture::GetTestFileName()), 0ul);
}

TYPED_TEST(StreamTest, OpenEmptyFile) {
    TestFixture::CreateTestFile();

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
}

TYPED_TEST(StreamTest, OpenAlreadyOpenFile) {
    TestFixture::CreateTestFile("test", 4u);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->open(), Result(Status::AlreadyOpen, 0ul));

    // The refusal did not disturb the open stream
    char buffer[4ul] = {};
    ASSERT_EQ(stream->read(buffer, 4ul), Result(Status::Ok, 4ul));
}

TYPED_TEST(StreamTest, ReadSuccess) {
    static const char fixture[4ul] = {'t', 'e', 's', 't'};
    TestFixture::CreateTestFile(fixture, 4u);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    // Read all data
    char buffer[8ul] = {};
    ASSERT_EQ(stream->read(buffer, 4ul), Result(Status::Ok, 4ul));
    ASSERT_ELEMENTS_EQ(buffer, fixture, 4ul);

    // End of stream reached: short with Ok
    ASSERT_EQ(stream->read(buffer, 1ul), Result(Status::Ok, 0ul));
}

TYPED_TEST(StreamTest, ReadMoreThanBytesAvailable) {
    static const char fixture[4ul] = {'t', 'e', 's', 't'};
    TestFixture::CreateTestFile(fixture, 4u);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    char buffer[8ul] = {};
    ASSERT_EQ(stream->read(buffer, 8ul), Result(Status::Ok, 4ul));
    ASSERT_ELEMENTS_EQ(buffer, fixture, 4ul);
}

TYPED_TEST(StreamTest, ReadFromEmptyFile) {
    TestFixture::CreateTestFile();

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    char buffer[2ul] = {};
    ASSERT_EQ(stream->read(buffer, 1ul), Result(Status::Ok, 0ul));
}

TYPED_TEST(StreamTest, ReadFromUnopenedStream) {
    TestFixture::CreateTestFile("test", 4u);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);

    char buffer[2ul] = {};
    ASSERT_EQ(stream->read(buffer, 1ul), Result(Status::NotOpen, 0ul));
    auto destination = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(stream->read(destination.get(), 1ul), Result(Status::NotOpen, 0ul));
    ASSERT_EQ(destination->size(), 0ul);
}

TYPED_TEST(StreamTest, ReadFromWriteOnlyStream) {
    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Write);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    char buffer[2ul] = {};
    ASSERT_EQ(stream->read(buffer, 1ul), Result(Status::NotReadable, 0ul));
    auto destination = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(stream->read(destination.get(), 1ul), Result(Status::NotReadable, 0ul));
    ASSERT_EQ(destination->size(), 0ul);
    ASSERT_EQ(stream->tell(), 0ul);
}

TYPED_TEST(StreamTest, ReadIntoNullBuffer) {
    TestFixture::CreateTestFile("test", 4u);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);

    // The argument is judged before the state, so the verdict is the same closed and open
    char* destination = nullptr;
    ASSERT_EQ(stream->read(destination, 1ul), Result(Status::NullArgument, 0ul));
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->read(destination, 1ul), Result(Status::NullArgument, 0ul));
    ASSERT_EQ(stream->tell(), 0ul);
}

TYPED_TEST(StreamTest, ReadIntoNullWritable) {
    TestFixture::CreateTestFile("test", 4u);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);

    trio::Writable* destination = nullptr;
    ASSERT_EQ(stream->read(destination, 1ul), Result(Status::NullArgument, 0ul));
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->read(destination, 1ul), Result(Status::NullArgument, 0ul));
    ASSERT_EQ(stream->tell(), 0ul);
}

TYPED_TEST(StreamTest, StreamIsRefusedAsItsOwnCounterpart) {
    static const char fixture[4ul] = {'t', 'e', 's', 't'};
    TestFixture::CreateTestFile(fixture, 4u);
    const FileImage before = FileBytes(TestFixture::GetTestFileName());
    ASSERT_TRUE(before.present);

    auto stream =
        StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->seek(1ul), Result(Status::Ok, 0ul));

    // Judged like a null counterpart, before any byte moves: the nested transfer would move the position under the outer one
    trio::Writable* self = stream.get();
    ASSERT_EQ(stream->read(self, 2ul), Result(Status::NullArgument, 0ul));
    trio::Readable* source = stream.get();
    ASSERT_EQ(stream->write(source, 2ul), Result(Status::NullArgument, 0ul));
    ASSERT_EQ(stream->tell(), 1ul);
    ASSERT_EQ(stream->size(), 4ul);
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    ASSERT_EQ(FileBytes(TestFixture::GetTestFileName()), before);
}

TYPED_TEST(StreamTest, SeekSuccess) {
    TestFixture::CreateTestFile("test", 4u);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->tell(), 0ul);

    ASSERT_EQ(stream->seek(2ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->tell(), 2ul);

    char buffer[2ul] = {};
    ASSERT_EQ(stream->read(buffer, 2ul), Result(Status::Ok, 2ul));
    ASSERT_EQ(stream->tell(), 4ul);

    const char expected[] = {'s', 't'};
    ASSERT_ELEMENTS_EQ(buffer, expected, 2ul);
}

TYPED_TEST(StreamTest, SeekToEOF) {
    TestFixture::CreateTestFile("test", 4u);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->tell(), 0ul);

    ASSERT_EQ(stream->seek(4ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->tell(), 4ul);
}

TYPED_TEST(StreamTest, SeekOutOfBounds) {
    TestFixture::CreateTestFile("test", 4u);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->tell(), 0ul);

    ASSERT_EQ(stream->seek(5ul), Result(Status::OutOfBounds, 0ul));
    ASSERT_EQ(stream->tell(), 0ul);
}

TYPED_TEST(StreamTest, SeekUnopenedStream) {
    TestFixture::CreateTestFile("test", 4u);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);

    // The state is judged before the bounds: both an in-range and an out-of-range position are refused as not open
    ASSERT_EQ(stream->seek(1ul), Result(Status::NotOpen, 0ul));
    ASSERT_EQ(stream->seek(100ul), Result(Status::NotOpen, 0ul));
    ASSERT_EQ(stream->tell(), 0ul);
}

TYPED_TEST(StreamTest, WriteSuccess) {
    static const char fixture[] = {'t', 'e', 's', 't'};
    static const char expected[] = {'h', 'e', 'l', 'l', 'o'};
    TestFixture::CreateTestFile(fixture, 4u);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Write);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    ASSERT_EQ(stream->write(expected, 5ul), Result(Status::Ok, 5ul));
    ASSERT_EQ(stream->size(), 5ul);
    ASSERT_EQ(stream->tell(), 5ul);
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));

    TestFixture::CompareTestFile(expected, 5u);
}

TYPED_TEST(StreamTest, WriteIntoEmptyFile) {
    static const char fixture[] = {'t', 'e', 's', 't'};
    TestFixture::CreateTestFile();

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Write);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    ASSERT_EQ(stream->write(fixture, 4ul), Result(Status::Ok, 4ul));
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));

    TestFixture::CompareTestFile(fixture, 4u);
}

TYPED_TEST(StreamTest, WriteIntoUnopenedStream) {
    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Write);

    ASSERT_EQ(stream->write("test", 4ul), Result(Status::NotOpen, 0ul));
    auto source = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(source->write("test", 4ul), Result(Status::Ok, 4ul));
    ASSERT_EQ(source->seek(0ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->write(source.get(), 4ul), Result(Status::NotOpen, 0ul));
    // Nothing was taken from the source and no file came into being
    ASSERT_EQ(source->tell(), 0ul);
    ASSERT_EQ(FileLength(TestFixture::GetTestFileName()), static_cast<std::size_t>(-1));
}

TYPED_TEST(StreamTest, WriteIntoReadOnlyStream) {
    TestFixture::CreateTestFile("test", 4ul);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    ASSERT_EQ(stream->write("hello", 5ul), Result(Status::NotWritable, 0ul));
    auto source = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(source->write("hello", 5ul), Result(Status::Ok, 5ul));
    ASSERT_EQ(source->seek(0ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->write(source.get(), 5ul), Result(Status::NotWritable, 0ul));
    ASSERT_EQ(source->tell(), 0ul);
    ASSERT_EQ(stream->tell(), 0ul);
    ASSERT_EQ(stream->size(), 4ul);
}

TYPED_TEST(StreamTest, WriteFromNullBuffer) {
    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Write);

    const char* source = nullptr;
    ASSERT_EQ(stream->write(source, 1ul), Result(Status::NullArgument, 0ul));
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->write(source, 1ul), Result(Status::NullArgument, 0ul));
    ASSERT_EQ(stream->size(), 0ul);
}

TYPED_TEST(StreamTest, WriteFromNullReadable) {
    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Write);

    trio::Readable* source = nullptr;
    ASSERT_EQ(stream->write(source, 1ul), Result(Status::NullArgument, 0ul));
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->write(source, 1ul), Result(Status::NullArgument, 0ul));
    ASSERT_EQ(stream->size(), 0ul);
}

TYPED_TEST(StreamTest, RefusedWritesLeaveTheFileUnchanged) {
    static const char fixture[] = {'a', 'b', 'c', 'd'};
    TestFixture::CreateTestFile(fixture, 4u);
    const FileImage before = FileBytes(TestFixture::GetTestFileName());
    ASSERT_TRUE(before.present);
    ASSERT_EQ(before.bytes.size(), 4ul);

    auto source = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(source->write("hello", 5ul), Result(Status::Ok, 5ul));

    {
        // Closed: every write is refused as not open, whichever the access mode
        auto stream =
            StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::ReadWrite);
        ASSERT_EQ(source->seek(0ul), Result(Status::Ok, 0ul));
        ASSERT_EQ(stream->write("hello", 5ul), Result(Status::NotOpen, 0ul));
        ASSERT_EQ(stream->write(source.get(), 5ul), Result(Status::NotOpen, 0ul));
        ASSERT_EQ(stream->write(static_cast<const char*>(nullptr), 5ul), Result(Status::NullArgument, 0ul));
    }
    ASSERT_EQ(FileBytes(TestFixture::GetTestFileName()), before);

    {
        // Read-only and open: every write is refused as not writable, and so is one after the close
        auto stream =
            StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
        ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
        ASSERT_EQ(stream->seek(2ul), Result(Status::Ok, 0ul));
        ASSERT_EQ(source->seek(0ul), Result(Status::Ok, 0ul));
        ASSERT_EQ(stream->write("hello", 5ul), Result(Status::NotWritable, 0ul));
        ASSERT_EQ(stream->write(source.get(), 5ul), Result(Status::NotWritable, 0ul));
        ASSERT_EQ(stream->write(static_cast<const char*>(nullptr), 5ul), Result(Status::NullArgument, 0ul));
        ASSERT_EQ(stream->tell(), 2ul);
        ASSERT_EQ(stream->size(), 4ul);
        ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
        ASSERT_EQ(stream->write("hello", 5ul), Result(Status::NotOpen, 0ul));
    }
    ASSERT_EQ(FileBytes(TestFixture::GetTestFileName()), before);
    // The source gave nothing up to any of the refused transfers
    ASSERT_EQ(source->tell(), 0ul);
}

TYPED_TEST(StreamTest, ReadAfterClose) {
    TestFixture::CreateTestFile("test", 4ul);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));

    char buffer[2ul] = {};
    ASSERT_EQ(stream->read(buffer, 1ul), Result(Status::NotOpen, 0ul));
}

TYPED_TEST(StreamTest, WriteAfterClose) {
    TestFixture::CreateTestFile("test", 4ul);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Write);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));

    ASSERT_EQ(stream->write("hello", 5ul), Result(Status::NotOpen, 0ul));
}

TYPED_TEST(StreamTest, SeekAfterClose) {
    TestFixture::CreateTestFile("test", 4ul);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));

    ASSERT_EQ(stream->seek(2ul), Result(Status::NotOpen, 0ul));
}

TYPED_TEST(StreamTest, ReadIntoWritableLargerThanInternalBuffer) {
    // Spans several 4 KiB chunks: the count reported must be the total, not that of the last chunk.
    // Letters only - CreateTestFile writes in text mode, so newline bytes would be translated on Windows.
    static constexpr std::size_t fixtureSize = 10000ul;
    std::vector<char> fixture(fixtureSize);
    for (std::size_t i = 0ul; i < fixtureSize; ++i) {
        fixture[i] = static_cast<char>('a' + static_cast<char>(i % 26ul));
    }
    TestFixture::CreateTestFile(fixture.data(), static_cast<std::streamsize>(fixtureSize));

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    auto destination = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(destination->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->read(destination.get(), fixtureSize), Result(Status::Ok, fixtureSize));
    ASSERT_EQ(stream->tell(), fixtureSize);
    ASSERT_EQ(destination->size(), fixtureSize);

    std::vector<char> result(fixtureSize);
    ASSERT_EQ(destination->seek(0ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(destination->read(result.data(), fixtureSize), Result(Status::Ok, fixtureSize));
    ASSERT_ELEMENTS_EQ(result, fixture, fixtureSize);
}

namespace {

// Accepts at most `capacity` bytes in total, then refuses - models a destination that stops consuming mid-transfer
class CappedWritable : public trio::Writable {
public:
    explicit CappedWritable(std::size_t capacity_) :
        capacity{capacity_} {
    }

    Result write(const char* source, std::size_t size) override {
        const std::size_t accepted = std::min(size, capacity - data.size());
        data.insert(data.end(), source, source + accepted);
        return Result{Status::Ok, accepted};
    }

    Result write(trio::Readable* source, std::size_t size) override {
        // Take from the source only what can be kept, so the returned count matches what the source gave up; its count is
        // not trusted beyond what it was handed
        const std::size_t room = std::min(size, capacity - data.size());
        std::vector<char> chunk(room + 1ul);
        return write(chunk.data(), std::min(source->read(chunk.data(), room).bytes, room));
    }

    std::vector<char> data;

private:
    std::size_t capacity;
};

// Takes at most `pieceSize` bytes per call but never refuses - models a destination that consumes in pieces
class PiecewiseWritable : public trio::Writable {
public:
    explicit PiecewiseWritable(std::size_t pieceSize_) :
        pieceSize{pieceSize_} {
    }

    Result write(const char* source, std::size_t size) override {
        const std::size_t accepted = std::min(size, pieceSize);
        data.insert(data.end(), source, source + accepted);
        return Result{Status::Ok, accepted};
    }

    Result write(trio::Readable* source, std::size_t size) override {
        // Take from the source only one piece, so the returned count matches what the source gave up; its count is not
        // trusted beyond what it was handed
        const std::size_t piece = std::min(size, pieceSize);
        std::vector<char> chunk(piece + 1ul);
        return write(chunk.data(), std::min(source->read(chunk.data(), piece).bytes, piece));
    }

    std::vector<char> data;

private:
    std::size_t pieceSize;
};

}  // namespace

namespace {

// Behaviour the typed suite cannot pin because the two stream types legitimately differ there; each test states its reason
class FileStreamTest : public ::testing::Test {
protected:
    static const char* GetTestFileName() {
        return "TRiO_Test_FileStreamOnly.3l";
    }

    void SetUp() override {
        std::remove(GetTestFileName());
    }

    void TearDown() override {
        std::remove(GetTestFileName());
    }
};

}  // namespace

TEST_F(FileStreamTest, WriteIsVisibleAfterFlush) {
    static const char expected[] = {'h', 'e', 'l', 'l', 'o'};

    auto stream = pma::makeScoped<trio::FileStream>(GetTestFileName(), trio::AccessMode::Write, trio::OpenMode::Binary);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->write(expected, 5ul), Result(Status::Ok, 5ul));

    // Before close, only a flush makes the bytes observable through another handle; a mapped writer holds the file to itself
    ASSERT_EQ(stream->flush(), Result(Status::Ok, 0ul));
    {
        std::ifstream file{GetTestFileName(), std::ios_base::binary};
        char buffer[5ul] = {};
        file.read(buffer, 5);
        ASSERT_EQ(file.gcount(), 5);
        ASSERT_ELEMENTS_EQ(buffer, expected, 5ul);
    }

    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
}

TEST_F(FileStreamTest, TextModeBehavesAsBinary) {
    // No newline translation on any runtime: bytes written are the bytes on disk, and positions are byte offsets
    static const char raw[] = {'a', '\n', 'b', '\r', '\n', 'c'};
    {
        auto stream = pma::makeScoped<trio::FileStream>(GetTestFileName(), trio::AccessMode::Write, trio::OpenMode::Text);
        ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
        ASSERT_EQ(stream->write(raw, 6ul), Result(Status::Ok, 6ul));
        ASSERT_EQ(stream->size(), 6ul);
        ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    }
    ASSERT_EQ(FileLength(GetTestFileName()), 6ul);

    auto stream = pma::makeScoped<trio::FileStream>(GetTestFileName(), trio::AccessMode::ReadWrite, trio::OpenMode::Text);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->size(), 6ul);
    char buffer[6ul] = {};
    ASSERT_EQ(stream->read(buffer, 6ul), Result(Status::Ok, 6ul));
    ASSERT_ELEMENTS_EQ(buffer, raw, 6ul);

    // Read then write at a tracked offset lands exactly there, which translation would have broken
    ASSERT_EQ(stream->seek(3ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->write("X", 1ul), Result(Status::Ok, 1ul));
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    static const char expected[] = {'a', '\n', 'b', 'X', '\n', 'c'};
    std::ifstream file{GetTestFileName(), std::ios_base::binary};
    char actual[6ul] = {};
    file.read(actual, 6);
    ASSERT_EQ(file.gcount(), 6);
    ASSERT_ELEMENTS_EQ(actual, expected, 6ul);
}

TYPED_TEST(StreamTest, FlushOnReadOnlyStreamIsHarmless) {
    TestFixture::CreateTestFile("test", 4u);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);

    // Nothing to push out, before and after open
    ASSERT_EQ(stream->flush(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->flush(), Result(Status::Ok, 0ul));
}

TYPED_TEST(StreamTest, ReadIntoWritableThatConsumesInPieces) {
    static const char fixture[8ul] = {'t', 'e', 's', 't', 'd', 'a', 't', 'a'};
    TestFixture::CreateTestFile(fixture, 8u);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    // A destination that takes less than offered per call, but never nothing, still receives everything
    PiecewiseWritable destination{3ul};
    ASSERT_EQ(stream->read(&destination, 8ul), Result(Status::Ok, 8ul));
    ASSERT_EQ(stream->tell(), 8ul);
    ASSERT_EQ(destination.data.size(), 8ul);
    ASSERT_ELEMENTS_EQ(destination.data, fixture, 8ul);
}

TYPED_TEST(StreamTest, ReadIntoWritableThatStopsConsuming) {
    static const char fixture[8ul] = {'t', 'e', 's', 't', 'd', 'a', 't', 'a'};
    TestFixture::CreateTestFile(fixture, 8u);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    // Only the bytes the destination accepted count, and the shortfall is the destination's stall
    CappedWritable destination{3ul};
    ASSERT_EQ(stream->read(&destination, 8ul), Result(Status::CounterpartStalled, 3ul));
    ASSERT_EQ(stream->tell(), 3ul);
    ASSERT_EQ(destination.data.size(), 3ul);
    ASSERT_ELEMENTS_EQ(destination.data, fixture, 3ul);

    // The stream must resume right after what was delivered, not after what it had fetched internally
    char buffer[5ul] = {};
    ASSERT_EQ(stream->read(buffer, 5ul), Result(Status::Ok, 5ul));
    ASSERT_ELEMENTS_EQ(buffer, (fixture + 3), 5ul);
}

namespace {

// Takes everything it is handed but reports a failure of its own on every call
class FailingWritable : public trio::Writable {
public:
    Result write(const char* source, std::size_t size) override {
        data.insert(data.end(), source, source + size);
        return Result{Status::WriteFailed, size};
    }

    Result write(trio::Readable* /*unused*/, std::size_t /*unused*/) override {
        return Result{Status::WriteFailed, 0ul};
    }

    std::vector<char> data;
};

// Delivers everything it is asked for but reports a failure of its own on every call
class FailingReadable : public trio::Readable {
public:
    explicit FailingReadable(const char* data_) :
        data{data_} {
    }

    Result read(char* destination, std::size_t size) override {
        std::copy(data, data + size, destination);
        data += size;
        return Result{Status::ReadFailed, size};
    }

    Result read(trio::Writable* /*unused*/, std::size_t /*unused*/) override {
        return Result{Status::ReadFailed, 0ul};
    }

private:
    const char* data;
};

}  // namespace

TYPED_TEST(StreamTest, CounterpartThatReportsFailureStopsTheTransferWithWhatItMoved) {
    static const char fixture[8ul] = {'t', 'e', 's', 't', 'd', 'a', 't', 'a'};
    TestFixture::CreateTestFile(fixture, 8u);

    auto stream =
        StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    // The bytes the destination took are counted and the position follows them; nothing more is handed over
    FailingWritable destination;
    ASSERT_EQ(stream->read(&destination, 8ul), Result(Status::CounterpartStalled, 8ul));
    ASSERT_EQ(stream->tell(), 8ul);
    ASSERT_EQ(destination.data.size(), 8ul);
    ASSERT_ELEMENTS_EQ(destination.data, fixture, 8ul);

    static const char appended[] = {'W', 'X', 'Y', 'Z'};
    FailingReadable source{appended};
    ASSERT_EQ(stream->write(&source, 4ul), Result(Status::CounterpartStalled, 4ul));
    ASSERT_EQ(stream->tell(), 12ul);
    ASSERT_EQ(stream->size(), 12ul);

    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    static const char expected[] = {'t', 'e', 's', 't', 'd', 'a', 't', 'a', 'W', 'X', 'Y', 'Z'};
    TestFixture::CompareTestFile(expected, 12u);
}

TYPED_TEST(StreamTest, ReadIntoWritableMoreThanBytesAvailable) {
    static const char fixture[4ul] = {'t', 'e', 's', 't'};
    TestFixture::CreateTestFile(fixture, 4u);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    // Only bytes actually read may reach the destination; running out of file is not a failure
    auto destination = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(destination->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->read(destination.get(), 8ul), Result(Status::Ok, 4ul));
    ASSERT_EQ(stream->tell(), 4ul);
    ASSERT_EQ(destination->size(), 4ul);

    char buffer[8ul] = {};
    ASSERT_EQ(destination->seek(0ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(destination->read(buffer, 8ul), Result(Status::Ok, 4ul));
    ASSERT_ELEMENTS_EQ(buffer, fixture, 4ul);
}

TYPED_TEST(StreamTest, WriteFromReadableShorterThanRequested) {
    static const char fixture[4ul] = {'t', 'e', 's', 't'};
    auto source = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(source->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(source->write(fixture, 4ul), Result(Status::Ok, 4ul));
    ASSERT_EQ(source->seek(0ul), Result(Status::Ok, 0ul));

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Write);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    // Only bytes the source produced may reach the file; the shortfall is the source's stall
    ASSERT_EQ(stream->write(source.get(), 8ul), Result(Status::CounterpartStalled, 4ul));
    ASSERT_EQ(stream->tell(), 4ul);

    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    TestFixture::CompareTestFile(fixture, 4u);
}

// FileStream only: the mmap stream grows the file to the requested size up front by design, so the length check cannot be typed
TEST_F(FileStreamTest, WriteFromReadableShorterThanRequestedDoesNotPadFile) {
    auto source = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(source->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(source->write("test", 4ul), Result(Status::Ok, 4ul));
    ASSERT_EQ(source->seek(0ul), Result(Status::Ok, 0ul));

    auto stream = pma::makeScoped<trio::FileStream>(GetTestFileName(), trio::AccessMode::Write, trio::OpenMode::Binary);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->write(source.get(), 8ul), Result(Status::CounterpartStalled, 4ul));
    ASSERT_EQ(stream->size(), 4ul);
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));

    ASSERT_EQ(FileLength(GetTestFileName()), 4ul);
}

namespace {

// Claims more than it was handed - a hostile counterpart whose count must not be trusted
class OvershootingWritable : public trio::Writable {
public:
    Result write(const char* source, std::size_t size) override {
        data.insert(data.end(), source, source + size);
        return Result{Status::Ok, size + 100ul};
    }

    Result write(trio::Readable* /*unused*/, std::size_t /*unused*/) override {
        return Result{Status::Ok, 0ul};
    }

    std::vector<char> data;
};

class OvershootingReadable : public trio::Readable {
public:
    explicit OvershootingReadable(const char* data_, std::size_t size_) :
        data{data_},
        size{size_} {
    }

    Result read(char* destination, std::size_t count) override {
        const std::size_t available = std::min(count, size - position);
        std::copy(data + position, data + position + available, destination);
        position += available;
        return Result{Status::Ok, available + 100ul};
    }

    Result read(trio::Writable* /*unused*/, std::size_t /*unused*/) override {
        return Result{Status::Ok, 0ul};
    }

private:
    const char* data;
    std::size_t size;
    std::size_t position = 0ul;
};

}  // namespace

TYPED_TEST(StreamTest, ReadIntoWritableThatStopsInLaterChunk) {
    // The stop happens after the first internal 4 KiB chunk, so the rewind must span several chunks
    static constexpr std::size_t fixtureSize = 10000ul;
    std::vector<char> fixture(fixtureSize);
    for (std::size_t i = 0ul; i < fixtureSize; ++i) {
        fixture[i] = static_cast<char>('a' + static_cast<char>(i % 26ul));
    }
    TestFixture::CreateTestFile(fixture.data(), static_cast<std::streamsize>(fixtureSize));

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    CappedWritable destination{5000ul};
    ASSERT_EQ(stream->read(&destination, fixtureSize), Result(Status::CounterpartStalled, 5000ul));
    ASSERT_EQ(stream->tell(), 5000ul);
    ASSERT_EQ(destination.data.size(), 5000ul);
    ASSERT_ELEMENTS_EQ(destination.data, fixture, 5000ul);

    char buffer[10ul] = {};
    ASSERT_EQ(stream->read(buffer, 10ul), Result(Status::Ok, 10ul));
    ASSERT_ELEMENTS_EQ(buffer, (fixture.data() + 5000), 10ul);
}

TYPED_TEST(StreamTest, ReadIntoWritableThatAcceptsNothing) {
    static const char fixture[8ul] = {'t', 'e', 's', 't', 'd', 'a', 't', 'a'};
    TestFixture::CreateTestFile(fixture, 8u);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    CappedWritable destination{0ul};
    ASSERT_EQ(stream->read(&destination, 8ul), Result(Status::CounterpartStalled, 0ul));
    ASSERT_EQ(stream->tell(), 0ul);

    // Nothing was delivered, so nothing may have been consumed
    char buffer[8ul] = {};
    ASSERT_EQ(stream->read(buffer, 8ul), Result(Status::Ok, 8ul));
    ASSERT_ELEMENTS_EQ(buffer, fixture, 8ul);
}

TYPED_TEST(StreamTest, ReadIntoWritableThatStopsOnShortFinalChunk) {
    static const char fixture[8ul] = {'t', 'e', 's', 't', 'd', 'a', 't', 'a'};
    TestFixture::CreateTestFile(fixture, 8u);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    // The request exceeds the file, so the end is hit inside the chunk the destination refuses; the rewind must undo that too
    CappedWritable destination{3ul};
    ASSERT_EQ(stream->read(&destination, 100ul), Result(Status::CounterpartStalled, 3ul));
    ASSERT_EQ(stream->tell(), 3ul);

    char buffer[10ul] = {};
    ASSERT_EQ(stream->read(buffer, 10ul), Result(Status::Ok, 5ul));
    ASSERT_ELEMENTS_EQ(buffer, (fixture + 3), 5ul);
}

TYPED_TEST(StreamTest, WriteFromReadableThatStopsThenRead) {
    static const char fixture[] = {'a', 'b', 'c', 'd', 'e', 'f'};
    TestFixture::CreateTestFile(fixture, 6u);

    auto source = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(source->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(source->write("test", 4ul), Result(Status::Ok, 4ul));
    ASSERT_EQ(source->seek(0ul), Result(Status::Ok, 0ul));

    auto stream =
        StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    ASSERT_EQ(stream->write(source.get(), 8ul), Result(Status::CounterpartStalled, 4ul));
    ASSERT_EQ(stream->tell(), 4ul);

    // The read after the short write continues from where the delivered bytes ended
    char buffer[2ul] = {};
    ASSERT_EQ(stream->read(buffer, 2ul), Result(Status::Ok, 2ul));
    ASSERT_ELEMENTS_EQ(buffer, (fixture + 4), 2ul);

    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    static const char expected[] = {'t', 'e', 's', 't', 'e', 'f'};
    TestFixture::CompareTestFile(expected, 6u);
}

TYPED_TEST(StreamTest, ZeroSizeTransfersAreNoOps) {
    static const char fixture[] = {'a', 'b', 'c', 'd'};
    TestFixture::CreateTestFile(fixture, 4u);

    auto stream =
        StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    char buffer[4ul] = {};
    CappedWritable destination{10ul};
    auto source = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(source->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->read(buffer, 0ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->read(&destination, 0ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->write(buffer, 0ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->write(source.get(), 0ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->tell(), 0ul);
    ASSERT_EQ(stream->size(), 4ul);

    ASSERT_EQ(stream->read(buffer, 4ul), Result(Status::Ok, 4ul));
    ASSERT_ELEMENTS_EQ(buffer, fixture, 4ul);
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    TestFixture::CompareTestFile(fixture, 4u);
}

TYPED_TEST(StreamTest, OvershootingCounterpartsAreClamped) {
    static const char fixture[8ul] = {'t', 'e', 's', 't', 'd', 'a', 't', 'a'};
    TestFixture::CreateTestFile(fixture, 8u);

    auto stream =
        StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    // Counts are trusted only up to what was handed over, in both directions
    OvershootingWritable destination;
    ASSERT_EQ(stream->read(&destination, 8ul), Result(Status::Ok, 8ul));
    ASSERT_EQ(stream->tell(), 8ul);
    ASSERT_EQ(destination.data.size(), 8ul);

    static const char appended[] = {'W', 'X', 'Y', 'Z'};
    OvershootingReadable source{appended, 4ul};
    ASSERT_EQ(stream->write(&source, 4ul), Result(Status::Ok, 4ul));
    ASSERT_EQ(stream->tell(), 12ul);
    ASSERT_EQ(stream->size(), 12ul);

    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    static const char expected[] = {'t', 'e', 's', 't', 'd', 'a', 't', 'a', 'W', 'X', 'Y', 'Z'};
    TestFixture::CompareTestFile(expected, 12u);
}

TYPED_TEST(StreamTest, WriteModeTruncatesExistingFile) {
    static const char fixture[] = {'a', 'b', 'c', 'd'};
    static const char written[] = {'x', 'y', 'z'};
    TestFixture::CreateTestFile(fixture, 4u);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Write);
    ASSERT_EQ(stream->size(), 4ul);

    // Write-only opens like "w": the previous content is gone, not overlaid
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->size(), 0ul);
    ASSERT_EQ(stream->tell(), 0ul);
    ASSERT_EQ(stream->write(written, 3ul), Result(Status::Ok, 3ul));
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    ASSERT_EQ(FileLength(TestFixture::GetTestFileName()), 3ul);
    TestFixture::CompareTestFile(written, 3u);

    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->size(), 0ul);
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    ASSERT_EQ(FileLength(TestFixture::GetTestFileName()), 0ul);
}

TYPED_TEST(StreamTest, SeekPastEndIsRefusedAndWritesContinueAtPosition) {
    static const char fixture[] = {'a', 'b', 'c', 'd'};
    TestFixture::CreateTestFile(fixture, 4u);

    auto stream =
        StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    ASSERT_EQ(stream->seek(5ul), Result(Status::OutOfBounds, 0ul));
    ASSERT_EQ(stream->tell(), 0ul);

    // The refused seek left the position alone, so this overwrites the first byte; seeking to the end then appends
    ASSERT_EQ(stream->write("Z", 1ul), Result(Status::Ok, 1ul));
    ASSERT_EQ(stream->tell(), 1ul);
    ASSERT_EQ(stream->seek(4ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->write("E", 1ul), Result(Status::Ok, 1ul));
    ASSERT_EQ(stream->size(), 5ul);

    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    static const char expected[] = {'Z', 'b', 'c', 'd', 'E'};
    TestFixture::CompareTestFile(expected, 5u);
}

TYPED_TEST(StreamTest, WriteOnlyStreamRefusesReadsAfterSeek) {
    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Write);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->write("hello", 5ul), Result(Status::Ok, 5ul));

    ASSERT_EQ(stream->seek(0ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->tell(), 0ul);

    char buffer[2ul] = {};
    ASSERT_EQ(stream->read(buffer, 1ul), Result(Status::NotReadable, 0ul));
    CappedWritable destination{10ul};
    ASSERT_EQ(stream->read(&destination, 1ul), Result(Status::NotReadable, 0ul));

    // Refused reads leave the stream writable at the seeked position
    ASSERT_EQ(stream->write("J", 1ul), Result(Status::Ok, 1ul));
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    static const char expected[] = {'J', 'e', 'l', 'l', 'o'};
    TestFixture::CompareTestFile(expected, 5u);
}

TYPED_TEST(StreamTest, CloseTwiceAndFlushAfterCloseAreHarmless) {
    static const char fixture[] = {'a', 'b', 'c', 'd'};
    TestFixture::CreateTestFile(fixture, 4u);

    auto stream =
        StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->write("Z", 1ul), Result(Status::Ok, 1ul));

    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->flush(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->tell(), 1ul);

    char buffer[1ul] = {};
    ASSERT_EQ(stream->read(buffer, 1ul), Result(Status::NotOpen, 0ul));
    ASSERT_EQ(stream->write("Z", 1ul), Result(Status::NotOpen, 0ul));

    static const char expected[] = {'Z', 'b', 'c', 'd'};
    TestFixture::CompareTestFile(expected, 4u);
}

TYPED_TEST(StreamTest, FlushBetweenReadsAndWritesKeepsPosition) {
    static const char fixture[] = {'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j'};
    TestFixture::CreateTestFile(fixture, 10u);

    auto stream =
        StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    char buffer[3ul] = {};
    ASSERT_EQ(stream->read(buffer, 3ul), Result(Status::Ok, 3ul));
    // A flush right after a read has nothing to push out and must not move the position
    ASSERT_EQ(stream->flush(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->read(buffer, 3ul), Result(Status::Ok, 3ul));
    ASSERT_ELEMENTS_EQ(buffer, (fixture + 3), 3ul);
    ASSERT_EQ(stream->write("Z", 1ul), Result(Status::Ok, 1ul));
    ASSERT_EQ(stream->tell(), 7ul);

    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    static const char expected[] = {'a', 'b', 'c', 'd', 'e', 'f', 'Z', 'h', 'i', 'j'};
    TestFixture::CompareTestFile(expected, 10u);
}

TYPED_TEST(StreamTest, FlushAfterWriteThenReadThenWrite) {
    static const char fixture[] = {'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j'};
    TestFixture::CreateTestFile(fixture, 10u);

    auto stream =
        StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    ASSERT_EQ(stream->write("QQ", 2ul), Result(Status::Ok, 2ul));
    // The flush pushes the pending output out; the following read must start right behind it
    ASSERT_EQ(stream->flush(), Result(Status::Ok, 0ul));
    char buffer[2ul] = {};
    ASSERT_EQ(stream->read(buffer, 2ul), Result(Status::Ok, 2ul));
    ASSERT_ELEMENTS_EQ(buffer, (fixture + 2), 2ul);
    ASSERT_EQ(stream->write("W", 1ul), Result(Status::Ok, 1ul));

    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    static const char expected[] = {'Q', 'Q', 'c', 'd', 'W', 'f', 'g', 'h', 'i', 'j'};
    TestFixture::CompareTestFile(expected, 10u);
}

TYPED_TEST(StreamTest, OpenDirectoryIsRefused) {
#if !defined(_WIN32) && !defined(TRIO_FSTAT_AVAILABLE)
    // Without fstat only an mmap-backed stream refuses at open; the file stream, and the fallback mapped stream built on
    // it, report the error on the first transfer instead
    #if defined(TRIO_MMAP_AVAILABLE)
    if (std::is_same<typename TestFixture::TStream, trio::FileStream>::value) {
        GTEST_SKIP();
    }
    #else
    GTEST_SKIP();
    #endif
#endif
    // The working directory always exists and is never a regular file
    auto stream = StreamFactory<typename TestFixture::TStream>::create(".", trio::AccessMode::Read);
    ASSERT_EQ(stream->size(), 0ul);

    ASSERT_EQ(stream->open(), Result(Status::OpenFailed, 0ul));

    // Refused at open, so the stream is still closed
    char buffer[2ul] = {};
    ASSERT_EQ(stream->read(buffer, 1ul), Result(Status::NotOpen, 0ul));
}

TYPED_TEST(StreamTest, SeekAfterReadingPastEnd) {
    static const char fixture[4ul] = {'t', 'e', 's', 't'};
    TestFixture::CreateTestFile(fixture, 4u);

    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    char buffer[8ul] = {};
    ASSERT_EQ(stream->read(buffer, 8ul), Result(Status::Ok, 4ul));
    ASSERT_EQ(stream->read(buffer, 1ul), Result(Status::Ok, 0ul));

    // Running into the end must not pin the stream there
    ASSERT_EQ(stream->seek(1ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->tell(), 1ul);
    ASSERT_EQ(stream->read(buffer, 3ul), Result(Status::Ok, 3ul));
    ASSERT_ELEMENTS_EQ(buffer, (fixture + 1), 3ul);
}

TYPED_TEST(StreamTest, StreamScopeKeepsTheOpenVerdict) {
    auto missing = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    trio::StreamScope refused{missing.get()};
    ASSERT_EQ(refused.status(), Result(Status::OpenFailed, 0ul));

    TestFixture::CreateTestFile("test", 4u);
    auto present = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    trio::StreamScope opened{present.get()};
    ASSERT_EQ(opened.status(), Result(Status::Ok, 0ul));
    ASSERT_EQ(present->open(), Result(Status::AlreadyOpen, 0ul));
    // The verdict travels with the scope
    trio::StreamScope moved{std::move(opened)};
    ASSERT_EQ(moved.status(), Result(Status::Ok, 0ul));
}

TYPED_TEST(StreamTest, StreamScopeLeavesAStreamItDidNotOpenOpen) {
    TestFixture::CreateTestFile("test", 4u);
    auto stream = StreamFactory<typename TestFixture::TStream>::create(TestFixture::GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->seek(2ul), Result(Status::Ok, 0ul));
    {
        trio::StreamScope scope{stream.get()};
        ASSERT_EQ(scope.status(), Result(Status::AlreadyOpen, 0ul));
    }
    // The open was the caller's, so the scope's end did not close it: still open, still positioned
    ASSERT_EQ(stream->open(), Result(Status::AlreadyOpen, 0ul));
    ASSERT_EQ(stream->tell(), 2ul);
    char buffer[2ul] = {};
    ASSERT_EQ(stream->read(buffer, 2ul), Result(Status::Ok, 2ul));
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
}

#ifdef __linux__
// The verdicts the C runtime alone can produce are reached through devices this platform provides; a mapped stream has no
// equivalent, as its failures sit in the mapping calls, which no device drives into failure on demand, and the Windows
// runtime offers no device that fails a stdio transfer on demand either

TEST_F(FileStreamTest, WriteFailedAndFlushFailedOnAFullDevice) {
    // /dev/full accepts every write with ENOSPC: a small write parks in the stdio buffer and fails at the flush, a write
    // larger than that buffer fails on the spot
    auto buffered = pma::makeScoped<trio::FileStream>("/dev/full", trio::AccessMode::Write, trio::OpenMode::Binary);
    ASSERT_EQ(buffered->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(buffered->write("hello", 5ul), Result(Status::Ok, 5ul));
    ASSERT_EQ(buffered->flush(), Result(Status::FlushFailed, 0ul));
    // The C stream is in error now, so the gate refuses the next transfer before it is attempted
    ASSERT_EQ(buffered->write("hello", 5ul), Result(Status::WriteFailed, 0ul));
    ASSERT_EQ(buffered->seek(0ul), Result(Status::SeekFailed, 0ul));

    auto closed = pma::makeScoped<trio::FileStream>("/dev/full", trio::AccessMode::Write, trio::OpenMode::Binary);
    ASSERT_EQ(closed->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(closed->write("hello", 5ul), Result(Status::Ok, 5ul));
    // Buffered output reaches the device only at the close, which is where the failure surfaces
    ASSERT_EQ(closed->close(), Result(Status::FlushFailed, 0ul));
    ASSERT_EQ(closed->close(), Result(Status::Ok, 0ul));

    const std::vector<char> large(1024ul * 1024ul, 'x');
    auto direct = pma::makeScoped<trio::FileStream>("/dev/full", trio::AccessMode::Write, trio::OpenMode::Binary);
    ASSERT_EQ(direct->open(), Result(Status::Ok, 0ul));
    const Result written = direct->write(large.data(), large.size());
    ASSERT_EQ(written.status, Status::WriteFailed);
    ASSERT_LT(written.bytes, large.size());
    ASSERT_EQ(direct->tell(), written.bytes);

    auto source = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(source->write(large.data(), large.size()), Result(Status::Ok, large.size()));
    ASSERT_EQ(source->seek(0ul), Result(Status::Ok, 0ul));
    auto fromReadable = pma::makeScoped<trio::FileStream>("/dev/full", trio::AccessMode::Write, trio::OpenMode::Binary);
    ASSERT_EQ(fromReadable->open(), Result(Status::Ok, 0ul));
    const Result relayed = fromReadable->write(source.get(), large.size());
    ASSERT_EQ(relayed.status, Status::WriteFailed);
    ASSERT_LT(relayed.bytes, large.size());
    // The count is what reached the device, not what the source gave up for it
    ASSERT_EQ(fromReadable->tell(), relayed.bytes);
    ASSERT_GE(source->tell(), relayed.bytes);
}

TEST_F(FileStreamTest, ReadFailedWhenTheRuntimeRefusesTheRead) {
    // The first page of a process is never mapped, so reading it through /proc/self/mem fails with EIO. Sizing it fails
    // its SEEK_END, which the C runtime does not latch as an error, so the open itself is Ok.
    auto stream = pma::makeScoped<trio::FileStream>("/proc/self/mem", trio::AccessMode::Read, trio::OpenMode::Binary);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    char buffer[16ul] = {};
    ASSERT_EQ(stream->read(buffer, 16ul), Result(Status::ReadFailed, 0ul));
    // The C stream is in error now, so the gate refuses the next transfer before it is attempted
    ASSERT_EQ(stream->read(buffer, 16ul), Result(Status::ReadFailed, 0ul));
    CappedWritable destination{16ul};
    ASSERT_EQ(stream->read(&destination, 16ul), Result(Status::ReadFailed, 0ul));
    ASSERT_EQ(stream->seek(0ul), Result(Status::SeekFailed, 0ul));
    ASSERT_EQ(stream->tell(), 0ul);
}

namespace {

// A raw descriptor closed when its scope ends, so a fatal assertion's early return closes it too
struct Descriptor {
    explicit Descriptor(int fd_) :
        fd{fd_} {
    }

    ~Descriptor() {
        if (fd != -1) {
            ::close(fd);
        }
    }

    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;
    Descriptor(Descriptor&&) = delete;
    Descriptor& operator=(Descriptor&&) = delete;

    int fd;
};

}  // namespace

TEST_F(FileStreamTest, SeekFailedOnAPipe) {
    // A FIFO cannot be positioned: open reports the initial seek it could not make and leaves the stream open, and any
    // later seek is refused the same way. Both ends are held open here, as opening one end of a FIFO blocks until the
    // other exists, and the stream opens the file once to size it and once to use it. The FIFO is the fixture's file, which
    // the fixture removes before and after the test, however the test ends.
    ASSERT_EQ(::mkfifo(GetTestFileName(), S_IRUSR | S_IWUSR), 0);
    const Descriptor reader{::open(GetTestFileName(), O_RDONLY | O_NONBLOCK)};
    ASSERT_NE(reader.fd, -1);
    const Descriptor writer{::open(GetTestFileName(), O_WRONLY | O_NONBLOCK)};
    ASSERT_NE(writer.fd, -1);

    auto stream = pma::makeScoped<trio::FileStream>(GetTestFileName(), trio::AccessMode::Write, trio::OpenMode::Binary);
    ASSERT_EQ(stream->open(), Result(Status::SeekFailed, 0ul));
    ASSERT_EQ(stream->open(), Result(Status::AlreadyOpen, 0ul));
    ASSERT_EQ(stream->seek(0ul), Result(Status::SeekFailed, 0ul));
    ASSERT_EQ(stream->tell(), 0ul);
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
}
#endif  // __linux__
