// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnatests/Defs.h"
#include "dnatests/Fixturesv28.h"

#include "dna/BinaryStreamReader.h"
#include "dna/BinaryStreamWriter.h"
#ifdef DNA_BUILD_WITH_JSON_SUPPORT
    #include "dna/JSONStreamReader.h"
    #include "dna/JSONStreamWriter.h"
#endif  // DNA_BUILD_WITH_JSON_SUPPORT
#include "dna/StreamReader.h"
#include "dna/types/Aliases.h"

#include <pma/ScopedPtr.h>
#include <status/Provider.h>
#include <status/Status.h>
#include <trio/types/Status.h>

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>
#ifdef _WIN32
    #include <direct.h>
#else
    #include <sys/stat.h>
    #include <unistd.h>
#endif
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace {

std::size_t statusSetCount = 0ul;

const char* countStatusSets(sc::StatusCode /*unused*/, std::size_t index, const char* data) {
    if (index == 0ul) {
        ++statusSetCount;
    }
    return data;
}

std::vector<char> bytesOf(trio::BoundedIOStream* stream) {
    stream->open();
    stream->seek(0ul);
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wuseless-cast"
#endif
    std::vector<char> bytes(static_cast<std::size_t>(stream->size()));
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic pop
#endif
    stream->read(bytes.data(), bytes.size());
    stream->close();
    return bytes;
}

std::vector<char> bytesOfFile(const std::string& path) {
    auto stream =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Read, trio::FileStream::OpenMode::Binary);
    return bytesOf(stream.get());
}

void createDirectory(const std::string& path) {
#ifdef _WIN32
    _mkdir(path.c_str());
#else
    mkdir(path.c_str(), 0755);
#endif
}

void removeDirectory(const std::string& path) {
#ifdef _WIN32
    _rmdir(path.c_str());
#else
    rmdir(path.c_str());
#endif
}

// Delivers its bytes whole and reports ReadFailed with the read that delivers the last of them, as a stream whose
// operating system fails it after the final block does
class ReadFailsAtTheEndStream final : public trio::BoundedIOStream {
public:
    explicit ReadFailsAtTheEndStream(std::vector<char> bytes_) :
        bytes{std::move(bytes_)},
        position{0ul} {
    }

    trio::Result open() override {
        position = 0ul;
        return trio::Result{};
    }

    trio::Result close() override {
        return trio::Result{};
    }

    trio::Result read(char* destination, std::size_t size) override {
        const std::size_t count = std::min(size, bytes.size() - position);
        std::memcpy(destination, bytes.data() + position, count);
        position += count;
        return trio::Result{(position == bytes.size()) ? trio::Status::ReadFailed : trio::Status::Ok, count};
    }

    trio::Result read(trio::Writable* /*unused*/, std::size_t /*unused*/) override {
        return trio::Result{trio::Status::NullArgument, 0ul};
    }

    trio::Result write(const char* /*unused*/, std::size_t /*unused*/) override {
        return trio::Result{trio::Status::NotWritable, 0ul};
    }

    trio::Result write(trio::Readable* /*unused*/, std::size_t /*unused*/) override {
        return trio::Result{trio::Status::NotWritable, 0ul};
    }

    trio::Result seek(std::uint64_t position_) override {
        if (position_ > bytes.size()) {
            return trio::Result{trio::Status::OutOfBounds, 0ul};
        }
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wuseless-cast"
#endif
        position = static_cast<std::size_t>(position_);
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic pop
#endif
        return trio::Result{};
    }

    std::uint64_t tell() override {
        return position;
    }

    std::uint64_t size() override {
        return bytes.size();
    }

    trio::Result flush() override {
        return trio::Result{};
    }

private:
    std::vector<char> bytes;
    std::size_t position;
};

// Delivers its bytes whole and refuses its close, as a custom stream whose release fails does: the one failure a read can
// meet after its last byte
class CloseFailsStream final : public trio::BoundedIOStream {
public:
    explicit CloseFailsStream(std::vector<char> bytes_) :
        bytes{std::move(bytes_)},
        position{0ul} {
    }

    trio::Result open() override {
        position = 0ul;
        return trio::Result{};
    }

    trio::Result close() override {
        return trio::Result{trio::Status::FlushFailed, 0ul};
    }

    trio::Result read(char* destination, std::size_t size) override {
        const std::size_t count = std::min(size, bytes.size() - position);
        std::memcpy(destination, bytes.data() + position, count);
        position += count;
        return trio::Result{trio::Status::Ok, count};
    }

    trio::Result read(trio::Writable* /*unused*/, std::size_t /*unused*/) override {
        return trio::Result{trio::Status::NullArgument, 0ul};
    }

    trio::Result write(const char* /*unused*/, std::size_t /*unused*/) override {
        return trio::Result{trio::Status::NotWritable, 0ul};
    }

    trio::Result write(trio::Readable* /*unused*/, std::size_t /*unused*/) override {
        return trio::Result{trio::Status::NotWritable, 0ul};
    }

