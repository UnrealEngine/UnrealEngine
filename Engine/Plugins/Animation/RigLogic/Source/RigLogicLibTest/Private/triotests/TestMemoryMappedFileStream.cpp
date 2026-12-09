// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "triotests/TestStreams.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <ios>
#include <limits>
#include <thread>
#include <vector>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

#ifdef TRIO_MMAP_AVAILABLE
    #include <sys/types.h>
    #include <unistd.h>
#endif

namespace {

// A multiple of both the page size and the Windows allocation granularity, so nothing is left to map at end of file - at any
// other size the trailing partial page keeps the mapping non-empty and hides the cases below
constexpr std::size_t alignedFileSize = 65536ul;
constexpr char fillByte = 0x5a;
constexpr char sharedBytes[] = {'s', 'h', 'a', 'r', 'e', 'd'};

class MemoryMappedFileStreamTest : public ::testing::Test {
protected:
    static const char* GetTestFileName() {
        return "TRiO_Test_MemoryMappedFileName.3l";
    }

    // At any other size the conditions under test are not reachable, so the size is asserted rather than assumed. Call through
    // ASSERT_NO_FATAL_FAILURE.
    static void CreateAlignedTestFile() {
        {
            std::ofstream file{GetTestFileName(), std::ios::binary};
            ASSERT_TRUE(file.is_open());
            const std::vector<char> data(alignedFileSize, fillByte);
            file.write(data.data(), static_cast<std::streamsize>(data.size()));
            ASSERT_TRUE(file.good());
        }

        std::ifstream written{GetTestFileName(), std::ios::binary | std::ios::ate};
        ASSERT_TRUE(written.is_open());
        ASSERT_EQ(written.tellg(), static_cast<std::streamoff>(alignedFileSize));
    }

    static void CreateSmallTestFile() {
        static const char fixture[] = {'a', 'b', 'c', 'd'};
        std::ofstream file{GetTestFileName(), std::ios::binary};
        ASSERT_TRUE(file.is_open());
        file.write(fixture, 4);
        ASSERT_TRUE(file.good());
    }

    // Empties the file behind a closed stream's back - resize() would follow the position down, which is the very state the
    // reopen has to be tested against inheriting. Call through ASSERT_NO_FATAL_FAILURE.
    static void EmptyTestFile() {
        {
            std::ofstream file{GetTestFileName(), std::ios::binary | std::ios::trunc};
            ASSERT_TRUE(file.is_open());
        }

        std::ifstream emptied{GetTestFileName(), std::ios::binary | std::ios::ate};
        ASSERT_TRUE(emptied.is_open());
        ASSERT_EQ(emptied.tellg(), std::streamoff{0});
    }

    // Call through ASSERT_NO_FATAL_FAILURE.
    static void CreateTestFile(const char* data, std::size_t size) {
        std::ofstream file{GetTestFileName(), std::ios::binary};
        ASSERT_TRUE(file.is_open());
        file.write(data, static_cast<std::streamsize>(size));
        ASSERT_TRUE(file.good());
    }

    void SetUp() override {
        std::remove(GetTestFileName());
    }

    void TearDown() override {
        std::remove(GetTestFileName());
    }
};

TEST_F(MemoryMappedFileStreamTest, SeekToEndOfAlignedFileThenBackToStart) {
    ASSERT_NO_FATAL_FAILURE(CreateAlignedTestFile());

    auto stream = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->size(), alignedFileSize);

    ASSERT_EQ(stream->seek(alignedFileSize), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->tell(), alignedFileSize);

    // A backend holds no view at end of file, which must not stop a seek back into it - ungated, as this has to work either way
    ASSERT_EQ(stream->seek(0ul), Result(Status::Ok, 0ul));

    static const char expected[] = {fillByte, fillByte, fillByte, fillByte};
    char buffer[4] = {};
    ASSERT_EQ(stream->read(buffer, 4ul), Result(Status::Ok, 4ul));
    ASSERT_ELEMENTS_EQ(buffer, expected, 4ul);
}

