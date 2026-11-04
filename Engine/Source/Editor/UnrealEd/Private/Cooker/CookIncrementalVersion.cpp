// Copyright Epic Games, Inc. All Rights Reserved.

#include "CookTypes.h"

#include "Misc/Guid.h"

namespace UE::Cook
{

// Engine configuration is in cpp: change the value of CookIncrementalVersion to a new guid when all packages in all
// platforms in all projects need to be invalidated in the next incremental cook.

FGuid CookIncrementalVersion(0xA5274870, 0x46B9493B, 0xCC520B5E, 0xD39535D0);

// Project configuration is in ini: change the value of ProjectCookIncrementalVersion in
// Editor.ini:[CookSettings]:ProjectCookIncrementalVersion to a new guid when all packages in all platforms in a
// single project need to be invalidated in the next incremental cook.

FGuid ProjectCookIncrementalVersion(0, 0, 0, 0);

}