    trio::Result seek(std::uint64_t position_) override {
        if (position_ > bytes.size()) {
            return trio::Result{trio::Status::OutOfBounds, 0ul};
        }
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wuseless-cast"
#endif
        position = static_cast<std::size_t>(position_);
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic pop
#endif
        return trio::Result{};
    }

    std::uint64_t tell() override {
        return position;
    }

    std::uint64_t size() override {
        return bytes.size();
    }

    trio::Result flush() override {
        return trio::Result{};
    }

private:
    std::vector<char> bytes;
    std::size_t position;
};

// Delivers its bytes but refuses every seek, as a stream that cannot be positioned does: the archive's jump to a layer's
// offset is the first operation the stream refuses
class SeekRefusedStream final : public trio::BoundedIOStream {
public:
    explicit SeekRefusedStream(std::vector<char> bytes_) :
        bytes{std::move(bytes_)},
        position{0ul} {
    }

    trio::Result open() override {
        position = 0ul;
        return trio::Result{};
    }

    trio::Result close() override {
        return trio::Result{};
    }

    trio::Result read(char* destination, std::size_t size) override {
        const std::size_t count = std::min(size, bytes.size() - position);
        std::memcpy(destination, bytes.data() + position, count);
        position += count;
        return trio::Result{trio::Status::Ok, count};
    }

    trio::Result read(trio::Writable* /*unused*/, std::size_t /*unused*/) override {
        return trio::Result{trio::Status::NullArgument, 0ul};
    }

    trio::Result write(const char* /*unused*/, std::size_t /*unused*/) override {
        return trio::Result{trio::Status::NotWritable, 0ul};
    }

    trio::Result write(trio::Readable* /*unused*/, std::size_t /*unused*/) override {
        return trio::Result{trio::Status::NotWritable, 0ul};
    }

    trio::Result seek(std::uint64_t /*unused*/) override {
        return trio::Result{trio::Status::SeekFailed, 0ul};
    }

    std::uint64_t tell() override {
        return position;
    }

    std::uint64_t size() override {
        return bytes.size();
    }

    trio::Result flush() override {
        return trio::Result{};
    }

private:
    std::vector<char> bytes;
    std::size_t position;
};

void writeFile(const std::string& path, const std::vector<char>& bytes) {
    auto stream =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Write, trio::FileStream::OpenMode::Binary);
    stream->open();
    stream->write(bytes.data(), bytes.size());
    stream->close();
}

// Every status the library sets passes through the hook, so the count is the number of sets since SetUp
class StreamIOTest : public ::testing::Test {
protected:
    void SetUp() override {
        sc::StatusProvider::reset();
        statusSetCount = 0ul;
        previousHook = sc::Status::getHook();
        sc::Status::setHook(countStatusSets);
        const std::string stem =
            ::testing::TempDir() + "dnatests-stream-io-" + ::testing::UnitTest::GetInstance()->current_test_info()->name();
        path = stem + ".dna";
        missingDirectory = stem + "-missing";
        missingPath = missingDirectory + "/nothing.dna";
        std::remove(path.c_str());
        std::remove(missingPath.c_str());
        removeDirectory(missingDirectory);
        source = dna::RawV28::getBytes();
    }

    void TearDown() override {
        sc::Status::setHook(previousHook);
        sc::StatusProvider::reset();
        std::remove(path.c_str());
        std::remove(missingPath.c_str());
        removeDirectory(missingDirectory);
    }

    pma::ScopedPtr<dna::BinaryStreamReader> readSource() {
        sourceStream = pma::makeScoped<trio::MemoryStream>();
        sourceStream->write(source.data(), source.size());
        sourceStream->seek(0ul);
        auto reader = dna::makeScoped<dna::BinaryStreamReader>(sourceStream.get());
        reader->read();
        EXPECT_TRUE(dna::Status::isOk());
        return reader;
    }

    // The reader and the writer each report a stream failure under their own code
    static void expectIOError(const sc::StatusCode& ioError, const char* verdictName) {
        ASSERT_FALSE(dna::Status::isOk());
        ASSERT_EQ(dna::Status::get().code, ioError.code);
        ASSERT_NE(std::strstr(dna::Status::get().message, verdictName), nullptr) << dna::Status::get().message;
        ASSERT_EQ(statusSetCount, 1ul);
    }

    static void expectRefusal(const sc::StatusCode& code) {
        ASSERT_FALSE(dna::Status::isOk());
        ASSERT_EQ(dna::Status::get().code, code.code);
        ASSERT_EQ(statusSetCount, 1ul);
    }

    // The caller's open outlives the refusal: the stream is still open and positioned
    static void expectStillOpen(trio::BoundedIOStream* stream) {
        ASSERT_EQ(stream->open().status, trio::Status::AlreadyOpen);
        ASSERT_EQ(stream->tell(), 0ul);
        ASSERT_TRUE(stream->close());
    }

protected:
    std::string path;
    std::string missingDirectory;
    std::string missingPath;
    std::vector<char> source;
    pma::ScopedPtr<trio::MemoryStream, pma::FactoryDestroy<trio::MemoryStream>> sourceStream;
    sc::HookFunction previousHook;
};

}  // namespace

