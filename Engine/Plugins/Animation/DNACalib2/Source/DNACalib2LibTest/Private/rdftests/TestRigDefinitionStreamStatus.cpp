// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"

#include <trio/streams/FileStream.h>
#include <trio/types/Status.h>
#include <trio/utils/StreamScope.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;

const std::uint16_t authoredJointIndex = 2u;
const char* const authoredJointName = "joint_3";

template<class TWriter>
void author(TWriter* writer) {
    writer->setDBName("MH");
    writer->setJointName(authoredJointIndex, authoredJointName);
}

// Read until the stream ends, which TRiO reports as a short read with Status::Ok
std::vector<char> contents(rdf::BoundedIOStream* stream) {
    trio::StreamScope scope{stream};
    EXPECT_TRUE(static_cast<bool>(scope.status()));
    EXPECT_TRUE(static_cast<bool>(stream->seek(0ul)));
    std::vector<char> bytes;
    char chunk[256];
    trio::Result read{};
    do {
        read = stream->read(chunk, sizeof(chunk));
        EXPECT_TRUE(static_cast<bool>(read));
        bytes.insert(bytes.end(), chunk, chunk + read.bytes);
    } while (read.bytes == sizeof(chunk));
    return bytes;
}

void store(rdf::BoundedIOStream* stream, const char* bytes, std::size_t length) {
    trio::StreamScope scope{stream};
    EXPECT_TRUE(static_cast<bool>(scope.status()));
    const trio::Result written = stream->write(bytes, length);
    EXPECT_TRUE(static_cast<bool>(written));
    EXPECT_EQ(written.bytes, length);
}

// Delivers its bytes and observes the reader: how far it read, how often it opened and closed, with a second open
// refused as AlreadyOpen like a file's (a MemoryStream answers every open Ok) and the close answering the verdict given,
// FlushFailed being the one failure a read can meet after its last byte
class BytesStream final : public trio::BoundedIOStream {
public:
    BytesStream(std::vector<char> bytes_, trio::Status closeVerdict_) :
        bytes{std::move(bytes_)},
        closeVerdict{closeVerdict_},
        position{0ul},
        consumed{0ul},
        opened{false},
        closeCount{0ul} {
    }

    trio::Result open() override {
        if (opened) {
            return trio::Result{trio::Status::AlreadyOpen, 0ul};
        }
        opened = true;
        position = 0ul;
        return trio::Result{};
    }

    trio::Result close() override {
        opened = false;
        ++closeCount;
        return trio::Result{closeVerdict, 0ul};
    }

