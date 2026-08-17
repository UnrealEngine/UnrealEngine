// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Pipeline.h"
#include "JOULE/Optimizer.h"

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
