// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Field/Blend.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Energy/SymmetricDirichlet.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Field/ChartField.h"
#include "JOULECore/Internal/JOULE/Field/JouleCache.h"
#include "JOULECore/Internal/JOULE/Field/JouleField.h"
#include "JOULE/Core/JouleConfig.h"
#include "HAL/Platform.h"

// The configured blend target, what the candidate scoring weighs with
static double StaticBlend(const JOULE::FBuildContext& Ctx)
{
	return Ctx.Config.Blend.SDBlend;
}

double JOULE::EffectiveBlend(const FBuildContext& Ctx, const FFieldSession& Session)
{
	if (Session.SchedBlend >= 0.0)
	{
		return Session.SchedBlend;
	}

	return StaticBlend(Ctx);
}

void JOULE::BlendScales(const FBuildContext& Ctx, FChart& Chart, double& OutCv, double& OutSv)
{
	const double K = EffectiveBlend(Ctx, Chart.Field.Session);

	if (!Ctx.Config.Blend.bDimensionless)
	{
		OutCv = 1.0 - K;
		OutSv = K;
		return;
	}

	FJouleCache& Cache = Chart.Cache(Ctx);
	double TotalArea = Cache.Binding.Area.sum();

	double WeightSum = 0.0;
	for (int32 Tri = 0; Tri < Cache.NumFaces; ++Tri)
	{
		WeightSum += Chart.Mesh.TriWeight(Tri);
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

double JOULE::BlendDistortion(const FBuildContext& Ctx, FChart& Chart, const MatX& V)
{
	const double K = StaticBlend(Ctx);
	const double Sd = SD::Distortion(Chart.Mesh, V);
	if (K >= 1.0)
	{
		return Sd;
	}

	return (1.0 - K) * Distortion(Ctx, Chart, V) + K * Sd;
}
