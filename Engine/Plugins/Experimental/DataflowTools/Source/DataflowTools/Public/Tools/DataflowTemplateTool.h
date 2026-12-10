// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Dataflow/DataflowInstance.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "InteractiveTool.h"
#include "InteractiveToolBuilder.h"
#include "InteractiveToolQueryInterfaces.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "Selections/GeometrySelection.h"
#include "SkeletalMesh/ISkeletalMeshGeometryIsolationAwareTool.h"
#include "SkeletalMesh/SkeletalMeshToolsHelper.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "DataflowTemplateTool.generated.h"

class FToolTargetTypeRequirements;
class UDataflow;
class UDataflowMesh;
class UPreviewMesh;
class USkeletalMeshEditorContextObjectBase;
class UToolTarget;
class UWorld;
struct FDataflowToolsMeshTerminalNode;

/** Builds a UDataflowTemplateTool for one Dataflow tool template. */
UCLASS(MinimalAPI)
class UDataflowTemplateToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	/** Requires exactly one selected dynamic mesh target. */
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;

	/** Creates the tool and forwards the current mesh element selection to it. */
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;

	/** Path of the template UDataflow asset. */
	UPROPERTY()
	FSoftObjectPath TemplatePath;

private:
	/** Target interfaces the tool needs. */
	const FToolTargetTypeRequirements& GetTargetRequirements() const;
};

/** Settings of UDataflowTemplateTool. */
UCLASS(MinimalAPI)
class UDataflowTemplateToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:
	/** Template run by the tool. Read only: double-click to open it. Advanced only, so the category starts collapsed. */
	UPROPERTY(VisibleAnywhere, AdvancedDisplay, Category = "Template", meta = (TransientToolProperty))
	TObjectPtr<UDataflow> Template;

	/** Run the template on the selection only and hide the rest. Requires a selection at tool start. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (EditCondition = "bToolHasSelection", HideEditConditionToggle))
	bool bIsolateGeometrySelection = true;

	/** True if the tool started with a selection, enables bIsolateGeometrySelection. */
	UPROPERTY(meta = (TransientToolProperty))
	bool bToolHasSelection = false;

	/** Template variables, without the mesh input variable. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (FixedLayout, ShowOnlyInnerProperties))
	FInstancedPropertyBag Variables;
};

/**
 * Runs a Dataflow tool template on the edited mesh:
 * edited mesh -> first UDataflowMesh variable -> graph -> FDataflowToolsMeshTerminalNode -> edited mesh.
 * The result is previewed and only committed on Accept.
 * With a selection (or else an isolation), the template runs on that region only, and only that region is shown.
 */
UCLASS(MinimalAPI)
class UDataflowTemplateTool : public UInteractiveTool, public IInteractiveToolManageGeometrySelectionAPI, public ISkeletalMeshGeometryIsolationAwareTool
{
	GENERATED_BODY()

public:
	/** Loads the template, gathers the region, creates the preview and runs the template. */
	virtual void Setup() override;

	/** Commits the result on Accept and restores the edited mesh display. */
	virtual void Shutdown(EToolShutdownType ShutdownType) override;

	/** Re-runs the template when needed and follows the pose. */
	virtual void OnTick(float DeltaTime) override;

	/** Re-runs the template on the next tick. */
	virtual void OnPropertyModified(UObject* PropertySet, FProperty* Property) override;

	/** The tool can be cancelled. */
	virtual bool HasCancel() const override { return true; }

	/** The tool can be accepted. */
	virtual bool HasAccept() const override { return true; }

	/** Accept requires a valid result. */
	virtual bool CanAccept() const override { return bHasValidResult; }

	/** Sets the template asset. Call before Setup. */
	void SetTemplatePath(const FSoftObjectPath& InTemplatePath) { TemplatePath = InTemplatePath; }

	/** Sets the target providing and receiving the edited mesh. Call before Setup. */
	void SetTarget(UToolTarget* InTarget) { Target = InTarget; }

	/** Sets the world of the preview. Call before Setup. */
	void SetWorld(UWorld* InWorld);

	/** Sets the mesh element selection. Call before Setup. */
	void SetGeometrySelection(UE::Geometry::FGeometrySelection&& InSelection) { GeometrySelection = MoveTemp(InSelection); }

