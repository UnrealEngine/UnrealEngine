// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InteractiveToolBuilder.h"
#include "BaseTools/SingleTargetWithSelectionTool.h"
#include "MetaHumanCharacterBodyIdentity.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"

#include "MetaHumanCharacterEditorBodyEditingTools.generated.h"

UENUM()
enum class EMetaHumanCharacterBodyEditingTool : uint8
{
	Fit,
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
	EMetaHumanCharacterBodyEditingTool ToolType = EMetaHumanCharacterBodyEditingTool::Fit;

protected:

	//~Begin UInteractiveToolWithToolTargetsBuilder interface
	virtual const FToolTargetTypeRequirements& GetTargetRequirements() const override;
	//~End UInteractiveToolWithToolTargetsBuilder interface
};

USTRUCT()
struct FMetaHumanCharacterBodyConstraintProperties
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "Body")
	FName Name;
	
	UPROPERTY(EditAnywhere, Category = "Body")
	bool bIsActive = false;
	
	UPROPERTY(EditAnywhere, Category = "Body")
	float TargetMeasurement = 100.0f;

	UPROPERTY(EditAnywhere, Category = "Body")
	float ActualMeasurement = 100.0f;

	UPROPERTY(EditAnywhere, Category = "Body")
	float MinMeasurement = 0.0f;
	
	UPROPERTY(EditAnywhere, Category = "Body")
	float MaxMeasurement = 200.0f;

	bool operator==(const FMetaHumanCharacterBodyConstraintProperties& Other) const
	{
		return Name == Other.Name && bIsActive == Other.bIsActive && TargetMeasurement == Other.TargetMeasurement;
	}
};

UCLASS()
class UMetaHumanCharacterEditorBodyFitToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, Category = "Body")
	TArray<FMetaHumanCharacterBodyConstraintProperties> BodyConstraints;
};

class FMetaHumanCharacterBodyConstraintsRunner : public FRunnable
{
public:
	FMetaHumanCharacterBodyConstraintsRunner(UMetaHumanCharacterEditorBodyFitTool* InBodyFitTool, TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> InOriginalState);

	void StartThread();

	void EvaluateBodyConstraints(const TArray<FMetaHumanCharacterBodyConstraint>& InBodyConstraints);

	virtual uint32 Run() override;
	virtual void Stop() override;

private:
	std::atomic<bool> bIsRunning = false;
	TUniquePtr<FRunnableThread> Thread;

	TQueue<TArray<FMetaHumanCharacterBodyConstraint>> EvaluationQueue;
	TWeakObjectPtr<UMetaHumanCharacterEditorBodyFitTool> BodyFitTool;
	TSharedRef<FMetaHumanCharacterBodyIdentity::FState> WorkingState;
};

/**
 * The Body Fit Tool allows the user to edit body constraints to fit a body to
 */
UCLASS()
class UMetaHumanCharacterEditorBodyFitTool : public USingleTargetWithSelectionTool
{
	GENERATED_BODY()

public:

	//~Begin UInteractiveTool interface
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType InShutdownType) override;
	
	virtual bool HasCancel() const override { return true; }
	virtual bool HasAccept() const override { return true; }
	virtual bool CanAccept() const override { return true; }

	virtual void Render(IToolsContextRenderAPI* RenderAPI) override;
	//~End UInteractiveTool interface

protected:
	// Properties of the Body Tool. These are displayed in the details panel when the tool is activated
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorBodyFitToolProperties> BodyProperties;

	// Reference to the MetaHumanCharacterActor being edited
	UPROPERTY()
	TObjectPtr<class UMetaHumanCharacter> MetaHumanCharacter;

	TSharedPtr<FMetaHumanCharacterBodyIdentity::FState> OriginalState;

private:
	void OnBodyConstraintsChanged(const TArray<FMetaHumanCharacterBodyConstraintProperties>& InBodyConstraints);
	void OnBodyConstraintEvaluationComplete(TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> InNewBodyState);
	void UpdateActiveContours();

	TUniquePtr<FMetaHumanCharacterBodyConstraintsRunner> BodyConstraintsRunner;
	friend FMetaHumanCharacterBodyConstraintsRunner;

	TArray<TArray<FVector>> ActiveContours;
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