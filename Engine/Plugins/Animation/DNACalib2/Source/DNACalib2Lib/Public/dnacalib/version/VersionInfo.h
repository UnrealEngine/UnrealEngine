// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/Defs.h"
#include "dnacalib/types/Aliases.h"

namespace dnac2 {

struct DNAC2API_TYPE VersionInfo {
    DNAC2API_MEMBER static int getMajorVersion();
    DNAC2API_MEMBER static int getMinorVersion();
    DNAC2API_MEMBER static int getPatchVersion();
    DNAC2API_MEMBER static StringView getVersionString();
    DNAC2API_MEMBER static StringView getVerboseVersionString();
};

}  // namespace dnac2
