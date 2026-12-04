// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cooker/CookTypes.h"

#include "Misc/Guid.h"
#include "UObject/PackageOffsetTable.h"

namespace UE::Cook
{

// Engine configuration is in cpp: change the value of CookIncrementalVersion to a new guid when all packages in all
// platforms in all projects need to be invalidated in the next incremental cook.

// WITH_OFFSET_TABLE switches the Zen package chunk layout, so each setting has its own value: bump the one for the
// setting whose data changes.

#if WITH_OFFSET_TABLE
FGuid CookIncrementalVersion(0x557C7836, 0x95DF484C, 0x8C07C777, 0xE316F261);
#else
FGuid CookIncrementalVersion(0xA7B7FD7A, 0x8D0D6B5D, 0xA4264EA4, 0x62018E92);
#endif

// Project configuration is in ini: change the value of ProjectCookIncrementalVersion in
// Editor.ini:[CookSettings]:ProjectCookIncrementalVersion to a new guid when all packages in all platforms in a
// single project need to be invalidated in the next incremental cook.

FGuid ProjectCookIncrementalVersion(0, 0, 0, 0);

}
