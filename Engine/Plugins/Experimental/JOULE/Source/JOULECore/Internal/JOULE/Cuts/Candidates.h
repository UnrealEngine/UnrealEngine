// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
