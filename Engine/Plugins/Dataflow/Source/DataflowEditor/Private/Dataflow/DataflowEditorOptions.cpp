// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Dataflow/DataflowEditorOptions.h"
#include "AssetViewerSettings.h"
#include "Dataflow/DataflowSkeletalMeshNodes.h"
#include "Editor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DataflowEditorOptions)

namespace UE::Dataflow::Private
{
	static FSkelDebugDrawConfig MakeSkelDebugDrawConfig(const FDataflowBoneDrawSettings& Settings)
	{
		FSkelDebugDrawConfig DrawConfig;
		DrawConfig.BoneDrawMode = static_cast<EBoneDrawMode::Type>(FMath::Min<uint32>(Settings.BoneDrawMode, EBoneDrawMode::NumDrawModes - 1));
		DrawConfig.BoneDrawSize = Settings.BoneDrawSize;
		DrawConfig.bUseMultiColorAsDefaultColor = Settings.bUseMultiColor;
		DrawConfig.DefaultBoneColor = Settings.DefaultBoneColor;
		DrawConfig.AffectedBoneColor = Settings.AffectedBoneColor;
		DrawConfig.SelectedBoneColor = Settings.SelectedBoneColor;
		DrawConfig.ParentOfSelectedBoneColor = Settings.ParentOfSelectedBoneColor;
		DrawConfig.bForceDraw = false;
		DrawConfig.bAddHitProxy = true;
		return DrawConfig;
	}
}

UDataflowEditorOptions::UDataflowEditorOptions(class FObjectInitializer const& ObjectInitializer)
	: BoneDrawConfig(MakeShared<FDataflowSharedBoneDrawConfig>(UE::Dataflow::Private::MakeSkelDebugDrawConfig(BoneDrawSettings)))
{
	// Construction
	ConstructionViewFOV = 75.0f;
	// The construction viewport often becomes overexposed in 2D with auto exposure turned on especially with the "Grey Wireframe" profile active, so we default to fixed
	bConstructionViewFixedExposure = true;
	ConstructionProfileName = UDefaultEditorProfiles::EditingProfileName.ToString();

	// Simulation
	SimulationViewFOV = 75.0f;
	bSimulationViewFixedExposure = false;
	SimulationProfileName = UDefaultEditorProfiles::GreyAmbientProfileName.ToString();
}

void UDataflowEditorOptions::SetBoneDrawSettings(const FDataflowBoneDrawSettings& InBoneDrawSettings, const bool bSaveConfig)
{
	BoneDrawSettings = InBoneDrawSettings;
	if (bSaveConfig)
	{
		SaveConfig();
	}
	ApplyBoneDrawSettings();
}

TSharedRef<const FDataflowSharedBoneDrawConfig> UDataflowEditorOptions::GetBoneDrawConfig() const
{
	// Also refreshed here since the config is loaded after the constructor
	BoneDrawConfig->Set(UE::Dataflow::Private::MakeSkelDebugDrawConfig(BoneDrawSettings));
	return BoneDrawConfig.ToSharedRef();
}

void UDataflowEditorOptions::ApplyBoneDrawSettings() const
{
	BoneDrawConfig->Set(UE::Dataflow::Private::MakeSkelDebugDrawConfig(BoneDrawSettings));
	if (GEditor)
	{
		GEditor->RedrawAllViewports();
	}
}

FName UDataflowEditorOptions::GetCategoryName() const
{
	return TEXT("Plugins");
}

#if WITH_EDITOR

FText UDataflowEditorOptions::GetSectionText() const
{
	return NSLOCTEXT("DataflowEditorPlugin", "DataflowEditorSettingsSection", "Dataflow Editor");
}

void UDataflowEditorOptions::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UDataflowEditorOptions, BoneDrawSettings))
	{
		ApplyBoneDrawSettings();
	}
}

#endif

void UDataflowEditorOptions::PostReloadConfig(FProperty* PropertyThatWasLoaded)
{
	Super::PostReloadConfig(PropertyThatWasLoaded);

	// Reset to Defaults and config reloads
	ApplyBoneDrawSettings();
}
