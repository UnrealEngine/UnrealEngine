// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnacalib/commands/SetVertexPositionsCommand.h"
#include "dnactests/Defs.h"

#include "dnacalib/DNACalib.h"
#include "dnacalib/TypeDefs.h"

namespace dnac2 {

namespace {

class SetVertexPositionsCommandTest : public ::testing::Test {
protected:
    void SetUp() override {
        sc::StatusProvider provider{};
        provider.reset();
        ASSERT_TRUE(dnac2::Status::isOk());
        meshIndex = 0u;
        output = dnac2::makeScoped<dnac2::DNACalibDNAReader>();
        positions = {{0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, {2.0f, 2.0f, 2.0f}};
    }

    void TearDown() override {
    }

protected:
    std::uint16_t meshIndex;
    dnac2::ScopedPtr<dnac2::DNACalibDNAReader, dnac2::FactoryDestroy<dnac2::DNACalibDNAReader>> output;
    dnac2::Vector<dnac2::Vector3> positions;
};

}  // namespace

TEST_F(SetVertexPositionsCommandTest, InterpolatePositions) {
    // Set vertices on empty output
    dnac2::SetVertexPositionsCommand setCmd(meshIndex,
                                            dnac2::ConstArrayView<dnac2::Vector3>{positions},
                                            dnac2::VectorOperation::Interpolate);
    setCmd.run(output.get());

    const float expectedOnEmpty[] = {0.0f, 1.0f, 2.0f};
    ASSERT_ELEMENTS_EQ(output->getVertexPositionXs(meshIndex), expectedOnEmpty, positions.size());
    ASSERT_ELEMENTS_EQ(output->getVertexPositionYs(meshIndex), expectedOnEmpty, positions.size());
    ASSERT_ELEMENTS_EQ(output->getVertexPositionZs(meshIndex), expectedOnEmpty, positions.size());

    dnac2::Vector<dnac2::Vector3> positionsOther{{1.0f, 1.0f, 1.0f}, {2.0f, 2.0f, 2.0f}, {3.0f, 3.0f, 3.0f}};
    dnac2::Vector<float> masks{0.5f, 0.5f, 0.5f};
    // Interpolate vertices on non-empty output
    dnac2::SetVertexPositionsCommand interpolateCmd(meshIndex,
                                                    dnac2::ConstArrayView<dnac2::Vector3>{positionsOther},
                                                    dnac2::ConstArrayView<float>{masks},
                                                    dnac2::VectorOperation::Interpolate);
    interpolateCmd.run(output.get());

    const dnac2::Vector<float> expectedOnNonEmpty{0.5f, 1.5f, 2.5f};
    ASSERT_ELEMENTS_NEAR(output->getVertexPositionXs(meshIndex), expectedOnNonEmpty, positions.size(), 0.0001f);
    ASSERT_ELEMENTS_NEAR(output->getVertexPositionYs(meshIndex), expectedOnNonEmpty, positions.size(), 0.0001f);
    ASSERT_ELEMENTS_NEAR(output->getVertexPositionZs(meshIndex), expectedOnNonEmpty, positions.size(), 0.0001f);
    ASSERT_TRUE(dnac2::Status::isOk());
}

TEST_F(SetVertexPositionsCommandTest, AddPositions) {
    // Add vertices on empty output
    dnac2::SetVertexPositionsCommand cmd(meshIndex,
                                         dnac2::ConstArrayView<dnac2::Vector3>{positions},
                                         dnac2::VectorOperation::Add);
    cmd.run(output.get());

    const float expectedOnEmpty[] = {0.0f, 1.0f, 2.0f};
    ASSERT_ELEMENTS_EQ(output->getVertexPositionXs(meshIndex), expectedOnEmpty, positions.size());
    ASSERT_ELEMENTS_EQ(output->getVertexPositionYs(meshIndex), expectedOnEmpty, positions.size());
    ASSERT_ELEMENTS_EQ(output->getVertexPositionZs(meshIndex), expectedOnEmpty, positions.size());

    // Add vertices on non-empty output
    cmd.run(output.get());

    const float expectedOnNonEmpty[] = {0.0f, 2.0f, 4.0f};
    ASSERT_ELEMENTS_EQ(output->getVertexPositionXs(meshIndex), expectedOnNonEmpty, positions.size());
    ASSERT_ELEMENTS_EQ(output->getVertexPositionYs(meshIndex), expectedOnNonEmpty, positions.size());
    ASSERT_ELEMENTS_EQ(output->getVertexPositionZs(meshIndex), expectedOnNonEmpty, positions.size());
    ASSERT_TRUE(dnac2::Status::isOk());
}

TEST_F(SetVertexPositionsCommandTest, SubtractPositions) {
    // Subtract vertices on empty output
    dnac2::SetVertexPositionsCommand cmd(meshIndex,
                                         dnac2::ConstArrayView<dnac2::Vector3>{positions},
                                         dnac2::VectorOperation::Subtract);
    cmd.run(output.get());

    const float expectedOnEmpty[] = {0.0f, -1.0f, -2.0f};
    ASSERT_ELEMENTS_EQ(output->getVertexPositionXs(meshIndex), expectedOnEmpty, positions.size());
    ASSERT_ELEMENTS_EQ(output->getVertexPositionYs(meshIndex), expectedOnEmpty, positions.size());
    ASSERT_ELEMENTS_EQ(output->getVertexPositionZs(meshIndex), expectedOnEmpty, positions.size());

    // Subtract vertices on non-empty output
    cmd.run(output.get());

    const float expectedOnNonEmpty[] = {0.0f, -2.0f, -4.0f};
    ASSERT_ELEMENTS_EQ(output->getVertexPositionXs(meshIndex), expectedOnNonEmpty, positions.size());
    ASSERT_ELEMENTS_EQ(output->getVertexPositionYs(meshIndex), expectedOnNonEmpty, positions.size());
    ASSERT_ELEMENTS_EQ(output->getVertexPositionZs(meshIndex), expectedOnNonEmpty, positions.size());
    ASSERT_TRUE(dnac2::Status::isOk());
}

TEST_F(SetVertexPositionsCommandTest, MultiplyPositions) {
    // Set vertices on empty output
    dnac2::SetVertexPositionsCommand cmd(meshIndex,
                                         dnac2::ConstArrayView<dnac2::Vector3>{positions},
                                         dnac2::VectorOperation::Interpolate);
    cmd.run(output.get());

    const float expectedOnEmpty[] = {0.0f, 1.0f, 2.0f};
    ASSERT_ELEMENTS_EQ(output->getVertexPositionXs(meshIndex), expectedOnEmpty, positions.size());
    ASSERT_ELEMENTS_EQ(output->getVertexPositionYs(meshIndex), expectedOnEmpty, positions.size());
    ASSERT_ELEMENTS_EQ(output->getVertexPositionZs(meshIndex), expectedOnEmpty, positions.size());

    dnac2::Vector<dnac2::Vector3> positionsOther{{2.0f, 2.0f, 2.0f}, {4.0f, 4.0f, 4.0f}, {6.0f, 6.0f, 6.0f}};
    // Multiply vertices on non-empty output
    dnac2::SetVertexPositionsCommand mulCmd(meshIndex,
                                            dnac2::ConstArrayView<dnac2::Vector3>{positionsOther},
                                            dnac2::VectorOperation::Multiply);
    mulCmd.run(output.get());
    const float expectedOnNonEmpty[] = {0.0f, 4.0f, 12.0f};
    ASSERT_ELEMENTS_EQ(output->getVertexPositionXs(meshIndex), expectedOnNonEmpty, positions.size());
    ASSERT_ELEMENTS_EQ(output->getVertexPositionYs(meshIndex), expectedOnNonEmpty, positions.size());
    ASSERT_ELEMENTS_EQ(output->getVertexPositionZs(meshIndex), expectedOnNonEmpty, positions.size());
    ASSERT_TRUE(dnac2::Status::isOk());
}

TEST_F(SetVertexPositionsCommandTest, OverwritePositions) {
    // Set vertices on empty output
    dnac2::SetVertexPositionsCommand cmd(meshIndex,
                                         dnac2::ConstArrayView<dnac2::Vector3>{positions},
                                         dnac2::VectorOperation::Interpolate);
    cmd.run(output.get());

    const float expected[] = {0.0f, 1.0f, 2.0f};
    ASSERT_ELEMENTS_EQ(output->getVertexPositionXs(meshIndex), expected, positions.size());
    ASSERT_ELEMENTS_EQ(output->getVertexPositionYs(meshIndex), expected, positions.size());
    ASSERT_ELEMENTS_EQ(output->getVertexPositionZs(meshIndex), expected, positions.size());

    dnac2::Vector<dnac2::Vector3> positionsOther{{1.0f, 1.0f, 1.0f}, {2.0f, 2.0f, 2.0f}, {3.0f, 3.0f, 3.0f}};
    // Overwrite vertices on non-empty output
    dnac2::SetVertexPositionsCommand overwriteCmd(meshIndex,
                                                  dnac2::ConstArrayView<dnac2::Vector3>{positionsOther},
                                                  dnac2::VectorOperation::Interpolate);
    overwriteCmd.run(output.get());

    const dnac2::Vector<float> expectedOnNonEmpty{1.0f, 2.0f, 3.0f};
    ASSERT_ELEMENTS_EQ(output->getVertexPositionXs(meshIndex), expectedOnNonEmpty, positions.size());
    ASSERT_ELEMENTS_EQ(output->getVertexPositionYs(meshIndex), expectedOnNonEmpty, positions.size());
    ASSERT_ELEMENTS_EQ(output->getVertexPositionZs(meshIndex), expectedOnNonEmpty, positions.size());
    ASSERT_TRUE(dnac2::Status::isOk());
}

TEST_F(SetVertexPositionsCommandTest, PositionsMasksCountMismatch) {
    // Set vertices on empty output
    dnac2::Vector<float> masks{0.5f, 0.5f};
    // Interpolate vertices on non-empty output
    dnac2::SetVertexPositionsCommand cmd(meshIndex,
                                         dnac2::ConstArrayView<dnac2::Vector3>{positions},
                                         dnac2::ConstArrayView<float>{masks},
                                         dnac2::VectorOperation::Interpolate);
    cmd.run(output.get());
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::SetVertexPositionsCommand::PositionsMasksCountMismatch);
    ASSERT_STREQ(error.message, "Number of set positions (3) differs from number of set masks (2).");
}

}  // namespace dnac2
