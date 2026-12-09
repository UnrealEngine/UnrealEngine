// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InteractiveTool.h"

#include "MetaHumanConformPreviewProperties.generated.h"

UENUM()
enum class EMetaHumanConformTargetOverlay : uint8
{
	NoOverlay UMETA(DisplayName = "No Overlay", ToolTip = "Show the target and character at their normal depth."),
	OverlayTarget UMETA(DisplayName = "Overlay Target", ToolTip = "Show the target in front of the character where they overlap."),
	OverlayCharacter UMETA(DisplayName = "Overlay Character", ToolTip = "Show the character in front of the target where they overlap.")
};

/** Shared display settings for conform target and character previews. */
UCLASS(MinimalAPI)
class UMetaHumanConformPreviewProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:
	/** Move the target preview to compare it with the character. This does not change the fit. */
	UPROPERTY(EditAnywhere, Category = "Target Preview", DisplayName = "Mesh Offset")
	FVector TargetMeshOffset = FVector::ZeroVector;

	/** Show the target with matcap shading to make its shape easier to see. */
	UPROPERTY(EditAnywhere, Category = "Target Preview", DisplayName = "Matcap")
	bool bUsePreviewMaterial = false;

	/** Adjust target visibility: 0 is invisible and 1 is fully opaque. Requires Matcap. */
	UPROPERTY(EditAnywhere, Category = "Target Preview", DisplayName = "Opacity",
		meta = (UIMin = "0.0", UIMax = "1.0", ClampMin = "0.0", ClampMax = "1.0", EditCondition = "bUsePreviewMaterial", HideEditConditionToggle))
	float TargetMeshOpacity = 1.0f;

	/** Choose the target's matcap color. */
	UPROPERTY(EditAnywhere, Category = "Target Preview", DisplayName = "Matcap Color", meta = (EditCondition = "bUsePreviewMaterial", HideEditConditionToggle))
	FLinearColor TargetMeshColor = FLinearColor(0.3f, 0.4f, 1.0f, 1.0f);

	/** Choose which preview appears in front where the target and character overlap. Requires Matcap on both. */
	UPROPERTY(EditAnywhere, Category = "Target Preview", meta = (EditCondition = "bUsePreviewMaterial && bUseGrayMaterialOnMetaHuman", HideEditConditionToggle))
	EMetaHumanConformTargetOverlay Overlay = EMetaHumanConformTargetOverlay::NoOverlay;

	/** Show the character with matcap shading to make its shape easier to see. Its saved materials are preserved. */
	UPROPERTY(EditAnywhere, Category = "Character Preview", DisplayName = "Matcap", meta = (EditCondition = "bHasGrayAppearance", HideEditConditionToggle))
	bool bUseGrayMaterialOnMetaHuman = false;

	/** Choose the character's matcap color. */
	UPROPERTY(EditAnywhere, Category = "Character Preview", DisplayName = "Matcap Color",
		meta = (EditCondition = "bUseGrayMaterialOnMetaHuman", HideEditConditionToggle))
	FLinearColor MetaHumanMeshColor = FLinearColor(1.0f, 0.125f, 0.0f, 1.0f);

	/** Adjust character visibility: 0 is invisible and 1 is fully opaque. Requires Matcap. */
	UPROPERTY(EditAnywhere, Category = "Character Preview", DisplayName = "Opacity",
		meta = (UIMin = "0.0", UIMax = "1.0", ClampMin = "0.0", ClampMax = "1.0", EditCondition = "bUseGrayMaterialOnMetaHuman", HideEditConditionToggle))
	float MetaHumanOpacity = 1.0f;

	UPROPERTY(meta = (TransientToolProperty))
	bool bHasGrayAppearance = false;
};
