// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

void UMeshPartitionModelingSettings::SetHighlightEditingRegion(const bool bInHighlightEditingRegion)
{
	if (bHighlightEditingRegion == bInHighlightEditingRegion)
	{
		return;
	}

	bHighlightEditingRegion = bInHighlightEditingRegion;
	SaveConfig();
	HighlightEditingRegionChangedEvent.Broadcast(bHighlightEditingRegion);
}

void UMeshPartitionModelingSettings::SetSolidSelectionVolume(const bool bInSolidSelectionVolume)
{
	if (bSolidSelectionVolume == bInSolidSelectionVolume)
	{
		return;
	}

	bSolidSelectionVolume = bInSolidSelectionVolume;
	SaveConfig();
}

} // namespace UE::MeshPartition
