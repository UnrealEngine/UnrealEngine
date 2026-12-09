// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "raftests/TestRegionAffiliationReaderWriter.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <utility>
#include <vector>
#ifdef _WIN32
    #include <direct.h>
#else
    #include <unistd.h>
#endif
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 6326)
#endif

using TReaderWriterPairs =
    ::testing::Types<std::tuple<raf::RegionAffiliationBinaryStreamReaderImpl, raf::RegionAffiliationBinaryStreamWriterImpl>,
                     std::tuple<raf::RegionAffiliationJSONStreamReaderImpl, raf::RegionAffiliationJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(RegionAffiliationReaderWriterTest, TReaderWriterPairs, );

namespace {

// Removes an empty directory, answering 0 or -1 with errno as rmdir does, so a test can establish that a path is absent
int removeDirectory(const char* path) {
#ifdef _WIN32
    return _rmdir(path);
#else
    return rmdir(path);
#endif
}

// Delivers its bytes and observes the reader: how often it closed, with a second open refused as AlreadyOpen like a
// file's (a MemoryStream answers every open Ok) and the close answering the verdict given, FlushFailed being the one
// failure a read can meet after its last byte
class BytesStream final : public trio::BoundedIOStream {
public:
    BytesStream(std::vector<char> bytes_, trio::Status closeVerdict_) :
        bytes{std::move(bytes_)},
        closeVerdict{closeVerdict_},
        position{0ul},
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

    std::size_t closes() const {
        return closeCount;
    }

private:
    std::vector<char> bytes;
    trio::Status closeVerdict;
    std::size_t position;
    bool opened;
    std::size_t closeCount;
};

// Holds one element and records the size it was last asked to have, the index last read and how often it was asked
// either, so what an index asks of its table is read without being allocated
template<class TValue>
struct GrowthRecorder {
    using value_type = TValue;

    std::size_t size() const {
        return requested;
    }

    void resize(std::size_t size_) {
        requested = size_;
        ++calls;
    }

    value_type& operator[](std::size_t index) {
        accessed = index;
        ++calls;
        return element;
    }

    std::size_t requested;
    std::size_t accessed;
    std::size_t calls;
    value_type element;
};

// Each setter leaves the status as it was and its writer's document, byte for byte, the one of a twin never given the
// call, on an empty writer and beside other data: a region, a joint and a mesh of two vertices
template<class TStreamWriter>
void ExpectSettersChangeNothing(const std::vector<std::function<void(TStreamWriter*)>>& setters) {
    const std::uint16_t regionIndices[] = {0u};
    const float affiliations[] = {1.0f};
    for (std::size_t setterIndex = 0ul; setterIndex < setters.size(); ++setterIndex) {
        for (const bool besideOtherData : {false, true}) {
            SCOPED_TRACE(::testing::Message()
                         << "setter " << setterIndex << (besideOtherData ? " beside other data" : " on an empty writer"));
            auto actualStream = pma::makeScoped<trio::MemoryStream>();
            auto actualWriter = pma::makeScoped<TStreamWriter>(actualStream.get());
            auto expectedStream = pma::makeScoped<trio::MemoryStream>();
            auto expectedWriter = pma::makeScoped<TStreamWriter>(expectedStream.get());
            if (besideOtherData) {
                for (TStreamWriter* target : {actualWriter.get(), expectedWriter.get()}) {
                    target->setRegionName(0u, "R1");
                    target->setJointRegionIndices(0u, regionIndices, 1u);
                    target->setJointRegionAffiliation(0u, affiliations, 1u);
                    target->setVertexRegionIndices(0u, 1u, regionIndices, 1u);
                    target->setVertexRegionAffiliation(0u, 1u, affiliations, 1u);
                }
            }
            const auto status = raf::Status::get();
            setters[setterIndex](actualWriter.get());
            ASSERT_EQ(raf::Status::get(), status);
            actualWriter->write();
            ASSERT_TRUE(raf::Status::isOk());
            expectedWriter->write();
            ASSERT_TRUE(raf::Status::isOk());
            ASSERT_EQ(StreamBytes(actualStream.get()), StreamBytes(expectedStream.get()));
        }
    }
}

void AppendBigEndian(std::vector<char>& bytes, std::uint32_t value, std::size_t width) {
    for (std::size_t i = width; i > 0ul; --i) {
        bytes.push_back(static_cast<char>((value >> (8u * (i - 1ul))) & 0xFFu));
    }
}

// An entry pairing region 0 with the affiliation 1.0 pairCount times
void AppendEntry(std::vector<char>& bytes, std::uint32_t pairCount) {
    AppendBigEndian(bytes, pairCount, 4ul);
    bytes.insert(bytes.end(), pairCount * 2ul, '\0');
    AppendBigEndian(bytes, pairCount, 4ul);
    for (std::uint32_t i = {}; i < pairCount; ++i) {
        AppendBigEndian(bytes, 0x3F800000u, 4ul);
    }
}

// A 1.1 document laid out by hand, in the format of the writer named: the last of its meshes holds one vertex and the
// last of its joints an entry, each pairing region 0 - a document of either holds a region - with the affiliation 1.0
// pairCount times; the meshes and joints ahead of them are empty; the last of its regions bears the name given and
// the regions ahead of it none
std::vector<char> DocumentBytes(const raf::RegionAffiliationBinaryStreamWriter* /*unused*/,
                                std::uint32_t meshCount,
                                std::uint32_t jointCount,
                                std::uint32_t regionCount,
                                const std::string& lastRegionName,
                                std::uint32_t pairCount = 1u) {
    std::vector<char> bytes{'R', 'A', 'F'};
    AppendBigEndian(bytes, 1u, 2ul);
    AppendBigEndian(bytes, 1u, 2ul);
    AppendBigEndian(bytes, meshCount, 4ul);
    for (std::uint32_t i = 1u; i < meshCount; ++i) {
        AppendBigEndian(bytes, 0u, 4ul);
    }
    if (meshCount != 0u) {
        AppendBigEndian(bytes, 1u, 4ul);
        AppendEntry(bytes, pairCount);
    }
    AppendBigEndian(bytes, jointCount, 4ul);
    for (std::uint32_t i = 1u; i < jointCount; ++i) {
        AppendEntry(bytes, 0u);
    }
    if (jointCount != 0u) {
        AppendEntry(bytes, pairCount);
    }
    AppendBigEndian(bytes, regionCount, 4ul);
    for (std::uint32_t i = 1u; i < regionCount; ++i) {
        AppendBigEndian(bytes, 0u, 4ul);
    }
    if (regionCount != 0u) {
        AppendBigEndian(bytes, static_cast<std::uint32_t>(lastRegionName.size()), 4ul);
        bytes.insert(bytes.end(), lastRegionName.begin(), lastRegionName.end());
    }
    bytes.insert(bytes.end(), {'F', 'A', 'R'});
    return bytes;
}

// The JSON text holds one pair to an entry: no JSON pin varies the length of an entry
std::vector<char> DocumentBytes(const raf::RegionAffiliationJSONStreamWriter* /*unused*/,
                                std::uint32_t meshCount,
                                std::uint32_t jointCount,
                                std::uint32_t regionCount,
                                const std::string& lastRegionName) {
    const std::string entry{"{\n[0][1]\n    }"};
    std::string text{
        "{\n{\n{\n[\"R\", \"A\", \"F\"]\n        }\n    }{\n        \"generation\": 1,\n        \"version\": 1\n    }["};
    for (std::uint32_t i = 1u; i < meshCount; ++i) {
        text += "[], ";
    }
    if (meshCount != 0u) {
        text += "[" + entry + "]";
    }
    text += "][";
    for (std::uint32_t i = 1u; i < jointCount; ++i) {
        text += "{\n[][]\n    }, ";
    }
    if (jointCount != 0u) {
        text += entry;
    }
    text += "][";
    for (std::uint32_t i = 1u; i < regionCount; ++i) {
        text += "\"\", ";
    }
    if (regionCount != 0u) {
        text += "\"" + lastRegionName + "\"";
    }
    text += "]{\n{\n[\"F\", \"A\", \"R\"]\n        }\n    }\n}";
    return std::vector<char>(text.begin(), text.end());
}

}  // namespace

