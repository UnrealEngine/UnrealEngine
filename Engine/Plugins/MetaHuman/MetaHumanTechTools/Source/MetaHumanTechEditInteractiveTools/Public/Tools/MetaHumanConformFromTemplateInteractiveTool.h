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

	UPROPERTY(VisibleAnywhere, Category = "Template Assets")
	FName PartName;

	// Template supplying this part's geometry. Static-mesh heads only; picking one means fit this part.
	UPROPERTY(EditAnywhere, Category = "Template Assets",
		meta = (AllowedClasses = "/Script/Engine.StaticMesh", EditCondition = "bHeadIsStaticMesh", EditConditionHides, HideEditConditionToggle))
	TSoftObjectPtr<UObject> Mesh;

	// Fit this part from the head template's own section (skeletal mesh) or mesh (DNA) for it.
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

	// The head the character's face is conformed to. Skeletal mesh, static mesh, or DNA, consistent with MetaHuman topology.
	UPROPERTY(EditAnywhere, Category = "Template Assets",
		meta = (AllowedClasses = "/Script/Engine.StaticMesh, /Script/Engine.SkeletalMesh, /Script/RigLogicModule.DNA"))
	TSoftObjectPtr<UObject> HeadMesh;

	// The body the character's body is conformed to. Skeletal mesh, static mesh, or DNA, consistent with MetaHuman topology.
	UPROPERTY(EditAnywhere, Category = "Template Assets",
		meta = (AllowedClasses = "/Script/Engine.StaticMesh, /Script/Engine.SkeletalMesh, /Script/RigLogicModule.DNA",
			EditCondition = "bHasBodyModel", EditConditionHides, HideEditConditionToggle))
	TSoftObjectPtr<UObject> BodyMesh;

	// One row per optional head part this character declares. Fixed size: the rows describe the character, so
	// adding or removing them is not a user choice.
	UPROPERTY(EditAnywhere, EditFixedSize, Category = "Template Assets")
	TArray<FMetaHumanConformTemplatePartSlot> PartSlots;

	// Match template vertices to the MetaHuman archetype by UV coordinate instead of by vertex order. Use this when the template shares the standard UV layout but was authored with a different vertex ordering. Mesh templates only; a DNA source is matched by mesh index instead.
	UPROPERTY(EditAnywhere, Category = "Template Assets",
		meta = (EditCondition = "bMatchVerticesByUVsApplies", EditConditionHides, HideEditConditionToggle))
	bool bMatchVerticesByUVs = true;

	// Which components of the head's placement the fit is allowed to solve for. Anything not listed is taken from the template as authored.
	UPROPERTY(EditAnywhere, Category = "Head Options")
	EAlignmentOptions AlignmentOptions = EAlignmentOptions::ScalingRotationTranslation;


	// Conform the head only, leaving the body untouched even when a body template is selected.
	UPROPERTY(EditAnywhere, Category = "Body Options",
		meta = (EditCondition = "bHasBodyModel", EditConditionHides, HideEditConditionToggle))
	bool bIsolateHeadFromBody = false;

	// Gives a much better conform when the body template is already posed in the MetaHuman A-pose.
	UPROPERTY(EditAnywhere, Category = "Body Options", DisplayName = "Target Mesh is in MetaHuman A-pose",
		meta = (EditCondition = "bHasBodyModel", EditConditionHides, HideEditConditionToggle))
	bool bTargetIsInMetaHumanAPose = true;

	// Estimate joint positions volumetrically from the template's mesh vertices rather than from its skeleton.
	UPROPERTY(EditAnywhere, Category = "Body Options", AdvancedDisplay,
		meta = (EditCondition = "bHasBodyModel", EditConditionHides, HideEditConditionToggle))
	bool bEstimateJointsFromMesh = false;

	// Used by Import Mesh. When enabled, helper joints are repositioned to fit the imported mesh and RBF weights are updated; when disabled, the current helper joint positions and weights are preserved.
	UPROPERTY(EditAnywhere, Category = "Body Options",
		meta = (EditCondition = "bHasBodyModel", EditConditionHides, HideEditConditionToggle))
	bool bAutoRigHelperJoints = true;

	// Used by Import Joints. When disabled, only the core joints are imported; when enabled, helper joints are imported alongside them.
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

	/** Display name stamped onto the built tool. Set by the mode before registration. */
	FText DisplayName;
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
	virtual void Shutdown(EToolShutdownType ShutdownType) override;
	virtual void OnPropertyModified(UObject* PropertySet, FProperty* Property) override;
	//~End UInteractiveTool interface

	/** The host-owned skeletal mesh edit tool. Exported for the panel widget, which reads it to decide what to show. */
	METAHUMANTECHEDITINTERACTIVETOOLS_API UMetaHumanSkeletalMeshEditTool* GetEditTool() const;

	/** True when the resolved host tool has a body model, and so when the body actions and rows apply. */
	bool HasBodyModel() const;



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

	/** The details-panel property set published as this tool's only property source. */
	UPROPERTY()
	TObjectPtr<UMetaHumanConformFromTemplateInteractiveToolProperties> Properties;

private:
	/** Re-reads the head/body template classes from the asset registry and refreshes the panel if they changed. */
	void RefreshHeadMeshClass();

	/**
	 * Rebuilds PartSlots from the parts the host character declares, preserving already-picked templates.
	 * Called once at Setup: the declared layout cannot change while a tool is active.
	 */
	void RebuildPartSlots();

	/** Host-owned skeletal mesh edit tool resolved during Setup. */
	UPROPERTY()
	TWeakObjectPtr<UMetaHumanSkeletalMeshEditTool> EditTool;
};
