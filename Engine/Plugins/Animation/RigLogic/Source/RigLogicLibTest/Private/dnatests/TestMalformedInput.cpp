// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnatests/Defs.h"
#include "dnatests/Fixturesv21.h"
#include "dnatests/Fixturesv28.h"

#include "dna/BinaryStreamReader.h"
#include "dna/BinaryStreamWriter.h"
#include "dna/DNA.h"
#include "dna/LODConstraint.h"
#include "dna/StreamReader.h"
#include "dna/stream/FilteredBinaryInputArchive.h"
#include "dna/types/Aliases.h"

#include <pma/resources/AlignedMemoryResource.h>
#include <status/Provider.h>
#include <terse/archives/binary/OutputArchive.h>
#include <trio/utils/FailurePreservingStreamWrapper.h>

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string>
#include <thread>
#include <vector>
#ifndef _WIN32
    #include <csignal>
    #include <unistd.h>
#endif
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace {

class MalformedInputTest : public ::testing::Test {
protected:
    void SetUp() override {
        sc::StatusProvider::reset();
    }

    void TearDown() override {
        sc::StatusProvider::reset();
    }
};

}  // namespace

TEST_F(MalformedInputTest, SignatureMismatchSetsError) {
    auto bytes = dna::RawV21::getBytes();
    // Corrupt the 3-byte "DNA" signature (bytes 0-2)
    bytes[0] = 0x00;
    bytes[1] = 0x00;
    bytes[2] = 0x00;

    auto stream = pma::makeScoped<trio::MemoryStream>();
    stream->write(bytes.data(), bytes.size());
    stream->seek(0);
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(stream.get());
    reader->read();

    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::SignatureMismatchError.code);
}

TEST_F(MalformedInputTest, UnsupportedGenerationOnV21FormatSetsVersionMismatchError) {
    // Mutate a v21 fixture to have generation=99. Dispatcher falls through to v27 serializer
    // (IndexTable format), which misreads the SectionLookupTable as an IndexTable with
    // 0x27=39 entries, then seeks 624 bytes past EOF -> OutOfBounds. The version is judged
    // before the archive, so the unsupported generation is the diagnosis, not the misread.
    auto bytes = dna::RawV21::getBytes();
    bytes[3] = 0x00;
    bytes[4] = 0x63;  // generation = 99

    auto stream = pma::makeScoped<trio::MemoryStream>();
    stream->write(bytes.data(), bytes.size());
    stream->seek(0);
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(stream.get());
    reader->read();

    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::VersionMismatchError.code);
}

TEST_F(MalformedInputTest, VersionMismatchSetsError) {
    // Minimal v22+ format DNA: signature + generation=99 (unsupported) + IndexTable(0 entries),
    // so the archive reads cleanly and the version alone is what refuses it: supported() ==
    // (generation == 2) -> false.
    const std::vector<char> bytes = {
        '\x44',
        '\x4E',
        '\x41',  // "DNA" signature
        '\x00',
        '\x63',  // generation = 99 (unsupported)
        '\x00',
        '\x01',  // version = 1
        '\x00',
        '\x00',
        '\x00',
        '\x00'  // IndexTable: 0 entries
    };

    auto stream = pma::makeScoped<trio::MemoryStream>();
    stream->write(bytes.data(), bytes.size());
    stream->seek(0);
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(stream.get());
    reader->read();

    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::VersionMismatchError.code);
}

TEST_F(MalformedInputTest, OversizedIndexTableCountSetsInvalidDataError) {
    // v22+ format, IndexTable entry count = 0xFFFFFFFF.
    // boundSize() fires before any allocation attempt: malformed=true -> InvalidDataError.
    const std::vector<char> bytes = {
        '\x44',
        '\x4E',
        '\x41',  // "DNA" signature
        '\x00',
        '\x02',  // generation = 2
        '\x00',
        '\x02',  // version = 2 (v22)
        '\xFF',
        '\xFF',
        '\xFF',
        '\xFF'  // IndexTable: 0xFFFFFFFF entries
    };

    auto stream = pma::makeScoped<trio::MemoryStream>();
    stream->write(bytes.data(), bytes.size());
    stream->seek(0);
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(stream.get());
    reader->read();

    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
}

TEST_F(MalformedInputTest, IndexTableEntryWithOffsetPastEOFSetsInvalidDataError) {
    // v22+ format, one IndexTable entry whose offset field = 0xDEADBEEF.
    // After reading the IndexTable, Layer::serialize calls proxy(index->offset) which
    // seeks to 0xDEADBEEF on a 27-byte stream -> OutOfBounds -> archive.isOk()=false -> InvalidDataError.
    const std::vector<char> bytes = {
        '\x44',
        '\x4E',
        '\x41',  // "DNA" signature
        '\x00',
        '\x02',  // generation = 2
        '\x00',
        '\x02',  // version = 2 (v22)
        '\x00',
        '\x00',
        '\x00',
        '\x01',  // IndexTable: 1 entry
        // Index entry (id + version + offset + size, each uint32 big-endian):
        '\xDE',
        '\xAD',
        '\xBE',
        '\xEF',  // id
        '\x00',
        '\x00',
        '\x00',
        '\x00',  // entry version
        '\xDE',
        '\xAD',
        '\xBE',
        '\xEF',  // offset = 0xDEADBEEF (past EOF)
        '\x00',
        '\x00',
        '\x00',
        '\x04'  // size = 4
    };

    auto stream = pma::makeScoped<trio::MemoryStream>();
    stream->write(bytes.data(), bytes.size());
    stream->seek(0);
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(stream.get());
    reader->read();

    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
}

TEST_F(MalformedInputTest, OversizedContainerSetsInvalidDataError) {
    auto bytes = dna::RawV21::getBytes();
    // Replace the name string length field at the start of the descriptor (offset 0x27)
    // with 0xFFFFFFFF. Exceeds stream->size() -> boundSize() sets malformed=true.
    const std::size_t descriptorOffset = 0x27;
    bytes[descriptorOffset + 0] = '\xFF';
    bytes[descriptorOffset + 1] = '\xFF';
    bytes[descriptorOffset + 2] = '\xFF';
    bytes[descriptorOffset + 3] = '\xFF';

    auto stream = pma::makeScoped<trio::MemoryStream>();
    stream->write(bytes.data(), bytes.size());
    stream->seek(0);
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(stream.get());
    reader->read();

    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
}

TEST_F(MalformedInputTest, ExcessiveLODCountSetsInvalidDataError) {
    auto bytes = dna::RawV21::getBytes();
    // LOD Count field layout (from descriptor byte layout):
    //   header(39) + name_len(4) + name(4) + archetype(2) + gender(2) + age(2)
    //   + metadata_count(4) + 2x(key_len(4)+key(5)+val_len(4)+val(7))
    //   + translation_unit(2) + rotation_unit(2) + coord_x(2) + coord_y(2) + coord_z(2)
    //   = offset 107 (0x6B)
    // Setting LOD Count to 256 (0x0100) exceeds LODLimits::count() (33).
    const std::size_t lodCountOffset = 0x27 + 68;
    bytes[lodCountOffset + 0] = 0x01;
    bytes[lodCountOffset + 1] = 0x00;

    auto stream = pma::makeScoped<trio::MemoryStream>();
    stream->write(bytes.data(), bytes.size());
    stream->seek(0);
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(stream.get());
    reader->read();

    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
}

TEST_F(MalformedInputTest, DescriptorPayloadWithOversizedMetadataCountSetsInvalidDataError) {
    // mutated = dna[:39] + payload + dna[39:]
    // where payload[0:4] = name_length=4, payload[4:8] = "AAAA",
    // and payload[8:256] = 0xDEADBEEF repeating.

    // The valid name passes the first string read. The metadata count field
    // (descriptor bytes 14-17 = 0xBEEFDEAD ~= 3.2B entries) triggers
    // boundSize() -> malformed=true -> InvalidDataError, with zero allocation.
    std::vector<char> payload(256, 0);
    payload[0] = 0x00;
    payload[1] = 0x00;
    payload[2] = 0x00;
    payload[3] = 0x04;
    payload[4] = 'A';
    payload[5] = 'A';
    payload[6] = 'A';
    payload[7] = 'A';
    for (std::size_t off = 8; off < 256; off += 4) {
        payload[off + 0] = '\xDE';
        payload[off + 1] = '\xAD';
        payload[off + 2] = '\xBE';
        payload[off + 3] = '\xEF';
    }

    auto original = dna::RawV21::getBytes();
    std::vector<char> mutated;
    mutated.insert(mutated.end(), original.begin(), original.begin() + 39);
    mutated.insert(mutated.end(), payload.begin(), payload.end());
    mutated.insert(mutated.end(), original.begin() + 39, original.end());

    auto stream = pma::makeScoped<trio::MemoryStream>();
    stream->write(mutated.data(), mutated.size());
    stream->seek(0);
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(stream.get());
    reader->read();

    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
}

TEST_F(MalformedInputTest, MidFilePayloadInDefinitionSectionSetsInvalidDataError) {
    // Same as DescriptorPayloadWithOversizedMetadataCountSetsInvalidDataError but targeting the definition section
    // (offset 0x7E = 126), which is deeper into the file after the descriptor has been read cleanly.
    // payload[0:4] = 0xDEADBEEF is inserted as the first uint32 of the definition,
    // which is the joint-name LOD mapping count (~3.7B). boundSize() fires.
    std::vector<char> payload(256, 0);
    for (std::size_t off = 0; off < 256; off += 4) {
        payload[off + 0] = '\xDE';
        payload[off + 1] = '\xAD';
        payload[off + 2] = '\xBE';
        payload[off + 3] = '\xEF';
    }

    const std::size_t injectionOffset = 0x7E;  // start of definition section
    auto original = dna::RawV21::getBytes();
    std::vector<char> mutated;
    mutated.insert(mutated.end(), original.begin(), original.begin() + injectionOffset);
    mutated.insert(mutated.end(), payload.begin(), payload.end());
    mutated.insert(mutated.end(), original.begin() + injectionOffset, original.end());

    auto stream = pma::makeScoped<trio::MemoryStream>();
    stream->write(mutated.data(), mutated.size());
    stream->seek(0);
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(stream.get());
    reader->read();

    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
}

// An empty stream is judged by the signature it does not have, not as a truncation
TEST_F(MalformedInputTest, EmptyStreamSetsSignatureMismatchError) {
    std::vector<char> bytes;
    auto stream = pma::makeScoped<trio::MemoryStream>();
    stream->write(bytes.data(), bytes.size());
    stream->seek(0);
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(stream.get());
    reader->read();

    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::SignatureMismatchError.code);
}

TEST_F(MalformedInputTest, TruncatedHeaderSetsInvalidDataError) {
    auto bytes = dna::RawV21::getBytes();
    // Keep only the 7-byte signature+version prefix, omitting the section lookup table
    bytes.resize(7);
    auto stream = pma::makeScoped<trio::MemoryStream>();
    stream->write(bytes.data(), bytes.size());
    stream->seek(0);
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(stream.get());
    reader->read();

    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
}

TEST_F(MalformedInputTest, InvalidCoordinateSystemSetsError) {
    auto bytes = dna::RawV21::getBytes();
    auto stream = pma::makeScoped<trio::MemoryStream>();
    stream->write(bytes.data(), bytes.size());
    stream->seek(0);
    dna::Configuration config;
    config.coordinateSystem = {dna::Direction::left, dna::Direction::up, dna::Direction::left};
    config.coordinateSystemTransformPolicy = dna::CoordinateSystemTransformPolicy::Transform;
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(stream.get(), config);
    reader->read();

    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidConfigError.code);
}

// A joint group carrying fewer LOD bounds than the descriptor declares LODs: one row count per LOD is the contract
// (an empty array is the one tolerated exception - a group that is never evaluated), so this is rejected.
TEST_F(MalformedInputTest, ShortJointGroupLODArraySetsInvalidDataError) {
    const auto bytes = dna::RawV28::getBytes();
    auto source = pma::makeScoped<trio::MemoryStream>();
    source->write(bytes.data(), bytes.size());
    source->seek(0);
    auto sourceReader = dna::makeScoped<dna::BinaryStreamReader>(source.get());
    sourceReader->read();
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(sourceReader->getLODCount(), 2u);
    ASSERT_EQ(sourceReader->getJointGroupLODs(0u).size(), 2u);

    auto crafted = pma::makeScoped<trio::MemoryStream>();
    auto writer = dna::makeScoped<dna::BinaryStreamWriter>(crafted.get());
    writer->setFrom(sourceReader.get());
    const std::uint16_t shortLODs[] = {sourceReader->getJointGroupLODs(0u)[0]};
    writer->setJointGroupLODs(0u, shortLODs, 1u);
    writer->write();
    ASSERT_TRUE(dna::Status::isOk());

    crafted->seek(0);
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(crafted.get());
    reader->read();

    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
}