// A refused document is closed like an accepted one: the stream saw one close and its next open is not refused as
// AlreadyOpen
TYPED_TEST(RegionAffiliationReaderWriterTest, ReaderClosesTheStreamOfADocumentItRefused) {
    using StreamReaderType = typename TestFixture::TStreamReader;
    this->writer->setRegionName(0u, "R1");
    this->writer->write();
    ASSERT_TRUE(raf::Status::isOk());

    const auto bytes = StreamBytes(this->stream.get());
    BytesStream truncated{std::vector<char>(bytes.begin(), bytes.end() - 2), trio::Status::Ok};
    auto truncatedReader = pma::makeScoped<StreamReaderType>(&truncated);
    truncatedReader->read();
    ASSERT_EQ(raf::Status::get(), raf::RegionAffiliationStreamReader::InvalidDataError);
    ASSERT_EQ(truncated.closes(), 1ul);
    ASSERT_TRUE(truncated.open());
    ASSERT_TRUE(truncated.close());
}

TYPED_TEST(RegionAffiliationReaderWriterTest, ReaderReportsARefusedCloseAfterReadingEverything) {
    using StreamReaderType = typename TestFixture::TStreamReader;
    this->writer->setRegionName(0u, "R1");
    this->writer->write();
    ASSERT_TRUE(raf::Status::isOk());

    BytesStream closeFails{StreamBytes(this->stream.get()), trio::Status::FlushFailed};
    auto closeFailsReader = pma::makeScoped<StreamReaderType>(&closeFails);
    closeFailsReader->read();
    ASSERT_EQ(raf::Status::get(), raf::RegionAffiliationStreamReader::IOError);
    ASSERT_STREQ(raf::Status::get().message, trio::statusName(trio::Status::FlushFailed));
    // The document was read whole before the close refused
    ASSERT_EQ(closeFailsReader->getRegionCount(), 1u);
}

TYPED_TEST(RegionAffiliationReaderWriterTest, JointRegionIndices) {
    std::vector<std::uint16_t> expectedValues{0U, 1U, 2U};
    std::uint16_t jointIndex = 1U;
    this->writer->setJointRegionIndices(jointIndex, expectedValues.data(), static_cast<std::uint16_t>(expectedValues.size()));
    this->writer->write();

    this->reader->read();
    auto actualValues = this->reader->getJointRegionIndices(jointIndex);
    ASSERT_ELEMENTS_EQ(actualValues, expectedValues, expectedValues.size());
}

TYPED_TEST(RegionAffiliationReaderWriterTest, JointRegionAffiliation) {
    std::vector<float> expectedValues{0.1F, 0.5F, 0.4F};
    std::uint16_t jointIndex = 3U;

    this->writer->setJointRegionAffiliation(jointIndex, expectedValues.data(), static_cast<std::uint16_t>(expectedValues.size()));
    this->writer->write();

    this->reader->read();
    auto actualValues = this->reader->getJointRegionAffiliation(jointIndex);
    ASSERT_ELEMENTS_EQ(actualValues, expectedValues, expectedValues.size());
}

TYPED_TEST(RegionAffiliationReaderWriterTest, ClearJointRegionAffiliations) {
    std::vector<std::uint16_t> expectedRegionIndices1{1U, 3U, 4U};
    std::vector<float> expectedAffiliations1{0.3F, 0.4F, 0.3F};
    std::vector<std::uint16_t> expectedRegionIndices2{0U, 1U, 2U};
    std::vector<float> expectedAffiliations2{0.1F, 0.5F, 0.4F};
    std::uint16_t jointIndex1 = 3U;
    std::uint16_t jointIndex2 = 5U;

    this->writer->setJointRegionAffiliation(jointIndex1,
                                            expectedAffiliations1.data(),
                                            static_cast<std::uint16_t>(expectedAffiliations1.size()));
    this->writer->setJointRegionIndices(jointIndex1,
                                        expectedRegionIndices1.data(),
                                        static_cast<std::uint16_t>(expectedRegionIndices1.size()));
    this->writer->setJointRegionAffiliation(jointIndex2,
                                            expectedAffiliations2.data(),
                                            static_cast<std::uint16_t>(expectedAffiliations2.size()));
    this->writer->setJointRegionIndices(jointIndex2,
                                        expectedRegionIndices2.data(),
                                        static_cast<std::uint16_t>(expectedRegionIndices2.size()));
    this->writer->clearJointAffiliations();
    this->writer->write();
    this->reader->read();
    ASSERT_EQ(this->reader->getJointCount(), 0U);
    ASSERT_EQ(this->reader->getJointRegionAffiliation(jointIndex1).size(), 0U);
    ASSERT_EQ(this->reader->getJointRegionAffiliation(jointIndex2).size(), 0U);
    ASSERT_EQ(this->reader->getJointRegionIndices(jointIndex1).size(), 0U);
    ASSERT_EQ(this->reader->getJointRegionIndices(jointIndex2).size(), 0U);
}

TYPED_TEST(RegionAffiliationReaderWriterTest, DeleteJointRegionAffiliations) {
    std::vector<std::uint16_t> expectedRegionIndices1{1U, 3U, 4U};
    std::vector<float> expectedAffiliations1{0.3F, 0.4F, 0.3F};
    std::vector<std::uint16_t> expectedRegionIndices2{0U, 1U, 2U};
    std::vector<float> expectedAffiliations2{0.1F, 0.5F, 0.4F};
    std::uint16_t jointIndex1 = 3U;
    std::uint16_t jointIndex2 = 5U;
    std::uint16_t jointCount = 6u;

    this->writer->setJointRegionAffiliation(jointIndex1,
                                            expectedAffiliations1.data(),
                                            static_cast<std::uint16_t>(expectedAffiliations1.size()));
    this->writer->setJointRegionIndices(jointIndex1,
                                        expectedRegionIndices1.data(),
                                        static_cast<std::uint16_t>(expectedRegionIndices1.size()));
    this->writer->setJointRegionAffiliation(jointIndex2,
                                            expectedAffiliations2.data(),
                                            static_cast<std::uint16_t>(expectedAffiliations2.size()));
    this->writer->setJointRegionIndices(jointIndex2,
                                        expectedRegionIndices2.data(),
                                        static_cast<std::uint16_t>(expectedRegionIndices2.size()));
    this->writer->deleteJointAffiliation(jointIndex1);
    this->writer->write();
    this->reader->read();

    auto expectedJointCount = static_cast<std::uint16_t>(jointCount - 1U);
    ASSERT_EQ(this->reader->getJointCount(), expectedJointCount);
    if (jointIndex1 < jointIndex2) {
        jointIndex2--;
    }

    auto actualAffiliations = this->reader->getJointRegionAffiliation(jointIndex2);
    auto actualRegionIndices = this->reader->getJointRegionIndices(jointIndex2);
    ASSERT_ELEMENTS_EQ(actualAffiliations, expectedAffiliations2, expectedAffiliations2.size());
    ASSERT_ELEMENTS_EQ(actualRegionIndices, expectedRegionIndices2, expectedRegionIndices2.size());
}

TYPED_TEST(RegionAffiliationReaderWriterTest, VertexRegionIndices) {
    std::vector<std::uint16_t> expectedValues{0U, 1U, 2U};
    std::uint16_t meshIndex = 0U;
    std::uint32_t vertexIndex = 3U;
    this->writer->setVertexRegionIndices(meshIndex,
                                         vertexIndex,
                                         expectedValues.data(),
                                         static_cast<std::uint16_t>(expectedValues.size()));
    this->writer->write();

    this->reader->read();
    auto actualValues = this->reader->getVertexRegionIndices(meshIndex, vertexIndex);
    ASSERT_ELEMENTS_EQ(actualValues, expectedValues, expectedValues.size());
}

TYPED_TEST(RegionAffiliationReaderWriterTest, VertexRegionAffiliation) {
    std::vector<float> expectedValues{0.1F, 0.5F, 0.4F};
    std::uint16_t meshIndex = 0U;
    std::uint32_t vertexIndex = 3U;
    this->writer->setVertexRegionAffiliation(meshIndex,
                                             vertexIndex,
                                             expectedValues.data(),
                                             static_cast<std::uint16_t>(expectedValues.size()));
    this->writer->write();

    this->reader->read();
    auto actualValues = this->reader->getVertexRegionAffiliation(meshIndex, vertexIndex);
    ASSERT_ELEMENTS_EQ(actualValues, expectedValues, expectedValues.size());
}

