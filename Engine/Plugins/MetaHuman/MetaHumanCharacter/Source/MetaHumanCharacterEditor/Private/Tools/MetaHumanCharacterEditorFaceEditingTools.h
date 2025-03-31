// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InteractiveToolBuilder.h"
#include "MetaHumanCharacterEditorMeshEditingTools.h"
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
class UFaceStateChangeTransactor : public UObject, public IMeshStateChangeTransactorInterface
{
	GENERATED_BODY()

public:
	virtual FSimpleMulticastDelegate& GetStateChangedDelegate(UMetaHumanCharacter* InMetaHumanCharacter) override;
	virtual void StoreSetupState(UMetaHumanCharacter* InMetaHumanCharacter) override;

	virtual void CommitShutdownState(UInteractiveToolManager* InToolManager, UMetaHumanCharacter* InMetaHumanCharacter, EToolShutdownType InShutdownType, const FText& InCommandChangeDescription) override;
	
	virtual void StoreBeginDragState(UMetaHumanCharacter* InMetaHumanCharacter) override;
	virtual void CommitEndDragState(UInteractiveToolManager* InToolManager, UMetaHumanCharacter* InMetaHumanCharacter, const FText& InCommandChangeDescription) override;

	TSharedRef<FMetaHumanCharacterIdentity::FState> GetBeginDragState() const;
	
protected:
	// Hold the original state of the character, used to undo changes on cancel
	TSharedPtr<FMetaHumanCharacterIdentity::FState> OriginalState;

	// Hold the state of the character when a dragging operation begins so it can be undone while the tool is active
	TSharedPtr<FMetaHumanCharacterIdentity::FState> BeginDragState;
};

UCLASS()
class UMetaHumanCharacterEditorFaceMoveTool : public UMetaHumanCharacterEditorMeshEditingTool
{
	GENERATED_BODY()

protected:
	//~Begin UMetaHumanCharacterEditorMeshEditingTool interface
	virtual void InitStateChangeTransactor() override;
	virtual const FText GetDescription() const override;
	virtual const FText GetCommandChangeDescription() const override;
	virtual const FText GetCommandChangeIntermediateDescription() const override;
	virtual UStaticMesh* GetManipulatorMesh() const override;
	virtual UMaterialInterface* GetManipulatorMaterial() const override;
	virtual float GetManipulatorScale() const override;
	virtual TArray<FVector3f> GetManipulatorPositions() override;
	virtual TArray<FVector3f> TranslateManipulator(int32 InManipulatorIndex, const FVector3f& InDelta) override;
	//~End UMetaHumanCharacterEditorMeshEditingTool interface
};

UCLASS()
class UMetaHumanCharacterEditorFaceSculptTool : public UMetaHumanCharacterEditorMeshEditingTool
{
	GENERATED_BODY()

protected:
	//~Begin UMetaHumanCharacterEditorMeshEditingTool interface
	virtual void InitStateChangeTransactor() override;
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
	//~End UMetaHumanCharacterEditorMeshEditingTool interface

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
class UMetaHumanCharacterEditorFaceBlendToolProperties : public UMetaHumanCharacterEditorMeshBlendToolProperties
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "BlendTool")
	bool bBlendSymmetrically = true;

	UPROPERTY(EditAnywhere, Category = "BlendTool", meta = (ShowOnlyInnerProperties))
	EBlendOptions BlendOptions = EBlendOptions::Both;
};

UCLASS()
class UMetaHumanCharacterEditorFaceBlendTool : public UMetaHumanCharacterEditorMeshBlendTool
{
	GENERATED_BODY()

public:
	//~Begin UMetaHumanCharacterEditorMeshBlendTool interface
	virtual void Setup() override;
	virtual void AddMetaHumanCharacterPreset(class UMetaHumanCharacter* InCharacterPreset, int32 InItemIndex) override;
	virtual void RemoveMetaHumanCharacterPreset(int32 InItemIndex) override;
	virtual void BlendToMetaHumanCharacterPreset(UMetaHumanCharacter* InCharacterPreset) override;
	//~End UMetaHumanCharacterEditorMeshBlendTool interface

protected:
	//~Begin UMetaHumanCharacterEditorMeshEditingTool interface
	virtual void InitStateChangeTransactor() override;
	virtual const FText GetDescription() const override;
	virtual const FText GetCommandChangeDescription() const override;
	virtual const FText GetCommandChangeIntermediateDescription() const override;
	virtual TArray<FVector3f> GetManipulatorPositions() override;
	//~End UMetaHumanCharacterEditorMeshEditingTool interface

	//~Begin UMetaHumanCharacterEditorMeshBlendTool interface
	virtual TArray<FVector3f> BlendPresets(int32 InManipulatorIndex, const TArray<float>& Weights);
	//~End UMetaHumanCharacterEditorMeshBlendTool interface

private:
	/** Holds the face states of the presets. */
	TArray<TSharedPtr<const FMetaHumanCharacterIdentity::FState>> PresetStates;
};