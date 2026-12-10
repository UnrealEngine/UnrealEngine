// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
FGuid CookIncrementalVersion(0x50C4FF5F, 0xE0FF4F86, 0xAD05374E, 0x2B8E7033);
#else
FGuid CookIncrementalVersion(0x9CCDDB4D, 0x1B8C4974, 0xA3B3F890, 0xE10E8E16);
#endif

// Project configuration is in ini: change the value of ProjectCookIncrementalVersion in
// Editor.ini:[CookSettings]:ProjectCookIncrementalVersion to a new guid when all packages in all platforms in a
// single project need to be invalidated in the next incremental cook.

FGuid ProjectCookIncrementalVersion(0, 0, 0, 0);

}
