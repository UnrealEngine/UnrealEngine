// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PipelineStackToPresetCommandlet.h"

#include "InterchangeImportPresetCustomizations.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "Misc/Parse.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PipelineStackToPresetCommandlet)

UPipelineStackToPresetCommandlet::UPipelineStackToPresetCommandlet()
{
	IsClient = false;
	IsEditor = true;
	IsServer = false;
	LogToConsole = true;

	HelpDescription = TEXT("Converts the pipeline stacks of the Interchange project settings into import preset assets, and writes the sorted object paths of the presets to [ProjectDir]/Config/InterchangeProjectSettings.ini as +PresetAssets entries.");
	HelpUsage = TEXT("-run=PipelineStackToPreset [-OverrideEnginePresets]");
	HelpParamNames.Add(TEXT("OverrideEnginePresets"));
	HelpParamDescriptions.Add(TEXT("Allow the presets that live in the Engine's plugins to be created or overwritten. Same as setting Interchange.PresetAsset.ConvertOverrideEnginePresets to true. By default, such presets are created in /Game/PresetsFromPipelineStacks."));
}

int32 UPipelineStackToPresetCommandlet::Main(const FString& Params)
{
	// The pipeline assets and the presets already in the project must be known before converting
	IAssetRegistry::GetChecked().SearchAllAssets(true);

	const bool bOverrideEnginePresets = FParse::Param(*Params, TEXT("OverrideEnginePresets"));
	return UE::Interchange::PresetAsset::ConvertProjectStacksToPresets(bOverrideEnginePresets) ? 0 : 1;
}