TEST_F(StreamIOTest, BinaryWriteIsByteIdenticalAcrossStreamKindsAndRoundTrips) {
    auto reader = readSource();

    auto memory = pma::makeScoped<trio::MemoryStream>();
    auto memoryWriter = dna::makeScoped<dna::BinaryStreamWriter>(memory.get());
    memoryWriter->setFrom(reader.get());
    memoryWriter->write();
    ASSERT_TRUE(dna::Status::isOk());

    auto file =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Write, trio::FileStream::OpenMode::Binary);
    auto fileWriter = dna::makeScoped<dna::BinaryStreamWriter>(file.get());
    fileWriter->setFrom(reader.get());
    fileWriter->write();
    ASSERT_TRUE(dna::Status::isOk());

    const auto memoryBytes = bytesOf(memory.get());
    const auto fileBytes = bytesOfFile(path);
    ASSERT_EQ(memoryBytes, fileBytes);

    auto readBack =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Read, trio::FileStream::OpenMode::Binary);
    auto fileReader = dna::makeScoped<dna::BinaryStreamReader>(readBack.get());
    fileReader->read();
    ASSERT_TRUE(dna::Status::isOk());

    auto rewritten = pma::makeScoped<trio::MemoryStream>();
    auto rewriter = dna::makeScoped<dna::BinaryStreamWriter>(rewritten.get());
    rewriter->setFrom(fileReader.get());
    rewriter->write();
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(bytesOf(rewritten.get()), memoryBytes);
    ASSERT_EQ(statusSetCount, 0ul);
}

#ifdef DNA_BUILD_WITH_JSON_SUPPORT
TEST_F(StreamIOTest, JSONWriteIsByteIdenticalAcrossStreamKindsAndRoundTrips) {
    auto reader = readSource();

    auto memory = pma::makeScoped<trio::MemoryStream>();
    auto memoryWriter = dna::makeScoped<dna::JSONStreamWriter>(memory.get(), 2u);
    memoryWriter->setFrom(reader.get());
    memoryWriter->write();
    ASSERT_TRUE(dna::Status::isOk());

    auto file =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Write, trio::FileStream::OpenMode::Binary);
    auto fileWriter = dna::makeScoped<dna::JSONStreamWriter>(file.get(), 2u);
    fileWriter->setFrom(reader.get());
    fileWriter->write();
    ASSERT_TRUE(dna::Status::isOk());

    const auto memoryBytes = bytesOf(memory.get());
    ASSERT_EQ(memoryBytes, bytesOfFile(path));

    auto readBack =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Read, trio::FileStream::OpenMode::Binary);
    auto fileReader = dna::makeScoped<dna::JSONStreamReader>(readBack.get());
    fileReader->read();
    ASSERT_TRUE(dna::Status::isOk());

    auto rewritten = pma::makeScoped<trio::MemoryStream>();
    auto rewriter = dna::makeScoped<dna::JSONStreamWriter>(rewritten.get(), 2u);
    rewriter->setFrom(fileReader.get());
    rewriter->write();
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(bytesOf(rewritten.get()), memoryBytes);
    ASSERT_EQ(statusSetCount, 0ul);
}
#endif  // DNA_BUILD_WITH_JSON_SUPPORT

TEST_F(StreamIOTest, BinaryReaderReportsRefusedOpenOnce) {
    auto stream = pma::makeScoped<trio::FileStream>(missingPath.c_str(),
                                                    trio::FileStream::AccessMode::Read,
                                                    trio::FileStream::OpenMode::Binary);
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(stream.get());
    reader->read();
    expectIOError(dna::StreamReader::IOError, trio::statusName(trio::Status::OpenFailed));
}

#ifdef DNA_BUILD_WITH_JSON_SUPPORT
TEST_F(StreamIOTest, JSONReaderReportsRefusedOpenOnce) {
    auto stream = pma::makeScoped<trio::FileStream>(missingPath.c_str(),
                                                    trio::FileStream::AccessMode::Read,
                                                    trio::FileStream::OpenMode::Binary);
    auto reader = dna::makeScoped<dna::JSONStreamReader>(stream.get());
    reader->read();
    expectIOError(dna::StreamReader::IOError, trio::statusName(trio::Status::OpenFailed));
}
#endif  // DNA_BUILD_WITH_JSON_SUPPORT

// The stream's own refusal is the I/O code; only a position the data pointed outside the stream is InvalidDataError
TEST_F(StreamIOTest, BinaryReaderReportsStreamRefusalAsIOErrorNotInvalidData) {
    auto stream =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Write, trio::FileStream::OpenMode::Binary);
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(stream.get());
    reader->read();
    expectIOError(dna::StreamReader::IOError, trio::statusName(trio::Status::NotReadable));
}

