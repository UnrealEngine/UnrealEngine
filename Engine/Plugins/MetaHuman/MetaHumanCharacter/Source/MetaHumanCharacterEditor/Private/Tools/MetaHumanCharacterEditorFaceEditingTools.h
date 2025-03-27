// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InteractiveToolBuilder.h"
#include "BaseTools/MeshSurfacePointTool.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshOctree3.h"
#include "MetaHumanCharacterIdentity.h"
#include "Engine/HitResult.h"
#include "RBF/RBFSolver.h"

#include "MetaHumanCharacterEditorFaceEditingTools.generated.h"

UENUM()
enum class EMetaHumanCharacterFaceEditingTool : uint8
{
	Randomize,
	Move,
	Sculpt,
	Blend,
};

UCLASS()
class UMetaHumanCharacterEditorFaceEditingToolBuilder : public UInteractiveToolWithToolTargetsBuilder
{
	GENERATED_BODY()

public:

	//~Begin UInteractiveToolWithToolTargetsBuilder interface
	virtual bool CanBuildTool(const FToolBuilderState& InSceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& InSceneState) const override;
	//~End UInteractiveToolWithToolTargetsBuilder interface

	UPROPERTY()
	EMetaHumanCharacterFaceEditingTool ToolType = EMetaHumanCharacterFaceEditingTool::Randomize;

protected:

	//~Begin UInteractiveToolWithToolTargetsBuilder interface
	virtual const FToolTargetTypeRequirements& GetTargetRequirements() const override;
	//~End UInteractiveToolWithToolTargetsBuilder interface
};

UCLASS()
class UMetaHumanCharacterEditorRandomizeToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, Category = "Randomize", meta = (DisplayPriority = 1))
	float Magnitude = 1.0f;

	/**
	 * CallInEditor function to add a button to allow the user to re-randomize the face using the same magnitude
	 */
	UFUNCTION(CallInEditor, Category = "Randomize", meta = (DisplayName = "Randomize", DisplayPriority = 10))
	void RandomizeAction();
};

UCLASS()
class UMetaHumanCharacterEditorRandomizeTool : public USingleSelectionTool
{
	GENERATED_BODY()

public:
	//~Begin USingleTargetWithSelectionTool interface
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType InShutdownType) override;

	virtual bool HasCancel() const { return true; }
	virtual bool HasAccept() const { return true; }
	virtual bool CanAccept() const { return true; }
	//~End USingleTargetWithSelectionTool interface#

	/**
	 * Randomizes the character face using the magnitude from UMetaHumanCharacterEditorRandomizeToolProperties
	 */
	void Randomize();

private:

	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorRandomizeToolProperties> RandomizeProperties;

	// Hold the original state of the character, used to undo changes on cancel
	TSharedPtr<FMetaHumanCharacterIdentity::FState> OriginalState;

	// Hold the state of the character before the next randomization, used to undo the action
	TSharedPtr<FMetaHumanCharacterIdentity::FState> BeginRandomizeState;
};

UCLASS()
class UMetaHumanCharacterEditorFaceEditingToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, Category = "Manipulators", meta = (UIMin = "0", UIMax = "5", ClampMin = "0", ClampMax = "5"))
	float Size = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Manipulators")
	bool bHideWhileDragging = true;
};

UCLASS(Abstract)
class UMetaHumanCharacterEditorFaceEditingTool : public UMeshSurfacePointTool
{
	GENERATED_BODY()

public:
	//~Begin UMeshSurfacePointTool interface
	virtual bool HitTest(const FRay& InRay, FHitResult& OutHit) override;
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType InShutdownType) override;
	virtual void OnTick(float InDeltaTime) override;
	virtual void OnClickPress(const FInputDeviceRay& InClickPos) override;
	virtual void OnClickDrag(const FInputDeviceRay& InDragPos) override;
	virtual void OnBeginDrag(const FRay& InRay) override;
	virtual void OnUpdateDrag(const FRay& InRay) override;
	virtual void OnEndDrag(const FRay& InRay) override;
	virtual bool HasCancel() const override { return true; }
	virtual bool HasAccept() const override { return true; }
	virtual bool CanAccept() const override { return true; }
	//~End UMeshSurfacePointTool interface