TYPED_TEST(RegionAffiliationReaderWriterTest, ClearVertexRegionAffiliations) {
    std::vector<std::uint16_t> expectedRegionIndices1{1U, 3U, 4U};
    std::vector<float> expectedAffiliations1{0.3F, 0.4F, 0.3F};
    std::vector<std::uint16_t> expectedRegionIndices2{0U, 1U, 2U};
    std::vector<float> expectedAffiliations2{0.1F, 0.5F, 0.4F};
    std::uint16_t meshIndex1 = 0u;
    std::uint16_t meshIndex2 = 3u;
    std::uint32_t vertexIndex1 = 3U;
    std::uint32_t vertexIndex2 = 5U;

    this->writer->setVertexRegionAffiliation(meshIndex1,
                                             vertexIndex1,
                                             expectedAffiliations1.data(),
                                             static_cast<std::uint16_t>(expectedAffiliations1.size()));
    this->writer->setVertexRegionIndices(meshIndex1,
                                         vertexIndex1,
                                         expectedRegionIndices1.data(),
                                         static_cast<std::uint16_t>(expectedRegionIndices1.size()));
    this->writer->setVertexRegionAffiliation(meshIndex2,
                                             vertexIndex2,
                                             expectedAffiliations2.data(),
                                             static_cast<std::uint16_t>(expectedAffiliations2.size()));
    this->writer->setVertexRegionIndices(meshIndex2,
                                         vertexIndex2,
                                         expectedRegionIndices2.data(),
                                         static_cast<std::uint16_t>(expectedRegionIndices2.size()));
    this->writer->clearVertexAffiliations();
    this->writer->write();
    this->reader->read();
    ASSERT_EQ(this->reader->getMeshCount(), 0U);
    ASSERT_EQ(this->reader->getVertexRegionAffiliation(meshIndex1, vertexIndex1).size(), 0U);
    ASSERT_EQ(this->reader->getVertexRegionAffiliation(meshIndex2, vertexIndex2).size(), 0U);
    ASSERT_EQ(this->reader->getVertexRegionIndices(meshIndex2, vertexIndex2).size(), 0U);
    ASSERT_EQ(this->reader->getVertexRegionIndices(meshIndex2, vertexIndex2).size(), 0U);
}

TYPED_TEST(RegionAffiliationReaderWriterTest, ClearVertexRegionAffiliationsByMeshIndex) {
    std::vector<std::uint16_t> expectedRegionIndices1{1U, 3U, 4U};
    std::vector<float> expectedAffiliations1{0.3F, 0.4F, 0.3F};
    std::vector<std::uint16_t> expectedRegionIndices2{0U, 1U, 2U};
    std::vector<float> expectedAffiliations2{0.1F, 0.5F, 0.4F};
    std::uint16_t meshIndex1 = 0u;
    std::uint16_t meshIndex2 = 3u;
    std::uint32_t vertexIndex1 = 3U;
    std::uint32_t vertexIndex2 = 5U;

    this->writer->setVertexRegionAffiliation(meshIndex1,
                                             vertexIndex1,
                                             expectedAffiliations1.data(),
                                             static_cast<std::uint16_t>(expectedAffiliations1.size()));
    this->writer->setVertexRegionIndices(meshIndex1,
                                         vertexIndex1,
                                         expectedRegionIndices1.data(),
                                         static_cast<std::uint16_t>(expectedRegionIndices1.size()));
    this->writer->setVertexRegionAffiliation(meshIndex2,
                                             vertexIndex2,
                                             expectedAffiliations2.data(),
                                             static_cast<std::uint16_t>(expectedAffiliations2.size()));
    this->writer->setVertexRegionIndices(meshIndex2,
                                         vertexIndex2,
                                         expectedRegionIndices2.data(),
                                         static_cast<std::uint16_t>(expectedRegionIndices2.size()));
    this->writer->clearVertexAffiliations(meshIndex1);
    this->writer->write();
    this->reader->read();
    ASSERT_EQ(this->reader->getMeshCount(), 4U);

    ASSERT_EQ(this->reader->getVertexRegionAffiliation(meshIndex1, vertexIndex1).size(), 0U);
    ASSERT_EQ(this->reader->getVertexRegionIndices(meshIndex1, vertexIndex1).size(), 0U);

    ASSERT_ELEMENTS_EQ(this->reader->getVertexRegionAffiliation(meshIndex2, vertexIndex2),
                       expectedAffiliations2,
                       expectedAffiliations2.size());
    ASSERT_ELEMENTS_EQ(this->reader->getVertexRegionIndices(meshIndex2, vertexIndex2),
                       expectedRegionIndices2,
                       expectedRegionIndices2.size());
}

TYPED_TEST(RegionAffiliationReaderWriterTest, DeleteVertexRegionAffiliations) {

    std::vector<std::uint16_t> expectedRegionIndices1{1U, 3U, 4U};
    std::vector<float> expectedAffiliations1{0.3F, 0.4F, 0.3F};
    std::vector<std::uint16_t> expectedRegionIndices2{0U, 1U, 2U};
    std::vector<float> expectedAffiliations2{0.1F, 0.5F, 0.4F};
    std::uint16_t meshIndex = 3u;
    std::uint32_t vertexIndex1 = 3U;
    std::uint32_t vertexIndex2 = 5U;
    std::uint32_t vertexCount = 6U;

    this->writer->setVertexRegionAffiliation(meshIndex,
                                             vertexIndex1,
                                             expectedAffiliations1.data(),
                                             static_cast<std::uint16_t>(expectedAffiliations1.size()));
    this->writer->setVertexRegionIndices(meshIndex,
                                         vertexIndex1,
                                         expectedRegionIndices1.data(),
                                         static_cast<std::uint16_t>(expectedRegionIndices1.size()));
    this->writer->setVertexRegionAffiliation(meshIndex,
                                             vertexIndex2,
                                             expectedAffiliations2.data(),
                                             static_cast<std::uint16_t>(expectedAffiliations2.size()));
    this->writer->setVertexRegionIndices(meshIndex,
                                         vertexIndex2,
                                         expectedRegionIndices2.data(),
                                         static_cast<std::uint16_t>(expectedRegionIndices2.size()));
    this->writer->deleteVertexAffiliation(meshIndex, vertexIndex1);
    this->writer->write();
    this->reader->read();
    std::uint32_t expectedVertexCount = vertexCount - 1;
    ASSERT_EQ(this->reader->getMeshCount(), 4U);
    if (vertexIndex1 < vertexIndex2) {
        vertexIndex2--;
    }
    ASSERT_EQ(this->reader->getVertexCount(meshIndex), expectedVertexCount);

    ASSERT_ELEMENTS_EQ(this->reader->getVertexRegionAffiliation(meshIndex, vertexIndex2),
                       expectedAffiliations2,
                       expectedAffiliations2.size());
    ASSERT_ELEMENTS_EQ(this->reader->getVertexRegionIndices(meshIndex, vertexIndex2),
                       expectedRegionIndices2,
                       expectedRegionIndices2.size());
}