#ifdef DNA_BUILD_WITH_JSON_SUPPORT
TEST_F(StreamIOTest, JSONReaderReportsStreamRefusalAsIOErrorNotInvalidData) {
    auto stream =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Write, trio::FileStream::OpenMode::Binary);
    auto reader = dna::makeScoped<dna::JSONStreamReader>(stream.get());
    reader->read();
    expectIOError(dna::StreamReader::IOError, trio::statusName(trio::Status::NotReadable));
}
#endif  // DNA_BUILD_WITH_JSON_SUPPORT

// A seek the stream refuses is the stream's failure, named; a seek past the end the data asked for is invalid data
TEST_F(StreamIOTest, BinaryReaderReportsARefusedSeekAsIOErrorNotInvalidData) {
    SeekRefusedStream stream{source};
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(&stream);
    reader->read();
    expectIOError(dna::StreamReader::IOError, trio::statusName(trio::Status::SeekFailed));
}

TEST_F(StreamIOTest, BinaryReaderReportsAStreamFailureThatArrivesWithTheLastBytes) {
    ReadFailsAtTheEndStream stream{source};
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(&stream);
    reader->read();
    expectIOError(dna::StreamReader::IOError, trio::statusName(trio::Status::ReadFailed));
}

#ifdef DNA_BUILD_WITH_JSON_SUPPORT
TEST_F(StreamIOTest, JSONReaderReportsAStreamFailureThatArrivesWithTheLastBytes) {
    auto reader = readSource();
    auto memory = pma::makeScoped<trio::MemoryStream>();
    auto writer = dna::makeScoped<dna::JSONStreamWriter>(memory.get(), 2u);
    writer->setFrom(reader.get());
    writer->write();
    ASSERT_TRUE(dna::Status::isOk());

    ReadFailsAtTheEndStream stream{bytesOf(memory.get())};
    auto jsonReader = dna::makeScoped<dna::JSONStreamReader>(&stream);
    jsonReader->read();
    expectIOError(dna::StreamReader::IOError, trio::statusName(trio::Status::ReadFailed));
}
#endif  // DNA_BUILD_WITH_JSON_SUPPORT

TEST_F(StreamIOTest, BinaryWriterReportsRefusedWriteOnceAndMutatesNothing) {
    auto reader = readSource();
    writeFile(path, source);

    auto readOnly =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Read, trio::FileStream::OpenMode::Binary);
    auto writer = dna::makeScoped<dna::BinaryStreamWriter>(readOnly.get());
    writer->setFrom(reader.get());
    writer->write();
    expectIOError(dna::StreamWriter::IOError, trio::statusName(trio::Status::NotWritable));
    ASSERT_EQ(bytesOfFile(path), source);
}

#ifdef DNA_BUILD_WITH_JSON_SUPPORT
TEST_F(StreamIOTest, JSONWriterReportsRefusedWriteOnceAndMutatesNothing) {
    auto reader = readSource();
    writeFile(path, source);

    auto readOnly =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Read, trio::FileStream::OpenMode::Binary);
    auto writer = dna::makeScoped<dna::JSONStreamWriter>(readOnly.get(), 2u);
    writer->setFrom(reader.get());
    writer->write();
    expectIOError(dna::StreamWriter::IOError, trio::statusName(trio::Status::NotWritable));
    ASSERT_EQ(bytesOfFile(path), source);
}
#endif  // DNA_BUILD_WITH_JSON_SUPPORT

TEST_F(StreamIOTest, BinaryWriterReportsRefusedOpenOnce) {
    auto reader = readSource();
    auto stream = pma::makeScoped<trio::FileStream>(missingPath.c_str(),
                                                    trio::FileStream::AccessMode::Write,
                                                    trio::FileStream::OpenMode::Binary);
    auto writer = dna::makeScoped<dna::BinaryStreamWriter>(stream.get());
    writer->setFrom(reader.get());
    writer->write();
    expectIOError(dna::StreamWriter::IOError, trio::statusName(trio::Status::OpenFailed));
}

// A write that succeeds clears the verdict of the operation before it, as a read does
TEST_F(StreamIOTest, SuccessfulBinaryWriteClearsAPreviousVerdict) {
    auto reader = readSource();
    auto missing = pma::makeScoped<trio::FileStream>(missingPath.c_str(),
                                                     trio::FileStream::AccessMode::Read,
                                                     trio::FileStream::OpenMode::Binary);
    auto missingReader = dna::makeScoped<dna::BinaryStreamReader>(missing.get());
    missingReader->read();
    expectIOError(dna::StreamReader::IOError, trio::statusName(trio::Status::OpenFailed));

    auto file =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Write, trio::FileStream::OpenMode::Binary);
    auto writer = dna::makeScoped<dna::BinaryStreamWriter>(file.get());
    writer->setFrom(reader.get());
    writer->write();
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(statusSetCount, 1ul);
    ASSERT_EQ(bytesOfFile(path), source);
}