    trio::Result read(char* destination, std::size_t size) override {
        const std::size_t count = std::min(size, bytes.size() - position);
        std::memcpy(destination, bytes.data() + position, count);
        position += count;
        consumed = std::max(consumed, position);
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

    // The furthest byte a read delivered
    std::size_t bytesConsumed() const {
        return consumed;
    }

    std::size_t closes() const {
        return closeCount;
    }

private:
    std::vector<char> bytes;
    trio::Status closeVerdict;
    std::size_t position;
    std::size_t consumed;
    bool opened;
    std::size_t closeCount;
};

// Unique per test and per process, so shards or binaries sharing the temporary directory never meet on a path
std::string temporaryPath(const char* name) {
    const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
    static const auto token = std::chrono::steady_clock::now().time_since_epoch().count();
    // A typed suite's name carries its instantiation index after a slash, which is no directory
    std::string suite{info->test_suite_name()};
    std::replace(suite.begin(), suite.end(), '/', '-');
    return ::testing::TempDir() + "rdf-" + suite + "-" + info->name() + "-" + std::to_string(token) + "-" + name;
}

// The refusals of ever longer prefixes: a cut signature mismatches the signature, a cut version the version, and once
// the header is whole the archive runs out of stream, which is invalid data. The binary header is 3 signature bytes
// and 4 version bytes, so its two transitions are exact; in the JSON document each lies inside the text of the field
// it belongs to, where the parser commits the field's last token
struct HeaderSpans {
    std::size_t signatureBegin;
    std::size_t signatureEnd;
    std::size_t versionBegin;
    std::size_t versionEnd;
};

template<class TStreamReaderImpl>
HeaderSpans headerSpans(const std::vector<char>& bytes) {
    if (std::is_same<TStreamReaderImpl, rdf::RigDefinitionBinaryStreamReaderImpl>::value) {
        return HeaderSpans{3ul, 3ul, 7ul, 7ul};
    }
    const std::string text(bytes.data(), bytes.size());
    const std::size_t signatureKey = text.find("\"signature\"");
    const std::size_t signatureClose = text.find(']', signatureKey);
    const std::size_t versionKey = text.find("\"version\"", signatureClose);
    std::size_t versionClose = text.find('{', versionKey);
    for (int depth = 0; versionClose < text.size(); ++versionClose) {
        depth += (text[versionClose] == '{') - (text[versionClose] == '}');
        if (depth == 0) {
            break;
        }
    }
    EXPECT_NE(signatureKey, std::string::npos);
    EXPECT_NE(versionKey, std::string::npos);
    EXPECT_LT(versionClose, text.size());
    return HeaderSpans{signatureKey, signatureClose + 1ul, versionKey, versionClose + 1ul};
}

int refusalRank(int code) {
    if (code == rdf::RigDefinitionStreamReader::SignatureMismatchError.code) {
        return 0;
    }
    if (code == rdf::RigDefinitionStreamReader::VersionMismatchError.code) {
        return 1;
    }
    if (code == rdf::RigDefinitionStreamReader::InvalidDataError.code) {
        return 2;
    }
    return -1;
}

template<typename TReaderWriterPair>
class RigDefinitionStreamStatusTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {
protected:
    std::vector<char> authoredBytes() {
        author(this->writer.get());
        this->writer->write();
        EXPECT_TRUE(rdf::Status::isOk());
        return contents(this->stream.get());
    }
};

TYPED_TEST_SUITE(RigDefinitionStreamStatusTest, TReaderWriterPairs, );

// A refused document is closed like an accepted one: the stream saw one close and its next open is not refused as
// AlreadyOpen
TYPED_TEST(RigDefinitionStreamStatusTest, ReaderClosesTheStreamOfADocumentItRefused) {
    const std::vector<char> bytes = this->authoredBytes();
    BytesStream truncated{std::vector<char>(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(bytes.size() / 2ul)),
                          trio::Status::Ok};
    auto truncatedReader = pma::makeScoped<typename TestFixture::TStreamReader>(&truncated);
    truncatedReader->read();
    ASSERT_FALSE(rdf::Status::isOk());
    ASSERT_EQ(rdf::Status::get().code, rdf::RigDefinitionStreamReader::InvalidDataError.code);
    ASSERT_EQ(truncated.closes(), 1ul);
    ASSERT_TRUE(static_cast<bool>(truncated.open()));
    ASSERT_TRUE(static_cast<bool>(truncated.close()));
}

TYPED_TEST(RigDefinitionStreamStatusTest, ReaderReportsARefusedCloseAfterReadingEverything) {
    BytesStream closeFails{this->authoredBytes(), trio::Status::FlushFailed};
    auto closeFailsReader = pma::makeScoped<typename TestFixture::TStreamReader>(&closeFails);
    closeFailsReader->read();
    ASSERT_FALSE(rdf::Status::isOk());
    ASSERT_EQ(rdf::Status::get().code, rdf::RigDefinitionStreamReader::IOError.code);
    ASSERT_STREQ(rdf::Status::get().message, trio::statusName(trio::Status::FlushFailed));
    // The document was read whole before the close refused
    const auto name = closeFailsReader->getJointName(authoredJointIndex);
    ASSERT_EQ(std::string(name.data(), name.size()), authoredJointName);
}

TYPED_TEST(RigDefinitionStreamStatusTest, MemoryAndFileStreamsReceiveIdenticalBytes) {
    const std::vector<char> expected = this->authoredBytes();
    ASSERT_FALSE(expected.empty());

    const std::string path = temporaryPath("rdf-stream-status-identity.rdf");
    {
        auto file = pma::makeScoped<trio::FileStream>(path.c_str(),
                                                      trio::FileStream::AccessMode::Write,
                                                      trio::FileStream::OpenMode::Binary);
        auto fileWriter = pma::makeScoped<typename TestFixture::TStreamWriter>(file.get());
        author(fileWriter.get());
        fileWriter->write();
        ASSERT_TRUE(rdf::Status::isOk());
    }
    auto file =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Read, trio::FileStream::OpenMode::Binary);
    ASSERT_EQ(contents(file.get()), expected);

