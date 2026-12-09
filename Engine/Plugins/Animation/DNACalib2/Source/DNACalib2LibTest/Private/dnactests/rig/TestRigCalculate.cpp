// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnactests/Defs.h"
#include "dnactests/types/expressions/readers/ReaderFixtures.h"

#include "dnacalib/DNACalib.h"
#include "dnacalib/TypeDefs.h"

#include <array>
#include <cstdint>

namespace dnac2 {

namespace {

class RigCalculateTest : public ::testing::Test {
protected:
    void SetUp() override {
        sc::StatusProvider provider{};
        provider.reset();
        ASSERT_TRUE(dnac2::Status::isOk());
        rig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
        ASSERT_TRUE(dnac2::Status::isOk());
    }

    void TearDown() override {
    }

protected:
    dnac2::DefaultMemoryResource memRes;
    rigcalculatetest::RDFReader rdfReader{&memRes};
    rigcalculatetest::DNAReader dnaReader{&memRes};
    dnac2::ScopedPtr<dnac2::Rig> rig;
};

constexpr std::uint16_t phaseIndex = 0;

}  // namespace

TEST_F(RigCalculateTest, CalculateExpressionNoChange) {
    const std::uint16_t neckStretchIndex = 0;
    ASSERT_EQ(rig->getDirtyExpressionIndices(), dnac2::ConstArrayView<std::uint16_t>{});
    rig->calculateExpression(neckStretchIndex);
    ASSERT_EQ(rig->getDirtyExpressionIndices(), dnac2::ConstArrayView<std::uint16_t>{});
}

TEST_F(RigCalculateTest, CalculateExpression) {
    const std::array<float, 9> absJoint{-0.5f, -0.5f, -0.5f, -10.0f, -20.0f, -30.0f, -0.8f, -0.8f, -0.8f};
    const std::uint16_t neckStretchIndex = 0;
    const std::uint16_t jointIndex = 1;

    auto dirtyExpressionFlags = rig->getDirtyExpressionFlags();
    auto dirtyExpressionIndices = rig->getDirtyExpressionIndices();
    ASSERT_EQ(rig->getDirtyExpressionIndices(), dnac2::ConstArrayView<std::uint16_t>{});

    rig->setJointAbsolute(neckStretchIndex, phaseIndex, jointIndex, dnac2::ConstArrayView<float>{absJoint});

    std::vector<std::uint16_t> expectedDirtyExpressionIndices =
        {0u, 1u, 2u, 6u, 7u, 9u, 10u, 14u, 15u, 17u, 18u, 24u, 25u, 27u, 28u};
    std::vector<dnac2::ExpressionDirtiness> expectedDirtyExpressionFlags(expectedDirtyExpressionIndices.size(),
                                                                         dnac2::ExpressionDirtiness::Joint |
                                                                             dnac2::ExpressionDirtiness::CorrectiveBlendShape |
                                                                             dnac2::ExpressionDirtiness::Sculpt);
    // Joints are clean, CBS and Sculpts are dirty for neck_stretch
    expectedDirtyExpressionFlags[0] = dnac2::ExpressionDirtiness::CorrectiveBlendShape | dnac2::ExpressionDirtiness::Sculpt;

    dirtyExpressionFlags = rig->getDirtyExpressionFlags();
    dirtyExpressionIndices = rig->getDirtyExpressionIndices();

    ASSERT_EQ(dirtyExpressionIndices, dnac2::ConstArrayView<std::uint16_t>{expectedDirtyExpressionIndices});
    ASSERT_EQ(dirtyExpressionFlags, dnac2::ConstArrayView<dnac2::ExpressionDirtiness>{expectedDirtyExpressionFlags});

    rig->calculateExpression(neckStretchIndex);
    // neck_stretch is clean now
    expectedDirtyExpressionIndices.erase(expectedDirtyExpressionIndices.begin());
    expectedDirtyExpressionFlags.erase(expectedDirtyExpressionFlags.begin());

    dirtyExpressionFlags = rig->getDirtyExpressionFlags();
    dirtyExpressionIndices = rig->getDirtyExpressionIndices();

    ASSERT_EQ(dirtyExpressionIndices, dnac2::ConstArrayView<std::uint16_t>{expectedDirtyExpressionIndices});
    ASSERT_EQ(dirtyExpressionFlags, dnac2::ConstArrayView<dnac2::ExpressionDirtiness>{expectedDirtyExpressionFlags});
}

TEST_F(RigCalculateTest, CalculateExpressionAndDependents) {
    const std::array<float, 9> absJoint{-0.5f, -0.5f, -0.5f, -10.0f, -20.0f, -30.0f, -0.8f, -0.8f, -0.8f};
    const std::uint16_t neckStretchIndex = 0;
    const std::uint16_t jointIndex = 1;
    ASSERT_EQ(rig->getDirtyExpressionIndices(), dnac2::ConstArrayView<std::uint16_t>{});
    rig->setJointAbsolute(neckStretchIndex, phaseIndex, jointIndex, dnac2::ConstArrayView<float>{absJoint});

    const auto dependentIndices = rig->getDependentExpressionIndices(neckStretchIndex);
    dnac2::Vector<std::uint16_t> expressionIndices{dependentIndices.begin(), dependentIndices.end(), &memRes};
    expressionIndices.push_back(neckStretchIndex);

    dnac2::ExpressionCalculationFilter filterParams{&memRes};
    filterParams.setExpressionIndices(dnac2::ConstArrayView<std::uint16_t>{expressionIndices});

    std::vector<std::uint16_t> expectedDirtyExpressionIndices =
        {0u, 1u, 2u, 6u, 7u, 9u, 10u, 14u, 15u, 17u, 18u, 24u, 25u, 27u, 28u};
    std::vector<dnac2::ExpressionDirtiness> expectedDirtyExpressionFlags(expectedDirtyExpressionIndices.size(),
                                                                         dnac2::ExpressionDirtiness::Joint |
                                                                             dnac2::ExpressionDirtiness::CorrectiveBlendShape |
                                                                             dnac2::ExpressionDirtiness::Sculpt);
    // Joints are clean, CBS and Sculpts are dirty for neck_stretch
    expectedDirtyExpressionFlags[0] = dnac2::ExpressionDirtiness::CorrectiveBlendShape | dnac2::ExpressionDirtiness::Sculpt;

    auto dirtyExpressionIndices = rig->getDirtyExpressionIndices();
    auto dirtyExpressionFlags = rig->getDirtyExpressionFlags();

    ASSERT_EQ(dirtyExpressionIndices, dnac2::ConstArrayView<std::uint16_t>{expectedDirtyExpressionIndices});
    ASSERT_EQ(dirtyExpressionFlags, dnac2::ConstArrayView<dnac2::ExpressionDirtiness>{expectedDirtyExpressionFlags});

    rig->calculateExpressions(filterParams);

    // Joints and CBS are clean for all, but Sculpts are dirty, except for neck_stretch, which is clean now
    std::fill(expectedDirtyExpressionFlags.begin(), expectedDirtyExpressionFlags.end(), dnac2::ExpressionDirtiness::Sculpt);
    expectedDirtyExpressionIndices.erase(expectedDirtyExpressionIndices.begin());
    expectedDirtyExpressionFlags.erase(expectedDirtyExpressionFlags.begin());

    dirtyExpressionIndices = rig->getDirtyExpressionIndices();
    dirtyExpressionFlags = rig->getDirtyExpressionFlags();

    ASSERT_EQ(dirtyExpressionIndices, dnac2::ConstArrayView<std::uint16_t>{expectedDirtyExpressionIndices});
    ASSERT_EQ(dirtyExpressionFlags, dnac2::ConstArrayView<dnac2::ExpressionDirtiness>{expectedDirtyExpressionFlags});

    filterParams.setExpressionCalculationType(dnac2::ExpressionCalculationType::Sculpt);
    rig->calculateExpressions(filterParams);

    dirtyExpressionFlags = rig->getDirtyExpressionFlags();
    dirtyExpressionIndices = rig->getDirtyExpressionIndices();
    ASSERT_EQ(dirtyExpressionIndices.size(), 0u);
    ASSERT_EQ(dirtyExpressionFlags.size(), 0u);
}

TEST_F(RigCalculateTest, CalculateExpressionAndDependentsUpToLayer) {
    const std::array<float, 9> absJoint{-0.5f, -0.5f, -0.5f, -10.0f, -20.0f, -30.0f, -0.8f, -0.8f, -0.8f};
    const std::uint16_t neckStretchIndex = 0;
    const std::uint16_t jointIndex = 1;
    ASSERT_EQ(rig->getDirtyExpressionIndices(), dnac2::ConstArrayView<std::uint16_t>{});
    rig->setJointAbsolute(neckStretchIndex, phaseIndex, jointIndex, dnac2::ConstArrayView<float>{absJoint});
    ASSERT_EQ(rig->getDirtyExpressionIndices().size(), 15ul);

    std::vector<std::uint16_t> expectedDirtyExpressionIndices =
        {0u, 1u, 2u, 6u, 7u, 9u, 10u, 14u, 15u, 17u, 18u, 24u, 25u, 27u, 28u};
    std::vector<dnac2::ExpressionDirtiness> expectedDirtyExpressionFlags(expectedDirtyExpressionIndices.size(),
                                                                         dnac2::ExpressionDirtiness::Joint |
                                                                             dnac2::ExpressionDirtiness::CorrectiveBlendShape |
                                                                             dnac2::ExpressionDirtiness::Sculpt);
    // Joints are clean, CBS and Sculpts are dirty for neck_stretch
    expectedDirtyExpressionFlags[0] = dnac2::ExpressionDirtiness::CorrectiveBlendShape | dnac2::ExpressionDirtiness::Sculpt;

    auto dirtyExpressionIndices = rig->getDirtyExpressionIndices();
    auto dirtyExpressionFlags = rig->getDirtyExpressionFlags();

    ASSERT_EQ(dirtyExpressionIndices, dnac2::ConstArrayView<std::uint16_t>{expectedDirtyExpressionIndices});
    ASSERT_EQ(dirtyExpressionFlags, dnac2::ConstArrayView<dnac2::ExpressionDirtiness>{expectedDirtyExpressionFlags});

    const auto dependentIndices = rig->getDependentExpressionIndices(neckStretchIndex);
    dnac2::Vector<std::uint16_t> expressionIndices{dependentIndices.begin(), dependentIndices.end(), &memRes};
    expressionIndices.push_back(neckStretchIndex);
    dnac2::ExpressionCalculationFilter filterParams{&memRes};
    filterParams.setExpressionIndices(dnac2::ConstArrayView<std::uint16_t>{expressionIndices});

    filterParams.setMaxPSDLevel(1);
    rig->calculateExpressions(filterParams);
    // neck_stretch is clean now
    expectedDirtyExpressionIndices.erase(expectedDirtyExpressionIndices.begin());
    expectedDirtyExpressionFlags.erase(expectedDirtyExpressionFlags.begin());

    // Joints and CBS are clean only for first 6 expressions, Sculpts are dirty for all
    std::fill(expectedDirtyExpressionFlags.begin(),
              expectedDirtyExpressionFlags.begin() + 6u,
              dnac2::ExpressionDirtiness::Sculpt);

    dirtyExpressionIndices = rig->getDirtyExpressionIndices();
    dirtyExpressionFlags = rig->getDirtyExpressionFlags();

    ASSERT_EQ(dirtyExpressionIndices, dnac2::ConstArrayView<std::uint16_t>{expectedDirtyExpressionIndices});
    ASSERT_EQ(dirtyExpressionFlags, dnac2::ConstArrayView<dnac2::ExpressionDirtiness>{expectedDirtyExpressionFlags});

    filterParams.setMaxPSDLevel(2);
    rig->calculateExpressions(filterParams);

    // Joints and CBS are clean only for first 10u expressions, Sculpts are dirty for all
    std::fill(expectedDirtyExpressionFlags.begin(),
              expectedDirtyExpressionFlags.begin() + 10u,
              dnac2::ExpressionDirtiness::Sculpt);

    dirtyExpressionFlags = rig->getDirtyExpressionFlags();
    dirtyExpressionIndices = rig->getDirtyExpressionIndices();

    ASSERT_EQ(dirtyExpressionIndices, dnac2::ConstArrayView<std::uint16_t>{expectedDirtyExpressionIndices});
    ASSERT_EQ(dirtyExpressionFlags, dnac2::ConstArrayView<dnac2::ExpressionDirtiness>{expectedDirtyExpressionFlags});

    filterParams.setMaxPSDLevel(3);
    rig->calculateExpressions(filterParams);
    // Joints and CBS are clean for all, Sculpts are dirty for all
    std::fill(expectedDirtyExpressionFlags.begin(), expectedDirtyExpressionFlags.end(), dnac2::ExpressionDirtiness::Sculpt);

    dirtyExpressionFlags = rig->getDirtyExpressionFlags();
    dirtyExpressionIndices = rig->getDirtyExpressionIndices();

    ASSERT_EQ(dirtyExpressionIndices, dnac2::ConstArrayView<std::uint16_t>{expectedDirtyExpressionIndices});
    ASSERT_EQ(dirtyExpressionFlags, dnac2::ConstArrayView<dnac2::ExpressionDirtiness>{expectedDirtyExpressionFlags});

    filterParams.setExpressionCalculationType(dnac2::ExpressionCalculationType::Sculpt);
    rig->calculateExpressions(filterParams);

    dirtyExpressionFlags = rig->getDirtyExpressionFlags();
    dirtyExpressionIndices = rig->getDirtyExpressionIndices();

    ASSERT_EQ(dirtyExpressionIndices.size(), 0u);
    ASSERT_EQ(dirtyExpressionFlags.size(), 0u);
}

TEST_F(RigCalculateTest, CalculateExpressions) {
    const std::array<float, 9> absJoint{-0.5f, -0.5f, -0.5f, -10.0f, -20.0f, -30.0f, -0.8f, -0.8f, -0.8f};
    const std::uint16_t neckStretchIndex = 0;
    const std::uint16_t jawOpenIndex = 5;
    const std::uint16_t jointIndex0 = 0;
    const std::uint16_t jointIndex1 = 1;
    ASSERT_EQ(rig->getDirtyExpressionIndices(), dnac2::ConstArrayView<std::uint16_t>{});
    rig->setJointAbsolute(neckStretchIndex, phaseIndex, jointIndex1, dnac2::ConstArrayView<float>{absJoint});

    std::vector<std::uint16_t> expectedDirtyExpressionIndices =
        {0u, 1u, 2u, 6u, 7u, 9u, 10u, 14u, 15u, 17u, 18u, 24u, 25u, 27u, 28u};
    std::vector<dnac2::ExpressionDirtiness> expectedDirtyExpressionFlags(expectedDirtyExpressionIndices.size(),
                                                                         dnac2::ExpressionDirtiness::Joint |
                                                                             dnac2::ExpressionDirtiness::CorrectiveBlendShape |
                                                                             dnac2::ExpressionDirtiness::Sculpt);
    // Joints are clean, CBS and Sculpts are dirty for neck_stretch
    expectedDirtyExpressionFlags[0] = dnac2::ExpressionDirtiness::CorrectiveBlendShape | dnac2::ExpressionDirtiness::Sculpt;

    auto dirtyExpressionIndices = rig->getDirtyExpressionIndices();
    auto dirtyExpressionFlags = rig->getDirtyExpressionFlags();

    ASSERT_EQ(dirtyExpressionIndices, dnac2::ConstArrayView<std::uint16_t>{expectedDirtyExpressionIndices});
    ASSERT_EQ(dirtyExpressionFlags, dnac2::ConstArrayView<dnac2::ExpressionDirtiness>{expectedDirtyExpressionFlags});

    rig->setJointAbsolute(jawOpenIndex, phaseIndex, jointIndex0, dnac2::ConstArrayView<float>{absJoint});

    expectedDirtyExpressionIndices = {0u,  1u,  2u,  5u,  6u,  7u,  9u,  10u, 14u, 15u,
                                      17u, 18u, 19u, 20u, 22u, 23u, 24u, 25u, 27u, 28u};
    expectedDirtyExpressionFlags.resize(expectedDirtyExpressionIndices.size());
    std::fill(expectedDirtyExpressionFlags.begin(),
              expectedDirtyExpressionFlags.end(),
              dnac2::ExpressionDirtiness::Joint | dnac2::ExpressionDirtiness::CorrectiveBlendShape |
                  dnac2::ExpressionDirtiness::Sculpt);
    // Joints are clean, CBS and Sculpts are dirty for neck_stretch
    expectedDirtyExpressionFlags[0] = dnac2::ExpressionDirtiness::CorrectiveBlendShape | dnac2::ExpressionDirtiness::Sculpt;
    // Joints are clean, CBS and Sculpts are dirty for jaw_open
    expectedDirtyExpressionFlags[3] = dnac2::ExpressionDirtiness::CorrectiveBlendShape | dnac2::ExpressionDirtiness::Sculpt;

    dirtyExpressionIndices = rig->getDirtyExpressionIndices();
    dirtyExpressionFlags = rig->getDirtyExpressionFlags();
    ASSERT_EQ(dirtyExpressionIndices, dnac2::ConstArrayView<std::uint16_t>{expectedDirtyExpressionIndices});
    ASSERT_EQ(dirtyExpressionFlags, dnac2::ConstArrayView<dnac2::ExpressionDirtiness>{expectedDirtyExpressionFlags});

    rig->calculateExpressions();
    // Sculpts are dirty for all, except neck_stretch and jaw_open, they are both clean now
    std::fill(expectedDirtyExpressionFlags.begin(), expectedDirtyExpressionFlags.end(), dnac2::ExpressionDirtiness::Sculpt);
    expectedDirtyExpressionIndices.erase(expectedDirtyExpressionIndices.begin() + 3);
    expectedDirtyExpressionFlags.erase(expectedDirtyExpressionFlags.begin() + 3);
    expectedDirtyExpressionIndices.erase(expectedDirtyExpressionIndices.begin());
    expectedDirtyExpressionFlags.erase(expectedDirtyExpressionFlags.begin());

    dirtyExpressionIndices = rig->getDirtyExpressionIndices();
    dirtyExpressionFlags = rig->getDirtyExpressionFlags();

    ASSERT_EQ(dirtyExpressionIndices, dnac2::ConstArrayView<std::uint16_t>{expectedDirtyExpressionIndices});
    ASSERT_EQ(dirtyExpressionFlags, dnac2::ConstArrayView<dnac2::ExpressionDirtiness>{expectedDirtyExpressionFlags});

    dnac2::ExpressionCalculationFilter filterParams{&memRes};
    filterParams.setExpressionIndices(dnac2::ConstArrayView<std::uint16_t>{dirtyExpressionIndices});
    filterParams.setExpressionCalculationType(dnac2::ExpressionCalculationType::Sculpt);
    rig->calculateExpressions(filterParams);

    dirtyExpressionFlags = rig->getDirtyExpressionFlags();
    dirtyExpressionIndices = rig->getDirtyExpressionIndices();

    ASSERT_EQ(dirtyExpressionIndices.size(), 0u);
    ASSERT_EQ(dirtyExpressionFlags.size(), 0u);
}

TEST_F(RigCalculateTest, CalculateExpressionsUpToLayer) {
    const std::array<float, 9> absJoint{-0.5f, -0.5f, -0.5f, -10.0f, -20.0f, -30.0f, -0.8f, -0.8f, -0.8f};
    const std::uint16_t neckStretchIndex = 0;
    const std::uint16_t jawOpenIndex = 5;
    const std::uint16_t jointIndex0 = 0;
    const std::uint16_t jointIndex1 = 1;
    ASSERT_EQ(rig->getDirtyExpressionIndices(), dnac2::ConstArrayView<std::uint16_t>{});
    rig->setJointAbsolute(neckStretchIndex, phaseIndex, jointIndex1, dnac2::ConstArrayView<float>{absJoint});
    ASSERT_EQ(rig->getDirtyExpressionIndices().size(), 15ul);
    rig->setJointAbsolute(jawOpenIndex, phaseIndex, jointIndex0, dnac2::ConstArrayView<float>{absJoint});
    ASSERT_EQ(rig->getDirtyExpressionIndices().size(), 20ul);

    dnac2::ExpressionCalculationFilter filterParams{&memRes};
    filterParams.setMaxPSDLevel(1);
    rig->calculateExpressions(filterParams);

    // neck_stretch and jaw_open are now clean
    std::vector<std::uint16_t> expectedDirtyExpressionIndices =
        {1u, 2u, 6u, 7u, 9u, 10u, 14u, 15u, 17u, 18u, 19u, 20u, 22u, 23u, 24u, 25u, 27u, 28u};
    std::vector<dnac2::ExpressionDirtiness> expectedDirtyExpressionFlags(expectedDirtyExpressionIndices.size(),
                                                                         dnac2::ExpressionDirtiness::Joint |
                                                                             dnac2::ExpressionDirtiness::CorrectiveBlendShape |
                                                                             dnac2::ExpressionDirtiness::Sculpt);
    // Joints and CBS are clean only for first 6 expressions, Sculpts are dirty for all
    std::fill(expectedDirtyExpressionFlags.begin(),
              expectedDirtyExpressionFlags.begin() + 6u,
              dnac2::ExpressionDirtiness::Sculpt);

    auto dirtyExpressionIndices = rig->getDirtyExpressionIndices();
    auto dirtyExpressionFlags = rig->getDirtyExpressionFlags();

    ASSERT_EQ(dirtyExpressionIndices, dnac2::ConstArrayView<std::uint16_t>{expectedDirtyExpressionIndices});
    ASSERT_EQ(dirtyExpressionFlags, dnac2::ConstArrayView<dnac2::ExpressionDirtiness>{expectedDirtyExpressionFlags});

    filterParams.setMaxPSDLevel(2);
    rig->calculateExpressions(filterParams);

    // Joints and CBS are clean only for first 14 expressions, Sculpts are dirty for all
    std::fill(expectedDirtyExpressionFlags.begin(),
              expectedDirtyExpressionFlags.begin() + 14u,
              dnac2::ExpressionDirtiness::Sculpt);

    dirtyExpressionIndices = rig->getDirtyExpressionIndices();
    dirtyExpressionFlags = rig->getDirtyExpressionFlags();

    ASSERT_EQ(dirtyExpressionIndices, dnac2::ConstArrayView<std::uint16_t>{expectedDirtyExpressionIndices});
    ASSERT_EQ(dirtyExpressionFlags, dnac2::ConstArrayView<dnac2::ExpressionDirtiness>{expectedDirtyExpressionFlags});

    filterParams.setMaxPSDLevel(3);
    rig->calculateExpressions(filterParams);
    // Joints and CBS are clean for all, Sculpts are dirty for all
    std::fill(expectedDirtyExpressionFlags.begin(), expectedDirtyExpressionFlags.end(), dnac2::ExpressionDirtiness::Sculpt);

    dirtyExpressionIndices = rig->getDirtyExpressionIndices();
    dirtyExpressionFlags = rig->getDirtyExpressionFlags();

    ASSERT_EQ(dirtyExpressionIndices, dnac2::ConstArrayView<std::uint16_t>{expectedDirtyExpressionIndices});
    ASSERT_EQ(dirtyExpressionFlags, dnac2::ConstArrayView<dnac2::ExpressionDirtiness>{expectedDirtyExpressionFlags});

    filterParams.setExpressionCalculationType(dnac2::ExpressionCalculationType::Sculpt);
    rig->calculateExpressions(filterParams);

    dirtyExpressionIndices = rig->getDirtyExpressionIndices();
    dirtyExpressionFlags = rig->getDirtyExpressionFlags();

    ASSERT_EQ(dirtyExpressionIndices.size(), 0u);
    ASSERT_EQ(dirtyExpressionFlags.size(), 0u);
}

TEST_F(RigCalculateTest, GetSculptsForAllExpressions) {
    const std::uint16_t meshIndex = 0;
    dnac2::Vector<std::uint16_t> expressionIndices{rig->getExpressionCount(), 0u, &memRes};
    std::iota(expressionIndices.begin(), expressionIndices.end(), static_cast<std::uint16_t>(0u));

    for (const auto& idx : expressionIndices) {
        const auto size = rig->getSculpt(idx, phaseIndex, meshIndex).size();
        ASSERT_EQ(size, 0u);
    }

    dnac2::ExpressionCalculationFilter filterParams{&memRes};
    filterParams.setExpressionIndices(dnac2::ConstArrayView<std::uint16_t>{expressionIndices});
    filterParams.setExpressionCalculationType(dnac2::ExpressionCalculationType::Sculpt);
    rig->setDirtyExpressionIndices(dnac2::ConstArrayView<std::uint16_t>{expressionIndices});
    rig->calculateExpressions(filterParams);

    for (const auto& idx : expressionIndices) {
        const auto size = rig->getSculpt(idx, phaseIndex, meshIndex).size();
        // In this example, expressions above this index are JointsOnly
        if (idx < 29) {
            ASSERT_NE(size, 0u);
        } else {
            ASSERT_EQ(size, 0u);
        }
    }
}

TEST_F(RigCalculateTest, ApplyDeltaJoints) {
    const std::array<float, 9> currentJoint1{4.0f, 4.0f, 4.0f, 5.0f, 5.0f, 5.0f, 6.0f, 6.0f, 6.0f};
    const std::array<float, 9> prevJoint1{3.0f, 3.0f, 3.0f, 2.0f, 2.0f, 2.0f, 1.0f, 1.0f, 1.0f};

    const std::array<float, 9> currentJoint2{3.0f, 3.0f, 3.0f, 2.0f, 2.0f, 2.0f, 1.0f, 1.0f, 1.0f};
    const std::array<float, 9> prevJoint2{4.0f, 4.0f, 4.0f, 5.0f, 5.0f, 5.0f, 6.0f, 6.0f, 6.0f};

    const std::uint16_t neckStretchIndex = 0;
    const std::uint16_t jointIndex0 = 0;
    const std::uint16_t jointIndex1 = 1;

    auto prevRig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    auto currentRig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    dnac2::RigDelta deltaRig{dnac2::ConstArrayView<std::uint16_t>{&neckStretchIndex, 1u}, &rdfReader, &memRes};

    currentRig->setJointAbsolute(neckStretchIndex, phaseIndex, jointIndex0, dnac2::ConstArrayView<float>{currentJoint1});
    currentRig->setJointAbsolute(neckStretchIndex, phaseIndex, jointIndex1, dnac2::ConstArrayView<float>{currentJoint2});
    prevRig->setJointAbsolute(neckStretchIndex, phaseIndex, jointIndex0, dnac2::ConstArrayView<float>{prevJoint1});
    prevRig->setJointAbsolute(neckStretchIndex, phaseIndex, jointIndex1, dnac2::ConstArrayView<float>{prevJoint2});
    currentRig->calculateDelta(*prevRig, deltaRig);
    ASSERT_EQ(prevRig->getDirtyExpressionIndices().size(), 15u);
    prevRig->applyDelta(deltaRig,
                        neckStretchIndex,
                        phaseIndex,
                        neckStretchIndex,
                        phaseIndex,
                        dnac2::DeltaTransferOption::JointsOnly,
                        1.0f);
    std::vector<std::uint16_t> expectedDirtyExpressionIndices = {0, 1, 2, 6, 7, 9, 10, 14, 15, 17, 18, 24, 25, 27, 28};
    std::vector<dnac2::ExpressionDirtiness> expectedDirtyExpressionFlags(expectedDirtyExpressionIndices.size(),
                                                                         dnac2::ExpressionDirtiness::Joint |
                                                                             dnac2::ExpressionDirtiness::CorrectiveBlendShape |
                                                                             dnac2::ExpressionDirtiness::Sculpt);
    // Joints are clean, CBS and Sculpts are dirty for neck_stretch
    expectedDirtyExpressionFlags[0] = dnac2::ExpressionDirtiness::CorrectiveBlendShape | dnac2::ExpressionDirtiness::Sculpt;

    auto dirtyExpressionIndices = prevRig->getDirtyExpressionIndices();
    auto dirtyExpressionFlags = prevRig->getDirtyExpressionFlags();

    ASSERT_EQ(dirtyExpressionIndices, dnac2::ConstArrayView<std::uint16_t>{expectedDirtyExpressionIndices});
    ASSERT_EQ(dirtyExpressionFlags, dnac2::ConstArrayView<dnac2::ExpressionDirtiness>{expectedDirtyExpressionFlags});

    const auto dependentIndices = rig->getDependentExpressionIndices(neckStretchIndex);
    dnac2::Vector<std::uint16_t> expressionIndices{dependentIndices.begin(), dependentIndices.end(), &memRes};
    expressionIndices.push_back(neckStretchIndex);

    dnac2::ExpressionCalculationFilter filterParams{&memRes};
    filterParams.setExpressionIndices(dnac2::ConstArrayView<std::uint16_t>{expressionIndices});

    prevRig->calculateExpressions(filterParams);

    // Joints and CBS are clean for all, Sculpts are dirty for all, except for neck_stretch, it is clean now
    std::fill(expectedDirtyExpressionFlags.begin(), expectedDirtyExpressionFlags.end(), dnac2::ExpressionDirtiness::Sculpt);

    expectedDirtyExpressionIndices.erase(expectedDirtyExpressionIndices.begin());
    expectedDirtyExpressionFlags.erase(expectedDirtyExpressionFlags.begin());

    dirtyExpressionIndices = prevRig->getDirtyExpressionIndices();
    dirtyExpressionFlags = prevRig->getDirtyExpressionFlags();

    ASSERT_EQ(dirtyExpressionIndices, dnac2::ConstArrayView<std::uint16_t>{expectedDirtyExpressionIndices});
    ASSERT_EQ(dirtyExpressionFlags, dnac2::ConstArrayView<dnac2::ExpressionDirtiness>{expectedDirtyExpressionFlags});

    const auto joint1 = prevRig->getJointAbsolute(neckStretchIndex, phaseIndex, jointIndex0);
    const auto joint2 = prevRig->getJointAbsolute(neckStretchIndex, phaseIndex, jointIndex1);

    ASSERT_EQ(joint1.size(), currentJoint1.size());
    ASSERT_EQ(joint2.size(), currentJoint2.size());

    ASSERT_ELEMENTS_NEAR(currentJoint1, joint1, currentJoint1.size(), 0.0001f);
    ASSERT_ELEMENTS_NEAR(currentJoint2, joint2, currentJoint2.size(), 0.0001f);
}

TEST_F(RigCalculateTest, ApplyDeltaCorrectiveBlendShapes) {
    const std::array<std::uint32_t, 3> currentVertexIndices{0, 1, 2};
    const std::array<std::uint32_t, 2> prevVertexIndices{1, 2};
    const std::array<tdm::fvec3, 3> currentDelta{tdm::fvec3{4.0f, 4.0f, 4.0f},
                                                 tdm::fvec3{5.0f, 5.0f, 5.0f},
                                                 tdm::fvec3{6.0f, 6.0f, 6.0f}};
    const std::array<tdm::fvec3, 2> prevDelta{tdm::fvec3{3.0f, 3.0f, 3.0f}, tdm::fvec3{2.0f, 2.0f, 2.0f}};

    const std::uint16_t neckStretchIndex = 0;
    const std::uint16_t meshIndex = 0;

    auto prevRig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    auto currentRig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    dnac2::RigDelta deltaRig{dnac2::ConstArrayView<std::uint16_t>{&neckStretchIndex, 1u}, &rdfReader, &memRes};

    currentRig->setCorrectiveBlendShape(neckStretchIndex,
                                        phaseIndex,
                                        meshIndex,
                                        dnac2::ConstArrayView<std::uint32_t>{currentVertexIndices},
                                        dnac2::ConstArrayView<tdm::fvec3>{currentDelta});
    prevRig->setCorrectiveBlendShape(neckStretchIndex,
                                     phaseIndex,
                                     meshIndex,
                                     dnac2::ConstArrayView<std::uint32_t>{prevVertexIndices},
                                     dnac2::ConstArrayView<tdm::fvec3>{prevDelta});
    ASSERT_EQ(currentRig->getDirtyExpressionIndices().size(), 15u);
    ASSERT_EQ(prevRig->getDirtyExpressionIndices().size(), 15u);

    dnac2::ExpressionCalculationFilter filterParamsCurrent{&memRes};
    filterParamsCurrent.setExpressionIndices({&neckStretchIndex, 1});
    filterParamsCurrent.setExpressionCalculationType(dnac2::ExpressionCalculationType::Sculpt);
    currentRig->calculateExpressions(filterParamsCurrent);

    std::vector<std::uint16_t> expectedDirtyExpressionIndices = {1, 2, 6, 7, 9, 10, 14, 15, 17, 18, 24, 25, 27, 28};
    std::vector<dnac2::ExpressionDirtiness> expectedDirtyExpressionFlags(expectedDirtyExpressionIndices.size(),
                                                                         dnac2::ExpressionDirtiness::CorrectiveBlendShape |
                                                                             dnac2::ExpressionDirtiness::Sculpt);

    auto dirtyExpressionIndices = currentRig->getDirtyExpressionIndices();
    auto dirtyExpressionFlags = currentRig->getDirtyExpressionFlags();

    ASSERT_EQ(dirtyExpressionIndices, dnac2::ConstArrayView<std::uint16_t>{expectedDirtyExpressionIndices});
    ASSERT_EQ(dirtyExpressionFlags, dnac2::ConstArrayView<dnac2::ExpressionDirtiness>{expectedDirtyExpressionFlags});

    filterParamsCurrent.setExpressionIndices(currentRig->getDirtyExpressionIndices());
    filterParamsCurrent.setExpressionCalculationType(dnac2::ExpressionCalculationType::JointAndCBS);
    currentRig->calculateExpressions(filterParamsCurrent);

    // Joints and CBS are clean, Sculpts are dirty
    std::fill(expectedDirtyExpressionFlags.begin(), expectedDirtyExpressionFlags.end(), dnac2::ExpressionDirtiness::Sculpt);
    dirtyExpressionIndices = currentRig->getDirtyExpressionIndices();
    dirtyExpressionFlags = currentRig->getDirtyExpressionFlags();

    ASSERT_EQ(dirtyExpressionIndices, dnac2::ConstArrayView<std::uint16_t>{expectedDirtyExpressionIndices});
    ASSERT_EQ(dirtyExpressionFlags, dnac2::ConstArrayView<dnac2::ExpressionDirtiness>{expectedDirtyExpressionFlags});

    filterParamsCurrent.setExpressionCalculationType(dnac2::ExpressionCalculationType::Sculpt);
    currentRig->calculateExpressions(filterParamsCurrent);

    dirtyExpressionIndices = currentRig->getDirtyExpressionIndices();
    dirtyExpressionFlags = currentRig->getDirtyExpressionFlags();

    ASSERT_EQ(dirtyExpressionIndices.size(), 0u);
    ASSERT_EQ(dirtyExpressionFlags.size(), 0u);

    dnac2::ExpressionCalculationFilter filterParamsPrev{&memRes};
    filterParamsPrev.setExpressionIndices({&neckStretchIndex, 1});
    filterParamsPrev.setExpressionCalculationType(dnac2::ExpressionCalculationType::Sculpt);
    prevRig->calculateExpressions(filterParamsPrev);

    // Joints are clean, CBS and Sculpts are dirty
    std::fill(expectedDirtyExpressionFlags.begin(),
              expectedDirtyExpressionFlags.end(),
              dnac2::ExpressionDirtiness::CorrectiveBlendShape | dnac2::ExpressionDirtiness::Sculpt);
    dirtyExpressionIndices = prevRig->getDirtyExpressionIndices();
    dirtyExpressionFlags = prevRig->getDirtyExpressionFlags();

    ASSERT_EQ(dirtyExpressionIndices, dnac2::ConstArrayView<std::uint16_t>{expectedDirtyExpressionIndices});
    ASSERT_EQ(dirtyExpressionFlags, dnac2::ConstArrayView<dnac2::ExpressionDirtiness>{expectedDirtyExpressionFlags});

    filterParamsPrev.setExpressionIndices(prevRig->getDirtyExpressionIndices());
    filterParamsPrev.setExpressionCalculationType(dnac2::ExpressionCalculationType::JointAndCBS);
    prevRig->calculateExpressions(filterParamsPrev);

    // Joints and CBS are clean, Sculpts are dirty
    std::fill(expectedDirtyExpressionFlags.begin(), expectedDirtyExpressionFlags.end(), dnac2::ExpressionDirtiness::Sculpt);
    dirtyExpressionIndices = prevRig->getDirtyExpressionIndices();
    dirtyExpressionFlags = prevRig->getDirtyExpressionFlags();

    ASSERT_EQ(dirtyExpressionIndices, dnac2::ConstArrayView<std::uint16_t>{expectedDirtyExpressionIndices});
    ASSERT_EQ(dirtyExpressionFlags, dnac2::ConstArrayView<dnac2::ExpressionDirtiness>{expectedDirtyExpressionFlags});

    filterParamsPrev.setExpressionCalculationType(dnac2::ExpressionCalculationType::Sculpt);
    prevRig->calculateExpressions(filterParamsPrev);

    dirtyExpressionIndices = prevRig->getDirtyExpressionIndices();
    dirtyExpressionFlags = prevRig->getDirtyExpressionFlags();

    ASSERT_EQ(dirtyExpressionIndices.size(), 0u);
    ASSERT_EQ(dirtyExpressionFlags.size(), 0u);

    currentRig->calculateDelta(*prevRig, deltaRig);
    prevRig->applyDelta(deltaRig,
                        neckStretchIndex,
                        phaseIndex,
                        neckStretchIndex,
                        phaseIndex,
                        dnac2::DeltaTransferOption::BlendShapesOnly,
                        1.0f);

    // Joints are clean, CBS and Sculpts are dirty
    std::fill(expectedDirtyExpressionFlags.begin(),
              expectedDirtyExpressionFlags.end(),
              dnac2::ExpressionDirtiness::CorrectiveBlendShape | dnac2::ExpressionDirtiness::Sculpt);
    dirtyExpressionIndices = prevRig->getDirtyExpressionIndices();
    dirtyExpressionFlags = prevRig->getDirtyExpressionFlags();

    ASSERT_EQ(dirtyExpressionIndices, dnac2::ConstArrayView<std::uint16_t>{expectedDirtyExpressionIndices});
    ASSERT_EQ(dirtyExpressionFlags, dnac2::ConstArrayView<dnac2::ExpressionDirtiness>{expectedDirtyExpressionFlags});

    dnac2::ExpressionCalculationFilter filterParams{&memRes};
    filterParams.setExpressionIndices(prevRig->getDirtyExpressionIndices());

    prevRig->calculateExpressions(filterParams);

    // Joints and CBS are clean, Sculpts are dirty
    std::fill(expectedDirtyExpressionFlags.begin(), expectedDirtyExpressionFlags.end(), dnac2::ExpressionDirtiness::Sculpt);
    dirtyExpressionIndices = prevRig->getDirtyExpressionIndices();
    dirtyExpressionFlags = prevRig->getDirtyExpressionFlags();

    ASSERT_EQ(dirtyExpressionIndices, dnac2::ConstArrayView<std::uint16_t>{expectedDirtyExpressionIndices});
    ASSERT_EQ(dirtyExpressionFlags, dnac2::ConstArrayView<dnac2::ExpressionDirtiness>{expectedDirtyExpressionFlags});

    filterParams.setExpressionCalculationType(dnac2::ExpressionCalculationType::Sculpt);
    prevRig->calculateExpressions(filterParams);

    dirtyExpressionIndices = prevRig->getDirtyExpressionIndices();
    dirtyExpressionFlags = prevRig->getDirtyExpressionFlags();

    ASSERT_EQ(dirtyExpressionIndices.size(), 0u);
    ASSERT_EQ(dirtyExpressionFlags.size(), 0u);

    const auto deltas = prevRig->getCorrectiveBlendShapeDeltas(neckStretchIndex, phaseIndex, meshIndex);
    const auto vertexIndices = prevRig->getCorrectiveBlendShapeVertexIndices(neckStretchIndex, phaseIndex, meshIndex);

    ASSERT_EQ(deltas.size(), vertexIndices.size());
    ASSERT_ELEMENTS_AND_SIZE_EQ(vertexIndices, currentVertexIndices);
    ASSERT_EQ(deltas.size(), currentDelta.size());
    for (std::size_t idx = 0; idx < deltas.size(); ++idx) {
        ASSERT_ELEMENTS_NEAR(deltas[idx], currentDelta[idx], 3, 0.0001f);
    }

    // call getSculpt() to check that last clean values are set
    const std::array<tdm::fvec3, 5> expectedSculpt = {tdm::fvec3{8.0f, 5.0f, 15.0f},
                                                      tdm::fvec3{17.0f, 7.0f, -0.5f},
                                                      tdm::fvec3{29.5f, 9.0f, 28.0f},
                                                      tdm::fvec3{-4.0f, 4.0f, 3.0f},
                                                      tdm::fvec3{2.0f, 5.0f, 6.1f}};

    const auto sculpt = prevRig->getSculpt(neckStretchIndex, phaseIndex, meshIndex);
    for (std::size_t idx = 0; idx < sculpt.size(); ++idx) {
        ASSERT_ELEMENTS_NEAR(sculpt[idx], expectedSculpt[idx], 3, 0.0001f);
    }
}

TEST_F(RigCalculateTest, ExpectSameSculptAfterSetJoint) {
    const std::uint16_t neckStretchIndex = 0;
    const std::uint16_t meshIndex = 0;
    const std::uint16_t jointIndex = 1;
    const std::array<tdm::fvec3, 5> initialSculpt = {tdm::fvec3{5.0f, 0.0f, 12.0f},
                                                     tdm::fvec3{14.0f, 9.0f, -7.5f},
                                                     tdm::fvec3{26.5f, 0.0f, 25.0f},
                                                     tdm::fvec3{0.0f, 8.0f, -1.0f},
                                                     tdm::fvec3{3.0f, -5.0f, 5.1f}};
    const auto initialCBSDeltas = rig->getCorrectiveBlendShapeDeltas(neckStretchIndex, phaseIndex, meshIndex);
    const std::array<tdm::fvec3, 5> initialDeltas = {tdm::fvec3{1.0f, -1.0f, 1.0f},
                                                     tdm::fvec3{2.0f, 7.0f, -2.0f},
                                                     tdm::fvec3{3.0f, -3.0f, 3.0f},
                                                     tdm::fvec3{4.0f, 4.0f, -4.0f},
                                                     tdm::fvec3{1.0f, -10.0f, -1.0f}};

    for (std::size_t vertexIndex = {}; vertexIndex < initialDeltas.size(); ++vertexIndex) {
        ASSERT_ELEMENTS_NEAR(initialCBSDeltas[vertexIndex], initialDeltas[vertexIndex], 3, 0.0001f);
    }

    const std::array<float, 9> absJoint{-0.5f, -0.5f, -0.5f, -10.0f, -20.0f, -30.0f, -0.8f, -0.8f, -0.8f};
    rig->setJointAbsolute(neckStretchIndex, phaseIndex, jointIndex, dnac2::ConstArrayView<float>{absJoint});

    const auto dependentIndices = rig->getDependentExpressionIndices(neckStretchIndex);
    dnac2::Vector<std::uint16_t> expressionIndices{dependentIndices.begin(), dependentIndices.end(), &memRes};
    expressionIndices.push_back(neckStretchIndex);

    dnac2::ExpressionCalculationFilter filterParams{&memRes};
    filterParams.setExpressionIndices(dnac2::ConstArrayView<std::uint16_t>{expressionIndices});

    rig->calculateExpressions(filterParams);

    const auto sculptAfterChange = rig->getSculpt(neckStretchIndex, phaseIndex, meshIndex);
    for (std::size_t vertexIndex = {}; vertexIndex < initialSculpt.size(); ++vertexIndex) {
        ASSERT_ELEMENTS_NEAR(sculptAfterChange[vertexIndex], initialSculpt[vertexIndex], 3, 0.0001f);
    }
    const auto result = rig->getJointAbsolute(neckStretchIndex, phaseIndex, jointIndex);
    ASSERT_ELEMENTS_NEAR(absJoint, result, absJoint.size(), 0.0001f);
}

TEST_F(RigCalculateTest, CalculateSculptAfterSettingNeutralMesh) {
    const std::uint16_t neckStretchIndex = 0;
    const std::uint16_t jawOpenIndex = 5;
    const std::uint16_t meshIndex = 0;

    const std::array<tdm::fvec3, 5> expectedNeckStretchAfter = {tdm::fvec3{0.5f, -1.5f, 0.5f},
                                                                tdm::fvec3{-8.0f, -13.0f, -32.0f},
                                                                tdm::fvec3{2.2f, -3.8f, 2.2f},
                                                                tdm::fvec3{3.5f, 3.5f, -4.5f},
                                                                tdm::fvec3{0.5f, -10.5f, -1.5f}};
    const std::array<tdm::fvec3, 5> expectedJawOpenAfter = {tdm::fvec3{0.5f, -1.5f, 0.5f},
                                                            tdm::fvec3{-8.0f, -13.0f, -32.0f},
                                                            tdm::fvec3{2.2f, -3.8f, 2.2f},
                                                            tdm::fvec3{3.5f, 3.5f, -4.5f},
                                                            tdm::fvec3{0.5f, -10.5f, -1.5f}};
    const std::array<tdm::fvec3, 5> neutralMesh{tdm::fvec3{-0.5f, -0.5f, -0.5f},
                                                tdm::fvec3{-10.0f, -20.0f, -30.0f},
                                                tdm::fvec3{-0.8f, -0.8f, -0.8f},
                                                tdm::fvec3{-0.5f, -0.5f, -0.5f},
                                                tdm::fvec3{-0.5f, -0.5f, -0.5f}};

    rig->setNeutralMesh(meshIndex, dnac2::ConstArrayView<tdm::fvec3>{neutralMesh});

    const auto neckStretchAfterSetNeutralMesh = rig->getSculpt(neckStretchIndex, phaseIndex, meshIndex);
    const auto jawOpenAfterSetNeutralMesh = rig->getSculpt(jawOpenIndex, phaseIndex, meshIndex);

    ASSERT_EQ(neckStretchAfterSetNeutralMesh.size(), 0u);
    ASSERT_EQ(jawOpenAfterSetNeutralMesh.size(), 0u);

    dnac2::ExpressionCalculationFilter filterParams{&memRes};
    filterParams.setExpressionIndices({&neckStretchIndex, 1});
    filterParams.setExpressionCalculationType(dnac2::ExpressionCalculationType::Sculpt);
    rig->setDirtyExpressionIndices({&neckStretchIndex, 1});
    rig->calculateExpressions(filterParams);

    const auto neckStretchAfter = rig->getSculpt(neckStretchIndex, phaseIndex, meshIndex);

    for (std::size_t vertexIndex = {}; vertexIndex < expectedNeckStretchAfter.size(); ++vertexIndex) {
        ASSERT_ELEMENTS_NEAR(neckStretchAfter[vertexIndex], expectedNeckStretchAfter[vertexIndex], 3, 0.0001f);
    }

    filterParams.setExpressionIndices({&jawOpenIndex, 1});
    filterParams.setExpressionCalculationType(dnac2::ExpressionCalculationType::Sculpt);
    rig->setDirtyExpressionIndices({&jawOpenIndex, 1});
    rig->calculateExpressions(filterParams);

    const auto jawOpenAfter = rig->getSculpt(jawOpenIndex, phaseIndex, meshIndex);
    for (std::size_t vertexIndex = {}; vertexIndex < expectedJawOpenAfter.size(); ++vertexIndex) {
        ASSERT_ELEMENTS_NEAR(jawOpenAfter[vertexIndex], expectedJawOpenAfter[vertexIndex], 3, 0.0001f);
    }
}

TEST_F(RigCalculateTest, CalculateSculptAfterSettingNeutralJoints) {
    const std::uint16_t neckStretchIndex = 0;
    const std::uint16_t meshIndex = 0;

    const std::array<tdm::fvec3, 5> expected = {tdm::fvec3{0.229514f, 0.006642f, 0.231235f},
                                                tdm::fvec3{11.3f, 7.3f, -5.9f},
                                                tdm::fvec3{-20.840971f, -0.086714f, -19.637529f},
                                                tdm::fvec3{0.0f, 8.0f, -1.0f},
                                                tdm::fvec3{2.136723f, -3.274937f, 3.548198f}};
    const std::array<float, 18> neutralJoints{0.5f,
                                              0.5f,
                                              0.5f,
                                              10.0f,
                                              20.0f,
                                              30.0f,
                                              0.8f,
                                              0.8f,
                                              0.8f,
                                              -0.5f,
                                              -0.5f,
                                              -0.5f,
                                              -10.0f,
                                              -20.0f,
                                              -30.0f,
                                              -0.8f,
                                              -0.8f,
                                              -0.8f};

    rig->setNeutralJoints(dnac2::ConstArrayView<float>{neutralJoints});

    const auto neckStretchBeforeCalculate = rig->getSculpt(neckStretchIndex, phaseIndex, meshIndex);

    ASSERT_EQ(neckStretchBeforeCalculate.size(), 0u);

    dnac2::ExpressionCalculationFilter filterParams{&memRes};
    filterParams.setExpressionIndices({&neckStretchIndex, 1});
    filterParams.setExpressionCalculationType(dnac2::ExpressionCalculationType::Sculpt);
    rig->setDirtyExpressionIndices({&neckStretchIndex, 1});
    rig->calculateExpressions(filterParams);

    const auto neckStretchAfter = rig->getSculpt(neckStretchIndex, phaseIndex, meshIndex);

    for (std::size_t vertexIndex = {}; vertexIndex < expected.size(); ++vertexIndex) {
        ASSERT_ELEMENTS_NEAR(neckStretchAfter[vertexIndex], expected[vertexIndex], 3, 0.0001f);
    }
}

TEST_F(RigCalculateTest, SetGetJointsAfterSettingNeutralJoints) {
    const std::uint16_t neckStretchIndex = 0;
    const std::array<float, 18> neutralJoints{0.5f,
                                              0.5f,
                                              0.5f,
                                              10.0f,
                                              20.0f,
                                              30.0f,
                                              0.8f,
                                              0.8f,
                                              0.8f,
                                              -0.5f,
                                              -0.5f,
                                              -0.5f,
                                              -10.0f,
                                              -20.0f,
                                              -30.0f,
                                              -0.8f,
                                              -0.8f,
                                              -0.8f};
    const std::array<float, 18> expressionJoints{0.1f,
                                                 0.1f,
                                                 0.1f,
                                                 1.0f,
                                                 2.0f,
                                                 3.0f,
                                                 0.08f,
                                                 0.08f,
                                                 0.08f,
                                                 -0.05f,
                                                 -0.05f,
                                                 -0.05f,
                                                 -1.0f,
                                                 -2.0f,
                                                 -3.0f,
                                                 -0.08f,
                                                 -0.08f,
                                                 -0.08f};
    dnac2::ConstArrayView<float> expected{expressionJoints};

    rig->setNeutralJoints(dnac2::ConstArrayView<float>{neutralJoints});
    rig->setJointsAbsolute(neckStretchIndex, phaseIndex, expected);
    const auto result = rig->getJointsAbsolute(neckStretchIndex, phaseIndex);
    ASSERT_EQ(result.size(), expected.size());
    ASSERT_ELEMENTS_NEAR(result, expected, expected.size(), 0.0001f);
}

TEST_F(RigCalculateTest, PropagateDirtyFlagWhenChangedExpressionIsJointsOnly) {
    const std::array<float, 9> absJoint{-0.5f, -0.5f, -0.5f, -10.0f, -20.0f, -30.0f, -0.8f, -0.8f, -0.8f};
    const std::uint16_t jawOpenExtremeIndex = 29;
    const std::uint16_t jointIndex = 1;
    ASSERT_EQ(rig->getDirtyExpressionIndices(), dnac2::ConstArrayView<std::uint16_t>{});
    rig->setJointAbsolute(jawOpenExtremeIndex, phaseIndex, jointIndex, dnac2::ConstArrayView<float>{absJoint});
    ASSERT_EQ(rig->getDirtyExpressionIndices().size(), 2ul);
}

TEST_F(RigCalculateTest, CheckDirtyExpressionCountAfterSetNeutralMeshHasBlends) {
    const std::uint16_t meshIndex = 0;

    const std::array<tdm::fvec3, 5> neutralMesh{tdm::fvec3{-0.5f, -0.5f, -0.5f},
                                                tdm::fvec3{-10.0f, -20.0f, -30.0f},
                                                tdm::fvec3{-0.8f, -0.8f, -0.8f},
                                                tdm::fvec3{-0.5f, -0.5f, -0.5f},
                                                tdm::fvec3{-0.5f, -0.5f, -0.5f}};

    auto dirtyExpressionIndices = rig->getDirtyExpressionIndices();
    ASSERT_EQ(dirtyExpressionIndices.size(), 0u);

    rig->setNeutralMesh(meshIndex, dnac2::ConstArrayView<tdm::fvec3>{neutralMesh});
    dirtyExpressionIndices = rig->getDirtyExpressionIndices();

    dnac2::Vector<std::uint16_t> expectedDirtyExpressionIndices(29u, 0u, &memRes);
    std::iota(expectedDirtyExpressionIndices.begin(), expectedDirtyExpressionIndices.end(), static_cast<std::uint16_t>(0u));
    ASSERT_ELEMENTS_AND_SIZE_EQ(dirtyExpressionIndices, expectedDirtyExpressionIndices);
}

TEST_F(RigCalculateTest, CheckDirtyExpressionCountAfterSetNeutralMeshJointsOnly) {
    const std::uint16_t meshIndex = 1;

    const std::array<tdm::fvec3, 5> neutralMesh{tdm::fvec3{-0.5f, -0.5f, -0.5f},
                                                tdm::fvec3{-10.0f, -20.0f, -30.0f},
                                                tdm::fvec3{-0.8f, -0.8f, -0.8f},
                                                tdm::fvec3{-0.5f, -0.5f, -0.5f},
                                                tdm::fvec3{-0.5f, -0.5f, -0.5f}};

    auto dirtyExpressionIndices = rig->getDirtyExpressionIndices();
    ASSERT_EQ(dirtyExpressionIndices.size(), 0u);

    rig->setNeutralMesh(meshIndex, dnac2::ConstArrayView<tdm::fvec3>{neutralMesh});
    dirtyExpressionIndices = rig->getDirtyExpressionIndices();

    ASSERT_EQ(dirtyExpressionIndices.size(), 0u);
}

TEST_F(RigCalculateTest, CheckDirtyExpressionCountAfterSetSculptJointsOnly) {
    const std::uint16_t jaw_openExtremeIndex = 29;
    const std::uint16_t meshIndex = 0;

    const std::array<tdm::fvec3, 5> sculpt{tdm::fvec3{-0.5f, -0.5f, -0.5f},
                                           tdm::fvec3{-10.0f, -20.0f, -30.0f},
                                           tdm::fvec3{-0.8f, -0.8f, -0.8f},
                                           tdm::fvec3{-0.5f, -0.5f, -0.5f},
                                           tdm::fvec3{-0.5f, -0.5f, -0.5f}};

    auto dirtyExpressionIndices = rig->getDirtyExpressionIndices();
    ASSERT_EQ(dirtyExpressionIndices.size(), 0u);

    rig->setSculpt(jaw_openExtremeIndex, phaseIndex, meshIndex, dnac2::ConstArrayView<tdm::fvec3>{sculpt});
    dirtyExpressionIndices = rig->getDirtyExpressionIndices();

    ASSERT_EQ(dirtyExpressionIndices.size(), 0u);
}

TEST_F(RigCalculateTest, CheckDirtyExpressionCountAfterSetSculptJointsOnlyAndHasBlends) {
    const std::uint16_t neckStretchIndex = 0;
    std::uint16_t meshIndex = 1;

    const std::array<tdm::fvec3, 5> sculpt{tdm::fvec3{-0.5f, -0.5f, -0.5f},
                                           tdm::fvec3{-10.0f, -20.0f, -30.0f},
                                           tdm::fvec3{-0.8f, -0.8f, -0.8f},
                                           tdm::fvec3{-0.5f, -0.5f, -0.5f},
                                           tdm::fvec3{-0.5f, -0.5f, -0.5f}};

    auto dirtyExpressionIndices = rig->getDirtyExpressionIndices();
    ASSERT_EQ(dirtyExpressionIndices.size(), 0u);

    rig->setSculpt(neckStretchIndex, phaseIndex, meshIndex, dnac2::ConstArrayView<tdm::fvec3>{sculpt});
    dirtyExpressionIndices = rig->getDirtyExpressionIndices();
    ASSERT_EQ(dirtyExpressionIndices.size(), 0u);

    meshIndex = 0;
    rig->setSculpt(neckStretchIndex, phaseIndex, meshIndex, dnac2::ConstArrayView<tdm::fvec3>{sculpt});
    dirtyExpressionIndices = rig->getDirtyExpressionIndices();
    ASSERT_EQ(dirtyExpressionIndices.size(), 15u);
}

}  // namespace dnac2
