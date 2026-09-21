// Copyright Epic Games, Inc. All Rights Reserved.

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

#include "rltests/Defs.h"

#include "riglogic/TypeDefs.h"
#include "riglogic/ml/cpu/MLBehaviorValidator.h"
#include "riglogic/ml/cpu/NeuralNet.h"
#include "riglogic/ml/cpu/Operation.h"
#include "riglogic/riglogic/RigMetadata.h"
#include "riglogic/system/simd/SIMD.h"
#include "riglogic/types/LODSpec.h"

// Exercises the shared ML-behavior validator (DNA factory path + snapshot load() path). It validates the constructed
// OperationSet chain plus its work-buffer sizing against the rig's control/mesh/LOD counts. Each test builds a minimal
// well-formed single-type/single-set/single-op configuration, perturbs exactly one field, and asserts rejection.

namespace mlbehaviorvalidatortest {

using OpSet = rl4::ml::cpu::MLPOperationSet<float, trimd::scalar::F256, trimd::scalar::F128>;

template<std::size_t N>
rl4::Vector<std::uint16_t> makeU16(const std::uint16_t (&values)[N], rl4::MemoryResource* memRes) {
    return rl4::Vector<std::uint16_t>{values, values + N, memRes};
}

// A container holding the whole ML-behavior runtime state so a test can perturb any field before validating.
struct MLBehaviorHarness {
    explicit MLBehaviorHarness(rl4::MemoryResource* memRes) :
        lods{memRes},
        mlOperations{memRes},
        bufferSizes{memRes},
        meshRegionCount{1u} {
    }

    rl4::Matrix<rl4::LODSpec<std::uint16_t>> lods;
    rl4::Matrix<rl4::ml::cpu::OperationSet::Pointer> mlOperations;
    rl4::Vector<rl4::Matrix<std::uint16_t>> bufferSizes;
    std::uint32_t meshRegionCount;

    OpSet* opSet() const {
        return static_cast<OpSet*>(mlOperations[0][0].get());
    }