#ifdef DNA_BUILD_WITH_JSON_SUPPORT
TEST_F(StreamIOTest, SuccessfulJSONWriteClearsAPreviousVerdict) {
    auto reader = readSource();
    auto missing = pma::makeScoped<trio::FileStream>(missingPath.c_str(),
                                                     trio::FileStream::AccessMode::Read,
                                                     trio::FileStream::OpenMode::Binary);
    auto missingReader = dna::makeScoped<dna::JSONStreamReader>(missing.get());
    missingReader->read();
    expectIOError(dna::StreamReader::IOError, trio::statusName(trio::Status::OpenFailed));

    auto file =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Write, trio::FileStream::OpenMode::Binary);
    auto writer = dna::makeScoped<dna::JSONStreamWriter>(file.get(), 2u);
    writer->setFrom(reader.get());
    writer->write();
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(statusSetCount, 1ul);
}
#endif  // DNA_BUILD_WITH_JSON_SUPPORT

#ifdef DNA_BUILD_WITH_JSON_SUPPORT
TEST_F(StreamIOTest, JSONWriterReportsRefusedOpenOnce) {
    auto reader = readSource();
    auto stream = pma::makeScoped<trio::FileStream>(missingPath.c_str(),
                                                    trio::FileStream::AccessMode::Write,
                                                    trio::FileStream::OpenMode::Binary);
    auto writer = dna::makeScoped<dna::JSONStreamWriter>(stream.get(), 2u);
    writer->setFrom(reader.get());
    writer->write();
    expectIOError(dna::StreamWriter::IOError, trio::statusName(trio::Status::OpenFailed));
}
#endif  // DNA_BUILD_WITH_JSON_SUPPORT

TEST_F(StreamIOTest, BinaryReaderRefusesAnAlreadyOpenStreamAndLeavesItOpen) {
    writeFile(path, source);
    auto stream =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Read, trio::FileStream::OpenMode::Binary);
    ASSERT_TRUE(stream->open());
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(stream.get());
    reader->read();
    expectIOError(dna::StreamReader::IOError, trio::statusName(trio::Status::AlreadyOpen));
    expectStillOpen(stream.get());
}

#ifdef DNA_BUILD_WITH_JSON_SUPPORT
TEST_F(StreamIOTest, JSONReaderRefusesAnAlreadyOpenStreamAndLeavesItOpen) {
    writeFile(path, source);
    auto stream =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Read, trio::FileStream::OpenMode::Binary);
    ASSERT_TRUE(stream->open());
    auto reader = dna::makeScoped<dna::JSONStreamReader>(stream.get());
    reader->read();
    expectIOError(dna::StreamReader::IOError, trio::statusName(trio::Status::AlreadyOpen));
    expectStillOpen(stream.get());
}
#endif  // DNA_BUILD_WITH_JSON_SUPPORT

TEST_F(StreamIOTest, BinaryReaderReportsARefusedCloseAfterReadingEverything) {
    CloseFailsStream stream{source};
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(&stream);
    reader->read();
    expectIOError(dna::StreamReader::IOError, trio::statusName(trio::Status::FlushFailed));
    ASSERT_EQ(reader->getLODCount(), dna::DecodedV28::lodCount[0]);
}

#ifdef DNA_BUILD_WITH_JSON_SUPPORT
TEST_F(StreamIOTest, JSONReaderReportsARefusedCloseAfterReadingEverything) {
    auto reader = readSource();
    auto memory = pma::makeScoped<trio::MemoryStream>();
    auto writer = dna::makeScoped<dna::JSONStreamWriter>(memory.get(), 2u);
    writer->setFrom(reader.get());
    writer->write();
    ASSERT_TRUE(dna::Status::isOk());

    CloseFailsStream stream{bytesOf(memory.get())};
    auto jsonReader = dna::makeScoped<dna::JSONStreamReader>(&stream);
    jsonReader->read();
    expectIOError(dna::StreamReader::IOError, trio::statusName(trio::Status::FlushFailed));
    ASSERT_EQ(jsonReader->getLODCount(), dna::DecodedV28::lodCount[0]);
}
#endif  // DNA_BUILD_WITH_JSON_SUPPORT

// The selection is copied when the reader is created, so the caller's array may change or go before the read. Judged
// against a reader that loads every LOD, so honouring the selection is proven rather than assumed between two equals
TEST_F(StreamIOTest, BinaryReaderOwnsItsLODSelectionFromCreation) {
    auto everyLODStream = pma::makeScoped<trio::MemoryStream>();
    everyLODStream->write(source.data(), source.size());
    auto everyLOD = dna::makeScoped<dna::BinaryStreamReader>(everyLODStream.get());
    everyLOD->read();
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(everyLOD->getLODCount(), dna::DecodedV28::lodCount[0]);
    ASSERT_NE(everyLOD->getJointIndicesForLOD(0u).size(), everyLOD->getJointIndicesForLOD(1u).size());

    std::uint16_t selection[] = {1u};
    auto stream = pma::makeScoped<trio::MemoryStream>();
    stream->write(source.data(), source.size());
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(stream.get(),
                                                           dna::DataLayer::All,
                                                           dna::UnknownLayerPolicy::Preserve,
                                                           selection,
                                                           static_cast<std::uint16_t>(1u));
    // Changed after creation: a reader still reading through the caller's array would select the other LOD
    selection[0] = 0u;
    reader->read();
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(reader->getLODCount(), 1u);
    ASSERT_EQ(reader->getJointIndicesForLOD(0u).size(), everyLOD->getJointIndicesForLOD(1u).size());
    ASSERT_EQ(reader->getMeshIndicesForLOD(0u).size(), everyLOD->getMeshIndicesForLOD(1u).size());
}

