// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "NiagaraCommon.h"

template<typename GraphBridge>
class FNiagaraAttributeTrimmerHelper : public GraphBridge
{
	using typename GraphBridge::FGraph;
	using typename GraphBridge::FPin;
	using typename GraphBridge::FCustomHlslNode;
	using typename GraphBridge::FNode;
	using typename GraphBridge::FOutputNode;
	using typename GraphBridge::FInputNode;
	using typename GraphBridge::FFunctionCallNode;
	using typename GraphBridge::FParamMapGetNode;
	using typename GraphBridge::FParamMapSetNode;
	using typename GraphBridge::FInputPin;
	using typename GraphBridge::FOutputPin;
	using typename GraphBridge::FParamMapHistory;
	using typename GraphBridge::FCompilationCopy;
	using typename GraphBridge::FModuleScopedPin;

	using FDependencySet = TSet<FModuleScopedPin>;
	struct FCustomHlslNodeInfo
	{
		bool bHasImpureFunctionText = false;
	};

	using FCustomHlslNodeMap = TMap<const FCustomHlslNode*, FCustomHlslNodeInfo>;

	struct FDependencyChain
	{
		FDependencySet Pins;
		FCustomHlslNodeMap CustomNodes;
	};

	// the dependencies of an output pin of a function graph (and the input nodes of that graph they reach) depend only
	// on the pin and its module scope, so they are computed once and shared by every expression that reaches them
	struct FFunctionOutputDependencies
	{
		FDependencyChain Dependencies;
		TArray<const FInputNode*> InputNodes;
	};

	struct FTrimAttributeCache
	{
		FCustomHlslNodeMap CustomNodeCache;
		TMap<FModuleScopedPin, FFunctionOutputDependencies> FunctionOutputCache;
		TMap<const FCustomHlslNode*, TArray<FName>> CustomNodeReferencedVariables;
	};

	using FDependencyMap = TMap<FModuleScopedPin, FDependencyChain>;

	// Index over a parameter map history.  Each query returns the same result as a front to back search of the history.
	struct FParamMapLookup
	{
		explicit FParamMapLookup(const FParamMapHistory& InParamMap);

		// finds the first read history entry (in variable order) recorded for ReadPin
		const typename FParamMapHistory::FReadHistory* FindReadHistory(const FModuleScopedPin& ReadPin, int32* OutVariableIndex) const;
		int32 FindVariableByName(FName VariableName) const;
		int32 FindAliasedVariableByName(FName VariableName) const;
		int32 FindNodeVisitation(const FNode* Node) const;

		const FParamMapHistory& ParamMap;

	private:
		// variable index and read history index of the first read entry for each pin
		TMap<FModuleScopedPin, TPair<int32, int32>> ReadEntries;
		TMap<FName, int32> VariableIndices;
		TMap<FName, int32> AliasedVariableIndices;
		TMap<const FNode*, int32> NodeVisitationIndices;
	};

	class FFunctionInputResolver;
	class FImpureFunctionParser;
	class FExpressionBuilder;

	// For a specific read of a variable finds the corresponding PreviousWritePin if one exists (only considers actual writes
	// rather than default pins on a MapGet)
	static FModuleScopedPin FindWriteForRead(const FParamMapLookup& Lookup, const FModuleScopedPin& ReadPin, int32* OutVariableIndex);
	static int32 FindDefaultBinding(const FParamMapLookup& Lookup, int32 VariableIndex, const FModuleScopedPin& ReadPin);

	// for a specific read of a variable finds the actual name of the attribute being read
	static FName FindAttributeForRead(const FParamMapLookup& Lookup, const FModuleScopedPin& ReadPin);

	// for a given pin search through the variables of the parameter map and try to resolve any potential ambiguity with module namespaces
	static FName FindParameterMapVariable(const FParamMapLookup& Lookup, const FModuleScopedPin& Pin);

	// given the set of expressions (as defined in FindDependencies above) we resolve the named attribute aggregating the dependent reads and custom nodes
	static void ResolveDependencyChain(const FParamMapLookup& Lookup, const FDependencyMap& DependencyData, const FName& AttributeName, FDependencyChain& ResolvedDependencies);

	static void BuildCustomHlslNodeInfo(FTrimAttributeCache& Cache, const FCustomHlslNode* CustomNode, FCustomHlslNodeInfo& NodeInfo);

	// returns the names in VariableNames that are referenced by the code of CustomNode; scans each node only once
	static const TArray<FName>& FindCustomHlslReferencedVariables(FTrimAttributeCache& Cache, const FCustomHlslNode* CustomNode, TConstArrayView<FName> VariableNames);

public:
	static void TrimAttributes_Safe(TConstArrayView<const FParamMapHistory*> LocalParamHistories, TSet<FName>& AttributesToPreserve, TArray<FNiagaraVariable>& Attributes);
	static void TrimAttributes_Aggressive(const FCompilationCopy* CompileDuplicateData, TConstArrayView<const FParamMapHistory*> LocalParamHistories, TSet<FName>& AttributesToPreserve, TArray<FNiagaraVariable>& Attributes);
};


