// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/MetaHumanConformPreviewAppearance.h"
#include "StructUtils/StructView.h"

#include "MetaHumanTechEditInteractiveToolsLog.h"
#include "Tools/MetaHumanConformPreviewProperties.h"
#include "Tools/MetaHumanConformTargetScene.h"
#include "Tools/MaterialEditing/CharacterMaterialEditTool.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanConformPreviewAppearance)

void UMetaHumanConformPreviewAppearance::Initialize(UMetaHumanConformPreviewProperties* InProperties, UCharacterMaterialEditTool* InMaterialTool,
	FName InGrayAppearanceName, FSimpleDelegate InOnPropertiesChanged)
{
	Properties = InProperties;
	MaterialTool = InMaterialTool;
	GrayAppearanceName = InGrayAppearanceName;
	OnPropertiesChanged = MoveTemp(InOnPropertiesChanged);
	check(Properties.IsValid());
	Properties->bHasGrayAppearance = MaterialTool.IsValid() && MaterialTool->HasAppearance(GrayAppearanceName);
	Properties->bUseGrayMaterialOnMetaHuman &= Properties->bHasGrayAppearance;
	if (MaterialTool.IsValid())
	{
		AppearanceChangedHandle = MaterialTool->OnChanged.AddUObject(this, &ThisClass::HandlePreviewAppearanceChanged);
	}
	UpdateCharacterAppearance();
}

void UMetaHumanConformPreviewAppearance::Shutdown()
{
	if (MaterialTool.IsValid())
	{
		MaterialTool->OnChanged.Remove(AppearanceChangedHandle);
		if (MaterialTool->GetPreviewAppearance() == GrayAppearanceName)
		{
			MaterialTool->ClearPreviewAppearance();
		}
	}
	AppearanceChangedHandle.Reset();
	OnPropertiesChanged.Unbind();
	TargetScene.Reset();
	Properties.Reset();
	MaterialTool.Reset();
}

void UMetaHumanConformPreviewAppearance::SetTargetScene(UMetaHumanConformTargetScene* InScene)
{
	TargetScene = InScene;
	UpdateTargetAppearance();
}

bool UMetaHumanConformPreviewAppearance::HandlePropertyModified(FName PropertyName)
{
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UMetaHumanConformPreviewProperties, bUseGrayMaterialOnMetaHuman)
		|| PropertyName == GET_MEMBER_NAME_CHECKED(UMetaHumanConformPreviewProperties, MetaHumanMeshColor)
		|| PropertyName == GET_MEMBER_NAME_CHECKED(UMetaHumanConformPreviewProperties, MetaHumanOpacity))
	{
		UpdateCharacterAppearance();
		UpdateTargetAppearance();
		return true;
	}
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UMetaHumanConformPreviewProperties, bUsePreviewMaterial)
		|| PropertyName == GET_MEMBER_NAME_CHECKED(UMetaHumanConformPreviewProperties, TargetMeshColor)
		|| PropertyName == GET_MEMBER_NAME_CHECKED(UMetaHumanConformPreviewProperties, TargetMeshOpacity)
		|| PropertyName == GET_MEMBER_NAME_CHECKED(UMetaHumanConformPreviewProperties, Overlay))
	{
		UpdateTargetAppearance();
		return true;
	}
	return false;
}

void UMetaHumanConformPreviewAppearance::UpdateTargetAppearance()
{
	if (!TargetScene.IsValid() || !Properties.IsValid())
	{
		return;
	}

	// Clear any previous bias even when returning to source materials.
	float DepthOffset = 0.0f;
	if (Properties->bUsePreviewMaterial && Properties->bUseGrayMaterialOnMetaHuman)
	{
		constexpr float OverlayOffset = 100.0f;
		switch (Properties->Overlay)
		{
			case EMetaHumanConformTargetOverlay::OverlayTarget:
				DepthOffset = -OverlayOffset;
				break;
			case EMetaHumanConformTargetOverlay::OverlayCharacter:
				DepthOffset = OverlayOffset;
				break;
			default:
				break;
		}
	}
	TargetScene->SetMeshDepthOffset(DepthOffset);
	if (!Properties->bUsePreviewMaterial)
	{
		TargetScene->SetTargetMaterialsFromMeshes();
		return;
	}
	if (!TargetScene->SetTargetTranslucentMaterial())
	{
		TargetScene->SetMeshDepthOffset(0.0f);
		TargetScene->SetTargetMaterialsFromMeshes();
		UE_LOGF(LogMetaHumanTechEditInteractiveTools, Warning, "The conform target preview material could not be loaded; source materials remain in use");
		return;
	}
	TargetScene->SetMaterialOpacity(Properties->TargetMeshOpacity);
	TargetScene->SetMaterialColor(Properties->TargetMeshColor);
}

void UMetaHumanConformPreviewAppearance::UpdateCharacterAppearance()
{
	if (!MaterialTool.IsValid() || !Properties.IsValid())
	{
		return;
	}
	if (Properties->bUseGrayMaterialOnMetaHuman)
	{
		// Seed parameters before activating so observers see only the final material instances.
		MaterialTool->SetPreviewMaterialParameters(GrayAppearanceName, Properties->MetaHumanMeshColor, Properties->MetaHumanOpacity);
		if (MaterialTool->GetPreviewAppearance() != GrayAppearanceName && !MaterialTool->SetPreviewAppearance(GrayAppearanceName))
		{
			Properties->bUseGrayMaterialOnMetaHuman = false;
			OnPropertiesChanged.ExecuteIfBound();
		}
	}
	else if (MaterialTool->GetPreviewAppearance() == GrayAppearanceName)
	{
		MaterialTool->ClearPreviewAppearance();
	}
}

void UMetaHumanConformPreviewAppearance::HandlePreviewAppearanceChanged(FConstStructView Payload)
{
	if (Properties.IsValid() && MaterialTool.IsValid())
	{
		const bool bIsGray = MaterialTool->GetPreviewAppearance() == GrayAppearanceName;
		if (Properties->bUseGrayMaterialOnMetaHuman != bIsGray)
		{
			Properties->bUseGrayMaterialOnMetaHuman = bIsGray;
			OnPropertiesChanged.ExecuteIfBound();
			UpdateTargetAppearance();
		}
	}
}