    auto fileReader = pma::makeScoped<typename TestFixture::TStreamReader>(file.get());
    fileReader->read();
    ASSERT_TRUE(rdf::Status::isOk());
    const auto name = fileReader->getJointName(authoredJointIndex);
    ASSERT_EQ(std::string(name.data(), name.size()), authoredJointName);
    std::remove(path.c_str());
}

TYPED_TEST(RigDefinitionStreamStatusTest, ReadOnAFileAlreadyOpenReportsIOError) {
    const std::vector<char> expected = this->authoredBytes();
    const std::string path = temporaryPath("rdf-stream-status-open.rdf");
    {
        auto file = pma::makeScoped<trio::FileStream>(path.c_str(),
                                                      trio::FileStream::AccessMode::Write,
                                                      trio::FileStream::OpenMode::Binary);
        store(file.get(), expected.data(), expected.size());
    }
    auto file =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Read, trio::FileStream::OpenMode::Binary);
    ASSERT_TRUE(static_cast<bool>(file->open()));
    auto fileReader = pma::makeScoped<typename TestFixture::TStreamReader>(file.get());
    fileReader->read();
    ASSERT_FALSE(rdf::Status::isOk());
    ASSERT_EQ(rdf::Status::get().code, rdf::RigDefinitionStreamReader::IOError.code);
    ASSERT_STREQ(rdf::Status::get().message, trio::statusName(trio::Status::AlreadyOpen));
    // The refusal left the caller's open alone: still open, still positioned
    ASSERT_EQ(file->open().status, trio::Status::AlreadyOpen);
    ASSERT_EQ(file->tell(), 0u);
    ASSERT_EQ(file->close().status, trio::Status::Ok);
    std::remove(path.c_str());
}

TYPED_TEST(RigDefinitionStreamStatusTest, ReaderReadsOnceTheCallerClosesTheFileItsFirstReadFoundOpen) {
    const std::vector<char> expected = this->authoredBytes();
    const std::string path = temporaryPath("rdf-stream-status-reread.rdf");
    {
        auto file = pma::makeScoped<trio::FileStream>(path.c_str(),
                                                      trio::FileStream::AccessMode::Write,
                                                      trio::FileStream::OpenMode::Binary);
        store(file.get(), expected.data(), expected.size());
    }
    auto file =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Read, trio::FileStream::OpenMode::Binary);
    ASSERT_TRUE(static_cast<bool>(file->open()));
    auto fileReader = pma::makeScoped<typename TestFixture::TStreamReader>(file.get());
    fileReader->read();
    ASSERT_EQ(rdf::Status::get().code, rdf::RigDefinitionStreamReader::IOError.code);
    ASSERT_TRUE(static_cast<bool>(file->close()));

    fileReader->read();
    ASSERT_TRUE(rdf::Status::isOk());
    const auto name = fileReader->getJointName(authoredJointIndex);
    ASSERT_EQ(std::string(name.data(), name.size()), authoredJointName);
    std::remove(path.c_str());
}