// A joint group whose per-group LOD array is empty, loaded with coordinate-system conversion enabled. The converter
// rebuilds the group's LOD array at the same length and used to assign its first entry unconditionally - a heap write
// past a zero-length array. The load must succeed and keep the array empty.
TEST_F(MalformedInputTest, EmptyJointGroupLODArraySurvivesCoordinateSystemConversion) {
    const auto bytes = dna::RawV28::getBytes();
    auto source = pma::makeScoped<trio::MemoryStream>();
    source->write(bytes.data(), bytes.size());
    source->seek(0);
    auto sourceReader = dna::makeScoped<dna::BinaryStreamReader>(source.get());
    sourceReader->read();
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(sourceReader->getJointGroupLODs(0u).size(), 2u);
    ASSERT_EQ(sourceReader->getCoordinateSystem().x, dna::Direction::right);

    auto crafted = pma::makeScoped<trio::MemoryStream>();
    auto writer = dna::makeScoped<dna::BinaryStreamWriter>(crafted.get());
    writer->setFrom(sourceReader.get());
    const std::uint16_t noLODs[] = {0u};
    writer->setJointGroupLODs(0u, noLODs, 0u);
    writer->write();
    ASSERT_TRUE(dna::Status::isOk());

    crafted->seek(0);
    dna::Configuration config;
    config.coordinateSystem = {dna::Direction::left, dna::Direction::up, dna::Direction::front};  // differs from the fixture
    config.coordinateSystemTransformPolicy = dna::CoordinateSystemTransformPolicy::Transform;
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(crafted.get(), config);
    reader->read();

    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(reader->getJointGroupLODs(0u).size(), 0u);

    // Control: the untouched fixture through the same conversion. The converter rebuilds every group's rows from its
    // joints, so the crafted group must come out with exactly the control's rows - only its LOD array differs.
    source->seek(0);
    auto convertedSource = dna::makeScoped<dna::BinaryStreamReader>(source.get(), config);
    convertedSource->read();
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(convertedSource->getCoordinateSystem().x, reader->getCoordinateSystem().x);
    ASSERT_EQ(convertedSource->getJointGroupLODs(0u).size(), 2u);
    const auto expectedRows = convertedSource->getJointGroupOutputIndices(0u);
    const auto craftedRows = reader->getJointGroupOutputIndices(0u);
    ASSERT_EQ(craftedRows.size(), expectedRows.size());
    for (std::size_t row = 0u; row < expectedRows.size(); ++row) {
        ASSERT_EQ(craftedRows[row], expectedRows[row]) << "row " << row;
    }
}

// An ML type with one more operation set than LOD mappings. The two arrays are indexed in lockstep per operation
// set; the constrained-LOD filter used to subscript the missing mapping (guarded by an assert only). The mismatch is
// rejected at deserialization for constrained and unconstrained reads alike.
TEST_F(MalformedInputTest, MLOperationSetWithoutLODMappingSetsInvalidDataError) {
    const auto bytes = dna::RawV28::getBytes();
    auto source = pma::makeScoped<trio::MemoryStream>();
    source->write(bytes.data(), bytes.size());
    source->seek(0);
    auto sourceReader = dna::makeScoped<dna::BinaryStreamReader>(source.get());
    sourceReader->read();
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(sourceReader->getMLTypeCount(), 1u);
    const auto setCount = sourceReader->getMLOperationSetCount(0u);
    ASSERT_GT(setCount, 0u);

    auto crafted = pma::makeScoped<trio::MemoryStream>();
    auto writer = dna::makeScoped<dna::BinaryStreamWriter>(crafted.get());
    writer->setFrom(sourceReader.get());
    // Grows the operations matrix to setCount + 1 sets while lodMLOperationMappings keeps setCount entries.
    writer->setMLOperationType(0u, setCount, 0u, dna::MachineLearnedBehaviorOperationType::Gather);
    writer->write();
    ASSERT_TRUE(dna::Status::isOk());

    // Unconstrained read.
    crafted->seek(0);
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(crafted.get());
    reader->read();
    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);

    // Constrained read (drop LOD 0 of the fixture's two), the path that indexed the missing mapping.
    crafted->seek(0);
    dna::Configuration config;
    config.maxLOD = 1u;
    auto constrainedReader = dna::makeScoped<dna::BinaryStreamReader>(crafted.get(), config);
    constrainedReader->read();
    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
}

namespace {

// Loads the v28 fixture, lets `mutate` rewrite it through the public writer, then reads the result back (optionally
// with a reader configuration) and returns the reader for the caller's assertions.
template<typename TMutate>
pma::ScopedPtr<dna::BinaryStreamReader> rewriteV28(TMutate mutate,
                                                   trio::MemoryStream* crafted,
                                                   const dna::Configuration& config = dna::Configuration{}) {
    const auto bytes = dna::RawV28::getBytes();
    auto source = pma::makeScoped<trio::MemoryStream>();
    source->write(bytes.data(), bytes.size());
    source->seek(0);
    auto sourceReader = dna::makeScoped<dna::BinaryStreamReader>(source.get());
    sourceReader->read();
    EXPECT_TRUE(dna::Status::isOk());

    auto writer = dna::makeScoped<dna::BinaryStreamWriter>(crafted);
    writer->setFrom(sourceReader.get());
    mutate(sourceReader.get(), writer.get());
    writer->write();
    EXPECT_TRUE(dna::Status::isOk());

    crafted->seek(0);
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(crafted, config);
    reader->read();
    return reader;
}

}  // namespace

// Joint-group LOD row count one past the group's output rows (the original "lodSizes[0] = 5 with two output indices"
// case). The cache used to clamp it; a prefix past the rows is malformed and is now rejected at read time.
TEST_F(MalformedInputTest, JointGroupLODRowCountBeyondRowsSetsInvalidDataError) {
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    auto reader = rewriteV28(
        [](const dna::BinaryStreamReader* source, dna::BinaryStreamWriter* writer) {
            const auto rowCount = static_cast<std::uint16_t>(source->getJointGroupOutputIndices(0u).size());
            const std::uint16_t lods[] = {static_cast<std::uint16_t>(rowCount + 1u), 0u};
            writer->setJointGroupLODs(0u, lods, 2u);
        },
        crafted.get());
    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
}

// The matching valid shape: LOD 0 spanning exactly all rows still loads.
TEST_F(MalformedInputTest, JointGroupLODRowCountAtRowsLoads) {
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    auto reader = rewriteV28(
        [](const dna::BinaryStreamReader* source, dna::BinaryStreamWriter* writer) {
            const auto rowCount = static_cast<std::uint16_t>(source->getJointGroupOutputIndices(0u).size());
            const std::uint16_t lods[] = {rowCount, 0u};
            writer->setJointGroupLODs(0u, lods, 2u);
        },
        crafted.get());
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(reader->getJointGroupLODs(0u)[0], reader->getJointGroupOutputIndices(0u).size());
}

// A joint-group joint ID equal to the joint count (the original "jointCount = 1, jointIndices = {5}" case). It used to
// be skipped when populating the RBF joint map; it is malformed and is now rejected, RBF poses or not.
TEST_F(MalformedInputTest, JointGroupJointIndexBeyondJointCountSetsInvalidDataError) {
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    auto reader = rewriteV28(
        [](const dna::BinaryStreamReader* source, dna::BinaryStreamWriter* writer) {
            const std::uint16_t jointIndices[] = {source->getJointCount()};
            writer->setJointGroupJointIndices(0u, jointIndices, 1u);
        },
        crafted.get());
    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
}

// Non-empty ML joint outputs with no recognized attribute width (no parameter keys). The width is the divisor and
// modulus of the ML output remap; the case is rejected before either operation.
TEST_F(MalformedInputTest, MLJointOutputsWithZeroAttributeWidthSetsInvalidDataError) {
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    auto reader = rewriteV28(
        [](const dna::BinaryStreamReader* /*unused*/, dna::BinaryStreamWriter* writer) {
            const std::uint16_t none[] = {0u};
            writer->setMLJointsParameterKeys(none, 0u);
            writer->setMLJointsParameterValues(none, 0u);
            const std::uint16_t outputs[] = {3u};
            writer->setMLJointsInputIndices(outputs, 1u);
            writer->setMLJointsOutputIndices(outputs, 1u);
        },
        crafted.get());
    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
}

// A joint group whose coefficient array is shorter than rows x columns, loaded with coordinate-system conversion. The
// converter used to read coefficients for every declared row; it now converts only the rows the array covers, and the
// cache population that follows rejects the short matrix.
TEST_F(MalformedInputTest, ShortJointGroupValuesAreConvertedSafelyAndRejected) {
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    dna::Configuration config;
    config.coordinateSystem = {dna::Direction::left, dna::Direction::up, dna::Direction::front};
    config.coordinateSystemTransformPolicy = dna::CoordinateSystemTransformPolicy::Transform;
    auto reader = rewriteV28(
        [](const dna::BinaryStreamReader* source, dna::BinaryStreamWriter* writer) {
            const auto values = source->getJointGroupValues(0u);
            ASSERT_GT(values.size(), 2u);
            writer->setJointGroupValues(0u, values.data(), static_cast<std::uint32_t>(values.size() / 2u));
        },
        crafted.get(),
        config);
    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
}

// ML joints parameter keys and values are parallel arrays; a mismatch used to be clamped to the shorter one.
TEST_F(MalformedInputTest, MLJointsParameterArrayLengthMismatchSetsInvalidDataError) {
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    auto reader = rewriteV28(
        [](const dna::BinaryStreamReader* /*unused*/, dna::BinaryStreamWriter* writer) {
            const std::uint16_t keys[] = {0u, 1u};
            const std::uint16_t values[] = {0u};
            writer->setMLJointsParameterKeys(keys, 2u);
            writer->setMLJointsParameterValues(values, 1u);
        },
        crafted.get());
    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
}

// Blend shape channel input and output indices are parallel arrays.
TEST_F(MalformedInputTest, BlendShapeChannelIndexArrayLengthMismatchSetsInvalidDataError) {
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    auto reader = rewriteV28(
        [](const dna::BinaryStreamReader* source, dna::BinaryStreamWriter* writer) {
            const auto inputs = source->getBlendShapeChannelInputIndices();
            ASSERT_GT(inputs.size(), 1u);
            writer->setBlendShapeChannelInputIndices(inputs.data(), static_cast<std::uint16_t>(inputs.size() - 1u));
        },
        crafted.get());
    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
}

// Animated map input and output indices are parallel arrays.
TEST_F(MalformedInputTest, AnimatedMapIndexArrayLengthMismatchSetsInvalidDataError) {
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    auto reader = rewriteV28(
        [](const dna::BinaryStreamReader* source, dna::BinaryStreamWriter* writer) {
            const auto inputs = source->getAnimatedMapInputIndices();
            ASSERT_GT(inputs.size(), 1u);
            writer->setAnimatedMapInputIndices(inputs.data(), static_cast<std::uint16_t>(inputs.size() - 1u));
        },
        crafted.get());
    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
}

