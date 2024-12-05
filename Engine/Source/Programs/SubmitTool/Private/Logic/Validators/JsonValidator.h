// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ValidatorBase.h"
#include "Tasks/Task.h"

class FJsonValidator final : public FValidatorBase
{
public:
	FJsonValidator(const FName& InNameId, const FSubmitToolParameters& InParameters, TSharedRef<FSubmitToolServiceProvider> InServiceProvider, const FString& InDefinition);
	virtual bool Validate(const FString& InCLDescription, const TArray<FSourceControlStateRef>& InFilteredFilesInCL, const TArray<const FTag*>& InTags) override;

	virtual const FString& GetValidatorTypeName() const override
	{
		return SubmitToolParseConstants::JsonValidator;
	}
protected:
	virtual void ParseDefinition(const FString& InDefinition) override;

private:
	virtual void Tick(float InDeltaTime) override;
	virtual void StopInternalValidations() override;

	bool HasWorkPending() const;

	struct FJob
	{
		UE::Tasks::TTask<bool> Task;
		UE::Tasks::FCancellationToken CancelToken;
	};

	TUniquePtr<FJob> CurrentJob;

};
