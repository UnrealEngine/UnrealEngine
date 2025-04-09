// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InteractiveToolBuilder.h"
#include "MetaHumanCharacterEditorMeshEditingTools.h"
#include "MetaHumanCharacterEditorSubTools.h"
#include "BaseTools/SingleTargetWithSelectionTool.h"
#include "MetaHumanCharacterBodyIdentity.h"

#include "MetaHumanCharacterEditorBodyEditingTools.generated.h"

UENUM()
enum class EMetaHumanCharacterBodyEditingTool : uint8
{
	Model,
	Blend,
	Legacy
};

UCLASS()
class UMetaHumanCharacterEditorBodyToolBuilder : public UInteractiveToolWithToolTargetsBuilder
{
	GENERATED_BODY()

public:

	//~Begin UInteractiveToolWithToolTargetsBuilder interface
	virtual bool CanBuildTool(const FToolBuilderState& InSceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& InSceneState) const override;
	//~End UInteractiveToolWithToolTargetsBuilder interface

	UPROPERTY()
	EMetaHumanCharacterBodyEditingTool ToolType = EMetaHumanCharacterBodyEditingTool::Blend;

protected:

	//~Begin UInteractiveToolWithToolTargetsBuilder interface
	virtual const FToolTargetTypeRequirements& GetTargetRequirements() const override;
	//~End UInteractiveToolWithToolTargetsBuilder interface
};

UCLASS(Abstract)
class UMetaHumanCharacterBodyModelSubToolBase : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:
	virtual void SetEnabled(bool bInIsEnabled) {};
};


struct FMetaHumanCharacterBodyConstraintItem
{
	FName Name;
	bool bIsActive = false;
	float TargetMeasurement = 100.0f;
	float ActualMeasurement = 100.0f;
	float MinMeasurement = 0.0f;
	float MaxMeasurement = 200.0f;
};

using FMetaHumanCharacterBodyConstraintItemPtr = TSharedPtr<FMetaHumanCharacterBodyConstraintItem>;


UCLASS()
class UMetaHumanCharacterParametricBodyProperties : public UMetaHumanCharacterBodyModelSubToolBase
{
	GENERATED_BODY()

public:
	virtual void SetEnabled(bool bInIsEnabled) override;

	void OnConstraintItemsChanged(bool bInCommitChange);

	TArray<FMetaHumanCharacterBodyConstraintItemPtr> GetConstraintItems(const TArray<FName>& ConstraintNames);
	void OnBodyStateChanged();
	void UpdateMeasurements();

	UPROPERTY(Transient)
	bool bShowMeasurements = true;

	TArray<FMetaHumanCharacterBodyConstraintItemPtr> BodyConstraintItems;
	TArray<TArray<FVector>> ActiveContours;
	TSharedPtr<FMetaHumanCharacterBodyIdentity::FState> PreviousBodyState;
};

UCLASS()
class UMetaHumanCharacterFixedCompatibilityBodyProperties : public UMetaHumanCharacterBodyModelSubToolBase
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, Category = "Test")
	bool bFixedProperty = true;
};

UCLASS()
class UMetaHumanCharacterEditorBodyModelTool : public UMetaHumanCharacterEditorToolWithSubTools
{
	GENERATED_BODY()

public:

	//~Begin UInteractiveTool interface
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType InShutdownType) override;

	virtual void Render(IToolsContextRenderAPI* RenderAPI) override;
	//~End UInteractiveTool interface

	void SetEnabledSubTool(UMetaHumanCharacterBodyModelSubToolBase* InSubTool, bool bInEnabled);

private:
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterParametricBodyProperties> ParametricBodyProperties;
	
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterFixedCompatibilityBodyProperties> FixedCompatibilityBodyProperties;
};

UENUM()
enum class EMetaHumanCharacterLegacyBodyToolHeight : uint8
{
	Short,
	Average,
	Tall
};

/**
 * Body types per height Gender_BMI
 */

UENUM()
enum class EMetaHumanCharacterLegacyBodyToolType : uint8
{
	F_NRW,
	F_OVW,
	F_UNW,
	M_NRW,
	M_OVW,
	M_UNW,
};

