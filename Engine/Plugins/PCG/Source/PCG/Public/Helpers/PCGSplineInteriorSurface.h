// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Vector.h"
#include "Templates/SharedPointer.h"

#include "PCGSplineInteriorSurface.generated.h"

/** Determines how the height of the surface spanning the border of a closed spline is computed. */
UENUM()
enum class EPCGSplineInteriorSurfaceProjectionMethod : uint8
{
	InverseDistanceWeighting UMETA(DisplayName = "Inverse Distance Weighting (Legacy)", Tooltip = "Averages the heights of the border samples, weighted by the inverse of their squared distance."),
	MeanValueCoordinates UMETA(Tooltip = "Interpolates the heights along the border polygon with mean value coordinates. The surface spans the border smoothly, like a membrane under tension."),
	MinimalSurface UMETA(Tooltip = "Solves for the surface of least area spanning the border, like a soap film. Gives the tightest surface, most visibly on borders with steep height changes. The cost of the solve does not depend on the number of points, so this is the most expensive method for a few points and becomes the cheapest one as the number of points grows.")
};

/** Height field of the surface spanning the border of a closed spline, seen top-down. */
class FPCGSplineInteriorSurface
{
public:
	/** Builds the surface from the ordered points of the closed border polygon. */
	PCG_API void Initialize(TConstArrayView<FVector> InBorderPoints, EPCGSplineInteriorSurfaceProjectionMethod InMethod);

	/** Discards the built surface. */
	void Reset() { State.Reset(); }

	/** True if the surface has been built. */
	bool IsInitialized() const { return State.IsValid(); }

	/** Returns the height of the surface at the given location, using only its XY components. */
	PCG_API FVector::FReal GetHeight(const FVector& InLocation) const;

	/** Method the surface uses. */
	PCG_API EPCGSplineInteriorSurfaceProjectionMethod GetMethod() const;

private:
	struct FState;

	/** The built surface. It is never modified once built and is shared between copies, so copying a surface is cheap and a built surface can be queried from any thread. */
	TSharedPtr<const FState> State;
};
