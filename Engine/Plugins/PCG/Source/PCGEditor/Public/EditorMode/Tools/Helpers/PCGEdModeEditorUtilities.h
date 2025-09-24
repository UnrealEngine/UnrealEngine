// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Data/PCGToolData.h"

#include "AssetRegistry/AssetData.h"
#include "Templates/SharedPointer.h"

class FUICommandInfo;
class FBindingContext;
 
namespace UE::PCG::EditorMode::Utility
{
	struct FPCGGraphToolEditorData
	{
		FAssetData AssetData;
		FPCGGraphToolData GraphToolData;
	};
	
	TArray<FPCGGraphToolEditorData> GetGraphToolsWithToolTag(FName ToolTag);
	bool DoesPCGGraphHaveToolTag(FName ToolTag, const FAssetData& AssetData);
	TArray<TSharedPtr<FUICommandInfo>> GetOrCreateUICommandsWithToolTag(TSharedRef<FBindingContext> BindingContext, FName ToolTag);
}
