// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "riglogic/Defs.h"
#include "riglogic/types/Aliases.h"

namespace rl4 {

struct VersionInfo {
    RLAPI static int getMajorVersion();
    RLAPI static int getMinorVersion();
    RLAPI static int getPatchVersion();
    RLAPI static StringView getVersionString();
};

}  // namespace rl4
