// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionWPActorPropertiesTransformer.h"

#include "MeshPartitionDependencyInterface.h"
#include "MeshPartitionEditorModule.h"
#include "WorldPartition/DataLayer/DataLayerAsset.h"
#include "WorldPartition/DataLayer/DataLayerManager.h"
#include "WorldPartition/DataLayer/DataLayerInstance.h"
#include "WorldPartition/HLOD/HLODLayer.h"
#include "WorldPartition/DataLayer/ExternalDataLayerHelper.h"

namespace UE::MeshPartition
{

namespace MeshPartitionWPActorPropertiesTransformerLocals
{
} // namespace MeshPartitionWPActorPropertiesTransformerLocals

bool FWPActorPropertiesTransformer::Prepare(TNotNull<AActor*> InSection) const
{
	InSection->SetIsSpatiallyLoaded(bIsSpatiallyLoaded);
	InSection->SetRuntimeGrid(RuntimeGrid);

	UDataLayerManager* DataLayerManager = UDataLayerManager::GetDataLayerManager<AActor>(InSection);

	if (DataLayerManager != nullptr)
	{
		for (const TSoftObjectPtr<UDataLayerAsset>& DataLayerAsset : DataLayerAssets)
		{
			if (DataLayerAsset.IsNull())
			{
				continue;
			}

			DataLayerAsset.LoadSynchronous();

			const UDataLayerInstance* DataLayerInstance = DataLayerManager->GetDataLayerInstanceFromAsset(DataLayerAsset.Get());

			if (DataLayerInstance == nullptr)
			{
				UE_LOGF(LogMegaMeshEditor, Warning, "Cannot retrieve UDataLayerInstance from data layer asset %ls.", *DataLayerAsset.ToString());
				continue;
			}

			if (const UExternalDataLayerInstance* ExternalDataLayer = Cast<UExternalDataLayerInstance>(DataLayerInstance))
			{
				FText FailureReason;
				FExternalDataLayerHelper::MoveActorsToExternalDataLayer( { InSection }, { ExternalDataLayer, true }, &FailureReason);
				if (!FailureReason.IsEmpty())
				{
					UE_LOGF(LogMegaMeshEditor, Warning, "Failed to move to external data layer: %ls", *FailureReason.ToString());
				}
			}
			else
			{
				DataLayerInstance->AddActor(InSection);
			}
		}
	}

	if (!HLODLayer.IsNull())
	{
		HLODLayer.LoadSynchronous();
	}

	InSection->SetHLODLayer(HLODLayer.Get());

	InSection->bEnableAutoLODGeneration = bIncludeActorInHLOD;
	
	return true;
}

void FWPActorPropertiesTransformer::GatherDependencies(MeshPartition::IDependencyInterface& InDependencies) const
{
	InDependencies += RuntimeGrid;
	InDependencies += bIsSpatiallyLoaded;

	for (const TSoftObjectPtr<UDataLayerAsset>& DataLayerAsset : DataLayerAssets)
	{
		if (DataLayerAsset.IsNull())
		{
			continue;
		}

		InDependencies += DataLayerAsset.GetLongPackageName();
	}
	
	if (!HLODLayer.IsNull())
	{
		InDependencies += HLODLayer.GetLongPackageName();
	}

	InDependencies += bIncludeActorInHLOD;
}

} // namespace UE::MeshPartition
