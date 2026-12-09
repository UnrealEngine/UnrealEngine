// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "triotests/TestStreams.h"

#include "trio/Concepts.h"
#include "trio/Stream.h"
#include "trio/streams/MemoryStream.h"

#include <pma/ScopedPtr.h>

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace {

// Runs out of data before the requested size is met, which a Readable is free to do
class ShortReader : public trio::Readable {
public:
    ShortReader(const char* source_, std::size_t available_) :
        source{source_},
        available{available_} {
    }

    Result read(char* destination, std::size_t size) override {
        const std::size_t produced = std::min(size, available);
        std::memcpy(destination, source, produced);
        source += produced;
        available -= produced;
        return Result{Status::Ok, produced};
    }

    Result read(trio::Writable* destination, std::size_t size) override {
        const std::size_t offered = std::min(size, available);
        const std::size_t written = destination->write(source, offered).bytes;
        // available is unsigned, and both overloads size their next chunk from it - a destination claiming more than it was
        // offered would wrap it round and run either of them past the end of source
        EXPECT_LE(written, offered);
        const std::size_t produced = std::min(written, offered);
        source += produced;
        available -= produced;
        return Result{Status::Ok, produced};
    }

private:
    const char* source;
    std::size_t available;
};

// Accepts at most `capacity` bytes in total, then refuses
class StallingWriter : public trio::Writable {
public:
    explicit StallingWriter(std::size_t capacity_) :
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

inline std::vector<char> BytesOf(trio::MemoryStream& stream) {
    const char* mapped = stream.mappedData();
    return std::vector<char>(mapped, mapped + stream.mappedSize());
}

class MemoryStreamTest : public ::testing::Test {};

TEST_F(MemoryStreamTest, IsMappable) {
    auto stream = pma::makeScoped<trio::MemoryStream>();
    // Fails to compile if MemoryStream stops modelling the concept
    trio::Mappable* mappable = stream.get();
    ASSERT_NE(mappable, nullptr);
}

TEST_F(MemoryStreamTest, OpenAndCloseAlwaysSucceed) {
    // Nothing backs an in-memory stream, so there is nothing that could refuse: not a second open, not a second close
    auto stream = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->flush(), Result(Status::Ok, 0ul));
}

TEST_F(MemoryStreamTest, TransfersNeedNoOpen) {
    // Unlike the file-backed streams, an in-memory stream is never not open: every operation works before open and after close
    static const char expected[] = {0x01, 0x02, 0x03};
    auto stream = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(stream->write(expected, 3ul), Result(Status::Ok, 3ul));
    ASSERT_EQ(stream->seek(1ul), Result(Status::Ok, 0ul));
    char buffer[2] = {};
    ASSERT_EQ(stream->read(buffer, 2ul), Result(Status::Ok, 2ul));
    ASSERT_ELEMENTS_EQ(buffer, (expected + 1), 2ul);

    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->tell(), 0ul);
    ASSERT_EQ(stream->read(buffer, 2ul), Result(Status::Ok, 2ul));
    ASSERT_ELEMENTS_EQ(buffer, expected, 2ul);
    ASSERT_EQ(stream->write(expected, 3ul), Result(Status::Ok, 3ul));
    ASSERT_EQ(stream->size(), 5ul);
}

TEST_F(MemoryStreamTest, NullCounterpartsAreRefused) {
    static const char expected[] = {0x01, 0x02};
    auto stream = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->write(expected, 2ul), Result(Status::Ok, 2ul));
    ASSERT_EQ(stream->seek(0ul), Result(Status::Ok, 0ul));

    ASSERT_EQ(stream->read(static_cast<char*>(nullptr), 1ul), Result(Status::NullArgument, 0ul));
    ASSERT_EQ(stream->read(static_cast<trio::Writable*>(nullptr), 1ul), Result(Status::NullArgument, 0ul));
    ASSERT_EQ(stream->write(static_cast<const char*>(nullptr), 1ul), Result(Status::NullArgument, 0ul));
    ASSERT_EQ(stream->write(static_cast<trio::Readable*>(nullptr), 1ul), Result(Status::NullArgument, 0ul));
    // Refusing moved neither the position nor the content
    ASSERT_EQ(stream->tell(), 0ul);
    ASSERT_EQ(stream->size(), 2ul);
    ASSERT_ELEMENTS_EQ(stream->mappedData(), expected, 2ul);
}

