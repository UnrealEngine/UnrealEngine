// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnactests/Defs.h"
#include "dnactests/commands/FakeDNACReader.h"

#include "dnacalib/DNACalib.h"
#include "dnacalib/TypeDefs.h"

#include <array>
#include <cstdint>
#include <vector>

namespace dnac2 {

namespace {

class LODsDNAReader : public FakeDNACReader {
public:
    LODsDNAReader(std::uint16_t lodCount_) :
        lodCount{lodCount_} {
    }

    std::uint16_t getLODCount() const override {
        return lodCount;
    }

private:
    std::uint16_t lodCount;
};

class SetLODsCommandTest : public ::testing::Test {
protected:
    void SetUp() override {
        LODsDNAReader fixtures{8u};
        output = dnac2::makeScoped<dnac2::DNACalibDNAReader>(&fixtures);
    }

    void TearDown() override {
    }

protected:
    dnac2::ScopedPtr<dnac2::DNACalibDNAReader, dnac2::FactoryDestroy<dnac2::DNACalibDNAReader>> output;
};

// One mesh that every LOD lists; the last LOD lists the stray index after it, unless that index is the mesh itself
class MeshLODsDNAReader : public FakeDNACReader {
public:
    MeshLODsDNAReader(std::uint16_t lodCount_, std::uint16_t strayIndex_) :
        lodCount{lodCount_},
        indices{{0u, strayIndex_}} {
    }

    std::uint16_t getLODCount() const override {
        return lodCount;
    }

    std::uint16_t getMeshCount() const override {
        return 1u;
    }

    dna::StringView getMeshName(std::uint16_t /*unused*/) const override {
        return dna::StringView{"mesh", 4ul};
    }

    std::uint16_t getMeshIndexListCount() const override {
        return lodCount;
    }

    dna::ConstArrayView<std::uint16_t> getMeshIndicesForLOD(std::uint16_t lod) const override {
        const bool stray = (lod + 1u == lodCount) && (indices[1] != 0u);
        return dna::ConstArrayView<std::uint16_t>{indices.data(), stray ? 2ul : 1ul};
    }

private:
    std::uint16_t lodCount;
    std::array<std::uint16_t, 2> indices;
};

std::vector<char> serialize(const dna::Reader* source) {
    auto stream = dnac2::makeScoped<dnac2::MemoryStream>();
    auto writer = dnac2::makeScoped<dnac2::BinaryStreamWriter>(stream.get());
    writer->setFrom(source);
    writer->write();
    static_cast<void>(stream->seek(0ul));
    std::vector<char> bytes;
    std::array<char, 256> chunk;
    auto got = stream->read(chunk.data(), chunk.size());
    while (got.bytes != 0ul) {
        bytes.insert(bytes.end(), chunk.data(), chunk.data() + got.bytes);
        got = stream->read(chunk.data(), chunk.size());
    }
    return bytes;
}

}  // namespace

TEST_F(SetLODsCommandTest, SetLOD0) {
    std::uint16_t lod = 0u;
    dnac2::SetLODsCommand cmd(dnac2::ConstArrayView<std::uint16_t>{&lod, 1u});
    cmd.run(output.get());

    ASSERT_EQ(output->getLODCount(), 1u);
}

TEST_F(SetLODsCommandTest, SetLOD1) {
    std::uint16_t lod = 1u;
    dnac2::SetLODsCommand cmd(dnac2::ConstArrayView<std::uint16_t>{&lod, 1u});
    cmd.run(output.get());

    ASSERT_EQ(output->getLODCount(), 1u);
}

TEST_F(SetLODsCommandTest, SetLOD4) {
    std::uint16_t lod = 4u;
    dnac2::SetLODsCommand cmd(dnac2::ConstArrayView<std::uint16_t>{&lod, 1u});
    cmd.run(output.get());

    ASSERT_EQ(output->getLODCount(), 1u);
}

TEST_F(SetLODsCommandTest, SetLOD13) {
    std::array<std::uint16_t, 2> lods = {1u, 3u};
    dnac2::SetLODsCommand cmd(dnac2::ConstArrayView<std::uint16_t>{lods});
    cmd.run(output.get());

    ASSERT_EQ(output->getLODCount(), 2u);
}

TEST_F(SetLODsCommandTest, SetLOD03) {
    std::array<std::uint16_t, 2> lods = {0u, 3u};
    dnac2::SetLODsCommand cmd(dnac2::ConstArrayView<std::uint16_t>{lods});
    cmd.run(output.get());

    ASSERT_EQ(output->getLODCount(), 2u);
}

TEST_F(SetLODsCommandTest, SetLOD26) {
    std::array<std::uint16_t, 2> lods = {2u, 6u};
    dnac2::SetLODsCommand cmd(dnac2::ConstArrayView<std::uint16_t>{lods});
    cmd.run(output.get());

    ASSERT_EQ(output->getLODCount(), 2u);
}

TEST_F(SetLODsCommandTest, SetLOD246) {
    std::array<std::uint16_t, 3> lods = {2u, 4u, 6u};
    dnac2::SetLODsCommand cmd(dnac2::ConstArrayView<std::uint16_t>{lods});
    cmd.run(output.get());

    ASSERT_EQ(output->getLODCount(), 3u);
}

TEST(SetLODsCommandRefusedReadTest, MissingMeshIndexLeavesOutputUntouched) {
    MeshLODsDNAReader fixtures{2u, 5u};
    auto output = dnac2::makeScoped<dnac2::DNACalibDNAReader>(&fixtures);
    const auto before = serialize(output.get());
    ASSERT_FALSE(before.empty());

    const std::uint16_t lod = 1u;
    dnac2::SetLODsCommand cmd(dnac2::ConstArrayView<std::uint16_t>{&lod, 1u});
    cmd.run(output.get());
    // Read ahead of the serialization, whose write resets the status
    const auto code = dnac2::Status::get().code;

    ASSERT_EQ(code, dnac2::StreamReader::InvalidDataError.code);
    ASSERT_EQ(serialize(output.get()), before);
    ASSERT_EQ(output->getLODCount(), 2u);
}

TEST(SetLODsCommandRefusedReadTest, LODListDroppingMissingMeshIndexApplies) {
    MeshLODsDNAReader fixtures{2u, 5u};
    auto output = dnac2::makeScoped<dnac2::DNACalibDNAReader>(&fixtures);

    const std::uint16_t lod = 0u;
    dnac2::SetLODsCommand cmd(dnac2::ConstArrayView<std::uint16_t>{&lod, 1u});
    cmd.run(output.get());

    ASSERT_TRUE(dnac2::Status::isOk());
    ASSERT_EQ(output->getLODCount(), 1u);
}

TEST(SetLODsCommandRefusedReadTest, LODCountPastLimitLeavesOutputUntouched) {
    MeshLODsDNAReader fixtures{40u, 0u};
    auto output = dnac2::makeScoped<dnac2::DNACalibDNAReader>(&fixtures);
    const auto before = serialize(output.get());
    ASSERT_FALSE(before.empty());

    std::array<std::uint16_t, 2> lods = {2u, 4u};
    dnac2::SetLODsCommand cmd(dnac2::ConstArrayView<std::uint16_t>{lods});
    cmd.run(output.get());
    // Read ahead of the serialization, whose write resets the status
    const auto code = dnac2::Status::get().code;

    ASSERT_EQ(code, dnac2::StreamReader::InvalidDataError.code);
    ASSERT_EQ(serialize(output.get()), before);
    ASSERT_EQ(output->getLODCount(), 40u);
}

}  // namespace dnac2
