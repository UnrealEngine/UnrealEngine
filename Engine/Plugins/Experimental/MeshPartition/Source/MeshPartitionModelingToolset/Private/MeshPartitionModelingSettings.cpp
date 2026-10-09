// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionModelingSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshPartitionModelingSettings)

namespace UE::MeshPartition
{

UMeshPartitionModelingSettings* UMeshPartitionModelingSettings::Get()
{
	return GetMutableDefault<UMeshPartitionModelingSettings>();
}

void UMeshPartitionModelingSettings::SetShowEditingRegionOnly(const bool bInShowEditingRegionOnly)
{
	if (bShowEditingRegionOnly == bInShowEditingRegionOnly)
	{
		return;
	}

	bShowEditingRegionOnly = bInShowEditingRegionOnly;
	SaveConfig();
	ShowEditingRegionOnlyChangedEvent.Broadcast(bShowEditingRegionOnly);
}

} // namespace UE::MeshPartition
