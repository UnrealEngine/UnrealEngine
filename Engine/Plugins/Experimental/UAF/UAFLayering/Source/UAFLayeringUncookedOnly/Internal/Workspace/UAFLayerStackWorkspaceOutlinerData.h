// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once


#include "AnimNextAssetWorkspaceAssetUserData.h"
#include "UAFLayerStackWorkspaceOutlinerData.generated.h"

USTRUCT()
struct FUAFLayerStackWorkspaceOutlinerData : public FAnimNextRigVMAssetOutlinerData
{
	GENERATED_BODY()
	
	FUAFLayerStackWorkspaceOutlinerData() = default;
};

USTRUCT()
struct FUAFLayerStackLayerOutlinerData : public FWorkspaceOutlinerItemData
{
	GENERATED_BODY()
	
	FUAFLayerStackLayerOutlinerData() = default;

	UPROPERTY()
	FName LayerName = NAME_None;

	// Position of the layer in the layer stack, so the outliner can list layers in stack order instead of alphabetically
	UPROPERTY()
	int32 LayerIndex = 0;
};
