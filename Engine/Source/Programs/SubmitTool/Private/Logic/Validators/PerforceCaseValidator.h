// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Logic/Validators/ValidatorBaseAsync.h"

namespace SubmitToolParseConstants
{
	const FString PerforceCaseValidator = TEXT("PerforceCaseValidator");
}

class FPerforceCaseValidator : public FValidatorBaseAsync
{
public:
	using FValidatorBaseAsync::FValidatorBaseAsync;

	virtual void StartAsyncWork(const FString& CLDescription, const TArray<FSCFileRef>& FilteredFilesInCL, const TArray<const FTag*>& Tags) override;
	virtual const FString& GetValidatorTypeName() const override { return SubmitToolParseConstants::PerforceCaseValidator; }

private:
	struct FDepotPath
	{
		FString Path;
		int32 StreamRootLevels;
	};

	bool DoWork(const TArray<FDepotPath>& InNewPaths, const TArray<FDepotPath>& InExistingPaths, const UE::Tasks::FCancellationToken& InCancellationToken);
};
