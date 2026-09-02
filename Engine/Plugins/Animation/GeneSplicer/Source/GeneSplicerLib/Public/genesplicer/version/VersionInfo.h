// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "genesplicer/Defs.h"
#include "genesplicer/types/Aliases.h"

namespace gs4 {

struct GSAPI_TYPE VersionInfo {
    GSAPI_MEMBER static int getMajorVersion();
    GSAPI_MEMBER static int getMinorVersion();
    GSAPI_MEMBER static int getPatchVersion();
    GSAPI_MEMBER static StringView getVersionString();
};

}  // namespace gs4