	/** False: the result does not preserve element IDs. */
	virtual bool IsInputSelectionValidOnOutput() override { return false; }

	/** False: the result does not preserve triangle IDs. */
	virtual bool IsInputIsolationValidOnOutput() const override { return false; }

	/** Returns true if the template has a UDataflowMesh variable and an active FDataflowToolsMeshTerminalNode. */
	static bool IsValidTemplate(const UDataflow& TemplateAsset);

	/** Returns the first UDataflowMesh variable of the template, or NAME_None. */
	static FName FindMeshInputVariable(const UDataflow& TemplateAsset);

	/** Returns the first active FDataflowToolsMeshTerminalNode of the template, or null. */
	static const FDataflowToolsMeshTerminalNode* FindMeshTerminalNode(const UDataflow& TemplateAsset);

protected:
	/** Builds the template input and evaluates the template. The result is applied by OnEvaluationCompleted. */
	void UpdateResult();

	/** Applies the evaluated mesh to ResultMesh and updates the preview. EvaluationError is the first error logged by the evaluation. */
	void OnEvaluationCompleted(const TOptional<FText>& EvaluationError);

	/** Returns the selection if isolated, else the isolation. Empty to run on the whole mesh. */
	const TArray<int32>& GetRegionTriangles() const;

	/** Deforms the preview to the current pose and morph target weights. */
	void PosePreviewMesh();

	/** Returns the current bone transforms, or the reference pose outside the skeletal mesh editor. */
	const TArray<FTransform>& GetComponentSpaceBoneTransforms();

	/** Settings shown in the details panel. */
	UPROPERTY()
	TObjectPtr<UDataflowTemplateToolProperties> Properties;

	/** Owner of the template evaluation: provides the template and the variable values to the graph. */
	UPROPERTY()
	TObjectPtr<UDataflowInstanceOwner> InstanceOwner;

	/** Written by FDataflowToolsMeshTerminalNode::SetAssetValue on each run. */
	UPROPERTY()
	TObjectPtr<UDataflowMesh> EvaluatedMesh;

	/** Target providing and receiving the edited mesh. */
	UPROPERTY()
	TObjectPtr<UToolTarget> Target;

	/** Displays the result while the edited mesh is hidden. */
	UPROPERTY()
	TObjectPtr<UPreviewMesh> PreviewMesh;

	/** World of the preview. */
	TWeakObjectPtr<UWorld> TargetWorld;

	/** Skeletal mesh editor context, provides the pose and the isolation. */
	TWeakObjectPtr<USkeletalMeshEditorContextObjectBase> SkeletalMeshEditorContext;

	/** Path of the template UDataflow asset. */
	FSoftObjectPath TemplatePath;

	/** Template variable receiving the edited mesh. */
	FName MeshInputVariableName;

	/** Mesh element selection at tool start. */
	TOptional<UE::Geometry::FGeometrySelection> GeometrySelection;

	/** Edited mesh at tool start, input of every run. */
	UE::Geometry::FDynamicMesh3 SourceMesh;

	/** Selected triangles of SourceMesh. */
	TArray<int32> SelectionTriangles;

	/** Isolated triangles of SourceMesh. */
	TArray<int32> IsolationTriangles;

	/** Triangles of the preview to show when bShowOnlyVisibleTriangles is set. */
	TSet<int32> VisibleTriangles;

	/** True if only VisibleTriangles are shown, false to show the whole preview. */
	bool bShowOnlyVisibleTriangles = false;

	/** Result of the last run, committed on Accept. */
	UE::Geometry::FDynamicMesh3 ResultMesh;

	/** True if ResultMesh holds a valid result. */
	bool bHasValidResult = false;

	/** True if the template must run again. */
	bool bResultDirty = true;

	/** Reference pose bone transforms, in component space. */
	TArray<FTransform> ComponentSpaceTransformsRefPose;

	/** Detects pose changes to update the preview. */
	SkeletalMeshToolsHelper::FPoseChangeDetector PoseChangeDetector;

	/** True if the preview must follow a new pose. */
	bool bPosePreviewMesh = false;
};
