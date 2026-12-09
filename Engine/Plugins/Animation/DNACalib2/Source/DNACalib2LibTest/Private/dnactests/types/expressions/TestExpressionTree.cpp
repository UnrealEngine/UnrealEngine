// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnactests/Defs.h"
#include "dnactests/types/FakeRDFReader.h"

#include "dnacalib/TypeDefs.h"
#include "dnacalib/rig/Rig.h"
#include "dnacalib/types/expressions/ExpressionTree.h"

#include <cstdint>

namespace dnac2 {

namespace {

class ExpressionTreeRDFReader : public dnac2::FakeRDFReader {
public:
    explicit ExpressionTreeRDFReader(dnac2::MemoryResource* memRes = nullptr) :
        expressionNames{memRes},
        expressionTypes{memRes},
        expressionFunctionTypes{memRes},
        mainExpressionIndices{memRes},
        mainExpressionMultipliers{memRes} {

        expressionNames = {"Derived0", "Corrective", "Main0", "Target", "Complex", "Derived1", "Main1"};

        expressionTypes.assign({rdf::ExpressionType::Split,
                                rdf::ExpressionType::Corrective,
                                rdf::ExpressionType::Main,
                                rdf::ExpressionType::Target,
                                rdf::ExpressionType::Complex,
                                rdf::ExpressionType::Split,
                                rdf::ExpressionType::Main});

        mainExpressionIndices.assign({2u, 6u});
        mainExpressionMultipliers.assign({0.5f, 0.5f});
        complexExpressionIndex = 4u;
        targetExpressionIndex = 3u;
        divideExpressionSourceIndex = 1u;

        expressionFunctionTypes.assign({rdf::ExpressionFunctionType::Split,
                                        rdf::ExpressionFunctionType::Subtract,
                                        rdf::ExpressionFunctionType::NoOperation,
                                        rdf::ExpressionFunctionType::Sum,
                                        rdf::ExpressionFunctionType::Sum,
                                        rdf::ExpressionFunctionType::Split,
                                        rdf::ExpressionFunctionType::NoOperation});
    }

    std::uint16_t getExpressionCount() const override {
        return static_cast<std::uint16_t>(expressionTypes.size());
    }

    rdf::StringView getExpressionName(std::uint16_t expressionIndex) const override {
        return {expressionNames[expressionIndex].data(), expressionNames[expressionIndex].size()};
    }

    rdf::ExpressionType getExpressionType(std::uint16_t expressionIndex) const override {
        return expressionTypes[expressionIndex];
    }

    rdf::ExpressionFunctionType getExpressionFunctionType(std::uint16_t expressionIndex) const override {
        return expressionFunctionTypes[expressionIndex];
    }

    std::uint16_t getExpressionFunctionIndex(std::uint16_t /*unused*/) const override {
        return {};
    }

    std::uint16_t getSplitExpressionFunctionSourceExpressionIndex(std::uint16_t /*unused*/) const override {
        return divideExpressionSourceIndex;
    }

    rdf::ConstArrayView<std::uint16_t> getSplitExpressionFunctionSplitMapIndices(std::uint16_t /*unused*/) const override {
        return {};
    }

    rdf::ConstArrayView<std::uint16_t> getSplitExpressionFunctionSplitJointsIndices(std::uint16_t /*unused*/) const override {
        return {};
    }

    std::uint16_t getSubtractExpressionFunctionMinuendExpressionIndex(std::uint16_t /*unused*/) const override {
        return targetExpressionIndex;
    }

    std::uint16_t getSubtractExpressionFunctionSubtrahendExpressionIndex(std::uint16_t /*unused*/) const override {
        return complexExpressionIndex;
    }

    float getSubtractExpressionFunctionMinuendMultiplier(std::uint16_t /*unused*/) const override {
        return 1.0f;
    }

    float getSubtractExpressionFunctionSubtrahendMultiplier(std::uint16_t /*unused*/) const override {
        return 1.0f;
    }

    rdf::ConstArrayView<std::uint16_t> getSumExpressionFunctionExpressionIndices(std::uint16_t /*unused*/) const override {
        return rdf::ConstArrayView<std::uint16_t>{mainExpressionIndices};
    }

    rdf::ConstArrayView<float> getSumExpressionFunctionMultipliers(std::uint16_t /*unused*/) const override {
        return rdf::ConstArrayView<float>{mainExpressionMultipliers};
    }

    rdf::ConstArrayView<std::uint16_t> getSumExpressionFunctionExpressionIndicesWithCorrectives(
        std::uint16_t /*unused*/) const override {
        return rdf::ConstArrayView<std::uint16_t>{mainExpressionIndices};
    }

