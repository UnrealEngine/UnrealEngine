// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorMode/Tools/Helpers/PCGEdModeEditorUtilities.h"

#include "PCGGraph.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "GameFramework/Actor.h"
#include "Misc/OutputDeviceNull.h"
#include "HAL/IConsoleManager.h"
#include "Framework/Commands/InputBindingManager.h"


static TAutoConsoleVariable<bool> CVarClearToolAssetCache(
	TEXT("pcg.debug.tools.cleartoolassetscache"),
	true,                                
	TEXT("Enable to always regather the tool commands for the PCG Mode."),
	ECVF_Default
);

TArray<UE::PCG::EditorMode::Utility::FPCGGraphToolEditorData> UE::PCG::EditorMode::Utility::GetGraphToolsWithToolTag(FName ToolTag)
{
	TArray<UE::PCG::EditorMode::Utility::FPCGGraphToolEditorData> Result;
	
	TArray<TSharedPtr<FUICommandInfo>> GraphAssetCommands;
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::Get().LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");

	FARFilter Filter;
	Filter.ClassPaths.Add(UPCGGraph::StaticClass()->GetClassPathName());
	Filter.TagsAndValues.Add(GET_MEMBER_NAME_CHECKED(UPCGGraph, ToolData));

	TArray<FAssetData> GraphAssets;
	AssetRegistryModule.Get().GetAssets(Filter, GraphAssets);

	for(auto It = GraphAssets.CreateIterator(); It; ++It)
	{
		FPCGGraphToolData ToolData;

		FString ToolDataText;
		if(It->GetTagValue(GET_MEMBER_NAME_CHECKED(UPCGGraph, ToolData), ToolDataText))
		{
			FOutputDeviceNull NullOut;
			StaticStruct<FPCGGraphToolData>()->ImportText(*ToolDataText, &ToolData, nullptr, PPF_None, &NullOut,
				FPCGGraphToolData::StaticStruct()->GetName(), true);

			if(ToolData.CompatibleToolTags.Contains(ToolTag))
			{
				FPCGGraphToolEditorData GraphToolEditorData;
				GraphToolEditorData.AssetData = (*It);
				GraphToolEditorData.GraphToolData = ToolData;
				Result.Add(GraphToolEditorData);
			}
		}
	}

	return Result;
}

bool UE::PCG::EditorMode::Utility::DoesPCGGraphHaveToolTag(FName ToolTag, const FAssetData& AssetData)
{
	if (AssetData.GetClass()->IsChildOf(UPCGGraph::StaticClass()))
	{
		FPCGGraphToolData ToolData;
		FString ToolDataText;
		if (AssetData.GetTagValue(GET_MEMBER_NAME_CHECKED(UPCGGraph, ToolData), ToolDataText))
		{
			FOutputDeviceNull NullOut;
			StaticStruct<FPCGGraphToolData>()->ImportText(*ToolDataText, &ToolData, nullptr, PPF_None, &NullOut,
				FPCGGraphToolData::StaticStruct()->GetName(), true);

			if (ToolData.CompatibleToolTags.Contains(ToolTag))
			{
				return true;
			}
		}
	}

	return false;
}

bool UE::PCG::EditorMode::Utility::DoesPCGGraphInterfaceHaveToolTag(FName ToolTag, const FAssetData& AssetData)
{	
	if (!AssetData.IsValid() || !AssetData.GetClass()->IsChildOf(UPCGGraphInterface::StaticClass()))
	{
		return false;
	}
	
	if (AssetData.GetClass()->IsChildOf(UPCGGraph::StaticClass()))
	{
		return DoesPCGGraphHaveToolTag(ToolTag, AssetData);
	}
	else if (AssetData.GetClass()->IsChildOf(UPCGGraphInstance::StaticClass()))
	{
		FString PCGGraphText;
		if (AssetData.GetTagValue("Graph", PCGGraphText))
		{
			FSoftObjectPath PCGGraphPath(PCGGraphText);

			if(PCGGraphPath.IsAsset())
			{
				FAssetRegistryModule& AssetRegistryModule = FModuleManager::Get().LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
				FAssetData LinkedPCGGraphAssetData = AssetRegistryModule.Get().GetAssetByObjectPath(PCGGraphPath);

				if (LinkedPCGGraphAssetData.IsValid() && LinkedPCGGraphAssetData.GetClass()->IsChildOf(UPCGGraph::StaticClass()))
				{
					return DoesPCGGraphHaveToolTag(ToolTag, LinkedPCGGraphAssetData);
				}
			}
		}
	}

	return false;
}

