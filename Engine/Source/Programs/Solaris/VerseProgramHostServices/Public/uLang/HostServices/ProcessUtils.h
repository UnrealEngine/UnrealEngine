// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "uLang/Common/Text/UTF8String.h"

namespace uLang
{
// Returns true if OutFilename was set to the correct path.
bool GetCurrentExecutablePath(CUTF8String& OutFilename);
}    // namespace uLang
