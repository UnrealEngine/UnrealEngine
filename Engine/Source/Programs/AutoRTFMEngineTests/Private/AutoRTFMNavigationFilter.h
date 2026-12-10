// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NavFilters/NavigationQueryFilter.h"
#include "AutoRTFMNavigationFilter.generated.h"

/** Overrides obstacle-area costs for the navigation transaction tests. */
UCLASS()
class UAutoRTFMNavigationFilter : public UNavigationQueryFilter
{
	GENERATED_BODY()

public:
	UAutoRTFMNavigationFilter(const FObjectInitializer& ObjectInitializer);
};

