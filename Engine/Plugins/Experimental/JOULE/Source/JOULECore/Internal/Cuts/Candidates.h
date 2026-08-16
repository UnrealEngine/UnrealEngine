// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/Cuts/Topology.h"
#include "JOULECore/Public/Core/JouleConfig.h"

#include <vector>

namespace JOULE
{
	/** Find the top-k candidates with ridge + boundary growth */
	std::vector<FSlit> SeededPathSlits(const FBuildContext& Ctx, const FMesh& Mesh);
}
