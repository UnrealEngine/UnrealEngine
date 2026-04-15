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
 * UDirectMeshControlToolBuilder builds a new UDirectMeshControlTool instance 
 */

UCLASS()
class DIRECTMESHCONTROL_API UDirectMeshControlToolBuilder : public UInteractiveToolWithToolTargetsBuilder
{
	GENERATED_BODY()

public:
	/**
	 * Returns @c true when the scene state contains a single selectable primitive component that the tool can operate on.
	 * @param SceneState  Current tool-manager scene state.
	 * @return Whether the tool can be built for the given selection.
	 */
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	
	/**
	 * Instantiates and initializes a new UDirectMeshControlTool for the given scene state.
	 * @param SceneState  Current tool-manager scene state.
	 * @return Newly created tool instance.
	 */
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
	
protected:
	/** Returns the target type requirements for this builder (a single primitive component target). */
	virtual const FToolTargetTypeRequirements& GetTargetRequirements() const override;
};

/**
 * UDirectMeshControlTool visualizes and allows posing of per-polygroup sub-meshes on a skeletal mesh.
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

	/**
	 * Stores the data needed during setup. Must be called by the builder before Setup().
	 * @param InSceneState  Scene state captured at tool-build time.
	 */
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

	/** When true, the tool will rebuild topology on the next tick. */
	bool bRebuild = true;
	
protected:

	// UInteractiveTool overrides
	virtual void RegisterActions(FInteractiveToolActionSet& ActionSet) override;

	// ISkeletalMeshEditionInterface overrides
	virtual void HandleSkeletalMeshModified(const TArray<FName>& BoneNames, const ESkeletalMeshNotifyType InNotifyType) override;

public:
	
	/** Editable display, offset, and action-mode properties shown in the Details panel. */
	UPROPERTY()
	TObjectPtr<UDirectMeshControlProperties> Properties;

	/** Polygon selection mechanic used in Select mode to pick polygroups / bones. */
	UPROPERTY()
	TObjectPtr<UPolygonSelectionMechanic> SelectionMechanic = nullptr;

	/** Currently selected bone names. */
	TArray<FName> Selection;
	
	/** Returns the name of the primary selected bone or NAME_None if nothing is selected. */
	FName GetCurrentBone() const;

	/** Maps polygroup ID to the index of the corresponding bone in the source skeleton. */
	TMap<int32, int32> PolyGroupToBone;
	
	/** Maps polygroup ID to the index of the corresponding sub-mesh in SubComponents. */
	TMap<int32, int32> PolyGroupToSubMesh;
	
protected:

	/**
	 * Casts a ray against the preview mesh and returns the polygroup ID of the hit triangle, or INDEX_NONE on miss.
	 * @param InRay  Device ray to cast.
	 * @return Polygroup ID of the hit triangle, or INDEX_NONE.
	 */
	int32 GetHoveredPolyGroup(const FInputDeviceRay& InRay) const;
	
	/** Single-click behavior registered for bone/polygroup selection. */
	UPROPERTY()
	TObjectPtr<USingleClickInputBehavior> LeftClickBehavior = nullptr;

	/** Preview mesh component that displays the source skeletal mesh with polygroup coloring. */
	UPROPERTY()
	TObjectPtr<UPreviewMesh> PreviewMesh = nullptr;

	/** World in which the tool is operating; used for spawning sub-mesh components. */
	UPROPERTY()
	TWeakObjectPtr<UWorld> TargetWorld = nullptr;

	/** Skeletal mesh editor context, used to integrate with the Persona editor. */
	UPROPERTY()
	TWeakObjectPtr<USkeletalMeshEditorContextObjectBase> EditorContext = nullptr;
	
	/** Persona mode manager context, used to query and modify the active bone selection. */	
	UPROPERTY()
	TWeakObjectPtr<UPersonaEditorModeManagerContext> PersonaModeManagerContext = nullptr;

	/** Transient UDirectMeshControlComponent instances spawned for each polygroup sub-mesh. */
	TArray<TWeakObjectPtr<USkeletalMeshComponent>> SubComponents;
	
