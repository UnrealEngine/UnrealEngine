// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "dnacalib/Defs.h"
#include "dnacalib/types/Aliases.h"

namespace dnac {

struct VersionInfo {
    static DNACAPI int getMajorVersion();
    static DNACAPI int getMinorVersion();
    static DNACAPI int getPatchVersion();
    static DNACAPI StringView getVersionString();
};

}  // namespace dnac
