// Copyright Epic Games, Inc. All Rights Reserved.

#include "rltests/Defs.h"

#include "riglogic/rbf/cpu/InterpolativeRBFSolver.h"
#include "riglogic/rbf/cpu/RBFSolver.h"
#include "riglogic/types/BoundedInputArchive.h"
#include "riglogic/version/Version.h"

#include <terse/archives/binary/OutputArchive.h>

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4324)
#endif

namespace {

class RBFSolverTest : public ::testing::Test {
protected:
    void SetUp() override {
        recipe.normalizeMethod = rl4::RBFNormalizeMethod::AlwaysNormalize;
        recipe.isAutomaticRadius = true;
        recipe.radius = 0.0f;
        recipe.twistAxis = dna::TwistAxis::X;
        recipe.weightThreshold = 0.001f;
    }

protected:
    pma::AlignedMemoryResource memRes;
    rl4::RBFSolverRecipe recipe;
};

}  // namespace

TEST_F(RBFSolverTest, InterpolativeGaussianSwingAngle0) {
    recipe.solverType = rl4::RBFSolverType::Interpolative;
    recipe.distanceMethod = rl4::RBFDistanceMethod::SwingAngle;
    recipe.weightFunction = rl4::RBFFunctionType::Gaussian;
    std::size_t targetCount = 4;
    pma::Vector<float> scaleFactors{targetCount, 1.0f, &memRes};
    recipe.targetScales = scaleFactors;
    recipe.rawControlCount = 4u;
    pma::Vector<float> targetValues{0.0f,
                                    0.0f,
                                    0.0f,
                                    1.0f,
                                    -0.0936718f,
                                    -0.12003f,
                                    0.663135f,
                                    0.732851f,
                                    0.123443f,
                                    0.0891258f,
                                    -0.199695f,
                                    0.967957f,
                                    -0.12003f,
                                    0.0936719f,
                                    -0.732851f,
                                    0.663135f};
    recipe.targetValues = targetValues;
    auto solver = rl4::RBFSolver::create(recipe, &memRes);
    pma::Vector<float> input{-0.0936718f, -0.12003f, 0.663135f, 0.732851f};
    pma::Vector<float> buffer{targetCount, 0.0f, &memRes};
    pma::Vector<float> result{targetCount, 0.0f, &memRes};

    solver->solve(input, buffer, result);
    pma::Vector<float> expected{0.0f, 1.0f, 0.0f, 0.0f};
    EXPECT_ELEMENTS_NEAR(result, expected, targetCount, 0.0001f);
    input = {0.0f, 0.0f, -0.47362f, 0.880729f};
    solver->solve(input, buffer, result);
    expected = {0.0657254f, 0.0f, 0.453696f, 0.480578f};
    EXPECT_ELEMENTS_NEAR(result, expected, targetCount, 0.0001f);
}