    rdf::ConstArrayView<float> getSumExpressionFunctionMultipliersWithCorrectives(std::uint16_t /*unused*/) const override {
        return rdf::ConstArrayView<float>{mainExpressionMultipliers};
    }

protected:
    dnac2::Vector<dnac2::String<char>> expressionNames;
    dnac2::Vector<rdf::ExpressionType> expressionTypes;
    dnac2::Vector<rdf::ExpressionFunctionType> expressionFunctionTypes;
    dnac2::Vector<std::uint16_t> mainExpressionIndices;
    dnac2::Vector<float> mainExpressionMultipliers;
    std::uint16_t divideExpressionSourceIndex;
    std::uint16_t targetExpressionIndex;
    std::uint16_t complexExpressionIndex;
};

class ExpressionTreeTest : public ::testing::Test {
protected:
    void SetUp() override {
        rdfReader = dnac2::makeScoped<ExpressionTreeRDFReader>(&memRes);
        tree = dnac2::makeScoped<dnac2::ExpressionTree>(rdfReader.get(), &memRes);
    }

    void TearDown() override {
    }

protected:
    static constexpr std::size_t expectedNodeCount = 7u;

    dnac2::DefaultMemoryResource memRes;
    dnac2::ScopedPtr<ExpressionTreeRDFReader> rdfReader;
    dnac2::ScopedPtr<dnac2::ExpressionTree> tree;
};

}  // namespace

struct dnac2::ExpressionTree::Accessor {

    static void assertNodeDirtiness(const dnac2::ExpressionTree& tree, ConstArrayView<dnac2::ExpressionDirtiness> expected) {
        ASSERT_EQ(tree.forwardTree.size(), expected.size());
        for (std::size_t i = {}; i < tree.forwardTree.size(); ++i) {
            ASSERT_EQ(tree.forwardTree[i].dirtiness, expected[i]);
        }
    }

    static void assertForwardDependencyOrder(const dnac2::ExpressionTree& tree, ConstArrayView<std::uint16_t> expected) {
        ASSERT_EQ(tree.forwardOrder.size(), expected.size());
        ASSERT_ELEMENTS_EQ(tree.forwardOrder, expected, expected.size());
    }

