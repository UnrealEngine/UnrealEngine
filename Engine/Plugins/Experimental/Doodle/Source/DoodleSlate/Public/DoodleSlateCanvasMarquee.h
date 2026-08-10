// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/MathFwd.h"
#include "Math/Vector2D.h"

class FSlateWindowElementList;
struct FGeometry;

namespace UE::Doodle
{

/** Contains generic marquee logic */
struct FSlateCanvasMarquee
{
	bool IsActive() const
	{
		return bActive;
	}

	/** Called to start a marquee drag */
	void Start(FVector2f InPoint);

	/** Update the marquee's end point */
	void Update(FVector2f InPoint);

	/** Paints the marquee border */
	void Paint(const FGeometry& InAllottedGeometry, FSlateWindowElementList& OutDrawElements, uint32 InLayerId) const;

	/** Make a box 2d from the current marquee */
	FBox2f MakeBox() const;

	/** Finishes the marquee (sets it inactive) */
	void End();

private:
	/** Starting point of the marquee. Only set at Start() */
	FVector2f StartPoint;

	/** End point of the marquee. Changes every Update() call */
	FVector2f EndPoint;

	/** Determines whether the marquee is currently active */
	bool bActive = false;
};

} // UE::Doodle
