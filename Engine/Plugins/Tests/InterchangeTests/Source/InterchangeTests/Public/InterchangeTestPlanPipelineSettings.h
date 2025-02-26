// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Delegates/DelegateCombinations.h"
#include "InterchangeTestPlanPipelineSettings.generated.h"

class UInterchangeImportTestStepBase;
class UInterchangePipelineBase;

USTRUCT(BlueprintType)
struct FInterchangeTestPlanPipelineSettings
{
	GENERATED_BODY()
public:
	void UpdatePipelines(const TArray<UInterchangePipelineBase*>& InPipelines);
	
	void ClearPipelines();

	INTERCHANGETESTS_API bool IsUsingOverridePipelineStack() const;

	INTERCHANGETESTS_API bool IsUsingModifiedSettings() const;

	INTERCHANGETESTS_API bool CanEditPipelineSettings() const;

public:
	/** Referenced Test Step */
	UPROPERTY(EditAnywhere, Instanced, Category=General)
	TArray<TObjectPtr<UInterchangePipelineBase>> CustomPipelines;

	UPROPERTY()
	TObjectPtr<UInterchangeImportTestStepBase> ParentTestStep;
};

DECLARE_DELEGATE_OneParam(FOnBoolValueChanged, bool)
DECLARE_DELEGATE_RetVal(bool, FShouldValueChangeShowMessageBox)

USTRUCT(BlueprintType)
struct FInterchangeImportIntoLevelBoolean
{
	GENERATED_BODY()

public:
	FInterchangeImportIntoLevelBoolean();
	FInterchangeImportIntoLevelBoolean(bool InValue);

	INTERCHANGETESTS_API bool GetValue() const;
	INTERCHANGETESTS_API bool& GetMutableValue();

	INTERCHANGETESTS_API void SetValue(bool bNewValue);
	
	UPROPERTY()
	FText MessageBoxTitle;

	UPROPERTY()
	FText MessageBoxText;

	UPROPERTY()
	FString MessageBoxShowDialogINISetting;

	/** Fired off when a different value is assigned through SetValue */
	FOnBoolValueChanged OnValueChanged;

	/** Fired off in the UI when the value is about to change to check if the change requires showing message box. */
	FShouldValueChangeShowMessageBox ShouldValueChangeShowMessageBox;

private:
	UPROPERTY()
	bool bImportIntoLevel = false;
};