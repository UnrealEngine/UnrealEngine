// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULECore/Internal/JOULE/Solve/Energy/Blend.h"
#include "JOULECore/Internal/JOULE/Voxel/FieldCache.h"
#include "JOULE/Core/JouleConfig.h"

double JOULE::EffectiveBlend(const FBuildContext& Ctx, FMesh& Mesh)
{
	if (Mesh.Field.SchedBlend >= 0.0)
	{
		return Mesh.Field.SchedBlend;
	}

	// Static blend
	return Ctx.Config.Blend.SDBlend;
}

void JOULE::BlendScales(const FBuildContext& Ctx, FMesh& Mesh, double& OutCv, double& OutSv)
{
	const double K = EffectiveBlend(Ctx, Mesh);

	if (!Ctx.Config.Blend.bDimensionless)
	{
		OutCv = 1.0 - K;
		OutSv = K;
		return;
	}

	FJouleCache& Cache = GetCache(Mesh);
	double TotalArea = Cache.Binding.Area.sum();

	double WeightSum = 0.0;
	for (int32 Tri = 0; Tri < Cache.NumFaces; ++Tri)
	{
		WeightSum += Mesh.TriWeight(Tri);
	}

	if (TotalArea <= 0.0)
	{
		TotalArea = 1.0;
	}

	if (WeightSum <= 0.0)
	{
		WeightSum = 1.0;
	}

	OutCv = (1.0 - K) / TotalArea;
	OutSv = K / (4.0 * WeightSum);
}