// The mesh index names the mesh and the vertex index the entry that leaves it: the document is, byte for byte, the one
// of a writer given only the vertices that stay, in their order, beside an untouched neighbouring mesh. A mesh index
// says nothing of a vertex count, so the meshes lie below, at and past it - the one below it first, where an erase at
// the mesh index fails the comparison before it can leave a mesh's entries
TYPED_TEST(RegionAffiliationReaderWriterTest, DeleteVertexAffiliationLeavesTheDocumentOfTheVerticesThatStay) {
    using StreamReaderType = typename TestFixture::TStreamReader;
    using StreamWriterType = typename TestFixture::TStreamWriter;
    const std::uint16_t meshIndices[] = {0u, 3u, 5u};
    const std::uint16_t regionIndices[][2] = {{0u, 1u}, {1u, 0u}, {1u, 1u}};
    const float affiliations[][2] = {{0.25f, 0.75f}, {0.5f, 0.5f}, {0.75f, 0.25f}};
    const std::uint32_t vertexCount = 3u;
    for (const std::uint16_t meshIndex : meshIndices) {
        for (std::uint32_t deleted = 0u; deleted < vertexCount; ++deleted) {
            SCOPED_TRACE(::testing::Message() << "mesh " << meshIndex << ", deleted vertex " << deleted);
            auto actualStream = pma::makeScoped<trio::MemoryStream>();
            auto actualWriter = pma::makeScoped<StreamWriterType>(actualStream.get());
            auto expectedStream = pma::makeScoped<trio::MemoryStream>();
            auto expectedWriter = pma::makeScoped<StreamWriterType>(expectedStream.get());
            actualWriter->setRegionName(1u, "R2");
            expectedWriter->setRegionName(1u, "R2");
            const auto neighbourIndex = static_cast<std::uint16_t>(meshIndex + 1u);
            actualWriter->setVertexRegionIndices(neighbourIndex, 1u, regionIndices[0], 2u);
            actualWriter->setVertexRegionAffiliation(neighbourIndex, 1u, affiliations[0], 2u);
            expectedWriter->setVertexRegionIndices(neighbourIndex, 1u, regionIndices[0], 2u);
            expectedWriter->setVertexRegionAffiliation(neighbourIndex, 1u, affiliations[0], 2u);
            std::uint32_t kept = 0u;
            for (std::uint32_t vertexIndex = 0u; vertexIndex < vertexCount; ++vertexIndex) {
                actualWriter->setVertexRegionIndices(meshIndex, vertexIndex, regionIndices[vertexIndex], 2u);
                actualWriter->setVertexRegionAffiliation(meshIndex, vertexIndex, affiliations[vertexIndex], 2u);
                if (vertexIndex != deleted) {
                    expectedWriter->setVertexRegionIndices(meshIndex, kept, regionIndices[vertexIndex], 2u);
                    expectedWriter->setVertexRegionAffiliation(meshIndex, kept, affiliations[vertexIndex], 2u);
                    ++kept;
                }
            }
            actualWriter->deleteVertexAffiliation(meshIndex, deleted);
            actualWriter->write();
            ASSERT_TRUE(raf::Status::isOk());
            expectedWriter->write();
            ASSERT_TRUE(raf::Status::isOk());
            const auto actual = StreamBytes(actualStream.get());
            const auto expected = StreamBytes(expectedStream.get());
            ASSERT_EQ(actual.size(), expected.size());
            ASSERT_ELEMENTS_EQ(actual, expected, expected.size());

            auto actualReader = pma::makeScoped<StreamReaderType>(actualStream.get());
            actualReader->read();
            ASSERT_TRUE(raf::Status::isOk());
            ASSERT_EQ(actualReader->getVertexCount(meshIndex), vertexCount - 1u);
            for (std::uint32_t vertexIndex = 0u; vertexIndex < (vertexCount - 1u); ++vertexIndex) {
                const std::uint32_t source = (vertexIndex < deleted) ? vertexIndex : (vertexIndex + 1u);
                ASSERT_EQ(actualReader->getVertexRegionIndices(meshIndex, vertexIndex).size(), 2ul);
                ASSERT_ELEMENTS_EQ(actualReader->getVertexRegionIndices(meshIndex, vertexIndex), regionIndices[source], 2ul);
                ASSERT_EQ(actualReader->getVertexRegionAffiliation(meshIndex, vertexIndex).size(), 2ul);
                ASSERT_ELEMENTS_EQ(actualReader->getVertexRegionAffiliation(meshIndex, vertexIndex), affiliations[source], 2ul);
            }
        }
    }
}

// A vertex index past the mesh's vertices, or a mesh index past the meshes, deletes nothing
TYPED_TEST(RegionAffiliationReaderWriterTest, DeleteVertexAffiliationPastTheVerticesOrTheMeshesDeletesNothing) {
    using StreamWriterType = typename TestFixture::TStreamWriter;
    const std::uint16_t regionIndices[] = {0u};
    const float affiliations[][1] = {{0.25f}, {0.5f}};
    auto expectedStream = pma::makeScoped<trio::MemoryStream>();
    auto expectedWriter = pma::makeScoped<StreamWriterType>(expectedStream.get());
    this->writer->setRegionName(0u, "R1");
    expectedWriter->setRegionName(0u, "R1");
    for (std::uint32_t vertexIndex = 0u; vertexIndex < 2u; ++vertexIndex) {
        this->writer->setVertexRegionIndices(1u, vertexIndex, regionIndices, 1u);
        this->writer->setVertexRegionAffiliation(1u, vertexIndex, affiliations[vertexIndex], 1u);
        expectedWriter->setVertexRegionIndices(1u, vertexIndex, regionIndices, 1u);
        expectedWriter->setVertexRegionAffiliation(1u, vertexIndex, affiliations[vertexIndex], 1u);
    }
    this->writer->deleteVertexAffiliation(1u, 2u);
    this->writer->deleteVertexAffiliation(0u, 0u);
    this->writer->deleteVertexAffiliation(2u, 0u);
    this->writer->write();
    ASSERT_TRUE(raf::Status::isOk());
    expectedWriter->write();
    ASSERT_TRUE(raf::Status::isOk());
    const auto actual = StreamBytes(this->stream.get());
    const auto expected = StreamBytes(expectedStream.get());
    ASSERT_EQ(actual.size(), expected.size());
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
}

TYPED_TEST(RegionAffiliationReaderWriterTest, RegionNames) {
    std::vector<std::string> expectedValues{"R1", "R2", "R3"};
    this->writer->setRegionName(0, "R1");
    this->writer->setRegionName(1, "R2");
    this->writer->setRegionName(2, "R3");
    this->writer->write();

    this->reader->read();
    const auto regionCount = this->reader->getRegionCount();
    ASSERT_EQ(regionCount, expectedValues.size());

    for (std::uint16_t i = {}; i < regionCount; ++i) {
        const auto regionName = this->reader->getRegionName(i);
        ASSERT_EQ(regionName, raf::StringView{expectedValues[i]});
    }
}

TYPED_TEST(RegionAffiliationReaderWriterTest, ClearRegionNames) {
    std::vector<std::string> expectedValues{"R1", "R2", "R3"};
    this->writer->setRegionName(0, "R1");
    this->writer->setRegionName(1, "R2");
    this->writer->setRegionName(2, "R3");
    this->writer->clearRegionNames();
    this->writer->write();
    this->reader->read();
    ASSERT_EQ(this->reader->getRegionCount(), 0ul);
}

