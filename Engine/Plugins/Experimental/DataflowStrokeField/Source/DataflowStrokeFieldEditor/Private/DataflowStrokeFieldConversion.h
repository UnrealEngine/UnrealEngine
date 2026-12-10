// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Math/Matrix.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"

struct FDataflowStrokeView;

namespace UE::Doodle
{
	struct FDoodleScene;
}

namespace UE::Dataflow::StrokeField
{
	/**
	* Takes a point between Doodle's view box space and the normalized view space a stroke view is stored in.
	*/
	class FCanvasToFieldTransform
	{
	public:
		FCanvasToFieldTransform() = default;
		FCanvasToFieldTransform(FVector2f InViewBoxSize, float InInsetFraction,
			const FMatrix& InStoredViewProjection, const FMatrix& InLiveViewProjection);

		bool IsValid() const
		{
			return bValid;
		}

		/** Whether this maps the same pair of projections as another, so a stale mapping can be spotted. */
		bool HasSameProjections(const FCanvasToFieldTransform& InOther) const;

		FVector2f TransformPoint(const FVector2f& InPoint) const;
		FVector2f InverseTransformPoint(const FVector2f& InPoint) const;

		float TransformHeight(float InHeight) const;
		float InverseTransformHeight(float InHeight) const;

	private:
		FVector2f CanvasToViewport(const FVector2f& InPoint) const;
		FVector2f ViewportToCanvas(const FVector2f& InPoint) const;

		FVector2f ViewBoxSize = FVector2f::UnitVector;
		float InsetFraction = 1.0f;

		FMatrix StoredViewProjection = FMatrix::Identity;
		FMatrix InverseStoredViewProjection = FMatrix::Identity;
		FMatrix LiveViewProjection = FMatrix::Identity;
		FMatrix InverseLiveViewProjection = FMatrix::Identity;

		/** Vertical length scale from canvas to stored space, measured once at the centre of the view. */
		float HeightScale = 1.0f;

		bool bValid = false;
	};

	/**
	* Copy the drawing out of a doodle scene and onto a stroke view, leaving the view's camera and sampling settings untouched.
	* Stroke scales are multiples of the brush size, which is the closest thing Doodle records to pen pressure, so they become the point weights.
	* Free lines become open strokes and lassos become closed ones.
	* Applying the transform here keeps the view box size, the overlay inset and the viewport's current shape out of the persisted data.
	* OutPrimitiveIds, when given, receives the Doodle primitive id of each stroke, in the same order as OutView.Strokes.
	*/
	void ConvertSceneToView(const UE::Doodle::FDoodleScene& InScene, const FCanvasToFieldTransform& InCanvasToField, FDataflowStrokeView& OutView,
		TArray<FGuid>* OutPrimitiveIds = nullptr);
}