bool UE::PCG::EditorMode::Utility::IsPCGGraphCompatibleWithActor(AActor* Actor, const FAssetData& AssetData)
{
	if (AssetData.GetClass()->IsChildOf(UPCGGraph::StaticClass()))
	{
		FPCGGraphToolData ToolData;
		FString ToolDataText;
		if (AssetData.GetTagValue(GET_MEMBER_NAME_CHECKED(UPCGGraph, ToolData), ToolDataText))
		{
			FOutputDeviceNull NullOut;
			StaticStruct<FPCGGraphToolData>()->ImportText(*ToolDataText, &ToolData, nullptr, PPF_None, &NullOut,
				FPCGGraphToolData::StaticStruct()->GetName(), true);

			return Actor->IsA(ToolData.InitialActorClassToSpawn);
		}
	}

	return false;
}

bool UE::PCG::EditorMode::Utility::IsPCGGraphInterfaceCompatibleWithActor(AActor* Actor, const FAssetData& AssetData)
{
	if (!ensure(Actor))
	{
		return false;
	}

	if (!AssetData.IsValid() || !AssetData.GetClass()->IsChildOf(UPCGGraphInterface::StaticClass()))
	{
		return false;
	}
	
	if (AssetData.GetClass()->IsChildOf(UPCGGraph::StaticClass()))
	{
		return IsPCGGraphCompatibleWithActor(Actor, AssetData);
	}
	else if (AssetData.GetClass()->IsChildOf(UPCGGraphInstance::StaticClass()))
    {
    	FString PCGGraphText;
    	if (AssetData.GetTagValue("Graph", PCGGraphText))
    	{
    		FSoftObjectPath PCGGraphPath(PCGGraphText);

    		if(PCGGraphPath.IsAsset())
    		{
    			FAssetRegistryModule& AssetRegistryModule = FModuleManager::Get().LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
    			FAssetData LinkedPCGGraphAssetData = AssetRegistryModule.Get().GetAssetByObjectPath(PCGGraphPath);

    			if (LinkedPCGGraphAssetData.IsValid() && LinkedPCGGraphAssetData.GetClass()->IsChildOf(UPCGGraph::StaticClass()))
    			{
    				return IsPCGGraphCompatibleWithActor(Actor, LinkedPCGGraphAssetData);
    			}
    		}
    	}
    }
	
	return false;
}

TArray<TSharedPtr<FUICommandInfo>> UE::PCG::EditorMode::Utility::GetOrCreateUICommandsWithToolTag(TSharedRef<FBindingContext> BindingContext, FName ToolTag)
{
	static TMap<FName, TOptional<TArray<TSharedPtr<FUICommandInfo>>>> CachedGraphAssetCommands;

	TOptional<TArray<TSharedPtr<FUICommandInfo>>>& CommandInfos = CachedGraphAssetCommands.FindOrAdd(ToolTag);
	if(CommandInfos.IsSet() && CVarClearToolAssetCache.GetValueOnGameThread())
	{
		for(TSharedPtr<FUICommandInfo> CommandInfo : CommandInfos.GetValue())
		{
			FInputBindingManager::Get().RemoveInputCommand(BindingContext, CommandInfo.ToSharedRef());
		}
		
		CommandInfos.Reset();
	}

	if(CommandInfos.IsSet() == false)
	{
		TArray<TSharedPtr<FUICommandInfo>> GraphAssetCommands;

		TArray<FPCGGraphToolEditorData> GraphToolEditorData = GetGraphToolsWithToolTag(ToolTag);

		for(const FPCGGraphToolEditorData& Data : GraphToolEditorData)
		{
			TSharedPtr<FUICommandInfo>& AssetCommandInfo = GraphAssetCommands.AddDefaulted_GetRef();
			FString ObjectPath = Data.AssetData.GetObjectPathString();

			FText DisplayName = Data.GraphToolData.DisplayName;
			if(DisplayName.IsEmpty())
			{
				DisplayName = FText::AsCultureInvariant(Data.AssetData.AssetName.ToString());
			}

			FName CommandName = FName(ObjectPath);
			FUICommandInfo::MakeCommandInfo(BindingContext,
				AssetCommandInfo,
				CommandName,
				DisplayName,
				FText::GetEmpty(),
				FSlateIcon(),
				EUserInterfaceActionType::ToggleButton,
				FInputChord());
		}

		CommandInfos = GraphAssetCommands;
	}

	return CommandInfos.Get({});
}
