// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Dataflow/StrokeField/DataflowStrokeCurveMirror.h"

#include "Dataflow/StrokeField/DataflowStrokeCurves.h"

namespace UE::Dataflow::StrokeCurves
{
	int32 FMirrorPlane::GetAxisIndex() const
	{
		switch (Axis)
		{
		case EAxis::Y: return 1;
		case EAxis::Z: return 2;
		default:       return 0;
		}
	}

	FVector FMirrorPlane::ReflectPosition(const FVector& InPosition) const
	{
		FVector Reflected = InPosition;
		Reflected[GetAxisIndex()] = 2.0 * Offset - InPosition[GetAxisIndex()];
		return Reflected;
	}

	FVector FMirrorPlane::ReflectDirection(const FVector& InDirection) const
	{
		FVector Reflected = InDirection;
		Reflected[GetAxisIndex()] = -InDirection[GetAxisIndex()];
		return Reflected;
	}

	FMatrix FMirrorPlane::GetReflectionMatrix() const
	{
		// row vector convention, so the translation goes in the last row
		FMatrix Reflection = FMatrix::Identity;
		Reflection.M[GetAxisIndex()][GetAxisIndex()] = -1.0;
		Reflection.M[3][GetAxisIndex()] = 2.0 * Offset;
		return Reflection;
	}

	void MirrorCurve(const FMirrorPlane& InPlane, FDataflowStrokeCurve& InOutCurve)
	{
		const int32 AxisIndex = InPlane.GetAxisIndex();

		for (FDataflowStrokeCurvePoint& Point : InOutCurve.Points)
		{
			Point.Position[AxisIndex] = float(2.0 * InPlane.Offset) - Point.Position[AxisIndex];
			Point.Normal[AxisIndex] = -Point.Normal[AxisIndex];
		}
	}
}
