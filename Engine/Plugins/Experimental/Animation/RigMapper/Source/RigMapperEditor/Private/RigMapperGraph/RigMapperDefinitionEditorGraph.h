// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EdGraph/EdGraph.h"
#include "RigMapperDefinitionEditorGraph.generated.h"

#define UE_API RIGMAPPEREDITOR_API

enum class ERigMapperFeatureType : uint8;
class URigMapperDefinitionEditorGraphNode;
class URigMapperDefinition;

/**
 * 
 */
UCLASS(MinimalAPI)
class URigMapperDefinitionEditorGraph : public UEdGraph
{
	GENERATED_UCLASS_BODY()

public:
	UE_API void Initialize(URigMapperDefinition* InDefinition);
	
	UE_API void RebuildGraph();
	UE_API void ConstructNodes();
	UE_API void RemoveAllNodes();
	void RequestRefreshLayout(bool bInRefreshLayout) { bRefreshLayout = bInRefreshLayout; }
	bool NeedsRefreshLayout() const { return bRefreshLayout; }
	UE_API void LayoutNodes() const;
	
	URigMapperDefinition* GetDefinition() const { return WeakDefinition.Get(); };

	UE_API URigMapperDefinitionEditorGraphNode* CreateGraphNode(const ERigMapperFeatureType InNodeType, UEdGraphPin* InFromPin, const FVector2f& InLocation, bool bSelectNewNode = true);
	UE_API TArray<URigMapperDefinitionEditorGraphNode*> GetNodesByName(const TArray<FString>& Inputs, const TArray<FString>& Features, const TArray<FString>& Outputs, const TArray<FString>& NullOutputs) const;
	/** Retrieves first feature node that matches the InNodeName (assumes node names are unique and includes input nodes) */
	UE_API URigMapperDefinitionEditorGraphNode* FindFeatureNodeByName(const FString& InNodeName);
	/** Retrieves first output node that matches the InNodeName (assumes output node names are unique and includes nulloutput nodes) */
	UE_API URigMapperDefinitionEditorGraphNode* FindOutputNodeByName(const FString& InNodeName);
	/** Updates the key in the node map when the node is renamed (assumes new name is unique) */
	UE_API bool UpdateNodeNameInMap(const FString& InOldName, const FString& InNewName, const ERigMapperFeatureType InNodeType);
	/** Removes node from the map when deleted */
	UE_API bool RemoveNodeFromMap(const FString& InNodeName, const ERigMapperFeatureType InNodeType);

private:
	UE_API URigMapperDefinitionEditorGraphNode* ConstructGraphNode(const FString& NodeName, const ERigMapperFeatureType NodeType);
	UE_API URigMapperDefinitionEditorGraphNode* ConstructGraphNodesRec(URigMapperDefinition* Definition, const FString& InNodeName, bool bIsOutputNode);
	UE_API URigMapperDefinitionEditorGraphNode* ConstructOutputNode(URigMapperDefinition* Definition, const FString& NodeName);
	UE_API URigMapperDefinitionEditorGraphNode* ConstructFeatureNode(URigMapperDefinition* Definition, const FString& NodeName);
	static UE_API void LinkGraphNodes(URigMapperDefinitionEditorGraphNode* InNode, URigMapperDefinitionEditorGraphNode* OutNode);
	UE_API void LayoutNodeRec(URigMapperDefinitionEditorGraphNode* InNode, double InputsWidth, double PosY, TArray<URigMapperDefinitionEditorGraphNode*>& LayedOutNodes) const;
	
	void AddNodeToMap(const ERigMapperFeatureType NodeType, const FString& NodeName, URigMapperDefinitionEditorGraphNode* Node);

private:
	TWeakObjectPtr<URigMapperDefinition> WeakDefinition;
	TMap<FString, URigMapperDefinitionEditorGraphNode*> InputNodes;
	TMap<FString, URigMapperDefinitionEditorGraphNode*> FeatureNodes;
	TMap<FString, URigMapperDefinitionEditorGraphNode*> OutputNodes;
	TMap<FString, URigMapperDefinitionEditorGraphNode*> NullOutputNodes;

	bool bRefreshLayout = false;
};

#undef UE_API
