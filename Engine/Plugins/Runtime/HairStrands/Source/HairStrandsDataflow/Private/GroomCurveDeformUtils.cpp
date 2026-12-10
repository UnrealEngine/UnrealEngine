// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GroomCurveDeformUtils.h"

namespace UE::Groom::Private
{
	int32 GetCurveFirstPoint(TArrayView<const int32> CurvePointOffsets, const int32 CurveIndex)
	{
		return (CurveIndex == 0) ? 0 : CurvePointOffsets[CurveIndex - 1];
	}

	float GetPointCurveCoord(const int32 PointIndex, const int32 FirstPoint, const int32 PointEnd)
	{
		const int32 LastPoint = PointEnd - 1;
		return (LastPoint > FirstPoint)
			? static_cast<float>(PointIndex - FirstPoint) / static_cast<float>(LastPoint - FirstPoint)
			: 0.0f;
	}

	void RestoreCurveSegmentLengths(TArrayView<const FVector3f> RestPositions, const int32 FirstPoint, const int32 PointEnd, TArrayView<FVector3f> InOutPositions)
	{
		for (int32 PointIndex = FirstPoint + 1; PointIndex < PointEnd; ++PointIndex)
		{
			const FVector3f RestSegment = RestPositions[PointIndex] - RestPositions[PointIndex - 1];

			FVector3f Direction = InOutPositions[PointIndex] - InOutPositions[PointIndex - 1];
			if (!Direction.Normalize())
			{
				Direction = RestSegment;
				if (!Direction.Normalize())
				{
					Direction = FVector3f::UpVector;
				}
			}
			InOutPositions[PointIndex] = InOutPositions[PointIndex - 1] + Direction * RestSegment.Size();
		}
	}
}