// The memory proof of the same fact: under AddressSanitizer a reader still reading through the view touches freed storage
TEST_F(StreamIOTest, BinaryReaderReadsNoCallerStorageAfterCreation) {
    auto stream = pma::makeScoped<trio::MemoryStream>();
    stream->write(source.data(), source.size());
    pma::ScopedPtr<dna::BinaryStreamReader> reader;
    {
        std::vector<std::uint16_t> expiringLODs{1u};
        reader = dna::makeScoped<dna::BinaryStreamReader>(stream.get(),
                                                          dna::DataLayer::All,
                                                          dna::UnknownLayerPolicy::Preserve,
                                                          expiringLODs.data(),
                                                          static_cast<std::uint16_t>(expiringLODs.size()));
    }
    reader->read();
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(reader->getLODCount(), 1u);
}

// A refused document is closed like an accepted one: the stream's next open is not refused as AlreadyOpen
TEST_F(StreamIOTest, BinaryReaderClosesTheStreamOfADocumentItRefused) {
    auto stream = pma::makeScoped<trio::MemoryStream>();
    stream->write(source.data(), source.size() / 2ul);
    stream->seek(0ul);
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(stream.get());
    reader->read();
    expectRefusal(dna::StreamReader::InvalidDataError);
    ASSERT_TRUE(stream->open());
    ASSERT_TRUE(stream->close());
}

#ifdef DNA_BUILD_WITH_JSON_SUPPORT
TEST_F(StreamIOTest, JSONReaderClosesTheStreamOfADocumentItRefused) {
    auto reader = readSource();
    auto memory = pma::makeScoped<trio::MemoryStream>();
    auto writer = dna::makeScoped<dna::JSONStreamWriter>(memory.get(), 2u);
    writer->setFrom(reader.get());
    writer->write();
    const auto json = bytesOf(memory.get());

    sc::StatusProvider::reset();
    statusSetCount = 0ul;
    auto truncated = pma::makeScoped<trio::MemoryStream>();
    truncated->write(json.data(), json.size() / 2ul);
    truncated->seek(0ul);
    auto truncatedReader = dna::makeScoped<dna::JSONStreamReader>(truncated.get());
    truncatedReader->read();
    expectRefusal(dna::StreamReader::InvalidDataError);
    ASSERT_TRUE(truncated->open());
    ASSERT_TRUE(truncated->close());
}
#endif  // DNA_BUILD_WITH_JSON_SUPPORT

TEST_F(StreamIOTest, BinaryReaderReadsOnceTheCallerClosesTheStreamItsFirstReadFoundOpen) {
    writeFile(path, source);
    auto stream =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Read, trio::FileStream::OpenMode::Binary);
    ASSERT_TRUE(stream->open());
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(stream.get());
    reader->read();
    expectIOError(dna::StreamReader::IOError, trio::statusName(trio::Status::AlreadyOpen));
    ASSERT_TRUE(stream->close());

    reader->read();
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(statusSetCount, 1ul);
    ASSERT_EQ(reader->getLODCount(), dna::DecodedV28::lodCount[0]);
}

#ifdef DNA_BUILD_WITH_JSON_SUPPORT
// The second read answers with the document's verdict, not with the refusal the first read met
TEST_F(StreamIOTest, JSONReaderJudgesTheDocumentOnceTheCallerClosesTheStreamItsFirstReadFoundOpen) {
    auto reader = readSource();
    auto memory = pma::makeScoped<trio::MemoryStream>();
    auto writer = dna::makeScoped<dna::JSONStreamWriter>(memory.get(), 2u);
    writer->setFrom(reader.get());
    writer->write();
    const auto json = bytesOf(memory.get());
    writeFile(path, std::vector<char>(json.begin(), json.begin() + static_cast<std::ptrdiff_t>(json.size() / 2ul)));

    auto stream =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Read, trio::FileStream::OpenMode::Binary);
    ASSERT_TRUE(stream->open());
    auto jsonReader = dna::makeScoped<dna::JSONStreamReader>(stream.get());
    jsonReader->read();
    expectIOError(dna::StreamReader::IOError, trio::statusName(trio::Status::AlreadyOpen));
    ASSERT_TRUE(stream->close());

    statusSetCount = 0ul;
    jsonReader->read();
    expectRefusal(dna::StreamReader::InvalidDataError);
}
#endif  // DNA_BUILD_WITH_JSON_SUPPORT

