// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IAssetStatusContributor.h"

class FDefaultAssetStatusContributor : public IAssetStatusContributor
{
public:
	TOptional<FContributorAssetStatusInfo> GetState(const FString& InFile) override;
};