    static void assertReverseDependencyOrder(const dnac2::ExpressionTree& tree, ConstArrayView<std::uint16_t> expected) {
        ASSERT_EQ(tree.reverseOrder.size(), expected.size());
        ASSERT_ELEMENTS_EQ(tree.reverseOrder, expected, expected.size());
    }
};

TEST_F(ExpressionTreeTest, ForwardDependencyOrder) {
    // Main, Target, Main, Complex, Corrective, Derived, Derived
    const std::uint16_t expectedOrder[expectedNodeCount] = {2u, 3u, 6u, 4u, 1u, 5u, 0u};
    dnac2::ExpressionTree::Accessor::assertForwardDependencyOrder(
        *tree,
        dnac2::ConstArrayView<std::uint16_t>{expectedOrder, expectedNodeCount});
}

TEST_F(ExpressionTreeTest, ReverseDependencyOrder) {
    // Derived0, Main0, Derived1, Main1, Corrective, Complex, Target
    const std::uint16_t expectedOrder[expectedNodeCount] = {0u, 2u, 5u, 6u, 1u, 4u, 3u};
    dnac2::ExpressionTree::Accessor::assertReverseDependencyOrder(
        *tree,
        dnac2::ConstArrayView<std::uint16_t>{expectedOrder, expectedNodeCount});
}

TEST_F(ExpressionTreeTest, DirtyTracking) {
    const dnac2::ExpressionDirtiness initialDirtiness[expectedNodeCount] = {dnac2::ExpressionDirtiness::None,
                                                                            dnac2::ExpressionDirtiness::None,
                                                                            dnac2::ExpressionDirtiness::None,
                                                                            dnac2::ExpressionDirtiness::None,
                                                                            dnac2::ExpressionDirtiness::None,
                                                                            dnac2::ExpressionDirtiness::None,
                                                                            dnac2::ExpressionDirtiness::None};
    dnac2::ExpressionTree::Accessor::assertNodeDirtiness(
        *tree,
        dnac2::ConstArrayView<dnac2::ExpressionDirtiness>{initialDirtiness, expectedNodeCount});

    tree->markDirtyExpressionAndDependents(2u, dnac2::ModifiedDataType::Joint);  // Expression Main0, modified Joints

    // Everything becomes dirty except the other main expression and the target expression
    // Derived, Corrective, Main0, Target, Complex, Derived, Main1
    const dnac2::ExpressionDirtiness markedDirtiness[expectedNodeCount] = {
        dnac2::ExpressionDirtiness::Joint | dnac2::ExpressionDirtiness::CorrectiveBlendShape | dnac2::ExpressionDirtiness::Sculpt,
        dnac2::ExpressionDirtiness::Joint | dnac2::ExpressionDirtiness::CorrectiveBlendShape | dnac2::ExpressionDirtiness::Sculpt,
        dnac2::ExpressionDirtiness::CorrectiveBlendShape | dnac2::ExpressionDirtiness::Sculpt,
        dnac2::ExpressionDirtiness::None,
        dnac2::ExpressionDirtiness::Joint | dnac2::ExpressionDirtiness::CorrectiveBlendShape | dnac2::ExpressionDirtiness::Sculpt,
        dnac2::ExpressionDirtiness::Joint | dnac2::ExpressionDirtiness::CorrectiveBlendShape | dnac2::ExpressionDirtiness::Sculpt,
        dnac2::ExpressionDirtiness::None};
    dnac2::ExpressionTree::Accessor::assertNodeDirtiness(
        *tree,
        dnac2::ConstArrayView<dnac2::ExpressionDirtiness>{markedDirtiness, expectedNodeCount});
}

namespace {

class ComplexExpressionCyclicDependencyExpressionTreeRDFReader : public ExpressionTreeRDFReader {
public:
    explicit ComplexExpressionCyclicDependencyExpressionTreeRDFReader(dnac2::MemoryResource* memRes = nullptr) :
        ExpressionTreeRDFReader{memRes} {
        // Complex expression is its own dependency
        mainExpressionIndices.assign({2u, 4u, 6u});
        mainExpressionMultipliers.assign({0.5f, 0.5f, 0.5f});
    }
};

class CorrectiveExpressionCyclicDependencyExpressionTreeRDFReader : public ExpressionTreeRDFReader {
public:
    explicit CorrectiveExpressionCyclicDependencyExpressionTreeRDFReader(dnac2::MemoryResource* memRes = nullptr) :
        ExpressionTreeRDFReader{memRes} {
        // Corrective expression is its own dependency
        complexExpressionIndex = 1u;
    }
};

class DerivedExpressionCyclicDependencyExpressionTreeRDFReader : public ExpressionTreeRDFReader {
public:
    explicit DerivedExpressionCyclicDependencyExpressionTreeRDFReader(dnac2::MemoryResource* memRes = nullptr) :
        ExpressionTreeRDFReader{memRes} {
        // Derived expression is its own dependency
        divideExpressionSourceIndex = 0u;
    }
};

class CyclicDependencyExpressionTreeTest : public ::testing::Test {
protected:
    void SetUp() override {
    }

    void TearDown() override {
    }

protected:
    dnac2::DefaultMemoryResource memRes;
    dnac2::ScopedPtr<dnac2::ExpressionTree> tree;
};

}  // namespace

TEST_F(CyclicDependencyExpressionTreeTest, ComplexExpression) {
    const auto rdfReader = dnac2::makeScoped<ComplexExpressionCyclicDependencyExpressionTreeRDFReader>(&memRes);
    tree = dnac2::makeScoped<dnac2::ExpressionTree>(rdfReader.get(), &memRes);
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::ExpressionCyclicDependency);
    ASSERT_STREQ(error.message, "Detected cyclic dependency. Expression with index (4) depends on itself.");
}

TEST_F(CyclicDependencyExpressionTreeTest, DerivedExpression) {
    const auto rdfReader = dnac2::makeScoped<DerivedExpressionCyclicDependencyExpressionTreeRDFReader>(&memRes);
    tree = dnac2::makeScoped<dnac2::ExpressionTree>(rdfReader.get(), &memRes);
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::ExpressionCyclicDependency);
    ASSERT_STREQ(error.message, "Detected cyclic dependency. Expression with index (0) depends on itself.");
}

TEST_F(CyclicDependencyExpressionTreeTest, CorrectiveExpression) {
    const auto rdfReader = dnac2::makeScoped<CorrectiveExpressionCyclicDependencyExpressionTreeRDFReader>(&memRes);
    tree = dnac2::makeScoped<dnac2::ExpressionTree>(rdfReader.get(), &memRes);
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::ExpressionCyclicDependency);
    ASSERT_STREQ(error.message, "Detected cyclic dependency. Expression with index (1) depends on itself.");
}

}  // namespace dnac2