TYPED_TEST(RegionAffiliationReaderWriterTest, SetFrom) {
    std::vector<std::string> expectedRegionNames{"R1", "R2", "R3", "R3", "R4", "R5"};
    this->writer->setRegionName(0, "R1");
    this->writer->setRegionName(1, "R2");
    this->writer->setRegionName(2, "R3");
    this->writer->setRegionName(3, "R4");
    this->writer->setRegionName(4, "R5");

    std::vector<std::uint16_t> expectedRegionIndices1{1U, 3U, 4U};
    std::vector<float> expectedAffiliations1{0.3F, 0.4F, 0.3F};
    std::vector<std::uint16_t> expectedRegionIndices2{0U, 1U, 2U};
    std::vector<float> expectedAffiliations2{0.1F, 0.5F, 0.4F};
    std::uint16_t meshIndex1 = 0u;
    std::uint16_t meshIndex2 = 3u;
    std::uint32_t vertexIndex1 = 3U;
    std::uint32_t vertexIndex2 = 5U;

    this->writer->setVertexRegionAffiliation(meshIndex1,
                                             vertexIndex1,
                                             expectedAffiliations1.data(),
                                             static_cast<std::uint16_t>(expectedAffiliations1.size()));
    this->writer->setVertexRegionIndices(meshIndex1,
                                         vertexIndex1,
                                         expectedRegionIndices1.data(),
                                         static_cast<std::uint16_t>(expectedRegionIndices1.size()));
    this->writer->setVertexRegionAffiliation(meshIndex2,
                                             vertexIndex2,
                                             expectedAffiliations2.data(),
                                             static_cast<std::uint16_t>(expectedAffiliations2.size()));
    this->writer->setVertexRegionIndices(meshIndex2,
                                         vertexIndex2,
                                         expectedRegionIndices2.data(),
                                         static_cast<std::uint16_t>(expectedRegionIndices2.size()));
    std::vector<std::uint16_t> expectedJointRegionIndices1{1U, 3U, 4U};
    std::vector<float> expectedJointAffiliations1{0.3F, 0.4F, 0.3F};
    std::vector<std::uint16_t> expectedJointRegionIndices2{0U, 1U, 2U};
    std::vector<float> expectedJointAffiliations2{0.1F, 0.5F, 0.4F};
    std::uint16_t jointIndex1 = 3U;
    std::uint16_t jointIndex2 = 5U;

    this->writer->setJointRegionAffiliation(jointIndex1,
                                            expectedJointAffiliations1.data(),
                                            static_cast<std::uint16_t>(expectedJointAffiliations1.size()));
    this->writer->setJointRegionIndices(jointIndex1,
                                        expectedJointRegionIndices1.data(),
                                        static_cast<std::uint16_t>(expectedJointRegionIndices1.size()));
    this->writer->setJointRegionAffiliation(jointIndex2,
                                            expectedJointAffiliations2.data(),
                                            static_cast<std::uint16_t>(expectedJointAffiliations2.size()));
    this->writer->setJointRegionIndices(jointIndex2,
                                        expectedJointRegionIndices2.data(),
                                        static_cast<std::uint16_t>(expectedJointRegionIndices2.size()));

    this->writer->write();
    this->reader->read();

    using StreamWriterType = typename TestFixture::TStreamWriter;
    auto actualStream = pma::makeScoped<trio::MemoryStream>();
    auto actualWriter = pma::makeScoped<StreamWriterType>(actualStream.get());
    actualWriter->setFrom(this->reader.get());
    actualWriter->write();
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wuseless-cast"
#endif
    const auto expectedStreamSize = static_cast<std::size_t>(this->stream->size());
    ASSERT_EQ(static_cast<std::size_t>(actualStream->size()), expectedStreamSize);
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic pop
#endif

    std::vector<char> expectedValues{};
    std::vector<char> actualValues{};
    actualValues.resize(expectedStreamSize);
    expectedValues.resize(expectedStreamSize);

    actualStream->seek(0u);
    this->stream->seek(0u);

    actualStream->read(actualValues.data(), expectedStreamSize);
    this->stream->read(expectedValues.data(), expectedStreamSize);

    ASSERT_ELEMENTS_EQ(actualValues, expectedValues, expectedStreamSize);
}

// getAt asks its table for one entry more than the index and hands back the entry there, up to the value below the
// largest of the index type; given the largest it asks for nothing, reads nothing and hands back nothing
TEST(WriterImplTest, GetAtRefusesOnlyTheLargestValueOfItsIndexType) {
    const std::uint16_t lastJointIndex = 0xFFFEu;
    GrowthRecorder<int> joints{};
    ASSERT_EQ(raf::getAt(joints, lastJointIndex), &joints.element);
    ASSERT_EQ(joints.requested, 0xFFFFul);
    ASSERT_EQ(joints.accessed, 0xFFFEul);

    const std::uint16_t largestJointIndex = 0xFFFFu;
    GrowthRecorder<int> noJoint{};
    ASSERT_TRUE(raf::getAt(noJoint, largestJointIndex) == nullptr);
    ASSERT_EQ(noJoint.calls, 0ul);

    const std::uint32_t lastVertexIndex = 0xFFFFFFFEu;
    GrowthRecorder<int> vertices{};
    ASSERT_EQ(raf::getAt(vertices, lastVertexIndex), &vertices.element);
    ASSERT_EQ(vertices.requested, 0xFFFFFFFFul);
    ASSERT_EQ(vertices.accessed, 0xFFFFFFFEul);

    const std::uint32_t largestVertexIndex = 0xFFFFFFFFu;
    GrowthRecorder<int> noVertex{};
    ASSERT_TRUE(raf::getAt(noVertex, largestVertexIndex) == nullptr);
    ASSERT_EQ(noVertex.calls, 0ul);
}

// The entry of a table inside a table is refused before either table is asked anything, whichever index is the largest,
// both included
TEST(WriterImplTest, GetAtJudgesBothIndicesAheadOfEitherTable) {
    const std::uint16_t meshIndex = 3u;
    const std::uint16_t largestMeshIndex = 0xFFFFu;
    const std::uint32_t vertexIndex = 5u;
    const std::uint32_t largestVertexIndex = 0xFFFFFFFFu;
    GrowthRecorder<GrowthRecorder<int>> meshes{};
    ASSERT_TRUE(raf::getAt(meshes, meshIndex, largestVertexIndex) == nullptr);
    ASSERT_TRUE(raf::getAt(meshes, largestMeshIndex, vertexIndex) == nullptr);
    ASSERT_TRUE(raf::getAt(meshes, largestMeshIndex, largestVertexIndex) == nullptr);
    ASSERT_EQ(meshes.calls, 0ul);
    ASSERT_EQ(meshes.element.calls, 0ul);

    ASSERT_EQ(raf::getAt(meshes, meshIndex, vertexIndex), &meshes.element.element);
    ASSERT_EQ(meshes.requested, 4ul);
    ASSERT_EQ(meshes.accessed, 3ul);
    ASSERT_EQ(meshes.element.requested, 6ul);
    ASSERT_EQ(meshes.element.accessed, 5ul);
}

// The largest value of a 16-bit index - a joint, a mesh or a region index - names no entry
TYPED_TEST(RegionAffiliationReaderWriterTest, SetterGivenTheLargestSixteenBitIndexChangesNothing) {
    using StreamWriterType = typename TestFixture::TStreamWriter;
    const std::uint16_t regionIndices[] = {0u};
    const float affiliations[] = {1.0f};
    const std::uint16_t largest = 0xFFFFu;
    ExpectSettersChangeNothing<StreamWriterType>({
        [&](StreamWriterType* target) { target->setJointRegionIndices(largest, regionIndices, 1u); },
        [&](StreamWriterType* target) { target->setJointRegionAffiliation(largest, affiliations, 1u); },
        [&](StreamWriterType* target) { target->setVertexRegionIndices(largest, 0u, regionIndices, 1u); },
        [&](StreamWriterType* target) { target->setVertexRegionAffiliation(largest, 0u, affiliations, 1u); },
        [&](StreamWriterType* target) { target->setRegionName(largest, "R65535"); },
    });
}

// The largest value of the 32-bit vertex index names no entry, in a mesh that holds vertices and in a mesh past the
// meshes: no mesh is added for it
TYPED_TEST(RegionAffiliationReaderWriterTest, VertexSetterGivenTheLargestVertexIndexChangesNothing) {
    using StreamWriterType = typename TestFixture::TStreamWriter;
    const std::uint16_t regionIndices[] = {0u};
    const float affiliations[] = {1.0f};
    const std::uint32_t largest = 0xFFFFFFFFu;
    // No machine holds the table of that index: the setters are given it only once getAt is seen to refuse it ahead
    // of either table
    const std::uint16_t meshIndex = 0u;
    GrowthRecorder<GrowthRecorder<int>> probe{};
    ASSERT_TRUE(raf::getAt(probe, meshIndex, largest) == nullptr);
    ASSERT_EQ(probe.calls, 0ul);
    ASSERT_EQ(probe.element.calls, 0ul);
    ExpectSettersChangeNothing<StreamWriterType>({
        [&](StreamWriterType* target) { target->setVertexRegionIndices(0u, largest, regionIndices, 1u); },
        [&](StreamWriterType* target) { target->setVertexRegionAffiliation(0u, largest, affiliations, 1u); },
        [&](StreamWriterType* target) { target->setVertexRegionIndices(3u, largest, regionIndices, 1u); },
        [&](StreamWriterType* target) { target->setVertexRegionAffiliation(3u, largest, affiliations, 1u); },
    });
}

