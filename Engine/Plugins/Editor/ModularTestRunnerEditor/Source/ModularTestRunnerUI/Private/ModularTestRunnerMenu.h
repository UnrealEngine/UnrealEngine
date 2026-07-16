// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

#if WITH_MODULAR_TEST_RUNNER

class FTestItemBase;

class FModularTestRunnerMenu
{
public:
	DECLARE_DELEGATE_OneParam(FOnMountPlugins, const TArray<TSharedPtr<FTestItemBase>>&);

	static TSharedPtr<SWidget> BuildMenuForItem(const TSharedRef<FTestItemBase>& Item, const TArray<TSharedPtr<FTestItemBase>>& MountableSelection, const FOnMountPlugins& OnMountPlugins);
};

#endif