namespace {

// Loads the fixture TRaw (decoded as TDecoded) into a raw DNA, lets `mutate` edit it below the public writer (which
// keeps parallel arrays in sync), re-serializes it with the writer's archive type, then reads it back with the given
// reader configuration.
template<typename TRaw, typename TDecoded, typename TMutate>
pma::ScopedPtr<dna::BinaryStreamReader> rewriteRaw(TMutate mutate,
                                                   trio::MemoryStream* crafted,
                                                   pma::MemoryResource* memRes,
                                                   const dna::Configuration& config = dna::Configuration{}) {
    const auto bytes = TRaw::getBytes();
    auto source = pma::makeScoped<trio::MemoryStream>();
    source->write(bytes.data(), bytes.size());
    source->seek(0);
    dna::DNA raw{memRes};
    dna::LODConstraint unconstrained{0u, static_cast<std::uint16_t>(TDecoded::lodCount[0] - 1u), memRes};
    trio::FailurePreservingStreamWrapper wrappedSource{source.get()};
    dna::FilteredBinaryInputArchive input{&wrappedSource, dna::DataLayer::All, std::move(unconstrained), memRes};
    input >> raw;
    EXPECT_TRUE(input.isOk());

    mutate(raw);

    crafted->open();
    terse::BinaryOutputArchive<dna::BoundedIOStream> output{crafted};
    output << raw;
    output.sync();
    crafted->close();

    crafted->seek(0);
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(crafted, config);
    reader->read();
    return reader;
}

// Mesh 2 is the only mesh kept under maxLOD = 1, and joints 0-3 all survive that LOD.
constexpr std::uint16_t lod1MeshIndex = 2u;

void setMismatchedSkinWeights(dna::DNA& raw) {
    auto& vertex = raw.geometry.meshes[lod1MeshIndex].skinWeights[0];
    const float weights[] = {0.5f, 0.5f};
    const std::uint16_t jointIndices[] = {0u, 1u, 2u, 3u};
    vertex.weights.assign(weights, weights + 2u);
    vertex.jointIndices.assign(jointIndices, jointIndices + 4u);
}

void setMatchedSkinWeights(dna::DNA& raw) {
    auto& vertex = raw.geometry.meshes[lod1MeshIndex].skinWeights[0];
    const float weights[] = {0.5f, 0.5f};
    const std::uint16_t jointIndices[] = {0u, 1u};
    vertex.weights.assign(weights, weights + 2u);
    vertex.jointIndices.assign(jointIndices, jointIndices + 2u);
}

}  // namespace

// Skin weight values and joint indices are parallel arrays with independent length prefixes.
TEST_F(MalformedInputTest, SkinWeightArrayLengthMismatchSetsInvalidDataError) {
    pma::AlignedMemoryResource amr;
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    auto reader = rewriteRaw<dna::RawV28, dna::DecodedV28>(setMismatchedSkinWeights, crafted.get(), &amr);
    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
}

// Under a LOD constraint the reader used to hand the mismatched pair to JointFilter::apply, which walks both arrays
// in lockstep bounded by the joint indices and so read past the shorter weights buffer.
TEST_F(MalformedInputTest, SkinWeightArrayLengthMismatchUnderLODConstraintSetsInvalidDataError) {
    pma::AlignedMemoryResource amr;
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    dna::Configuration config;
    config.maxLOD = 1u;
    auto reader = rewriteRaw<dna::RawV28, dna::DecodedV28>(setMismatchedSkinWeights, crafted.get(), &amr, config);
    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
}

// The matching valid shape: equal lengths still load, with and without a LOD constraint.
TEST_F(MalformedInputTest, SkinWeightArraysOfEqualLengthLoad) {
    pma::AlignedMemoryResource amr;
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    auto reader = rewriteRaw<dna::RawV28, dna::DecodedV28>(setMatchedSkinWeights, crafted.get(), &amr);
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(reader->getSkinWeightsValues(lod1MeshIndex, 0u).size(), 2u);
    ASSERT_EQ(reader->getSkinWeightsJointIndices(lod1MeshIndex, 0u).size(), 2u);

    auto craftedLOD1 = pma::makeScoped<trio::MemoryStream>();
    dna::Configuration config;
    config.maxLOD = 1u;
    auto readerLOD1 = rewriteRaw<dna::RawV28, dna::DecodedV28>(setMatchedSkinWeights, craftedLOD1.get(), &amr, config);
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(readerLOD1->getSkinWeightsValues(0u, 0u).size(), 2u);
    ASSERT_EQ(readerLOD1->getSkinWeightsJointIndices(0u, 0u).size(), 2u);
}

namespace {

constexpr unsigned int readBoundSeconds = 60u;
constexpr int notReturnedExitCode = 4;
const char notReturnedLine[] = "the read did not return within 60 seconds\n";

#ifndef _WIN32
// A signal handler: `write` and `_exit` alone, both async-signal-safe.
[[noreturn]] void exitAsNotReturned(int /*unused*/) {
    const auto written = write(STDERR_FILENO, notReturnedLine, sizeof(notReturnedLine) - 1u);
    static_cast<void>(written);
    _exit(notReturnedExitCode);
}
#endif

// A read that never returns must fail its test rather than hang the run: `read` runs in the child process of a death
// test, which a watchdog ends after `readBoundSeconds` with `notReturnedExitCode`. The child exits 0 when `read`
// returned with no failed assertion and 2 otherwise; what failed is on its standard error, which the parent prints.
// Off Windows the watchdog is the kernel's alarm, which needs no second thread: not every compiler of the Nightly's
// matrix can start one.
template<typename TRead>
[[noreturn]] void exitWithVerdictOf(TRead read) {
#ifdef _WIN32
    std::thread{[]() {
        std::this_thread::sleep_for(std::chrono::seconds{readBoundSeconds});
        std::fputs(notReturnedLine, stderr);
        std::_Exit(notReturnedExitCode);
    }}.detach();
#else
    std::signal(SIGALRM, exitAsNotReturned);
    // A signal mask is inherited across exec: one that blocks the alarm would hold it back.
    sigset_t alarmSignal;
    sigemptyset(&alarmSignal);
    sigaddset(&alarmSignal, SIGALRM);
    sigprocmask(SIG_UNBLOCK, &alarmSignal, nullptr);
    alarm(readBoundSeconds);
#endif
    read();
    const auto* result = ::testing::UnitTest::GetInstance()->current_test_info()->result();
    for (int i = {}; i < result->total_part_count(); ++i) {
        const auto& part = result->GetTestPartResult(i);
        if (part.failed()) {
            std::fprintf(stderr, "%s:%d: %s\n", part.file_name(), part.line_number(), part.message());
        }
    }
    std::_Exit(result->Failed() ? 2 : 0);
}

constexpr std::size_t past16Bits = 65536u;

// One joint group whose two columns both read the output control of RBF pose 0 over 32769 rows, so the pose's joint
// output list holds 65538 entries; the last row alone outputs joint attribute 4, with the value 2.
void setPoseJointOutputsPast16Bits(dna::DNA& raw) {
    const std::size_t rowCount = 32769u;
    auto& groups = raw.behavior.joints.jointGroups;
    groups.erase(groups.begin() + 1, groups.end());
    auto& group = groups[0];
    group.lods.clear();
    group.lods.resize(raw.descriptor.lodCount, static_cast<std::uint16_t>(rowCount));
    group.inputIndices.clear();
    group.inputIndices.resize(2u, raw.rbfBehaviorExt.poses[0].outputControlIndices[0]);
    group.outputIndices.clear();
    group.outputIndices.resize(rowCount, 3u);
    group.outputIndices[rowCount - 1u] = 4u;
    group.values.clear();
    group.values.resize(rowCount * 2u, 1.0f);
    group.values[(rowCount - 1u) * 2u] = 2.0f;
    group.jointIndices.clear();
    group.jointIndices.resize(1u, 0u);
}

// Rows 0 to 65535 read raw control 0; the row past them alone reads the output control of RBF pose 0 into channel 1.
void setBlendShapeChannelRowsPast16Bits(dna::DNA& raw) {
    auto& bsc = raw.behavior.blendShapeChannels;
    bsc.inputIndices.clear();
    bsc.inputIndices.resize(past16Bits + 1u, 0u);
    bsc.inputIndices[past16Bits] = raw.rbfBehaviorExt.poses[0].outputControlIndices[0];
    bsc.outputIndices.clear();
    bsc.outputIndices.resize(past16Bits + 1u, 0u);
    bsc.outputIndices[past16Bits] = 1u;
}

void setAnimatedMapRowsPast16Bits(dna::DNA& raw) {
    auto& conditionals = raw.behavior.animatedMaps.conditionals;
    conditionals.inputIndices.clear();
    conditionals.inputIndices.resize(past16Bits + 1u, 0u);
    conditionals.inputIndices[past16Bits] = raw.rbfBehaviorExt.poses[0].outputControlIndices[0];
    conditionals.outputIndices.clear();
    conditionals.outputIndices.resize(past16Bits + 1u, 0u);
    conditionals.outputIndices[past16Bits] = 1u;
    conditionals.fromValues.clear();
    conditionals.fromValues.resize(past16Bits + 1u, 0.0f);
    conditionals.toValues.clear();
    conditionals.toValues.resize(past16Bits + 1u, 1.0f);
    conditionals.slopeValues.clear();
    conditionals.slopeValues.resize(past16Bits + 1u, 1.0f);
    conditionals.cutValues.clear();
    conditionals.cutValues.resize(past16Bits + 1u, 0.0f);
}

// Row 0 reads a control the DNA does not hold, so the reader drops it and lowers every LOD bound above it: the one
// past the 16-bit range is the only bound above row 0.
void setBlendShapeChannelLODsPast16Bits(dna::DNA& raw) {
    auto& bsc = raw.behavior.blendShapeChannels;
    bsc.lods.clear();
    bsc.lods.resize(past16Bits + 1u, 0u);
    bsc.lods[past16Bits] = 5u;
    bsc.inputIndices[0] = 60000u;
}

// The last mesh stands where a mesh index wrapped to 16 bits would read the mesh LOD 1 keeps, and holds one vertex.
void setMeshesPast16Bits(dna::DNA& raw) {
    auto& meshes = raw.geometry.meshes;
    meshes.reserve(past16Bits + lod1MeshIndex + 1u);
    while (meshes.size() <= (past16Bits + lod1MeshIndex)) {
        meshes.emplace_back(raw.memRes);
    }
    meshes.back().positions.xs.resize(1u, 0.0f);
    meshes.back().positions.ys.resize(1u, 0.0f);
    meshes.back().positions.zs.resize(1u, 0.0f);
}

void setNothing(dna::DNA& /*unused*/) {
}

void setMeshNamesAt16BitCount(dna::DNA& raw) {
    raw.definition.meshNames.resize(past16Bits - 1u);
}

void setBlendShapeChannelNamesAt16BitCount(dna::DNA& raw) {
    raw.definition.blendShapeChannelNames.resize(past16Bits - 1u);
}

void setAnimatedMapNamesAt16BitCount(dna::DNA& raw) {
    raw.definition.animatedMapNames.resize(past16Bits - 1u);
}

void setMeshNamesPast16BitCount(dna::DNA& raw) {
    raw.definition.meshNames.resize(past16Bits);
}

// LOD 0 lists every joint, so a reader walking the names finds each of them there.
void setJointNamesPast16BitCount(dna::DNA& raw) {
    raw.definition.jointNames.resize(past16Bits);
    std::vector<std::uint16_t> jointIndices(past16Bits);
    for (std::size_t i = {}; i < jointIndices.size(); ++i) {
        jointIndices[i] = static_cast<std::uint16_t>(i);
    }
    raw.definition.lodJointMapping.addIndices(0u, jointIndices.begin(), jointIndices.end());
}

void setBlendShapeChannelNamesPast16BitCount(dna::DNA& raw) {
    raw.definition.blendShapeChannelNames.resize(past16Bits);
}

void setAnimatedMapNamesPast16BitCount(dna::DNA& raw) {
    raw.definition.animatedMapNames.resize(past16Bits);
}

void readPoseJointOutputsPast16Bits() {
    pma::AlignedMemoryResource amr;
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    auto reader = rewriteRaw<dna::RawV28, dna::DecodedV28>(setPoseJointOutputsPast16Bits, crafted.get(), &amr);
    ASSERT_TRUE(dna::Status::isOk());
    const auto indices = reader->getRBFPoseJointOutputIndices(0u);
    const auto values = reader->getRBFPoseJointOutputValues(0u);
    ASSERT_EQ(indices.size(), 65538u);
    ASSERT_EQ(values.size(), 65538u);
    ASSERT_EQ(indices[65537u], 4u);
    ASSERT_EQ(values[65536u], 1.0f);
    ASSERT_EQ(values[65537u], 2.0f);
}

void readBlendShapeChannelRowsPast16Bits() {
    pma::AlignedMemoryResource amr;
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    auto reader = rewriteRaw<dna::RawV28, dna::DecodedV28>(setBlendShapeChannelRowsPast16Bits, crafted.get(), &amr);
    ASSERT_TRUE(dna::Status::isOk());
    const auto channels = reader->getRBFPoseBlendShapeChannelOutputIndices(0u);
    ASSERT_EQ(channels.size(), 1u);
    ASSERT_EQ(channels[0], 1u);
}

void readAnimatedMapRowsPast16Bits() {
    pma::AlignedMemoryResource amr;
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    auto reader = rewriteRaw<dna::RawV28, dna::DecodedV28>(setAnimatedMapRowsPast16Bits, crafted.get(), &amr);
    ASSERT_TRUE(dna::Status::isOk());
    const auto animatedMaps = reader->getRBFPoseAnimatedMapOutputIndices(0u);
    ASSERT_EQ(animatedMaps.size(), 1u);
    ASSERT_EQ(animatedMaps[0], 1u);
}

void readBlendShapeChannelLODsPast16Bits() {
    pma::AlignedMemoryResource amr;
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    dna::Configuration config;
    config.unknownLayerPolicy = dna::UnknownLayerPolicy::Ignore;
    auto reader = rewriteRaw<dna::RawV28, dna::DecodedV28>(setBlendShapeChannelLODsPast16Bits, crafted.get(), &amr, config);
    ASSERT_TRUE(dna::Status::isOk());
    const auto lods = reader->getBlendShapeChannelLODs();
    ASSERT_EQ(lods.size(), past16Bits + 1u);
    ASSERT_EQ(lods[past16Bits], 4u);
}

template<typename TRaw, typename TDecoded>
void readMeshesPast16BitsUnderLODConstraint() {
    pma::AlignedMemoryResource amr;
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    dna::Configuration config;
    config.maxLOD = 1u;
    auto reader = rewriteRaw<TRaw, TDecoded>(setMeshesPast16Bits, crafted.get(), &amr, config);
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(reader->getMeshCount(), 1u);
    ASSERT_GT(reader->getVertexPositionCount(0u), 1u);
    ASSERT_EQ(reader->getVertexPositionCount(1u), 0u);
}

void readMeshesPast16BitsWithoutTheGeometryLayer() {
    pma::AlignedMemoryResource amr;
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    dna::Configuration config;
    config.layer = dna::DataLayer::Behavior;
    auto reader = rewriteRaw<dna::RawV21, dna::DecodedV21>(setMeshesPast16Bits, crafted.get(), &amr, config);
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_NE(reader->getJointGroupCount(), 0u);
    ASSERT_EQ(reader->getVertexPositionCount(0u), 0u);
}

void readDefinitionTablePast16BitCountUnderLODConstraint(void (*mutate)(dna::DNA&), dna::UnknownLayerPolicy policy) {
    pma::AlignedMemoryResource amr;
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    dna::Configuration config;
    config.maxLOD = 1u;
    config.unknownLayerPolicy = policy;
    rewriteRaw<dna::RawV28, dna::DecodedV28>(mutate, crafted.get(), &amr, config);
    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
}

}  // namespace