TEST(RegionAffiliationBinaryStreamReaderTest, ContainerLengthBeyondStreamRefused) {
    // Every container length in the binary format is read and allocated for before any validation runs, so a stream
    // a few dozen bytes long can declare a multi-GB container. The stream opens with 3 signature bytes and 4 version
    // bytes, then the vertexRegions length as a big-endian uint32_t: claim 65541 meshes, more than the stream has
    // bytes. The reader must refuse the file as invalid data and keep none of it. (A length in the billions would
    // show the same refusal, but on a machine with enough memory the unbounded reader survives that allocation
    // too, so the count is kept small enough that what differs is the verdict, not whether the process dies.)
    auto stream = pma::makeScoped<trio::MemoryStream>();
    auto writer = pma::makeScoped<raf::RegionAffiliationBinaryStreamWriter>(stream.get());
    writer->setRegionName(0u, "R1");
    const std::uint16_t regionIndices[] = {0u};
    const float affiliations[] = {1.0f};
    writer->setVertexRegionIndices(0u, 0u, regionIndices, 1u);
    writer->setVertexRegionAffiliation(0u, 0u, affiliations, 1u);
    writer->write();
    ASSERT_GT(stream->size(), 11u);
    ASSERT_LT(stream->size(), 65541u);

    const char oversized[] = {0, 1, 0, 5};
    stream->seek(7u);
    stream->write(oversized, sizeof(oversized));
    stream->seek(0u);

    auto reader = pma::makeScoped<raf::RegionAffiliationBinaryStreamReader>(stream.get());
    reader->read();
    ASSERT_EQ(raf::Status::get(), raf::RegionAffiliationStreamReader::InvalidDataError);
    ASSERT_EQ(reader->getMeshCount(), 0u);
}

TEST(RegionAffiliationBinaryStreamReaderTest, TruncatedStreamRefused) {
    // The last two bytes fall inside the trailing marker, which no other gate inspects, so only the archive seeing the
    // read come up short refuses the file.
    auto stream = pma::makeScoped<trio::MemoryStream>();
    auto writer = pma::makeScoped<raf::RegionAffiliationBinaryStreamWriter>(stream.get());
    writer->setRegionName(0u, "R1");
    const std::uint16_t regionIndices[] = {0u};
    const float affiliations[] = {1.0f};
    writer->setVertexRegionIndices(0u, 0u, regionIndices, 1u);
    writer->setVertexRegionAffiliation(0u, 0u, affiliations, 1u);
    writer->write();
    ASSERT_TRUE(raf::Status::isOk());

    const auto bytes = StreamBytes(stream.get());
    auto truncated = pma::makeScoped<trio::MemoryStream>();
    truncated->write(bytes.data(), bytes.size() - 2ul);

    auto reader = pma::makeScoped<raf::RegionAffiliationBinaryStreamReader>(truncated.get());
    reader->read();
    ASSERT_EQ(raf::Status::get(), raf::RegionAffiliationStreamReader::InvalidDataError);

    auto whole = pma::makeScoped<raf::RegionAffiliationBinaryStreamReader>(stream.get());
    whole->read();
    ASSERT_TRUE(raf::Status::isOk());
}

TEST(RegionAffiliationJSONStreamReaderTest, TruncatedStreamRefused) {
    // A document cut inside its closing tokens runs the archive out of tokens, which only its own verdict reports
    auto stream = pma::makeScoped<trio::MemoryStream>();
    auto writer = pma::makeScoped<raf::RegionAffiliationJSONStreamWriter>(stream.get());
    writer->setRegionName(0u, "R1");
    const std::uint16_t regionIndices[] = {0u};
    const float affiliations[] = {1.0f};
    writer->setVertexRegionIndices(0u, 0u, regionIndices, 1u);
    writer->setVertexRegionAffiliation(0u, 0u, affiliations, 1u);
    writer->write();
    ASSERT_TRUE(raf::Status::isOk());

    const auto bytes = StreamBytes(stream.get());
    auto truncated = pma::makeScoped<trio::MemoryStream>();
    truncated->write(bytes.data(), bytes.size() - 2ul);

    auto reader = pma::makeScoped<raf::RegionAffiliationJSONStreamReader>(truncated.get());
    reader->read();
    ASSERT_EQ(raf::Status::get(), raf::RegionAffiliationStreamReader::InvalidDataError);
}

// A cut header is reported as the mismatch it reads as, not as a truncation. The 3 signature bytes are judged first.
// The version is pre-initialised to the supported 1.1 and a short read assigns the bytes it delivered: a cut that
// delivers none of the generation's 2 bytes leaves it supported and the archive's short read is the verdict, one that
// delivers one of them changes the generation, which is judged before the archive, and a cut inside the minor version
// leaves 1.0 or 1.1, both supported, so from the fifth byte on the archive's short read is the verdict
TEST(RegionAffiliationBinaryStreamReaderTest, EveryStrictPrefixIsRefusedAsTheHeaderFieldItEndsInside) {
    auto stream = pma::makeScoped<trio::MemoryStream>();
    auto writer = pma::makeScoped<raf::RegionAffiliationBinaryStreamWriter>(stream.get());
    writer->setRegionName(0u, "R1");
    writer->write();
    ASSERT_TRUE(raf::Status::isOk());

    const auto bytes = StreamBytes(stream.get());
    constexpr std::size_t signatureEnd = 3ul;
    constexpr std::size_t generationCut = 4ul;
    constexpr std::size_t headerEnd = 7ul;
    ASSERT_GT(bytes.size(), headerEnd);
    for (std::size_t length = 0ul; length < bytes.size(); ++length) {
        auto truncated = pma::makeScoped<trio::MemoryStream>();
        truncated->write(bytes.data(), length);
        auto reader = pma::makeScoped<raf::RegionAffiliationBinaryStreamReader>(truncated.get());
        reader->read();
        const sc::StatusCode& expected = (length < signatureEnd)     ? raf::RegionAffiliationStreamReader::SignatureMismatchError
                                         : (length == generationCut) ? raf::RegionAffiliationStreamReader::VersionMismatchError
                                                                     : raf::RegionAffiliationStreamReader::InvalidDataError;
        ASSERT_EQ(raf::Status::get(), expected) << "prefix length " << length;
    }
}

TEST(RegionAffiliationJSONStreamReaderTest, EveryStrictPrefixIsRefusedAsTheHeaderFieldItEndsInside) {
    // The signature is read once its third character is, closing quote or not: a shorter prefix is judged by the signature
    // it does not have. A number token is committed whole or not at all, so no cut changes the pre-initialised version
    // and a longer prefix is judged by the archive that ran out of tokens
    auto stream = pma::makeScoped<trio::MemoryStream>();
    auto writer = pma::makeScoped<raf::RegionAffiliationJSONStreamWriter>(stream.get());
    writer->setRegionName(0u, "R1");
    writer->write();
    ASSERT_TRUE(raf::Status::isOk());

    const auto bytes = StreamBytes(stream.get());
    const std::string text(bytes.data(), bytes.size());
    const std::string signatureText{"[\"R\", \"A\", \"F\"]"};
    const std::size_t signatureValue = text.find(signatureText);
    ASSERT_NE(signatureValue, std::string::npos);
    const std::size_t signatureRead = signatureValue + signatureText.size() - 2ul;
    for (std::size_t length = 0ul; length < bytes.size(); ++length) {
        auto truncated = pma::makeScoped<trio::MemoryStream>();
        truncated->write(bytes.data(), length);
        auto reader = pma::makeScoped<raf::RegionAffiliationJSONStreamReader>(truncated.get());
        reader->read();
        const auto expected = (length < signatureRead) ? raf::RegionAffiliationStreamReader::SignatureMismatchError
                                                       : raf::RegionAffiliationStreamReader::InvalidDataError;
        ASSERT_EQ(raf::Status::get(), expected) << "prefix length " << length;
    }
}

TEST(RegionAffiliationBinaryStreamReaderTest, EmptyStreamRefused) {
    // An empty stream is judged by the signature it does not have, not as a truncation
    auto stream = pma::makeScoped<trio::MemoryStream>();
    auto reader = pma::makeScoped<raf::RegionAffiliationBinaryStreamReader>(stream.get());
    reader->read();
    ASSERT_EQ(raf::Status::get(), raf::RegionAffiliationStreamReader::SignatureMismatchError);
}

