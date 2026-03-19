// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Commands/ECACommand.h"

class UEnvQueryOption;
class UEnvQueryGenerator;
class UEnvQueryTest;

/**
 * Get full structure of an Environment Query (EQS) asset
 */
class FECACommand_GetEQSInfo : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("get_eqs_info"); }
	virtual FString GetDescription() const override
	{
		return TEXT("Get the full structure of an Environment Query (EQS) asset including "
			"generators, tests, scoring equations, filter settings, and test ordering. "
			"Returns structured JSON with human-readable descriptions.");
	}
	virtual FString GetCategory() const override { return TEXT("AI"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("asset_path"), TEXT("string"), TEXT("Content path to the EQS asset (e.g., /Game/AI/EQS_FindCover)"), true },
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;

private:
	TSharedPtr<FJsonObject> SerializeOption(const UEnvQueryOption* Option) const;
	TSharedPtr<FJsonObject> SerializeGenerator(const UEnvQueryGenerator* Generator) const;
	TSharedPtr<FJsonObject> SerializeTest(const UEnvQueryTest* Test) const;
};
