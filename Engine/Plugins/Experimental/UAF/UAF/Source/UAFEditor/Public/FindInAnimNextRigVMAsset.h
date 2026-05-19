// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "FindInGraph.h"

class FAssetEditorToolkit;
class URigVMFunctionReferenceNode;
class SSearchBox;

namespace UE::UAF::Editor
{

/** Item that matched the search results */
class FFindInAnimNextRigVMAssetResult : public FFindInGraphResult
{
public:

	FFindInAnimNextRigVMAssetResult(const FFindInGraphResult::FCreateParams& InCreateParams);

	//~ Begin FFindInGraphResult Interface
	virtual void JumpToNode(TWeakPtr<FAssetEditorToolkit> AssetEditorToolkit, const UEdGraphNode* InNode) const override;
	//~ End FFindInGraphResult Interface
};


/** Group row (asset / graph) emitted in the search tree to indicate which asset and graph a hit belongs to. */
class FFindInAnimNextRigVMAssetGroupResult : public FFindInGraphGroupResult
{
public:

	FFindInAnimNextRigVMAssetGroupResult(const FFindInGraphResult::FCreateParams& InBaseParams, const FFindInGraphGroupResult::FGroupCreateParams& InGroupParams);

	//~ Begin FFindInGraphGroupResult Interface
	virtual void SelectGroup(TWeakPtr<FAssetEditorToolkit> AssetEditorToolkit) override;
	//~ End FFindInGraphGroupResult Interface
};


/** Widget for searching for items that are part of a AnimNextRigVMAsset Graph */
class SFindInAnimNextRigVMAsset : public SFindInGraph
{

protected:

	//~ Begin SFindInGraph Interface
	virtual TSharedPtr<FFindInGraphResult> MakeSearchResult(const FFindInGraphResult::FCreateParams& InParams) override;
	virtual TSharedPtr<FFindInGraphGroupResult> MakeGroupSearchResult(const FFindInGraphResult::FCreateParams& InBaseParams, const FFindInGraphGroupResult::FGroupCreateParams& InGroupParams) override;
	virtual void GetGroupHierarchyForGraph(const UEdGraph* Graph, TArray<FFindInGraphGroupResult::FGroupCreateParams>& OutGroups) const override;
	virtual void MatchTokens(const TArray<FString>& Tokens) override;
	virtual bool MatchTokensInNode(const UEdGraphNode* Node, const TArray<FString>& Tokens) override;
	//~ End SFindInGraph Interface

protected:

	/** Function Node that may be relevant in the middle of a search */
	const URigVMFunctionReferenceNode* CurrentFunctionReferenceNode = nullptr;
};

} // namespace UE::UAF::Editor