// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "gstests/splicedata/genepool/TestPool.h"

#include "genesplicer/splicedata/genepool/GenePoolInterface.h"
#include "genesplicer/splicedata/genepool/SkinWeightPool.h"
#include "genesplicer/splicedata/genepool/stream/FilteredInputArchive.h"
#include "genesplicer/types/Matrix.h"
#include "genesplicer/types/PImplExtractor.h"
#include "genesplicer/types/VariableWidthMatrix.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace gs4 {

namespace {

// Big-endian uint64 field read back as the host size type; every offset in these blobs is a few kilobytes.
std::size_t readSize(const std::vector<char>& bytes, std::size_t offset) {
    std::size_t value = 0u;
    for (std::size_t i = 0u; i < 8u; ++i) {
        value = (value << 8u) | static_cast<unsigned char>(bytes[offset + i]);
    }
    return value;
}

struct MetadataMutation {
    enum class Field {
        MeshCount,
        VertexCount,
        JointNameCount
    };
    Field field;
    std::uint32_t value;

    template<typename First, typename... Rest>
    void operator()(First&& /*unused*/, GenePoolImpl::MetaData& metadata, Rest&&... /*unused*/) {
        if (field == Field::MeshCount) {
            metadata.vertexCountPerMesh.resize(value, 0u);
        } else if (field == Field::JointNameCount) {
            metadata.jointNames.resize(value, String<char>{metadata.jointNames.get_allocator()});
        } else {
            metadata.vertexCountPerMesh[0u] = value;
        }
    }

    template<typename... Args>
    void operator()(Args&&... /*unused*/) {
    }
};

}  // namespace

class TestGenePoolInputArchive : public TestPool {
protected:
    std::vector<char> dump() {
        auto stream = makeScoped<MemoryStream>();
        GenePool pool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size())};
        pool.dump(stream.get());
        return streamContents(stream.get());
    }
};

TEST_F(TestGenePoolInputArchive, TruncatedMetadataRejectedForEveryMask) {
    const auto bytes = dump();
    ASSERT_TRUE(Status::isOk());
    // Signature + version precede the neutral-mesh offset; metadata ends immediately before that section.
    const std::size_t metadataEnd = readSize(bytes, 7u);
    ASSERT_GT(metadataEnd, 1u);
    ASSERT_LT(metadataEnd, bytes.size());
    for (std::uint8_t mask = 0u; mask <= static_cast<std::uint8_t>(GenePoolMask::All); ++mask) {
        auto stream = makeScoped<MemoryStream>();
        stream->write(bytes.data(), metadataEnd - 1u);
        stream->seek(0u);
        GenePool pool{stream.get(), static_cast<GenePoolMask>(mask)};
        EXPECT_EQ(Status::get(), GenePool::InvalidGenePool) << static_cast<unsigned>(mask);
        EXPECT_TRUE(PImplExtractor<GenePool>::get(pool)->getIsNullGenePool());
    }
}

TEST_F(TestGenePoolInputArchive, TruncatedFooterRejected) {
    const auto bytes = dump();
    ASSERT_TRUE(Status::isOk());
    auto stream = makeScoped<MemoryStream>();
    stream->write(bytes.data(), bytes.size() - 1u);
    stream->seek(0u);
    GenePool pool{stream.get()};
    EXPECT_EQ(Status::get(), GenePool::InvalidGenePool);
    EXPECT_TRUE(PImplExtractor<GenePool>::get(pool)->getIsNullGenePool());
}

TEST_F(TestGenePoolInputArchive, WrongFooterRejected) {
    auto bytes = dump();
    ASSERT_TRUE(Status::isOk());
    ASSERT_FALSE(bytes.empty());
    bytes.at(bytes.size() - 1u) = 'X';
    auto stream = makeScoped<MemoryStream>();
    stream->write(bytes.data(), bytes.size());
    stream->seek(0u);
    GenePool pool{stream.get()};
    EXPECT_EQ(Status::get(), GenePool::InvalidGenePool);
    EXPECT_TRUE(PImplExtractor<GenePool>::get(pool)->getIsNullGenePool());
}

