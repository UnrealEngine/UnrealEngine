// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Internationalization/Text.h"

// CoreUObject
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

// InteractiveToolsFramework
#include "InteractiveTool.h"
#include "InteractiveToolBuilder.h"

// MetaHumanCoreTechLib
#include "MetaHumanCharacterIdentity.h"

// CharacterEditInteractiveTools
#include "Tools/CharacterEditInteractiveTool.h"

#include "MetaHumanConformFromTemplateInteractiveTool.generated.h"

class UMetaHumanSkeletalMeshEditTool;
class UMetaHumanConformTargetScene;
class UMetaHumanTargetPreviewLoader;
class UMetaHumanConformTargetPreviewMaterialConfig;
class UCharacterPreviewMaterialTool;

UENUM()
enum class EMetaHumanConformTargetOverlay : uint8
{
	NoOverlay UMETA(DisplayName = "No Overlay", ToolTip = "Show the target and character at their normal depth."),
	OverlayTarget UMETA(DisplayName = "Overlay Target", ToolTip = "Show the target in front of the character where they overlap."),
	OverlayCharacter UMETA(DisplayName = "Overlay Character", ToolTip = "Show the character in front of the target where they overlap.")
};

/**
 * One optional head part the character declares, and how the user wants it fit.
 *
 * Exactly one of the two controls applies, decided by the head template's class, and the other is hidden:
 * a static head needs a template per part (supplying one is the intent to fit it), while a skeletal head
 * already carries a section per part, leaving only whether to take it. A DNA head behaves like a skeletal
 * one: the parts are already in the reader, so the choice is only whether to fit them.
 */
USTRUCT()
struct FMetaHumanConformTemplatePartSlot
{
	GENERATED_BODY()

	/** The character part to fit to the template. */
	UPROPERTY(VisibleAnywhere, Category = "Template Assets")
	FName PartName;

	/** Choose a template mesh to fit this part. Leave empty to keep its current shape. */
	UPROPERTY(EditAnywhere, Category = "Template Assets",
		meta = (AllowedClasses = "/Script/Engine.StaticMesh", EditCondition = "bHeadIsStaticMesh", EditConditionHides, HideEditConditionToggle))
	TSoftObjectPtr<UObject> Mesh;

	/** Fit this part using the selected head template. */
	UPROPERTY(EditAnywhere, Category = "Template Assets",
		meta = (EditCondition = "!bHeadIsStaticMesh", EditConditionHides, HideEditConditionToggle))
	bool bFit = true;

	// Mirrors the owning property set's flag: a struct's EditCondition resolves against its own members.
	UPROPERTY()
	bool bHeadIsStaticMesh = false;
};

/**
 * Details-panel surface for the conform-from-template tool: the template assets and each action's options.
 *
 * Body rows are hidden rather than disabled when the character has no body model, driven by bHasBodyModel.
 *
 * Every EditCondition here carries HideEditConditionToggle. Without it, a condition naming a single
 * non-editable bool renders as an inline checkbox in front of the row.
 */