    bool validate(const rl4::RigMetadata& meta) const {
        return rl4::ml::cpu::MLBehaviorValidator::validate(lods, mlOperations, bufferSizes, meshRegionCount, meta);
    }
};

rl4::RigMetadata makeMetadata(rl4::MemoryResource* memRes, std::uint16_t lodCount, std::uint16_t controlCount) {
    rl4::RigMetadata meta{memRes};
    meta.lodCount = lodCount;
    meta.rawControlCount = controlCount;  // controlInputCount = raw + psd + ml + rbf; the rest stay zero
    meta.mlTypeCount = 1u;
    return meta;
}

// Builds one well-formed neural-net layer whose weight blob geometry is self-consistent AND builder-shaped:
// rows are padded to a multiple of 4 with per-LOD block views computed the way the factory computes them
// (block 8, pad 4), and the cols boundaries are the factory's rounded-DOWN 4/8 alignments - the validator
// bounds the kernel's block-strided walk, which a hand-rolled unaligned view would (correctly) fail.
rl4::ml::cpu::NeuralNetLayer makeLayer(rl4::MemoryResource* memRes,
                                       std::uint16_t lodCount,
                                       std::uint32_t liveRows,
                                       std::uint32_t paddedRows,
                                       std::uint32_t paddedCols) {
    rl4::ml::cpu::NeuralNetLayer layer{memRes};
    layer.activationFunction = dna::ActivationFunction::linear;
    layer.weights.original = rl4::Extent{liveRows, paddedCols};
    layer.weights.padded = rl4::Extent{paddedRows, paddedCols};
    layer.weights.cols = rl4::PaddedBlockView{paddedCols, paddedCols - (paddedCols % 4u), paddedCols - (paddedCols % 8u)};
    layer.weights.rows.resize(lodCount);
    for (std::uint16_t lod = {}; lod < lodCount; ++lod) {
        layer.weights.rows[lod] = rl4::PaddedBlockView{liveRows, paddedRows, 8u, 4u};
    }
    layer.weightOffset = 0u;
    layer.biasOffset = static_cast<std::size_t>(paddedRows) * static_cast<std::size_t>(paddedCols);
    return layer;
}

// One MLP op: one layer (so it is not treated as a placeholder), gathering two control inputs, scattering two control
// outputs. lodCount LODs each activate op 0; the ping-pong halves hold the PADDED row extent, mirroring the
// factory (the kernel memcpy-writes whole 4/8-row blocks). The layer's weight blob is sized to cover its
// padded weight matrix + biases so the validator's flatData-extent checks pass.
rl4::ml::cpu::MLPOperationData makeMLPOp(rl4::MemoryResource* memRes, std::uint16_t lodCount, std::uint16_t outputCount) {
    const std::uint16_t gatherIndices[] = {0u};       // one control input; keeps gather within halfSize
    const std::uint16_t scatterIndices[] = {0u, 1u};  // two control outputs
    const std::uint32_t paddedRows = ((static_cast<std::uint32_t>(outputCount) + 3u) / 4u) * 4u;
    const std::uint32_t paddedCols = 1u;
    rl4::ml::cpu::MLPOperationData op{memRes};
    op.neuralNet.maskIndex = static_cast<std::uint32_t>(-1);  // kNoMask
    op.neuralNet.layers.push_back(makeLayer(memRes, lodCount, outputCount, paddedRows, paddedCols));
    op.neuralNet.flatData.resize<float>(static_cast<std::size_t>(paddedRows) * paddedCols + paddedRows);
    op.inputControlIndices = makeU16(gatherIndices, memRes);
    op.outputControlIndices = makeU16(scatterIndices, memRes);
    op.outputCountsPerLOD = rl4::Vector<std::uint16_t>{lodCount, outputCount, memRes};
    op.defaultValues = rl4::Vector<float>{outputCount, 0.0f, memRes};
    op.tailZeroCount = 0u;
    return op;
}

// Assembles a harness with a single MLP op-set holding one op, all counts internally consistent.
MLBehaviorHarness makeValidHarness(rl4::MemoryResource* memRes, std::uint16_t lodCount, std::uint16_t outputCount) {
    // halfSize == the padded row extent, mirroring the factory's work-buffer sizing.
    const std::uint16_t bufferSizeValues[] = {static_cast<std::uint16_t>(((outputCount + 3u) / 4u) * 4u * 2u)};
    const std::uint16_t activeOp[] = {0u};

    MLBehaviorHarness h{memRes};

    // bufferSizes[type][set][op]
    h.bufferSizes.resize(1u);
    h.bufferSizes[0].resize(1u);
    h.bufferSizes[0][0] = makeU16(bufferSizeValues, memRes);

    // lods[type][set] - LODSpec has no default ctor, so build the inner vector from an explicit element.
    h.lods.resize(1u);
    h.lods[0] = rl4::Vector<rl4::LODSpec<std::uint16_t>>{1u, rl4::LODSpec<std::uint16_t>{memRes}, memRes};
    h.lods[0][0].count = 1u;
    h.lods[0][0].indicesPerLOD.resize(lodCount);
    for (std::uint16_t lod = {}; lod < lodCount; ++lod) {
        h.lods[0][0].indicesPerLOD[lod] = makeU16(activeOp, memRes);
    }

    // mlOperations[type][set]
    rl4::Vector<rl4::ml::cpu::MLPOperationData> ops{memRes};
    ops.push_back(makeMLPOp(memRes, lodCount, outputCount));
    auto opSet = rl4::UniqueInstance<OpSet, rl4::ml::cpu::OperationSet>::with(memRes).create(std::move(ops), false, memRes);
    h.mlOperations.resize(1u);
    h.mlOperations[0].push_back(std::move(opSet));

    return h;
}

}  // namespace mlbehaviorvalidatortest

TEST(MLBehaviorValidatorTest, AcceptsWellFormedData) {
    pma::AlignedMemoryResource memRes;
    auto h = mlbehaviorvalidatortest::makeValidHarness(&memRes, 2u, 2u);
    auto meta = mlbehaviorvalidatortest::makeMetadata(&memRes, 2u, 4u);
    ASSERT_TRUE(h.validate(meta));
}

