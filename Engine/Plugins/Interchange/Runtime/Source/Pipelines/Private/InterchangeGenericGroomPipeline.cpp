// Copyright Epic Games, Inc. All Rights Reserved.

#include "InterchangeGenericGroomPipeline.h"

#include "GroomAsset.h"
#include "InterchangeGroomNode.h"
#include "InterchangeGroomFactoryNode.h"
#include "InterchangePipelineHelper.h"
#include "Nodes/InterchangeFactoryBaseNode.h"
#include "Nodes/InterchangeSourceNode.h"
#include "Nodes/InterchangeUserDefinedAttribute.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InterchangeGenericGroomPipeline)

FString UInterchangeGenericGroomPipeline::GetPipelineCategory(UClass* AssetClass)
{
	return TEXT("Grooms");
}

void UInterchangeGenericGroomPipeline::ExecutePipeline(UInterchangeBaseNodeContainer* InBaseNodeContainer, const TArray<UInterchangeSourceData*>& SourceDatas, const FString& ContentBasePath)
{
	if (!bEnableGroomTypesImport)
	{
		return;
	}

	if (!InBaseNodeContainer)
	{
		return;
	}

	// Find all the translated groom nodes we need for this pipeline
	TArray<UInterchangeGroomNode*> GroomNodes;
	if (bImportGrooms)
	{
		InBaseNodeContainer->IterateNodes(
			[&GroomNodes](const FString& NodeUid, UInterchangeBaseNode* Node)
			{
				if (UInterchangeGroomNode* GroomNode = Cast<UInterchangeGroomNode>(Node))
				{
					GroomNodes.Add(GroomNode);
				}
			}
		);

		// Create groom factory nodes
		for (const UInterchangeGroomNode* GroomNode : GroomNodes)
		{
			const FString FactoryNodeUid = UInterchangeFactoryBaseNode::BuildFactoryNodeUid(GroomNode->GetUniqueID());

			UInterchangeGroomFactoryNode* GroomFactoryNode = NewObject<UInterchangeGroomFactoryNode>(InBaseNodeContainer);
			InBaseNodeContainer->SetupNode(GroomFactoryNode, FactoryNodeUid, GroomNode->GetDisplayLabel(), EInterchangeNodeContainerType::FactoryData);

			UInterchangeSourceNode* SourceNode = UInterchangeSourceNode::FindOrCreateUniqueInstance(InBaseNodeContainer);
			UE::Interchange::PipelineHelper::FillSubPathFromSourceNode(GroomFactoryNode, SourceNode);

			const bool bAddSourceNodeName = false;
			UInterchangeUserDefinedAttributesAPI::DuplicateAllUserDefinedAttribute(GroomNode, GroomFactoryNode, bAddSourceNodeName);

			GroomFactoryNode->AddTargetNodeUid(GroomNode->GetUniqueID());
			GroomNode->AddTargetNodeUid(GroomFactoryNode->GetUniqueID());
		}
	}
}

#if WITH_EDITOR

void UInterchangeGenericGroomPipeline::GetSupportAssetClasses(TArray<UClass*>& PipelineSupportAssetClasses) const
{
	PipelineSupportAssetClasses.Add(UGroomAsset::StaticClass());
}

#endif // WITH_EDITOR