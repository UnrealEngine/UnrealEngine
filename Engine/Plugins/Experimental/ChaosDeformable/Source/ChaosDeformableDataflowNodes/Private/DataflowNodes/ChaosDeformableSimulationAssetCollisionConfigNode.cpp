// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataflowNodes/ChaosDeformableSimulationAssetCollisionConfigNode.h"
#include "Dataflow/DataflowInputOutput.h"
#include "Dataflow/DataflowNodeParameters.h"
#include "Chaos/CollectionPropertyFacade.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosDeformableSimulationAssetCollisionConfigNode)

#define LOCTEXT_NAMESPACE "ChaosDeformableSimulationAssetCollisionConfigNode"

FChaosDeformableSimulationAssetCollisionConfigNode::FChaosDeformableSimulationAssetCollisionConfigNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FChaosDeformableSimulationBaseConfigNode(InParam, InGuid)
{
	RegisterCollectionsConnections();
}

void FChaosDeformableSimulationAssetCollisionConfigNode::AddLODInvariantProperties(FPropertyHelper& PropertyHelper) const
{
	PropertyHelper.SetPropertyBool("UseAssetCollisions", bUseAssetCollisions);
	PropertyHelper.SetProperty("AssetCollisionStiffness", AssetCollisionStiffness);
	PropertyHelper.SetProperty("AssetCollisionSearchRadius", AssetCollisionSearchRadius);
	PropertyHelper.SetProperty("AssetCollisionRepulsionRadius", AssetCollisionRepulsionRadius);
}

void FChaosDeformableSimulationAssetCollisionConfigNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	FChaosDeformableSimulationBaseConfigNode::Evaluate(Context, Out);

	// Radii that silently disable contacts
	if (bUseAssetCollisions)
	{
		if (AssetCollisionSearchRadius <= 0.f)
		{
			Context.Warning(LOCTEXT("ZeroSearchRadius", "Asset Collision Search Radius is 0: no contacts between assets are detected."), this, Out);
		}
		else if (AssetCollisionRepulsionRadius <= 0.f)
		{
			Context.Warning(LOCTEXT("ZeroRepulsionRadius", "Asset Collision Repulsion Radius is 0: contacts are detected but no repulsion is applied."), this, Out);
		}
		else if (AssetCollisionRepulsionRadius > AssetCollisionSearchRadius)
		{
			Context.Warning(FText::Format(LOCTEXT("RepulsionAboveSearchRadius", "Asset Collision Repulsion Radius ({0}) is larger than the Search Radius ({1}): repulsion is limited to the search radius."),
				FText::AsNumber(AssetCollisionRepulsionRadius), FText::AsNumber(AssetCollisionSearchRadius)), this, Out);
		}
	}
}

#undef LOCTEXT_NAMESPACE