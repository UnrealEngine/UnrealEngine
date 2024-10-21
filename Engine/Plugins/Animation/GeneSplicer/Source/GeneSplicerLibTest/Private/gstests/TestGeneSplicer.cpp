// Copyright Epic Games, Inc. All Rights Reserved.

#include "gstests/Assertions.h"
#include "gstests/Defs.h"
#include "gstests/FixtureReader.h"
#include "gstests/splicedata/MockedRegionAffiliationReader.h"

#include "genesplicer/GeneSplicerDNAReaderImpl.h"
#include "genesplicer/GeneSplicerImpl.h"
#include "genesplicer/splicedata/SpliceData.h"
#include "genesplicer/TypeDefs.h"
#include "pma/ScopedPtr.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <cstdint>
#include <memory>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace gs4 {

namespace {

using FixtureReaderPtr = ScopedPtr<FixtureReader>;

// Allowed delta between floating point test results
constexpr float threshold = 0.0001f;

}  // namespace

class TestGeneSplicer : public ::testing::TestWithParam<CalculationType> {
    public:
        void SetUp() override {

            for (std::uint16_t dnaIdx = 0u; dnaIdx < canonical::dnaCount - 1u; ++dnaIdx) {
                smartDNAPtrs.push_back(makeScoped<FixtureReader>(dnaIdx));
            }
            for (std::uint16_t dnaIdx = 0u; dnaIdx < canonical::dnaCount - 1u; ++dnaIdx) {
                dnaRawPtrs.push_back(smartDNAPtrs[dnaIdx].get());
            }

            archetype = makeScoped<FixtureReader>(static_cast<std::uint16_t>(FixtureReader::archetype));
            master = ScopedPtr<GeneSplicerDNAReader>(GeneSplicerDNAReader::create(archetype.get(), &memRes));
            expected = makeScoped<FixtureReader>(static_cast<std::uint16_t>(FixtureReader::expected));
            regionAffiliations.reset(new MockedRegionAffiliationReader{});
            Vector<GenePoolMask> poolMasks {GenePoolMask::NeutralMeshes,
                                            GenePoolMask::BlendShapes,
                                            GenePoolMask::SkinWeights,
                                            GenePoolMask::NeutralJoints,
                                            GenePoolMask::JointBehavior};
            spliceData = SpliceData{&memRes};
            for (auto genePoolMask : poolMasks) {
                genePools.emplace_back(makeScoped<GenePool>(archetype.get(),
                                                            dnaRawPtrs.data(),
                                                            static_cast<std::uint16_t>(dnaRawPtrs.size()),
                                                            genePoolMask,
                                                            &memRes));
                auto poolName = std::to_string(static_cast<std::uint32_t>(genePoolMask));
                spliceData.registerGenePool(poolName.c_str(),
                                            regionAffiliations.get(),
                                            genePools.back().get());
                auto poolParams = spliceData.getPoolParams(poolName.c_str());
                poolParams->setSpliceWeights(0u, canonical::spliceWeights.data(),
                                             static_cast<std::uint32_t>(canonical::spliceWeights.size()));
            }
            spliceData.setBaseArchetype(archetype.get());
        }

    protected:
        AlignedMemoryResource memRes;
        Vector<FixtureReaderPtr> smartDNAPtrs;
        Vector<const Reader*> dnaRawPtrs;
        ScopedPtr<GeneSplicerDNAReader> master;
        ScopedPtr<FixtureReader> archetype;
        ScopedPtr<FixtureReader> expected;
        SpliceData spliceData;
        Vector<ScopedPtr<GenePool> > genePools;

        std::unique_ptr<MockedRegionAffiliationReader> regionAffiliations;
        GeneSplicer geneSplicer{GetParam(), &memRes};

};

TEST_P(TestGeneSplicer, NeutralMeshSplicer) {
    geneSplicer.spliceNeutralMeshes(&spliceData, master.get());
    assertNeutralMeshes(master.get(), expected.get(), threshold);
}

TEST_P(TestGeneSplicer, BlendShapeSplicer) {
    geneSplicer.spliceBlendShapes(&spliceData, master.get());
    assertBlendShapeTargets(master.get(), expected.get(), threshold);
}

TEST_P(TestGeneSplicer, JointBehaviorSplicer) {
    geneSplicer.spliceJointBehavior(&spliceData, master.get());
    assertJointBehavior(master.get(), expected.get(), threshold);
}

TEST_P(TestGeneSplicer, NeutralJointSplicer) {
    geneSplicer.spliceNeutralJoints(&spliceData, master.get());
    assertNeutralJointTranslations(master.get(), expected.get(), threshold);
    assertNeutralJointRotations(master.get(), expected.get(), threshold);
}

TEST_P(TestGeneSplicer, SkinWeightSplicer) {
    geneSplicer.spliceSkinWeights(&spliceData, master.get());
    assertSkinWeights(master.get(), expected.get(), threshold);
}

TEST_P(TestGeneSplicer, SkinWeightSplicer0Weights) {
    const Vector<float> spliceWeights = {
        0.0f, 0.0f,
        0.0f, 0.0f
    };
    auto poolName = std::to_string(static_cast<std::uint32_t>(GenePoolMask::SkinWeights));
    spliceData.getPoolParams(poolName.c_str())->setSpliceWeights(0u, spliceWeights.data(),
                                                                 static_cast<std::uint32_t>(spliceWeights.size()));
    geneSplicer.spliceSkinWeights(&spliceData, master.get());
    assertSkinWeights(master.get(), archetype.get(), threshold);
}


INSTANTIATE_TEST_SUITE_P(
    Integration,
    TestGeneSplicer,
    ::testing::Values(CalculationType::Scalar, CalculationType::SSE, CalculationType::AVX)
    );

}  // namespace gs4