protected:
	virtual void SetManipulatorDragState(int32 InManipulatorIndex, bool bInIsDragging);
	virtual void SetManipulatorHoverState(int32 InManipulatorIndex, bool bInIsHovering);
	virtual const FText GetDescription() const;
	virtual const FText GetCommandChangeDescription() const PURE_VIRTUAL(UMetaHumanCharacterEditorFaceEditingTool::GetCommandChangeDescription, return FText(););
	virtual const FText GetCommandChangeIntermediateDescription() const PURE_VIRTUAL(UMetaHumanCharacterEditorFaceEditingTool::GetCommandChangeIntermediateDescription, return FText(););
	virtual class UStaticMesh* GetManipulatorMesh() const PURE_VIRTUAL(UMetaHumanCharacterEditorFaceEditingTool::GetManipulatorMesh, return {};);
	virtual class UMaterialInterface* GetManipulatorMaterial() const PURE_VIRTUAL(UMetaHumanCharacterEditorFaceEditingTool::GetManipulatorMaterial, return {};);
	virtual float GetManipulatorScale() const PURE_VIRTUAL(UMetaHumanCharacterEditorFaceEditingTool::GetManipulatorScale, return 0.0f;);
	virtual TArray<FVector3f> GetManipulatorPositions() PURE_VIRTUAL(UMetaHumanCharacterEditorFaceEditingTool::GetManipulatorPositions, return TArray<FVector3f>(););
	virtual TArray<FVector3f> TranslateManipulator(int32 InManipulatorIndex, const FVector3f& InDelta)
		PURE_VIRTUAL(UMetaHumanCharacterEditorFaceEditingTool::TranslateManipulator, return TArray<FVector3f>(););

	/**
	 * Create new manipulator in the given position and stores it to be referenced later
	 */
	void CreateManipulator(const FVector3f& InPosition);

	/**
	 * Recreates manipulators actor and components based on positions array.
	 */
	void RecreateManipulators(const TArray<FVector3f>& InManipulatorPositions);

	/**
	 * Updates the positions of the manipulator components
	 */
	void UpdateManipulatorPositions(const TArray<FVector3f>& InPositions);

	/**
	 * Updates the scale of the manipulator components for the active tool
	 */
	void UpdateManipulatorsScale();

	/**
	 * Utility function to get a scene view of the current viewport
	 * The lifetime of FSceneViews objects is tied to the view family
	 * content in which it is created and are deleted when the view
	 * family goes out of scope so the scene view can only be used
	 * in the scoped of the given callback function
	 */
	void WithSceneView(TFunction<void(class FSceneView*)> InCallback) const;

protected:
	// Reference to the MetaHumanCharacter being edited
	UPROPERTY()
	TObjectPtr<class UMetaHumanCharacter> MetaHumanCharacter;

	// An array of static mesh components that represents the manipulators in the viewport
	UPROPERTY()
	TArray<TObjectPtr<class UStaticMeshComponent>> ManipulatorComponents;

	// An actor used to hold the manipulator components that the user can interact with
	UPROPERTY()
	TObjectPtr<class AInternalToolFrameworkActor> ManipulatorsActor = nullptr;

	UPROPERTY()
	TObjectPtr<class UMetaHumanCharacterEditorFaceEditingToolProperties> FaceEditingToolProperties;

	// Hold the original state of the character, used to undo changes on cancel
	TSharedPtr<FMetaHumanCharacterIdentity::FState> OriginalState;

	// Hold the state of the character when a dragging operation begins so it can be undone while the tool is active
	TSharedPtr<FMetaHumanCharacterIdentity::FState> BeginDragState;

	// The previous pixel position used to calculate the manipulator's movement delta
	FVector2D OldPixelPos;

	// The current pixel position used to calculate the manipulator's movement delta
	FVector2D NewPixelPos;

	// Index of the selected manipulator
	int32 SelectedManipulator = INDEX_NONE;

	// Holds the movement to be applied in the next tick
	FVector3f PendingMoveDelta = FVector3f::ZeroVector;

	// Holds the movement starting from begin drag
	FVector3f BeginDragMoveDelta = FVector3f::ZeroVector;

};

UCLASS()
class UMetaHumanCharacterEditorFaceMoveTool : public UMetaHumanCharacterEditorFaceEditingTool
{
	GENERATED_BODY()

protected:
	//~Begin UMetaHumanCharacterEditorFaceEditingTool interface
	virtual const FText GetDescription() const override;
	virtual const FText GetCommandChangeDescription() const override;
	virtual const FText GetCommandChangeIntermediateDescription() const override;
	virtual UStaticMesh* GetManipulatorMesh() const override;
	virtual UMaterialInterface* GetManipulatorMaterial() const override;
	virtual float GetManipulatorScale() const override;
	virtual TArray<FVector3f> GetManipulatorPositions() override;
	virtual TArray<FVector3f> TranslateManipulator(int32 InManipulatorIndex, const FVector3f& InDelta) override;
	//~End UMetaHumanCharacterEditorFaceEditingTool interface
};

