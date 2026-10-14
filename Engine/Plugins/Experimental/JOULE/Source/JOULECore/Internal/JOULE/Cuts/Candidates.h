// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Cuts/Slit.h"

#include <vector>

namespace JOULE
{
	struct FBuildContext;
	struct FMesh;

	/** Find the top-k candidates with ridge + boundary growth */
	std::vector<FSlit> SeededPathSlits(const FBuildContext& Ctx, const FMesh& Mesh);
}
