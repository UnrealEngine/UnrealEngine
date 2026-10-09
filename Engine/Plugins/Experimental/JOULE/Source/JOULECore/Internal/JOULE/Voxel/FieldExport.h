// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Pipeline.h"
#include "JOULE/Optimizer.h"
#include "HAL/Platform.h"

#include <vector>

namespace JOULE
{
	void ExportResultField(const FBuildContext& Ctx, FMesh& Mesh, FCutPipelineResult& Res, const std::vector<FMesh*>& Finals, double InvScale, FJOULEResult& Result);
}
