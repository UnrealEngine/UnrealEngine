// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Dataflow/StrokeField/DataflowStrokeViews.h"

#include "SceneView.h"

void FDataflowStrokeView::Sanitize()
{
	Strokes.RemoveAll([](const FDataflowStroke& Stroke) { return !Stroke.IsValid(); });
}

namespace UE::Dataflow::StrokeField
{
	namespace Private
	{
		/**
		* Resolution the normalized view is addressed at when deprojecting.
		*
		* FSceneView::DeprojectScreenToWorld truncates its argument to whole pixels, so a 0..1 rect
		* would collapse every point onto one corner. This is large enough that the lost fraction of a
		* view is far below anything a drawing resolves, and exactly representable as a float.
		*/
		constexpr int32 DeprojectionResolution = 1 << 16;
		const FIntRect DeprojectionViewRect = FIntRect(0, 0, DeprojectionResolution, DeprojectionResolution);

		/** How far along a deprojected ray to take the position that gets projected back. */
		constexpr double ReprojectionDistance = 1000.0;
	}

	bool ProjectToViewSpace(const FMatrix& InViewProjection, const FVector& InPosition, FVector2f& OutViewPoint)
	{
		const FVector4 Clip = InViewProjection.TransformFVector4(FVector4(InPosition, 1.0));
		if (Clip.W <= UE_SMALL_NUMBER)
		{
			return false;
		}

		const double InverseW = 1.0 / Clip.W;
		OutViewPoint = FVector2f(
			float(Clip.X * InverseW * 0.5 + 0.5),
			float(0.5 - Clip.Y * InverseW * 0.5));

		return true;
	}

	void DeprojectFromViewSpace(const FMatrix& InInverseViewProjection, const FVector2f& InViewPoint,
		FVector& OutOrigin, FVector& OutDirection)
	{
		FSceneView::DeprojectScreenToWorld(FVector2D(InViewPoint) * Private::DeprojectionResolution,
			Private::DeprojectionViewRect, InInverseViewProjection, OutOrigin, OutDirection);
	}

	bool ReprojectViewPoint(const FMatrix& InFromInverseViewProjection, const FMatrix& InToViewProjection,
		const FVector2f& InViewPoint, FVector2f& OutViewPoint)
	{
		FVector Origin = FVector::ZeroVector;
		FVector Direction = FVector::ForwardVector;
		DeprojectFromViewSpace(InFromInverseViewProjection, InViewPoint, Origin, Direction);

		// Every position along the ray projects to the same point, so the distance only has to stay
		// clear of the near plane rather than match anything in the scene.
		return ProjectToViewSpace(InToViewProjection, Origin + Direction * Private::ReprojectionDistance, OutViewPoint);
	}
}
