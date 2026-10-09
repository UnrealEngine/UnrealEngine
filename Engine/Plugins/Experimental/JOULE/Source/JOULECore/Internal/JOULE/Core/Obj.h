// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include <string>

namespace JOULE
{
	struct FMesh;

	JOULECORE_API FMesh LoadObj(const std::string& Path);
}