namespace {

// The child of each death test is the test binary run anew, not a fork of a process that may hold other threads, so it
// starts with the watchdog ahead of it and with no assertion of the parent's on record
class MalformedInputDeathTest : public MalformedInputTest {
protected:
    void SetUp() override {
        MalformedInputTest::SetUp();
        style = ::testing::GTEST_FLAG(death_test_style);
        ::testing::GTEST_FLAG(death_test_style) = "threadsafe";
    }

    void TearDown() override {
        ::testing::GTEST_FLAG(death_test_style) = style;
        MalformedInputTest::TearDown();
    }

private:
    std::string style;
};

}  // namespace

// The reader counts as wide as the arrays it walks: an entry past the 16-bit range is reached, once.
TEST_F(MalformedInputDeathTest, RBFPoseJointOutputsPast16BitsAreReadToTheirEnd) {
    EXPECT_EXIT(exitWithVerdictOf(readPoseJointOutputsPast16Bits), ::testing::ExitedWithCode(0), "");
}

TEST_F(MalformedInputDeathTest, BlendShapeChannelRowsPast16BitsAreReadToTheirEnd) {
    EXPECT_EXIT(exitWithVerdictOf(readBlendShapeChannelRowsPast16Bits), ::testing::ExitedWithCode(0), "");
}

TEST_F(MalformedInputDeathTest, AnimatedMapRowsPast16BitsAreReadToTheirEnd) {
    EXPECT_EXIT(exitWithVerdictOf(readAnimatedMapRowsPast16Bits), ::testing::ExitedWithCode(0), "");
}

TEST_F(MalformedInputDeathTest, BlendShapeChannelLODsPast16BitsAreReadToTheirEnd) {
    EXPECT_EXIT(exitWithVerdictOf(readBlendShapeChannelLODsPast16Bits), ::testing::ExitedWithCode(0), "");
}

// Under a LOD constraint a mesh past the range of a 16-bit mesh index is passed over like any mesh the kept LODs do
// not name, and the mesh they do name is loaded.
TEST_F(MalformedInputDeathTest, MeshesPast16BitsArePassedOverUnderLODConstraint) {
    EXPECT_EXIT(exitWithVerdictOf(readMeshesPast16BitsUnderLODConstraint<dna::RawV28, dna::DecodedV28>),
                ::testing::ExitedWithCode(0),
                "");
    EXPECT_EXIT(exitWithVerdictOf(readMeshesPast16BitsUnderLODConstraint<dna::RawV21, dna::DecodedV21>),
                ::testing::ExitedWithCode(0),
                "");
}

TEST_F(MalformedInputDeathTest, MeshesPast16BitsArePassedOverWithoutTheGeometryLayer) {
    EXPECT_EXIT(exitWithVerdictOf(readMeshesPast16BitsWithoutTheGeometryLayer), ::testing::ExitedWithCode(0), "");
}

// Under a LOD constraint the definition's mesh, joint, blend shape channel and animated map tables are filtered by
// 16-bit index and counted in 16 bits: a table of 65536 names is refused, under either unknown layer policy.
TEST_F(MalformedInputDeathTest, DefinitionTablePast16BitCountUnderLODConstraintSetsInvalidDataError) {
    for (const auto mutate : {setMeshNamesPast16BitCount,
                              setJointNamesPast16BitCount,
                              setBlendShapeChannelNamesPast16BitCount,
                              setAnimatedMapNamesPast16BitCount}) {
        for (const auto policy : {dna::UnknownLayerPolicy::Preserve, dna::UnknownLayerPolicy::Ignore}) {
            EXPECT_EXIT(
                exitWithVerdictOf([mutate, policy]() { readDefinitionTablePast16BitCountUnderLODConstraint(mutate, policy); }),
                ::testing::ExitedWithCode(0),
                "");
        }
    }
}

// The matching valid shape: a table of 65535 names, the longest its count states, is filtered, to the counts the
// fixture alone filters to. The joint table is not read at that length: every joint no LOD names is kept, and the
// filter finds each kept joint by a linear search of what it keeps, billions of steps for such a table.
TEST_F(MalformedInputTest, DefinitionTableAt16BitCountLoadsUnderLODConstraint) {
    pma::AlignedMemoryResource amr;
    dna::Configuration config;
    config.maxLOD = 1u;
    auto fixture = pma::makeScoped<trio::MemoryStream>();
    auto expected = rewriteRaw<dna::RawV28, dna::DecodedV28>(setNothing, fixture.get(), &amr, config);
    ASSERT_TRUE(dna::Status::isOk());
    for (const auto mutate : {setMeshNamesAt16BitCount, setBlendShapeChannelNamesAt16BitCount, setAnimatedMapNamesAt16BitCount}) {
        auto crafted = pma::makeScoped<trio::MemoryStream>();
        auto reader = rewriteRaw<dna::RawV28, dna::DecodedV28>(mutate, crafted.get(), &amr, config);
        ASSERT_TRUE(dna::Status::isOk());
        ASSERT_EQ(reader->getMeshCount(), expected->getMeshCount());
        ASSERT_EQ(reader->getJointCount(), expected->getJointCount());
        ASSERT_EQ(reader->getBlendShapeChannelCount(), expected->getBlendShapeChannelCount());
        ASSERT_EQ(reader->getAnimatedMapCount(), expected->getAnimatedMapCount());
    }
}

// Under UnknownLayerPolicy::Ignore the blend shape filter also runs on a read no LOD constraint filters: there too
// a channel name table of 65535 names is filtered, to the counts the fixture alone filters to, and one of 65536 names
// is refused.
TEST_F(MalformedInputTest, BlendShapeChannelNameTableUnderIgnorePolicyIsCountedIn16Bits) {
    pma::AlignedMemoryResource amr;
    dna::Configuration config;
    config.unknownLayerPolicy = dna::UnknownLayerPolicy::Ignore;
    auto fixture = pma::makeScoped<trio::MemoryStream>();
    auto expected = rewriteRaw<dna::RawV28, dna::DecodedV28>(setNothing, fixture.get(), &amr, config);
    ASSERT_TRUE(dna::Status::isOk());

    auto atCount = pma::makeScoped<trio::MemoryStream>();
    auto reader = rewriteRaw<dna::RawV28, dna::DecodedV28>(setBlendShapeChannelNamesAt16BitCount, atCount.get(), &amr, config);
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(reader->getBlendShapeChannelCount(), expected->getBlendShapeChannelCount());
    ASSERT_EQ(reader->getMeshCount(), expected->getMeshCount());

    auto pastCount = pma::makeScoped<trio::MemoryStream>();
    rewriteRaw<dna::RawV28, dna::DecodedV28>(setBlendShapeChannelNamesPast16BitCount, pastCount.get(), &amr, config);
    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
}

namespace {

constexpr std::uint16_t pastEveryTable = 999u;

// Every list of the mapping names, beside its own indices, one its table does not hold
void nameIndexPastTheTable(dna::RawLODMapping& mapping) {
    for (std::uint16_t list = {}; list < mapping.getIndexListCount(); ++list) {
        mapping.addIndices(list, &pastEveryTable, 1u);
    }
}

void setJointLODIndexPastTheTable(dna::DNA& raw) {
    nameIndexPastTheTable(raw.definition.lodJointMapping);
}

// The pair of that mesh index survives the mesh filter, which then remaps it as well
void setMeshLODIndexPastTheTable(dna::DNA& raw) {
    nameIndexPastTheTable(raw.definition.lodMeshMapping);
    raw.definition.meshBlendShapeChannelMapping.add(pastEveryTable, 0u);
}

void setBlendShapeChannelLODIndexPastTheTable(dna::DNA& raw) {
    nameIndexPastTheTable(raw.definition.lodBlendShapeMapping);
}

void setAnimatedMapLODIndexPastTheTable(dna::DNA& raw) {
    nameIndexPastTheTable(raw.definition.lodAnimatedMapMapping);
}

// Every mesh region lists that neural network as well
void setNeuralNetworkLODIndexPastTheTable(dna::DNA& raw) {
    nameIndexPastTheTable(raw.machineLearnedBehavior.lodNeuralNetworkMapping);
    for (auto& mesh : raw.machineLearnedBehavior.neuralNetworkToMeshRegion.indices) {
        for (auto& region : mesh) {
            region.push_back(pastEveryTable);
        }
    }
}

void setMLOperationLODIndexPastTheTable(dna::DNA& raw) {
    for (auto& mlbType : raw.machineLearnedBehaviorExt.mlbTypeData) {
        for (auto& mapping : mlbType.lodMLOperationMappings) {
            nameIndexPastTheTable(mapping);
        }
    }
}

void setRBFSolverLODIndexPastTheTable(dna::DNA& raw) {
    nameIndexPastTheTable(raw.rbfBehavior.lodSolverMapping);
}

// The first row of every joint group outputs an attribute of the joint one past the joint table
void setJointGroupOutputPastTheJoints(dna::DNA& raw) {
    const auto attribute = static_cast<std::uint16_t>(raw.definition.jointNames.size() * 9u);
    for (auto& group : raw.behavior.joints.jointGroups) {
        if (!group.outputIndices.empty()) {
            group.outputIndices[0] = attribute;
        }
    }
}

// Row 0 outputs a channel no LOD lists
void setBlendShapeChannelOutputNoLODLists(dna::DNA& raw) {
    raw.behavior.blendShapeChannels.outputIndices[0] = pastEveryTable;
}

void setRBFSolverCount(dna::DNA& raw, std::size_t solverCount) {
    raw.rbfBehavior.lodSolverMapping.resetIndices();
    auto& solvers = raw.rbfBehavior.solvers;
    solvers.reserve(solverCount);
    while (solvers.size() < solverCount) {
        solvers.emplace_back(raw.memRes);
    }
}

void setRBFSolversAt16BitCount(dna::DNA& raw) {
    setRBFSolverCount(raw, past16Bits - 1u);
}

void setRBFSolversPast16BitCount(dna::DNA& raw) {
    setRBFSolverCount(raw, past16Bits);
}

// No LOD lists a mesh, a blend shape channel or an animated map and no row outputs a channel, so no index is looked
// up in a table the filters counted short
void setNothingListedOrOutput(dna::DNA& raw) {
    raw.definition.lodMeshMapping.resetIndices();
    raw.definition.lodBlendShapeMapping.resetIndices();
    raw.definition.lodAnimatedMapMapping.resetIndices();
    raw.definition.meshBlendShapeChannelMapping.clear();
    raw.behavior.blendShapeChannels.inputIndices.clear();
    raw.behavior.blendShapeChannels.outputIndices.clear();
    for (auto& rowCount : raw.behavior.blendShapeChannels.lods) {
        rowCount = 0u;
    }
    for (auto& mesh : raw.geometry.meshes) {
        mesh.blendShapeTargets.clear();
    }
}

void setMeshNamesPast16BitCountUnlisted(dna::DNA& raw) {
    setNothingListedOrOutput(raw);
    setMeshNamesPast16BitCount(raw);
}

void setBlendShapeChannelNamesPast16BitCountUnlisted(dna::DNA& raw) {
    setNothingListedOrOutput(raw);
    setBlendShapeChannelNamesPast16BitCount(raw);
}

void setAnimatedMapNamesPast16BitCountUnlisted(dna::DNA& raw) {
    setNothingListedOrOutput(raw);
    setAnimatedMapNamesPast16BitCount(raw);
}

// The archive's own verdict on the crafted stream, which the reader's later checks do not take part in
bool archiveAccepts(trio::MemoryStream* crafted,
                    std::uint16_t maxLOD,
                    dna::UnknownLayerPolicy policy,
                    pma::MemoryResource* memRes) {
    crafted->seek(0);
    dna::DNA decoded{policy, dna::UpgradeFormatPolicy::Disallowed, memRes};
    dna::LODConstraint constraint{maxLOD, static_cast<std::uint16_t>(dna::DecodedV28::lodCount[0] - 1u), memRes};
    trio::FailurePreservingStreamWrapper wrapped{crafted};
    dna::FilteredBinaryInputArchive input{&wrapped, dna::DataLayer::All, std::move(constraint), memRes};
    input >> decoded;
    return input.isOk();
}

std::vector<char> writtenBytes(dna::BinaryStreamWriter* writer, trio::MemoryStream* stream) {
    writer->write();
    EXPECT_TRUE(dna::Status::isOk());
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wuseless-cast"
#endif
    std::vector<char> bytes(static_cast<std::size_t>(stream->size()));
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic pop
#endif
    stream->seek(0);
    stream->read(bytes.data(), bytes.size());
    return bytes;
}

}  // namespace