TEST_F(RBFSolverTest, InterpolativeGaussianSwingAngle1) {
    recipe.solverType = rl4::RBFSolverType::Interpolative;
    recipe.distanceMethod = rl4::RBFDistanceMethod::SwingAngle;
    recipe.weightFunction = rl4::RBFFunctionType::Gaussian;
    std::size_t targetCount = 12u;
    pma::Vector<float> scaleFactors{targetCount, 1.0f, &memRes};
    recipe.targetScales = scaleFactors;
    recipe.rawControlCount = 4u;
    pma::Vector<float> targetValues{
        0.000000000000000f,  0.000000000000000f,  0.000000000000000f,  1.000000000000000f,  -0.003081271657720f,
        -0.118239738047123f, -0.009329595603049f, 0.992936491966248f,  -0.008705757558346f, 0.009779179468751f,
        -0.141530960798264f, 0.989847242832184f,  0.026532903313637f,  -0.811531901359558f, -0.024197027087212f,
        0.583203732967377f,  -0.000952127971686f, 0.013058164156973f,  0.076173260807991f,  0.997008621692657f,
        -0.044993601739407f, -0.664866507053375f, 0.044108338654041f,  0.744300007820129f,  -0.005394733510911f,
        0.099454566836357f,  -0.012115634977818f, 0.994953811168671f,  0.009781738743186f,  0.008702844381332f,
        0.372627735137939f,  0.927888572216034f,  -0.009282855316997f, 0.312406390905380f,  -0.014897738583386f,
        0.949786365032196f,  -0.003883346682414f, -0.450696706771851f, -0.001544478582218f, 0.892667353153229f,
        -0.005706345662475f, -0.011783968657255f, -0.714682221412659f, 0.699326753616333f,  0.000949318520725f,
        -0.013058470562100f, -0.825225293636322f, 0.564651966094971f};

    recipe.targetValues = targetValues;
    auto solver = rl4::RBFSolver::create(recipe, &memRes);
    pma::Vector<float> input{-0.005706345662475f, -0.011783968657255f, -0.714682221412659f, 0.699326753616333f};
    pma::Vector<float> buffer{targetCount, 0.0f, &memRes};
    pma::Vector<float> result{targetCount, 0.0f, &memRes};

    solver->solve(input, buffer, result);
    pma::Vector<float> expected{0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
    EXPECT_ELEMENTS_NEAR(result, expected, targetCount, 0.0001f);

    input = {0.620591878890991f, 0.382426619529724f, -0.683809995651245f, 0.031930625438690f};
    solver->solve(input, buffer, result);
    expected = {0.0f, 0.0f, 0.0f, 0.212102f, 0.0116427f, 0.0f, 0.0f, 0.279036f, 0.473921f, 0.0f, 0.0033996f, 0.0198993f};

    EXPECT_ELEMENTS_NEAR(result, expected, targetCount, 0.0001f);
}

TEST_F(RBFSolverTest, AdditiveGaussianSwingAngle0) {
    recipe.solverType = rl4::RBFSolverType::Additive;
    recipe.distanceMethod = rl4::RBFDistanceMethod::SwingAngle;
    recipe.weightFunction = rl4::RBFFunctionType::Gaussian;
    std::size_t targetCount = 4;
    pma::Vector<float> scaleFactors{targetCount, 1.0f, &memRes};
    recipe.targetScales = scaleFactors;
    recipe.rawControlCount = 4u;
    pma::Vector<float> targetValues{0.0f,
                                    0.0f,
                                    0.0f,
                                    1.0f,
                                    -0.0936718f,
                                    -0.12003f,
                                    0.663135f,
                                    0.732851f,
                                    0.123443f,
                                    0.0891258f,
                                    -0.199695f,
                                    0.967957f,
                                    -0.12003f,
                                    0.0936719f,
                                    -0.732851f,
                                    0.663135f};
    recipe.targetValues = targetValues;
    auto solver = rl4::RBFSolver::create(recipe, &memRes);
    pma::Vector<float> input{-0.0936718f, -0.12003f, 0.663135f, 0.732851f};
    pma::Vector<float> buffer{targetCount, 0.0f, &memRes};
    pma::Vector<float> result{targetCount, 0.0f, &memRes};

    solver->solve(input, buffer, result);
    pma::Vector<float> expected{0.242209f, 0.41645f, 0.20938f, 0.131961f};

    EXPECT_ELEMENTS_NEAR(result, expected, targetCount, 0.0001f);
}

// TwistAngle must match UE's RBFDistanceMetric::TwistAngle: |twistA - twistB| on unwound angles, range [0, 2pi].
// The pre-fix implementation took the arc length between twist quaternions, which wraps at pi (a 240-degree
// separation read as 120), so these pin the unwrapped metric. Radius is in radians (2pi == 360 degrees).

TEST_F(RBFSolverTest, AdditiveLinearTwistAngleDoesNotWrapAtPi) {
    recipe.solverType = rl4::RBFSolverType::Additive;
    recipe.distanceMethod = rl4::RBFDistanceMethod::TwistAngle;
    recipe.weightFunction = rl4::RBFFunctionType::Linear;
    recipe.normalizeMethod = rl4::RBFNormalizeMethod::OnlyNormalizeAboveOne;
    recipe.twistAxis = dna::TwistAxis::Z;
    recipe.isAutomaticRadius = false;
    recipe.radius = 2.0f * 3.14159265f;
    std::size_t targetCount = 1u;
    pma::Vector<float> scaleFactors{targetCount, 1.0f, &memRes};
    recipe.targetScales = scaleFactors;
    recipe.rawControlCount = 4u;
    // Target: -120 degrees about Z
    pma::Vector<float> targetValues{0.0f, 0.0f, -0.8660254f, 0.5f};
    recipe.targetValues = targetValues;
    auto solver = rl4::RBFSolver::create(recipe, &memRes);
    // Input: +120 degrees about Z -> twist distance 240 degrees, linear weight 1 - 240 / 360
    pma::Vector<float> input{0.0f, 0.0f, 0.8660254f, 0.5f};
    pma::Vector<float> buffer{targetCount, 0.0f, &memRes};
    pma::Vector<float> result{targetCount, 0.0f, &memRes};

    solver->solve(input, buffer, result);
    pma::Vector<float> expected{0.3333333f};
    EXPECT_ELEMENTS_NEAR(result, expected, targetCount, 0.0001f);
}

TEST_F(RBFSolverTest, AdditiveLinearTwistAngleUnwindsNegatedQuaternionAndIgnoresSwing) {
    recipe.solverType = rl4::RBFSolverType::Additive;
    recipe.distanceMethod = rl4::RBFDistanceMethod::TwistAngle;
    recipe.weightFunction = rl4::RBFFunctionType::Linear;
    recipe.normalizeMethod = rl4::RBFNormalizeMethod::OnlyNormalizeAboveOne;
    recipe.twistAxis = dna::TwistAxis::Z;
    recipe.isAutomaticRadius = false;
    recipe.radius = 2.0f * 3.14159265f;
    std::size_t targetCount = 1u;
    pma::Vector<float> scaleFactors{targetCount, 1.0f, &memRes};
    recipe.targetScales = scaleFactors;
    recipe.rawControlCount = 4u;
    // Target: +90 degrees about Z
    pma::Vector<float> targetValues{0.0f, 0.0f, 0.7071068f, 0.7071068f};
    recipe.targetValues = targetValues;
    auto solver = rl4::RBFSolver::create(recipe, &memRes);
    // Input: -(swingX(60) * twistZ(90)); the negated representation yields 2 * atan2 == -270 degrees, which must
    // unwind to +90 (distance 0), and the swing component must not contribute.
    pma::Vector<float> input{-0.3535534f, 0.3535534f, -0.6123724f, -0.6123724f};
    pma::Vector<float> buffer{targetCount, 0.0f, &memRes};
    pma::Vector<float> result{targetCount, 0.0f, &memRes};

    solver->solve(input, buffer, result);
    pma::Vector<float> expected{1.0f};
    EXPECT_ELEMENTS_NEAR(result, expected, targetCount, 0.0001f);
}

TEST_F(RBFSolverTest, InterpolativeLinearTwistAngleHalfJointSetup) {
    // The MetaHuman body finger "half" solvers: targets at 0 / +120 / -120 / -20 degrees about Z, Linear, radius 360.
    // With the unwrapped metric the net is a 1D piecewise-linear interpolation, so an input between two neighboring
    // targets weights exactly those two. The wrapped metric instead activated the -20 target for a +40 input.
    recipe.solverType = rl4::RBFSolverType::Interpolative;
    recipe.distanceMethod = rl4::RBFDistanceMethod::TwistAngle;
    recipe.weightFunction = rl4::RBFFunctionType::Linear;
    recipe.normalizeMethod = rl4::RBFNormalizeMethod::AlwaysNormalize;
    recipe.twistAxis = dna::TwistAxis::Z;
    recipe.isAutomaticRadius = false;
    recipe.radius = 2.0f * 3.14159265f;
    std::size_t targetCount = 4u;
    pma::Vector<float> scaleFactors{targetCount, 1.0f, &memRes};
    recipe.targetScales = scaleFactors;
    recipe.rawControlCount = 4u;
    pma::Vector<float> targetValues{0.0f,
                                    0.0f,
                                    0.0f,
                                    1.0f,  // default
                                    0.0f,
                                    0.0f,
                                    0.8660254f,
                                    0.5f,  // curl +120
                                    0.0f,
                                    0.0f,
                                    -0.8660254f,
                                    0.5f,  // push -120
                                    0.0f,
                                    0.0f,
                                    -0.1736482f,
                                    0.9848078f};  // caps -20
    recipe.targetValues = targetValues;
    auto solver = rl4::RBFSolver::create(recipe, &memRes);
    pma::Vector<float> buffer{targetCount, 0.0f, &memRes};
    pma::Vector<float> result{targetCount, 0.0f, &memRes};

    // +90 degrees: three quarters of the way from default to curl
    pma::Vector<float> input{0.0f, 0.0f, 0.7071068f, 0.7071068f};
    solver->solve(input, buffer, result);
    pma::Vector<float> expected{0.25f, 0.75f, 0.0f, 0.0f};
    EXPECT_ELEMENTS_NEAR(result, expected, targetCount, 0.001f);

    // +40 degrees: one third of the way from default to curl
    input = {0.0f, 0.0f, 0.3420201f, 0.9396926f};
    solver->solve(input, buffer, result);
    expected = {0.6666667f, 0.3333333f, 0.0f, 0.0f};
    EXPECT_ELEMENTS_NEAR(result, expected, targetCount, 0.001f);

    // -90 degrees: between caps and push
    input = {0.0f, 0.0f, -0.7071068f, 0.7071068f};
    solver->solve(input, buffer, result);
    expected = {0.0f, 0.0f, 0.7f, 0.3f};
    EXPECT_ELEMENTS_NEAR(result, expected, targetCount, 0.001f);
}

namespace {

// The finger half-joint setup: targets at 0 / +120 / -120 / -20 degrees about Z, Linear, radius 360, Interpolative.
void setHalfJointRecipe(rl4::RBFSolverRecipe& recipe, rl4::RBFDistanceMethod distanceMethod) {
    recipe.solverType = rl4::RBFSolverType::Interpolative;
    recipe.distanceMethod = distanceMethod;
    recipe.weightFunction = rl4::RBFFunctionType::Linear;
    recipe.normalizeMethod = rl4::RBFNormalizeMethod::AlwaysNormalize;
    recipe.twistAxis = dna::TwistAxis::Z;
    recipe.isAutomaticRadius = false;
    recipe.radius = 2.0f * 3.14159265f;
    recipe.rawControlCount = 4u;
}

const float halfJointTargets[] =
    {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.8660254f, 0.5f, 0.0f, 0.0f, -0.8660254f, 0.5f, 0.0f, 0.0f, -0.1736482f, 0.9848078f};

}  // namespace

TEST_F(RBFSolverTest, InterpolativeTwistAngleRestoreMatchesFreshBuild) {
    setHalfJointRecipe(recipe, rl4::RBFDistanceMethod::TwistAngle);
    const std::size_t targetCount = 4u;
    pma::Vector<float> scaleFactors{targetCount, 1.0f, &memRes};
    recipe.targetScales = scaleFactors;
    recipe.targetValues = rl4::ConstArrayView<float>{halfJointTargets, sizeof(halfJointTargets) / sizeof(float)};
    auto solver = rl4::RBFSolver::create(recipe, &memRes);

    auto stream = rl4::makeScoped<rl4::MemoryStream>(&memRes);
    terse::BinaryOutputArchive<rl4::BoundedIOStream> output{stream.get()};
    solver->save(output);
    stream->seek(0ul);
    rl4::BoundedInputArchive input{stream.get()};
    rl4::InterpolativeRBFSolver restored{&memRes};
    restored.load(input);
    ASSERT_TRUE(input.isOk());

    pma::Vector<float> query{0.0f, 0.0f, 0.7071068f, 0.7071068f};
    pma::Vector<float> buffer{targetCount, 0.0f, &memRes};
    pma::Vector<float> expected{targetCount, 0.0f, &memRes};
    pma::Vector<float> result{targetCount, 0.0f, &memRes};
    solver->solve(query, buffer, expected);
    query = {0.0f, 0.0f, 0.7071068f, 0.7071068f};
    restored.solve(query, buffer, result);
    EXPECT_ELEMENTS_NEAR(result, expected, targetCount, 0.0001f);
    EXPECT_NEAR(result[1], 0.75f, 0.001f);
}

#if (RL_MAJOR_VERSION < 13) || ((RL_MAJOR_VERSION == 13) && (RL_MINOR_VERSION < 4))
TEST_F(RBFSolverTest, InterpolativeTwistAngleRestoreRebuildsWrappedMetricCoefficients) {
    // Emulates a snapshot dumped by a library that still evaluated TwistAngle as the arc length between twist
    // quaternions. The stored targets are whatever the current TwistAngle conversion produces (taken from a real
    // solver, exactly what save() writes), and the coefficient matrix is the one the Quaternion metric yields over
    // those stored targets, which is precisely what the wrapped TwistAngle computed. The restore path must rebuild the
    // matrix from the targets, or the restored solver keeps the wrong interpolation.
    const std::size_t targetCount = 4u;
    pma::Vector<float> scaleFactors{targetCount, 1.0f, &memRes};
    recipe.targetScales = scaleFactors;
    recipe.targetValues = rl4::ConstArrayView<float>{halfJointTargets, sizeof(halfJointTargets) / sizeof(float)};

    setHalfJointRecipe(recipe, rl4::RBFDistanceMethod::TwistAngle);
    auto fixedSolver = rl4::RBFSolver::create(recipe, &memRes);
    rl4::Vector<rl4::AlignedVector<float>> targets{&memRes};
    targets.resize(targetCount);
    pma::Vector<float> storedTargetValues{&memRes};
    for (std::size_t ti = 0u; ti < targetCount; ++ti) {
        const auto& stored = fixedSolver->getTargets()[ti];
        targets[ti].assign(stored.begin(), stored.end());
        storedTargetValues.insert(storedTargetValues.end(), stored.begin(), stored.end());
    }

    // Wrapped-metric coefficients over the stored targets: pre-fix TwistAngle was getTwist followed by the arc length,
    // and the Quaternion metric applies no conversion, so building it directly over the stored targets reproduces it.
    recipe.targetValues = storedTargetValues;
    setHalfJointRecipe(recipe, rl4::RBFDistanceMethod::Quaternion);
    auto wrappedSolver = rl4::RBFSolver::create(recipe, &memRes);
    const auto* wrapped = static_cast<const rl4::InterpolativeRBFSolver*>(wrappedSolver.get());

    // Field order mirrors RBFSolver::save followed by InterpolativeRBFSolver::save.
    rl4::Vector<float> targetScale{scaleFactors.begin(), scaleFactors.end(), &memRes};
    float radius = recipe.radius;
    float weightThreshold = recipe.weightThreshold;
    auto distanceMethod = rl4::RBFDistanceMethod::TwistAngle;
    auto weightFunction = recipe.weightFunction;
    auto normalizeMethod = recipe.normalizeMethod;
    auto twistAxis = recipe.twistAxis;
    rl4::Matrix<float> coefficients{&memRes};
    coefficients.resize(targetCount);
    for (std::size_t i = 0u; i < targetCount; ++i) {
        coefficients[i].assign(wrapped->getCoefficients()[i].begin(), wrapped->getCoefficients()[i].end());
    }

    auto stream = rl4::makeScoped<rl4::MemoryStream>(&memRes);
    terse::BinaryOutputArchive<rl4::BoundedIOStream> output{stream.get()};
    output(targets);
    output(targetScale);
    output(radius);
    output(weightThreshold);
    output(distanceMethod);
    output(weightFunction);
    output(normalizeMethod);
    output(twistAxis);
    output(coefficients);
    stream->seek(0ul);

    rl4::BoundedInputArchive input{stream.get()};
    rl4::InterpolativeRBFSolver restored{&memRes};
    restored.load(input);
    ASSERT_TRUE(input.isOk());
    ASSERT_EQ(restored.getDistanceMethod(), rl4::RBFDistanceMethod::TwistAngle);

    pma::Vector<float> query{0.0f, 0.0f, 0.7071068f, 0.7071068f};
    pma::Vector<float> buffer{targetCount, 0.0f, &memRes};
    pma::Vector<float> result{targetCount, 0.0f, &memRes};
    restored.solve(query, buffer, result);
    pma::Vector<float> expected{0.25f, 0.75f, 0.0f, 0.0f};
    EXPECT_ELEMENTS_NEAR(result, expected, targetCount, 0.001f);
}
#endif

TEST_F(RBFSolverTest, InterpolativeRestoreRejectsMismatchedCoefficientMatrix) {
    // Quaternion: no input conversion, so the raw targets serialized below are exactly what save() writes, and the
    // pure-Z targets stay distinct (SwingAngle about Z would collapse them all onto the identity swing).
    setHalfJointRecipe(recipe, rl4::RBFDistanceMethod::Quaternion);
    const std::size_t targetCount = 4u;
    pma::Vector<float> scaleFactors{targetCount, 1.0f, &memRes};
    recipe.targetScales = scaleFactors;
    recipe.targetValues = rl4::ConstArrayView<float>{halfJointTargets, sizeof(halfJointTargets) / sizeof(float)};
    auto solver = rl4::RBFSolver::create(recipe, &memRes);
    const auto* interpolative = static_cast<const rl4::InterpolativeRBFSolver*>(solver.get());

    // Same state as save(), but with one coefficient row dropped.
    rl4::Vector<rl4::AlignedVector<float>> targets{&memRes};
    targets.resize(targetCount);
    for (std::size_t ti = 0u; ti < targetCount; ++ti) {
        targets[ti].assign(halfJointTargets + ti * 4u, halfJointTargets + ti * 4u + 4u);
    }
    rl4::Vector<float> targetScale{scaleFactors.begin(), scaleFactors.end(), &memRes};
    float radius = recipe.radius;
    float weightThreshold = recipe.weightThreshold;
    auto distanceMethod = recipe.distanceMethod;
    auto weightFunction = recipe.weightFunction;
    auto normalizeMethod = recipe.normalizeMethod;
    auto twistAxis = recipe.twistAxis;
    rl4::Matrix<float> coefficients{&memRes};
    coefficients.resize(targetCount - 1u);
    for (std::size_t i = 0u; i + 1u < targetCount; ++i) {
        coefficients[i].assign(interpolative->getCoefficients()[i].begin(), interpolative->getCoefficients()[i].end());
    }

    auto stream = rl4::makeScoped<rl4::MemoryStream>(&memRes);
    terse::BinaryOutputArchive<rl4::BoundedIOStream> output{stream.get()};
    output(targets);
    output(targetScale);
    output(radius);
    output(weightThreshold);
    output(distanceMethod);
    output(weightFunction);
    output(normalizeMethod);
    output(twistAxis);
    output(coefficients);
    stream->seek(0ul);

    rl4::BoundedInputArchive input{stream.get()};
    rl4::InterpolativeRBFSolver restored{&memRes};
    restored.load(input);
    EXPECT_FALSE(input.isOk());
}

namespace {

// Serializes a TwistAngle Interpolative solver state with the given target rows and a well-formed
// targetCount x targetCount coefficient matrix, then loads it. Returns the archive's isOk() after load.
bool loadTwistAngleSnapshot(pma::AlignedMemoryResource& memRes, const rl4::Vector<rl4::AlignedVector<float>>& targets) {
    const std::size_t targetCount = targets.size();
    rl4::Vector<rl4::AlignedVector<float>> storedTargets{targets.begin(), targets.end(), &memRes};
    rl4::Vector<float> targetScale{targetCount, 1.0f, &memRes};
    float radius = 2.0f * 3.14159265f;
    float weightThreshold = 0.001f;
    auto distanceMethod = rl4::RBFDistanceMethod::TwistAngle;
    auto weightFunction = rl4::RBFFunctionType::Linear;
    auto normalizeMethod = rl4::RBFNormalizeMethod::AlwaysNormalize;
    auto twistAxis = dna::TwistAxis::Z;
    rl4::Matrix<float> coefficients{&memRes};
    coefficients.resize(targetCount);
    for (auto& row : coefficients) {
        row.assign(targetCount, 0.0f);
    }
    auto stream = rl4::makeScoped<rl4::MemoryStream>(&memRes);
    terse::BinaryOutputArchive<rl4::BoundedIOStream> output{stream.get()};
    output(storedTargets);
    output(targetScale);
    output(radius);
    output(weightThreshold);
    output(distanceMethod);
    output(weightFunction);
    output(normalizeMethod);
    output(twistAxis);
    output(coefficients);
    stream->seek(0ul);
    rl4::BoundedInputArchive input{stream.get()};
    rl4::InterpolativeRBFSolver restored{&memRes};
    restored.load(input);
    return input.isOk();
}

}  // namespace

// The TwistAngle rebuild in load() runs the distance functor over every pair of restored targets, sizing its reads by
// the current row, before RBFBehaviorValidator can check target widths. Ragged rows must be rejected up front; the
// long-first-row case is an ASan heap-buffer-overflow without the guard, the short-row case a silent read of padding.

TEST_F(RBFSolverTest, InterpolativeTwistAngleRestoreRejectsLongerTargetRow) {
    rl4::Vector<rl4::AlignedVector<float>> targets{&memRes};
    targets.resize(3u);
    targets[0].assign(64u, 0.5f);
    targets[1].assign({0.0f, 0.0f, 0.8660254f, 0.5f});
    targets[2].assign({0.0f, 0.0f, -0.8660254f, 0.5f});
    EXPECT_FALSE(loadTwistAngleSnapshot(memRes, targets));
}

TEST_F(RBFSolverTest, InterpolativeTwistAngleRestoreRejectsShorterTargetRow) {
    rl4::Vector<rl4::AlignedVector<float>> targets{&memRes};
    targets.resize(4u);
    targets[0].assign({0.0f, 0.0f, 0.0f, 1.0f});
    targets[1].assign({0.0f, 0.0f, 0.8660254f, 0.5f});
    targets[2].assign({0.0f, 0.0f});
    targets[3].assign({0.0f, 0.0f, -0.1736482f, 0.9848078f});
    EXPECT_FALSE(loadTwistAngleSnapshot(memRes, targets));
}
