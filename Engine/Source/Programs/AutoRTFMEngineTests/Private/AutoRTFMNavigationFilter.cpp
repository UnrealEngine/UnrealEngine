// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFMNavigationFilter.h"

#include "NavAreas/NavArea_Obstacle.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AutoRTFMNavigationFilter)

UAutoRTFMNavigationFilter::UAutoRTFMNavigationFilter(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	FNavigationFilterArea& Area = Areas.AddDefaulted_GetRef();
	Area.AreaClass = UNavArea_Obstacle::StaticClass();
	Area.bOverrideTravelCost = true;
	Area.TravelCostOverride = 25.f;
}

