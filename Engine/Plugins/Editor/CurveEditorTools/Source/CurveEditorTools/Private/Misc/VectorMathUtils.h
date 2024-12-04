// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/MathFwd.h"

namespace UE::CurveEditorTools
{
	/** @return Whether Point is in the triangle spanned by the input vertices. */
	bool IsPointInTriangle(const FVector2D& Point, const FVector2D& Vertex1, const FVector2D& Vertex2, const FVector2D& Vertex3);
	/** @return Makes a smaller quad in the same shape but with the edges moved inside by InsetAmount. */
	void InsetQuadBy(FVector2D& A, FVector2D& B, FVector2D& C, FVector2D& D, float InsetAmount);
}
