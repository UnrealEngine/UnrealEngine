// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include <string>
#include <vector>

namespace JOULE
{
	struct FMesh;

	JOULECORE_API FMesh LoadObj(const std::string& Path);

	void WriteObjDump(const FMesh& Mesh, const char* Path, bool bUseUV = false);

	void WriteObjDump(const std::vector<FMesh>& Meshes, const char* Path, bool bUseUV = false);
}