TYPED_TEST(RigDefinitionStreamStatusTest, WriteToAFileAlreadyOpenReportsIOErrorAndLeavesItOpen) {
    const std::string path = temporaryPath("rdf-stream-status-open-write.rdf");
    auto file =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Write, trio::FileStream::OpenMode::Binary);
    ASSERT_TRUE(static_cast<bool>(file->open()));
    auto fileWriter = pma::makeScoped<typename TestFixture::TStreamWriter>(file.get());
    author(fileWriter.get());
    fileWriter->write();
    ASSERT_FALSE(rdf::Status::isOk());
    ASSERT_EQ(rdf::Status::get().code, rdf::RigDefinitionStreamWriter::IOError.code);
    ASSERT_STREQ(rdf::Status::get().message, trio::statusName(trio::Status::AlreadyOpen));
    // The refusal wrote nothing and left the caller's open alone
    ASSERT_EQ(file->open().status, trio::Status::AlreadyOpen);
    ASSERT_EQ(file->size(), 0u);
    ASSERT_EQ(file->close().status, trio::Status::Ok);
    std::remove(path.c_str());
}

TYPED_TEST(RigDefinitionStreamStatusTest, WriterWritesOnceTheCallerClosesTheFileItsFirstWriteFoundOpen) {
    const std::string path = temporaryPath("rdf-stream-status-rewrite.rdf");
    auto file =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Write, trio::FileStream::OpenMode::Binary);
    ASSERT_TRUE(static_cast<bool>(file->open()));
    auto fileWriter = pma::makeScoped<typename TestFixture::TStreamWriter>(file.get());
    author(fileWriter.get());
    fileWriter->write();
    ASSERT_EQ(rdf::Status::get().code, rdf::RigDefinitionStreamWriter::IOError.code);
    ASSERT_TRUE(static_cast<bool>(file->close()));

    fileWriter->write();
    ASSERT_TRUE(rdf::Status::isOk());
    auto readBack =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Read, trio::FileStream::OpenMode::Binary);
    auto fileReader = pma::makeScoped<typename TestFixture::TStreamReader>(readBack.get());
    fileReader->read();
    ASSERT_TRUE(rdf::Status::isOk());
    const auto name = fileReader->getJointName(authoredJointIndex);
    ASSERT_EQ(std::string(name.data(), name.size()), authoredJointName);
    std::remove(path.c_str());
}

TYPED_TEST(RigDefinitionStreamStatusTest, ReadOfAFileThatCannotOpenReportsIOError) {
    const std::string path = temporaryPath("rdf-stream-status-missing-dir/missing.rdf");
    auto file =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Read, trio::FileStream::OpenMode::Binary);
    auto fileReader = pma::makeScoped<typename TestFixture::TStreamReader>(file.get());
    fileReader->read();
    ASSERT_FALSE(rdf::Status::isOk());
    ASSERT_EQ(rdf::Status::get().code, rdf::RigDefinitionStreamReader::IOError.code);
    ASSERT_STREQ(rdf::Status::get().message, trio::statusName(trio::Status::OpenFailed));
}

TYPED_TEST(RigDefinitionStreamStatusTest, WriteToAFileThatCannotOpenReportsIOError) {
    const std::string path = temporaryPath("rdf-stream-status-missing-dir/missing.rdf");
    auto file =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Write, trio::FileStream::OpenMode::Binary);
    auto fileWriter = pma::makeScoped<typename TestFixture::TStreamWriter>(file.get());
    author(fileWriter.get());
    fileWriter->write();
    ASSERT_FALSE(rdf::Status::isOk());
    ASSERT_EQ(rdf::Status::get().code, rdf::RigDefinitionStreamWriter::IOError.code);
    ASSERT_STREQ(rdf::Status::get().message, trio::statusName(trio::Status::OpenFailed));
}

