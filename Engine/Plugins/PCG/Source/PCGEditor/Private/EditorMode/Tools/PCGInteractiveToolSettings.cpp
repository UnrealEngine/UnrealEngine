// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorMode/Tools/PCGInteractiveToolSettings.h"

#include "PCGEditorModule.h"
#include "PCGEditorSettings.h"
#include "EditorMode/PCGEdModeHelpers.h"
#include "EditorMode/PCGEdModeSettings.h"
#include "EditorMode/Tools/PCGInteractiveTool.h"
#include "Helpers/PCGHelpers.h"
#include "Logging/StructuredLog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGInteractiveToolSettings)

UPCGInteractiveToolSettings::UPCGInteractiveToolSettings()
	: NewActorName(GetDefault<UPCGEditorModeSettings>()->DefaultNewActorName)
	, NewPCGComponentName(GetDefault<UPCGEditorModeSettings>()->DefaultNewPCGComponentName) {}

void UPCGInteractiveToolSettings::TryLoadDefaultGraph()
{
	check(!HasAnyFlags(RF_ClassDefaultObject));
	TargetGraph = CastChecked<UPCGGraphInterface>(GetDefaultGraph().TryLoad(), ECastCheckedType::NullAllowed);
}

FSoftObjectPath UPCGInteractiveToolSettings::GetDefaultGraph() const
{
	const FPCGPerInteractiveToolSettingSettings* Settings = GetDefault<UPCGEditorModeSettings>()->InteractiveToolSettings.FindByPredicate([this](const FPCGPerInteractiveToolSettingSettings& SettingsCandidate)
		{
			return SettingsCandidate.SettingsClass == this->GetClass();
		});

	if(Settings != nullptr)
	{
		if(Settings->DefaultGraph.ToSoftObjectPath().IsAsset())
		{
			return Settings->DefaultGraph.ToSoftObjectPath();
		}
	
		UE_LOGFMT(LogPCGEditor, Warning, "Could not get default graph for settings class {0} in tool {1}", this->GetClass()->GetDisplayNameText().ToString(), GetTypedOuter<UPCGInteractiveTool>()->GetClass()->GetDisplayNameText().ToString());
		return FSoftObjectPath();
	}

	UE_LOGFMT(LogPCGEditor, Warning, "Could not find tool settings for settings class {0} in tool {1}. Please add them in the PCG Editor Settings.", this->GetClass()->GetDisplayNameText().ToString(), GetTypedOuter<UPCGInteractiveTool>()->GetClass()->GetDisplayNameText().ToString());
	return FSoftObjectPath();
}

bool UPCGInteractiveToolSettings::GraphAssetFilter(const FAssetData& AssetData) const
{
	// This can be checked by subclasses by either finding a tag or more specifically checking for values.
	if (AssetData.FindTag(GET_MEMBER_NAME_CHECKED(UPCGGraph, CompatibleToolTags)))
	{
		FString ToolTagsString;
		TArray<FString> Tags;
		if (AssetData.GetTagValue<FString>(GET_MEMBER_NAME_CHECKED(UPCGGraph, CompatibleToolTags), ToolTagsString))
		{
			Tags = PCGHelpers::GetStringArrayFromCommaSeparatedList(ToolTagsString);
		}

		return !Tags.FindByPredicate([ToolTag = GetToolTag().ToString()](const FString& InTag) { return InTag.Equals(ToolTag, ESearchCase::IgnoreCase); });
	}

	// True == filter the asset
	return true;
}

