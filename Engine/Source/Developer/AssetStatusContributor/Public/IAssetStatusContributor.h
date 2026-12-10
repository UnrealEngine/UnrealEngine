// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Textures/SlateIcon.h"
#include "Features/IModularFeature.h"

struct FContributorAssetStatusInfo
{
public:
	FSlateIcon Icon;
	FText Tooltip;
};

class IAssetStatusContributor : public IModularFeature
{
public:
	virtual ~IAssetStatusContributor() = default;

	virtual TOptional<FContributorAssetStatusInfo> GetState( const FString& InFile) = 0;

	virtual bool IsValid() { return true; }
};