private:
	
	/** Returns the bone indices in the source skeleton that correspond to the currently selected bone names in Selection.
	 */
	TArray<int32> GetSelectedBoneIndexes() const;

	/** AABB tree for the preview mesh, used for polygroup hover hit-testing. */
	TSharedPtr<UE::Geometry::FDynamicMeshAABBTree3> MeshSpatial;

	/** Returns a reference to the spatial AABB tree, rebuilding it if bSpatialDirty is true. */
	UE::Geometry::FDynamicMeshAABBTree3& GetSpatial();

	/** true when the preview mesh geometry has changed and MeshSpatial must be rebuilt. */
	bool bSpatialDirty = true;

	/** Polygroup ID currently under the cursor, or INDEX_NONE. */
	int32 CurrentPolyGroup = INDEX_NONE;

	/** Bone index currently under the cursor (derived from CurrentPolyGroup), or INDEX_NONE. */
	int32 CurrentBone = INDEX_NONE;

	/** Last screen-space cursor position used to avoid redundant spatial queries. */
	mutable FVector2D LastScreenPosition = FVector2D::ZeroVector;

	/** Triangle index returned by the last spatial hit test (cached to avoid redundant queries). */
	mutable int32 LastHit = INDEX_NONE;

	/** Registers properties and wires property-change callbacks. */
	void SetupProperties();

	/** Creates the preview mesh. */
	void SetupPreviewMesh();

	/** Registers click and hover input behaviors with the tool behavior manager. */
	void SetupBehaviors();

	/** Initializes the selection mechanic with the current polygroup topology. */
	void SetupPolyGroupSelection();

	/** Generates sub-skeletal mesh instances for each polygroup sub-mesh. */
	void GenerateDMCSubSkeletalMeshes();

	/** Destroys all sub-skeletal mesh instances. */
	void CleanDMCSubSkeletalMeshes();

	/** Applies current properties settings to all sub-mesh components. */
	void UpdateVisualization();

	/** Group topology built from the active polygroup set (used by the selection mechanic). */
	TUniquePtr<UE::Geometry::FGroupTopology> Topology = nullptr;

	/** Weak pointer to the source skeletal mesh component being edited. */
	TWeakObjectPtr<USkeletalMeshComponent> SourceSkeletalMeshComponent = nullptr;

	/** Weak pointer to the source skeletal mesh asset. */
	TWeakObjectPtr<USkeletalMesh> SourceSkeletalMesh = nullptr;

	/** Active polygroup set derived from the triangle label layer of the source mesh. */
	TUniquePtr<UE::Geometry::FPolygroupSet> ActiveGroupSet;

	/** Dynamic mesh polygroup attribute backing ActiveGroupSet. */
	TUniquePtr<UE::Geometry::FDynamicMeshPolygroupAttribute> PolygroupAttrib;

	friend class UDirectMeshControlProperties;
};

/**
 * EDMCAction controls which action is performed when the user clicks or hovers over a polygroup in the viewport.
 */
UENUM()
enum class EDMCAction
{
	/** No interaction, clicks and hover have no effect. */
	None,
	/** Click selects the polygroup's associated bone via the selection mechanic. */
	Select,
	/** Click assigns the hovered polygroup to the currently selected bone. */
	Assign,
	/** Hover highlights the polygroup, click applies a positional offset to the sub-mesh. */
	Pose
};

/**
 * UDirectMeshControlProperties represents editable properties for UDirectMeshControlTool.
 */

UCLASS()
class DIRECTMESHCONTROL_API UDirectMeshControlProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()
public:
	/**
	 * Stores a weak reference to InParentTool so that button-action functions can forward calls to the tool.
	 * @param InParentTool  The @c UDirectMeshControlTool that owns these properties.
	 */
	void Initialize(UDirectMeshControlTool* InParentTool);

	/** Opacity blend factor applied to all polygroup sub-mesh overlays. Range [0, 1]. */
	UPROPERTY(EditAnywhere, Category = Display, meta = (ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0"))
	float Alpha = 0.5f;

	/** World-space offset applied to the entire preview mesh visualization. */
	UPROPERTY(EditAnywhere, Category = Display)
	FVector Offset;

	/** Additional world-space offset applied to each individual polygroup sub-mesh component. */
	UPROPERTY(EditAnywhere, Category = Display)
	FVector OffsetSub;

	/** When true, the individual per-polygroup sub-mesh components are visible. */
	UPROPERTY(EditAnywhere, Category = Display)
	bool bSubMeshes = true;

	/** When true, sub-mesh components are attached to the target actor's root component. */
	UPROPERTY(EditAnywhere, Category = Display)
	bool bAttachToActor = true;

	/** When true, sub-mesh components respond to hit-proxy selection in the viewport. */
	UPROPERTY(EditAnywhere, Category = Display)
	bool bHitProxy = true;

	/** When true, hover detection is performed through the material rather than via hit proxies. */
	UPROPERTY(EditAnywhere, Category = Display)
	bool bHoverThruMaterial = true;

	/** Current interaction mode; determines how clicks and hover events are handled. */
	UPROPERTY(EditAnywhere, Category = Action)
	EDMCAction Action = EDMCAction::Pose;

	/** Assigns the currently hovered polygroup to the selected bone (callable from the Details panel). */
	UFUNCTION(CallInEditor, Category = Action)
	void Assign();

	/** Runs the default bone-to-polygroup assignment heuristic (closest bone per polygroup centroid). */
	void DefaultAssign();

private:
	/** Weak back-pointer to the owning tool. */
	TWeakObjectPtr<UDirectMeshControlTool> ParentTool = nullptr;
};
