// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Pipeline.h"
#include "JOULE/Optimizer.h"

namespace JOULE
{
	void BackProjectNPP(
		const FBuildContext& Ctx,
		const FJOULEMesh& Orig, const FMesh& Final,
		const FCutPipelineResult& Res,
		FJOULEResult& Out,
		bool bValidate,
		const FVector3d& DenormCenter = FVector3d::ZeroVector,
		double DenormInvScale = 1.0
	);
}