TYPED_TEST(RigDefinitionStreamStatusTest, EveryStrictPrefixIsRefused) {
    const std::vector<char> bytes = this->authoredBytes();
    ASSERT_FALSE(bytes.empty());
    const HeaderSpans spans = headerSpans<typename TestFixture::TStreamReaderImpl>(bytes);
    ASSERT_LT(spans.versionEnd, bytes.size());
    // Where the verdict first becomes the version's, then the archive's: measured, then held to the header's fields
    std::size_t firstVersion = bytes.size();
    std::size_t firstInvalidData = bytes.size();
    for (std::size_t length = 0ul; length < bytes.size(); ++length) {
        auto truncated = pma::makeScoped<trio::MemoryStream>();
        store(truncated.get(), bytes.data(), length);
        auto prefixReader = pma::makeScoped<typename TestFixture::TStreamReader>(truncated.get());
        prefixReader->read();
        ASSERT_FALSE(rdf::Status::isOk()) << "prefix length " << length;
        const int rank = refusalRank(rdf::Status::get().code);
        firstVersion = ((rank >= 1) && (length < firstVersion)) ? length : firstVersion;
        firstInvalidData = ((rank == 2) && (length < firstInvalidData)) ? length : firstInvalidData;
        const int expected = (length < firstVersion) ? 0 : ((length < firstInvalidData) ? 1 : 2);
        ASSERT_EQ(rank, expected) << "prefix length " << length << " code " << rdf::Status::get().code;
    }
    ASSERT_GE(firstVersion, spans.signatureBegin);
    ASSERT_LE(firstVersion, spans.signatureEnd);
    ASSERT_GE(firstInvalidData, spans.versionBegin);
    ASSERT_LE(firstInvalidData, spans.versionEnd);
    ASSERT_LT(firstInvalidData, bytes.size());
}

// A reader judges one document and nothing that follows it. The binary reader asks for exactly the bytes the format
// declares, so the trailing bytes are never read; the JSON archive's token buffer reads the stream to its end, so they
// are read and left unjudged
TYPED_TEST(RigDefinitionStreamStatusTest, ReaderJudgesOneDocumentAndNothingThatFollows) {
    std::vector<char> bytes = this->authoredBytes();
    const std::size_t documentSize = bytes.size();
    static const char trailing[] = {'t', 'r', 'a', 'i', 'l', 'i', 'n', 'g'};
    bytes.insert(bytes.end(), trailing, trailing + sizeof(trailing));
    BytesStream followed{bytes, trio::Status::Ok};
    auto followedReader = pma::makeScoped<typename TestFixture::TStreamReader>(&followed);
    followedReader->read();
    ASSERT_TRUE(rdf::Status::isOk());
    const auto name = followedReader->getJointName(authoredJointIndex);
    ASSERT_EQ(std::string(name.data(), name.size()), authoredJointName);
    const bool binary = std::is_same<typename TestFixture::TStreamReaderImpl, rdf::RigDefinitionBinaryStreamReaderImpl>::value;
    ASSERT_EQ(followed.bytesConsumed(), binary ? documentSize : bytes.size());
}

TYPED_TEST(RigDefinitionStreamStatusTest, WriteToAReadOnlyFileReportsIOErrorAndLeavesItsBytes) {
    const std::vector<char> expected = this->authoredBytes();
    const std::string path = temporaryPath("rdf-stream-status-readonly.rdf");
    {
        auto file = pma::makeScoped<trio::FileStream>(path.c_str(),
                                                      trio::FileStream::AccessMode::Write,
                                                      trio::FileStream::OpenMode::Binary);
        store(file.get(), expected.data(), expected.size());
    }
    auto file =
        pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Read, trio::FileStream::OpenMode::Binary);
    auto fileWriter = pma::makeScoped<typename TestFixture::TStreamWriter>(file.get());
    author(fileWriter.get());
    fileWriter->write();
    ASSERT_FALSE(rdf::Status::isOk());
    ASSERT_EQ(rdf::Status::get().code, rdf::RigDefinitionStreamWriter::IOError.code);
    ASSERT_STREQ(rdf::Status::get().message, trio::statusName(trio::Status::NotWritable));
    ASSERT_EQ(contents(file.get()), expected);
    std::remove(path.c_str());
}

}  // namespace
