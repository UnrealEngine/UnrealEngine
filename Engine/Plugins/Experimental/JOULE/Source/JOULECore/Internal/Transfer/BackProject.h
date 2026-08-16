// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/Core/Mesh.h"
#include "JOULECore/Internal/Pipeline.h"
#include "JOULECore/Public/Optimizer.h"

namespace JOULE
{
	void BackTransfer(
		const FBuildContext& Ctx,
		const FJOULEMesh& Orig, FMesh& Final,
		const FCutPipelineResult& Res,
	    FJOULEResult& Out,
	    bool bValidate
	);
}
