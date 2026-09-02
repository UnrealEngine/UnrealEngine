// Copyright Epic Games, Inc. All Rights Reserved.

#include "rltests/Defs.h"
#include "rltests/dna/DNAFixtures.h"

#include "riglogic/RigLogic.h"
#include "riglogic/TypeDefs.h"
#include "riglogic/utils/Extd.h"

namespace {

class RigLogicTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto bytes = rltests::raw::getBytes();
        stream = pma::makeScoped<trio::MemoryStream>();
        stream->write(bytes.data(), bytes.size());
        stream->seek(0);

        reader = pma::makeScoped<dna::BinaryStreamReader>(stream.get());
        reader->read();

        rigLogic = pma::makeScoped<rl4::RigLogic>(reader.get());
        rigInstance = pma::makeScoped<rl4::RigInstance>(rigLogic.get(), &memRes);
    }

protected:
    pma::AlignedMemoryResource memRes;
    pma::ScopedPtr<trio::MemoryStream> stream;
    pma::ScopedPtr<dna::BinaryStreamReader> reader;
    pma::ScopedPtr<rl4::RigLogic> rigLogic;
    pma::ScopedPtr<rl4::RigInstance> rigInstance;
};

}  // namespace

TEST_F(RigLogicTest, EvaluateRigInstance) {
    // Try both approaches
    const float guiControls[] = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f};
    auto guiBuffer = rigInstance->getGUIControlValues();
    extd::copy(rl4::ConstArrayView<float>{guiControls, 9ul}, guiBuffer);
    rigLogic->mapGUIToRawControls(rigInstance.get());
    // Regardless that this overwrites the computed gui to raw values
    float rawControls[] = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f};
    auto rawBuffer = rigInstance->getRawControlValues();
    extd::copy(rl4::ConstArrayView<float>{rawControls, 9ul}, rawBuffer);

    rigLogic->calculate(rigInstance.get());

    ASSERT_EQ(rigInstance->getJointOutputs().size(), reader->getJointRowCount());
    ASSERT_EQ(rigInstance->getBlendShapeOutputs().size(), reader->getBlendShapeChannelCount());
    ASSERT_EQ(rigInstance->getAnimatedMapOutputs().size(), reader->getAnimatedMapCount());
}

TEST_F(RigLogicTest, AccessJointVariableAttributeIndices) {
    for (std::uint16_t lod = 0u; lod < rigLogic->getLODCount(); ++lod) {
        auto actual = rigLogic->getJointVariableAttributeIndices(lod);
        auto expected = rl4::ConstArrayView<std::uint16_t>{rltests::decoded::jointVariableIndices[0ul][lod]};
        ASSERT_EQ(actual.size(), expected.size());
        // Since implementation relies on std::set which has different implementations across compilers we cannot guarantee order
        // of elements
        for (const auto attrIndex : expected) {
            ASSERT_NE(std::find(actual.begin(), actual.end(), attrIndex), actual.end());
        }
    }
}

TEST_F(RigLogicTest, DumpStateThenRestore) {
    const float guiControls[] = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f};

    auto dumpedState = pma::makeScoped<trio::MemoryStream>();
    rigLogic->dump(dumpedState.get());
    dumpedState->seek(0);
    auto cloneRigLogic = rl4::RigLogic::restore(dumpedState.get(), &memRes);
    auto cloneRigInstance = rl4::RigInstance::create(cloneRigLogic, &memRes);

    for (std::uint16_t lod = 0u; lod < rigLogic->getLODCount(); ++lod) {
        rigInstance->setLOD(lod);
        auto guiBuffer = rigInstance->getGUIControlValues();
        extd::copy(rl4::ConstArrayView<float>{guiControls, 9ul}, guiBuffer);
        rigLogic->mapGUIToRawControls(rigInstance.get());
        rigLogic->calculate(rigInstance.get());

        cloneRigInstance->setLOD(lod);
        auto cloneGuiBuffer = cloneRigInstance->getGUIControlValues();
        extd::copy(rl4::ConstArrayView<float>{guiControls, 9ul}, cloneGuiBuffer);
        cloneRigLogic->mapGUIToRawControls(cloneRigInstance);
        cloneRigLogic->calculate(cloneRigInstance);

        auto origJointOutputs = rigInstance->getJointOutputs();
        auto origBlendShapeOutputs = rigInstance->getBlendShapeOutputs();
        auto origAnimatedMapOutputs = rigInstance->getAnimatedMapOutputs();

        auto cloneJointOutputs = cloneRigInstance->getJointOutputs();
        auto cloneBlendShapeOutputs = cloneRigInstance->getBlendShapeOutputs();
        auto cloneAnimatedMapOutputs = cloneRigInstance->getAnimatedMapOutputs();

        ASSERT_EQ(origJointOutputs, cloneJointOutputs);
        ASSERT_EQ(origBlendShapeOutputs, cloneBlendShapeOutputs);
        ASSERT_EQ(origAnimatedMapOutputs, cloneAnimatedMapOutputs);
    }

    rl4::RigInstance::destroy(cloneRigInstance);
    rl4::RigLogic::destroy(cloneRigLogic);
}

