// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Editor/PCGGraphToolData.h"
#include "AssetRegistry/AssetData.h"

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