UCLASS()
class UMetaHumanConformFromTemplateInteractiveToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:

	/** Choose the head template to fit the character to. The template must use MetaHuman topology. */
	UPROPERTY(EditAnywhere, Category = "Template Assets",
		meta = (AllowedClasses = "/Script/Engine.StaticMesh, /Script/Engine.SkeletalMesh, /Script/RigLogicModule.DNA"))
	TSoftObjectPtr<UObject> HeadMesh;

	/** Choose the body template to fit the character to. The template must use MetaHuman topology. */
	UPROPERTY(EditAnywhere, Category = "Template Assets",
		meta = (AllowedClasses = "/Script/Engine.StaticMesh, /Script/Engine.SkeletalMesh, /Script/RigLogicModule.DNA",
			EditCondition = "bHasBodyModel", EditConditionHides, HideEditConditionToggle))
	TSoftObjectPtr<UObject> BodyMesh;

	/** Choose which head parts to fit and, for a static mesh head, their template meshes. */
	UPROPERTY(EditAnywhere, EditFixedSize, Category = "Template Assets")
	TArray<FMetaHumanConformTemplatePartSlot> PartSlots;

	/** Move the target preview to compare it with the character. This does not change the fit. */
	UPROPERTY(EditAnywhere, Category = "Target Preview", DisplayName = "Mesh Offset")
	FVector TargetMeshOffset = FVector::ZeroVector;

	/** Show the target with matcap shading to make its shape easier to see. */
	UPROPERTY(EditAnywhere, Category = "Target Preview", DisplayName = "Matcap")
	bool bUsePreviewMaterial = false;

	/** Adjust target visibility: 0 is invisible and 1 is fully opaque. Requires Matcap. */
	UPROPERTY(EditAnywhere, Category = "Target Preview", DisplayName = "Opacity",
		meta = (UIMin = "0.0", UIMax = "1.0", ClampMin = "0.0", ClampMax = "1.0",
			EditCondition = "bUsePreviewMaterial", HideEditConditionToggle))
	float TargetMeshOpacity = 1.0f;

	/** Choose the target's matcap color. */
	UPROPERTY(EditAnywhere, Category = "Target Preview", DisplayName = "Matcap Color",
		meta = (EditCondition = "bUsePreviewMaterial", HideEditConditionToggle))
	FLinearColor TargetMeshColor = FLinearColor(0.3f, 0.4f, 1.0f, 1.0f);

	/** Choose which preview appears in front where the target and character overlap. Requires Matcap on both. */
	UPROPERTY(EditAnywhere, Category = "Target Preview",
		meta = (EditCondition = "bUsePreviewMaterial && bUseGrayMaterialOnMetaHuman", HideEditConditionToggle))
	EMetaHumanConformTargetOverlay Overlay = EMetaHumanConformTargetOverlay::NoOverlay;

	/** Show the character with matcap shading to make its shape easier to see. Its saved materials are preserved. */
	UPROPERTY(EditAnywhere, Category = "Character Preview", DisplayName = "Matcap",
		meta = (EditCondition = "bHasGrayAppearance", HideEditConditionToggle))
	bool bUseGrayMaterialOnMetaHuman = false;

	/** Choose the character's matcap color. */
	UPROPERTY(EditAnywhere, Category = "Character Preview", DisplayName = "Matcap Color",
		meta = (EditCondition = "bUseGrayMaterialOnMetaHuman", HideEditConditionToggle))
	FLinearColor MetaHumanMeshColor = FLinearColor(1.0f, 0.125f, 0.0f, 1.0f);

	/** Adjust character visibility: 0 is invisible and 1 is fully opaque. Requires Matcap. */
	UPROPERTY(EditAnywhere, Category = "Character Preview", DisplayName = "Opacity",
		meta = (UIMin = "0.0", UIMax = "1.0", ClampMin = "0.0", ClampMax = "1.0",
			EditCondition = "bUseGrayMaterialOnMetaHuman", HideEditConditionToggle))
	float MetaHumanOpacity = 1.0f;

	UPROPERTY(meta = (TransientToolProperty))
	bool bHasGrayAppearance = false;

	/** Match the template by UV coordinates. Enable this when it uses the MetaHuman UV layout but has a different vertex order. Applies to mesh templates. */
	UPROPERTY(EditAnywhere, Category = "Template Assets",
		meta = (EditCondition = "bMatchVerticesByUVsApplies", EditConditionHides, HideEditConditionToggle))
	bool bMatchVerticesByUVs = true;

	/** Choose whether fitting can adjust the head's scale, rotation and position. */
	UPROPERTY(EditAnywhere, Category = "Head Options")
	EAlignmentOptions AlignmentOptions = EAlignmentOptions::ScalingRotationTranslation;


	/** Fit only the head, keeping the body unchanged even when a body template is selected. */
	UPROPERTY(EditAnywhere, Category = "Body Options",
		meta = (EditCondition = "bHasBodyModel", EditConditionHides, HideEditConditionToggle))
	bool bIsolateHeadFromBody = false;

	/** Enable this when the body template is in the MetaHuman A-pose for a more accurate fit. */
	UPROPERTY(EditAnywhere, Category = "Body Options", DisplayName = "Target Mesh is in MetaHuman A-pose",
		meta = (EditCondition = "bHasBodyModel", EditConditionHides, HideEditConditionToggle))
	bool bTargetIsInMetaHumanAPose = true;

	/** Estimate joint positions from the template's shape instead of using its skeleton. */
	UPROPERTY(EditAnywhere, Category = "Body Options", AdvancedDisplay,
		meta = (EditCondition = "bHasBodyModel", EditConditionHides, HideEditConditionToggle))
	bool bEstimateJointsFromMesh = false;

	/** When importing a mesh, adjust helper joints and their deformation weights to fit its shape. Disable to preserve their current settings. */
	UPROPERTY(EditAnywhere, Category = "Body Options",
		meta = (EditCondition = "bHasBodyModel", EditConditionHides, HideEditConditionToggle))
	bool bAutoRigHelperJoints = true;

	/** Include helper joints when importing joints. Disable to import only the core skeleton. */
	UPROPERTY(EditAnywhere, Category = "Body Options",
		meta = (EditCondition = "bHasBodyModel", EditConditionHides, HideEditConditionToggle))
	bool bImportHelperJoints = true;

	/**
	 * Whether this character has a body model. Stamped by the tool, not chosen by the user, and transient so
	 * a restore cannot resurrect a stale value from a different character.
	 */
	UPROPERTY(meta = (TransientToolProperty))
	bool bHasBodyModel = true;

	/**
	 * Whether the selected head template is a static mesh. Stamped by the tool whenever HeadMesh changes,
	 * and read from the asset registry rather than by loading the asset.
	 */
	UPROPERTY(meta = (TransientToolProperty))
	bool bHeadIsStaticMesh = false;

	/** Whether UV matching has a mesh template extraction will load. False when every in-scope slot is DNA. Empty slots and a body on a head-only character are ignored; Isolate Head From Body does not hide this, because Import Mesh still uses the body. */
	UPROPERTY(meta = (TransientToolProperty))
	bool bMatchVerticesByUVsApplies = true;

};

