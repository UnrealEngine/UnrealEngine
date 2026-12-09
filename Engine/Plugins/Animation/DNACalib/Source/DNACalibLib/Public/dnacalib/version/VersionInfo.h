// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