TEST(MLBehaviorValidatorTest, RejectsIntermediateDefaultsNarrowerThanOutputs) {
    pma::AlignedMemoryResource memRes;
    auto h = mlbehaviorvalidatortest::makeValidHarness(&memRes, 2u, 2u);
    auto meta = mlbehaviorvalidatortest::makeMetadata(&memRes, 2u, 4u);
    // An intermediate op (no scatter indices) with full-width defaults is valid...
    h.opSet()->ops[0].outputControlIndices.clear();
    ASSERT_TRUE(h.validate(meta));
    // ...but narrower deserialized defaults would leak the previous frame's work buffer into the
    // WeightedSum consumer on the mask-zero path.
    h.opSet()->ops[0].defaultValues.pop_back();
    ASSERT_FALSE(h.validate(meta));
}

TEST(MLBehaviorValidatorTest, RejectsOperationCountBeyondOps) {
    pma::AlignedMemoryResource memRes;
    auto h = mlbehaviorvalidatortest::makeValidHarness(&memRes, 2u, 2u);
    // getMLOperationCount() returns this scalar verbatim as the public single-op calculate() loop bound.
    h.lods[0][0].count = 2u;  // the set holds one op
    auto meta = mlbehaviorvalidatortest::makeMetadata(&memRes, 2u, 4u);
    ASSERT_FALSE(h.validate(meta));
}

TEST(MLBehaviorValidatorTest, RejectsMisalignedWeightOffset) {
    pma::AlignedMemoryResource memRes;
    auto h = mlbehaviorvalidatortest::makeValidHarness(&memRes, 2u, 2u);
    // Slack so the span checks still pass; the offset itself breaks the aligned-load requirement.
    auto& net = h.opSet()->ops[0].neuralNet;
    net.flatData.resize<float>(net.flatData.size<float>() + 8ul);
    net.layers[0].weightOffset = 1u;
    auto meta = mlbehaviorvalidatortest::makeMetadata(&memRes, 2u, 4u);
    ASSERT_FALSE(h.validate(meta));
}

TEST(MLBehaviorValidatorTest, RejectsScatterIndexBeyondControlCount) {
    pma::AlignedMemoryResource memRes;
    auto h = mlbehaviorvalidatortest::makeValidHarness(&memRes, 2u, 2u);
    auto meta = mlbehaviorvalidatortest::makeMetadata(&memRes, 2u, 1u);  // controlInputCount 1, but scatter targets index 1
    ASSERT_FALSE(h.validate(meta));
}

TEST(MLBehaviorValidatorTest, RejectsGatherIndexBeyondControlCount) {
    pma::AlignedMemoryResource memRes;
    auto h = mlbehaviorvalidatortest::makeValidHarness(&memRes, 2u, 2u);
    // Point the gather at a control index past the buffer while keeping the list within the work-buffer half.
    const std::uint16_t badGather[] = {0u, 9u};
    h.opSet()->ops[0].inputControlIndices = mlbehaviorvalidatortest::makeU16(badGather, &memRes);
    auto meta = mlbehaviorvalidatortest::makeMetadata(&memRes, 2u, 4u);  // controlInputCount 4, gather index 9 is out of range
    ASSERT_FALSE(h.validate(meta));
}

TEST(MLBehaviorValidatorTest, RejectsOutputWidthBeyondWorkBufferHalf) {
    pma::AlignedMemoryResource memRes;
    auto h = mlbehaviorvalidatortest::makeValidHarness(&memRes, 2u, 2u);
    // outputCountsPerLOD claims 8 outputs but the ping-pong half only holds 2.
    h.opSet()->ops[0].outputCountsPerLOD = rl4::Vector<std::uint16_t>{2u, static_cast<std::uint16_t>(8u), &memRes};
    auto meta = mlbehaviorvalidatortest::makeMetadata(&memRes, 2u, 4u);
    ASSERT_FALSE(h.validate(meta));
}

