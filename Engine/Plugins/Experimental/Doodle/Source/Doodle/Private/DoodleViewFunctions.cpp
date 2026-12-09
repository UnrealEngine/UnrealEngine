// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DoodleViewFunctions.h"
#include "DoodleScene.h"
#include "DoodleSceneFunctions.h"
#include "DoodleView.h"
#include "Misc/Zip.h"
#include "Primitives/DoodleSceneTransform.h"
#include "Templates/Function.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

/** Copies the source erasers into the target, passing their points, vectors and brush sizes through the given functions. The points function transforms a whole array in place. */
void TransformErasers(FDoodleErasers& OutTarget, const FDoodleErasers& InSource, TFunctionRef<void(TArrayView<FVector2f>)> InTransformPoints, TFunctionRef<FVector2f(FVector2f)> InTransformVector, TFunctionRef<float(float)> InTransformScalar)
{
	OutTarget = InSource;

	auto TransformVectors = [&InTransformVector](TArrayView<FVector2f> InOutVectors)
		{
			for (FVector2f& Vector : InOutVectors)
			{
				Vector = InTransformVector(Vector);
			}
		};

	auto TransformScalars = [&InTransformScalar](TArrayView<float> InOutScalars)
		{
			for (float& Scalar : InOutScalars)
			{
				Scalar = InTransformScalar(Scalar);
			}
		};

	InTransformPoints(OutTarget.Lines.GetAllPointsMutable());
	InTransformPoints(OutTarget.FreeLines.GetAllPointsMutable());
	InTransformPoints(OutTarget.Lassos.GetAllPointsMutable());
	InTransformPoints(OutTarget.Ellipses.GetCentersMutable());
	InTransformPoints(OutTarget.Rectangles.GetPointsMutable());
	InTransformPoints(OutTarget.Triangles.GetAllPointsMutable());

	TransformVectors(OutTarget.Ellipses.GetRadiiMutable());
	TransformVectors(OutTarget.Rectangles.GetSizesMutable());

	// A placement's offset is subtracted from the eraser's points, so it transforms as a vector
	TransformVectors(OutTarget.Lines.GetPlacementsMutable().GetPrimitiveOffsetsMutable());
	TransformVectors(OutTarget.FreeLines.GetPlacementsMutable().GetPrimitiveOffsetsMutable());
	TransformVectors(OutTarget.Lassos.GetPlacementsMutable().GetPrimitiveOffsetsMutable());
	TransformVectors(OutTarget.Ellipses.GetPlacementsMutable().GetPrimitiveOffsetsMutable());
	TransformVectors(OutTarget.Rectangles.GetPlacementsMutable().GetPrimitiveOffsetsMutable());
	TransformVectors(OutTarget.Triangles.GetPlacementsMutable().GetPrimitiveOffsetsMutable());

	TransformScalars(OutTarget.Lines.GetBrushSizesMutable());
	TransformScalars(OutTarget.FreeLines.GetBrushSizesMutable());
	TransformScalars(OutTarget.Lassos.GetBrushSizesMutable());
	TransformScalars(OutTarget.Ellipses.GetBrushSizesMutable());
	TransformScalars(OutTarget.Rectangles.GetBrushSizesMutable());
	TransformScalars(OutTarget.Triangles.GetBrushSizesMutable());
}

} // Anonymous namespace
} // Private

void ViewTransformScene(FDoodleScene& OutTarget, const FDoodleScene& InSource, const FViewTransform& InViewTransform, bool bInParallel)
{
	if (OutTarget.GetGeometryChangeId() != InSource.GetGeometryChangeId() || !ensure(GetPrimitiveCount(OutTarget) == GetPrimitiveCount(InSource)))
	{
		return;
	}

	TransformScenePoints(OutTarget, InSource,
		[&InViewTransform, bInParallel](TArrayView<FVector2f> OutTargetPoints, TConstArrayView<FVector2f> InSourcePoints)
		{
			InViewTransform.TransformPoints(OutTargetPoints, InSourcePoints, bInParallel);
		});

	TransformSceneVectors(OutTarget, InSource,
		[&InViewTransform](FVector2f& OutVector, FVector2f InVector)
		{
			OutVector = InViewTransform.TransformVector(InVector);
		});

	ForEachBrushStyles(OutTarget, InSource,
		[&InViewTransform](FDoodleBrushStyles& OutStyles, const FDoodleBrushStyles& InStyles)
		{
			for (const auto& [TargetBrushSize, SourceBrushSize] : UE::Zip(OutStyles.GetBrushSizesMutable(), InStyles.GetBrushSizes()))
			{
				TargetBrushSize = InViewTransform.TransformScalar(SourceBrushSize);
			}
		});

	ViewTransformErasers(OutTarget.Erasers, InSource.Erasers, InViewTransform, bInParallel);
	ViewTransformSceneTransforms(OutTarget, InSource, InViewTransform);
}

