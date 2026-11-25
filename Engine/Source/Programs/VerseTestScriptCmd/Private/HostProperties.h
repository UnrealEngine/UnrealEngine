// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

// What the host running the tests can do, in the style of FPlatformProperties; a platform's startup file overrides the
// defaults before main. Candidates for FPlatformProperties if anything outside this program needs them.
class FHostProperties
{
public:
    // A single allocation of several GiB, as Bugs/FORT-555213 makes.
    static bool SupportsLargeAllocations()
    {
        return bSupportsLargeAllocations && FPlatformMemory::GetConstants().TotalPhysical >= (uint64(8) << 30);
    }

    static void DisableLargeAllocations()
    {
        bSupportsLargeAllocations = false;
    }

private:
    static inline bool bSupportsLargeAllocations = true;
};
