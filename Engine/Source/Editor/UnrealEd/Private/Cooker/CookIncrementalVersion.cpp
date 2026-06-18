// Copyright Epic Games, Inc. All Rights Reserved.

#include "CookTypes.h"

#include "Misc/Guid.h"

namespace UE::Cook
{

// Engine configuration is in cpp: change the value of CookIncrementalVersion to a new guid when all packages in all
// platforms in all projects need to be invalidated in the next incremental cook.

FGuid CookIncrementalVersion(0x2A71BC74, 0x2FBC4203, 0xBDFC20FF, 0xA01DE446);

// Project configuration is in ini: change the value of ProjectCookIncrementalVersion in
// Editor.ini:[CookSettings]:ProjectCookIncrementalVersion to a new guid when all packages in all platforms in a
// single project need to be invalidated in the next incremental cook.

FGuid ProjectCookIncrementalVersion(0, 0, 0, 0);

}