TEST_F(TestGenePoolInputArchive, TruncatedBulkReadStaysInvalidAfterSeek) {
    auto stream = makeScoped<MemoryStream>();
    const char bytes[] = {0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0, 1};
    stream->write(bytes, sizeof(bytes));
    stream->seek(0u);
    FilteredInputArchive archive{stream.get(), GenePoolMask::All, &memRes};
    Vector<std::uint32_t> values{&memRes};
    archive >> values;
    EXPECT_FALSE(archive.isOk());
    EXPECT_EQ(archive.boundSize(1u), 0u);

    InputArchiveStream checked{stream.get()};
    checked.seek(stream->size() + 1u);
    EXPECT_FALSE(checked.isOk());
    checked.seek(0u);
    EXPECT_FALSE(checked.isOk());
}

TEST_F(TestGenePoolInputArchive, PresentSectionMeshCountMustMatchMetadata) {
    const GenePoolMask masks[] = {GenePoolMask::NeutralMeshes, GenePoolMask::BlendShapes, GenePoolMask::SkinWeights};
    for (const auto mask : masks) {
        GenePool pool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size()), mask};
        ASSERT_TRUE(Status::isOk());
        auto impl = static_cast<GenePoolImpl*>(PImplExtractor<GenePool>::get(pool));
        MetadataMutation mutation{MetadataMutation::Field::MeshCount, impl->getMeshCount() + 1u};
        impl->save(mutation);
        auto stream = makeScoped<MemoryStream>();
        pool.dump(stream.get());
        stream->seek(0u);
        GenePool reloaded{stream.get()};
        EXPECT_EQ(Status::get(), GenePool::InvalidGenePool);
        EXPECT_TRUE(PImplExtractor<GenePool>::get(reloaded)->getIsNullGenePool());
    }
}

TEST_F(TestGenePoolInputArchive, NeutralMeshMustCoverMetadataVertices) {
    GenePool pool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size()), GenePoolMask::NeutralMeshes};
    ASSERT_TRUE(Status::isOk());
    auto impl = static_cast<GenePoolImpl*>(PImplExtractor<GenePool>::get(pool));
    MetadataMutation mutation{MetadataMutation::Field::VertexCount, impl->getVertexPositionCount(0u) + 1u};
    impl->save(mutation);
    auto stream = makeScoped<MemoryStream>();
    pool.dump(stream.get());
    stream->seek(0u);
    GenePool reloaded{stream.get()};
    EXPECT_EQ(Status::get(), GenePool::InvalidGenePool);
    EXPECT_TRUE(PImplExtractor<GenePool>::get(reloaded)->getIsNullGenePool());
}

TEST_F(TestGenePoolInputArchive, NeutralMeshMayHaveExtraVertices) {
    GenePool pool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size()), GenePoolMask::NeutralMeshes};
    ASSERT_TRUE(Status::isOk());
    auto impl = static_cast<GenePoolImpl*>(PImplExtractor<GenePool>::get(pool));
    ASSERT_GT(impl->getVertexPositionCount(0u), 0u);
    MetadataMutation mutation{MetadataMutation::Field::VertexCount, impl->getVertexPositionCount(0u) - 1u};
    impl->save(mutation);
    auto stream = makeScoped<MemoryStream>();
    pool.dump(stream.get());
    stream->seek(0u);
    GenePool reloaded{stream.get()};
    EXPECT_TRUE(Status::isOk());
    EXPECT_FALSE(PImplExtractor<GenePool>::get(reloaded)->getIsNullGenePool());
}

