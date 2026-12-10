// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "riglogic5/Defs.h"
#include "riglogic5/types/Aliases.h"

namespace rl5 {

struct RL5API_TYPE VersionInfo {
    RL5API_MEMBER static int getMajorVersion();
    RL5API_MEMBER static int getMinorVersion();
    RL5API_MEMBER static int getPatchVersion();
    RL5API_MEMBER static StringView getVersionString();
};

}  // namespace rl5