TEST_F(MemoryMappedFileStreamTest, AppendAtEndOfAlignedFileSucceeds) {
    ASSERT_NO_FATAL_FAILURE(CreateAlignedTestFile());

    auto stream = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    ASSERT_EQ(stream->seek(alignedFileSize), Result(Status::Ok, 0ul));

    // A backend holds no view at end of file, which must not stop an append - ungated, as this has to work either way
    static const char appended[] = {0x01, 0x02};
    ASSERT_EQ(stream->write(appended, 2ul), Result(Status::Ok, 2ul));
    ASSERT_EQ(stream->size(), alignedFileSize + 2ul);

    ASSERT_EQ(stream->seek(alignedFileSize), Result(Status::Ok, 0ul));
    char buffer[2] = {};
    ASSERT_EQ(stream->read(buffer, 2ul), Result(Status::Ok, 2ul));
    ASSERT_ELEMENTS_EQ(buffer, appended, 2ul);
}

TEST_F(MemoryMappedFileStreamTest, ReadAtEndOfAlignedFileReturnsZeroWithoutError) {
    ASSERT_NO_FATAL_FAILURE(CreateAlignedTestFile());

    auto stream = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    ASSERT_EQ(stream->seek(alignedFileSize), Result(Status::Ok, 0ul));

    // Reading at end of file is not a failure, it simply yields nothing
    char buffer[4] = {};
    ASSERT_EQ(stream->read(buffer, 4ul), Result(Status::Ok, 0ul));
}

TEST_F(MemoryMappedFileStreamTest, MappedRegionIsEmptyWithoutView) {
    ASSERT_NO_FATAL_FAILURE(CreateAlignedTestFile());

    auto stream = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    ASSERT_EQ(stream->seek(alignedFileSize), Result(Status::Ok, 0ul));

    // Nothing is addressable at end of file, and the region has to say so consistently with mappedData()
    ASSERT_EQ(stream->mappedData(), nullptr);
    ASSERT_EQ(stream->mappedOffset(), 0ul);
    ASSERT_EQ(stream->mappedSize(), 0ul);
    ASSERT_EQ(stream->size(), alignedFileSize);
}

TEST_F(MemoryMappedFileStreamTest, ResizeOnUnopenedStreamIsNotOpen) {
    ASSERT_NO_FATAL_FAILURE(CreateSmallTestFile());
    const FileImage before = FileBytes(GetTestFileName());
    ASSERT_TRUE(before.present);

    auto stream = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::ReadWrite);
    // Refused before the mode or the size is looked at: growing, shrinking and the current size alike
    ASSERT_EQ(stream->resize(8ul), Result(Status::NotOpen, 0ul));
    ASSERT_EQ(stream->resize(2ul), Result(Status::NotOpen, 0ul));
    ASSERT_EQ(stream->resize(4ul), Result(Status::NotOpen, 0ul));
    ASSERT_EQ(stream->size(), 4ul);
    ASSERT_EQ(FileBytes(GetTestFileName()), before);

    auto readOnly = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(readOnly->resize(8ul), Result(Status::NotOpen, 0ul));
}

TEST_F(MemoryMappedFileStreamTest, ResizeOnReadOnlyStreamIsNotWritable) {
    ASSERT_NO_FATAL_FAILURE(CreateSmallTestFile());
    const FileImage before = FileBytes(GetTestFileName());
    ASSERT_TRUE(before.present);

    auto stream = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->seek(2ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->resize(8ul), Result(Status::NotWritable, 0ul));
    ASSERT_EQ(stream->resize(2ul), Result(Status::NotWritable, 0ul));
    ASSERT_EQ(stream->resize(4ul), Result(Status::NotWritable, 0ul));
    ASSERT_EQ(stream->size(), 4ul);
    ASSERT_EQ(stream->tell(), 2ul);

    // The refusal cost neither the position nor the readability
    char buffer[2] = {};
    ASSERT_EQ(stream->read(buffer, 2ul), Result(Status::Ok, 2ul));
    static const char expected[] = {'c', 'd'};
    ASSERT_ELEMENTS_EQ(buffer, expected, 2ul);
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    ASSERT_EQ(FileBytes(GetTestFileName()), before);
}