void ViewTransformErasers(FDoodleErasers& OutTarget, const FDoodleErasers& InSource, const FViewTransform& InViewTransform, bool bInParallel)
{
	Private::TransformErasers(OutTarget, InSource,
		[&InViewTransform, bInParallel](TArrayView<FVector2f> InOutPoints)
		{
			InViewTransform.TransformPoints(InOutPoints, InOutPoints, bInParallel);
		},
		[&InViewTransform](FVector2f InVector)
		{
			return InViewTransform.TransformVector(InVector);
		},
		[&InViewTransform](float InScalar)
		{
			return InViewTransform.TransformScalar(InScalar);
		});
}

void ViewTransformSceneTransforms(FDoodleScene& OutTarget, const FDoodleScene& InSource, const FViewTransform& InViewTransform)
{
	// A scene transform's offset is a displacement vector of the built geometry
	ForEachSceneTransforms(OutTarget, InSource,
		[&InViewTransform](FDoodleSceneTransforms& OutTransforms, const FDoodleSceneTransforms& InTransforms)
		{
			for (const auto& [TargetOffset, SourceOffset] : UE::Zip(OutTransforms.GetOffsetsMutable(), InTransforms.GetOffsets()))
			{
				TargetOffset = InViewTransform.TransformVector(SourceOffset);
			}
		});
}

void ViewInverseTransformScene(FDoodleScene& OutTarget, const FDoodleScene& InSource, const FViewTransform& InViewTransform, bool bInParallel)
{
	if (OutTarget.GetGeometryChangeId() != InSource.GetGeometryChangeId() || !ensure(GetPrimitiveCount(OutTarget) == GetPrimitiveCount(InSource)))
	{
		return;
	}

	TransformScenePoints(OutTarget, InSource,
		[&InViewTransform, bInParallel](TArrayView<FVector2f> OutTargetPoints, TConstArrayView<FVector2f> InSourcePoints)
		{
			InViewTransform.InverseTransformPoints(OutTargetPoints, InSourcePoints, bInParallel);
		});

	TransformSceneVectors(OutTarget, InSource, 
		[&InViewTransform](FVector2f& OutVector, FVector2f InVector)
		{
			OutVector = InViewTransform.InverseTransformVector(InVector);
		});

	ForEachBrushStyles(OutTarget, InSource,
		[&InViewTransform](FDoodleBrushStyles& OutStyles, const FDoodleBrushStyles& InStyles)
		{
			for (const auto& [TargetBrushSize, SourceBrushSize] : UE::Zip(OutStyles.GetBrushSizesMutable(), InStyles.GetBrushSizes()))
			{
				TargetBrushSize = InViewTransform.InverseTransformScalar(SourceBrushSize);
			}
		});

	Private::TransformErasers(OutTarget.Erasers, InSource.Erasers,
		[&InViewTransform, bInParallel](TArrayView<FVector2f> InOutPoints)
		{
			InViewTransform.InverseTransformPoints(InOutPoints, InOutPoints, bInParallel);
		},
		[&InViewTransform](FVector2f InVector)
		{
			return InViewTransform.InverseTransformVector(InVector);
		},
		[&InViewTransform](float InScalar)
		{
			return InViewTransform.InverseTransformScalar(InScalar);
		});

	// A scene transform's offset is a displacement vector of the built geometry
	ForEachSceneTransforms(OutTarget, InSource,
		[&InViewTransform](FDoodleSceneTransforms& OutTransforms, const FDoodleSceneTransforms& InTransforms)
		{
			for (const auto& [TargetOffset, SourceOffset] : UE::Zip(OutTransforms.GetOffsetsMutable(), InTransforms.GetOffsets()))
			{
				TargetOffset = InViewTransform.InverseTransformVector(SourceOffset);
			}
		});
}

} // UE::Doodle
