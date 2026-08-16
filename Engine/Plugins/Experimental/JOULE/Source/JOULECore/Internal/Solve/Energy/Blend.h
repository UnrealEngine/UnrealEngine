// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/Core/Mesh.h"
#include "JOULECore/Public/Core/JouleConfig.h"

namespace JOULE
{
	double EffectiveBlend(const FBuildContext& Ctx, FMesh& Mesh);

	void BlendScales(const FBuildContext& Ctx, FMesh& Mesh, double& OutCv, double& OutSv);
}