TEST(MLBehaviorValidatorTest, RejectsMaskIndexBeyondMeshRegionCount) {
    pma::AlignedMemoryResource memRes;
    auto h = mlbehaviorvalidatortest::makeValidHarness(&memRes, 2u, 2u);
    // Enable masks and point at a region the mask buffer (meshRegionCount == 1) does not have.
    h.opSet()->hasMasks = true;
    h.opSet()->ops[0].neuralNet.maskIndex = 5u;
    auto meta = mlbehaviorvalidatortest::makeMetadata(&memRes, 2u, 4u);
    ASSERT_FALSE(h.validate(meta));
}

TEST(MLBehaviorValidatorTest, RejectsActiveOpIndexBeyondOpCount) {
    pma::AlignedMemoryResource memRes;
    auto h = mlbehaviorvalidatortest::makeValidHarness(&memRes, 2u, 2u);
    // A LOD list references op 3, but the set holds only one op.
    const std::uint16_t badActive[] = {3u};
    h.lods[0][0].indicesPerLOD[0] = mlbehaviorvalidatortest::makeU16(badActive, &memRes);
    auto meta = mlbehaviorvalidatortest::makeMetadata(&memRes, 2u, 4u);
    ASSERT_FALSE(h.validate(meta));
}

TEST(MLBehaviorValidatorTest, RejectsFewerLODsThanMetadata) {
    pma::AlignedMemoryResource memRes;
    auto h = mlbehaviorvalidatortest::makeValidHarness(&memRes, 1u, 2u);  // one LOD built
    auto meta = mlbehaviorvalidatortest::makeMetadata(&memRes, 2u, 4u);   // metadata expects two
    ASSERT_FALSE(h.validate(meta));
}

TEST(MLBehaviorValidatorTest, RejectsTailZeroOverflow) {
    pma::AlignedMemoryResource memRes;
    auto h = mlbehaviorvalidatortest::makeValidHarness(&memRes, 2u, 2u);
    // outputCount (2) + tailZeroCount would memset past the full buffer (bufferSize 4).
    h.opSet()->ops[0].tailZeroCount = 8u;
    auto meta = mlbehaviorvalidatortest::makeMetadata(&memRes, 2u, 4u);
    ASSERT_FALSE(h.validate(meta));
}

TEST(MLBehaviorValidatorTest, RejectsFewerLayerRowViewsThanLODCount) {
    pma::AlignedMemoryResource memRes;
    auto h = mlbehaviorvalidatortest::makeValidHarness(&memRes, 2u, 2u);
    // A layer's per-LOD row views (indexed by lod in execute()) are shorter than the LOD count.
    h.opSet()->ops[0].neuralNet.layers[0].weights.rows.resize(1u);
    auto meta = mlbehaviorvalidatortest::makeMetadata(&memRes, 2u, 4u);
    ASSERT_FALSE(h.validate(meta));
}

TEST(MLBehaviorValidatorTest, RejectsUnknownActivationFunction) {
    pma::AlignedMemoryResource memRes;
    auto h = mlbehaviorvalidatortest::makeValidHarness(&memRes, 2u, 2u);
    // An out-of-range activation enum would fall through the execute() switch and propagate stale buffer data.
    h.opSet()->ops[0].neuralNet.layers[0].activationFunction = static_cast<dna::ActivationFunction>(99);
    auto meta = mlbehaviorvalidatortest::makeMetadata(&memRes, 2u, 4u);
    ASSERT_FALSE(h.validate(meta));
}

TEST(MLBehaviorValidatorTest, RejectsLeakyReLUWithoutParameter) {
    pma::AlignedMemoryResource memRes;
    auto h = mlbehaviorvalidatortest::makeValidHarness(&memRes, 2u, 2u);
    // leakyrelu dereferences activationFunctionParameters[0], which is empty here.
    h.opSet()->ops[0].neuralNet.layers[0].activationFunction = dna::ActivationFunction::leakyrelu;
    h.opSet()->ops[0].neuralNet.layers[0].activationFunctionParameters.clear();
    auto meta = mlbehaviorvalidatortest::makeMetadata(&memRes, 2u, 4u);
    ASSERT_FALSE(h.validate(meta));
}