// A stream the caller opened is written through and closed by the writer, as a stream it opened itself
TEST_F(StreamIOTest, BinaryWriterWritesThroughAnAlreadyOpenStreamAndClosesIt) {
    auto reader = readSource();
    auto stream = pma::makeScoped<trio::FileStream>(path.c_str(),
                                                    trio::FileStream::AccessMode::ReadWrite,
                                                    trio::FileStream::OpenMode::Binary);
    ASSERT_TRUE(stream->open());
    auto writer = dna::makeScoped<dna::BinaryStreamWriter>(stream.get());
    writer->setFrom(reader.get());
    writer->write();
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(statusSetCount, 0ul);
    ASSERT_TRUE(stream->open());
    ASSERT_TRUE(stream->close());
    ASSERT_EQ(bytesOfFile(path), source);
}

// A refused open does not outlive the write that met it
TEST_F(StreamIOTest, BinaryWriterWritesOnceItsDirectoryExistsAfterARefusedOpen) {
    auto reader = readSource();
    auto stream = pma::makeScoped<trio::FileStream>(missingPath.c_str(),
                                                    trio::FileStream::AccessMode::Write,
                                                    trio::FileStream::OpenMode::Binary);
    auto writer = dna::makeScoped<dna::BinaryStreamWriter>(stream.get());
    writer->setFrom(reader.get());
    writer->write();
    expectIOError(dna::StreamWriter::IOError, trio::statusName(trio::Status::OpenFailed));

    createDirectory(missingDirectory);
    writer->write();
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(statusSetCount, 1ul);
    ASSERT_EQ(bytesOfFile(missingPath), source);
}

#ifdef DNA_BUILD_WITH_JSON_SUPPORT
TEST_F(StreamIOTest, JSONWriterWritesThroughAnAlreadyOpenStreamAndClosesIt) {
    auto reader = readSource();
    auto memory = pma::makeScoped<trio::MemoryStream>();
    auto memoryWriter = dna::makeScoped<dna::JSONStreamWriter>(memory.get(), 2u);
    memoryWriter->setFrom(reader.get());
    memoryWriter->write();
    ASSERT_TRUE(dna::Status::isOk());

    auto stream = pma::makeScoped<trio::FileStream>(path.c_str(),
                                                    trio::FileStream::AccessMode::ReadWrite,
                                                    trio::FileStream::OpenMode::Binary);
    ASSERT_TRUE(stream->open());
    auto writer = dna::makeScoped<dna::JSONStreamWriter>(stream.get(), 2u);
    writer->setFrom(reader.get());
    writer->write();
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(statusSetCount, 0ul);
    ASSERT_TRUE(stream->open());
    ASSERT_TRUE(stream->close());
    ASSERT_EQ(bytesOfFile(path), bytesOf(memory.get()));
}

TEST_F(StreamIOTest, JSONWriterWritesOnceItsDirectoryExistsAfterARefusedOpen) {
    auto reader = readSource();
    auto stream = pma::makeScoped<trio::FileStream>(missingPath.c_str(),
                                                    trio::FileStream::AccessMode::Write,
                                                    trio::FileStream::OpenMode::Binary);
    auto writer = dna::makeScoped<dna::JSONStreamWriter>(stream.get(), 2u);
    writer->setFrom(reader.get());
    writer->write();
    expectIOError(dna::StreamWriter::IOError, trio::statusName(trio::Status::OpenFailed));

    createDirectory(missingDirectory);
    writer->write();
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(statusSetCount, 1ul);
    auto readBack = pma::makeScoped<trio::FileStream>(missingPath.c_str(),
                                                      trio::FileStream::AccessMode::Read,
                                                      trio::FileStream::OpenMode::Binary);
    auto jsonReader = dna::makeScoped<dna::JSONStreamReader>(readBack.get());
    jsonReader->read();
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(jsonReader->getLODCount(), reader->getLODCount());
}
#endif  // DNA_BUILD_WITH_JSON_SUPPORT

// A cut header is reported as the mismatch it reads as, not as a truncation. The 3 signature bytes are judged first.
// The version is pre-initialised to the latest and a short read assigns the bytes it delivered: a cut that delivers
// none of the generation's 2 bytes leaves the supported latest and the archive's short read is the verdict, one that
// delivers one of them changes the generation, which is judged before the archive; the version's support is its
// generation's, so from the fifth byte on every read asks for exactly the bytes the format declares and a stream that
// ends inside one is invalid data
TEST_F(StreamIOTest, BinaryReaderRefusesATruncatedStreamAtEveryCutAsTheHeaderFieldItEndsInside) {
    constexpr std::size_t signatureEnd = 3ul;
    constexpr std::size_t generationCut = 4ul;
    std::vector<std::size_t> cuts;
    for (std::size_t cut = 0ul; cut < 16ul; ++cut) {
        cuts.push_back(cut);
    }
    cuts.insert(cuts.end(), {source.size() / 4ul, source.size() / 2ul, (source.size() * 3ul) / 4ul, source.size() - 1ul});
    for (const std::size_t cut : cuts) {
        sc::StatusProvider::reset();
        statusSetCount = 0ul;
        auto stream = pma::makeScoped<trio::MemoryStream>();
        stream->write(source.data(), cut);
        stream->seek(0ul);
        auto reader = dna::makeScoped<dna::BinaryStreamReader>(stream.get());
        reader->read();
        if (cut < signatureEnd) {
            expectRefusal(dna::StreamReader::SignatureMismatchError);
        } else if (cut == generationCut) {
            expectRefusal(dna::StreamReader::VersionMismatchError);
        } else {
            expectRefusal(dna::StreamReader::InvalidDataError);
        }
        if (::testing::Test::HasFatalFailure()) {
            FAIL() << "cut at " << cut;
        }
    }
}

