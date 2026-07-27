// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "dna/Defs.h"
#include "dna/types/Aliases.h"

namespace dna {

struct VersionInfo {
    DNAAPI static int getMajorVersion();
    DNAAPI static int getMinorVersion();
    DNAAPI static int getPatchVersion();
    DNAAPI static StringView getVersionString();
};

}  // namespace dna