UCLASS()
class UMetaHumanCharacterEditorLegacyBodyToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, Category = "Body")
	EMetaHumanCharacterLegacyBodyToolHeight Height = EMetaHumanCharacterLegacyBodyToolHeight::Average;

	UPROPERTY(EditAnywhere, Category = "Body")
	EMetaHumanCharacterLegacyBodyToolType BodyType = EMetaHumanCharacterLegacyBodyToolType::F_NRW;

	int32 GetHeightIndex() const { return int32(Height); }
	
	static EMetaHumanBodyType GetMetaHumanBodyType(const UMetaHumanCharacterEditorLegacyBodyToolProperties* InLegacyBodyToolProperties);
	static int32 GetHeightFromMetaHumanBodyType(EMetaHumanBodyType InMetaHumanBodyType);
	static void SetPropertiesFromMetaHumanBodyType(EMetaHumanBodyType InMetaHumanBodyType, UMetaHumanCharacterEditorLegacyBodyToolProperties* OutLegacyBodyToolProperties);
};

/**]
 * The Legacy Body Tool allows the user to set a legacy body type as the mesh
 */
UCLASS()
class UMetaHumanCharacterEditorLegacyBodyTool : public USingleTargetWithSelectionTool
{
	GENERATED_BODY()

public:

	//~Begin UInteractiveTool interface
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType InShutdownType) override;
	
	virtual bool HasCancel() const override { return true; }
	virtual bool HasAccept() const override { return true; }
	virtual bool CanAccept() const override { return true; }
	//~End UInteractiveTool interface

private:
	// Properties of the Legacy Body Tool. These are displayed in the details panel when the tool is activated
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorLegacyBodyToolProperties> LegacyBodyProperties;

	// Reference to the MetaHumanCharacterActor being edited
	UPROPERTY()
	TObjectPtr<class UMetaHumanCharacter> MetaHumanCharacter;

	TSharedPtr<FMetaHumanCharacterBodyIdentity::FState> OriginalState;

private:
	void OnBodyTypeChanged();
};


UCLASS()
class UBodyStateChangeTransactor : public UObject, public IMeshStateChangeTransactorInterface
{
	GENERATED_BODY()

public:
	virtual FSimpleMulticastDelegate& GetStateChangedDelegate(UMetaHumanCharacter* InMetaHumanCharacter) override;
	virtual void StoreSetupState(UMetaHumanCharacter* InMetaHumanCharacter) override;

	virtual void CommitShutdownState(UInteractiveToolManager* InToolManager, UMetaHumanCharacter* InMetaHumanCharacter, EToolShutdownType InShutdownType, const FText& InCommandChangeDescription) override;
	
	virtual void StoreBeginDragState(UMetaHumanCharacter* InMetaHumanCharacter) override;
	virtual void CommitEndDragState(UInteractiveToolManager* InToolManager, UMetaHumanCharacter* InMetaHumanCharacter, const FText& InCommandChangeDescription) override;

	TSharedRef<FMetaHumanCharacterBodyIdentity::FState> GetBeginDragState() const;
	
protected:
	// Hold the original state of the character, used to undo changes on cancel
	TSharedPtr<FMetaHumanCharacterBodyIdentity::FState> OriginalState;

	// Hold the state of the character when a dragging operation begins so it can be undone while the tool is active
	TSharedPtr<FMetaHumanCharacterBodyIdentity::FState> BeginDragState;
};

UCLASS()
class UMetaHumanCharacterEditorBodyBlendToolProperties : public UMetaHumanCharacterEditorMeshBlendToolProperties
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "BlendTool")
	EBodyBlendOptions BlendOptions = EBodyBlendOptions::Both;
};

UCLASS()
class UMetaHumanCharacterEditorBodyBlendTool : public UMetaHumanCharacterEditorMeshBlendTool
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
	virtual float GetManipulatorScale() const override;
	virtual TArray<FVector3f> GetManipulatorPositions() override;
	//~End UMetaHumanCharacterEditorMeshEditingTool interface

	//~Begin UMetaHumanCharacterEditorMeshBlendTool interface
	virtual TArray<FVector3f> BlendPresets(int32 InManipulatorIndex, const TArray<float>& Weights) override;
	virtual float GetAncestryCircleRadius() const override;
	//~End UMetaHumanCharacterEditorMeshBlendTool interface

private:
	/** Holds the face states of the presets. */
	TArray<TSharedPtr<const FMetaHumanCharacterBodyIdentity::FState>> PresetStates;
};