// A table of 65535 entries, the longest its 16-bit count states, is read whole; one of 65536, which no writer builds,
// is refused. The longer document is laid out by hand, by the layout that equals the writer's bytes at 65535.
TYPED_TEST(RegionAffiliationReaderWriterTest, JointTableLongerThanItsCountNamesIsRefused) {
    using StreamReaderType = typename TestFixture::TStreamReader;
    const std::uint16_t regionIndices[] = {0u};
    const float affiliations[] = {1.0f};
    this->writer->setRegionName(0u, "R1");
    this->writer->setJointRegionIndices(65534u, regionIndices, 1u);
    this->writer->setJointRegionAffiliation(65534u, affiliations, 1u);
    this->writer->write();
    this->reader->read();
    ASSERT_TRUE(raf::Status::isOk());
    ASSERT_EQ(this->reader->getJointCount(), 65535u);
    ASSERT_EQ(this->reader->getJointRegionIndices(65534u).size(), 1ul);
    ASSERT_EQ(this->reader->getJointRegionAffiliation(65534u).size(), 1ul);
    ASSERT_ELEMENTS_EQ(this->reader->getJointRegionIndices(65534u), regionIndices, 1ul);
    ASSERT_ELEMENTS_EQ(this->reader->getJointRegionAffiliation(65534u), affiliations, 1ul);

    ASSERT_EQ(StreamBytes(this->stream.get()), DocumentBytes(this->writer.get(), 0u, 65535u, 1u, "R1"));

    const auto longerBytes = DocumentBytes(this->writer.get(), 0u, 65536u, 1u, "R1");
    auto longerStream = pma::makeScoped<trio::MemoryStream>();
    longerStream->write(longerBytes.data(), longerBytes.size());
    auto longerReader = pma::makeScoped<StreamReaderType>(longerStream.get());
    longerReader->read();
    ASSERT_EQ(raf::Status::get(), raf::RegionAffiliationStreamReader::InvalidDataError);
}

TYPED_TEST(RegionAffiliationReaderWriterTest, MeshTableLongerThanItsCountNamesIsRefused) {
    using StreamReaderType = typename TestFixture::TStreamReader;
    const std::uint16_t regionIndices[] = {0u};
    const float affiliations[] = {1.0f};
    this->writer->setRegionName(0u, "R1");
    this->writer->setVertexRegionIndices(65534u, 0u, regionIndices, 1u);
    this->writer->setVertexRegionAffiliation(65534u, 0u, affiliations, 1u);
    this->writer->write();
    this->reader->read();
    ASSERT_TRUE(raf::Status::isOk());
    ASSERT_EQ(this->reader->getMeshCount(), 65535u);
    ASSERT_EQ(this->reader->getVertexCount(65534u), 1u);
    ASSERT_EQ(this->reader->getVertexRegionIndices(65534u, 0u).size(), 1ul);
    ASSERT_EQ(this->reader->getVertexRegionAffiliation(65534u, 0u).size(), 1ul);
    ASSERT_ELEMENTS_EQ(this->reader->getVertexRegionIndices(65534u, 0u), regionIndices, 1ul);
    ASSERT_ELEMENTS_EQ(this->reader->getVertexRegionAffiliation(65534u, 0u), affiliations, 1ul);

    ASSERT_EQ(StreamBytes(this->stream.get()), DocumentBytes(this->writer.get(), 65535u, 0u, 1u, "R1"));

    const auto longerBytes = DocumentBytes(this->writer.get(), 65536u, 0u, 1u, "R1");
    auto longerStream = pma::makeScoped<trio::MemoryStream>();
    longerStream->write(longerBytes.data(), longerBytes.size());
    auto longerReader = pma::makeScoped<StreamReaderType>(longerStream.get());
    longerReader->read();
    ASSERT_EQ(raf::Status::get(), raf::RegionAffiliationStreamReader::InvalidDataError);
}

TYPED_TEST(RegionAffiliationReaderWriterTest, RegionTableLongerThanItsCountNamesIsRefused) {
    using StreamReaderType = typename TestFixture::TStreamReader;
    const std::string lastName{"R65534"};
    this->writer->setRegionName(65534u, lastName.c_str());
    this->writer->write();
    this->reader->read();
    ASSERT_TRUE(raf::Status::isOk());
    ASSERT_EQ(this->reader->getRegionCount(), 65535u);
    ASSERT_EQ(this->reader->getRegionName(65534u), raf::StringView{lastName});

    ASSERT_EQ(StreamBytes(this->stream.get()), DocumentBytes(this->writer.get(), 0u, 0u, 65535u, lastName));

    const auto longerBytes = DocumentBytes(this->writer.get(), 0u, 0u, 65536u, "R65535");
    auto longerStream = pma::makeScoped<trio::MemoryStream>();
    longerStream->write(longerBytes.data(), longerBytes.size());
    auto longerReader = pma::makeScoped<StreamReaderType>(longerStream.get());
    longerReader->read();
    ASSERT_EQ(raf::Status::get(), raf::RegionAffiliationStreamReader::InvalidDataError);
}

// An entry of 65535 region affiliations, the longest the writer's 16-bit count states, is read whole; one of 65536,
// which no writer builds, is refused. The document is laid out by hand and equals the writer's bytes at 65535.
TEST(RegionAffiliationBinaryStreamReaderTest, EntryLongerThanItsCountNamesIsRefused) {
    const std::vector<std::uint16_t> regionIndices(65535ul, std::uint16_t{});
    const std::vector<float> affiliations(65535ul, 1.0f);
    auto stream = pma::makeScoped<trio::MemoryStream>();
    auto writer = pma::makeScoped<raf::RegionAffiliationBinaryStreamWriter>(stream.get());
    writer->setRegionName(0u, "R1");
    writer->setJointRegionIndices(0u, regionIndices.data(), 65535u);
    writer->setJointRegionAffiliation(0u, affiliations.data(), 65535u);
    writer->write();
    ASSERT_TRUE(raf::Status::isOk());
    ASSERT_EQ(StreamBytes(stream.get()), DocumentBytes(writer.get(), 0u, 1u, 1u, "R1", 65535u));

    auto reader = pma::makeScoped<raf::RegionAffiliationBinaryStreamReader>(stream.get());
    reader->read();
    ASSERT_TRUE(raf::Status::isOk());
    ASSERT_EQ(reader->getJointRegionIndices(0u).size(), 65535ul);
    ASSERT_EQ(reader->getJointRegionAffiliation(0u).size(), 65535ul);

    const auto longerBytes = DocumentBytes(writer.get(), 0u, 1u, 1u, "R1", 65536u);
    auto longerStream = pma::makeScoped<trio::MemoryStream>();
    longerStream->write(longerBytes.data(), longerBytes.size());
    auto longerReader = pma::makeScoped<raf::RegionAffiliationBinaryStreamReader>(longerStream.get());
    longerReader->read();
    ASSERT_EQ(raf::Status::get(), raf::RegionAffiliationStreamReader::InvalidDataError);
}

TYPED_TEST(RegionAffiliationReaderWriterTest, FileStreamBytesMatchMemoryStream) {
    const std::uint16_t regionIndices[] = {0u, 1u};
    const float affiliations[] = {0.25f, 0.75f};
    this->writer->setRegionName(0u, "R1");
    this->writer->setRegionName(1u, "R2");
    this->writer->setVertexRegionIndices(0u, 0u, regionIndices, 2u);
    this->writer->setVertexRegionAffiliation(0u, 0u, affiliations, 2u);
    this->writer->setJointRegionIndices(0u, regionIndices, 2u);
    this->writer->setJointRegionAffiliation(0u, affiliations, 2u);
    this->writer->write();
    ASSERT_TRUE(raf::Status::isOk());

    using StreamWriterType = typename TestFixture::TStreamWriter;
    using StreamReaderType = typename TestFixture::TStreamReader;
    {
        auto file = pma::makeScoped<trio::FileStream>(TestFileName(), trio::AccessMode::Write, trio::OpenMode::Binary);
        auto fileWriter = pma::makeScoped<StreamWriterType>(file.get());
        this->reader->read();
        ASSERT_TRUE(raf::Status::isOk());
        fileWriter->setFrom(this->reader.get());
        fileWriter->write();
        ASSERT_TRUE(raf::Status::isOk());
    }

    const auto expected = StreamBytes(this->stream.get());
    const auto actual = FileBytes(TestFileName());
    ASSERT_EQ(actual.size(), expected.size());
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());

    auto file = pma::makeScoped<trio::FileStream>(TestFileName(), trio::AccessMode::Read, trio::OpenMode::Binary);
    auto fileReader = pma::makeScoped<StreamReaderType>(file.get());
    fileReader->read();
    ASSERT_TRUE(raf::Status::isOk());
    ASSERT_EQ(fileReader->getRegionCount(), 2u);
    const std::string secondRegion{"R2"};
    ASSERT_EQ(fileReader->getRegionName(1u), raf::StringView{secondRegion});
    ASSERT_EQ(fileReader->getVertexRegionAffiliation(0u, 0u).size(), 2ul);
    ASSERT_ELEMENTS_EQ(fileReader->getVertexRegionAffiliation(0u, 0u), affiliations, 2u);
    ASSERT_EQ(fileReader->getJointRegionIndices(0u).size(), 2ul);
    ASSERT_ELEMENTS_EQ(fileReader->getJointRegionIndices(0u), regionIndices, 2u);
}