TEST_F(TestGenePoolInputArchive, OmittedNeutralMeshDoesNotBoundMetadataVertices) {
    GenePool pool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size()), GenePoolMask::NeutralJoints};
    ASSERT_TRUE(Status::isOk());
    auto impl = static_cast<GenePoolImpl*>(PImplExtractor<GenePool>::get(pool));
    MetadataMutation mutation{MetadataMutation::Field::VertexCount, 1000000000u};
    impl->save(mutation);
    auto stream = makeScoped<MemoryStream>();
    pool.dump(stream.get());
    stream->seek(0u);
    GenePool reloaded{stream.get()};
    EXPECT_TRUE(Status::isOk());
    EXPECT_FALSE(PImplExtractor<GenePool>::get(reloaded)->getIsNullGenePool());
}

TEST_F(TestGenePoolInputArchive, MetadataJointNameCountFitsPublicIndexType) {
    // getJointCount() narrows the joint-name count to uint16. 65536 names wrap it to zero: the pool then registers
    // against a zero-joint region affiliation while the neutral joint splice still walks getNeutralJointCount() joints,
    // and the "fewer neutral joints than joint names" check is blind to it because zero is never a shortfall.
    GenePool pool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size()), GenePoolMask::NeutralJoints};
    ASSERT_TRUE(Status::isOk());
    auto impl = static_cast<GenePoolImpl*>(PImplExtractor<GenePool>::get(pool));
    MetadataMutation mutation{MetadataMutation::Field::JointNameCount, 65536u};
    impl->save(mutation);
    auto stream = makeScoped<MemoryStream>();
    pool.dump(stream.get());
    stream->seek(0u);
    GenePool reloaded{stream.get()};
    EXPECT_EQ(Status::get(), GenePool::InvalidGenePool);
    EXPECT_TRUE(PImplExtractor<GenePool>::get(reloaded)->getIsNullGenePool());
}

TEST_F(TestGenePoolInputArchive, MetadataMeshCountFitsPublicIndexType) {
    for (const std::uint32_t meshCount : {65535u, 65536u}) {
        GenePool pool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size()), GenePoolMask::NeutralJoints};
        ASSERT_TRUE(Status::isOk());
        auto impl = static_cast<GenePoolImpl*>(PImplExtractor<GenePool>::get(pool));
        MetadataMutation mutation{MetadataMutation::Field::MeshCount, meshCount};
        impl->save(mutation);
        auto stream = makeScoped<MemoryStream>();
        pool.dump(stream.get());
        stream->seek(0u);
        GenePool reloaded{stream.get()};
        EXPECT_EQ(Status::isOk(), meshCount == 65535u);
        EXPECT_EQ(PImplExtractor<GenePool>::get(reloaded)->getIsNullGenePool(), meshCount == 65536u);
    }
}

TEST_F(TestGenePoolInputArchive, SkinRowsMustFitMetadataVertices) {
    // Skin rows and metadata vertex counts deserialize independently; the splice reads one RAF-sized vertex-weight row
    // per skin row, and the RAF is matched against the metadata count.
    GenePool pool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size()), GenePoolMask::SkinWeights};
    ASSERT_TRUE(Status::isOk());
    auto impl = static_cast<GenePoolImpl*>(PImplExtractor<GenePool>::get(pool));
    ASSERT_GT(impl->getVertexCount(0u), 0u);
    MetadataMutation mutation{MetadataMutation::Field::VertexCount, impl->getVertexCount(0u) - 1u};
    impl->save(mutation);
    auto stream = makeScoped<MemoryStream>();
    pool.dump(stream.get());
    stream->seek(0u);
    GenePool reloaded{stream.get()};
    EXPECT_EQ(Status::get(), GenePool::InvalidGenePool);
    EXPECT_TRUE(PImplExtractor<GenePool>::get(reloaded)->getIsNullGenePool());
}