// Under a LOD constraint every index a kept LOD list names is remapped to its place among the kept entries. An index
// its table does not hold has no such place: the read is refused, where the lookup used to throw out of read().
TEST_F(MalformedInputTest, LODListIndexPastItsTableUnderLODConstraintSetsInvalidDataError) {
    pma::AlignedMemoryResource amr;
    dna::Configuration config;
    config.maxLOD = 1u;
    for (const auto mutate : {setJointLODIndexPastTheTable,
                              setMeshLODIndexPastTheTable,
                              setBlendShapeChannelLODIndexPastTheTable,
                              setAnimatedMapLODIndexPastTheTable,
                              setNeuralNetworkLODIndexPastTheTable,
                              setMLOperationLODIndexPastTheTable,
                              setRBFSolverLODIndexPastTheTable}) {
        auto crafted = pma::makeScoped<trio::MemoryStream>();
        rewriteRaw<dna::RawV28, dna::DecodedV28>(mutate, crafted.get(), &amr, config);
        ASSERT_FALSE(dna::Status::isOk());
        ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
    }
}

// A loaded joint group row is remapped without asking whether the filter kept its joint
TEST_F(MalformedInputTest, JointGroupOutputOfAJointTheFilterDoesNotHoldSetsInvalidDataErrorUnderLODConstraint) {
    pma::AlignedMemoryResource amr;
    dna::Configuration config;
    config.maxLOD = 1u;
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    rewriteRaw<dna::RawV28, dna::DecodedV28>(setJointGroupOutputPastTheJoints, crafted.get(), &amr, config);
    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
}

// Under UnknownLayerPolicy::Ignore the blend shape filter remaps on a read no LOD constraint filters as well
TEST_F(MalformedInputTest, BlendShapeChannelIndexNoLODListsUnderIgnorePolicySetsInvalidDataError) {
    pma::AlignedMemoryResource amr;
    dna::Configuration config;
    config.unknownLayerPolicy = dna::UnknownLayerPolicy::Ignore;
    for (const auto mutate : {setBlendShapeChannelOutputNoLODLists, setBlendShapeChannelLODIndexPastTheTable}) {
        auto crafted = pma::makeScoped<trio::MemoryStream>();
        rewriteRaw<dna::RawV28, dna::DecodedV28>(mutate, crafted.get(), &amr, config);
        ASSERT_FALSE(dna::Status::isOk());
        ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
    }
}

// Under a LOD constraint the solvers are counted in 16 bits and the poses are read from where that count ends: 65535
// solvers no LOD lists are passed over and the fixture's poses are read; one solver more is refused and nothing is
// read past the count, where the poses used to be read from the first solver's bytes.
TEST_F(MalformedInputTest, RBFSolverTableIsCountedIn16BitsUnderLODConstraint) {
    pma::AlignedMemoryResource amr;
    dna::Configuration config;
    config.maxLOD = 1u;
    auto fixture = pma::makeScoped<trio::MemoryStream>();
    auto expected = rewriteRaw<dna::RawV28, dna::DecodedV28>(setNothing, fixture.get(), &amr, config);
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_NE(expected->getRBFPoseCount(), 0u);

    auto atCount = pma::makeScoped<trio::MemoryStream>();
    auto reader = rewriteRaw<dna::RawV28, dna::DecodedV28>(setRBFSolversAt16BitCount, atCount.get(), &amr, config);
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(reader->getRBFSolverCount(), 0u);
    ASSERT_EQ(reader->getRBFPoseCount(), expected->getRBFPoseCount());

    auto pastCount = pma::makeScoped<trio::MemoryStream>();
    auto refused = rewriteRaw<dna::RawV28, dna::DecodedV28>(setRBFSolversPast16BitCount, pastCount.get(), &amr, config);
    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
    ASSERT_EQ(refused->getRBFPoseCount(), 0u);
}

// The archive refuses a name table its filters cannot count by itself, also where no index is looked up in it: under
// a LOD constraint, and for the channel names under UnknownLayerPolicy::Ignore without one.
TEST_F(MalformedInputTest, ArchiveRefusesANameTablePastThe16BitCountOfItsFilters) {
    pma::AlignedMemoryResource amr;
    auto fixture = pma::makeScoped<trio::MemoryStream>();
    rewriteRaw<dna::RawV28, dna::DecodedV28>(setNothingListedOrOutput, fixture.get(), &amr);
    ASSERT_TRUE(archiveAccepts(fixture.get(), 1u, dna::UnknownLayerPolicy::Preserve, &amr));
    ASSERT_TRUE(archiveAccepts(fixture.get(), 0u, dna::UnknownLayerPolicy::Ignore, &amr));

    for (const auto mutate : {setMeshNamesPast16BitCountUnlisted,
                              setBlendShapeChannelNamesPast16BitCountUnlisted,
                              setAnimatedMapNamesPast16BitCountUnlisted}) {
        auto crafted = pma::makeScoped<trio::MemoryStream>();
        rewriteRaw<dna::RawV28, dna::DecodedV28>(mutate, crafted.get(), &amr);
        ASSERT_FALSE(archiveAccepts(crafted.get(), 1u, dna::UnknownLayerPolicy::Preserve, &amr));
    }
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    rewriteRaw<dna::RawV28, dna::DecodedV28>(setBlendShapeChannelNamesPast16BitCountUnlisted, crafted.get(), &amr);
    ASSERT_FALSE(archiveAccepts(crafted.get(), 0u, dna::UnknownLayerPolicy::Ignore, &amr));
}

// The reader answers the length of a definition name table as a 16-bit count: 65535 names are read and counted, and
// one name more, whose count would answer 0, is refused. The definition is read alone: nothing later in the read
// judges the table.
TEST_F(MalformedInputTest, DefinitionNameTableIsCountedIn16Bits) {
    using Names = decltype(dna::RawDefinition::jointNames);
    struct NameTable {
        Names dna::RawDefinition::* names;
        std::uint16_t (*count)(const dna::BinaryStreamReader*);
    };
    const NameTable tables[] = {
        {&dna::RawDefinition::guiControlNames,
         [](const dna::BinaryStreamReader* reader) { return reader->getGUIControlCount(); }},
        {&dna::RawDefinition::rawControlNames,
         [](const dna::BinaryStreamReader* reader) { return reader->getRawControlCount(); }},
        {&dna::RawDefinition::jointNames, [](const dna::BinaryStreamReader* reader) { return reader->getJointCount(); }},
        {&dna::RawDefinition::blendShapeChannelNames,
         [](const dna::BinaryStreamReader* reader) { return reader->getBlendShapeChannelCount(); }},
        {&dna::RawDefinition::animatedMapNames,
         [](const dna::BinaryStreamReader* reader) { return reader->getAnimatedMapCount(); }},
        {&dna::RawDefinition::meshNames, [](const dna::BinaryStreamReader* reader) { return reader->getMeshCount(); }}};
    pma::AlignedMemoryResource amr;
    dna::Configuration config;
    config.layer = dna::DataLayer::Definition;
    for (const auto& table : tables) {
        auto atCount = pma::makeScoped<trio::MemoryStream>();
        auto reader = rewriteRaw<dna::RawV28, dna::DecodedV28>(
            [&table](dna::DNA& raw) { (raw.definition.*table.names).resize(past16Bits - 1u); },
            atCount.get(),
            &amr,
            config);
        ASSERT_TRUE(dna::Status::isOk());
        ASSERT_EQ(table.count(reader.get()), past16Bits - 1u);

        auto pastCount = pma::makeScoped<trio::MemoryStream>();
        rewriteRaw<dna::RawV28, dna::DecodedV28>([&table](dna::DNA& raw) { (raw.definition.*table.names).resize(past16Bits); },
                                                 pastCount.get(),
                                                 &amr,
                                                 config);
        ASSERT_FALSE(dna::Status::isOk());
        ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
    }
}

// A copy the archive refuses is all or nothing: the writer holds no part of the source, as one never given a source,
// and the status names the refusal.
TEST_F(MalformedInputTest, RefusedCopyLeavesTheWriterEmptyAndSetsInvalidDataError) {
    pma::AlignedMemoryResource amr;
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    auto reader = rewriteRaw<dna::RawV28, dna::DecodedV28>(setMismatchedSkinWeights, crafted.get(), &amr);
    ASSERT_FALSE(dna::Status::isOk());
    sc::StatusProvider::reset();

    auto copied = pma::makeScoped<trio::MemoryStream>();
    auto writer = dna::makeScoped<dna::BinaryStreamWriter>(copied.get());
    writer->setFrom(reader.get());
    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);

    auto untouched = pma::makeScoped<trio::MemoryStream>();
    auto sourceless = dna::makeScoped<dna::BinaryStreamWriter>(untouched.get());
    const auto expectedBytes = writtenBytes(sourceless.get(), untouched.get());
    ASSERT_FALSE(expectedBytes.empty());
    ASSERT_EQ(writtenBytes(writer.get(), copied.get()), expectedBytes);
}

// A reader that unloaded every layer reads its stream again, into its own layers: the assignment that empties its DNA
// used to leave it naming the layers of a temporary.
TEST_F(MalformedInputTest, ReaderReadsAgainAfterUnloadingEveryLayer) {
    const auto bytes = dna::RawV28::getBytes();
    auto stream = pma::makeScoped<trio::MemoryStream>();
    stream->write(bytes.data(), bytes.size());
    stream->seek(0);
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(stream.get());
    reader->read();
    ASSERT_TRUE(dna::Status::isOk());
    const auto jointCount = reader->getJointCount();
    ASSERT_NE(jointCount, 0u);

    reader->unload(dna::DataLayer::All);
    ASSERT_EQ(reader->getJointCount(), 0u);
    reader->read();
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(reader->getJointCount(), jointCount);
}