TYPED_TEST(RegionAffiliationReaderWriterTest, OpenRefusedIsIOError) {
    using StreamWriterType = typename TestFixture::TStreamWriter;
    using StreamReaderType = typename TestFixture::TStreamReader;

    auto missing = pma::makeScoped<trio::FileStream>(TestFileName(), trio::AccessMode::Read, trio::OpenMode::Binary);
    auto missingReader = pma::makeScoped<StreamReaderType>(missing.get());
    missingReader->read();
    ASSERT_EQ(raf::Status::get(), raf::RegionAffiliationStreamReader::IOError);
    ASSERT_STREQ(raf::Status::get().message, trio::statusName(trio::Status::OpenFailed));

    // The refusal needs the directory absent: an empty one left behind is removed, one holding files fails here, not
    // as a misleading verdict below
    const char* const missingDirectory = "RAF_Test_Missing_Directory";
    ASSERT_TRUE((removeDirectory(missingDirectory) == 0) || (errno == ENOENT)) << missingDirectory;
    auto unreachable = pma::makeScoped<trio::FileStream>("RAF_Test_Missing_Directory/RAF_Test_FileName.raf",
                                                         trio::AccessMode::Write,
                                                         trio::OpenMode::Binary);
    auto unreachableWriter = pma::makeScoped<StreamWriterType>(unreachable.get());
    unreachableWriter->write();
    ASSERT_EQ(raf::Status::get(), raf::RegionAffiliationStreamWriter::IOError);
    ASSERT_STREQ(raf::Status::get().message, trio::statusName(trio::Status::OpenFailed));
}

TYPED_TEST(RegionAffiliationReaderWriterTest, AlreadyOpenStreamRefusedAndLeftOpen) {
    // An open the reader or writer did not perform is not theirs to close
    using StreamWriterType = typename TestFixture::TStreamWriter;
    using StreamReaderType = typename TestFixture::TStreamReader;
    {
        std::ofstream file{TestFileName(), std::ios_base::binary};
        file.write("RAF", 3);
    }
    const auto before = FileBytes(TestFileName());

    auto file = pma::makeScoped<trio::FileStream>(TestFileName(), trio::AccessMode::ReadWrite, trio::OpenMode::Binary);
    ASSERT_TRUE(file->open());

    auto openReader = pma::makeScoped<StreamReaderType>(file.get());
    openReader->read();
    ASSERT_EQ(raf::Status::get(), raf::RegionAffiliationStreamReader::IOError);
    ASSERT_STREQ(raf::Status::get().message, trio::statusName(trio::Status::AlreadyOpen));
    ASSERT_EQ(file->open().status, trio::Status::AlreadyOpen);
    ASSERT_EQ(file->tell(), 0ul);

    auto openWriter = pma::makeScoped<StreamWriterType>(file.get());
    openWriter->setRegionName(0u, "R1");
    openWriter->write();
    ASSERT_EQ(raf::Status::get(), raf::RegionAffiliationStreamWriter::IOError);
    ASSERT_STREQ(raf::Status::get().message, trio::statusName(trio::Status::AlreadyOpen));
    ASSERT_EQ(file->open().status, trio::Status::AlreadyOpen);
    ASSERT_EQ(file->tell(), 0ul);

    ASSERT_TRUE(file->close());
    const auto after = FileBytes(TestFileName());
    ASSERT_EQ(after.size(), before.size());
    ASSERT_ELEMENTS_EQ(after, before, before.size());
}

TYPED_TEST(RegionAffiliationReaderWriterTest, ReaderReadsOnceTheCallerClosesTheStreamItsFirstReadFoundOpen) {
    using StreamWriterType = typename TestFixture::TStreamWriter;
    using StreamReaderType = typename TestFixture::TStreamReader;
    {
        auto file = pma::makeScoped<trio::FileStream>(TestFileName(), trio::AccessMode::Write, trio::OpenMode::Binary);
        auto fileWriter = pma::makeScoped<StreamWriterType>(file.get());
        fileWriter->setRegionName(0u, "R1");
        fileWriter->write();
        ASSERT_TRUE(raf::Status::isOk());
    }
    auto file = pma::makeScoped<trio::FileStream>(TestFileName(), trio::AccessMode::Read, trio::OpenMode::Binary);
    ASSERT_TRUE(file->open());
    auto fileReader = pma::makeScoped<StreamReaderType>(file.get());
    fileReader->read();
    ASSERT_EQ(raf::Status::get(), raf::RegionAffiliationStreamReader::IOError);
    ASSERT_TRUE(file->close());

    fileReader->read();
    ASSERT_TRUE(raf::Status::isOk());
    ASSERT_EQ(fileReader->getRegionCount(), 1u);
}

TYPED_TEST(RegionAffiliationReaderWriterTest, WriterWritesOnceTheCallerClosesTheStreamItsFirstWriteFoundOpen) {
    using StreamWriterType = typename TestFixture::TStreamWriter;
    using StreamReaderType = typename TestFixture::TStreamReader;
    auto file = pma::makeScoped<trio::FileStream>(TestFileName(), trio::AccessMode::Write, trio::OpenMode::Binary);
    ASSERT_TRUE(file->open());
    auto fileWriter = pma::makeScoped<StreamWriterType>(file.get());
    fileWriter->setRegionName(0u, "R1");
    fileWriter->write();
    ASSERT_EQ(raf::Status::get(), raf::RegionAffiliationStreamWriter::IOError);
    ASSERT_TRUE(file->close());

    fileWriter->write();
    ASSERT_TRUE(raf::Status::isOk());
    auto readBack = pma::makeScoped<trio::FileStream>(TestFileName(), trio::AccessMode::Read, trio::OpenMode::Binary);
    auto fileReader = pma::makeScoped<StreamReaderType>(readBack.get());
    fileReader->read();
    ASSERT_TRUE(raf::Status::isOk());
    ASSERT_EQ(fileReader->getRegionCount(), 1u);
}

TYPED_TEST(RegionAffiliationReaderWriterTest, ReadFromWriteOnlyStreamIsIOError) {
    using StreamReaderType = typename TestFixture::TStreamReader;
    auto file = pma::makeScoped<trio::FileStream>(TestFileName(), trio::AccessMode::Write, trio::OpenMode::Binary);
    auto writeOnlyReader = pma::makeScoped<StreamReaderType>(file.get());
    writeOnlyReader->read();
    ASSERT_EQ(raf::Status::get(), raf::RegionAffiliationStreamReader::IOError);
    ASSERT_STREQ(raf::Status::get().message, trio::statusName(trio::Status::NotReadable));
}

TYPED_TEST(RegionAffiliationReaderWriterTest, WriteIntoReadOnlyStreamIsIOError) {
    using StreamWriterType = typename TestFixture::TStreamWriter;
    {
        std::ofstream file{TestFileName(), std::ios_base::binary};
        file.write("RAF", 3);
    }
    const auto before = FileBytes(TestFileName());
    ASSERT_EQ(before.size(), 3ul);

    auto file = pma::makeScoped<trio::FileStream>(TestFileName(), trio::AccessMode::Read, trio::OpenMode::Binary);
    auto readOnlyWriter = pma::makeScoped<StreamWriterType>(file.get());
    readOnlyWriter->setRegionName(0u, "R1");
    readOnlyWriter->write();
    ASSERT_EQ(raf::Status::get(), raf::RegionAffiliationStreamWriter::IOError);
    ASSERT_STREQ(raf::Status::get().message, trio::statusName(trio::Status::NotWritable));

    const auto after = FileBytes(TestFileName());
    ASSERT_EQ(after.size(), before.size());
    ASSERT_ELEMENTS_EQ(after, before, before.size());
}

#ifdef _MSC_VER
    #pragma warning(pop)
#endif