/**
 * Builds the conform-from-template tool for a registered skeletal mesh edit tool.
 */
UCLASS(MinimalAPI)
class UMetaHumanConformFromTemplateInteractiveToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	//~Begin UInteractiveToolBuilder interface
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
	//~End UInteractiveToolBuilder interface

	/** Registry key of the host UMetaHumanSkeletalMeshEditTool. */
	FName ToolName;

	/** Registry key of the host's preview material tool and its hidden matcap catalog entry. */
	FName PreviewMaterialToolName;
	FName GrayAppearanceName = TEXT("Gray");

	/** Display name stamped onto the built tool. Set by the mode before registration. */
	FText DisplayName;

	/** Optional host-supplied material configuration for target previews. */
	UPROPERTY()
	TObjectPtr<const UMetaHumanConformTargetPreviewMaterialConfig> TargetPreviewMaterialConfig;
};

/**
 * ITF tool that conforms the character to a template head and/or body mesh. It holds no conform logic of
 * its own: each action gathers the user's picks into FConformFromTemplateParams, calls the matching entry
 * point on the host tool, then labels and commits the result.
 *
 * On a character with no body model the body actions refuse to run and every body row is hidden.
 */
UCLASS(MinimalAPI)
class UMetaHumanConformFromTemplateInteractiveTool : public UCharacterEditInteractiveTool
{
	GENERATED_BODY()

public:
	//~Begin UInteractiveTool interface
	virtual void Setup() override;
	virtual void OnTick(float DeltaTime) override;
	virtual void Shutdown(EToolShutdownType ShutdownType) override;
	virtual void OnPropertyModified(UObject* PropertySet, FProperty* Property) override;
	//~End UInteractiveTool interface

	/** The host-owned skeletal mesh edit tool. Exported for the panel widget, which reads it to decide what to show. */
	METAHUMANTECHEDITINTERACTIVETOOLS_API UMetaHumanSkeletalMeshEditTool* GetEditTool() const;

	/** True when the resolved host tool has a body model, and so when the body actions and rows apply. */
	bool HasBodyModel() const;
	bool IsTargetPreviewBusy() const;
	FText GetTargetPreviewStatus() const;
	void CancelTargetPreview();



	/** Whether each action can run. OutDisabledReason is a tooltip: it says what the user needs to do. */
	bool CanConform(FText& OutDisabledReason) const;
	bool CanImportBodyMesh(FText& OutDisabledReason) const;
	bool CanImportBodyJoints(FText& OutDisabledReason) const;

	/** Conforms the head and, unless isolated or unsupported, the body. */
	void Conform();

	/** Replaces the body surface mesh from the body template, leaving the head alone. */
	void ImportBodyMesh();

	/** Replaces the body joints from the body template, which must be a skeletal mesh or DNA, leaving the mesh alone. */
	void ImportBodyJoints();

	/** Display name shown for this tool in the mode panel. Set by the builder before Setup. */
	FText DisplayName;

	FName PreviewMaterialToolName;
	FName GrayAppearanceName = TEXT("Gray");

	/** The details-panel property set published as this tool's only property source. */
	UPROPERTY()
	TObjectPtr<UMetaHumanConformFromTemplateInteractiveToolProperties> Properties;

	/** Supplied by the host through the tool builder. */
	UPROPERTY()
	TObjectPtr<const UMetaHumanConformTargetPreviewMaterialConfig> TargetPreviewMaterialConfig;

private:
	/** Re-reads the head/body template classes from the asset registry and refreshes the panel if they changed. */
	void RefreshHeadMeshClass();

	/** Reloads the preview scene after a target selection or preview material mode change. */
	void UpdateTargetScene();
	void UpdateTargetAppearance();
	void UpdateCharacterAppearance();
	void HandlePreviewAppearanceChanged();

	/**
	 * Rebuilds PartSlots from the parts the host character declares, preserving already-picked templates.
	 * Called once at Setup: the declared layout cannot change while a tool is active.
	 */
	void RebuildPartSlots();

	/** Host-owned skeletal mesh edit tool resolved during Setup. */
	UPROPERTY()
	TWeakObjectPtr<UMetaHumanSkeletalMeshEditTool> EditTool;

	UPROPERTY()
	TWeakObjectPtr<UCharacterPreviewMaterialTool> PreviewMaterialTool;

	FDelegateHandle PreviewAppearanceChangedHandle;

	UPROPERTY()
	TObjectPtr<UMetaHumanConformTargetScene> TargetScene;

	UPROPERTY()
	TObjectPtr<UMetaHumanTargetPreviewLoader> TargetPreviewLoader;
};
