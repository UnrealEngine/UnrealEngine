// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "DoodleView.h"
#include "Input/DoodleSlateStylusInputEventHandler.h"
#include "Layout/Geometry.h"
#include "Math/Vector2D.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

class SWidget;

namespace UE::Doodle
{

enum class EStylusStrokePhase : uint8
{
	/** The pen touched the surface, beginning the stroke */
	Began,
	/** The pen moved while touching the surface */
	Moved,
	/** The pen left the surface, closing the stroke */
	Ended,
};

class FStylusStrokeSource
{
public:
	/**
	 * Registers the window the given widget lives in, releasing the window registered before it.
	 * Does nothing if the window is already registered.
	 * NOTE: Drawing across a change of window is not supported.
	 */
	void EnsureRegistered(TSharedRef<const SWidget> InWidget);

	/** Processes the queued packets, invoking the callable with the phase and the point on the packet. */
	void ProcessPackets(const FGeometry& InPaintGeometry, TFunctionRef<void(EStylusStrokePhase, FVector2f)> InCallable);

	/** Marks the stroke as active */
	void BeginStroke();

	bool IsStrokeActive() const
	{
		return bStrokeActive;
	}

	bool HasStrokePoints() const
	{
		return !StrokePoints.IsEmpty();
	}

	/** Hands over the positions accumulated since the last call, oldest first, mapped through the given transform */
	TArray<FVector2f> TakePoints(const FViewTransform& InViewTransform);

	/** Clears the points accumulated so far without ending the stroke */
	void ClearPoints();

	/** Determines whether a window is registered */
	bool IsRegistered() const;

private:
	/** Drops the stroke in progress along with the transitions it was derived from */
	void ResetStroke();

	/** Event handler that receives the packets */
	FStylusInputEventHandler EventHandler;

	/** Points the pen passed through since the last take, in the local space of the geometry last processed */
	TArray<FVector2f> StrokePoints;

	/** Whether the last packet polled had the pen on the surface. */
	bool bTouchingSurface = false;

	/** Whether the stroke is currently active */
	bool bStrokeActive = false;
};

} // UE::Doodle