#ifdef DNA_BUILD_WITH_JSON_SUPPORT
TEST_F(StreamIOTest, JSONReaderRefusesATruncatedStream) {
    auto reader = readSource();
    auto memory = pma::makeScoped<trio::MemoryStream>();
    auto writer = dna::makeScoped<dna::JSONStreamWriter>(memory.get(), 2u);
    writer->setFrom(reader.get());
    writer->write();
    const auto json = bytesOf(memory.get());

    sc::StatusProvider::reset();
    statusSetCount = 0ul;
    auto truncated = pma::makeScoped<trio::MemoryStream>();
    truncated->write(json.data(), json.size() / 2ul);
    truncated->seek(0ul);
    auto truncatedReader = dna::makeScoped<dna::JSONStreamReader>(truncated.get());
    truncatedReader->read();
    expectRefusal(dna::StreamReader::InvalidDataError);
}

// The JSON twin of the binary sweep: the signature's third character is read once the character itself is, closing
// quote or not; a number token is committed whole or not at all, so no cut changes the pre-initialised version and
// from the signature on the archive running out of tokens is the verdict
TEST_F(StreamIOTest, JSONReaderRefusesATruncatedStreamAtEveryCutAsTheHeaderFieldItEndsInside) {
    auto reader = readSource();
    auto memory = pma::makeScoped<trio::MemoryStream>();
    auto writer = dna::makeScoped<dna::JSONStreamWriter>(memory.get(), 2u);
    writer->setFrom(reader.get());
    writer->write();
    const auto json = bytesOf(memory.get());
    const std::string text(json.data(), json.size());

    const std::size_t signatureThird = text.find("\"A\"");
    const std::size_t versionClose = text.find('}', text.find("\"version\"", signatureThird));
    ASSERT_NE(signatureThird, std::string::npos);
    ASSERT_NE(versionClose, std::string::npos);
    const std::size_t signatureRead = signatureThird + 2ul;

    std::vector<std::size_t> cuts;
    for (std::size_t cut = 0ul; cut <= versionClose + 1ul; ++cut) {
        cuts.push_back(cut);
    }
    cuts.insert(cuts.end(), {json.size() / 2ul, json.size() - 1ul});
    for (const std::size_t cut : cuts) {
        sc::StatusProvider::reset();
        statusSetCount = 0ul;
        auto truncated = pma::makeScoped<trio::MemoryStream>();
        truncated->write(json.data(), cut);
        truncated->seek(0ul);
        auto truncatedReader = dna::makeScoped<dna::JSONStreamReader>(truncated.get());
        truncatedReader->read();
        expectRefusal((cut < signatureRead) ? dna::StreamReader::SignatureMismatchError : dna::StreamReader::InvalidDataError);
        if (::testing::Test::HasFatalFailure()) {
            FAIL() << "cut at " << cut;
        }
    }
}

// The version is judged before the archive: an unsupported generation is the diagnosis of a document the archive also
// ran out of
TEST_F(StreamIOTest, JSONReaderReportsAnUnsupportedGenerationOfATruncatedDocumentAsVersionMismatch) {
    auto reader = readSource();
    auto memory = pma::makeScoped<trio::MemoryStream>();
    auto writer = dna::makeScoped<dna::JSONStreamWriter>(memory.get(), 2u);
    writer->setFrom(reader.get());
    writer->write();
    std::string text = [&memory] {
        const auto json = bytesOf(memory.get());
        return std::string(json.data(), json.size());
    }();
    const std::string generation{"\"generation\": 2"};
    const std::size_t at = text.find(generation);
    ASSERT_NE(at, std::string::npos);
    text[at + generation.size() - 1ul] = '9';

    sc::StatusProvider::reset();
    statusSetCount = 0ul;
    auto truncated = pma::makeScoped<trio::MemoryStream>();
    truncated->write(text.data(), text.size() / 2ul);
    truncated->seek(0ul);
    auto truncatedReader = dna::makeScoped<dna::JSONStreamReader>(truncated.get());
    truncatedReader->read();
    expectRefusal(dna::StreamReader::VersionMismatchError);
}
#endif  // DNA_BUILD_WITH_JSON_SUPPORT
