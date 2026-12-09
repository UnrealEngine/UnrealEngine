// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnacalib/types/expressions/ExpressionTree.h"

#include "dnacalib/TypeDefs.h"
#include "dnacalib/rig/ExpressionDirtiness.h"
#include "dnacalib/rig/ModifiedDataType.h"
#include "dnacalib/rig/Rig.h"
#include "dnacalib/types/expressions/ExpressionUtils.h"
#include "dnacalib/types/expressions/functions/AddExpressionFunction.h"
#include "dnacalib/types/expressions/functions/CombineExpressionFunction.h"
#include "dnacalib/types/expressions/functions/DivideExpressionFunction.h"
#include "dnacalib/types/expressions/functions/PhaseExpressionFunction.h"
#include "dnacalib/types/expressions/functions/SculptToCBSExpressionFunction.h"
#include "dnacalib/types/expressions/functions/SubtractExpressionFunction.h"
#include "dnacalib/utils/FormatString.h"
#include "dnacalib/utils/ScopedEnumEx.h"

#include <cstddef>
#include <cstdint>

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

namespace dnac2 {

const sc::StatusCode Rig::ExpressionCyclicDependency{3006, "%s"};

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wglobal-constructors"
sc::StatusProvider ExpressionTree::status{Rig::ExpressionCyclicDependency};
#pragma clang diagnostic pop

ExpressionTree::Node::Node(MemoryResource* memRes) :
    dependents{memRes},
    expressionFunction{nullptr},
    dirtiness{ExpressionDirtiness::None},
    expressionType{ExpressionType::Unspecified} {
}

ConstArrayView<std::uint16_t> ExpressionTree::Node::getDependencies() const {
    if (expressionFunction != nullptr) {
        return expressionFunction->getDependencies();
    }
    return {};
}

ExpressionTree::ExpressionTree(const RigDefinitionReader* reader, MemoryResource* memRes_) :
    memRes{memRes_},
    forwardTree{memRes_},
    forwardOrder{memRes_},
    reverseTree{memRes_},
    reverseOrder{memRes_},
    psdLayers{memRes_},
    dirtyExpressions{memRes_},
    dirtyExpressionFlags{memRes_} {

    status.reset();

    const auto expressionCount = reader->getExpressionCount();
    forwardTree.reserve(expressionCount);
    reverseTree.reserve(expressionCount);
    std::generate_n(std::back_inserter(forwardTree), expressionCount, [this] { return Node{memRes}; });
    std::generate_n(std::back_inserter(reverseTree), expressionCount, [this] { return Node{memRes}; });
    // Because during node creation other nodes may be accessed as well in order to update
    // their functions (and dependencies), the above creation must precede this actual initialization
    for (std::uint16_t expressionIndex = {}; expressionIndex < expressionCount; ++expressionIndex) {
        createNode(expressionIndex, reader);
    }
    fillDependents();

    // Check nodes for cyclic dependencies
    if (checkForCircularDependencies()) {
        return;
    }

    forwardOrder = generateCalculationOrder(ConstArrayView<Node>{forwardTree});
    reverseOrder = generateCalculationOrder(ConstArrayView<Node>{reverseTree});
    // After all information about dependencies are available, an order can be established
    // that will guarantee a safe evaluation of the expression tree honoring the dependency tree
    fillPSDLayers(reader);
}

void ExpressionTree::createNode(std::uint16_t expressionIndex, const RigDefinitionReader* reader) {
    const auto type = reader->getExpressionType(expressionIndex);
    const auto functionType = reader->getExpressionFunctionType(expressionIndex);
    if (type == ExpressionType::Split) {
        // Divide function type only (PSDDefinition essentially)
        createDivideNode(expressionIndex, reader);
    } else if (type == ExpressionType::Complex) {
        // Complex function type only (PSDDefinition essentially)
        createComplexNode(expressionIndex, reader);
    } else if (type == ExpressionType::Target) {
        // Although this is also in PSDDefinition only, sculpt is considered always set (from DNA)
        createTargetNode(expressionIndex);
    } else if (type == ExpressionType::Corrective) {
        if (functionType == ExpressionFunctionType::Split) {
            createDivideNode(expressionIndex, reader);
        } else if (functionType == ExpressionFunctionType::Subtract) {
            createSubtractNode(expressionIndex, reader);
        }
    } else if (type == ExpressionType::Main) {
        if (functionType == ExpressionFunctionType::Phase) {
            createPhaseNode(expressionIndex, reader);
        } else {
            createTargetNode(expressionIndex);
        }
    }
    forwardTree[expressionIndex].expressionType = reader->getExpressionType(expressionIndex);
}

void ExpressionTree::createDivideNode(std::uint16_t expressionIndex, const RigDefinitionReader* reader) {
    const auto functionIndex = reader->getExpressionFunctionIndex(expressionIndex);
    const auto sourceExpressionIndex = reader->getSplitExpressionFunctionSourceExpressionIndex(functionIndex);
    const auto splitMapIndices = reader->getSplitExpressionFunctionSplitMapIndices(functionIndex);
    const auto splitJointsIndices = reader->getSplitExpressionFunctionSplitJointsIndices(functionIndex);
    auto forwardFactory = UniqueInstance<DivideExpressionFunction, ExpressionFunction>::with(memRes);
    forwardTree[expressionIndex].expressionFunction =
        forwardFactory.create(sourceExpressionIndex, splitMapIndices, splitJointsIndices, memRes);
    auto& reverseNode = reverseTree[sourceExpressionIndex];
    if (reverseNode.expressionFunction == nullptr) {
        auto reverseFactory = UniqueInstance<CombineExpressionFunction, ExpressionFunction>::with(memRes);
        reverseNode.expressionFunction = reverseFactory.create(memRes);
    }
    auto* combineNode = static_cast<CombineExpressionFunction*>(reverseNode.expressionFunction.get());
    combineNode->setDerivedExpression(expressionIndex, splitMapIndices, splitJointsIndices);
}

void ExpressionTree::createSubtractNode(std::uint16_t expressionIndex, const RigDefinitionReader* reader) {
    const auto functionIndex = reader->getExpressionFunctionIndex(expressionIndex);
    const auto targetExpressionIndex = reader->getSubtractExpressionFunctionMinuendExpressionIndex(functionIndex);
    const auto complexExpressionIndex = reader->getSubtractExpressionFunctionSubtrahendExpressionIndex(functionIndex);
    const auto targetMultiplier = reader->getSubtractExpressionFunctionMinuendMultiplier(functionIndex);
    const auto complexMultiplier = reader->getSubtractExpressionFunctionSubtrahendMultiplier(functionIndex);
    auto forwardFactory = UniqueInstance<SubtractExpressionFunction, ExpressionFunction>::with(memRes);
    auto reverseFactory = UniqueInstance<AddExpressionFunction, ExpressionFunction>::with(memRes);
    forwardTree[expressionIndex].expressionFunction =
        forwardFactory.create(targetExpressionIndex, complexExpressionIndex, targetMultiplier, complexMultiplier);
    const std::uint16_t expressionIndices[] = {expressionIndex, complexExpressionIndex};
    assert(targetMultiplier == 1.0f && complexMultiplier == 1.0f);
    // We are assuming multipliers are always 1.0f, we have insider information that in practice they actually are 1.0f and 1.0f.
    // If our insiders ever fail us use below formula to create new expressionFunction.
    // mt-Target multiplier, T-Target, mc-Complex multiplier, C-complex, E - expression
    // E = mt*T - mc*C           FORWARD
    // T = (E + mc*C) / mt       REVERSE
    const float expressionMultipliers[] = {1.0f, 1.0f};
    reverseTree[targetExpressionIndex].expressionFunction =
        reverseFactory.create(ConstArrayView<std::uint16_t>{expressionIndices, 2ul},
                              ConstArrayView<float>{expressionMultipliers, 2ul},
                              memRes);
}

void ExpressionTree::createComplexNode(std::uint16_t expressionIndex, const RigDefinitionReader* reader) {
    const auto functionIndex = reader->getExpressionFunctionIndex(expressionIndex);
    const auto expressionIndices = reader->getSumExpressionFunctionExpressionIndicesWithCorrectives(functionIndex);
    const auto multipliers = reader->getSumExpressionFunctionMultipliersWithCorrectives(functionIndex);
    auto factory = UniqueInstance<AddExpressionFunction, ExpressionFunction>::with(memRes);
    forwardTree[expressionIndex].expressionFunction = factory.create(expressionIndices, multipliers, memRes);
    reverseTree[expressionIndex].expressionFunction = factory.create(expressionIndices, multipliers, memRes);
}

void ExpressionTree::createTargetNode(std::uint16_t expressionIndex) {
    auto factory = UniqueInstance<SculptToCBSExpressionFunction, ExpressionFunction>::with(memRes);
    forwardTree[expressionIndex].expressionFunction = factory.create(memRes);
}

void ExpressionTree::createPhaseNode(std::uint16_t expressionIndex, const RigDefinitionReader* reader) {
    const auto functionIndex = reader->getExpressionFunctionIndex(expressionIndex);
    const auto sourceExpressionIndex = reader->getPhaseExpressionFunctionSourceExpressionIndex(functionIndex);
    const auto sourceExpressionPhase = reader->getPhaseExpressionFunctionSourceExpressionPhase(functionIndex);

    auto factory = UniqueInstance<PhaseExpressionFunction, ExpressionFunction>::with(memRes);

    auto& reverseNode = reverseTree[sourceExpressionIndex];
    if (reverseNode.expressionFunction == nullptr) {
        reverseNode.expressionFunction = factory.create(memRes);
    }
    auto* reverseFunc = static_cast<PhaseExpressionFunction*>(reverseNode.expressionFunction.get());
    reverseFunc->addPhaseExpression(expressionIndex, 0u, sourceExpressionPhase);

    auto& forwardNode = forwardTree[expressionIndex];
    forwardNode.expressionFunction = factory.create(memRes);
    auto* forwardFunc = static_cast<PhaseExpressionFunction*>(forwardNode.expressionFunction.get());
    forwardFunc->addPhaseExpression(sourceExpressionIndex, sourceExpressionPhase, 0u);
}

void ExpressionTree::fillDependents() {
    for (std::size_t i = 0; i < forwardTree.size(); i++) {
        for (std::uint16_t dependencyIndex : forwardTree[i].getDependencies()) {
            forwardTree[dependencyIndex].dependents.push_back(static_cast<std::uint16_t>(i));
        }
    }
}

Vector<std::uint16_t> ExpressionTree::generateCalculationOrder(ConstArrayView<Node> nodes) const {
    Vector<std::uint16_t> orderedNodes{memRes};
    Queue<std::uint16_t> unorderedNodes{memRes};

    orderedNodes.reserve(nodes.size());
    for (std::size_t nodeIndex = {}; nodeIndex < nodes.size(); ++nodeIndex) {
        unorderedNodes.push(static_cast<std::uint16_t>(nodeIndex));
    }
    Vector<bool> nodeInOrder(nodes.size(), false, memRes);
    const auto isNodeInOrder = [&nodeInOrder](std::uint16_t nodeIndex) { return nodeInOrder[nodeIndex]; };

    orderedNodes.reserve(unorderedNodes.size());
    while (!unorderedNodes.empty()) {
        const auto nodeIndex = unorderedNodes.front();
        unorderedNodes.pop();

        const auto& nodeDependencies = nodes[nodeIndex].getDependencies();
        if (std::all_of(nodeDependencies.begin(), nodeDependencies.end(), isNodeInOrder)) {
            nodeInOrder[nodeIndex] = true;
            orderedNodes.push_back(nodeIndex);
        } else {
            unorderedNodes.push(nodeIndex);
        }
    }
    return orderedNodes;
}

void ExpressionTree::evaluateForward(ExpressionCalculationData& expressionCalculationData,
                                     ArrayView<RawExpression> rawExpressions,
                                     const RigDefinitionReader* reader,
                                     const Filter& filter) {
    for (const auto nodeIndex : forwardOrder) {
        evaluateExpression(expressionCalculationData, rawExpressions, nodeIndex, reader, filter);
    }
}

void ExpressionTree::evaluateExpression(ExpressionCalculationData& expressionCalculationData,
                                        ArrayView<RawExpression> rawExpressions,
                                        std::uint16_t expressionIndex,
                                        const RigDefinitionReader* reader,
                                        const Filter& filter) {
    assert(expressionIndex < forwardTree.size());
    auto& node = forwardTree[expressionIndex];
    if (node.expressionFunction == nullptr) {
        // Mark joints and cbs as clean
        forwardTree[expressionIndex].dirtiness &= ~ExpressionDirtiness::Joint;
        forwardTree[expressionIndex].dirtiness &= ~ExpressionDirtiness::CorrectiveBlendShape;
        return;
    }
    if (filter(this, expressionCalculationData, rawExpressions, expressionIndex)) {
        const auto expressionType = reader->getExpressionType(expressionIndex);
        if (((expressionType == ExpressionType::Main) || (expressionType == ExpressionType::Target)) &&
            (reader->getExpressionFunctionType(expressionIndex) != ExpressionFunctionType::Phase)) {
            for (std::uint16_t phaseIndex = 0; phaseIndex < reader->getExpressionPhaseCount(expressionIndex); ++phaseIndex) {
                calculateSculpts(rawExpressions[expressionIndex],
                                 phaseIndex,
                                 expressionCalculationData,
                                 VersionForCalculation::LastClean,
                                 VersionForCalculation::LastClean,
                                 memRes);
                // Mark sculpts as clean
                forwardTree[expressionIndex].dirtiness &= ~ExpressionDirtiness::Sculpt;
            }
        }
        node.expressionFunction->calculate(expressionCalculationData, rawExpressions, rawExpressions[expressionIndex]);
        // Mark cbs as clean
        forwardTree[expressionIndex].dirtiness &= ~ExpressionDirtiness::CorrectiveBlendShape;
        if ((expressionType == ExpressionType::Split) || (expressionType == ExpressionType::Complex) ||
            (expressionType == ExpressionType::Corrective)) {
            // Mark joints as clean
            forwardTree[expressionIndex].dirtiness &= ~ExpressionDirtiness::Joint;
            // Mark sculpts as dirty
            forwardTree[expressionIndex].dirtiness |= ExpressionDirtiness::Sculpt;
        }
        // TODO: Shouldn't we update neutral versions regardless of the expression type?
        if (((expressionType == ExpressionType::Main) || (expressionType == ExpressionType::Target)) &&
            !isDeformationTypeOnly(rawExpressions[expressionIndex], DeformationType::JointsOnly)) {
            // TODO: Do we need the !isDeformationTypeJointsOnly condition?
            updateNeutralVersions(rawExpressions[expressionIndex], expressionCalculationData);
        }
    }
}

bool ExpressionTree::checkDependents(std::uint16_t nodeIndex, UnorderedSet<std::uint16_t>& currentlyProcessingNodes) const {
    if (currentlyProcessingNodes.find(nodeIndex) != currentlyProcessingNodes.end()) {
        const auto message =
            formatString(memRes, "Detected cyclic dependency. Expression with index (%u) depends on itself.", nodeIndex);
        status.set(Rig::ExpressionCyclicDependency, message.c_str());
        return true;
    }

    currentlyProcessingNodes.insert(nodeIndex);

    for (const auto dependentIndex : forwardTree[nodeIndex].dependents) {
        if (checkDependents(dependentIndex, currentlyProcessingNodes)) {
            return true;
        }
    }

    currentlyProcessingNodes.erase(nodeIndex);
    return false;
}

bool ExpressionTree::checkForCircularDependencies() const {
    for (std::size_t expressionIndex = 0; expressionIndex < forwardTree.size(); ++expressionIndex) {
        // Nodes that have dependencies will be processed within the processing of their dependencies
        if (forwardTree[expressionIndex].getDependencies().size() == 0) {
            UnorderedSet<std::uint16_t> currentlyProcessingNodes{memRes};
            if (checkDependents(static_cast<std::uint16_t>(expressionIndex), currentlyProcessingNodes)) {
                return true;
            }
        } else {
            // Cover the case where an expression is its only direct dependency (and therefore would not be covered as a dependent
            // of another expression)
            for (auto dependencyIndex : forwardTree[expressionIndex].getDependencies()) {
                if (dependencyIndex == expressionIndex) {
                    const auto message = formatString(memRes,
                                                      "Detected cyclic dependency. Expression with index (%u) depends on itself.",
                                                      dependencyIndex);
                    status.set(Rig::ExpressionCyclicDependency, message.c_str());
                    return true;
                }
            }
        }
    }
    return false;
}

UnorderedSet<std::uint16_t> ExpressionTree::getAllDependents(std::uint16_t expressionIndex) const {
    assert(expressionIndex < forwardTree.size());
    UnorderedSet<std::uint16_t> allDependents{memRes};
    std::function<void(const Node&)> getDependents = [&](const Node& node) {
        for (const auto dependentIndex : node.dependents) {
            allDependents.insert(dependentIndex);
            const auto& dependent = forwardTree[dependentIndex];
            getDependents(dependent);
        }
    };
    getDependents(forwardTree[expressionIndex]);
    return allDependents;
}

ConstArrayView<std::uint16_t> ExpressionTree::getDirtyExpressions() {
    dirtyExpressions.clear();
    for (std::uint16_t i = 0; i < static_cast<std::uint16_t>(forwardTree.size()); ++i) {
        const auto dirtiness = getExpressionDirtiness(i);
        if (contains(dirtiness, ExpressionDirtiness::Joint) || contains(dirtiness, ExpressionDirtiness::CorrectiveBlendShape) ||
            contains(dirtiness, ExpressionDirtiness::Sculpt)) {
            dirtyExpressions.push_back(i);
        }
    }
    return ConstArrayView<std::uint16_t>{dirtyExpressions};
}

ConstArrayView<ExpressionDirtiness> ExpressionTree::getDirtyExpressionFlags() {
    const auto dirtyExpressionIndices = getDirtyExpressions();
    dirtyExpressionFlags.clear();
    dirtyExpressionFlags.reserve(dirtyExpressionIndices.size());
    for (const auto i : dirtyExpressionIndices) {
        dirtyExpressionFlags.push_back(forwardTree[i].dirtiness);
    }
    return ConstArrayView<ExpressionDirtiness>{dirtyExpressionFlags};
}

void ExpressionTree::evaluateReverse(ExpressionCalculationData& expressionCalculationData,
                                     ArrayView<RawExpression> rawExpressions) {
    for (const auto nodeIndex : reverseOrder) {
        auto& node = reverseTree[nodeIndex];
        if (node.expressionFunction != nullptr) {
            node.expressionFunction->calculate(expressionCalculationData, rawExpressions, rawExpressions[nodeIndex]);
        }
    }
}

void ExpressionTree::markDirtyExpression(std::uint16_t expressionIndex, ModifiedDataType modifiedDataType) {
    if (expressionIndex < forwardTree.size()) {
        const auto expressionType = forwardTree[expressionIndex].expressionType;
        auto& nodeDirtyFlags = forwardTree[expressionIndex].dirtiness;

        if (contains(modifiedDataType, ModifiedDataType::Joint) || contains(modifiedDataType, ModifiedDataType::Neutral)) {
            nodeDirtyFlags |= ExpressionDirtiness::CorrectiveBlendShape;
            nodeDirtyFlags |= ExpressionDirtiness::Sculpt;
        }

        if (contains(modifiedDataType, ModifiedDataType::CorrectiveBlendShape)) {
            nodeDirtyFlags |= ExpressionDirtiness::Sculpt;
        }

        if (contains(modifiedDataType, ModifiedDataType::Sculpt)) {
            nodeDirtyFlags |= ExpressionDirtiness::CorrectiveBlendShape;
        }

        if ((expressionType == ExpressionType::Split) || (expressionType == ExpressionType::Complex) ||
            (expressionType == ExpressionType::Corrective)) {
            if (contains(modifiedDataType, ModifiedDataType::Joint)) {
                nodeDirtyFlags |= ExpressionDirtiness::Joint;
                return;
            }

            if (contains(modifiedDataType, ModifiedDataType::CorrectiveBlendShape)) {
                nodeDirtyFlags |= ExpressionDirtiness::CorrectiveBlendShape;
            }

            if (contains(modifiedDataType, ModifiedDataType::Sculpt)) {
                nodeDirtyFlags |= ExpressionDirtiness::Sculpt;
            }
        }
    }
}

void ExpressionTree::markDirtyExpressionAndDependents(std::uint16_t expressionIndex, ModifiedDataType modifiedDataType) {
    if (expressionIndex >= forwardTree.size()) {
        return;
    }
    Queue<std::uint16_t> dirtyNodes{memRes};
    dirtyNodes.push(expressionIndex);
    UnorderedSet<std::uint16_t> processedNodes{memRes};
    while (!dirtyNodes.empty()) {
        const auto nodeIndex = dirtyNodes.front();
        dirtyNodes.pop();
        auto& node = forwardTree[nodeIndex];

        if (processedNodes.find(nodeIndex) == processedNodes.end()) {
            processedNodes.insert(nodeIndex);
            markDirtyExpression(nodeIndex, modifiedDataType);
            for (const auto dependentIndex : node.dependents) {
                dirtyNodes.push(dependentIndex);
            }
        }
    }
}

void ExpressionTree::fillPSDLayers(const RigDefinitionReader* reader) {
    psdLayers.resize(reader->getExpressionCount(), 0);
    for (std::uint16_t psdIdx = 0; psdIdx < reader->getPSDDefinitionCount(); ++psdIdx) {
        const auto cmx = reader->getPSDDefinitionComplexExpressionIndex(psdIdx);
        const auto cor = reader->getPSDDefinitionCorrectiveExpressionIndex(psdIdx);
        const auto tgt = reader->getPSDDefinitionTargetExpressionIndex(psdIdx);
        const auto layer = reader->getPSDDefinitionLayer(psdIdx);
        psdLayers[cmx] = layer;
        psdLayers[cor] = layer;
        psdLayers[tgt] = layer;
        const auto& dependentIndices = forwardTree[cor].dependents;
        for (const auto idx : dependentIndices) {
            if (reader->getExpressionFunctionType(idx) == ExpressionFunctionType::Split) {
                psdLayers[idx] = layer;
            }
        }
    }
}

std::uint16_t ExpressionTree::getPSDLayer(std::uint16_t expressionIndex) const {
    return psdLayers[expressionIndex];
}

ExpressionDirtiness ExpressionTree::getExpressionDirtiness(std::uint16_t expressionIndex) const {
    assert(expressionIndex < forwardTree.size());
    return forwardTree[expressionIndex].dirtiness;
}

void ExpressionTree::setExpressionDirtiness(std::uint16_t expressionIndex, ExpressionDirtiness dirtiness) {
    assert(expressionIndex < forwardTree.size());
    forwardTree[expressionIndex].dirtiness = dirtiness;
}

ExpressionTree::Filter ExpressionTree::getFilterMaxPSDLayer(std::uint16_t psd) {
    return [psd](ExpressionTree* expressionTree,
                 const ExpressionCalculationData& /*unused*/,
                 ConstArrayView<RawExpression> /*unused*/,
                 std::uint16_t expressionIndex) { return expressionTree->getPSDLayer(expressionIndex) <= psd; };
}

ExpressionTree::Filter ExpressionTree::getFilterIsDirty() {
    return [](ExpressionTree* expressionTree,
              const ExpressionCalculationData& /*unused*/,
              ConstArrayView<RawExpression> /*unused*/,
              std::uint16_t expressionIndex) {
        const auto dirtiness = expressionTree->getExpressionDirtiness(expressionIndex);
        return contains(dirtiness, ExpressionDirtiness::Joint) || contains(dirtiness, ExpressionDirtiness::CorrectiveBlendShape);
    };
}

ExpressionTree::Filter ExpressionTree::getFilterIsSculptDirty() {
    return [](ExpressionTree* expressionTree,
              const ExpressionCalculationData& /*unused*/,
              ConstArrayView<RawExpression> /*unused*/,
              std::uint16_t expressionIndex) {
        return contains(expressionTree->getExpressionDirtiness(expressionIndex), ExpressionDirtiness::Sculpt);
    };
}

ExpressionTree::Filter ExpressionTree::getNoFilter() {
    return [](ExpressionTree* /*unused*/,
              const ExpressionCalculationData& /*unused*/,
              ConstArrayView<RawExpression> /*unused*/,
              std::uint16_t /*unused*/) { return true; };
}

ExpressionTree::Filter ExpressionTree::combineFilters(const Filter& filter0, const Filter& filter1) {
    if ((filter0 == nullptr) && (filter1 == nullptr)) {
        return getNoFilter();
    }
    if (filter0 == nullptr) {
        return filter1;
    }
    if (filter1 == nullptr) {
        return filter0;
    }
    return [filter0, filter1](ExpressionTree* expressionTree,
                              const ExpressionCalculationData& ecd,
                              ConstArrayView<RawExpression> rawExpressions,
                              std::uint16_t expressionIndex) {
        return filter0(expressionTree, ecd, rawExpressions, expressionIndex) &&
               filter1(expressionTree, ecd, rawExpressions, expressionIndex);
    };
}

ExpressionTree::Filter ExpressionTree::getFilter(const ExpressionCalculationFilter& filterParams) {
    const auto calculationType = filterParams.getExpressionCalculationType();
    Filter filter = getFilterMaxPSDLayer(filterParams.getMaxPSDLevel());
    if (calculationType == ExpressionCalculationType::Sculpt) {
        filter = combineFilters(filter, getFilterIsSculptDirty());
    } else {
        filter = combineFilters(filter, getFilterIsDirty());
    }
    const auto expressionIndices = filterParams.getExpressionIndices();
    if (expressionIndices.size() > 0u) {
        filter = combineFilters(filter, getFilterIsExpressionIndex(expressionIndices));
    }
    return filter;
}

}  // namespace dnac2
