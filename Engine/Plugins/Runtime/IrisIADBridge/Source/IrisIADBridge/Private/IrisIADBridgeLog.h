// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Logging/LogMacros.h"

// Shared log category for the module. Declared here (with #pragma once) so multiple .cpps can log
// to it ODR-safely under unity builds. The matching DEFINE_LOG_CATEGORY lives in IrisIADBridgeModule.cpp.
DECLARE_LOG_CATEGORY_EXTERN(LogIrisIADBridge, Log, All);
