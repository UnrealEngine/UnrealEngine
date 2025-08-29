// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InterchangePipelineBase.h"

#include "Dom/JsonObject.h"

#include "MegaPlantImportPipeline.generated.h"

class UInterchangeTextureFactoryNode;
class UInterchangeMaterialInstanceFactoryNode;
class UInterchangeStaticMeshFactoryNode;

UCLASS(BlueprintType)
class UMegaPlantImportPipeline : public UInterchangePipelineBase
{
	GENERATED_BODY()

public:
	UMegaPlantImportPipeline();

protected:
	virtual void ExecutePipeline(
		UInterchangeBaseNodeContainer* NodeContainer,
		const TArray<UInterchangeSourceData*>& SourceDatas,
		const FString& ContentBasePath
	) override;
	
	virtual bool CanExecuteOnAnyThread(EInterchangePipelineTask PipelineTask) override { return true; }

private:
	bool LoadGltfSource(const FString& SourceFile);

	const TSharedPtr<FJsonObject>* GetMaterialAtIndex(uint32 Index) const;

	TObjectPtr<UInterchangeTextureFactoryNode> FindTextureFactoryNodeByName(const FString& DisplayName) const;
	TObjectPtr<UInterchangeMaterialInstanceFactoryNode> FindMaterialInstanceFactoryNodeByName(const FString& DisplayName) const;

	template <class NodeType>
	TArray<TObjectPtr<NodeType>> GetNodesOfType()
	{
		TArray<TObjectPtr<NodeType>> Nodes;
		BaseNodeContainer->IterateNodesOfType<NodeType>(
			[&Nodes](const FString& Uid, NodeType* Node)
			{
				Nodes.Add(Node);
			}
		);
		return Nodes;
	}

	template <class NodeType>
	NodeType* FindNodeOfTypeByName(const FString& DisplayName)
	{
		NodeType* FoundNode = nullptr;
		BaseNodeContainer->IterateNodesOfType<NodeType>(
			[&](const FString& Uid, NodeType* Node)
			{
				if (FoundNode)
					return;
				if (Node->GetDisplayLabel() == DisplayName)
					FoundNode = Node;
			}
		);
		return FoundNode;
	}

private:
	UPROPERTY()
	TObjectPtr<UInterchangeBaseNodeContainer> BaseNodeContainer = nullptr;

	TSharedPtr<FJsonObject> GltfJson = nullptr;

	TArray<TObjectPtr<UInterchangeTextureFactoryNode>> TextureFactoryNodes;
	TArray<TObjectPtr<UInterchangeMaterialInstanceFactoryNode>> MaterialInstanceFactoryNodes;
	TArray<TObjectPtr<UInterchangeStaticMeshFactoryNode>> StaticMeshFactoryNodes;
};
