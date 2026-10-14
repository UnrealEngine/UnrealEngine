// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleViewFunctions.h"
#include "DoodleScene.h"
#include "DoodleSceneFunctions.h"
#include "DoodleView.h"
#include "Misc/Zip.h"
#include "Primitives/DoodleSceneTransform.h"

namespace UE::Doodle
{

void ViewTransformScene(FDoodleScene& OutTarget, const FDoodleScene& InSource, const FViewTransform& InViewTransform)
{
	if (OutTarget.GetGeometryChangeId() != InSource.GetGeometryChangeId() || !ensure(GetPrimitiveCount(OutTarget) == GetPrimitiveCount(InSource)))
	{
		return;
	}

	TransformScenePoints(OutTarget, InSource,
		[&InViewTransform](FVector2f& OutPoint, FVector2f InPoint)
		{
			OutPoint = InViewTransform.TransformPoint(InPoint);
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

	ViewTransformSceneTransforms(OutTarget, InSource, InViewTransform);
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

void ViewInverseTransformScene(FDoodleScene& OutTarget, const FDoodleScene& InSource, const FViewTransform& InViewTransform)
{
	if (OutTarget.GetGeometryChangeId() != InSource.GetGeometryChangeId() || !ensure(GetPrimitiveCount(OutTarget) == GetPrimitiveCount(InSource)))
	{
		return;
	}

	TransformScenePoints(OutTarget, InSource,
		[&InViewTransform](FVector2f& OutPoint, FVector2f InPoint)
		{
			OutPoint = InViewTransform.InverseTransformPoint(InPoint);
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