TEST_F(RigLogicTest, RestoreRejectsEmptyStream) {
    auto emptyStream = pma::makeScoped<trio::MemoryStream>();
    emptyStream->seek(0);
    auto restored = rl4::RigLogic::restore(emptyStream.get(), &memRes);
    ASSERT_EQ(restored, nullptr);
}

TEST_F(RigLogicTest, RestoreRejectsGarbageStream) {
    auto garbageStream = pma::makeScoped<trio::MemoryStream>();
    const char garbage[] = {'n', 'o', 't', 'a', 's', 'n', 'a', 'p', 's', 'h', 'o', 't', '!', '!', '!', '!'};
    garbageStream->write(garbage, sizeof(garbage));
    garbageStream->seek(0);
    auto restored = rl4::RigLogic::restore(garbageStream.get(), &memRes);
    ASSERT_EQ(restored, nullptr);
}

TEST_F(RigLogicTest, RestoreRejectsCorruptMagic) {
    auto dumpedState = pma::makeScoped<trio::MemoryStream>();
    rigLogic->dump(dumpedState.get());
    dumpedState->seek(0);

    // Read the full valid dump back into a buffer, then flip a byte in the 4-byte magic prefix.
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wuseless-cast"
#endif
    const std::size_t size = static_cast<std::size_t>(dumpedState->size());
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic pop
#endif
    rl4::Vector<char> bytes(size, char{}, &memRes);
    dumpedState->read(bytes.data(), size);
    bytes[0] = static_cast<char>(bytes[0] ^ 0xFF);

    auto corruptStream = pma::makeScoped<trio::MemoryStream>();
    corruptStream->write(bytes.data(), bytes.size());
    corruptStream->seek(0);
    auto restored = rl4::RigLogic::restore(corruptStream.get(), &memRes);
    ASSERT_EQ(restored, nullptr);
}

TEST_F(RigLogicTest, RestoreRejectsVersionMismatch) {
    auto dumpedState = pma::makeScoped<trio::MemoryStream>();
    rigLogic->dump(dumpedState.get());
    dumpedState->seek(0);

    // The 2-byte major format version follows the 4-byte magic; corrupting it simulates a snapshot produced by a different
    // library version.
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wuseless-cast"
#endif
    const std::size_t size = static_cast<std::size_t>(dumpedState->size());
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic pop
#endif
    rl4::Vector<char> bytes(size, char{}, &memRes);
    dumpedState->read(bytes.data(), size);
    bytes[4] = static_cast<char>(bytes[4] ^ 0xFF);
    bytes[5] = static_cast<char>(bytes[5] ^ 0xFF);

    auto mismatchedStream = pma::makeScoped<trio::MemoryStream>();
    mismatchedStream->write(bytes.data(), bytes.size());
    mismatchedStream->seek(0);
    auto restored = rl4::RigLogic::restore(mismatchedStream.get(), &memRes);
    ASSERT_EQ(restored, nullptr);
}

TEST_F(RigLogicTest, RestoreRejectsOversizedLengthPrefix) {
    // A valid header followed by a body whose first length prefix is absurdly large must be rejected by
    // the bounding archive instead of driving a multi-GB allocation. Reuse a real dump's 8-byte header
    // (4-byte magic + 2-byte major + 2-byte minor) so the header validation passes, then fill the body
    // with 0xFF so the first deserialized container length reads as ~4 billion.
    auto dumpedState = pma::makeScoped<trio::MemoryStream>();
    rigLogic->dump(dumpedState.get());
    dumpedState->seek(0);

    constexpr std::size_t headerSize = 8ul;
    char header[headerSize] = {};
    dumpedState->read(header, headerSize);

    auto poisonedStream = pma::makeScoped<trio::MemoryStream>();
    poisonedStream->write(header, headerSize);
    // The body must be large enough that the fixed-size configuration and metadata fields are followed by
    // an in-stream 0xFFFFFFFF container-length prefix (rather than a past-EOF read that clamps to zero),
    // so the bounding archive sees an oversized length and flags it as malformed.
    // -1 is the all-bits-set (0xFF) byte; written as -1 to avoid a signed-char constant-truncation warning.
    const rl4::Vector<char> body(4096ul, static_cast<char>(-1), &memRes);
    poisonedStream->write(body.data(), body.size());
    poisonedStream->seek(0);
    auto restored = rl4::RigLogic::restore(poisonedStream.get(), &memRes);
    ASSERT_EQ(restored, nullptr);
}

TEST_F(RigLogicTest, JointOutputBufferInitialized) {
    rl4::Configuration config{};
    config.rotationType = rl4::RotationType::Quaternions;
    auto qRigLogic = pma::makeScoped<rl4::RigLogic>(reader.get(), config);
    auto qRigInstance = pma::makeScoped<rl4::RigInstance>(qRigLogic.get());
    auto jointOutputs = qRigInstance->getJointOutputs();
    static constexpr std::size_t qwOffset = 6;
    static constexpr std::size_t jointAttrCount = 10;
    for (std::size_t i = {}; i < jointOutputs.size(); ++i) {
        if (i % jointAttrCount == qwOffset) {
            ASSERT_EQ(jointOutputs[i], 1.0f);
        } else {
            ASSERT_EQ(jointOutputs[i], 0.0f);
        }
    }
}
