// Copyright Epic Games, Inc. All Rights Reserved.

#include "CookTypes.h"

#include "Misc/Guid.h"

namespace UE::Cook
{

// Engine configuration is in cpp: change the value of CookIncrementalVersion to a new guid when all packages in all
// platforms in all projects need to be invalidated in the next incremental cook.

FGuid CookIncrementalVersion(0x2C76BC74, 0x3F4C4203, 0xBDDB20FF, 0xA017E846);

// Project configuration is in ini: change the value of ProjectCookIncrementalVersion in
// Editor.ini:[CookSettings]:ProjectCookIncrementalVersion to a new guid when all packages in all platforms in a
// single project need to be invalidated in the next incremental cook.

FGuid ProjectCookIncrementalVersion(0, 0, 0, 0);

}
