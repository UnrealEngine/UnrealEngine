// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/StrokeField/DataflowStrokeCurves.h"

#include "Templates/UnrealTemplate.h"

void FDataflowStrokeCurves::Sanitize()
{
	Curves.RemoveAll([](const FDataflowStrokeCurve& Curve) { return !Curve.IsValid(); });
}

void FDataflowStrokeCurves::Append(FDataflowStrokeCurves&& InOther)
{
	const int32 CameraOffset = Cameras.Num();

	Cameras.Append(MoveTemp(InOther.Cameras));

	Curves.Reserve(Curves.Num() + InOther.Curves.Num());
	for (FDataflowStrokeCurve& Curve : InOther.Curves)
	{
		if (Curve.CameraIndex != INDEX_NONE)
		{
			Curve.CameraIndex += CameraOffset;
		}

		Curves.Add(MoveTemp(Curve));
	}

	InOther.Curves.Reset();
}
