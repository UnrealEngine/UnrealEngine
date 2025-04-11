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
	Reset,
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
	EMetaHumanCharacterFaceEditingTool ToolType = EMetaHumanCharacterFaceEditingTool::Reset;

protected:

	//~Begin UInteractiveToolWithToolTargetsBuilder interface
	virtual const FToolTargetTypeRequirements& GetTargetRequirements() const override;
	//~End UInteractiveToolWithToolTargetsBuilder interface
};


UCLASS()
class UMetaHumanCharacterEditorResetTool : public USingleSelectionTool
{
	GENERATED_BODY()

public:
	//~Begin USingleTargetWithSelectionTool interface
	virtual void Setup() override;
	//virtual void Shutdown(EToolShutdownType InShutdownType) override;

	virtual bool HasCancel() const { return true; }
	virtual bool HasAccept() const { return true; }
	virtual bool CanAccept() const { return true; }
	//~End USingleTargetWithSelectionTool interface#

	/**
	 * Resets the character face to the average face.
	 */
	void Reset();

private:

	// Hold the original state of the character, used to undo changes on cancel
	TSharedPtr<FMetaHumanCharacterIdentity::FState> OriginalState;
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
	virtual bool HitTest(const FRay& InRay, FHitResult& OutHit) override;
	virtual void OnTick(float InDeltaTime) override;
	virtual void OnBeginDrag(const FRay& InRay) override;
	virtual void OnUpdateDrag(const FRay& InRay) override;
	virtual void OnEndDrag(const FRay& InRay) override;
	virtual void OnCancelDrag() override;
	//~End UMetaHumanCharacterEditorMeshEditingTool interface

private:
	// Saves the current hit if a ray intersects the base mesh
	int32 HitVertexID = -1;
	FVector HitVertex;
	FVector HitNormal;

	// Flag whether Ctrl was pressed during when a dragging operation started
	// This is used to enter the add/remove landmark mode
	bool CtrlToggledOnBeginDrag;

	TArray<FVector3f> DebugVertices;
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
	void UpdateFaceBlendToolProperties(TWeakObjectPtr<UInteractiveToolManager> ToolManager, const FMetaHumanCharacterFaceEvaluationSettings& FaceEvaluationSettings);

private:
	/** Holds the face states of the presets. */
	TArray<TSharedPtr<const FMetaHumanCharacterIdentity::FState>> PresetStates;

	/** Keep track of previously set face evaluation settings */
	FMetaHumanCharacterFaceEvaluationSettings PreviousFaceEvaluationSettings;
};