UCLASS()
class UMetaHumanCharacterEditorFaceSculptTool : public UMetaHumanCharacterEditorFaceEditingTool
{
	GENERATED_BODY()

protected:
	//~Begin UMetaHumanCharacterEditorFaceEditingTool interface
	virtual const FText GetDescription() const override;
	virtual const FText GetCommandChangeDescription() const override;
	virtual const FText GetCommandChangeIntermediateDescription() const override;
	virtual UStaticMesh* GetManipulatorMesh() const override;
	virtual UMaterialInterface* GetManipulatorMaterial() const override;
	virtual float GetManipulatorScale() const override;
	virtual TArray<FVector3f> GetManipulatorPositions() override;
	virtual TArray<FVector3f> TranslateManipulator(int32 InManipulatorIndex, const FVector3f& InDelta) override;
	virtual void Render(IToolsContextRenderAPI* InRenderAPI) override;
	virtual void OnTick(float InDeltaTime) override;
	virtual bool HitTest(const FRay& InRay, FHitResult& OutHit) override;
	virtual void OnBeginDrag(const FRay& InRay) override;
	virtual void OnUpdateDrag(const FRay& InRay) override;
	virtual void OnEndDrag(const FRay& InRay) override;
	virtual void OnCancelDrag() override;
	//~End UMetaHumanCharacterEditorFaceEditingTool interface

private:
	// Mesh built from the tool target used as the base for interactions
	UE::Geometry::FDynamicMesh3 BaseMesh;

	// Octree used to determine if a ray intersects the base mesh
	UE::Geometry::FDynamicMeshOctree3 Octree;

	// Saves the current hit if a ray intersects the base mesh
	FHitResult CurrentHitResult;

	// Flag whether Ctrl was pressed during when a dragging operation started
	// This is used to enter the add/remove landmark mode
	bool CtrlToggledOnBeginDrag;
};

UCLASS()
class UMetaHumanCharacterEditorFaceBlendToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "BlendTool")
	bool bBlendAllRegions = true;
};

UCLASS()
class UMetaHumanCharacterEditorFaceBlendTool : public UMetaHumanCharacterEditorFaceMoveTool
{
	GENERATED_BODY()

public:
	/** Get the Blend Tool properties. */
	UMetaHumanCharacterEditorFaceBlendToolProperties* GetBlendToolProperties() const { return BlendProperties; }

	void AddMetaHumanCharacterPreset(class UMetaHumanCharacter* InCharacterPreset);

	//~Begin UMeshSurfacePointTool interface
	void Setup() override;
	void OnBeginDrag(const FRay& InRay) override;
	void OnEndDrag(const FRay& InRay) override;
	void OnTick(float InDeltaTime) override;
	//~End UMeshSurfacePointTool interface

protected:
	//~Begin UMetaHumanCharacterEditorFaceEditingTool interface
	virtual const FText GetDescription() const override;
	virtual const FText GetCommandChangeDescription() const override;
	virtual const FText GetCommandChangeIntermediateDescription() const override;
	virtual TArray<FVector3f> GetManipulatorPositions() override;
	virtual UStaticMesh* GetManipulatorMesh() const override;
	virtual float GetManipulatorScale() const override;
	virtual UMaterialInterface* GetManipulatorMaterial() const override;
	virtual TArray<FVector3f> TranslateManipulator(int32 InManipulatorIndex, const FVector3f& InDelta) override;
	//~End UMetaHumanCharacterEditorFaceEditingTool interface

	/** Properties of the Face Blend Tool. These are displayed in the details panel when the tool is activated. */
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorFaceBlendToolProperties> BlendProperties;

	/** An array of static mesh components that represents the preset widgets for every manipulator in the viewport. */
	TArray<TObjectPtr<class UStaticMeshComponent>> PresetItemComponents;

	class UStaticMeshComponent* AncestryCircleComponent;

	/** Holds the original states of the presets. */
	TArray<TSharedPtr<FMetaHumanCharacterIdentity::FState>> PresetStates;

private:
	/** Positions of the active gizmo preset widgets */
	TArray<FVector> PresetItemPositions;

	/** Creates preset manipulator widget for the selected manipulator in the viewport. */
	void CreatePresetItem(UStaticMesh* ManipulatorMesh, const float GizmoScale, const FVector WidgetPosition, UMaterialInterface* ManipulatorMaterial);

	/** Uses RBF function to calculate weights for presets on a given region. */
	bool CalculateWeights(const FVector& InputPosition, const TArray<FVector>& Targets, TArray<float>& OutResult);	

	/** Getting the radius of an ancestory circle*/
	float GetAncestryCircleRadius() const;

	/** Mesh used for Drag state of the tool */
	UStaticMesh* GetManipulatorDragHandleMesh() const;

	/** Material used for Drag state of the tool */
	UMaterialInterface* GetManipulatorDragHandleMaterial() const;

	/** Change material weight property based on handle position*/
	void SetWeightOnPresetMaterials();
};