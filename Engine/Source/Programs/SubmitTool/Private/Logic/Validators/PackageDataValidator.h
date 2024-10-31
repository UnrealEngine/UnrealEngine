// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ValidatorBase.h"

#include "ISourceControlChangelistState.h"
#include "Tasks/Task.h"

class FPackageDataValidator final : public FValidatorBase
{
public:
	using FValidatorBase::FValidatorBase;

	FPackageDataValidator(const FName& InNameId, const FSubmitToolParameters& InParameters, TSharedRef<FSubmitToolServiceProvider> InServiceProvider, const FString& InDefinition);
	virtual ~FPackageDataValidator() = default;

private:

	virtual void ParseDefinition(const FString& InDefinition) override;

	virtual bool Validate(const FString& InCLDescription, const TArray<FSourceControlStateRef>& InFilteredFilesInCL, const TArray<const FTag*>& InTags) override;
	virtual void Tick(float InDeltaTime) override;
	virtual void StopInternalValidations() override;

	virtual const FString& GetValidatorTypeName() const override
	{
		return SubmitToolParseConstants::PackageDataValidator;
	}

	bool HasWorkPending() const;

	void CheckForVirtualizedContent(const TArray<FSourceControlStateRef>& InFilteredFilesInCL);

	struct FJob
	{
		UE::Tasks::TTask<bool> Task;
		UE::Tasks::FCancellationToken CancelToken;
	};

	TArray<TUniquePtr<FJob>> CurrentJobs;
};
