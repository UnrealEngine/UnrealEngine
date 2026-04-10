// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GroupTopology.h"
#include "InteractiveToolBuilder.h"
#include "ReferenceSkeleton.h"
#include "SingleSelectionTool.h"
#include "SkeletalMesh/SkeletalMeshEditingInterface.h"
#include "BaseBehaviors/BehaviorTargetInterfaces.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "Polygroups/PolygroupSet.h"
#include "DynamicMesh/DynamicMesh3.h"

#include "DirectMeshControlTool.generated.h"

namespace UE::Geometry
{
	class ITriangleGroupSetAdapter;
}

class UPreviewMesh;
class USingleClickInputBehavior;
class USkeletalMesh;
class UDynamicMeshComponent;
class UPolygonSelectionMechanic;
class UPersonaEditorModeManagerContext;
class UOptimusDeformer;
using UE::Geometry::FDynamicMesh3;

/**
 * UDirectMeshControlToolBuilder
 */

UCLASS()
class DIRECTMESHCONTROL_API UDirectMeshControlToolBuilder : public UInteractiveToolWithToolTargetsBuilder
{
	GENERATED_BODY()

public:
	// UInteractiveToolBuilder overrides
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;

	TFunction<void (const USkeletalMeshComponent*, const FName)> PreClickFunction;
	
protected:
	// UInteractiveToolWithToolTargetsBuilder overrides
	virtual const FToolTargetTypeRequirements& GetTargetRequirements() const override;
};

/**
 * UDirectMeshControlTool
 */

UCLASS()
class DIRECTMESHCONTROL_API UDirectMeshControlTool :
	public USingleSelectionTool,
	public IClickDragBehaviorTarget,
	public IHoverBehaviorTarget,
	public ISkeletalMeshEditingInterface
{
	GENERATED_BODY()

public:

	void Init(const FToolBuilderState& InSceneState);
	
	// UInteractiveTool overrides
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType ShutdownType) override;

	virtual void DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI) override;
	virtual void Render(IToolsContextRenderAPI* RenderAPI) override;
	
	virtual bool HasCancel() const override { return true; }
	virtual bool HasAccept() const override { return true; }
	virtual bool CanAccept() const override { return true; }

	virtual void OnPropertyModified(UObject* PropertySet, FProperty* Property) override;

	// ICLickDragBehaviorTarget overrides
	virtual FInputRayHit CanBeginClickDragSequence(const FInputDeviceRay& InPressPos) override;
	
	virtual void OnClickPress(const FInputDeviceRay& InPressPos) override;
	virtual void OnClickDrag(const FInputDeviceRay& InDragPos) override;
	virtual void OnClickRelease(const FInputDeviceRay& InReleasePos) override;
	virtual void OnTerminateDragSequence() override;

	virtual FInputRayHit BeginHoverSequenceHitTest(const FInputDeviceRay& PressPos) override;
	virtual void OnBeginHover(const FInputDeviceRay& DevicePos) override;
	virtual bool OnUpdateHover(const FInputDeviceRay& DevicePos) override;
	virtual void OnEndHover() override;
	
	virtual void OnTick(float DeltaTime) override;

	// IInteractiveToolCameraFocusAPI overrides
	virtual FBox GetWorldSpaceFocusBox() override;

	bool bRebuild = true;
	
protected:

	// UInteractiveTool overrides
	virtual void RegisterActions(FInteractiveToolActionSet& ActionSet) override;

	// ISkeletalMeshEditionInterface overrides
	virtual void HandleSkeletalMeshModified(const TArray<FName>& BoneNames, const ESkeletalMeshNotifyType InNotifyType) override;

public:
	
	UPROPERTY()
	TObjectPtr<UDirectMeshControlProperties> Properties;

	UPROPERTY()
	TObjectPtr<UPolygonSelectionMechanic> SelectionMechanic = nullptr;

	TArray<FName> Selection;
	FName GetCurrentBone() const;

	TMap<int32, int32> PolyGroupToBone;
	TMap<int32, int32> PolyGroupToSubMesh;
	
protected:

	int32 GetHoveredPolyGroup(const FInputDeviceRay& InRay) const;
	
	UPROPERTY()
	TObjectPtr<USingleClickInputBehavior> LeftClickBehavior = nullptr;

	UPROPERTY()
	TObjectPtr<UPreviewMesh> PreviewMesh = nullptr;

	UPROPERTY()
	TWeakObjectPtr<UWorld> TargetWorld = nullptr;

	UPROPERTY()
	TWeakObjectPtr<USkeletalMeshEditorContextObjectBase> EditorContext = nullptr;
	UPROPERTY()
	TWeakObjectPtr<UPersonaEditorModeManagerContext> PersonaModeManagerContext = nullptr;

	TArray<TWeakObjectPtr<USkeletalMeshComponent>> SubComponents;
	
private:
	TArray<int32> GetSelectedBoneIndexes() const;

	TSharedPtr<UE::Geometry::FDynamicMeshAABBTree3> MeshSpatial;
	UE::Geometry::FDynamicMeshAABBTree3& GetSpatial();
	bool bSpatialDirty = true;

	int32 CurrentPolyGroup = INDEX_NONE;
	int32 CurrentBone = INDEX_NONE;
	
	mutable FVector2D LastScreenPosition = FVector2D::ZeroVector;
	mutable int32 LastHit = INDEX_NONE;

	// setup
	void SetupProperties();
	void SetupPreviewMesh();
	void SetupBehaviors();
	void SetupPolyGroupSelection();

	void GenerateDMCSubSkeletalMeshes();
	void CleanDMCSubSkeletalMeshes();

	void UpdateVisualization();
	
	TFunction<void()> PendingFunction;
	TFunction<void()> ReleasePendingFunction;

	TUniquePtr<UE::Geometry::FGroupTopology> Topology = nullptr;

	TWeakObjectPtr<USkeletalMeshComponent> SourceSkeletalMeshComponent = nullptr;
	TWeakObjectPtr<USkeletalMesh> SourceSkeletalMesh = nullptr;

	TUniquePtr<UE::Geometry::FPolygroupSet> ActiveGroupSet;
	TUniquePtr<UE::Geometry::FDynamicMeshPolygroupAttribute> PolygroupAttrib;

	friend class UDirectMeshControlProperties;
};

/**
 * UDirectMeshControlProperties
 */

UENUM()
enum class EDMCAction
{
	None,
	Select,
	Assign,
	Pose
};

UCLASS()
class DIRECTMESHCONTROL_API UDirectMeshControlProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()
public:
	void Initialize(UDirectMeshControlTool* InParentTool);

	UPROPERTY(EditAnywhere, Category = Display, meta = (ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0"))
	float Alpha = 0.5f;

	UPROPERTY(EditAnywhere, Category = Display)
	FVector Offset;

	UPROPERTY(EditAnywhere, Category = Display)
	FVector OffsetSub;

	UPROPERTY(EditAnywhere, Category = Display)
	bool bSubMeshes = true;
	
	UPROPERTY(EditAnywhere, Category = Display)
	bool bAttachToActor = true;
	
	UPROPERTY(EditAnywhere, Category = Display)
	bool bHitProxy = true;
	
	UPROPERTY(EditAnywhere, Category = Display)
	bool bHoverThruMaterial = true;
	
	UPROPERTY(EditAnywhere, Category = Action)
	EDMCAction Action = EDMCAction::Pose;

	UFUNCTION(CallInEditor, Category = Action)
	void Assign();
	
	void DefaultAssign();
	
private:
	TWeakObjectPtr<UDirectMeshControlTool> ParentTool = nullptr;
};
