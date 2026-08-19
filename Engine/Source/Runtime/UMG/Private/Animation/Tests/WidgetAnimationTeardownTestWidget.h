// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"

#include "WidgetAnimationTeardownTestWidget.generated.h"

// Test-only widget that exposes the protected animation-teardown entry points so a headless
// automation test can drive them directly.
UCLASS(MinimalAPI)
class UWidgetAnimationTeardownTestWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	void ReleaseAnimationData() { DisableAnimations(); }
	void TearDownAllAnimations() { TearDownAnimations(); }
};
