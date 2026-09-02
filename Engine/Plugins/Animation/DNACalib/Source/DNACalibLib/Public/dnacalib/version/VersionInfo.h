// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "dnacalib/Defs.h"
#include "dnacalib/types/Aliases.h"

namespace dnac {

struct DNACAPI_TYPE VersionInfo {
    DNACAPI_MEMBER static int getMajorVersion();
    DNACAPI_MEMBER static int getMinorVersion();
    DNACAPI_MEMBER static int getPatchVersion();
    DNACAPI_MEMBER static StringView getVersionString();
};

}  // namespace dnac