namespace {

dna::RawMLOperation& firstOperationOfTheSecondSet(dna::DNA& raw) {
    return raw.machineLearnedBehaviorExt.mlbTypeData[0].operations[1][0];
}

// One operation more than sets to find it in
void setMLOperationSetDependenciesShorterThanOperationDependencies(dna::DNA& raw) {
    auto& operation = firstOperationOfTheSecondSet(raw);
    operation.mlOperationDependencyIndices.resize(operation.mlOperationSetDependencyIndices.size() + 1u);
}

void setMLOperationSetDependenciesLongerThanOperationDependencies(dna::DNA& raw) {
    auto& operation = firstOperationOfTheSecondSet(raw);
    operation.mlOperationSetDependencyIndices.resize(operation.mlOperationDependencyIndices.size() + 1u);
}

// The two sides of the mapping are stored with a length each
struct MappingTargets : dna::RawSurjectiveMapping<std::uint16_t> {
    static void dropLast(dna::RawSurjectiveMapping<std::uint16_t>& mapping) {
        (mapping.*(&MappingTargets::to)).pop_back();
    }
};

void setMeshLODIndexPastTheTableAndUnequalMapping(dna::DNA& raw) {
    nameIndexPastTheTable(raw.definition.lodMeshMapping);
    MappingTargets::dropLast(raw.definition.meshBlendShapeChannelMapping);
}

void setBlendShapeChannelLODIndexPastTheTableAndUnequalMapping(dna::DNA& raw) {
    nameIndexPastTheTable(raw.definition.lodBlendShapeMapping);
    MappingTargets::dropLast(raw.definition.meshBlendShapeChannelMapping);
}

void setJointGroupOutputPastTheJointsAndNoValues(dna::DNA& raw) {
    setJointGroupOutputPastTheJoints(raw);
    for (auto& group : raw.behavior.joints.jointGroups) {
        group.values.clear();
    }
}

}  // namespace

// Under a LOD constraint the filter looks up, for every operation index an operation depends on, the set at the same
// place: an operation naming fewer sets than operations is refused, where the filter used to read past the sets.
TEST_F(MalformedInputTest, MLOperationSetDependenciesShorterThanOperationDependenciesUnderLODConstraintSetInvalidDataError) {
    pma::AlignedMemoryResource amr;
    dna::Configuration config;
    config.maxLOD = 1u;
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    rewriteRaw<dna::RawV28, dna::DecodedV28>(setMLOperationSetDependenciesShorterThanOperationDependencies,
                                             crafted.get(),
                                             &amr,
                                             config);
    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
}

// The two lists are judged only against the walk that pairs them: more sets than operations are read under a LOD
// constraint, and a read no constraint filters hands both lists out as stored.
TEST_F(MalformedInputTest, MLOperationDependencyListsAreReadWhereTheLODFilterMissesNoSet) {
    pma::AlignedMemoryResource amr;
    dna::Configuration config;
    config.maxLOD = 1u;
    auto longer = pma::makeScoped<trio::MemoryStream>();
    rewriteRaw<dna::RawV28, dna::DecodedV28>(setMLOperationSetDependenciesLongerThanOperationDependencies,
                                             longer.get(),
                                             &amr,
                                             config);
    ASSERT_TRUE(dna::Status::isOk());

    auto shorter = pma::makeScoped<trio::MemoryStream>();
    auto reader = rewriteRaw<dna::RawV28, dna::DecodedV28>(setMLOperationSetDependenciesShorterThanOperationDependencies,
                                                           shorter.get(),
                                                           &amr);
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(reader->getMLOperationDependencyOperationIndices(0u, 1u, 0u).size(),
              reader->getMLOperationDependencyOperationSetIndices(0u, 1u, 0u).size() + 1u);
}

// A read refused for an index its filters do not hold returns ahead of the walk that asserts the shape of what the
// index belongs to, so a second defect of the same file - a mapping of unequal sides, a joint group without the values
// of its rows - trips no assert.
TEST_F(MalformedInputTest, ReadRefusedForAnIndexDoesNotWalkWhatTheIndexBelongsTo) {
    pma::AlignedMemoryResource amr;
    dna::Configuration constrained;
    constrained.maxLOD = 1u;
    for (const auto mutate : {setMeshLODIndexPastTheTableAndUnequalMapping, setJointGroupOutputPastTheJointsAndNoValues}) {
        auto crafted = pma::makeScoped<trio::MemoryStream>();
        rewriteRaw<dna::RawV28, dna::DecodedV28>(mutate, crafted.get(), &amr, constrained);
        ASSERT_FALSE(dna::Status::isOk());
        ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
    }

    // Without a LOD constraint the blend shape filter is the first to walk the mapping
    dna::Configuration ignoring;
    ignoring.unknownLayerPolicy = dna::UnknownLayerPolicy::Ignore;
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    rewriteRaw<dna::RawV28, dna::DecodedV28>(setBlendShapeChannelLODIndexPastTheTableAndUnequalMapping,
                                             crafted.get(),
                                             &amr,
                                             ignoring);
    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
}

namespace {

// Under maxLOD = 1 joints 0 to 3 are kept and joint 5 is not: the first setup is dropped and the filter writes the
// second one, three kept output joints with the given blend weights, into its place
template<typename TSetup>
void setOutputJointsOfTheSecondSetup(TSetup& first,
                                     TSetup& second,
                                     dna::DynArray<std::uint16_t> TSetup::* outputJointIndices,
                                     dna::DynArray<float> TSetup::* blendWeights,
                                     std::size_t blendWeightCount) {
    const std::uint16_t dropped[] = {5u};
    const std::uint16_t kept[] = {3u, 0u, 1u};
    const float weights[] = {0.5f, 0.25f, 0.125f, 8.0f};
    (first.*outputJointIndices).assign(dropped, dropped + 1u);
    (second.*outputJointIndices).assign(kept, kept + 3u);
    (second.*blendWeights).assign(weights, weights + blendWeightCount);
}

void setTwistBlendWeights(dna::DNA& raw, std::size_t blendWeightCount) {
    auto& twists = raw.twistSwingBehavior.twists;
    setOutputJointsOfTheSecondSetup(twists[0],
                                    twists[1],
                                    &dna::RawTwist::twistOutputJointIndices,
                                    &dna::RawTwist::twistBlendWeights,
                                    blendWeightCount);
}

void setSwingBlendWeights(dna::DNA& raw, std::size_t blendWeightCount) {
    auto& swings = raw.twistSwingBehavior.swings;
    setOutputJointsOfTheSecondSetup(swings[0],
                                    swings[1],
                                    &dna::RawSwing::swingOutputJointIndices,
                                    &dna::RawSwing::swingBlendWeights,
                                    blendWeightCount);
}

void setTwistBlendWeightsShorterThanOutputJoints(dna::DNA& raw) {
    setTwistBlendWeights(raw, 1u);
}

void setSwingBlendWeightsShorterThanOutputJoints(dna::DNA& raw) {
    setSwingBlendWeights(raw, 1u);
}

void setTwistAndSwingBlendWeightsLongerThanOutputJoints(dna::DNA& raw) {
    setTwistBlendWeights(raw, 4u);
    setSwingBlendWeights(raw, 4u);
}

template<typename TComponent>
void resizeByOne(TComponent& component, bool longer) {
    component.resize(longer ? component.size() + 1u : component.size() - 1u);
}

using ResizeComponent = void (*)(dna::DNA& raw, bool longer);

// Every component of every table whose components the reader walks together
const ResizeComponent componentsWalkedTogether[] = {
    [](dna::DNA& raw, bool longer) { resizeByOne(raw.definition.neutralJointTranslations.xs, longer); },
    [](dna::DNA& raw, bool longer) { resizeByOne(raw.definition.neutralJointTranslations.ys, longer); },
    [](dna::DNA& raw, bool longer) { resizeByOne(raw.definition.neutralJointTranslations.zs, longer); },
    [](dna::DNA& raw, bool longer) { resizeByOne(raw.definition.neutralJointRotations.xs, longer); },
    [](dna::DNA& raw, bool longer) { resizeByOne(raw.definition.neutralJointRotations.ys, longer); },
    [](dna::DNA& raw, bool longer) { resizeByOne(raw.definition.neutralJointRotations.zs, longer); },
    [](dna::DNA& raw, bool longer) { resizeByOne(raw.geometry.meshes[0].positions.xs, longer); },
    [](dna::DNA& raw, bool longer) { resizeByOne(raw.geometry.meshes[0].positions.ys, longer); },
    [](dna::DNA& raw, bool longer) { resizeByOne(raw.geometry.meshes[0].positions.zs, longer); },
    [](dna::DNA& raw, bool longer) { resizeByOne(raw.geometry.meshes[0].textureCoordinates.us, longer); },
    [](dna::DNA& raw, bool longer) { resizeByOne(raw.geometry.meshes[0].textureCoordinates.vs, longer); },
    [](dna::DNA& raw, bool longer) { resizeByOne(raw.geometry.meshes[0].normals.xs, longer); },
    [](dna::DNA& raw, bool longer) { resizeByOne(raw.geometry.meshes[0].normals.ys, longer); },
    [](dna::DNA& raw, bool longer) { resizeByOne(raw.geometry.meshes[0].normals.zs, longer); },
    [](dna::DNA& raw, bool longer) { resizeByOne(raw.geometry.meshes[0].layouts.positions, longer); },
    [](dna::DNA& raw, bool longer) { resizeByOne(raw.geometry.meshes[0].layouts.textureCoordinates, longer); },
    [](dna::DNA& raw, bool longer) { resizeByOne(raw.geometry.meshes[0].layouts.normals, longer); },
    [](dna::DNA& raw, bool longer) { resizeByOne(raw.geometry.meshes[1].blendShapeTargets[0].deltas.xs, longer); },
    [](dna::DNA& raw, bool longer) { resizeByOne(raw.geometry.meshes[1].blendShapeTargets[0].deltas.ys, longer); },
    [](dna::DNA& raw, bool longer) { resizeByOne(raw.geometry.meshes[1].blendShapeTargets[0].deltas.zs, longer); }};

}  // namespace

// Under a LOD constraint the joint filter reads a blend weight for every output joint it keeps: a twist or a swing
// holding fewer blend weights than output joints is refused, where the filter used to read past the weights.
TEST_F(MalformedInputTest, TwistSwingBlendWeightsShorterThanOutputJointsUnderLODConstraintSetInvalidDataError) {
    pma::AlignedMemoryResource amr;
    dna::Configuration config;
    config.maxLOD = 1u;
    for (const auto mutate : {setTwistBlendWeightsShorterThanOutputJoints, setSwingBlendWeightsShorterThanOutputJoints}) {
        auto crafted = pma::makeScoped<trio::MemoryStream>();
        rewriteRaw<dna::RawV28, dna::DecodedV28>(mutate, crafted.get(), &amr, config);
        ASSERT_FALSE(dna::Status::isOk());
        ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
    }
}

// The blend weights are judged only against the filter that reads them: more weights than output joints are read
// under a LOD constraint and cut to the joints kept, and a read no constraint filters hands both lists out as stored.
TEST_F(MalformedInputTest, TwistSwingBlendWeightsAreReadWhereTheJointFilterMissesNone) {
    pma::AlignedMemoryResource amr;
    dna::Configuration config;
    config.maxLOD = 1u;
    auto longer = pma::makeScoped<trio::MemoryStream>();
    auto filtered =
        rewriteRaw<dna::RawV28, dna::DecodedV28>(setTwistAndSwingBlendWeightsLongerThanOutputJoints, longer.get(), &amr, config);
    ASSERT_TRUE(dna::Status::isOk());
    const float keptWeights[] = {0.5f, 0.25f, 0.125f};
    ASSERT_EQ(filtered->getTwistCount(), 1u);
    ASSERT_EQ(filtered->getTwistOutputJointIndices(0u).size(), 3u);
    ASSERT_EQ(filtered->getTwistBlendWeights(0u).size(), 3u);
    ASSERT_ELEMENTS_EQ(filtered->getTwistBlendWeights(0u), keptWeights, 3u);
    ASSERT_EQ(filtered->getSwingCount(), 1u);
    ASSERT_EQ(filtered->getSwingOutputJointIndices(0u).size(), 3u);
    ASSERT_EQ(filtered->getSwingBlendWeights(0u).size(), 3u);
    ASSERT_ELEMENTS_EQ(filtered->getSwingBlendWeights(0u), keptWeights, 3u);

    auto shortTwist = pma::makeScoped<trio::MemoryStream>();
    auto twistReader =
        rewriteRaw<dna::RawV28, dna::DecodedV28>(setTwistBlendWeightsShorterThanOutputJoints, shortTwist.get(), &amr);
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(twistReader->getTwistOutputJointIndices(1u).size(), 3u);
    ASSERT_EQ(twistReader->getTwistBlendWeights(1u).size(), 1u);

    auto shortSwing = pma::makeScoped<trio::MemoryStream>();
    auto swingReader =
        rewriteRaw<dna::RawV28, dna::DecodedV28>(setSwingBlendWeightsShorterThanOutputJoints, shortSwing.get(), &amr);
    ASSERT_TRUE(dna::Status::isOk());
    ASSERT_EQ(swingReader->getSwingOutputJointIndices(1u).size(), 3u);
    ASSERT_EQ(swingReader->getSwingBlendWeights(1u).size(), 1u);
}

