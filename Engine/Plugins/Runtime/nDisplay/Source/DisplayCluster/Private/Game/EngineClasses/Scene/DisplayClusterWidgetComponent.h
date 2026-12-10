// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/WidgetComponent.h"

#include "DisplayClusterWidgetComponent.generated.h"

/**
 * Extend the widget component to optimize when the widget is initialized and released.
 */
UCLASS(transient, NotBlueprintable, NotBlueprintType)
class UDisplayClusterWidgetComponent final : public UWidgetComponent
{
	GENERATED_BODY()
public:
	UDisplayClusterWidgetComponent();
	virtual ~UDisplayClusterWidgetComponent() override;

	void SetWidgetScale(float NewValue);
	float GetWidgetScale() const { return WidgetScale; }
private:
	virtual void OnRegister() override;
	virtual void OnUnregister() override;

	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;

#if WITH_EDITOR
	void OnWorldCleanup(UWorld* InWorld, bool bSessionEnded, bool bCleanupResources);
#endif

private:
	float WidgetScale = 1.f;
};