TEST_F(MemoryMappedFileStreamTest, ResizeGrowsWithZerosAndKeepsPosition) {
    ASSERT_NO_FATAL_FAILURE(CreateSmallTestFile());

    auto stream = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->seek(2ul), Result(Status::Ok, 0ul));

    ASSERT_EQ(stream->resize(6ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->size(), 6ul);
    ASSERT_EQ(stream->tell(), 2ul);
    // Growing to the size it already has changes nothing and is not a failure
    ASSERT_EQ(stream->resize(6ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));

    static const char grown[] = {'a', 'b', 'c', 'd', 0, 0};
    const FileImage after = FileBytes(GetTestFileName());
    ASSERT_TRUE(after.present);
    ASSERT_EQ(after.bytes.size(), 6ul);
    ASSERT_ELEMENTS_EQ(after.bytes, grown, 6ul);
}

// In each sharing pin the first stream is still open while the second opens; the reader pins run on every backend, as the
// fallback fronts a FileStream and shares as one
TEST_F(MemoryMappedFileStreamTest, TwoReadersOverOneFileReadIdenticalBytes) {
    ASSERT_NO_FATAL_FAILURE(CreateTestFile(sharedBytes, sizeof(sharedBytes)));

    auto first = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(first->open(), Result(Status::Ok, 0ul));

    auto second = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(second->open(), Result(Status::Ok, 0ul));

    char firstBytes[sizeof(sharedBytes)] = {};
    char secondBytes[sizeof(sharedBytes)] = {};
    ASSERT_EQ(first->read(firstBytes, sizeof(sharedBytes)), Result(Status::Ok, sizeof(sharedBytes)));
    ASSERT_EQ(second->read(secondBytes, sizeof(sharedBytes)), Result(Status::Ok, sizeof(sharedBytes)));
    ASSERT_ELEMENTS_EQ(firstBytes, secondBytes, sizeof(sharedBytes));
    ASSERT_ELEMENTS_EQ(firstBytes, sharedBytes, sizeof(sharedBytes));
}

