// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"

#include "VisualizerViewportOverlayContext.generated.h"

class SWidget;

/** Which viewport an overlay widget lives on. */
UENUM()
enum class EVisualizerOverlayHostPolicy : uint8
{
	Pinned,
	FollowCursor
};

/**
 * Abstraction to put widgets over the viewport without knowing the viewport.
 */
UCLASS(MinimalAPI, Transient)
class UVisualizerViewportOverlayContext : public UObject
{
	GENERATED_BODY()

public:
	virtual void AddOverlayWidget(const TSharedRef<SWidget>& InWidget, int32 InZOrder = INDEX_NONE, EVisualizerOverlayHostPolicy InPolicy = EVisualizerOverlayHostPolicy::Pinned) {}
	virtual void RemoveOverlayWidget(const TSharedRef<SWidget>& InWidget) {}
};