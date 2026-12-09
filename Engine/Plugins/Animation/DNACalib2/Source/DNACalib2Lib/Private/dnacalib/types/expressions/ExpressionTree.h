// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/TypeDefs.h"
#include "dnacalib/rig/ExpressionCalculationFilter.h"
#include "dnacalib/rig/ExpressionDirtiness.h"
#include "dnacalib/rig/ModifiedDataType.h"
#include "dnacalib/types/expressions/functions/ExpressionFunction.h"

namespace dnac2 {

class ExpressionTree {
private:
    struct Node {
        using ExpressionFunctionPointer = UniqueInstance<ExpressionFunction>::PointerType;

        explicit Node(MemoryResource* memRes);
        ConstArrayView<uint16_t> getDependencies() const;

        Vector<std::uint16_t> dependents;
        ExpressionFunctionPointer expressionFunction;
        ExpressionDirtiness dirtiness;
        ExpressionType expressionType;
    };

public:
    static sc::StatusProvider status;

    struct Accessor;
    friend Accessor;
    // true means expression has passed filter
    using Filter = std::function<bool(ExpressionTree* expressionTree,
                                      const ExpressionCalculationData& expressionCalculationData,
                                      ConstArrayView<RawExpression> rawExpressions,
                                      std::uint16_t expressionIndex)>;
    static Filter getFilterMaxPSDLayer(std::uint16_t psd);
    static Filter getNoFilter();
    static Filter getFilterIsDirty();
    static Filter getFilterIsSculptDirty();
    static Filter getFilter(const ExpressionCalculationFilter& filterParams);
    static Filter combineFilters(const Filter& filter0, const Filter& filter1);

    template<typename Container>
    static Filter getFilterIsExpressionIndex(Container expressionIndices) {
        return [expressionIndices](ExpressionTree* /*unused*/,
                                   const ExpressionCalculationData& /*unused*/,
                                   ConstArrayView<RawExpression> /*unused*/,
                                   std::uint16_t expressionIndex) {
            return std::find(expressionIndices.begin(), expressionIndices.end(), expressionIndex) != expressionIndices.end();
        };
    }

public:
    ExpressionTree(const RigDefinitionReader* reader, MemoryResource* memRes_);

    void evaluateForward(ExpressionCalculationData& expressionCalculationData,
                         ArrayView<RawExpression> rawExpressions,
                         const RigDefinitionReader* reader,
                         const Filter& filter = getFilterIsDirty());

    void evaluateReverse(ExpressionCalculationData& expressionCalculationData, ArrayView<RawExpression> rawExpressions);
    void markDirtyExpression(std::uint16_t expressionIndex, ModifiedDataType modifiedDataType);
    void markDirtyExpressionAndDependents(std::uint16_t expressionIndex, ModifiedDataType modifiedDataType);
    void evaluateExpression(ExpressionCalculationData& expressionCalculationData,
                            ArrayView<RawExpression> rawExpressions,
                            std::uint16_t expressionIndex,
                            const RigDefinitionReader* reader,
                            const Filter& filter = getFilterIsDirty());
    ConstArrayView<std::uint16_t> getDirtyExpressions();
    ConstArrayView<ExpressionDirtiness> getDirtyExpressionFlags();
    std::uint16_t getPSDLayer(std::uint16_t expressionIndex) const;
    UnorderedSet<std::uint16_t> getAllDependents(std::uint16_t expressionIndex) const;

    ExpressionDirtiness getExpressionDirtiness(std::uint16_t expressionIndex) const;
    void setExpressionDirtiness(std::uint16_t expressionIndex, ExpressionDirtiness dirtiness);

private:
    void createNode(std::uint16_t expressionIndex, const RigDefinitionReader* reader);
    void createDivideNode(std::uint16_t expressionIndex, const RigDefinitionReader* reader);
    void createSubtractNode(std::uint16_t expressionIndex, const RigDefinitionReader* reader);
    void createComplexNode(std::uint16_t expressionIndex, const RigDefinitionReader* reader);
    void createTargetNode(std::uint16_t expressionIndex);
    void createPhaseNode(std::uint16_t expressionIndex, const RigDefinitionReader* reader);
    void fillDependents();
    void fillPSDLayers(const RigDefinitionReader* reader);
    Vector<std::uint16_t> generateCalculationOrder(ConstArrayView<Node> nodes) const;
    bool checkDependents(std::uint16_t nodeIndex, UnorderedSet<std::uint16_t>& currentlyProcessingNodes) const;
    bool checkForCircularDependencies() const;

private:
    MemoryResource* memRes;
    Vector<Node> forwardTree;
    Vector<std::uint16_t> forwardOrder;
    Vector<Node> reverseTree;
    Vector<std::uint16_t> reverseOrder;
    Vector<std::uint16_t> psdLayers;
    Vector<std::uint16_t> dirtyExpressions;
    Vector<ExpressionDirtiness> dirtyExpressionFlags;
};

}  // namespace dnac2