// A table whose components differ in length is refused, with and without the coordinate system conversion, where
// the read answered Ok and its walks went past the shorter component.
TEST_F(MalformedInputTest, ComponentsOfOneTableOfUnequalLengthSetInvalidDataError) {
    pma::AlignedMemoryResource amr;
    dna::Configuration converting;
    converting.coordinateSystem = {dna::Direction::left, dna::Direction::up, dna::Direction::front};
    converting.coordinateSystemTransformPolicy = dna::CoordinateSystemTransformPolicy::Transform;
    const dna::Configuration configs[] = {dna::Configuration{}, converting};
    for (const auto& config : configs) {
        auto fixture = pma::makeScoped<trio::MemoryStream>();
        rewriteRaw<dna::RawV28, dna::DecodedV28>(setNothing, fixture.get(), &amr, config);
        ASSERT_TRUE(dna::Status::isOk());

        for (const auto resize : componentsWalkedTogether) {
            for (const bool longer : {false, true}) {
                auto crafted = pma::makeScoped<trio::MemoryStream>();
                rewriteRaw<dna::RawV28, dna::DecodedV28>([resize, longer](dna::DNA& raw) { resize(raw, longer); },
                                                         crafted.get(),
                                                         &amr,
                                                         config);
                ASSERT_FALSE(dna::Status::isOk());
                ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
            }
        }
    }
}

// A reader refused for such a table still holds it: its accessors answer the entries every component holds and
// nothing past them, so a caller that walks it by its counts, or copies it, reads inside what was read.
TEST_F(MalformedInputTest, ReaderRefusedForUnequalComponentsAnswersNoEntryPastTheShortest) {
    pma::AlignedMemoryResource amr;
    for (const auto resize : componentsWalkedTogether) {
        for (const bool longer : {false, true}) {
            auto crafted = pma::makeScoped<trio::MemoryStream>();
            auto reader = rewriteRaw<dna::RawV28, dna::DecodedV28>([resize, longer](dna::DNA& raw) { resize(raw, longer); },
                                                                   crafted.get(),
                                                                   &amr);
            ASSERT_FALSE(dna::Status::isOk());
            sc::StatusProvider::reset();

            const auto translationCount = static_cast<std::uint16_t>(reader->getNeutralJointTranslationXs().size());
            for (std::uint16_t i = {}; i < translationCount; ++i) {
                reader->getNeutralJointTranslation(i);
                reader->getNeutralJointRotation(i);
            }
            for (std::uint16_t mi = {}; mi < reader->getMeshCount(); ++mi) {
                for (std::uint32_t i = {}; i < reader->getVertexPositionCount(mi); ++i) {
                    reader->getVertexPosition(mi, i);
                }
                for (std::uint32_t i = {}; i < reader->getVertexTextureCoordinateCount(mi); ++i) {
                    reader->getVertexTextureCoordinate(mi, i);
                }
                for (std::uint32_t i = {}; i < reader->getVertexNormalCount(mi); ++i) {
                    reader->getVertexNormal(mi, i);
                }
                for (std::uint32_t i = {}; i < reader->getVertexLayoutCount(mi); ++i) {
                    reader->getVertexLayout(mi, i);
                }
                for (std::uint16_t ti = {}; ti < reader->getBlendShapeTargetCount(mi); ++ti) {
                    for (std::uint32_t i = {}; i < reader->getBlendShapeTargetDeltaCount(mi, ti); ++i) {
                        reader->getBlendShapeTargetDelta(mi, ti, i);
                    }
                }
            }
            auto copied = pma::makeScoped<trio::MemoryStream>();
            auto writer = dna::makeScoped<dna::BinaryStreamWriter>(copied.get());
            writer->setFrom(static_cast<const dna::Reader*>(reader.get()));
            sc::StatusProvider::reset();
        }
    }

    // One table of each raw type, its last component one entry short: the entry the others still hold is not answered
    auto shortTranslations = pma::makeScoped<trio::MemoryStream>();
    auto translations = rewriteRaw<dna::RawV28, dna::DecodedV28>(
        [](dna::DNA& raw) { resizeByOne(raw.definition.neutralJointTranslations.zs, false); },
        shortTranslations.get(),
        &amr);
    const auto lastTranslation = static_cast<std::uint16_t>(translations->getNeutralJointTranslationZs().size());
    ASSERT_NE(translations->getNeutralJointTranslationXs()[lastTranslation], 0.0f);
    ASSERT_EQ(translations->getNeutralJointTranslation(lastTranslation).x, 0.0f);

    auto shortCoordinates = pma::makeScoped<trio::MemoryStream>();
    auto coordinates = rewriteRaw<dna::RawV28, dna::DecodedV28>(
        [](dna::DNA& raw) { resizeByOne(raw.geometry.meshes[0].textureCoordinates.vs, false); },
        shortCoordinates.get(),
        &amr);
    const auto lastCoordinate = static_cast<std::uint32_t>(coordinates->getVertexTextureCoordinateVs(0u).size());
    ASSERT_NE(coordinates->getVertexTextureCoordinateUs(0u)[lastCoordinate], 0.0f);
    ASSERT_EQ(coordinates->getVertexTextureCoordinate(0u, lastCoordinate).u, 0.0f);

    auto shortLayouts = pma::makeScoped<trio::MemoryStream>();
    auto layouts = rewriteRaw<dna::RawV28, dna::DecodedV28>(
        [](dna::DNA& raw) { resizeByOne(raw.geometry.meshes[0].layouts.normals, false); },
        shortLayouts.get(),
        &amr);
    const auto lastLayout = static_cast<std::uint32_t>(layouts->getVertexLayoutNormalIndices(0u).size());
    ASSERT_NE(layouts->getVertexLayoutPositionIndices(0u)[lastLayout], 0u);
    ASSERT_EQ(layouts->getVertexLayout(0u, lastLayout).position, 0u);
}

namespace {

// Records the largest single request, so a test can hold every allocation of a read to the size of its stream
class LargestRequestMemoryResource : public pma::MemoryResource {
public:
    void* allocate(std::size_t size, std::size_t alignment) override {
        largest = (size > largest ? size : largest);
        return upstream.allocate(size, alignment);
    }

    void deallocate(void* ptr, std::size_t size, std::size_t alignment) override {
        upstream.deallocate(ptr, size, alignment);
    }

    std::size_t largestRequest() const {
        return largest;
    }

private:
    pma::AlignedMemoryResource upstream;
    std::size_t largest = 0ul;
};

// The v28 fixture rewritten through the public writer by `mutate`, read back under the LOD window [1, 1] of its two LODs,
// the LOD-filtered path. The window is closed so the constraint holds one LOD, not every LOD up to the 16-bit default
template<typename TMutate>
void readV28UnderLODConstraint(TMutate mutate, trio::MemoryStream* crafted, LargestRequestMemoryResource* memRes) {
    const auto bytes = dna::RawV28::getBytes();
    auto source = pma::makeScoped<trio::MemoryStream>();
    source->write(bytes.data(), bytes.size());
    source->seek(0);
    auto sourceReader = dna::makeScoped<dna::BinaryStreamReader>(source.get());
    sourceReader->read();
    ASSERT_TRUE(dna::Status::isOk());

    auto writer = dna::makeScoped<dna::BinaryStreamWriter>(crafted);
    writer->setFrom(sourceReader.get());
    mutate(sourceReader.get(), writer.get());
    writer->write();
    ASSERT_TRUE(dna::Status::isOk());

    crafted->seek(0);
    dna::Configuration config;
    config.maxLOD = 1u;
    config.minLOD = 1u;
    auto reader = dna::makeScoped<dna::BinaryStreamReader>(crafted, config, memRes);
    reader->read();
}

template<typename TMutate>
void expectRefusedWithinTheStream(TMutate mutate) {
    LargestRequestMemoryResource memRes;
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    readV28UnderLODConstraint(mutate, crafted.get(), &memRes);
    ASSERT_FALSE(dna::Status::isOk());
    ASSERT_EQ(dna::Status::get().code, dna::StreamReader::InvalidDataError.code);
    ASSERT_LE(memRes.largestRequest(), crafted->size());
}

template<typename TMutate>
void expectLoaded(TMutate mutate) {
    LargestRequestMemoryResource memRes;
    auto crafted = pma::makeScoped<trio::MemoryStream>();
    readV28UnderLODConstraint(mutate, crafted.get(), &memRes);
    ASSERT_TRUE(dna::Status::isOk());
}

constexpr std::uint16_t declaredRowsPastTheStream = 60000u;

void setJointGroupRows(dna::BinaryStreamWriter* writer, std::uint16_t rows) {
    const std::uint16_t lods[] = {rows, rows};
    writer->setJointGroupLODs(0u, lods, 2u);
}

void setJointGroupColumns(const dna::BinaryStreamReader* source, dna::BinaryStreamWriter* writer, std::size_t columns) {
    const auto stored = source->getJointGroupInputIndices(0u);
    std::vector<std::uint16_t> inputIndices(columns, stored[0]);
    writer->setJointGroupInputIndices(0u, inputIndices.data(), static_cast<std::uint16_t>(columns));
}

void setBlendShapeChannelRows(dna::BinaryStreamWriter* writer, std::uint16_t rows) {
    const std::uint16_t lods[] = {rows, rows};
    writer->setBlendShapeChannelLODs(lods, 2u);
}

void setAnimatedMapRows(dna::BinaryStreamWriter* writer, std::uint16_t rows) {
    const std::uint16_t lods[] = {rows, rows};
    writer->setAnimatedMapLODs(lods, 2u);
}

std::uint16_t storedJointGroupRows(const dna::BinaryStreamReader* source) {
    return static_cast<std::uint16_t>(source->getJointGroupOutputIndices(0u).size());
}

std::uint16_t storedBlendShapeChannelRows(const dna::BinaryStreamReader* source) {
    return static_cast<std::uint16_t>(source->getBlendShapeChannelInputIndices().size());
}

std::uint16_t storedAnimatedMapRows(const dna::BinaryStreamReader* source) {
    return static_cast<std::uint16_t>(source->getAnimatedMapInputIndices().size());
}

}  // namespace

// The filtered reader reads a joint group's output indices and values as a prefix of their stored lists, sized by the
// group's LOD row count and its input index count, which the file states apart from the lists
TEST_F(MalformedInputTest, JointGroupRowsPastTheStoredRowsSetInvalidDataErrorUnderLODConstraint) {
    expectRefusedWithinTheStream([](const dna::BinaryStreamReader* /*unused*/, dna::BinaryStreamWriter* writer) {
        setJointGroupRows(writer, declaredRowsPastTheStream);
    });
}

TEST_F(MalformedInputTest, JointGroupColumnsPastTheStoredValuesSetInvalidDataErrorUnderLODConstraint) {
    expectRefusedWithinTheStream([](const dna::BinaryStreamReader* source, dna::BinaryStreamWriter* writer) {
        setJointGroupColumns(source, writer, 30000ul);
    });
}

TEST_F(MalformedInputTest, JointGroupRowsAtTheStoredRowsLoadUnderLODConstraint) {
    expectLoaded([](const dna::BinaryStreamReader* source, dna::BinaryStreamWriter* writer) {
        setJointGroupRows(writer, storedJointGroupRows(source));
    });
}

