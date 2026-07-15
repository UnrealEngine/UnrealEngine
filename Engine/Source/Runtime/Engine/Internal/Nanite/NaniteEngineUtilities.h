// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class USkeletalMesh;

namespace Nanite
{

#if WITH_EDITORONLY_DATA

ENGINE_API bool IsFallbackPotentiallyReduced(USkeletalMesh* SkeletalMesh);

#endif

}
