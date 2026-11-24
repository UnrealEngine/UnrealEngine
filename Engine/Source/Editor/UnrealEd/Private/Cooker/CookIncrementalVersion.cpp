// Copyright Epic Games, Inc. All Rights Reserved.

#include "CookTypes.h"

#include "Misc/Guid.h"
#include "UObject/PackageOffsetTable.h"

namespace UE::Cook
{

// Engine configuration is in cpp: change the value of CookIncrementalVersion to a new guid when all packages in all
// platforms in all projects need to be invalidated in the next incremental cook.

// WITH_OFFSET_TABLE switches the Zen package chunk layout, so each setting has its own value: bump the one for the
// setting whose data changes.

#if WITH_OFFSET_TABLE
FGuid CookIncrementalVersion(0xA0766F37, 0xDC5A4E61, 0x980FC2D1, 0x413F1E07);
#else
FGuid CookIncrementalVersion(0x84E9C338, 0x7CC54043, 0x8BEBA93E, 0xA221517C);
#endif

// Project configuration is in ini: change the value of ProjectCookIncrementalVersion in
// Editor.ini:[CookSettings]:ProjectCookIncrementalVersion to a new guid when all packages in all platforms in a
// single project need to be invalidated in the next incremental cook.

FGuid ProjectCookIncrementalVersion(0, 0, 0, 0);

}