TEST_F(MalformedInputTest, JointGroupRowsOnePastTheStoredRowsSetInvalidDataErrorUnderLODConstraint) {
    expectRefusedWithinTheStream([](const dna::BinaryStreamReader* source, dna::BinaryStreamWriter* writer) {
        setJointGroupRows(writer, static_cast<std::uint16_t>(storedJointGroupRows(source) + 1u));
    });
}

TEST_F(MalformedInputTest, JointGroupColumnsOnePastTheStoredValuesSetInvalidDataErrorUnderLODConstraint) {
    expectRefusedWithinTheStream([](const dna::BinaryStreamReader* source, dna::BinaryStreamWriter* writer) {
        setJointGroupColumns(source, writer, source->getJointGroupInputIndices(0u).size() + 1ul);
    });
}

TEST_F(MalformedInputTest, BlendShapeChannelRowsPastTheStoredRowsSetInvalidDataErrorUnderLODConstraint) {
    expectRefusedWithinTheStream([](const dna::BinaryStreamReader* /*unused*/, dna::BinaryStreamWriter* writer) {
        setBlendShapeChannelRows(writer, declaredRowsPastTheStream);
    });
}

TEST_F(MalformedInputTest, BlendShapeChannelRowsAtTheStoredRowsLoadUnderLODConstraint) {
    expectLoaded([](const dna::BinaryStreamReader* source, dna::BinaryStreamWriter* writer) {
        setBlendShapeChannelRows(writer, storedBlendShapeChannelRows(source));
    });
}

TEST_F(MalformedInputTest, BlendShapeChannelRowsOnePastTheStoredRowsSetInvalidDataErrorUnderLODConstraint) {
    expectRefusedWithinTheStream([](const dna::BinaryStreamReader* source, dna::BinaryStreamWriter* writer) {
        setBlendShapeChannelRows(writer, static_cast<std::uint16_t>(storedBlendShapeChannelRows(source) + 1u));
    });
}

TEST_F(MalformedInputTest, AnimatedMapRowsPastTheStoredRowsSetInvalidDataErrorUnderLODConstraint) {
    expectRefusedWithinTheStream([](const dna::BinaryStreamReader* /*unused*/, dna::BinaryStreamWriter* writer) {
        setAnimatedMapRows(writer, declaredRowsPastTheStream);
    });
}

TEST_F(MalformedInputTest, AnimatedMapRowsAtTheStoredRowsLoadUnderLODConstraint) {
    expectLoaded([](const dna::BinaryStreamReader* source, dna::BinaryStreamWriter* writer) {
        setAnimatedMapRows(writer, storedAnimatedMapRows(source));
    });
}

TEST_F(MalformedInputTest, AnimatedMapRowsOnePastTheStoredRowsSetInvalidDataErrorUnderLODConstraint) {
    expectRefusedWithinTheStream([](const dna::BinaryStreamReader* source, dna::BinaryStreamWriter* writer) {
        setAnimatedMapRows(writer, static_cast<std::uint16_t>(storedAnimatedMapRows(source) + 1u));
    });
}

TEST_F(MalformedInputTest, JointGroupValuesOneShortOfRowsTimesColumnsSetInvalidDataErrorUnderLODConstraint) {
    expectRefusedWithinTheStream([](const dna::BinaryStreamReader* source, dna::BinaryStreamWriter* writer) {
        const auto rows = storedJointGroupRows(source);
        setJointGroupRows(writer, rows);
        const auto stored = source->getJointGroupValues(0u);
        const auto columns = source->getJointGroupInputIndices(0u).size();
        ASSERT_EQ(stored.size(), rows * columns);
        writer->setJointGroupValues(0u, stored.data(), static_cast<std::uint32_t>(stored.size() - 1ul));
    });
}

TEST_F(MalformedInputTest, BlendShapeChannelOutputIndicesShorterThanTheRowsSetInvalidDataErrorUnderLODConstraint) {
    expectRefusedWithinTheStream([](const dna::BinaryStreamReader* source, dna::BinaryStreamWriter* writer) {
        const auto rows = storedBlendShapeChannelRows(source);
        setBlendShapeChannelRows(writer, rows);
        writer->setBlendShapeChannelOutputIndices(source->getBlendShapeChannelOutputIndices().data(),
                                                  static_cast<std::uint16_t>(rows - 1u));
    });
}

TEST_F(MalformedInputTest, AnimatedMapFromValuesShorterThanTheRowsSetInvalidDataErrorUnderLODConstraint) {
    expectRefusedWithinTheStream([](const dna::BinaryStreamReader* source, dna::BinaryStreamWriter* writer) {
        const auto rows = storedAnimatedMapRows(source);
        setAnimatedMapRows(writer, rows);
        writer->setAnimatedMapFromValues(source->getAnimatedMapFromValues().data(), static_cast<std::uint16_t>(rows - 1u));
    });
}

namespace {

constexpr std::uint16_t craftedJointGroupRows = 60u;
constexpr std::uint16_t craftedJointGroupColumns = 50u;
constexpr std::uint32_t craftedJointGroupValues = static_cast<std::uint32_t>(craftedJointGroupRows * craftedJointGroupColumns);

// The v28 fixture's descriptor and definition ahead of a joints section written field by field, so a list can state a
// length its stream does not hold
class CraftedJoints {
public:
    explicit CraftedJoints(pma::MemoryResource* memRes_) :
        memRes{memRes_},
        fixture{memRes_},
        stream{pma::makeScoped<trio::MemoryStream>()},
        output{stream.get()} {
        const auto bytes = dna::RawV28::getBytes();
        auto source = pma::makeScoped<trio::MemoryStream>();
        source->write(bytes.data(), bytes.size());
        source->seek(0);
        trio::FailurePreservingStreamWrapper wrappedSource{source.get()};
        dna::LODConstraint unconstrained{0u, static_cast<std::uint16_t>(dna::DecodedV28::lodCount[0] - 1u), memRes};
        dna::FilteredBinaryInputArchive input{&wrappedSource, dna::DataLayer::All, std::move(unconstrained), memRes};
        input >> fixture;
        EXPECT_TRUE(input.isOk());
        // The layers' own wrappers seek through an index table this stream does not hold
        output << static_cast<dna::RawDescriptor&>(fixture.descriptor) << static_cast<dna::RawDefinition&>(fixture.definition);
        std::uint16_t rowCount = craftedJointGroupRows;
        std::uint16_t colCount = craftedJointGroupColumns;
        output << rowCount << colCount;
    }

    template<typename T>
    void write(T value) {
        output << value;
    }

    // A joint group of `rows` rows of an output the window [1, 1] keeps and of the crafted columns, up to its values list,
    // which states `statedValues` and holds `values`
    void writeGroupUpToItsValues(std::uint16_t rows, std::uint32_t statedValues, const std::vector<float>& values) {
        const auto& kept = fixture.behavior.joints.jointGroups[0];
        EXPECT_GE(kept.lods[1], 1u);
        dna::RawJointGroup group{memRes};
        const std::uint16_t lods[] = {rows, rows};
        group.lods.assign(lods, lods + 2ul);
        group.inputIndices.resize(craftedJointGroupColumns);
        group.outputIndices.resize(rows);
        std::fill(group.outputIndices.begin(), group.outputIndices.end(), kept.outputIndices[0]);
        output << group.lods << group.inputIndices << group.outputIndices << statedValues;
        for (auto value : values) {
            output << value;
        }
    }

    std::uint64_t position() {
        output.sync();
        return stream->tell();
    }

    // The section read back through the filtered archive under the LOD window [1, 1]: whether the archive accepts it
    bool read(dna::RawJoints* joints, pma::MemoryResource* readMemRes) {
        output.sync();
        stream->seek(0);
        dna::RawDescriptor descriptor{readMemRes};
        dna::RawDefinition definition{readMemRes};
        trio::FailurePreservingStreamWrapper wrapped{stream.get()};
        dna::FilteredBinaryInputArchive input{&wrapped, dna::DataLayer::All, dna::LODConstraint{1u, 1u, readMemRes}, readMemRes};
        input >> descriptor;
        input >> definition;
        input >> *joints;
        return input.isOk();
    }

    trio::MemoryStream* get() {
        return stream.get();
    }

private:
    pma::MemoryResource* memRes;
    dna::DNA fixture;
    pma::ScopedPtr<trio::MemoryStream> stream;
    terse::BinaryOutputArchive<dna::BoundedIOStream> output;
};

std::vector<float> valuesFrom(float first, std::size_t length) {
    std::vector<float> values(length);
    for (std::size_t i = 0ul; i < length; ++i) {
        values[i] = first + static_cast<float>(i);
    }
    return values;
}

}  // namespace

// A values list states a length the bytes left in its stream do not hold, though the stream holds that many bytes: the
// first group, of no rows, holds a values list its read passes over
TEST_F(MalformedInputTest, JointGroupValuesStatedPastTheBytesLeftSetInvalidDataErrorWithinThemUnderLODConstraint) {
    pma::AlignedMemoryResource amr;
    CraftedJoints crafted{&amr};
    crafted.write(std::uint32_t{2u});
    crafted.writeGroupUpToItsValues(0u, craftedJointGroupValues, valuesFrom(1.0f, craftedJointGroupValues));
    crafted.write(std::uint32_t{0u});
    const std::size_t heldValues = 1000ul;
    crafted.writeGroupUpToItsValues(craftedJointGroupRows, craftedJointGroupValues, valuesFrom(1.0f, heldValues));
    ASSERT_LE(craftedJointGroupValues, crafted.get()->size());

    LargestRequestMemoryResource memRes;
    dna::RawJoints joints{&memRes};
    ASSERT_FALSE(crafted.read(&joints, &memRes));
    ASSERT_LE(memRes.largestRequest(), heldValues * sizeof(float));
}

TEST_F(MalformedInputTest, JointGroupValuesStatedOneElementPastTheBytesLeftSetInvalidDataErrorUnderLODConstraint) {
    pma::AlignedMemoryResource amr;
    CraftedJoints crafted{&amr};
    crafted.write(std::uint32_t{1u});
    const std::size_t heldValues = craftedJointGroupValues - 1ul;
    crafted.writeGroupUpToItsValues(craftedJointGroupRows, craftedJointGroupValues, valuesFrom(1.0f, heldValues));

    LargestRequestMemoryResource memRes;
    dna::RawJoints joints{&memRes};
    ASSERT_FALSE(crafted.read(&joints, &memRes));
    ASSERT_LE(memRes.largestRequest(), heldValues * sizeof(float));
    ASSERT_TRUE(joints.jointGroups.empty());
}

// The stream ends with the list: the list is read whole, and only the read of what follows it fails
TEST_F(MalformedInputTest, JointGroupValuesEndingAtTheEndOfTheStreamAreReadUnderLODConstraint) {
    pma::AlignedMemoryResource amr;
    CraftedJoints crafted{&amr};
    crafted.write(std::uint32_t{1u});
    const auto values = valuesFrom(1.0f, craftedJointGroupValues);
    crafted.writeGroupUpToItsValues(craftedJointGroupRows, craftedJointGroupValues, values);

    dna::RawJoints joints{&amr};
    crafted.read(&joints, &amr);
    ASSERT_EQ(joints.jointGroups.size(), 1u);
    const auto& read = joints.jointGroups[0].values;
    ASSERT_EQ(std::vector<float>(read.begin(), read.end()), values);
}

// The joint index list of the first of two groups states a length past its stream: the stream stays after that length
TEST_F(MalformedInputTest, JointGroupLoopReadsNothingAfterARefusedJointIndexListUnderLODConstraint) {
    pma::AlignedMemoryResource amr;
    CraftedJoints crafted{&amr};
    crafted.write(std::uint32_t{2u});
    crafted.writeGroupUpToItsValues(craftedJointGroupRows, craftedJointGroupValues, valuesFrom(1.0f, craftedJointGroupValues));
    crafted.write(std::numeric_limits<std::uint32_t>::max());
    const auto refusedAt = crafted.position();
    crafted.writeGroupUpToItsValues(craftedJointGroupRows, craftedJointGroupValues, valuesFrom(1.0f, craftedJointGroupValues));
    crafted.write(std::uint32_t{0u});

    dna::RawJoints joints{&amr};
    ASSERT_FALSE(crafted.read(&joints, &amr));
    ASSERT_EQ(crafted.get()->tell(), refusedAt);
}