TEST_F(MemoryStreamTest, StreamIsRefusedAsItsOwnCounterpart) {
    static const char expected[] = {0x01, 0x02, 0x03, 0x04};
    auto stream = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(stream->write(expected, 4ul), Result(Status::Ok, 4ul));
    ASSERT_EQ(stream->seek(0ul), Result(Status::Ok, 0ul));

    // Judged like a null counterpart: a nested transfer into itself would advance the position twice, past the buffer
    trio::Writable* self = stream.get();
    ASSERT_EQ(stream->read(self, 4ul), Result(Status::NullArgument, 0ul));
    trio::Readable* source = stream.get();
    ASSERT_EQ(stream->write(source, 4ul), Result(Status::NullArgument, 0ul));
    ASSERT_EQ(stream->tell(), 0ul);
    ASSERT_EQ(stream->size(), 4ul);
    ASSERT_ELEMENTS_EQ(stream->mappedData(), expected, 4ul);
}

TEST_F(MemoryStreamTest, SeekPastEndIsOutOfBounds) {
    static const char expected[] = {0x01, 0x02};
    auto stream = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(stream->write(expected, 2ul), Result(Status::Ok, 2ul));
    ASSERT_EQ(stream->seek(1ul), Result(Status::Ok, 0ul));

    ASSERT_EQ(stream->seek(3ul), Result(Status::OutOfBounds, 0ul));
    ASSERT_EQ(stream->tell(), 1ul);
    // The end itself is a valid position
    ASSERT_EQ(stream->seek(2ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->tell(), 2ul);

    // An empty stream accepts only the start
    auto empty = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(empty->seek(0ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(empty->seek(1ul), Result(Status::OutOfBounds, 0ul));
}

TEST_F(MemoryStreamTest, WriteOfASizeThatWouldWrapTheBufferIsOverflow) {
    static const char expected[] = {0x01, 0x02};
    auto stream = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(stream->write(expected, 2ul), Result(Status::Ok, 2ul));
    // Off zero, so the grown size wraps rather than merely being unallocatable
    ASSERT_EQ(stream->seek(1ul), Result(Status::Ok, 0ul));
    const std::vector<char> before = BytesOf(*stream);

    static const char source[] = {0x0f};
    ASSERT_EQ(stream->write(source, std::numeric_limits<std::size_t>::max()), Result(Status::Overflow, 0ul));
    ShortReader reader{source, 1ul};
    ASSERT_EQ(stream->write(&reader, std::numeric_limits<std::size_t>::max()), Result(Status::Overflow, 0ul));
    // Refused before any byte moved: the content, the size and the position are as they were
    ASSERT_EQ(stream->tell(), 1ul);
    ASSERT_EQ(stream->size(), 2ul);
    ASSERT_EQ(BytesOf(*stream), before);
}

TEST_F(MemoryStreamTest, DataOnEmptyStreamIsNull) {
    auto stream = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(stream->size(), 0ul);
    ASSERT_EQ(stream->mappedData(), nullptr);
}

TEST_F(MemoryStreamTest, DataOnPreallocatedStreamIsZeroFilled) {
    static constexpr std::size_t initialSize = 4ul;
    auto stream = pma::makeScoped<trio::MemoryStream>(initialSize);
    ASSERT_EQ(stream->size(), initialSize);

    const char* mapped = stream->mappedData();
    ASSERT_NE(mapped, nullptr);
    static const char expected[initialSize] = {};
    ASSERT_ELEMENTS_EQ(mapped, expected, initialSize);
}

TEST_F(MemoryStreamTest, DataIsAvailableBeforeOpen) {
    // Unlike a memory mapped file, an in-memory stream is addressable without being opened first
    auto stream = pma::makeScoped<trio::MemoryStream>(2ul);
    ASSERT_NE(stream->mappedData(), nullptr);
}

TEST_F(MemoryStreamTest, DataReflectsWrittenBytes) {
    static const char expected[] = {0x00, 0x01, 0x02, 0x03};
    static constexpr std::size_t expectedSize = 4ul;

    auto stream = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->write(expected, expectedSize), Result(Status::Ok, expectedSize));
    ASSERT_EQ(stream->size(), expectedSize);

    const char* mapped = stream->mappedData();
    ASSERT_NE(mapped, nullptr);
    ASSERT_ELEMENTS_EQ(mapped, expected, expectedSize);
}

TEST_F(MemoryStreamTest, DataSpansWholeStreamRegardlessOfPosition) {
    static const char expected[] = {0x0a, 0x0b, 0x0c, 0x0d};
    static constexpr std::size_t expectedSize = 4ul;

    auto stream = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->write(expected, expectedSize), Result(Status::Ok, expectedSize));
    ASSERT_EQ(stream->seek(3ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->tell(), 3ul);

    // Seeking moves the stream position; the addressable region still starts at offset zero
    const char* mapped = stream->mappedData();
    ASSERT_NE(mapped, nullptr);
    ASSERT_ELEMENTS_EQ(mapped, expected, expectedSize);
}

TEST_F(MemoryStreamTest, ZeroLengthWriteOnEmptyStreamIsNoOp) {
    static const char source[] = {0x01};

    auto stream = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    // Must not subscript the empty buffer while computing the destination address
    ASSERT_EQ(stream->write(source, 0ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->size(), 0ul);
    ASSERT_EQ(stream->tell(), 0ul);
    ASSERT_EQ(stream->mappedData(), nullptr);
}

TEST_F(MemoryStreamTest, ZeroLengthWriteAtEndOfStreamIsNoOp) {
    static const char expected[] = {0x01, 0x02};
    static constexpr std::size_t expectedSize = 2ul;

    auto stream = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->write(expected, expectedSize), Result(Status::Ok, expectedSize));
    ASSERT_EQ(stream->tell(), expectedSize);

    // position == size(), so the destination address is one-past-the-end
    ASSERT_EQ(stream->write(expected, 0ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->size(), expectedSize);
    const char* mapped = stream->mappedData();
    ASSERT_NE(mapped, nullptr);
    ASSERT_ELEMENTS_EQ(mapped, expected, expectedSize);
}

TEST_F(MemoryStreamTest, DataStaysCorrectAcrossGrowingWrite) {
    static const char first[] = {0x01, 0x02};
    static const char second[] = {0x03, 0x04};
    static const char expected[] = {0x01, 0x02, 0x03, 0x04};

    auto stream = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->write(first, 2ul), Result(Status::Ok, 2ul));
    ASSERT_EQ(stream->write(second, 2ul), Result(Status::Ok, 2ul));
    ASSERT_EQ(stream->size(), 4ul);

    // The growing write may have reallocated, so mappedData() must be re-read rather than cached
    const char* mapped = stream->mappedData();
    ASSERT_NE(mapped, nullptr);
    ASSERT_ELEMENTS_EQ(mapped, expected, 4ul);
}

TEST_F(MemoryStreamTest, ShortWriteDoesNotInflateStream) {
    static const char source[] = {0x01, 0x02};
    ShortReader reader{source, 2ul};

    auto stream = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    // The buffer is grown for the whole request but only partly filled - the rest must not survive as zero-filled payload,
    // and a source that stops early is the source's stall, as in the file streams
    ASSERT_EQ(stream->write(&reader, 8ul), Result(Status::CounterpartStalled, 2ul));
    ASSERT_EQ(stream->size(), 2ul);
    ASSERT_EQ(stream->tell(), 2ul);
    const char* mapped = stream->mappedData();
    ASSERT_NE(mapped, nullptr);
    ASSERT_ELEMENTS_EQ(mapped, source, 2ul);
}

TEST_F(MemoryStreamTest, ShortWriteMidStreamKeepsTrailingBytes) {
    static const char initial[] = {0x01, 0x02, 0x03, 0x04};
    static const char overwrite[] = {0x0f};
    static const char expected[] = {0x01, 0x02, 0x0f, 0x04};
    static constexpr std::size_t expectedSize = 4ul;

    auto stream = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->write(initial, expectedSize), Result(Status::Ok, expectedSize));
    ASSERT_EQ(stream->seek(2ul), Result(Status::Ok, 0ul));

    ShortReader reader{overwrite, 1ul};
    // Dropping the unfilled tail must not cut into what the stream already held, only into what this write grew it by
    ASSERT_EQ(stream->write(&reader, expectedSize), Result(Status::CounterpartStalled, 1ul));
    ASSERT_EQ(stream->size(), expectedSize);
    const char* mapped = stream->mappedData();
    ASSERT_NE(mapped, nullptr);
    ASSERT_ELEMENTS_EQ(mapped, expected, expectedSize);
}

TEST_F(MemoryStreamTest, ReadIntoWritableThatStopsConsuming) {
    static const char expected[] = {0x01, 0x02, 0x03, 0x04};
    static constexpr std::size_t expectedSize = 4ul;

    auto stream = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->write(expected, expectedSize), Result(Status::Ok, expectedSize));
    ASSERT_EQ(stream->seek(0ul), Result(Status::Ok, 0ul));

    // Only what the destination accepted counts, the stall is the verdict, and the position stops where delivery stopped
    StallingWriter destination{3ul};
    ASSERT_EQ(stream->read(&destination, expectedSize), Result(Status::CounterpartStalled, 3ul));
    ASSERT_EQ(stream->tell(), 3ul);
    ASSERT_EQ(destination.data.size(), 3ul);
    ASSERT_ELEMENTS_EQ(destination.data, expected, 3ul);

    // A destination that accepts nothing stalls at once
    StallingWriter full{0ul};
    ASSERT_EQ(stream->read(&full, 1ul), Result(Status::CounterpartStalled, 0ul));
    ASSERT_EQ(stream->tell(), 3ul);
}