TEST_F(MemoryMappedFileStreamTest, ReaderOpensBesideAnOpenFileStreamReader) {
    ASSERT_NO_FATAL_FAILURE(CreateTestFile(sharedBytes, sizeof(sharedBytes)));

    auto plain = StreamFactory<trio::FileStream>::create(GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(plain->open(), Result(Status::Ok, 0ul));

    auto mapped = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(mapped->open(), Result(Status::Ok, 0ul));

    char plainBytes[sizeof(sharedBytes)] = {};
    char mappedBytes[sizeof(sharedBytes)] = {};
    ASSERT_EQ(plain->read(plainBytes, sizeof(sharedBytes)), Result(Status::Ok, sizeof(sharedBytes)));
    ASSERT_EQ(mapped->read(mappedBytes, sizeof(sharedBytes)), Result(Status::Ok, sizeof(sharedBytes)));
    ASSERT_ELEMENTS_EQ(mappedBytes, plainBytes, sizeof(sharedBytes));
    ASSERT_ELEMENTS_EQ(mappedBytes, sharedBytes, sizeof(sharedBytes));
}

TEST_F(MemoryMappedFileStreamTest, FileStreamReaderOpensBesideAnOpenReader) {
    ASSERT_NO_FATAL_FAILURE(CreateTestFile(sharedBytes, sizeof(sharedBytes)));

    auto mapped = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(mapped->open(), Result(Status::Ok, 0ul));

    auto plain = StreamFactory<trio::FileStream>::create(GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(plain->open(), Result(Status::Ok, 0ul));

    char mappedBytes[sizeof(sharedBytes)] = {};
    char plainBytes[sizeof(sharedBytes)] = {};
    ASSERT_EQ(mapped->read(mappedBytes, sizeof(sharedBytes)), Result(Status::Ok, sizeof(sharedBytes)));
    ASSERT_EQ(plain->read(plainBytes, sizeof(sharedBytes)), Result(Status::Ok, sizeof(sharedBytes)));
    ASSERT_ELEMENTS_EQ(plainBytes, mappedBytes, sizeof(sharedBytes));
    ASSERT_ELEMENTS_EQ(plainBytes, sharedBytes, sizeof(sharedBytes));
}

// A writer shares as a FileStream writer does, so a reader opens beside it and sees what it has flushed
TEST_F(MemoryMappedFileStreamTest, ReaderOpensBesideAnOpenFileStreamWriter) {
    auto plain = StreamFactory<trio::FileStream>::create(GetTestFileName(), trio::AccessMode::Write);
    ASSERT_EQ(plain->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(plain->write(sharedBytes, sizeof(sharedBytes)), Result(Status::Ok, sizeof(sharedBytes)));
    ASSERT_EQ(plain->flush(), Result(Status::Ok, 0ul));

    auto mapped = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(mapped->open(), Result(Status::Ok, 0ul));

    char mappedBytes[sizeof(sharedBytes)] = {};
    ASSERT_EQ(mapped->read(mappedBytes, sizeof(sharedBytes)), Result(Status::Ok, sizeof(sharedBytes)));
    ASSERT_ELEMENTS_EQ(mappedBytes, sharedBytes, sizeof(sharedBytes));
}

#ifdef TRIO_WINDOWS_FILE_MAPPING_AVAILABLE
// Only this backend has a share mode to refuse with; the others let the reader in
TEST_F(MemoryMappedFileStreamTest, FileStreamReaderIsRefusedBesideAnOpenWriter) {
    auto mapped = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::Write);
    ASSERT_EQ(mapped->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(mapped->write(sharedBytes, sizeof(sharedBytes)), Result(Status::Ok, sizeof(sharedBytes)));

    auto plain = StreamFactory<trio::FileStream>::create(GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(plain->open(), Result(Status::OpenFailed, 0ul));
}
#endif  // TRIO_WINDOWS_FILE_MAPPING_AVAILABLE

// Everything below needs a mapping backend - without one the stream delegates to a plain file stream and holds no view. Gated
// on a build system fact rather than probed through the stream, so a broken backend fails these tests instead of disabling them.
#if defined(TRIO_MMAP_AVAILABLE) || defined(TRIO_WINDOWS_FILE_MAPPING_AVAILABLE)

class StalledWriter : public trio::Writable {
public:
    Result write(const char* /* unused */, std::size_t /* unused */) override {
        return Result{Status::Ok, 0ul};
    }

    Result write(trio::Readable* /* unused */, std::size_t /* unused */) override {
        return Result{Status::Ok, 0ul};
    }
};

class StalledReader : public trio::Readable {
public:
    Result read(char* /* unused */, std::size_t /* unused */) override {
        return Result{Status::Ok, 0ul};
    }

    Result read(trio::Writable* /* unused */, std::size_t /* unused */) override {
        return Result{Status::Ok, 0ul};
    }
};

TEST_F(MemoryMappedFileStreamTest, DataAtEndOfAlignedFileIsNull) {
    ASSERT_NO_FATAL_FAILURE(CreateAlignedTestFile());

    auto stream = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    // A mapping backend holds a view over the whole of a freshly opened non-empty file
    ASSERT_NE(stream->mappedData(), nullptr);

    ASSERT_EQ(stream->seek(alignedFileSize), Result(Status::Ok, 0ul));
    // No view is held here, which Mappable reports as "no addressable memory" rather than as a failure
    ASSERT_EQ(stream->mappedData(), nullptr);
}

TEST_F(MemoryMappedFileStreamTest, MappedRegionSpansWholeFileAfterOpen) {
    ASSERT_NO_FATAL_FAILURE(CreateAlignedTestFile());

    auto stream = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    // The common case - the whole file is mapped in one view, so the region and the file coincide
    ASSERT_NE(stream->mappedData(), nullptr);
    ASSERT_EQ(stream->mappedOffset(), 0ul);
    ASSERT_EQ(stream->mappedSize(), alignedFileSize);
    ASSERT_EQ(stream->mappedSize(), stream->size());
}

TEST_F(MemoryMappedFileStreamTest, MappedRegionDelimitsPartialView) {
    ASSERT_NO_FATAL_FAILURE(CreateAlignedTestFile());

    auto stream = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    ASSERT_EQ(stream->seek(alignedFileSize), Result(Status::Ok, 0ul));

    static const char appended[] = {0x01, 0x02};
    ASSERT_EQ(stream->write(appended, 2ul), Result(Status::Ok, 2ul));

    // The append remapped where it wrote, so the view covers only the tail - pairing mappedData() with size() here would read
    // alignedFileSize bytes past the end of the mapping
    ASSERT_EQ(stream->size(), alignedFileSize + 2ul);
    ASSERT_EQ(stream->mappedOffset(), alignedFileSize);
    ASSERT_EQ(stream->mappedSize(), 2ul);
    ASSERT_LT(stream->mappedSize(), stream->size());

    const char* mapped = stream->mappedData();
    ASSERT_NE(mapped, nullptr);
    ASSERT_ELEMENTS_EQ(mapped, appended, 2ul);
}

TEST_F(MemoryMappedFileStreamTest, ReopenOnEmptiedFileStartsFromBeginning) {
    ASSERT_NO_FATAL_FAILURE(CreateAlignedTestFile());

    auto stream = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    ASSERT_EQ(stream->seek(alignedFileSize), Result(Status::Ok, 0ul));
    // The precondition the reopen has to survive - a position already zero here would leave the rest proving nothing
    ASSERT_EQ(stream->tell(), alignedFileSize);

    // The file is opened unshared, so the truncation below only works if this released it
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    // Emptied while nothing holds the file, so the reopen hits the delayed mapping path with a stale position
    ASSERT_NO_FATAL_FAILURE(EmptyTestFile());

    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->size(), 0ul);
    // Mapping is delayed for an empty file, and that path must still reset the position rather than inherit it
    ASSERT_EQ(stream->tell(), 0ul);

    static const char expected[] = {0x01, 0x02};
    ASSERT_EQ(stream->write(expected, 2ul), Result(Status::Ok, 2ul));
    // A stale position would have grown the file to alignedFileSize + 2 and left the payload behind a zero filled gap
    ASSERT_EQ(stream->size(), 2ul);

    ASSERT_EQ(stream->seek(0ul), Result(Status::Ok, 0ul));
    char buffer[2] = {};
    ASSERT_EQ(stream->read(buffer, 2ul), Result(Status::Ok, 2ul));
    ASSERT_ELEMENTS_EQ(buffer, expected, 2ul);
}

TEST_F(MemoryMappedFileStreamTest, TruncationBelowPositionFollowsTheFileDown) {
    ASSERT_NO_FATAL_FAILURE(CreateAlignedTestFile());

    auto stream = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    ASSERT_EQ(stream->seek(alignedFileSize), Result(Status::Ok, 0ul));

    // Truncating below the position must not strand it past the end of the file, a state seek() would never produce
    ASSERT_EQ(stream->resize(4ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->size(), 4ul);
    ASSERT_EQ(stream->tell(), 4ul);

    static const char appended[] = {0x01, 0x02};
    ASSERT_EQ(stream->write(appended, 2ul), Result(Status::Ok, 2ul));
    // A position left at the old end would have regrown the file and put the payload after a zero filled gap
    ASSERT_EQ(stream->size(), 6ul);

    ASSERT_EQ(stream->seek(0ul), Result(Status::Ok, 0ul));
    static const char expected[] = {fillByte, fillByte, fillByte, fillByte, 0x01, 0x02};
    char buffer[6] = {};
    ASSERT_EQ(stream->read(buffer, 6ul), Result(Status::Ok, 6ul));
    ASSERT_ELEMENTS_EQ(buffer, expected, 6ul);
}

TEST_F(MemoryMappedFileStreamTest, ReadIntoStalledWritableIsCounterpartStalled) {
    ASSERT_NO_FATAL_FAILURE(CreateAlignedTestFile());

    auto stream = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    // A destination that never consumes must abort the transfer rather than spin on it
    StalledWriter destination;
    ASSERT_EQ(stream->read(&destination, 16ul), Result(Status::CounterpartStalled, 0ul));
    ASSERT_EQ(stream->tell(), 0ul);
}

TEST_F(MemoryMappedFileStreamTest, WriteFromStalledReadableIsCounterpartStalled) {
    ASSERT_NO_FATAL_FAILURE(CreateAlignedTestFile());

    auto stream = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    // A source that never produces must abort the transfer rather than spin on it
    StalledReader source;
    ASSERT_EQ(stream->write(&source, 16ul), Result(Status::CounterpartStalled, 0ul));
    ASSERT_EQ(stream->tell(), 0ul);
}

    // Nothing to wrap round where size_t is narrower than the position
    #if SIZE_MAX >= UINT64_MAX
TEST_F(MemoryMappedFileStreamTest, WriteOfASizeThatWouldWrapThePositionIsOverflow) {
    ASSERT_NO_FATAL_FAILURE(CreateAlignedTestFile());

    auto stream = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    // Off zero, so the end position wraps rather than merely being unreachable
    ASSERT_EQ(stream->seek(1ul), Result(Status::Ok, 0ul));

    // Holds as many bytes as the file could take, so dropping the guard below fails an assertion rather than reading past this
    const std::vector<char> source(alignedFileSize, 0x01);
    // The wrapped end position must not read as a request that fits in the file
    ASSERT_EQ(stream->write(source.data(), std::numeric_limits<std::size_t>::max()), Result(Status::Overflow, 0ul));
    ASSERT_EQ(stream->size(), alignedFileSize);
    ASSERT_EQ(stream->tell(), 1ul);

    ASSERT_EQ(stream->seek(0ul), Result(Status::Ok, 0ul));
    static const char untouched[] = {fillByte, fillByte, fillByte, fillByte};
    char buffer[4] = {};
    ASSERT_EQ(stream->read(buffer, 4ul), Result(Status::Ok, 4ul));
    // Refusing also has to leave the file as it was
    ASSERT_ELEMENTS_EQ(buffer, untouched, 4ul);
}
    #endif  // SIZE_MAX >= UINT64_MAX

TEST_F(MemoryMappedFileStreamTest, ResizeBeyondThePlatformIsOverflowAndKeepsTheViewUsable) {
    ASSERT_NO_FATAL_FAILURE(CreateAlignedTestFile());

    auto stream = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    // Beyond what the platform can address in a file, so the resize is refused without touching the file
    ASSERT_EQ(stream->resize(std::numeric_limits<std::uint64_t>::max()), Result(Status::Overflow, 0ul));
    ASSERT_EQ(stream->size(), alignedFileSize);
    ASSERT_EQ(stream->tell(), 0ul);

    // The refusal must not have cost the view: it still spans the unchanged file
    ASSERT_NE(stream->mappedData(), nullptr);
    ASSERT_EQ(stream->mappedOffset(), 0ul);
    ASSERT_EQ(stream->mappedSize(), alignedFileSize);

    // And the unchanged file is still readable at the unchanged position
    static const char untouched[] = {fillByte, fillByte, fillByte, fillByte};
    char buffer[4] = {};
    ASSERT_EQ(stream->read(buffer, 4ul), Result(Status::Ok, 4ul));
    ASSERT_ELEMENTS_EQ(buffer, untouched, 4ul);
}

    #ifdef __linux__
TEST_F(MemoryMappedFileStreamTest, ResizeFailedOnADeviceAndAWriteThatNeedsItReportsTheSame) {
    // A character device opens and maps like an empty file but cannot be truncated, so the first resize is the one the
    // operating system refuses; a write past the end needs that resize first and returns its verdict
    auto stream = StreamFactory<trio::MemoryMappedFileStream>::create("/dev/null", trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->size(), 0ul);
    ASSERT_EQ(stream->resize(4ul), Result(Status::ResizeFailed, 0ul));
    ASSERT_EQ(stream->size(), 0ul);
    ASSERT_EQ(stream->write("test", 4ul), Result(Status::ResizeFailed, 0ul));
    ASSERT_EQ(stream->tell(), 0ul);
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
}
    #endif  // __linux__

// The view is the file as it was at open: growth through another handle is read at the next open, never through this one
TEST_F(MemoryMappedFileStreamTest, ReaderOpenedOnAnEmptyFileSeesItsGrowthOnlyWhenOpenedAgain) {
    ASSERT_NO_FATAL_FAILURE(CreateTestFile(sharedBytes, 0ul));

    auto mapped = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(mapped->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(mapped->size(), 0ul);

    auto plain = StreamFactory<trio::FileStream>::create(GetTestFileName(), trio::AccessMode::Write);
    ASSERT_EQ(plain->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(plain->write(sharedBytes, sizeof(sharedBytes)), Result(Status::Ok, sizeof(sharedBytes)));
    ASSERT_EQ(plain->flush(), Result(Status::Ok, 0ul));

    // Neither the size nor a read follows the growth, and reading at the end it knows is not an error
    char mappedBytes[sizeof(sharedBytes)] = {};
    ASSERT_EQ(mapped->size(), 0ul);
    ASSERT_EQ(mapped->read(mappedBytes, sizeof(sharedBytes)), Result(Status::Ok, 0ul));

    ASSERT_EQ(mapped->close(), Result(Status::Ok, 0ul));
    ASSERT_EQ(mapped->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(mapped->size(), sizeof(sharedBytes));
    ASSERT_EQ(mapped->read(mappedBytes, sizeof(sharedBytes)), Result(Status::Ok, sizeof(sharedBytes)));
    ASSERT_ELEMENTS_EQ(mappedBytes, sharedBytes, sizeof(sharedBytes));
}

#endif  // defined(TRIO_MMAP_AVAILABLE) || defined(TRIO_WINDOWS_FILE_MAPPING_AVAILABLE)

// Only this backing shares the file it maps, so only here can another handle grow it under a held view
#ifdef TRIO_MMAP_AVAILABLE

TEST_F(MemoryMappedFileStreamTest, ReadOnAFileGrownBehindTheStreamReadsAtTheSizeItReports) {
    ASSERT_NO_FATAL_FAILURE(CreateAlignedTestFile());

    auto stream = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::Read);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));

    {
        std::ofstream file{GetTestFileName(), std::ios::binary | std::ios::app};
        ASSERT_TRUE(file.is_open());
        static const char appended[] = {0x01, 0x02};
        file.write(appended, 2);
        file.close();
        ASSERT_TRUE(file.good());
    }
    // Judged on disk before the stream is: a growth the writer still buffered would leave the assertions below proving nothing
    ASSERT_EQ(FileLength(GetTestFileName()), alignedFileSize + 2ul);

    // A longer file leaves every page of the view backed, and the stream reads on at the size it reports, not the file's
    static const char expected[] = {fillByte, fillByte, fillByte, fillByte};
    char buffer[4] = {};
    ASSERT_EQ(stream->read(buffer, 4ul), Result(Status::Ok, 4ul));
    ASSERT_ELEMENTS_EQ(buffer, expected, 4ul);
    ASSERT_EQ(stream->size(), alignedFileSize);

    // The end it reports is the end it reads to: the last byte it knows is read, the first grown one is end of stream
    constexpr char sentinel = 0x7f;
    char tail[2] = {sentinel, sentinel};
    ASSERT_EQ(stream->seek(alignedFileSize - 1ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->read(tail, 2ul), Result(Status::Ok, 1ul));
    ASSERT_EQ(tail[0], fillByte);
    ASSERT_EQ(tail[1], sentinel);
    ASSERT_EQ(stream->tell(), alignedFileSize);
    ASSERT_EQ(stream->read(tail, 2ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(tail[1], sentinel);
    ASSERT_EQ(stream->seek(alignedFileSize + 1ul), Result(Status::OutOfBounds, 0ul));
}

// The refusal's trigger is a shortening that lands inside open(), between its measurement and its re-measurement: a window
// no single thread can reach, and one holding nothing a second thread could observe or block on, so the shortening cannot be
// placed there, only met. The shortener empties and regrows the file without pause while the open is attempted until one
// meets it, and every refusal met is judged. The meeting cannot be forced, so a stream never refused before the deadline is
// left unjudged rather than failed: the pin skips, a correct stream never fails it
TEST_F(MemoryMappedFileStreamTest, OpenOnAFileShortenedBehindItsMeasurementIsOpenFailedAndLeavesTheStreamUnopened) {
    #ifndef TRIO_STD_THREAD_RUNS
    GTEST_SKIP() << "the shortener is a std::thread, and one does not start and join on this toolchain";
    #endif
    ASSERT_NO_FATAL_FAILURE(CreateAlignedTestFile());

    std::atomic<bool> stop{false};
    std::atomic<bool> shortenerFailed{false};
    std::thread shortener{[&stop, &shortenerFailed] {
        while (!stop.load()) {
            if ((::truncate(GetTestFileName(), 0) != 0) ||
                (::truncate(GetTestFileName(), static_cast<off_t>(alignedFileSize)) != 0)) {
                shortenerFailed.store(true);
                return;
            }
        }
    }};

    auto stream = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::Read);
    // Neither verdict of a clean open is a meeting: emptied before the measurement, or whole at both measurements
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::seconds{30};
    bool refused = false;
    while (!refused && !shortenerFailed.load() && (std::chrono::steady_clock::now() < deadline)) {
        const Result opened = stream->open();
        if (opened.status == Status::Ok) {
            EXPECT_EQ(stream->close(), Result(Status::Ok, 0ul));
            continue;
        }
        refused = true;
        EXPECT_EQ(opened, Result(Status::OpenFailed, 0ul));
        // Exactly a never-opened stream: no size, no position, no file to read through
        EXPECT_EQ(stream->size(), 0ul);
        EXPECT_EQ(stream->tell(), 0ul);
        EXPECT_EQ(stream->mappedData(), nullptr);
        char buffer[1] = {};
        EXPECT_EQ(stream->read(buffer, 1ul), Result(Status::NotOpen, 0ul));
    }
    stop.store(true);
    shortener.join();
    // A shortener that gave up leaves no window to meet: that is a broken fixture, not an unjudged stream
    ASSERT_FALSE(shortenerFailed.load()) << "the shortener could not resize the test file";
    if (!refused) {
        GTEST_SKIP() << "no open met the shortening before the deadline";
    }

    // The refusal is the file's, not the stream's: whole again, it opens as if never refused
    ASSERT_NO_FATAL_FAILURE(CreateAlignedTestFile());
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->size(), alignedFileSize);
    ASSERT_EQ(stream->tell(), 0ul);
    static const char expected[] = {fillByte, fillByte, fillByte, fillByte};
    char buffer[4] = {};
    ASSERT_EQ(stream->read(buffer, 4ul), Result(Status::Ok, 4ul));
    ASSERT_ELEMENTS_EQ(buffer, expected, 4ul);
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
}

#endif  // TRIO_MMAP_AVAILABLE

#if !defined(TRIO_MMAP_AVAILABLE) && !defined(TRIO_WINDOWS_FILE_MAPPING_AVAILABLE)
// The fallback backend fronts a FileStream: it can grow a file by appending zeros but has no way to shrink one
TEST_F(MemoryMappedFileStreamTest, FallbackRefusesToShrink) {
    ASSERT_NO_FATAL_FAILURE(CreateSmallTestFile());
    const FileImage before = FileBytes(GetTestFileName());
    ASSERT_TRUE(before.present);

    auto stream = StreamFactory<trio::MemoryMappedFileStream>::create(GetTestFileName(), trio::AccessMode::ReadWrite);
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->seek(2ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->resize(2ul), Result(Status::ResizeFailed, 0ul));
    ASSERT_EQ(stream->size(), 4ul);
    ASSERT_EQ(stream->tell(), 2ul);
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    ASSERT_EQ(FileBytes(GetTestFileName()), before);
}
#endif  // !defined(TRIO_MMAP_AVAILABLE) && !defined(TRIO_WINDOWS_FILE_MAPPING_AVAILABLE)

}  // namespace
