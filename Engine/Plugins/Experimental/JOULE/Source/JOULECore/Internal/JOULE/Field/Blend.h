// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"

namespace JOULE
{
	struct FBuildContext;
	struct FChart;
	struct FFieldSession;

	/** The scheduled blend when a solve installed one, else the static blend */
	double EffectiveBlend(const FBuildContext& Ctx, const FFieldSession& Session);

	/** Scale of the volumetric and the surface term under the effective blend */
	void BlendScales(const FBuildContext& Ctx, FChart& Chart, double& OutCv, double& OutSv);

	/** The static blend of the field distortion and the symmetric Dirichlet distortion of a map */
	double BlendDistortion(const FBuildContext& Ctx, FChart& Chart, const MatX& V);
}
