// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"

#include "MeshPartitionModelingSettings.generated.h"

#define UE_API MESHPARTITIONMODELINGTOOLSET_API

namespace UE::MeshPartition
{

/**
* Per-user settings for the MeshPartition modeling tools. Changes are broadcast so active tool targets can react immediately.
*/
UCLASS(MinimalAPI, config = EditorPerProjectUserSettings)
class UMeshPartitionModelingSettings : public UObject
{
	GENERATED_BODY()

public:
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnShowEditingRegionOnlyChanged, bool /*bNewValue*/);
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnHighlightEditingRegionChanged, bool /*bNewValue*/);

	static UE_API UMeshPartitionModelingSettings* Get();

	bool GetShowEditingRegionOnly() const
	{
		return bShowEditingRegionOnly;
	}

	UE_API void SetShowEditingRegionOnly(const bool bInShowEditingRegionOnly);

	FOnShowEditingRegionOnlyChanged& OnShowEditingRegionOnlyChanged()
	{
		return ShowEditingRegionOnlyChangedEvent;
	}

	bool GetHighlightEditingRegion() const
	{
		return bHighlightEditingRegion;
	}

	UE_API void SetHighlightEditingRegion(const bool bInHighlightEditingRegion);

	FOnHighlightEditingRegionChanged& OnHighlightEditingRegionChanged()
	{
		return HighlightEditingRegionChangedEvent;
	}

	// Not broadcast: the Select Modifiers tool reads it every frame it draws its selection volume.
	bool GetSolidSelectionVolume() const
	{
		return bSolidSelectionVolume;
	}

	UE_API void SetSolidSelectionVolume(const bool bInSolidSelectionVolume);

private:
	// While a tool is editing a modifier, hide the rest of the partition's preview geometry so it's not in the way.
	UPROPERTY(config)
	bool bShowEditingRegionOnly = false;

	// While a tool is editing a modifier, gray out everything but the tool's preview of the edited mesh.
	UPROPERTY(config)
	bool bHighlightEditingRegion = true;

	// Draw the Select Modifiers tool's selection volume as a solid, material-shaded shape; else as a wireframe.
	UPROPERTY(config)
	bool bSolidSelectionVolume = false;

	FOnShowEditingRegionOnlyChanged ShowEditingRegionOnlyChangedEvent;
	FOnHighlightEditingRegionChanged HighlightEditingRegionChangedEvent;
};

} // namespace UE::MeshPartition

#undef UE_API
