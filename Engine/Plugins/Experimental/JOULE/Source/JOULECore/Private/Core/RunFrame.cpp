// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Core/RunFrame.h"
#include "JOULE/Optimizer.h"
#include "Math/Vector.h"

static constexpr double GUnitBoxSpan = 2.0;

JOULE::FRunFrame JOULE::FRunFrame::Normalize(FJOULEMesh& Mesh)
{
	FRunFrame Frame;

	if (Mesh.Vertices.Num() == 0)
	{
		return Frame;
	}

	FVector3d BoxMin = Mesh.Vertices[0];
	FVector3d BoxMax = BoxMin;
	for (const FVector3d& P : Mesh.Vertices)
	{
		BoxMin = FVector3d::Min(BoxMin, P);
		BoxMax = FVector3d::Max(BoxMax, P);
	}

	Frame.Center = 0.5 * (BoxMin + BoxMax);
	const double MaxExtent = (BoxMax - BoxMin).GetMax();
	const double Scale = MaxExtent > 0.0 ? GUnitBoxSpan / MaxExtent : 1.0;
	Frame.InvScale = 1.0 / Scale;

	for (FVector3d& P : Mesh.Vertices)
	{
		P = (P - Frame.Center) * Scale;
	}

	return Frame;
}

void JOULE::FRunFrame::Denormalize(FJOULEResult& Result) const
{
	for (FVector3d& P : Result.Transfer.Positions)
	{
		P = FromUnit(P);
	}

	for (FVector3d& P : Result.Source.Positions)
	{
		P = FromUnit(P);
	}

	Result.Field.PMin  = FromUnit(Result.Field.PMin);
	Result.Field.Scale = InvScale > 0.0 ? Result.Field.Scale / InvScale : Result.Field.Scale;
}
