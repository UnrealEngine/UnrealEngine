// Copyright Epic Games, Inc. All Rights Reserved.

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

