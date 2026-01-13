// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Workspace/UAFLayerStackWorkspaceAssetUserData.h"
#include "UAFLayerStack.h"

void UUAFLayerStackWorkspaceAssetUserData::GetRootAssetExport(FAssetRegistryTagsContext Context) const
{
	Super::GetRootAssetExport(Context);
}

void UUAFLayerStackWorkspaceAssetUserData::GetWorkspaceAssetExports(FAssetRegistryTagsContext Context) const
{
	Super::GetWorkspaceAssetExports(Context);
}