TEST(MLBehaviorValidatorTest, AcceptsLeakyReLUWithParameter) {
    pma::AlignedMemoryResource memRes;
    auto h = mlbehaviorvalidatortest::makeValidHarness(&memRes, 2u, 2u);
    // leakyrelu with its slope parameter present is well-formed.
    auto& layer = h.opSet()->ops[0].neuralNet.layers[0];
    layer.activationFunction = dna::ActivationFunction::leakyrelu;
    layer.activationFunctionParameters = rl4::Vector<float>{1u, 0.01f, &memRes};
    auto meta = mlbehaviorvalidatortest::makeMetadata(&memRes, 2u, 4u);
    ASSERT_TRUE(h.validate(meta));
}

TEST(MLBehaviorValidatorTest, RejectsWeightOffsetPastFlatData) {
    pma::AlignedMemoryResource memRes;
    auto h = mlbehaviorvalidatortest::makeValidHarness(&memRes, 2u, 2u);
    // weightOffset points past the end of flatData, so the padded weight span reads out of bounds.
    h.opSet()->ops[0].neuralNet.layers[0].weightOffset = 1000u;
    auto meta = mlbehaviorvalidatortest::makeMetadata(&memRes, 2u, 4u);
    ASSERT_FALSE(h.validate(meta));
}

TEST(MLBehaviorValidatorTest, RejectsWeightSpanBeyondFlatData) {
    pma::AlignedMemoryResource memRes;
    auto h = mlbehaviorvalidatortest::makeValidHarness(&memRes, 2u, 2u);
    // Padded weight matrix (rows*cols) claims more floats than flatData holds, even at offset 0.
    h.opSet()->ops[0].neuralNet.layers[0].weights.padded = rl4::Extent{64u, 64u};
    auto meta = mlbehaviorvalidatortest::makeMetadata(&memRes, 2u, 4u);
    ASSERT_FALSE(h.validate(meta));
}

TEST(MLBehaviorValidatorTest, RejectsBiasOffsetPastFlatData) {
    pma::AlignedMemoryResource memRes;
    auto h = mlbehaviorvalidatortest::makeValidHarness(&memRes, 2u, 2u);
    // biasOffset + paddedRows biases spill past flatData.
    h.opSet()->ops[0].neuralNet.layers[0].biasOffset = 1000u;
    auto meta = mlbehaviorvalidatortest::makeMetadata(&memRes, 2u, 4u);
    ASSERT_FALSE(h.validate(meta));
}

TEST(MLBehaviorValidatorTest, RejectsColStrideBeyondPaddedCols) {
    pma::AlignedMemoryResource memRes;
    auto h = mlbehaviorvalidatortest::makeValidHarness(&memRes, 2u, 2u);
    // The input block view stride exceeds the padded column count that bounds the pointer walk.
    auto& layer = h.opSet()->ops[0].neuralNet.layers[0];
    layer.weights.cols = rl4::PaddedBlockView{99u, 99u, 99u};
    auto meta = mlbehaviorvalidatortest::makeMetadata(&memRes, 2u, 4u);
    ASSERT_FALSE(h.validate(meta));
}

TEST(MLBehaviorValidatorTest, RejectsRowStrideBeyondPaddedRows) {
    pma::AlignedMemoryResource memRes;
    auto h = mlbehaviorvalidatortest::makeValidHarness(&memRes, 2u, 2u);
    // A per-LOD output block view walks past the padded row count.
    auto& layer = h.opSet()->ops[0].neuralNet.layers[0];
    layer.weights.rows[0] = rl4::PaddedBlockView{99u, 99u, 99u};
    auto meta = mlbehaviorvalidatortest::makeMetadata(&memRes, 2u, 4u);
    ASSERT_FALSE(h.validate(meta));
}
