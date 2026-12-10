// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Debug/DebugDrawComponent.h"
#include "LiveDebugViewResult.h"

#include "LiveDebugViewShapeComponent.generated.h"

/**
 * Draws Live Debug View world shapes through a scene proxy, which renders in Development and Test builds alike (DrawDebug*
 * is compiled out of Test). Holds the latest shapes and rebuilds its proxy only when they change.
 */
UCLASS(NotBlueprintable, Transient)
class ULiveDebugViewShapeComponent : public UDebugDrawComponent
{
	GENERATED_BODY()

public:
	ULiveDebugViewShapeComponent();

	/** Shapes to draw from now on, replacing the previous ones. Text shapes are ignored; the canvas draws them. */
	void SetShapes(TArray<UE::LiveDebugView::FShape>&& InShapes);

	bool HasShapes() const;

protected:
	virtual FDebugRenderSceneProxy* CreateDebugSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;

private:
	TArray<UE::LiveDebugView::FShape> Shapes;
};