TEST_F(MemoryStreamTest, CounterpartThatReportsFailureStopsTheTransferWithWhatItMoved) {
    static const char expected[] = {0x01, 0x02, 0x03, 0x04};
    auto stream = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(stream->write(expected, 4ul), Result(Status::Ok, 4ul));
    ASSERT_EQ(stream->seek(0ul), Result(Status::Ok, 0ul));

    // Takes everything but reports a failure: what it took is counted, the position follows, and no more is handed over
    class FailingWriter : public trio::Writable {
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
    FailingWriter destination;
    ASSERT_EQ(stream->read(&destination, 4ul), Result(Status::CounterpartStalled, 4ul));
    ASSERT_EQ(stream->tell(), 4ul);
    ASSERT_EQ(destination.data.size(), 4ul);
    ASSERT_ELEMENTS_EQ(destination.data, expected, 4ul);

    // Delivers everything but reports a failure: the delivered bytes are kept, the buffer is not grown beyond them
    class FailingReader : public trio::Readable {
    public:
        Result read(char* destination_, std::size_t size) override {
            std::memset(destination_, 0x0f, size);
            return Result{Status::ReadFailed, size};
        }

        Result read(trio::Writable* /*unused*/, std::size_t /*unused*/) override {
            return Result{Status::ReadFailed, 0ul};
        }
    };
    FailingReader source;
    ASSERT_EQ(stream->write(&source, 2ul), Result(Status::CounterpartStalled, 2ul));
    ASSERT_EQ(stream->tell(), 6ul);
    ASSERT_EQ(stream->size(), 6ul);
    static const char grown[] = {0x01, 0x02, 0x03, 0x04, 0x0f, 0x0f};
    ASSERT_ELEMENTS_EQ(stream->mappedData(), grown, 6ul);
}

TEST_F(MemoryStreamTest, ReadAtEndIsShortWithOk) {
    static const char expected[] = {0x01, 0x02};
    auto stream = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(stream->write(expected, 2ul), Result(Status::Ok, 2ul));
    ASSERT_EQ(stream->seek(1ul), Result(Status::Ok, 0ul));

    char buffer[4] = {};
    ASSERT_EQ(stream->read(buffer, 4ul), Result(Status::Ok, 1ul));
    ASSERT_EQ(buffer[0], 0x02);
    ASSERT_EQ(stream->read(buffer, 4ul), Result(Status::Ok, 0ul));
    auto destination = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(stream->read(destination.get(), 4ul), Result(Status::Ok, 0ul));
}

TEST_F(MemoryStreamTest, FlushIsHarmless) {
    static const char expected[] = {0x01, 0x02};

    auto stream = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->write(expected, 2ul), Result(Status::Ok, 2ul));

    // Nothing is held back in memory, so flushing through the common stream interface changes nothing
    trio::BoundedIOStream* base = stream.get();
    ASSERT_EQ(base->flush(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->size(), 2ul);
    ASSERT_EQ(stream->tell(), 2ul);
    const char* mapped = stream->mappedData();
    ASSERT_NE(mapped, nullptr);
    ASSERT_ELEMENTS_EQ(mapped, expected, 2ul);
}

TEST_F(MemoryStreamTest, MappedRegionAlwaysSpansWholeStream) {
    static const char expected[] = {0x0a, 0x0b, 0x0c, 0x0d};
    static constexpr std::size_t expectedSize = 4ul;

    auto stream = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->mappedOffset(), 0ul);
    ASSERT_EQ(stream->mappedSize(), 0ul);

    ASSERT_EQ(stream->write(expected, expectedSize), Result(Status::Ok, expectedSize));
    // The premise of everything below - the region assertions are position-independent, so a no-op seek would still pass them
    ASSERT_EQ(stream->seek(3ul), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->tell(), 3ul);

    // The buffer is contiguous, so unlike a memory mapped file the region covers the whole stream whatever the position is
    ASSERT_EQ(stream->mappedOffset(), 0ul);
    ASSERT_EQ(stream->mappedSize(), expectedSize);
    ASSERT_EQ(stream->mappedSize(), stream->size());
}

TEST_F(MemoryStreamTest, DataSurvivesClose) {
    static const char expected[] = {0x07, 0x08};
    static constexpr std::size_t expectedSize = 2ul;

    auto stream = pma::makeScoped<trio::MemoryStream>();
    ASSERT_EQ(stream->open(), Result(Status::Ok, 0ul));
    ASSERT_EQ(stream->write(expected, expectedSize), Result(Status::Ok, expectedSize));
    ASSERT_EQ(stream->close(), Result(Status::Ok, 0ul));

    // close() only rewinds an in-memory stream, it does not release the buffer - both halves asserted below
    ASSERT_EQ(stream->tell(), 0ul);
    ASSERT_EQ(stream->size(), expectedSize);
    const char* mapped = stream->mappedData();
    ASSERT_NE(mapped, nullptr);
    ASSERT_ELEMENTS_EQ(mapped, expected, expectedSize);
}

}  // namespace
