// Copyright Epic Games, Inc. All Rights Reserved.
#include "InterchangeTestPlanPipelineSettings.h"
#include "InterchangeImportTestStepImport.h"
#include "InterchangePipelineBase.h"
#include "ScopedTransaction.h"

void FInterchangeTestPlanPipelineSettings::UpdatePipelines(const TArray<UInterchangePipelineBase*>& InPipelines)
{
	if (ensure(ParentTestStep))
	{
		FScopedTransaction ScopedTransaction(NSLOCTEXT("InterchangeTestPlanPipelineSettings", "UpdatePipelineSettings", "Update Pipeline Settings"));
		ParentTestStep->Modify();
		CustomPipelines.Empty(InPipelines.Num());
		for (const UInterchangePipelineBase* Pipeline : InPipelines)
		{
			CustomPipelines.Emplace(DuplicateObject<UInterchangePipelineBase>(Pipeline, ParentTestStep->GetOuter()));
		}
	}
}

void FInterchangeTestPlanPipelineSettings::ClearPipelines()
{
	if (ensure(ParentTestStep))
	{
		FScopedTransaction ScopedTransaction(NSLOCTEXT("InterchangeTestPlanPipelineSettings", "ClearPipelineSettings", "Clear Pipeline Settings"));
		ParentTestStep->Modify();
		CustomPipelines.Empty();
	}
}

bool FInterchangeTestPlanPipelineSettings::IsUsingOverridePipelineStack() const
{
	if (UInterchangeImportTestStepImport* StepImport = Cast<UInterchangeImportTestStepImport>(ParentTestStep))
	{
		return StepImport->bUseOverridePipelineStack;
	}
	return false;
}

bool FInterchangeTestPlanPipelineSettings::IsUsingModifiedSettings() const
{
	if (UInterchangeImportTestStepImport* StepImport = Cast<UInterchangeImportTestStepImport>(ParentTestStep))
	{
		if (StepImport->bUseOverridePipelineStack)
		{
			return !StepImport->PipelineStack.IsEmpty();
		}
	}

	return !CustomPipelines.IsEmpty();
}

bool FInterchangeTestPlanPipelineSettings::CanEditPipelineSettings() const
{
	if (ParentTestStep)
	{
		return ParentTestStep->CanEditPipelineSettings();
	}

	return false;
}