TEST_F(TestGenePoolInputArchive, SkinBlockWiderThanJointCountRejected) {
    // A block column is one joint of a vertex's influence union, so a stored width above the joint count is malformed.
    // The splicer narrows that width to uint16 before sizing its accumulators, so a width past 65535 would also alias;
    // bounding by the joint count covers both with the exact structural invariant.
    GenePool pool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size()), GenePoolMask::SkinWeights};
    ASSERT_TRUE(Status::isOk());
    auto impl = static_cast<GenePoolImpl*>(PImplExtractor<GenePool>::get(pool));
    WidenSkinBlock widen{static_cast<std::uint16_t>(impl->getJointCount() + 1u), &memRes, 0u};
    impl->save(widen);
    auto stream = makeScoped<MemoryStream>();
    pool.dump(stream.get());
    stream->seek(0u);
    GenePool reloaded{stream.get()};
    EXPECT_EQ(Status::get(), GenePool::InvalidGenePool);
    EXPECT_TRUE(PImplExtractor<GenePool>::get(reloaded)->getIsNullGenePool());
}

TEST_F(TestGenePoolInputArchive, LoadMaskDropsSections) {
    // The requested load mask used to be intersected with the default metadata BEFORE the blob's own mask was read, so
    // the wire value overwrote it and every section loaded regardless. The loaded pool must hold exactly the requested
    // sections and describe itself accordingly, so its own dump reloads.
    auto stream = makeScoped<MemoryStream>();
    GenePool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size())}.dump(stream.get());
    stream->seek(0u);
    GenePool loaded{stream.get(), GenePoolMask::NeutralJoints};
    ASSERT_TRUE(Status::isOk());
    auto impl = static_cast<GenePoolImpl*>(PImplExtractor<GenePool>::get(loaded));
    ASSERT_FALSE(impl->getIsNullGenePool());
    EXPECT_EQ(impl->getNeutralMeshes().size(), 0u);
    EXPECT_EQ(impl->getBlendShapeTargetVertexIndices().size(), 0u);
    EXPECT_EQ(impl->getSkinWeightJointIndices().size(), 0u);
    EXPECT_EQ(impl->getJointBehaviorValues().size(), 0u);
    EXPECT_EQ(impl->getNeutralJointCount(), canonical::jointCount);

    auto again = makeScoped<MemoryStream>();
    loaded.dump(again.get());
    again->seek(0u);
    GenePool reloaded{again.get()};
    EXPECT_TRUE(Status::isOk());
    EXPECT_FALSE(PImplExtractor<GenePool>::get(reloaded)->getIsNullGenePool());
}

TEST_F(TestGenePoolInputArchive, DumpMaskWritesLoadableBlobAndLeavesPoolIntact) {
    // Dumping under a mask used to write the pool's full mask into the blob and then omit the masked sections, which the
    // loader now refuses as a pool whose metadata promises sections it lacks - and it narrowed the live pool's mask as a
    // side effect. The blob must describe what it holds, and the source pool must be unchanged.
    GenePool pool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size())};
    ASSERT_TRUE(Status::isOk());

    auto partial = makeScoped<MemoryStream>();
    pool.dump(partial.get(), GenePoolMask::JointBehavior);
    partial->seek(0u);
    GenePool loadedPartial{partial.get()};
    ASSERT_TRUE(Status::isOk());
    auto partialImpl = static_cast<GenePoolImpl*>(PImplExtractor<GenePool>::get(loadedPartial));
    ASSERT_FALSE(partialImpl->getIsNullGenePool());
    EXPECT_EQ(partialImpl->getNeutralMeshes().size(), 0u);
    EXPECT_EQ(partialImpl->getJointBehaviorValues().size(), canonical::jointCount);

    auto full = makeScoped<MemoryStream>();
    pool.dump(full.get());
    full->seek(0u);
    GenePool loadedFull{full.get()};
    ASSERT_TRUE(Status::isOk());
    auto fullImpl = static_cast<GenePoolImpl*>(PImplExtractor<GenePool>::get(loadedFull));
    ASSERT_FALSE(fullImpl->getIsNullGenePool());
    EXPECT_EQ(fullImpl->getNeutralMeshes().size(), canonical::meshCount);
    EXPECT_EQ(fullImpl->getJointBehaviorValues().size(), canonical::jointCount);
}

}  // namespace gs4
