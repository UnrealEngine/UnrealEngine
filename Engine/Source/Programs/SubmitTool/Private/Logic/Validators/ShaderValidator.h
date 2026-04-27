// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logic/Validators/ValidatorBaseAsync.h"

namespace SubmitToolParseConstants
{
	const FString ShaderValidator = TEXT("ShaderValidator");
}

class FShaderValidator final : public FValidatorBaseAsync
{
public:		
	FShaderValidator(const FName& InNameId, const FSubmitToolParameters& InParameters, TSharedRef<FSubmitToolServiceProvider> InServiceProvider, const FString& InDefinition);
	virtual ~FShaderValidator() = default;

	virtual void StartAsyncWork(const FString& InCLDescription, const TArray<FSCFileRef>& InFilteredFilesInCL, const TArray<const FTag*>& InTags) override;

	virtual const FString& GetValidatorTypeName() const override
	{
		return SubmitToolParseConstants::ShaderValidator;
	}
};
